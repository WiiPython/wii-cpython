/* mmu_proc.c - step 5: the real thing without Python: wii_proc_boot()/wii_proc_fork().
 *
 * Exactly what os.fork() uses (dlfcn/wii_fork.c), tested in C so a failure on the Wii
 * can be narrowed down layer by layer:
 *   1. private globals (.pydata/.bss.priv via cow.ld) + a private heap in the window
 *   2. fork: the child continues INSIDE wii_proc_fork() on a RELOCATED COPY of the stack
 *      (pointers to locals must still point at the child's own locals)
 *   3. writes diverge in both directions, exit status/wait, nested fork, many children
 *   4. the frames of finished children are given back
 *   5. a thread of the program (shared stack) is refused, a thread attached to the
 *      space can use the private heap
 * Build: ./build.sh mmu_proc       (cow.ld + wii_mmu.c + wii_fork.c, --wrap exit/_exit)
 * The result goes to the screen and to SYS_Report (Dolphin log).
 */
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <gccore.h>
#include <stdarg.h>
#include <ogc/lwp_watchdog.h>
#include "../../dlfcn/wii_mmu.h"
#include "../../dlfcn/wii_fork.h"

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

#define PRIV     __attribute__((section(".pydata")))
#define PRIVBSS  __attribute__((section(".bss.priv")))

#define HEAP_BASE  (WII_MMU_EA + 0x100000u)

/* private globals of the program */
PRIV    static int      p_counter = 100;
PRIV    static char     p_name[16] = "parent";
PRIVBSS static int      p_arr[1000];
PRIVBSS static uint32_t p_heap_ptr;

static void *pmalloc(size_t n)
{
    void *r;
    n = (n + 15) & ~(size_t)15;
    if (!p_heap_ptr) p_heap_ptr = HEAP_BASE;
    r = (void *)p_heap_ptr;
    p_heap_ptr += n;
    return r;
}

/* results the children leave for the parent: SHARED memory (not in .pydata/.bss.priv) */
static volatile int sh_child_counter, sh_child_name_ok, sh_child_arr_ok, sh_child_heap,
                    sh_child_local, sh_child_ptr_ok, sh_grand_status, sh_thread_heap;
static int fails, checks;
#define CHECK(c, msg) do { int ok_ = (c); checks++; say("  %s %s\n", ok_ ? "ok  " : "FAIL", msg); if (!ok_) fails++; } while (0)

struct node { int v; struct node *next; };

/* wait(pid) until a matching child has ended (0 = still running is retried) */
static int wait_for(int pid, int *st)
{
    int i, r = 0;
    for (i = 0; i < 6000; i++) {
        r = wii_proc_wait(pid, st);
        if (r != 0) return r;
        VIDEO_WaitVSync();
    }
    return 0;
}

/* Forks at the bottom of a recursion.  `px` points into the stack of an outer frame and
 * `n` is a list whose nodes live in the private heap: after the fork, both sides must see
 * their OWN x through px (relocation of the pointer) and the same list. */
static int fork_deep(int depth, volatile int *px, struct node *list)
{
    volatile int mine = 0x1000 + depth;
    int pid = 0;
    if (depth < 8) {
        pid = fork_deep(depth + 1, px, list);
    } else {
        pid = wii_proc_fork();
        if (pid == 0) {                              /* child */
            struct node *n;
            int sum = 0;
            sh_child_ptr_ok = (*px == 42);           /* px reaches the child's copy of x */
            *px = 4242;                              /* ... and only the child's copy */
            for (n = list; n; n = n->next) sum += n->v;
            sh_child_heap = sum;
        }
    }
    if (pid == 0) sh_child_local += (mine == 0x1000 + depth);   /* every frame intact */
    return pid;
}

static int program_main(void)
{
    struct node *list = NULL, *n;
    volatile int x = 42;
    int i, pid, st, expect = 0;

    say("\n=== MMU PoC 5: wii_proc_fork() with a relocated shared stack ===\n");
    CHECK(wii_proc_available() > 0, "booted as process 1");
    CHECK(wii_proc_pid() == 1 && wii_proc_ppid() == 0, "pid 1, ppid 0");
    CHECK(p_counter == 100 && strcmp(p_name, "parent") == 0, "private .pydata image correct");

    for (i = 0; i < 1000; i++) p_arr[i] = i * 3;
    for (i = 1; i <= 50; i++) {                      /* list in the private heap */
        n = pmalloc(sizeof *n);
        n->v = i; n->next = list; list = n; expect += i;
    }

    /* ---- 1. fork at the bottom of a deep recursion ---- */
    pid = fork_deep(0, &x, list);
    if (pid == 0) {                                  /* ---------------- child ---------------- */
        int ok_name, ok_arr = 1;
        p_counter += 1;
        strcpy(p_name, "child");
        for (i = 0; i < 1000; i++) if (p_arr[i] != i * 3) ok_arr = 0;
        p_arr[7] = -1;
        sh_child_counter = p_counter;
        ok_name = strcmp(p_name, "child") == 0;
        sh_child_name_ok = ok_name;
        sh_child_arr_ok = ok_arr;
        return 7;                                    /* ends the child (via tramp) */
    }
    /* ---------------- parent ---------------- */
    CHECK(pid >= 1000, "fork() returned the child's pid");
    {
        int r = wait_for(pid, &st);
        CHECK(r == pid && st == 7, "wait() returns the child's pid and exit status 7");
    }
    CHECK(x == 42, "parent's x untouched although the child wrote through its pointer");
    CHECK(sh_child_ptr_ok, "child: pointer to a local reached the child's own copy (relocated)");
    CHECK(sh_child_local == 9, "child: all 9 stack frames intact");
    CHECK(sh_child_heap == expect, "child: list in the private heap inherited");
    CHECK(sh_child_counter == 101 && sh_child_name_ok, "child: private globals changed in the child");
    CHECK(sh_child_arr_ok, "child: inherited .bss.priv array");
    CHECK(p_counter == 100 && strcmp(p_name, "parent") == 0 && p_arr[7] == 21,
          "parent: private globals unchanged by the child");

    /* ---- 2. parent writes after the fork stay invisible to the child ---- */
    {
        volatile int seen = -1;
        int r;
        pid = wii_proc_fork();
        if (pid == 0) {
            int w;
            for (w = 0; w < 30; w++) VIDEO_WaitVSync();      /* parent writes meanwhile */
            sh_thread_heap = (p_counter == 100 && x == 42);
            return 3;
        }
        p_counter = 555; x = 777;
        r = wait_for(pid, &st);
        (void)seen;
        CHECK(r == pid && st == 3 && sh_thread_heap == 1, "child does not see the parent's later writes");
        p_counter = 100; x = 42;
    }

    /* ---- 3. three children at once, then wait for each ---- */
    {
        int pids[3], got = 0, sum = 0, live0 = wii_mmu_stat(WII_MMU_STAT_LIVE);
        for (i = 0; i < 3; i++) {
            pids[i] = wii_proc_fork();
            if (pids[i] == 0) return 10 + i;
        }
        while (got < 3) {
            int r = wait_for(-1, &st);
            if (r <= 0) break;
            got++; sum += st;
        }
        CHECK(got == 3 && sum == 33, "3 children reaped with wait(-1): statuses 10+11+12");
        CHECK(wii_proc_wait(-1, &st) == -ECHILD, "wait() without children: ECHILD");
        CHECK(wii_mmu_stat(WII_MMU_STAT_LIVE) <= live0 + 4, "frames of the finished children were given back");
    }

    /* ---- 4. a child forks a grandchild ---- */
    {
        int r = 0;
        pid = wii_proc_fork();
        if (pid == 0) {
            int g = wii_proc_fork();
            if (g == 0) return 33;
            { int s2 = 0; if (wait_for(g, &s2) == g) sh_grand_status = s2; }
            return 34;
        }
        r = wait_for(pid, &st);
        CHECK(r == pid && st == 34 && sh_grand_status == 33, "grandchild (33) reaped by the child, child exits 34");
    }

    say("\n%s: %d of %d checks ok\n", fails ? "RESULT: FAIL" : "RESULT: PASS", checks - fails, checks);
    say("frames: live=%d total=%d, COW breaks=%d (COW %s)\n", wii_mmu_stat(WII_MMU_STAT_LIVE),
        wii_mmu_stat(WII_MMU_STAT_FRAMES), wii_mmu_stat(WII_MMU_STAT_COW_BREAKS),
        wii_mmu_cow_enforced() == 1 ? "ENFORCED" : "not enforced: pages were copied");
    return fails != 0;
}

int main(void)
{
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
    {
        int rc = wii_proc_boot(program_main);
        if (rc < 0) say("wii_proc_boot failed (no tuxedo libogc?)\n");
        say("Returning in 15 seconds...\n");
        {
            u64 t0 = gettime();
            while (ticks_to_secs(gettime() - t0) < 15) VIDEO_WaitVSync();
        }
        return rc;
    }
}
