/* wii_pipe.h - anonymous pipes (os.pipe) for the Wii.
 *
 * libsysbase has no pipe(): a pipe is a ring buffer in the shared libc heap that is reached
 * through two file descriptors of a devoptab device named "pipe" (so plain read()/write()/
 * close()/fstat() work on them).  Blocking read()/write() wait by sleeping in 1 ms steps.
 *
 * With emulated processes (wii_fork.c) every process has its own view of "who holds which
 * descriptor" although libsysbase has ONE descriptor table: wii_pipe.c keeps a holder list per
 * pipe descriptor, fork() copies it, and close()/dup()/dup2() must be wrapped for that:
 *     -Wl,--wrap=close -Wl,--wrap=dup -Wl,--wrap=dup2
 * Without the wraps a pipe still works inside one process (close() really closes).
 */
#ifndef WII_PIPE_H
#define WII_PIPE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Events / revents of wii_pipe_poll() */
#define WII_PIPE_IN   1     /* data to read, or end of file (all writers gone)      */
#define WII_PIPE_OUT  2     /* room to write                                        */
#define WII_PIPE_HUP  4     /* read end: no writers left                            */
#define WII_PIPE_ERR  8     /* write end: no readers left                           */

/* Creates a pipe: fds[0] = read end, fds[1] = write end.  0 or -errno. */
int wii_pipe_create(int fds[2]);

/* Creates an anonymous file that lives in RAM (os.memfd_create): read/write/lseek/fstat/
 * ftruncate/dup work, the data is freed with the last close.  Returns the fd or -errno.
 * It is registered like a pipe descriptor, so with os.fork() close() needs the same wraps. */
int wii_memfd_create(void);

/* eventfd: a descriptor with a 64 bit counter.  write() of 8 bytes adds, read() of 8 bytes returns
 * (and clears, or with EFD_SEMAPHORE decrements) it and blocks while it is 0 (EFD_NONBLOCK: EAGAIN).
 * flags: 1 = EFD_SEMAPHORE, 0x800 = EFD_NONBLOCK.  Returns the fd or -errno. */
int wii_eventfd_create(unsigned int initval, int flags);

/* Readiness of descriptor fd for `events` (mask of WII_PIPE_IN/OUT); returns the revents
 * mask, or -1 if fd is not a pipe descriptor. */
int wii_pipe_poll(int fd, int events);

/* 1 if fd is a pipe descriptor. */
int wii_pipe_isfd(int fd);

/* Called by wii_fork.c: the child process holds every descriptor the parent holds. */
void wii_pipe_fork(int parent_pid, int child_pid);

/* Called by wii_fork.c when a process ended: it drops all its descriptors. */
void wii_pipe_proc_gone(int pid);

#ifdef __cplusplus
}
#endif
#endif
