/* wii_mmu.c - see wii_mmu.h.  Written from the PowerPC 750CL manual only. */
#include "wii_mmu.h"
#include <errno.h>

#if defined(__has_include)
# if __has_include(<tuxedo/thread.h>) && __has_include(<tuxedo/ppc/exception.h>)
#  define WII_MMU_OK 1
# endif
#endif

#ifndef WII_MMU_OK

int wii_mmu_available(void) { return 0; }
int wii_mmu_space_new(int pages) { (void)pages; return -ENOSYS; }
int wii_mmu_space_fork(int id) { (void)id; return -ENOSYS; }
int wii_mmu_space_free(int id) { (void)id; return -ENOSYS; }
int wii_mmu_space_pages(int id) { (void)id; return -ENOSYS; }
int wii_mmu_attach(int id) { (void)id; return -ENOSYS; }
int wii_mmu_detach(void) { return -ENOSYS; }
int wii_mmu_set_default(int id) { (void)id; return -ENOSYS; }
int wii_mmu_current(void) { return -ENOSYS; }
void *wii_mmu_self(void) { return 0; }
void wii_mmu_refresh(void) {}
int wii_mmu_reap(void *thread) { (void)thread; return -ENOSYS; }
int wii_mmu_suspend_threads(int id, void *except_thr) { (void)id; (void)except_thr; return -ENOSYS; }
int wii_mmu_rw(int id, unsigned off, void *buf, unsigned n, int write)
{ (void)id; (void)off; (void)buf; (void)n; (void)write; return -ENOSYS; }
int wii_mmu_cow_enforced(void) { return -ENOSYS; }
void wii_mmu_cow_force(int on) { (void)on; }
int wii_mmu_boot(const void *image, unsigned image_size, int pages)
{ (void)image; (void)image_size; (void)pages; return -ENOSYS; }
void wii_mmu_maint(void) {}
int wii_mmu_stat(int which) { (void)which; return -ENOSYS; }

#else /* tuxedo-based libogc */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <gccore.h>
#include <ogc/machine/processor.h>
#include <tuxedo/thread.h>
#include <tuxedo/ppc/exception.h>

#define HTAB_SIZE   0x100000u           /* 1 MB = 16384 PTEGs, HTABMASK = 15     */
#define HTAB_MASK   15u
#define NGROUPS     16384u              /* >= WII_MMU_MAX_PAGES: <= 1 PTE per group and space */
#define PHYS(p)     ((uint32_t)(p) & 0x3fffffffu)
#define MAX_THREADS 32
#define VSID_BASE   0x100u
#define VSID_STEP   0x4000u             /* = NGROUPS (>= pages per space); each space uses <= 1 PTE per group */
#define POOL_N      32                  /* frames kept ready for the fault handler */

#define PP_RW       2u                  /* key 1: read/write                     */
#define PP_RO       1u                  /* key 1: read only                      */

typedef struct { uint8_t *mem; int refs; int next; } frame_t;   /* mem: 4 KB aligned */

typedef struct {
    int used;
    uint32_t vsid;
    int pages;
    frame_t **fr;                       /* [pages]; NULL = not present (zero on demand) */
    uint8_t *ro;                        /* [pages]; 1 = mapped read-only (shared, COW)   */
    int attached;                       /* number of threads attached            */
} space_t;

typedef struct { KThread *thr; int space; } tmap_t;

static uint8_t *g_htab;
static uint32_t g_sdr1_orig, g_sr1_orig;
static int g_active;                    /* MMU state installed                   */
static space_t g_spaces[WII_MMU_MAX_SPACES];
static tmap_t g_tmap[MAX_THREADS];
static KThreadSwitchCb g_prev_cb;
static PPCExcptPanicFn g_prev_panic;
static int g_cow_state = -1;            /* -1 unknown, 0 not enforced, 1 enforced */
static volatile int g_default_space = -1;   /* space of unattached threads, -1 = none */
static volatile int g_cow_breaks, g_demand, g_frames_total, g_frames_live;
static frame_t *g_pool[POOL_N];
static int g_pool_n;

static inline void sync_(void)  { __asm__ volatile("sync" ::: "memory"); }
static inline void isync_(void) { __asm__ volatile("isync" ::: "memory"); }
static inline void tlbie_(uint32_t ea) { __asm__ volatile("tlbie %0" :: "r"(ea) : "memory"); }
static inline uint32_t mfsr1(void) { uint32_t v; __asm__ volatile("mfsr %0,1" : "=r"(v)); return v; }
static inline void mtsr1(uint32_t v) { __asm__ volatile("mtsr 1,%0" :: "r"(v) : "memory"); isync_(); }

static uint32_t sr_of(const space_t *s) { return s->vsid | (1u << 30); }   /* Ks = 1 */

/* --- scheduler hook -------------------------------------------------------- */
/* Called by the scheduler for every thread switch (interrupts are off).  It can run
 * on the stack of the thread that is being left, and that stack may live in a
 * private window: so segment register 1 must be switched as the VERY LAST thing,
 * after every access to our own stack is done.  wii_mmu_switch_cb (assembler,
 * below) calls the C part, pops its frame, and only then loads the new SR1.  Keep
 * the C part short: no printing, no allocation, no locks. */
uint32_t wii_mmu_pending_sr;                   /* SR1 value for the thread that runs next */

KThread *wii_mmu_switch_cb_c(KThread *next)
{
    KThread *r = g_prev_cb ? g_prev_cb(next) : next;   /* libogc's own callback (time slicing) */
    uint32_t sr = g_default_space >= 0 ? sr_of(&g_spaces[g_default_space]) : g_sr1_orig;
    int i;
    for (i = 0; i < MAX_THREADS; i++) {
        if (g_tmap[i].thr == r) { sr = sr_of(&g_spaces[g_tmap[i].space]); break; }
    }
    wii_mmu_pending_sr = sr;
    return r;
}

KThread *wii_mmu_switch_cb(KThread *next);
__asm__(
    ".text\n"
    ".align 2\n"
    ".type wii_mmu_switch_cb,@function\n"
    "wii_mmu_switch_cb:\n"
    "    stwu 1,-16(1)\n"
    "    mflr 0\n"
    "    stw 0,20(1)\n"
    "    bl wii_mmu_switch_cb_c\n"            /* r3 = thread that runs next            */
    "    lwz 0,20(1)\n"
    "    mtlr 0\n"
    "    addi 1,1,16\n"                       /* last stack access (old address space) */
    "    lis 4,wii_mmu_pending_sr@ha\n"
    "    lwz 4,wii_mmu_pending_sr@l(4)\n"
    "    mtsr 1,4\n"                          /* from here on: the new address space   */
    "    isync\n"
    "    blr\n"
    ".size wii_mmu_switch_cb,.-wii_mmu_switch_cb\n"
);
#define switch_cb wii_mmu_switch_cb

/* libogc sets the callback slot itself (time slicing), so (re)install ours,
 * chained to whatever is there, whenever we get the chance. */
static void install_cb(void)
{
    if (__ppc_thread_switch_cb != switch_cb) {
        g_prev_cb = __ppc_thread_switch_cb;
        KThreadSetSwitchCallback(switch_cb);
    }
}

/* --- hashed page table ----------------------------------------------------- */
static uint32_t *pteg_of(uint32_t vsid, uint32_t ea)
{
    uint32_t hash = (vsid & 0x7ffffu) ^ ((ea >> 12) & 0xffffu);
    return (uint32_t *)(g_htab + (hash & (NGROUPS - 1)) * 64);
}

static uint32_t pte_w0(uint32_t vsid, uint32_t ea)
{
    return 0x80000000u | (vsid << 7) | ((ea >> 22) & 0x3f);   /* V, VSID, H=0, API */
}

/* phys == 0: remove the entry.  Returns 0, or -1 if the PTEG is full.
 * Interrupts must be off. */
static int pte_set(uint32_t vsid, uint32_t ea, uint32_t phys, uint32_t pp)
{
    uint32_t *g = pteg_of(vsid, ea);
    uint32_t w0 = pte_w0(vsid, ea);
    int i, slot = -1;
    for (i = 0; i < 8; i++) {
        if (g[i * 2] == w0) { slot = i; break; }
        if (slot < 0 && !(g[i * 2] & 0x80000000u)) slot = i;
    }
    if (slot < 0) return -1;
    g[slot * 2] = 0;
    sync_();
    tlbie_(ea); sync_();
    if (phys) {
        g[slot * 2 + 1] = (phys & ~0xfffu) | (1u << 8) | (1u << 7) | pp;   /* R, C, PP */
        sync_();
        g[slot * 2] = w0;
    }
    DCFlushRange(g, 64);
    sync_(); isync_();
    return 0;
}

static void tlb_flush_all(void)
{
    uint32_t i;
    for (i = 0; i < 64; i++) tlbie_(i << 12);
    sync_(); isync_();
}

/* --- frames ----------------------------------------------------------------- */
/* Frames come from a block reserved at the low end of MEM2: nothing in the fault
 * handler may call malloc, so table entry i is permanently bound to the page at
 * g_fbase + i * 4 KB and free entries form a list (frame_t.next).  Without MEM2 (or
 * when the block is used up) frames fall back to memalign(), but only outside the
 * handler: the small reserve pool below is refilled by wii_mmu_maint(). */
static uint8_t *g_fbase;
static frame_t *g_ftab;
static int g_fcount, g_fbump, g_ffree = -1;

static int in_ftab(const frame_t *f) { return g_ftab && f >= g_ftab && f < g_ftab + g_fcount; }

static void mem2_reserve(void)
{
    uint32_t lo, hi, bytes;
    int i;
    if (g_ftab) return;
    lo = (uint32_t)SYS_GetArena2Lo();
    hi = (uint32_t)SYS_GetArena2Hi();
    if (hi <= lo || hi - lo < (24u << 20)) return;      /* keep room for IOS/network */
    bytes = hi - lo - (16u << 20);                      /* everything except 16 MB for libc/IOS */
    bytes &= ~(WII_MMU_PAGE - 1u);
    lo = (lo + (WII_MMU_PAGE - 1u)) & ~(WII_MMU_PAGE - 1u);
    if (hi - lo < bytes + (16u << 20)) bytes -= WII_MMU_PAGE;
    g_ftab = calloc(bytes / WII_MMU_PAGE, sizeof(frame_t));
    if (!g_ftab) return;
    g_fbase = (uint8_t *)lo;
    SYS_SetArena2Lo((void *)(lo + bytes));          /* take the block off the arena */
    g_fcount = (int)(bytes / WII_MMU_PAGE);
    for (i = 0; i < g_fcount; i++) g_ftab[i].mem = g_fbase + (size_t)i * WII_MMU_PAGE;
}

static frame_t *frame_make(void)
{
    frame_t *f = malloc(sizeof *f);
    if (!f) return NULL;
    f->mem = memalign(WII_MMU_PAGE, WII_MMU_PAGE);
    if (!f->mem) { free(f); return NULL; }
    f->refs = 0;
    return f;
}

/* Safe in the fault handler.  The frame is NOT zeroed. */
static frame_t *frame_get(void)
{
    frame_t *f = NULL;
    if (g_ffree >= 0) { f = &g_ftab[g_ffree]; g_ffree = f->next; }
    else if (g_fbump < g_fcount) f = &g_ftab[g_fbump++];
    else if (g_pool_n > 0) f = g_pool[--g_pool_n];
    else if (!g_ftab) f = frame_make();      /* no MEM2 block: best effort */
    if (f) { f->refs = 1; g_frames_total++; g_frames_live++; }
    return f;
}

static void frame_put(frame_t *f)       /* drop one reference (not from the handler) */
{
    uint32_t lvl;
    /* The free list is also used by the fault handler, which can interrupt a thread at any
     * instruction (another thread's page fault after a time-slice switch): keep the whole
     * update atomic. */
    _CPU_ISR_Disable(lvl);
    if (--f->refs > 0) { _CPU_ISR_Restore(lvl); return; }
    g_frames_live--;
    if (in_ftab(f)) {
        f->next = g_ffree;
        g_ffree = (int)(f - g_ftab);
        _CPU_ISR_Restore(lvl);
        return;
    }
    if (g_pool_n < POOL_N) { g_pool[g_pool_n++] = f; _CPU_ISR_Restore(lvl); return; }
    _CPU_ISR_Restore(lvl);
    free(f->mem);
    free(f);
}

int wii_mmu_frames_total(void)
{
    mem2_reserve();
    return g_ftab ? g_fcount : 0;
}

void wii_mmu_maint(void)
{
    if (g_ftab) return;                  /* the MEM2 block needs no refilling */
    while (g_pool_n < POOL_N) {
        frame_t *f = frame_make();
        if (!f) break;
        g_pool[g_pool_n++] = f;
    }
}

/* --- page operations (interrupts must be off, except where noted) ------------ */
static int map_page(space_t *s, int p)
{
    return pte_set(s->vsid, WII_MMU_EA + (uint32_t)p * WII_MMU_PAGE,
                   PHYS(s->fr[p]->mem), s->ro[p] ? PP_RO : PP_RW);
}

/* first touch: give the page a zero frame */
static int page_demand(space_t *s, int p)
{
    frame_t *f = frame_get();
    if (!f) return -1;
    memset(f->mem, 0, WII_MMU_PAGE);
    s->fr[p] = f;
    s->ro[p] = 0;
    g_demand++;
    return map_page(s, p);
}

/* write to a read-only (shared) page: copy it unless we are the last owner */
static int page_cow_break(space_t *s, int p)
{
    frame_t *old = s->fr[p];
    if (old->refs > 1) {
        frame_t *nf = frame_get();
        if (!nf) return -1;
        memcpy(nf->mem, old->mem, WII_MMU_PAGE);
        old->refs--;                    /* never the last reference here */
        s->fr[p] = nf;
    }
    s->ro[p] = 0;
    g_cow_breaks++;
    return map_page(s, p);
}

/* --- page-fault handler ------------------------------------------------------- */
/* libogc's default exception handler runs us on its own exception stack (shared
 * memory) with the faulting thread's segment registers, interrupts off, and
 * restores the context and retries the instruction when we return. */
static void dsi_hook(unsigned exid, PPCContext *ctx)
{
    if (g_active && exid == PPC_EXCPT_DSI) {
        uint32_t dar, dsisr, vsid, idx;
        __asm__ volatile("mfspr %0,19" : "=r"(dar));
        __asm__ volatile("mfspr %0,18" : "=r"(dsisr));
        vsid = mfsr1() & 0xffffffu;
        if (dar >= WII_MMU_EA && dar < WII_MMU_EA + (uint32_t)WII_MMU_MAX_PAGES * WII_MMU_PAGE &&
            vsid >= VSID_BASE && (vsid - VSID_BASE) % VSID_STEP == 0) {
            idx = (vsid - VSID_BASE) / VSID_STEP;
            if (idx < WII_MMU_MAX_SPACES && g_spaces[idx].used) {
                space_t *s = &g_spaces[idx];
                int p = (int)((dar - WII_MMU_EA) >> 12);
                if (p < s->pages) {
                    if ((dsisr & 0x40000000u) && !s->fr[p]) {            /* no PTE: first touch */
                        if (page_demand(s, p) == 0) return;
                    } else if ((dsisr & 0x08000000u) && s->fr[p] && s->ro[p]) {   /* store to COW page */
                        if (page_cow_break(s, p) == 0) return;
                    }
                }
            }
        }
    }
    if (g_active && exid == PPC_EXCPT_DSI) {
        /* A fault we could not resolve: leave a one-line trace (SYS_Report goes to the
         * emulator log / USB Gecko) before libogc's crash dump takes over the screen. */
        uint32_t dar, dsisr;
        __asm__ volatile("mfspr %0,19" : "=r"(dar));
        __asm__ volatile("mfspr %0,18" : "=r"(dsisr));
        SYS_Report("wii_mmu: unhandled DSI pc=%08x lr=%08x r1=%08x dar=%08x dsisr=%08x sr1=%08x\n",
                   ctx->pc, ctx->lr, ctx->gpr[1], dar, dsisr, mfsr1());
    }
    if (g_prev_panic) g_prev_panic(exid, ctx);
    for (;;) ;
}

/* --- state install / remove ------------------------------------------------- */
static int mmu_start(void)
{
    uint32_t v;
    if (g_active) { install_cb(); return 0; }
    mem2_reserve();
    g_htab = memalign(HTAB_SIZE, HTAB_SIZE);
    if (!g_htab) return -ENOMEM;
    memset(g_htab, 0, HTAB_SIZE);
    DCFlushRange(g_htab, HTAB_SIZE);
    wii_mmu_maint();
    __asm__ volatile("mfspr %0,25" : "=r"(g_sdr1_orig));
    g_sr1_orig = mfsr1();
    v = (PHYS(g_htab) & 0xffff0000u) | HTAB_MASK;   /* HTABORG | HTABMASK */
    __asm__ volatile("mtspr 25,%0" :: "r"(v));
    sync_(); isync_();
    tlb_flush_all();
    g_active = 1;
    if (PPCExcptCurPanicFn != dsi_hook) {            /* once: never chain to ourselves */
        g_prev_panic = PPCExcptCurPanicFn;
        PPCExcptCurPanicFn = dsi_hook;
    }
    install_cb();
    return 0;
}

static void mmu_stop_if_idle(void)
{
    int i;
    if (!g_active) return;
    for (i = 0; i < WII_MMU_MAX_SPACES; i++) if (g_spaces[i].used) return;
    if (__ppc_thread_switch_cb == switch_cb) KThreadSetSwitchCallback(g_prev_cb);
    mtsr1(g_sr1_orig);
    __asm__ volatile("mtspr 25,%0" :: "r"(g_sdr1_orig));
    sync_(); isync_();
    tlb_flush_all();
    g_active = 0;                    /* dsi_hook stays installed, but passes everything on */
    free(g_htab);
    g_htab = NULL;
    while (g_pool_n > 0) { frame_t *f = g_pool[--g_pool_n]; free(f->mem); free(f); }
}

static space_t *get(int id)
{
    if (id < 0 || id >= WII_MMU_MAX_SPACES || !g_spaces[id].used) return NULL;
    return &g_spaces[id];
}

int wii_mmu_available(void) { return 1; }

int wii_mmu_space_new(int pages)
{
    int i, rc;
    space_t *s = NULL;
    uint32_t lvl;
    if (pages < 1 || pages > WII_MMU_MAX_PAGES) return -EINVAL;
    rc = mmu_start();
    if (rc < 0) return rc;
    wii_mmu_maint();
    for (i = 0; i < WII_MMU_MAX_SPACES; i++) if (!g_spaces[i].used) { s = &g_spaces[i]; break; }
    if (!s) { mmu_stop_if_idle(); return -EMFILE; }
    memset(s, 0, sizeof *s);
    s->vsid = VSID_BASE + (uint32_t)i * VSID_STEP;
    s->pages = pages;
    s->fr = calloc((size_t)pages, sizeof *s->fr);
    s->ro = calloc((size_t)pages, 1);
    if (!s->fr || !s->ro) {
        free(s->fr); free(s->ro);
        memset(s, 0, sizeof *s);
        mmu_stop_if_idle();
        return -ENOMEM;
    }
    _CPU_ISR_Disable(lvl);
    s->used = 1;
    _CPU_ISR_Restore(lvl);
    return i;
}

/* Make sure page p has a frame (not from the handler).  Returns 0 or -errno. */
static int page_ensure(space_t *s, int p)
{
    uint32_t lvl;
    int rc = 0;
    if (s->fr[p]) return 0;
    wii_mmu_maint();
    _CPU_ISR_Disable(lvl);
    if (!s->fr[p] && page_demand(s, p) != 0) rc = -ENOMEM;
    _CPU_ISR_Restore(lvl);
    return rc;
}

/* The caller makes a page private before writing to it through the K0 alias. */
static int page_make_writable(space_t *s, int p)
{
    uint32_t lvl;
    int rc = page_ensure(s, p);
    if (rc < 0) return rc;
    if (s->ro[p]) {
        wii_mmu_maint();
        _CPU_ISR_Disable(lvl);
        if (s->ro[p] && page_cow_break(s, p) != 0) rc = -ENOMEM;
        _CPU_ISR_Restore(lvl);
    }
    return rc;
}

int wii_mmu_cow_enforced(void)
{
    int id, rc, before;
    uint32_t lvl, sr_probe, sr_old;
    space_t *s;
    if (g_cow_state >= 0) return g_cow_state;
    id = wii_mmu_space_new(1);
    if (id < 0) return id;
    s = &g_spaces[id];
    rc = page_ensure(s, 0);
    if (rc < 0) { wii_mmu_space_free(id); return rc; }
    _CPU_ISR_Disable(lvl);
    s->ro[0] = 1;
    map_page(s, 0);
    before = g_cow_breaks;
    sr_probe = sr_of(s);
    sr_old = mfsr1();
    /* One asm block that uses registers only: the caller's stack may itself be a
     * private window, which must not be touched while SR1 points elsewhere. */
    __asm__ volatile(
        "mtsr 1,%1\n\t"
        "isync\n\t"
        "stw %3,0(%0)\n\t"
        "sync\n\t"
        "mtsr 1,%2\n\t"
        "isync\n\t"
        : : "b"(WII_MMU_EA), "r"(sr_probe), "r"(sr_old), "r"(0x55aa55aau) : "memory");
    g_cow_state = (g_cow_breaks != before) ? 1 : 0;   /* a fault means: protection is enforced */
    _CPU_ISR_Restore(lvl);
    wii_mmu_space_free(id);
    return g_cow_state;
}

void wii_mmu_cow_force(int on) { g_cow_state = on ? 1 : -1; }

int wii_mmu_space_fork(int id)
{
    space_t *src;
    int nid, p, cow;
    uint32_t lvl;
    space_t *dst;
    cow = wii_mmu_cow_enforced();
    if (cow < 0) return cow;
    src = get(id);
    if (!src) return -EINVAL;
    nid = wii_mmu_space_new(src->pages);
    if (nid < 0) return nid;
    dst = &g_spaces[nid];
    for (p = 0; p < src->pages; p++) {
        frame_t *f = src->fr[p];
        if (!f) continue;                              /* absent in the parent: absent in the child */
        if (cow) {
            _CPU_ISR_Disable(lvl);
            f->refs++;
            dst->fr[p] = f;
            dst->ro[p] = 1;
            src->ro[p] = 1;
            map_page(src, p);                          /* parent loses write access too */
            map_page(dst, p);
            _CPU_ISR_Restore(lvl);
        } else {
            frame_t *nf;
            wii_mmu_maint();
            _CPU_ISR_Disable(lvl);
            nf = frame_get();
            if (nf) {
                memcpy(nf->mem, f->mem, WII_MMU_PAGE);
                dst->fr[p] = nf;
                map_page(dst, p);
            }
            _CPU_ISR_Restore(lvl);
            if (!nf) { wii_mmu_space_free(nid); return -ENOMEM; }
        }
    }
    return nid;
}

int wii_mmu_space_free(int id)
{
    space_t *s = get(id);
    uint32_t lvl;
    int p;
    if (!s) return -EINVAL;
    if (s->attached) return -EBUSY;
    for (p = 0; p < s->pages; p++) {
        if (!s->fr[p]) continue;
        _CPU_ISR_Disable(lvl);
        pte_set(s->vsid, WII_MMU_EA + (uint32_t)p * WII_MMU_PAGE, 0, 0);
        _CPU_ISR_Restore(lvl);
        frame_put(s->fr[p]);
        s->fr[p] = NULL;
    }
    _CPU_ISR_Disable(lvl);
    s->used = 0;
    _CPU_ISR_Restore(lvl);
    free(s->fr);
    free(s->ro);
    s->fr = NULL; s->ro = NULL;
    mmu_stop_if_idle();
    return 0;
}

int wii_mmu_space_pages(int id)
{
    space_t *s = get(id);
    return s ? s->pages : -EINVAL;
}

static tmap_t *find_thr(KThread *t)
{
    int i;
    for (i = 0; i < MAX_THREADS; i++) if (g_tmap[i].thr == t) return &g_tmap[i];
    return NULL;
}

int wii_mmu_attach(int id)
{
    space_t *s = get(id);
    KThread *me = KThreadGetSelf();
    tmap_t *m;
    uint32_t lvl;
    if (!s) return -EINVAL;
    install_cb();
    wii_mmu_maint();
    _CPU_ISR_Disable(lvl);
    m = find_thr(me);
    if (m) {                                       /* re-attach to another space */
        g_spaces[m->space].attached--;
    } else {
        int i;
        for (i = 0; i < MAX_THREADS; i++) if (!g_tmap[i].thr) { m = &g_tmap[i]; break; }
        if (!m) { _CPU_ISR_Restore(lvl); return -EMFILE; }
        m->thr = me;
    }
    m->space = id;
    s->attached++;
    mtsr1(sr_of(s));                               /* switch now, not at the next switch */
    _CPU_ISR_Restore(lvl);
    return 0;
}

int wii_mmu_detach(void)
{
    tmap_t *m;
    uint32_t lvl;
    _CPU_ISR_Disable(lvl);
    m = find_thr(KThreadGetSelf());
    if (!m) { _CPU_ISR_Restore(lvl); return -ENOENT; }
    g_spaces[m->space].attached--;
    m->thr = NULL;
    mtsr1(g_default_space >= 0 ? sr_of(&g_spaces[g_default_space]) : g_sr1_orig);
    _CPU_ISR_Restore(lvl);
    return 0;
}

/* Threads that are not attached to any space (libogc's own threads, interrupt handlers
 * running on top of them, ...) normally see no window at all.  With a default space
 * they see that one instead: a callback that touches a global of the program then
 * works whatever thread it interrupts (it sees process 1's copy). */
int wii_mmu_set_default(int id)
{
    uint32_t lvl;
    if (id >= 0 && !get(id)) return -EINVAL;
    _CPU_ISR_Disable(lvl);
    g_default_space = id;
    _CPU_ISR_Restore(lvl);
    return 0;
}

int wii_mmu_current(void)
{
    tmap_t *m = find_thr(KThreadGetSelf());
    return m ? m->space : -1;
}

void *wii_mmu_self(void) { return KThreadGetSelf(); }

void wii_mmu_refresh(void) { if (g_active) install_cb(); }

/* Stops every thread attached to space `id` (except `except_thr`) for good: each one is
 * suspended and forgotten, so it never runs again and no longer keeps the space busy.
 * The threads' own memory (stacks, KThread) is NOT freed.  Returns how many were stopped. */
int wii_mmu_suspend_threads(int id, void *except_thr)
{
    int i, n = 0;
    uint32_t lvl;
    if (!get(id)) return -EINVAL;
    for (i = 0; i < MAX_THREADS; i++) {
        KThread *t;
        _CPU_ISR_Disable(lvl);
        t = (g_tmap[i].thr && g_tmap[i].space == id && (void *)g_tmap[i].thr != except_thr)
            ? g_tmap[i].thr : NULL;
        if (t) {
            g_tmap[i].thr = NULL;
            g_spaces[id].attached--;
        }
        _CPU_ISR_Restore(lvl);
        if (t) { KThreadSuspend(t); n++; }
    }
    return n;
}

int wii_mmu_reap(void *thread)
{
    tmap_t *m;
    uint32_t lvl;
    _CPU_ISR_Disable(lvl);
    m = find_thr((KThread *)thread);
    if (!m) { _CPU_ISR_Restore(lvl); return -ENOENT; }
    g_spaces[m->space].attached--;
    m->thr = NULL;
    _CPU_ISR_Restore(lvl);
    return 0;
}

int wii_mmu_rw(int id, unsigned off, void *buf, unsigned n, int write)
{
    space_t *s = get(id);
    unsigned done = 0;
    if (!s) return -EINVAL;
    if (off > (unsigned)s->pages * WII_MMU_PAGE || n > (unsigned)s->pages * WII_MMU_PAGE - off) return -ERANGE;
    while (done < n) {
        unsigned o = off + done, pg = o / WII_MMU_PAGE, po = o % WII_MMU_PAGE;
        unsigned c = WII_MMU_PAGE - po;
        if (c > n - done) c = n - done;
        if (write) {
            int rc = page_make_writable(s, (int)pg);
            if (rc < 0) return rc;
            memcpy(s->fr[pg]->mem + po, (uint8_t *)buf + done, c);
        } else if (s->fr[pg]) {
            /* no cache maintenance needed: the data cache is tagged by physical
             * address, so the K0 view of the frame and the EA view are coherent */
            memcpy((uint8_t *)buf + done, s->fr[pg]->mem + po, c);
        } else {
            memset((uint8_t *)buf + done, 0, c);            /* never touched: reads as zero */
        }
        done += c;
    }
    return (int)n;
}

int wii_mmu_boot(const void *image, unsigned image_size, int pages)
{
    int id = wii_mmu_space_new(pages), rc;
    if (id < 0) return id;
    if (image_size) {
        rc = wii_mmu_rw(id, 0, (void *)image, image_size, 1);
        if (rc < 0) { wii_mmu_space_free(id); return rc; }
    }
    rc = wii_mmu_attach(id);
    if (rc < 0) { wii_mmu_space_free(id); return rc; }
    return id;
}

int wii_mmu_stat(int which)
{
    switch (which) {
    case WII_MMU_STAT_COW_BREAKS: return g_cow_breaks;
    case WII_MMU_STAT_DEMAND:     return g_demand;
    case WII_MMU_STAT_FRAMES:     return g_frames_total;
    case WII_MMU_STAT_LIVE:       return g_frames_live;
    }
    return -EINVAL;
}

#endif /* WII_MMU_OK */
