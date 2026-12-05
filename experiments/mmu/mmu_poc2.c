/* mmu_poc2.c - step 2: one address space PER THREAD, switched by the scheduler.
 *
 * Builds on mmu_poc.c.  Segment 1 (EA 0x10000000) is translated through our own page
 * table.  Every LWP thread gets its own VSID and its own physical frame behind the
 * SAME effective address.  libogc's (tuxedo) thread-switch callback loads segment
 * register 1 for the thread that is about to run, so the threads can interleave
 * freely (yield / sleep) and each one still sees only its own memory.
 *
 *   Test E: two threads write their own pattern to *EA, yield/sleep in between and
 *           verify the pattern after every switch.
 *   Test F: "fork" - the parent's frame is copied into a new thread's frame, the
 *           child starts with the parent's data and diverges afterwards.
 *
 * Needs libogc with tuxedo/thread.h (KThreadSetSwitchCallback).  Written from the
 * PowerPC 750CL manual only.  Build: ./build.sh mmu_poc2
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <malloc.h>
#include <unistd.h>
#include <gccore.h>
#include <stdarg.h>
#include <ogc/lwp_watchdog.h>
#include <tuxedo/thread.h>

static void say(const char *fmt, ...)
{
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fputs(buf, stdout);
    fflush(stdout);
    SYS_Report("%s", buf);
}
#define printf say

#define EA          0x10000000u
#define HTAB_SIZE   0x10000u
#define PHYS(p)     ((uint32_t)(p) & 0x3fffffffu)

static uint8_t *htab;

static inline void sync_(void)  { __asm__ volatile("sync" ::: "memory"); }
static inline void isync_(void) { __asm__ volatile("isync" ::: "memory"); }
static inline void tlbie_(uint32_t ea) { __asm__ volatile("tlbie %0" :: "r"(ea) : "memory"); }
static inline uint32_t mfsr1(void) { uint32_t v; __asm__ volatile("mfsr %0,1" : "=r"(v)); return v; }
static inline void mtsr1(uint32_t v) { __asm__ volatile("mtsr 1,%0" :: "r"(v) : "memory"); isync_(); }
#define MFSPR(n, out) __asm__ volatile("mfspr %0," #n : "=r"(out))

static uint32_t *pteg_of(uint32_t vsid, uint32_t ea)
{
    uint32_t hash = (vsid & 0x7ffffu) ^ ((ea >> 12) & 0xffffu);
    return (uint32_t *)(htab + (hash & 0x3ffu) * 64);
}

static uint32_t pte_w0(uint32_t vsid, uint32_t ea)
{
    return 0x80000000u | (vsid << 7) | ((ea >> 22) & 0x3f);
}

static void pte_set(uint32_t vsid, uint32_t ea, uint32_t phys, int pp)
{
    uint32_t *g = pteg_of(vsid, ea);
    uint32_t w0 = pte_w0(vsid, ea);
    int i, slot = -1;
    for (i = 0; i < 8; i++) {
        if (g[i * 2] == w0) { slot = i; break; }
        if (slot < 0 && !(g[i * 2] & 0x80000000u)) slot = i;
    }
    if (slot < 0) { printf("PTEG full\n"); return; }
    g[slot * 2] = 0;
    sync_();
    tlbie_(ea); sync_();
    g[slot * 2 + 1] = (phys & ~0xfffu) | (1u << 8) | (1u << 7) | (uint32_t)pp;
    sync_();
    g[slot * 2] = w0;
    DCFlushRange(g, 64);
    sync_(); isync_();
}

/* --- per-thread address spaces ---------------------------------------------- */
#define MAXT 4
typedef struct {
    KThread *thr;          /* which scheduler thread owns this space (NULL = free) */
    uint32_t vsid;
    uint8_t *page;         /* physical frame behind EA                             */
} space_t;

static space_t spaces[MAXT];
static uint32_t sr1_orig;
static volatile uint32_t switches;
static KThreadSwitchCb prev_cb;

/* Called by the scheduler for every thread switch (interrupts are off).  Keep it
 * short: no printing, no allocation. */
static KThread *switch_cb(KThread *next)
{
    uint32_t sr = sr1_orig;
    int i;
    for (i = 0; i < MAXT; i++)
        if (spaces[i].thr == next) { sr = spaces[i].vsid | (1u << 30); break; }
    if (mfsr1() != sr) mtsr1(sr);
    switches++;
    return prev_cb ? prev_cb(next) : next;   /* keep libogc's own callback (time slicing) */
}

/* libogc (re)sets the callback slot itself, e.g. when threads are created, so
 * install ours (chained to whatever is there) after every thread creation. */
static void install_cb(void)
{
    if (__ppc_thread_switch_cb != switch_cb) {
        prev_cb = __ppc_thread_switch_cb;
        KThreadSetSwitchCallback(switch_cb);
    }
}

static space_t *space_new(uint32_t vsid)
{
    int i;
    for (i = 0; i < MAXT; i++) {
        if (!spaces[i].thr && !spaces[i].page) {
            space_t *s = &spaces[i];
            s->vsid = vsid;
            s->page = memalign(4096, 4096);
            memset(s->page, 0, 4096);
            DCFlushRange(s->page, 4096);
            pte_set(vsid, EA, PHYS(s->page), 2);
            return s;
        }
    }
    return NULL;
}

static volatile uint32_t *const P = (volatile uint32_t *)EA;
static int fails, checks;
#define CHECK(c, msg) do { int ok_ = (c); checks++; if (!ok_) { printf("  FAIL: %s\n", msg); fails++; } } while (0)

/* --- Test E: two threads, same EA, own data -------------------------------- */
typedef struct { space_t *s; uint32_t base; volatile int bad; volatile int done; } warg_t;

static void *worker(void *p)
{
    warg_t *a = p;
    int i;
    a->s->thr = KThreadGetSelf();             /* from now on the scheduler maps our space */
    mtsr1(a->s->vsid | (1u << 30));           /* ... and switch now: a yield may not switch */
    for (i = 0; i < 300; i++) {
        *P = a->base + i;
        if (i & 1) usleep(500); else LWP_YieldThread();
        if (*P != a->base + i) a->bad++;
    }
    a->done = 1;
    return NULL;
}

/* --- Test F: fork = copy the frame into a new thread's space ---------------- */
static volatile uint32_t child_seen, child_after, parent_after;
static volatile int child_done;

static void *child_fn(void *p)
{
    space_t *s = p;
    s->thr = KThreadGetSelf();
    mtsr1(s->vsid | (1u << 30));
    child_seen = *P;                          /* data inherited from the parent */
    *P = 0xC0C0C0C0u;                         /* diverge                        */
    LWP_YieldThread();
    child_after = *P;
    child_done = 1;
    return NULL;
}

int main(void)
{
    uint32_t sdr1, v, i;
    lwp_t t1, t2, t3;
    warg_t a1, a2;

    VIDEO_Init();
    {
        GXRModeObj *rmode = VIDEO_GetPreferredMode(NULL);
        void *xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
        VIDEO_Configure(rmode);
        VIDEO_ClearFrameBuffer(rmode, xfb, COLOR_BLACK);
        CON_Init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
        VIDEO_SetNextFramebuffer(xfb);
        VIDEO_SetBlack(false);
        VIDEO_Flush();
        VIDEO_WaitVSync();
        if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
    }
    printf("\n=== MMU PoC 2: address space per thread ===\n");
    MFSPR(25, sdr1);
    sr1_orig = mfsr1();

    htab = memalign(HTAB_SIZE, HTAB_SIZE);
    memset(htab, 0, HTAB_SIZE);
    DCFlushRange(htab, HTAB_SIZE);
    v = PHYS(htab) & 0xffff0000u;
    __asm__ volatile("mtspr 25,%0" :: "r"(v));
    sync_(); isync_();
    for (i = 0; i < 64; i++) tlbie_(i << 12);
    sync_(); isync_();

    printf("Test E: two threads, same address, own memory\n");
    a1.s = space_new(0x100); a1.base = 0x10000000u; a1.bad = 0; a1.done = 0;
    a2.s = space_new(0x200); a2.base = 0x20000000u; a2.bad = 0; a2.done = 0;
    LWP_CreateThread(&t1, worker, &a1, NULL, 16384, 64);
    LWP_CreateThread(&t2, worker, &a2, NULL, 16384, 64);
    install_cb();
    LWP_JoinThread(t1, NULL);
    LWP_JoinThread(t2, NULL);
    a1.s->thr = NULL; a2.s->thr = NULL;
    CHECK(a1.done && a2.done, "both threads finished");
    CHECK(a1.bad == 0, "thread 1 never saw foreign data");
    CHECK(a2.bad == 0, "thread 2 never saw foreign data");
    CHECK(*(volatile uint32_t *)a1.s->page == a1.base + 299, "thread 1 data is in its own frame");
    CHECK(*(volatile uint32_t *)a2.s->page == a2.base + 299, "thread 2 data is in its own frame");
    CHECK(mfsr1() == sr1_orig, "main thread runs with the original SR1 again");
    CHECK(switches > 100, "the scheduler callback ran for many switches");

    printf("Test F: fork = copy the frame, child diverges\n");
    {
        space_t *par = space_new(0x300), *kid = space_new(0x400);
        *(volatile uint32_t *)par->page = 0x77770000u;      /* parent memory (physical) */
        memcpy(kid->page, par->page, 4096);                 /* the fork                  */
        DCFlushRange(kid->page, 4096);
        child_done = 0;
        LWP_CreateThread(&t3, child_fn, kid, NULL, 16384, 64);
        install_cb();
        LWP_JoinThread(t3, NULL);
        kid->thr = NULL;
        CHECK(child_done, "child ran");
        CHECK(child_seen == 0x77770000u, "child sees the parent's data after fork");
        CHECK(child_after == 0xC0C0C0C0u, "child sees its own write");
        parent_after = *(volatile uint32_t *)par->page;
        CHECK(parent_after == 0x77770000u, "parent frame unaffected by the child");
    }

    printf("\n%s: %d of %d checks ok, %lu switches\n",
           fails ? "RESULT: FAIL" : "RESULT: PASS", checks - fails, checks, (unsigned long)switches);

    KThreadSetSwitchCallback(prev_cb);
    mtsr1(sr1_orig);
    __asm__ volatile("mtspr 25,%0" :: "r"(sdr1));
    sync_(); isync_();
    for (i = 0; i < 64; i++) tlbie_(i << 12);
    sync_(); isync_();
    printf("Returning in 15 seconds...\n");
    {
        u64 t0 = gettime();
        while (ticks_to_secs(gettime() - t0) < 15) VIDEO_WaitVSync();
    }
    return fails != 0;
}
