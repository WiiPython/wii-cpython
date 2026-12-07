/* wii_pmalloc.c - private heap and bounce-buffer I/O, see wii_pmalloc.h.
 *
 * Boundary-tag allocator (dlmalloc-like).  Chunk layout:
 *     [prev_size:4][size|flags:4][payload ...]       payload = chunk + 8
 *   size: multiple of 8, >= 16; bit0 = this chunk in use, bit1 = previous chunk in use.
 *   prev_size is only valid (it overlaps the last payload bytes of the previous chunk)
 *   while the previous chunk is free.  Free chunks keep fd/bk in their payload.
 * Free chunks sit in bins (exact 8-byte classes below 1 KB, power-of-two classes
 * above).  The "top" chunk is the not yet used rest of the window; the window is
 * demand-zero, so growing the heap costs nothing until a page is touched.
 *
 * Interrupts are disabled while the heap is changed (cheap and enough: threads of a
 * process are the only users, the faults of the window run with interrupts off too).
 */
#include <errno.h>
#include <malloc.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ogc/machine/processor.h>

#include "wii_pmalloc.h"
#include "../dlfcn/wii_mmu.h"
#include "../dlfcn/wii_fork.h"

#define WINDOW_LO   WII_MMU_EA
#define WINDOW_HI   (WII_MMU_EA + (uint32_t)WII_MMU_MAX_PAGES * WII_MMU_PAGE)

extern char __pybss_end[] __attribute__((weak));

typedef struct chunk {
    uint32_t prev_size;
    uint32_t size;
    struct chunk *fd, *bk;              /* only while free */
} chunk;

#define INUSE       1u
#define PREVINUSE   2u
#define FLAGS       3u
#define MINCHUNK    16u
#define SMALL_MAX   1016u               /* exact bins: 8 .. 1016 */
#define NSMALL      128
#define NBINS       160
#define FRAME_MARGIN 512u               /* frames (2 MB) of the reserve that the heap never plans on */

static chunk *g_bins[NBINS];
static uint32_t g_binmap[NBINS / 32];
static chunk *g_top;
static uint32_t g_top_size;
static uint32_t g_lo, g_hi;
static int g_state;                     /* 0 not decided, 1 private heap, -1 libc */
static size_t g_in_use;

#define CSIZE(c)    ((c)->size & ~FLAGS)
#define NEXT(c)     ((chunk *)((uint8_t *)(c) + CSIZE(c)))
#define MEM(c)      ((void *)((uint8_t *)(c) + 8))
#define CHUNK(p)    ((chunk *)((uint8_t *)(p) - 8))

int wii_p_is_private(const void *p)
{
    return (uint32_t)p >= WINDOW_LO && (uint32_t)p < WINDOW_HI;
}

/* ---- bins ----------------------------------------------------------------------- */
static int bin_of(uint32_t s)
{
    if (s <= SMALL_MAX) return (int)(s >> 3);              /* 2 .. 127 */
    {
        int k = 31 - __builtin_clz(s);                     /* s >= 1024 -> k >= 10 */
        int b = NSMALL + (k - 10);
        return b < NBINS ? b : NBINS - 1;
    }
}

static void bin_insert(chunk *c)
{
    int b = bin_of(CSIZE(c));
    c->fd = g_bins[b];
    c->bk = NULL;
    if (c->fd) c->fd->bk = c;
    g_bins[b] = c;
    g_binmap[b >> 5] |= 1u << (b & 31);
}

static void bin_remove(chunk *c)
{
    int b = bin_of(CSIZE(c));
    if (c->bk) c->bk->fd = c->fd; else g_bins[b] = c->fd;
    if (c->fd) c->fd->bk = c->bk;
    if (!g_bins[b]) g_binmap[b >> 5] &= ~(1u << (b & 31));
}

static void set_footer(chunk *c)        /* c is free: tell the next chunk */
{
    chunk *n = NEXT(c);
    if (n != g_top || 1) { n->prev_size = CSIZE(c); n->size &= ~PREVINUSE; }
}

/* ---- setup ---------------------------------------------------------------------- */
static int heap_init(void)
{
    if (g_state) return g_state > 0;
    if (__pybss_end == NULL || wii_proc_available() <= 0 || wii_mmu_current() < 0) {
        g_state = -1;
        return 0;
    }
    g_lo = ((uint32_t)__pybss_end + 4095u) & ~4095u;
    g_lo += WII_MMU_PAGE;                                  /* guard gap behind .bss.priv */
    /* The heap ends where the memory behind the window ends: a page fault that finds no free frame
     * cannot be answered with an error (it would crash), so the allocator must refuse first.  All
     * processes share the frame block; a margin stays free for copy-on-write copies. */
    {
        int total = wii_mmu_frames_total();
        uint32_t lim = WII_PROC_HEAP_END;
        if (total <= 0) lim = WII_MMU_EA + 4096u * WII_MMU_PAGE;          /* no MEM2 block: old 16 MB */
        else if ((uint32_t)total > FRAME_MARGIN &&
                 WII_MMU_EA + ((uint32_t)total - FRAME_MARGIN) * WII_MMU_PAGE < lim)
            lim = WII_MMU_EA + ((uint32_t)total - FRAME_MARGIN) * WII_MMU_PAGE;
        if (lim < g_lo + (1u << 20)) lim = g_lo + (1u << 20);
        g_hi = lim & ~7u;
    }
    g_top = (chunk *)g_lo;
    g_top_size = g_hi - g_lo;
    g_top->size = g_top_size | PREVINUSE;
    g_state = 1;
    return 1;
}

static uint32_t req_size(size_t n)
{
    uint32_t s;
    if (n > 0x08000000u) return 0;
    s = ((uint32_t)n + 4u + 7u) & ~7u;
    return s < MINCHUNK ? MINCHUNK : s;
}

/* ---- core (interrupts off) ------------------------------------------------------- */
static void *core_alloc(uint32_t s)
{
    chunk *c = NULL;
    int b = bin_of(s), w;

    /* first fit inside the bin of the exact class (large bins hold a size range) */
    if (b >= NSMALL) {
        chunk *x;
        for (x = g_bins[b]; x; x = x->fd) if (CSIZE(x) >= s) { c = x; break; }
    } else if (g_bins[b]) {
        c = g_bins[b];
    }
    if (!c) {                                              /* any bigger bin */
        int start = b + 1;
        for (w = start >> 5; w < NBINS / 32; w++) {
            uint32_t m = g_binmap[w];
            if (w == (start >> 5)) m &= ~0u << (start & 31);
            if (m) { c = g_bins[(w << 5) + __builtin_ctz(m)]; break; }
        }
    }
    if (c) {
        uint32_t cs = CSIZE(c), rest = cs - s;
        chunk *n;
        bin_remove(c);
        if (rest >= MINCHUNK) {
            chunk *r = (chunk *)((uint8_t *)c + s);
            c->size = s | INUSE | (c->size & PREVINUSE);
            r->size = rest | PREVINUSE;                    /* c is in use now, r is free */
            set_footer(r);
            bin_insert(r);
        } else {
            c->size |= INUSE;
            n = NEXT(c);
            n->size |= PREVINUSE;
        }
        g_in_use += CSIZE(c);
        return MEM(c);
    }
    /* carve from top */
    if (g_top_size >= s + MINCHUNK) {
        c = g_top;
        g_top = (chunk *)((uint8_t *)c + s);
        g_top_size -= s;
        g_top->size = g_top_size | PREVINUSE;
        c->size = s | INUSE | (c->size & PREVINUSE);
        g_in_use += s;
        return MEM(c);
    }
    return NULL;
}

static void core_free(chunk *c)
{
    uint32_t s = CSIZE(c);
    chunk *n;
    g_in_use -= s;
    if (!(c->size & PREVINUSE)) {                          /* merge with the previous chunk */
        chunk *p = (chunk *)((uint8_t *)c - c->prev_size);
        bin_remove(p);
        s += CSIZE(p);
        c = p;
    }
    n = (chunk *)((uint8_t *)c + s);
    if (n == g_top) {                                      /* merge into the top chunk */
        g_top = c;
        g_top_size += s;
        g_top->size = g_top_size | (c->size & PREVINUSE);
        return;
    }
    if (!(n->size & INUSE)) {                              /* merge with the next chunk */
        bin_remove(n);
        s += CSIZE(n);
    }
    c->size = s | (c->size & PREVINUSE);                   /* in-use bit cleared */
    set_footer(c);
    bin_insert(c);
}

/* ---- public API ----------------------------------------------------------------- */
void *wii_pmalloc(size_t n)
{
    uint32_t s, level;
    void *p;
    if (!heap_init()) return malloc(n);
    s = req_size(n ? n : 1);
    if (!s) { errno = ENOMEM; return NULL; }
    _CPU_ISR_Disable(level);
    p = core_alloc(s);
    _CPU_ISR_Restore(level);
    if (!p) errno = ENOMEM;
    return p;
}

void *wii_pcalloc(size_t n, size_t size)
{
    size_t total;
    void *p;
    if (size && n > (size_t)0x08000000u / size) { errno = ENOMEM; return NULL; }
    total = n * size;
    p = wii_pmalloc(total);
    if (p) memset(p, 0, total ? total : 1);
    return p;
}

void wii_pfree(void *p)
{
    uint32_t level;
    if (!p) return;
    if (!wii_p_is_private(p)) { free(p); return; }
    _CPU_ISR_Disable(level);
    core_free(CHUNK(p));
    _CPU_ISR_Restore(level);
}

void *wii_prealloc(void *p, size_t n)
{
    chunk *c;
    uint32_t s, cs, level;
    void *q;
    if (!p) return wii_pmalloc(n);
    if (!wii_p_is_private(p)) return realloc(p, n);        /* libc block stays libc */
    if (n == 0) n = 1;
    s = req_size(n);
    if (!s) { errno = ENOMEM; return NULL; }
    c = CHUNK(p);
    cs = CSIZE(c);
    if (s <= cs) return p;                                 /* never shrinks in place */
    _CPU_ISR_Disable(level);
    {
        chunk *nx = NEXT(c);                               /* grow into the top chunk */
        if (nx == g_top && g_top_size >= (s - cs) + MINCHUNK) {
            uint32_t grow = s - cs;
            g_top = (chunk *)((uint8_t *)g_top + grow);
            g_top_size -= grow;
            g_top->size = g_top_size | PREVINUSE;
            c->size = s | (c->size & FLAGS);
            g_in_use += grow;
            _CPU_ISR_Restore(level);
            return p;
        }
    }
    _CPU_ISR_Restore(level);
    q = wii_pmalloc(n);
    if (!q) return NULL;
    memcpy(q, p, cs - 4 < n ? cs - 4 : n);
    wii_pfree(p);
    return q;
}

void wii_pheap_info(size_t *in_use, size_t *free_total)
{
    if (in_use) *in_use = g_state > 0 ? g_in_use : 0;
    if (free_total) *free_total = g_state > 0 ? g_top_size : 0;
}

/* ---- bounce I/O ----------------------------------------------------------------- */
#define BOUNCE 32768u

ssize_t wii_io_read(int fd, void *buf, size_t n)
{
    ssize_t r;
    void *tmp;
    if (!wii_p_is_private(buf)) return read(fd, buf, n);
    if (n > BOUNCE) n = BOUNCE;
    tmp = memalign(32, n ? n : 32);
    if (!tmp) { errno = ENOMEM; return -1; }
    r = read(fd, tmp, n);
    if (r > 0) memcpy(buf, tmp, (size_t)r);
    free(tmp);
    return r;
}

ssize_t wii_io_write(int fd, const void *buf, size_t n)
{
    size_t done = 0, chunk;
    ssize_t r = 0;
    void *tmp;
    if (!wii_p_is_private(buf)) return write(fd, buf, n);
    chunk = n > BOUNCE ? BOUNCE : n;
    tmp = memalign(32, chunk ? chunk : 32);
    if (!tmp) { errno = ENOMEM; return -1; }
    /* Like a blocking write(): keep going until everything is written (or an error / a short
     * write ends it), not just one bounce buffer worth. */
    do {
        size_t c = n - done > BOUNCE ? BOUNCE : n - done;
        memcpy(tmp, (const char *)buf + done, c);
        r = write(fd, tmp, c);
        if (r < 0) break;
        done += (size_t)r;
        if ((size_t)r < c) break;
    } while (done < n);
    free(tmp);
    if (r < 0 && done == 0) return -1;
    return (ssize_t)done;
}
