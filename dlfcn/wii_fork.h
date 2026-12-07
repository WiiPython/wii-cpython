/* wii_fork.h - emulated processes with a real fork() on top of wii_mmu.
 *
 * Process 1 is the whole program: wii_proc_boot() puts the program's private data
 * (linker sections .pydata/.bss.priv, see FORK_LD in wiitest/Makefile) into an address space of
 * its own and runs the program; from then on fork() duplicates the space
 * copy-on-write (wii_mmu_space_fork), copies the calling thread's stack to a new block
 * (moving every pointer into it) and starts a new thread that continues inside fork()
 * on that copy.
 *
 * Only libogc with tuxedo/thread.h can do this (libogc2: everything returns -ENOSYS).
 *
 * The program has to be linked with
 *     -Wl,--wrap=fork -Wl,--wrap=exit -Wl,--wrap=_exit
 * so that fork()/exit()/_exit() end up in the __wrap_* functions of wii_fork.c.
 */
#ifndef WII_FORK_H
#define WII_FORK_H

#ifdef __cplusplus
extern "C" {
#endif

/* End (exclusive) of the window: the private heap may grow up to here.  The stack is
 * NOT in the window (see wii_fork.c: IOS needs physical addresses for its buffers). */
#define WII_PROC_HEAP_END     (0x10000000u + 16384u * 4096u)      /* = WII_MMU_EA + WII_MMU_MAX_PAGES pages */

/* >= 0 when forking is possible in this program (booted, MMU + COW support there). */
int wii_proc_available(void);

/* Runs entry() as process 1; returns its result.  Without MMU support it returns -1
 * without calling entry(). */
int wii_proc_boot(int (*entry)(void));

/* In a forked process: child stack address minus parent stack address.  Whatever the
 * program stored OUTSIDE the stack that points into the stack (e.g. the stack limits
 * of an interpreter) has to be moved by this much in the child hook.  0 elsewhere. */
long wii_proc_stack_delta(void);

int wii_proc_pid(void);                  /* pid of the calling process, 1 = the program */
int wii_proc_ppid(void);                 /* 0 for process 1                              */
int wii_proc_is_child(void);             /* 1 inside a forked process                    */

/* fork(): child pid in the parent, 0 in the child, -errno on failure. */
int wii_proc_fork(void);

/* Reaps a finished child of the calling process (pid -1 = any).
 * Returns the pid (status = exit status 0..255), 0 when matching children exist but
 * none has finished (and nohang != 0 or still running), -ECHILD if there is none. */
int wii_proc_wait(int pid, int *status);

/* Like wii_proc_wait(), plus *termsig = the signal that ended the child (0 = it exited). */
int wii_proc_wait_ex(int pid, int *status, int *termsig);

/* kill() for forked processes: 0 = exists?, SIGKILL = stop it now, others are delivered by
 * the child's watcher thread.  -ESRCH if there is no such (unreaped) forked process. */
int wii_proc_kill(int pid, int sig);

/* For the watcher thread of a process: the signal sent to it (0 = none), and forget it. */
int wii_proc_take_signal(void);

/* 1 once the calling process has ended or was killed: a thread that attached too late to
 * be stopped by that must detach and end by itself. */
int wii_proc_is_dead(void);

/* The calling forked process ends "by signal sig" (all its threads stop). */
void wii_proc_die(int sig);

/* Ends the calling forked process (never returns); process 1 is not affected. */
void wii_proc_exit(int status);

/* Callbacks around fork():
 *   prepare - parent, before the space is copied (save state that the child needs)
 *   child   - child thread, first thing after it resumed inside fork()
 *   parent  - parent, after fork() returned the child's pid                      */
void wii_fork_set_hooks(void (*prepare)(void), void (*child)(void), void (*parent)(void));

/* Number of live (not yet reaped) children of the calling process. */
int wii_proc_nchildren(void);

#ifdef __cplusplus
}
#endif
#endif
