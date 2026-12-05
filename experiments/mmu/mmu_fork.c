/* mmu_fork.c - step 3: fork() that returns twice, on a PRIVATE STACK.
 *
 * The "process" runs on a stack that lives in its private address space (window at
 * EA 0x10000000, see dlfcn/wii_mmu.c).  fork():
 *   1. setjmp() captures registers (incl. the stack pointer, which points into the
 *      window),
 *   2. the whole window is copied into a new address space (the child's stack),
 *   3. a new thread attaches to that space and longjmp()s into the saved context.
 * The child therefore continues INSIDE the same function, on a copy of the stack that
 * sits at the SAME addresses, and returns 0 from fork(); the parent returns the
 * child's number.  Nothing else is copied (globals/heap stay shared) - this is only
 * the stack half of a real fork.
 *
 * Tests: locals and pointers to locals survive, frames deep in the call chain are
 * intact on both sides, writes diverge, a child can fork again (grandchild).
 * Build: ./build.sh mmu_fork     (links ../../dlfcn/wii_mmu.c)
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

#define STACK_TOP (WII_MMU_EA + WII_MMU_MAX_PAGES * WII_MMU_PAGE)

/* ---- fork --------------------------------------------------------------- */
#define MAXF 8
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
    wii_mmu_attach(f->space);          /* now our stack (same EA) is the copy */
    f->kthr = wii_mmu_self();
    longjmp(f->jb, 1);                 /* continue inside my_fork() */
    return NULL;
}

/* Returns the child's number (>= 1) in the parent and 0 in the child. */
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

/* Ends the calling child; never returns.  Must not detach first: the thread is
 * still running on its private stack. */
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

/* ---- run a function on the private stack ---------------------------------- */
static void run_on_stack(void (*fn)(void))
{
    uint32_t sp = (STACK_TOP - 64) & ~15u;
    *(volatile uint32_t *)sp = 0;                      /* end of back-chain */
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

/* ---- the test ------------------------------------------------------------- */
static int fails, checks;
#define CHECK(c, msg) do { int ok_ = (c); checks++; if (!ok_) { say("  FAIL: %s\n", msg); fails++; } } while (0)

/* results written by the children into SHARED memory (globals) */
static volatile uint32_t child_addr_x, parent_addr_x;
static volatile int child_x_before, child_x_after, child_frames_bad, parent_frames_bad;
static volatile int grand_x_after, grand_frames_bad, child_saw_grand_x;

/* Recurse a few frames (each with a recognisable local), fork at the bottom and
 * verify every frame again while returning, on BOTH sides. */
static int fork_deep(int depth, volatile int *px)
{
    volatile int mine = 0x1000 + depth * 7;
    volatile int pad[8];
    int i, pid;
    for (i = 0; i < 8; i++) pad[i] = mine + i;
    if (depth < 4) {
        pid = fork_deep(depth + 1, px);
    } else {
        pid = my_fork();
        if (pid == 0) {                        /* child: diverge the parent's local */
            child_addr_x = (uint32_t)px;
            child_x_before = *px;
            *px = 1042;
            child_x_after = *px;
        }
    }
    {
        volatile int *b = (pid == 0) ? &child_frames_bad : &parent_frames_bad;
        for (i = 0; i < 8; i++) if (pad[i] != mine + i) (*b)++;
    }
    return pid;
}

static void process_main(void)
{
    volatile int x = 42;
    int pid;

    parent_addr_x = (uint32_t)&x;
    pid = fork_deep(0, &x);                        /* both sides come back here */
    if (pid == 0) {
        /* ------------------------------ child ------------------------------ */
        int gpid;
        gpid = my_fork();                          /* child forks a grandchild */
        if (gpid == 0) {
            x = 3000;
            grand_x_after = x;
            child_exit(33);
        }
        {
            int st = -1;
            my_wait(gpid, &st);
            child_saw_grand_x = x;                 /* must still be 1042       */
            CHECK(st == 33, "grandchild status");
        }
        child_exit(22);
    }

    /* -------------------------------- parent -------------------------------- */
    {
        int st = -1;
        int r = my_wait(pid, &st);
        CHECK(r == 0 && st == 22, "child exited with status 22");
    }
    CHECK(x == 42, "parent's x is unchanged by the child");
    CHECK(child_addr_x == parent_addr_x, "child saw the SAME address for x");
    CHECK(child_x_before == 42, "child inherited x == 42 at fork time");
    CHECK(child_x_after == 1042, "child's own write is visible to the child");
    CHECK(child_frames_bad == 0, "all 5 stack frames intact (child side)");
    CHECK(parent_frames_bad == 0, "all 5 stack frames intact (parent side)");
    CHECK(child_saw_grand_x == 1042, "grandchild's write did not touch the child");
    CHECK(grand_x_after == 3000, "grandchild's own write");
    CHECK(x == 42, "parent's x still 42 at the end");
}

static void *parent_thread(void *arg)
{
    int sp = wii_mmu_space_new(WII_MMU_MAX_PAGES);
    (void)arg;
    if (sp < 0) { say("space_new failed: %d\n", sp); fails++; return NULL; }
    wii_mmu_attach(sp);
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
    say("\n=== MMU PoC 3: fork() on a private stack ===\n");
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
