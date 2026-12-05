/* mmu_cow.c - step 4: copy-on-write fork of a PRIVATE data/heap/stack region.
 *
 * Everything the "process" owns lives in one address space (8 MB at EA 0x10000000):
 *   [0, 1 MB)    .pydata / .pybss  - linked there by cow.ld, image copied in at start-up
 *   [1, 4 MB)    heap              - tiny bump allocator whose state is itself private
 *   [4, 8 MB)    stack             - the process runs on it (like mmu_fork.c)
 * fork() shares all frames copy-on-write (real hardware) or copies them (Dolphin,
 * which does not enforce read-only pages; wii_mmu_cow_enforced() tells which).
 *
 * Checks: initial image is correct, child inherits globals/heap/locals, writes
 * diverge in BOTH directions (also AFTER the fork), allocator state is private.
 * Build: ./build.sh mmu_cow       (cow.ld + ../../dlfcn/wii_mmu.c)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <setjmp.h>
#include <gccore.h>
#include <stdarg.h>
#include <ogc/lwp_watchdog.h>
#include <tuxedo/thread.h>
#include "../../dlfcn/wii_mmu.h"

static void say(const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fputs(buf, stdout);
    fflush(stdout);
    SYS_Report("%s", buf);
}

#define PRIV     __attribute__((section(".pydata")))
#define PRIVBSS  __attribute__((section(".bss.priv")))

#define SPACE_PAGES  2048
#define HEAP_BASE    (WII_MMU_EA + 0x100000u)
#define STACK_TOP    (WII_MMU_EA + (uint32_t)SPACE_PAGES * WII_MMU_PAGE)

extern char __pydata_start[], __pydata_end[], __pydata_load[], __pybss_start[], __pybss_end[];

/* ---- the process's private globals ---------------------------------------- */
PRIV    static int      p_counter = 100;
PRIV    static char     p_name[16] = "parent";
PRIVBSS static int      p_arr[1000];
PRIVBSS static uint32_t p_heap_ptr;

static void *pmalloc(size_t n)                    /* state lives in .bss.priv: private */
{
    void *r;
    n = (n + 15) & ~(size_t)15;
    if (!p_heap_ptr) p_heap_ptr = HEAP_BASE;
    r = (void *)p_heap_ptr;
    p_heap_ptr += n;
    return r;
}

typedef struct node { int v; struct node *next; } node_t;

/* ---- fork (same mechanism as mmu_fork.c) ------------------------------------ */
#define MAXF 4
typedef struct {
    jmp_buf jb;
    int space;
    lwp_t lwp;
    void *kthr;
    volatile int used, exited, status;
} fork_t;
static fork_t forks[MAXF];

static void *child_entry(void *p)
{
    fork_t *f = p;
    wii_mmu_attach(f->space);
    f->kthr = wii_mmu_self();
    longjmp(f->jb, 1);
    return NULL;
}

static int my_fork(void)
{
    int idx = -1, i;
    fork_t *f;
    for (i = 0; i < MAXF; i++) if (!forks[i].used) { idx = i; break; }
    if (idx < 0) return -1;
    f = &forks[idx];
    f->used = 1; f->exited = 0; f->kthr = NULL;
    if (setjmp(f->jb) == 0) {
        f->space = wii_mmu_space_fork(wii_mmu_current());
        if (f->space < 0) { f->used = 0; return -1; }
        LWP_CreateThread(&f->lwp, child_entry, f, NULL, 8192, 64);
        wii_mmu_refresh();
        return idx + 1;
    }
    return 0;
}

static void child_exit(int status)
{
    void *me = wii_mmu_self();
    int i;
    for (i = 0; i < MAXF; i++)
        if (forks[i].used && forks[i].kthr == me) {
            forks[i].status = status;
            forks[i].exited = 1;
            break;
        }
    KThreadExit(status);
    for (;;) ;
}

static int my_wait(int n, int *status)
{
    fork_t *f = &forks[n - 1];
    LWP_JoinThread(f->lwp, NULL);
    wii_mmu_reap(f->kthr);
    wii_mmu_space_free(f->space);
    if (status) *status = f->status;
    f->used = 0;
    return f->exited ? 0 : -1;
}

static void run_on_stack(void (*fn)(void))
{
    uint32_t sp = (STACK_TOP - 64) & ~15u;
    *(volatile uint32_t *)sp = 0;                      /* demand-zero page, end of back-chain */
    __asm__ volatile(
        "mr 14,1\n\t"
        "mr 1,%1\n\t"
        "mtctr %0\n\t"
        "bctrl\n\t"
        "mr 1,14\n\t"
        : : "r"(fn), "r"(sp)
        : "r14", "r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12",
          "lr", "ctr", "cc", "memory",
          "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10",
          "fr11", "fr12", "fr13");
}

/* ---- the test ----------------------------------------------------------------- */
static int fails, checks;
#define CHECK(c, msg) do { int ok_ = (c); checks++; if (!ok_) { say("  FAIL: %s\n", msg); fails++; } } while (0)

/* results and sync flags live in SHARED memory (normal .bss) */
static volatile int child_modified, parent_modified;
static volatile int c_inherit_bad, c_isolated_bad, c_heap_diverged;
static volatile uint32_t c_heap_end;

#define NNODES 500
static int list_sum(node_t *n) { int s = 0; for (; n; n = n->next) s += n->v; return s; }

static int wait_flag(volatile int *flag)
{
    u64 t0 = gettime();
    while (!*flag) {
        LWP_YieldThread();
        if (ticks_to_secs(gettime() - t0) > 10) return 0;
    }
    return 1;
}

static void process_main(void)
{
    volatile int lx = 5;
    node_t *head = NULL;
    int i, S0, pid, st = -1, f0, f1, b0, b1;
    uint32_t heap_before;
    u64 t0, t_fork;

    /* --- the initial image: .pydata copied, .pybss zero ----------------------- */
    CHECK((uint32_t)&p_counter >= WII_MMU_EA && (uint32_t)&p_counter < WII_MMU_EA + 0x100000u,
          ".pydata variable is linked into the window");
    CHECK(p_counter == 100 && strcmp(p_name, "parent") == 0, "initialised private data has its image values");
    for (i = 0; i < 1000; i++) if (p_arr[i]) break;
    CHECK(i == 1000 && p_heap_ptr == 0, ".bss.priv reads as zero");

    /* --- build a list in the private heap ------------------------------------- */
    for (i = 0; i < NNODES; i++) {
        node_t *n = pmalloc(sizeof *n);
        n->v = i; n->next = head; head = n;
    }
    S0 = list_sum(head);
    p_arr[7] = 77;
    heap_before = p_heap_ptr;
    CHECK((uint32_t)head >= HEAP_BASE, "private heap is inside the window");

    f0 = wii_mmu_stat(WII_MMU_STAT_FRAMES);
    b0 = wii_mmu_stat(WII_MMU_STAT_COW_BREAKS);
    t0 = gettime();
    pid = my_fork();
    t_fork = gettime() - t0;

    if (pid == 0) {
        /* ------------------------------ child ------------------------------- */
        c_inherit_bad = !(p_counter == 100 && strcmp(p_name, "parent") == 0 && p_arr[7] == 77 &&
                          list_sum(head) == S0 && lx == 5 && p_heap_ptr == heap_before);
        p_counter = 200;
        strcpy(p_name, "child");
        p_arr[7] = 1;
        { node_t *n; for (n = head; n; n = n->next) n->v *= 2; }
        lx = 6;
        { node_t *n = pmalloc(sizeof *n); n->v = 0; n->next = head; head = n; }
        c_heap_end = p_heap_ptr;
        child_modified = 1;
        if (!wait_flag(&parent_modified)) child_exit(99);
        /* the parent has written meanwhile: none of that may be visible here */
        c_isolated_bad = !(p_counter == 200 && strcmp(p_name, "child") == 0 && p_arr[7] == 1 &&
                           list_sum(head) == 2 * S0 && lx == 6);
        child_exit(22);
    }

    /* -------------------------------- parent -------------------------------- */
    f1 = wii_mmu_stat(WII_MMU_STAT_FRAMES);
    if (!wait_flag(&child_modified)) { say("  child never signalled\n"); fails++; }
    CHECK(p_counter == 100 && strcmp(p_name, "parent") == 0, "parent's private data is unchanged by the child");
    CHECK(p_arr[7] == 77, "parent's .bss.priv unchanged by the child");
    CHECK(list_sum(head) == S0 && lx == 5, "parent's heap list and stack local unchanged by the child");
    CHECK(p_heap_ptr == heap_before, "allocator state is private (child's pmalloc did not move the parent's)");
    p_counter = 300;
    p_arr[7] = 9;
    { node_t *n; for (n = head; n; n = n->next) n->v += 1000; }
    parent_modified = 1;

    my_wait(pid, &st);
    b1 = wii_mmu_stat(WII_MMU_STAT_COW_BREAKS);
    CHECK(st == 22, "child exit status");
    CHECK(!c_inherit_bad, "child inherited all values at fork time");
    CHECK(!c_isolated_bad, "child never saw the parent's later writes");
    CHECK(c_heap_end > heap_before, "child's allocation moved its own heap pointer");
    CHECK(p_counter == 300 && p_arr[7] == 9 && list_sum(head) == S0 + NNODES * 1000, "parent's own writes are intact");

    say("  COW %s: fork took %u us, %d new frames at fork, %d COW breaks, %d demand faults\n",
        wii_mmu_cow_enforced() ? "ENFORCED" : "not enforced (eager copy)",
        (unsigned)ticks_to_microsecs(t_fork), f1 - f0, b1 - b0, wii_mmu_stat(WII_MMU_STAT_DEMAND));
    if (wii_mmu_cow_enforced()) {
        CHECK(f1 - f0 <= 4, "COW fork allocates (almost) no frames");
        CHECK(b1 - b0 >= 4, "writes after the fork were resolved by COW breaks");
    }
}

/* Bookkeeping of the shared frames, tested through wii_mmu_rw() only, so it also runs
 * in Dolphin (COW is forced; nothing writes through the EA to a shared page). */
static void test_cow_bookkeeping(void)
{
    enum { NP = 10 };
    uint8_t pat[WII_MMU_PAGE], buf[WII_MMU_PAGE];
    int a, b, p, live0, tot0, br0, ok = 1;

    wii_mmu_cow_force(1);
    live0 = wii_mmu_stat(WII_MMU_STAT_LIVE);
    a = wii_mmu_space_new(NP);
    for (p = 0; p < NP; p++) {
        memset(pat, 0x10 + p, sizeof pat);
        if (wii_mmu_rw(a, (unsigned)p * WII_MMU_PAGE, pat, sizeof pat, 1) < 0) ok = 0;
    }
    CHECK(ok && wii_mmu_stat(WII_MMU_STAT_LIVE) - live0 == NP, "bk: 10 pages written -> 10 live frames");

    tot0 = wii_mmu_stat(WII_MMU_STAT_FRAMES);
    br0 = wii_mmu_stat(WII_MMU_STAT_COW_BREAKS);
    b = wii_mmu_space_fork(a);
    CHECK(b >= 0 && wii_mmu_stat(WII_MMU_STAT_FRAMES) == tot0 && wii_mmu_stat(WII_MMU_STAT_LIVE) - live0 == NP,
          "bk: COW fork shares all frames (no new frame)");
    wii_mmu_rw(b, 3 * WII_MMU_PAGE, buf, sizeof buf, 0);
    CHECK(buf[0] == 0x13 && buf[WII_MMU_PAGE - 1] == 0x13, "bk: child reads the parent's data");

    memset(pat, 0xaa, sizeof pat);
    wii_mmu_rw(a, 3 * WII_MMU_PAGE, pat, sizeof pat, 1);                 /* parent writes page 3 */
    CHECK(wii_mmu_stat(WII_MMU_STAT_COW_BREAKS) - br0 == 1 && wii_mmu_stat(WII_MMU_STAT_LIVE) - live0 == NP + 1,
          "bk: parent's write copies exactly one page");
    wii_mmu_rw(b, 3 * WII_MMU_PAGE, buf, sizeof buf, 0);
    CHECK(buf[10] == 0x13, "bk: child still sees the old page 3");
    wii_mmu_rw(a, 3 * WII_MMU_PAGE, buf, sizeof buf, 0);
    CHECK(buf[10] == 0xaa, "bk: parent sees its own page 3");

    memset(pat, 0xbb, sizeof pat);
    wii_mmu_rw(b, 3 * WII_MMU_PAGE, pat, sizeof pat, 1);                 /* child = last owner of the old frame */
    CHECK(wii_mmu_stat(WII_MMU_STAT_LIVE) - live0 == NP + 1, "bk: last owner takes the frame over without copying");
    memset(pat, 0xcc, sizeof pat);
    wii_mmu_rw(b, 5 * WII_MMU_PAGE + 100, pat, 8, 1);                    /* partial write into a shared page */
    wii_mmu_rw(a, 5 * WII_MMU_PAGE, buf, sizeof buf, 0);
    CHECK(buf[100] == 0x15, "bk: partial write to a shared page does not leak into the parent");

    wii_mmu_space_free(b);                                               /* drops the child's references */
    wii_mmu_space_free(a);
    CHECK(wii_mmu_stat(WII_MMU_STAT_LIVE) == live0, "bk: freeing both spaces releases every frame");
    wii_mmu_cow_force(0);                                                /* back to the real probe */
}

static void *parent_thread(void *arg)
{
    unsigned img = (unsigned)(__pydata_end - __pydata_start);
    int sp;
    (void)arg;
    say("  image: %u bytes at %p (load %p), pybss %u bytes\n", img, __pydata_start, __pydata_load,
        (unsigned)(__pybss_end - __pybss_start));
    test_cow_bookkeeping();
    sp = wii_mmu_boot(__pydata_load, img, SPACE_PAGES);       /* creates, fills and attaches */
    if (sp < 0) { say("wii_mmu_boot failed: %d\n", sp); fails++; return NULL; }
    run_on_stack(process_main);
    wii_mmu_detach();
    wii_mmu_space_free(sp);
    return NULL;
}

int main(void)
{
    lwp_t t;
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
    say("\n=== MMU PoC 4: copy-on-write fork of private data/heap/stack ===\n");
    if (!wii_mmu_available()) { say("not supported by this libogc\n"); return 1; }

    LWP_CreateThread(&t, parent_thread, NULL, NULL, 16384, 64);
    wii_mmu_refresh();
    LWP_JoinThread(t, NULL);

    say("\n%s: %d of %d checks ok\n", fails ? "RESULT: FAIL" : "RESULT: PASS", checks - fails, checks);
    say("Returning in 15 seconds...\n");
    {
        u64 t0 = gettime();
        while (ticks_to_secs(gettime() - t0) < 15) VIDEO_WaitVSync();
    }
    return fails != 0;
}
