/* wii_fork.c - emulated processes with a real fork(), see wii_fork.h.
 *
 * What a process is: an address space (wii_mmu) that holds the program's private data
 * and heap, plus the thread(s) attached to it.  The C STACK stays in shared memory:
 * libogc hands stack addresses to IOS (DMA, STACK_ALIGN buffers), and IOS only knows
 * physical addresses, so a stack inside the private window would make every SD/USB/
 * network call fail.
 *
 * How fork() works:
 *   1. setjmp() captures the registers of the calling thread,
 *   2. the whole address space is duplicated copy-on-write (wii_mmu_space_fork),
 *   3. the live part of the calling thread's stack is copied to a new block and
 *      RELOCATED: every word that points into the old stack is moved by the offset
 *      between the two blocks (frame back-chain, pointers to locals, saved registers,
 *      and the saved registers in the jmp_buf),
 *   4. a new thread attaches to the copy and longjmp()s into the relocated context.
 * The child therefore continues inside fork() on its own stack and returns 0.  (A
 * word that merely looks like a stack address would be moved by mistake; the stack
 * block lies in the shared heap, far from anything else.)
 *
 * Everything in this file (process table, hooks) lives in SHARED memory on purpose:
 * it is what the processes use to find each other.
 */
#include <errno.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <signal.h>
#include "wii_mmu.h"
#include "wii_fork.h"
#include "wii_pipe.h"

#if __has_include(<tuxedo/thread.h>) && __has_include(<tuxedo/ppc/exception.h>)
#  define WII_FORK_OK 1
#endif

extern void __real_exit(int status) __attribute__((noreturn));
extern void __real__exit(int status) __attribute__((noreturn));

#ifndef WII_FORK_OK

int wii_proc_available(void) { return -ENOSYS; }
int wii_proc_boot(int (*entry)(void)) { (void)entry; return -1; }
int wii_proc_pid(void) { return 1; }
int wii_proc_ppid(void) { return 0; }
int wii_proc_is_child(void) { return 0; }
int wii_proc_fork(void) { return -ENOSYS; }
int wii_proc_wait(int pid, int *status) { (void)pid; (void)status; return -ECHILD; }
int wii_proc_wait_ex(int pid, int *status, int *termsig) { (void)pid; (void)status; (void)termsig; return -ECHILD; }
int wii_proc_kill(int pid, int sig) { (void)pid; (void)sig; return -ESRCH; }
int wii_proc_take_signal(void) { return 0; }
int wii_proc_is_dead(void) { return 0; }
void wii_proc_die(int sig) { (void)sig; }
void wii_proc_exit(int status) { (void)status; }
void wii_fork_set_hooks(void (*a)(void), void (*b)(void), void (*c)(void)) { (void)a; (void)b; (void)c; }
int wii_proc_nchildren(void) { return 0; }
long wii_proc_stack_delta(void) { return 0; }
int __wrap_fork(void) { errno = ENOSYS; return -1; }
void __wrap_exit(int status) { __real_exit(status); }
void __wrap__exit(int status) { __real__exit(status); }

#else /* tuxedo-based libogc */

#include <gccore.h>
#include <ogc/machine/processor.h>
#include <tuxedo/thread.h>

#define MAXP        8                   /* process 1 + 7 children (= WII_MMU_MAX_SPACES - 1) */
#define PID_FIRST   1000                /* forked pids; _wii_proc.py hands out 101.. itself  */
#define CHILD_STACK 0x30000u            /* stack block of a forked process (192 KB)          */
#define BOOT_STACK  8192u               /* stack of the thread that starts the child         */

typedef struct {
    int used;
    volatile int zombie;
    int pid, ppid, space;
    lwp_t lwp;
    void *kthr;                         /* KThread of the thread that started the process */
    uint8_t *stack;                     /* malloc'd block with the copied stack (children) */
    uint32_t stack_hi;                  /* top of that stack (0 = the thread's own stack)  */
    long delta;                         /* child stack address - parent stack address      */
    int status;                         /* exit status 0..255                              */
    int term_sig;                       /* != 0: ended by this signal                      */
    volatile int pending_sig;           /* signal waiting for the process's watcher thread */
    int killed;                         /* main thread was suspended, must not be joined   */
    jmp_buf jb;                         /* relocated context of the forking thread         */
} proc_t;

static proc_t g_procs[MAXP];
static int g_next_pid = PID_FIRST;
static int g_booted;
static int (*g_entry)(void);
static volatile int g_root_rc;
static void (*g_prepare)(void), (*g_child)(void), (*g_parent)(void);

extern char __pydata_load[] __attribute__((weak));
extern char __pydata_start[] __attribute__((weak));
extern char __pydata_end[] __attribute__((weak));

/* ---- table ------------------------------------------------------------------ */
static proc_t *cur(void)
{
    int sp = wii_mmu_current(), i;
    if (sp < 0) return NULL;
    for (i = 0; i < MAXP; i++)
        if (g_procs[i].used && g_procs[i].space == sp) return &g_procs[i];
    return NULL;
}

int wii_proc_available(void) { return g_booted ? 1 : -ENOSYS; }

int wii_proc_pid(void) { proc_t *p = cur(); return p ? p->pid : 1; }
int wii_proc_ppid(void) { proc_t *p = cur(); return p ? p->ppid : 0; }
int wii_proc_is_child(void) { proc_t *p = cur(); return p && p->pid != 1; }
long wii_proc_stack_delta(void) { proc_t *p = cur(); return p ? p->delta : 0; }

void wii_fork_set_hooks(void (*prepare)(void), void (*child)(void), void (*parent)(void))
{
    g_prepare = prepare; g_child = child; g_parent = parent;
}

int wii_proc_nchildren(void)
{
    proc_t *me = cur();
    int i, n = 0;
    if (!me) return 0;
    for (i = 1; i < MAXP; i++)
        if (g_procs[i].used && g_procs[i].ppid == me->pid) n++;
    return n;
}

/* ---- boot ----------------------------------------------------------------------- */
/* A forked process that returns from the program's main function ends here instead of
 * returning into the frames above (which belong to the parent's stack). */
static void tramp(void)
{
    int rc = g_entry();
    if (wii_proc_is_child()) wii_proc_exit(rc);
    g_root_rc = rc;
}

int wii_proc_boot(int (*entry)(void))
{
    unsigned n = (unsigned)(__pydata_end - __pydata_start);
    int sp;
    if (!wii_mmu_available()) return -1;
    sp = wii_mmu_boot(__pydata_load, n, WII_MMU_MAX_PAGES);
    if (sp < 0) return -1;
    wii_mmu_set_default(sp);           /* helper threads and interrupt callbacks see process 1 */
    memset(g_procs, 0, sizeof g_procs);
    g_procs[0].used = 1;
    g_procs[0].pid = 1;
    g_procs[0].ppid = 0;
    g_procs[0].space = sp;
    g_procs[0].kthr = wii_mmu_self();
    g_entry = entry;
    g_booted = 1;
    tramp();
    g_booted = 0;
    wii_mmu_detach();
    return g_root_rc;
}

/* ---- fork ----------------------------------------------------------------------- */
static void *child_entry(void *p)
{
    proc_t *f = p;
    wii_mmu_attach(f->space);          /* private data and heap of the copy             */
    f->kthr = wii_mmu_self();
    if (f->zombie) {                   /* SIGKILLed before it ever ran: just end here    */
        wii_mmu_detach();
        KThreadExit(0);
        for (;;) ;
    }
    longjmp(f->jb, 1);                 /* continue inside wii_proc_fork(), on the copy */
    return NULL;
}

/* Moves every word of [blk, blk+len) that points into [lo, hi) by delta. */
static void relocate(uint32_t *blk, uint32_t len, uint32_t lo, uint32_t hi, long delta)
{
    uint32_t i;
    for (i = 0; i < len / 4; i++)
        if (blk[i] >= lo && blk[i] < hi) blk[i] += (uint32_t)delta;
}

int wii_proc_fork(void)
{
    proc_t *me = cur(), *f = NULL;
    uint32_t lo, hi, len, level, child_hi;
    uint8_t *blk;
    int i, pid;
    if (!g_booted || !me) return -ENOSYS;

    /* The live part of this thread's stack: from here up to the KThread that sits at its
     * top (the main thread of a forked process runs on a copy: its top is recorded). */
    __asm__ volatile("mr %0,1" : "=r"(lo));
    hi = (me->stack_hi && wii_mmu_self() == me->kthr) ? me->stack_hi : (uint32_t)KThreadGetSelf();
    if (hi <= lo || hi - lo > CHILD_STACK - 0x1000) return -ENOMEM;
    lo &= ~15u;
    len = hi - lo;

    _CPU_ISR_Disable(level);
    for (i = 1; i < MAXP; i++) if (!g_procs[i].used) { f = &g_procs[i]; break; }
    if (f) { memset(f, 0, sizeof *f); f->used = 1; f->pid = g_next_pid++; }
    _CPU_ISR_Restore(level);
    if (!f) return -EAGAIN;
    f->ppid = me->pid;
    pid = f->pid;

    blk = memalign(32, CHILD_STACK);
    if (!blk) { f->used = 0; return -ENOMEM; }
    f->stack = blk;
    child_hi = ((uint32_t)blk + CHILD_STACK) & ~31u;
    f->stack_hi = child_hi;
    f->delta = (long)child_hi - (long)hi;

    if (g_prepare) g_prepare();
    if (setjmp(f->jb) == 0) {
        f->space = wii_mmu_space_fork(me->space);
        if (f->space < 0) {
            int rc = f->space;
            free(blk);
            f->used = 0;
            return rc;
        }
        memcpy((void *)(child_hi - len), (const void *)lo, len);
        relocate((uint32_t *)(child_hi - len), len, lo, hi, f->delta);
        relocate((uint32_t *)f->jb, sizeof f->jb, lo, hi, f->delta);
        wii_pipe_fork(me->pid, pid);   /* the child holds the parent's pipe descriptors */
        if (LWP_CreateThread(&f->lwp, child_entry, f, NULL, BOOT_STACK, 64) != 0) {
            wii_pipe_proc_gone(pid);
            wii_mmu_space_free(f->space);
            free(blk);
            f->used = 0;
            return -EAGAIN;
        }
        wii_mmu_refresh();
        if (g_parent) g_parent();
        return pid;
    }
    if (g_child) g_child();
    return 0;
}

/* ---- exit / wait ------------------------------------------------------------------ */
void wii_proc_exit(int status)
{
    proc_t *me = cur();
    if (!me || me->pid == 1) return;   /* process 1: the caller ends the whole program */
    int is_main = wii_mmu_self() == me->kthr;
    me->status = status & 0xff;
    wii_pipe_proc_gone(me->pid);       /* its pipe descriptors close: readers see end of file */
    /* A process that ends takes all its other threads with it (watcher, Python threads). */
    wii_mmu_suspend_threads(me->space, wii_mmu_self());
    me->killed = !is_main;
    me->zombie = 1;
    /* The main thread does not detach: it still runs on the copied stack and uses the
     * private heap (wii_proc_wait reaps it).  Any other thread runs on a shared stack. */
    if (!is_main) wii_mmu_detach();
    KThreadExit(status);
    for (;;) ;
}

/* The process ends "by signal sig" (default action of a terminating signal). */
void wii_proc_die(int sig)
{
    proc_t *me = cur();
    int is_main;
    if (!me || me->pid == 1) return;
    is_main = wii_mmu_self() == me->kthr;
    me->term_sig = sig;
    wii_pipe_proc_gone(me->pid);
    wii_mmu_suspend_threads(me->space, wii_mmu_self());
    me->killed = !is_main;
    me->zombie = 1;
    if (!is_main) wii_mmu_detach();
    KThreadExit(sig);
    for (;;) ;
}

/* kill(): 0 = only check that the process exists, SIGKILL = stop all its threads for
 * good (they may hold libc locks: the process just vanishes, like a real SIGKILL but
 * without the kernel releasing those locks), other signals are left for the process's
 * watcher thread (Python/pystate.c) that runs its Python handler or applies the
 * default action. */
int wii_proc_kill(int pid, int sig)
{
    proc_t *p = NULL, *me = cur();
    int i;
    for (i = 1; i < MAXP; i++)
        if (g_procs[i].used && g_procs[i].pid == pid) { p = &g_procs[i]; break; }
    if (!p) return -ESRCH;
    if (p == me) return -EINVAL;               /* the caller handles its own pid */
    if (sig == 0 || p->zombie) return 0;
    if (sig == SIGKILL) {
        /* Mark it dead FIRST: a child that has not attached to its space yet (killed right
         * after fork) is not found by wii_mmu_suspend_threads(); child_entry() sees the
         * mark after attaching and ends the thread itself. */
        int n;
        p->term_sig = SIGKILL;
        p->zombie = 1;
        n = wii_mmu_suspend_threads(p->space, NULL);
        /* nothing suspended = the thread has not started yet: it ends by itself, wait joins it */
        p->killed = n > 0;        wii_pipe_proc_gone(p->pid);
        return 0;
    }
    p->pending_sig = sig;
    return 0;
}

/* 1 once the calling process has ended or was killed (its leftover threads must stop). */
int wii_proc_is_dead(void)
{
    proc_t *me = cur();
    return me && me->zombie;
}

/* For the watcher thread: the signal sent to the calling process (and forget it). */
int wii_proc_take_signal(void)
{
    proc_t *me = cur();
    int s;
    if (!me) return 0;
    s = me->pending_sig;
    me->pending_sig = 0;
    return s;
}

int wii_proc_wait(int pid, int *status)
{
    int sig = 0;
    return wii_proc_wait_ex(pid, status, &sig);
}

int wii_proc_wait_ex(int pid, int *status, int *termsig)
{
    proc_t *me = cur();
    int i, any = 0;
    if (!me) return -ECHILD;
    for (i = 1; i < MAXP; i++) {
        proc_t *p = &g_procs[i];
        int rpid, tries, frc = 0;
        if (!p->used || p->ppid != me->pid) continue;
        if (pid > 0 && p->pid != pid) continue;
        any = 1;
        if (!p->zombie) continue;
        if (!p->killed) LWP_JoinThread(p->lwp, NULL);   /* a suspended thread never ends */
        wii_mmu_reap(p->kthr);
        /* the thread is gone, but threads of its own (Python threads) may still detach */
        for (tries = 0; tries < 1000 && (frc = wii_mmu_space_free(p->space)) == -EBUSY; tries++) {
            wii_mmu_reap(p->kthr);
            LWP_YieldThread();
        }
        if (frc < 0) SYS_Report("wii_fork: space %d of pid %d not freed (%d)\n", p->space, p->pid, frc);
        free(p->stack);
        rpid = p->pid;
        if (status) *status = p->status;
        if (termsig) *termsig = p->term_sig;
        p->used = 0;
        return rpid;
    }
    return any ? 0 : -ECHILD;
}

/* ---- linker wrappers (-Wl,--wrap=fork --wrap=exit --wrap=_exit) ------------------ */
int __wrap_fork(void)
{
    int r = wii_proc_fork();
    if (r < 0) { errno = -r; return -1; }
    return r;
}

void __wrap_exit(int status)
{
    wii_proc_exit(status);             /* returns only in process 1 */
    __real_exit(status);
}

void __wrap__exit(int status)
{
    wii_proc_exit(status);
    __real__exit(status);
}

#endif /* WII_FORK_OK */
