/* wii_spawn.h - run a PPC-ELF *program* (a -fPIC -shared object exporting
 * main()) on its own LWP thread, with stdin/stdout/stderr redirected.
 *
 * The program is loaded by the wii_dlopen() loader, main(argc, argv) runs on a
 * new LWP thread, and that thread's newlib stdio streams (_REENT->_stdin/
 * _stdout/_stderr) are replaced by funopen() streams backed by in-memory ring
 * buffers.  printf/puts/fwrite/fgets... therefore go to the ring buffers, just
 * like stdout=PIPE / stdout=None in Python's subprocess.  exit()/abort() inside
 * the program end only that thread (see wii_dl_set_override).
 *
 * No Python is touched from the program's thread; the Python side polls the
 * ring buffers with the non-blocking calls below.
 *
 * Limits: raw write(1, ...)/read(0, ...) bypass stdio and are NOT redirected.
 * Works with libogc and libogc2 (LWP/mutex/cond API is identical).
 */
#ifndef WII_SPAWN_H
#define WII_SPAWN_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wii_proc wii_proc;

/* Load 'path' and start main(argc, argv) on a new thread.  On failure returns
 * NULL and writes a message into errbuf. */
wii_proc *wii_spawn_start(const char *path, int argc, char *const *argv,
                          char *errbuf, size_t errlen);

/* Non-blocking stdin feed.  Returns bytes accepted (may be 0 if the buffer is
 * full), or -1 if the program closed its stdin. */
long wii_spawn_stdin_write(wii_proc *p, const void *buf, size_t n);
/* Signal EOF on the program's stdin. */
void wii_spawn_stdin_close(wii_proc *p);

/* Non-blocking read of the program's stdout (fd 1) or stderr (fd 2).
 * Returns bytes read, 0 if nothing is available yet, -1 at end of stream. */
long wii_spawn_read(wii_proc *p, int fd, void *buf, size_t n);

/* Returns 1 and stores the exit status once main() has returned, else 0. */
int wii_spawn_poll(wii_proc *p, int *status);

/* Kill a running program.  force=0: set the kill flag and wake it; the program
 * ends (status 137) the next time it touches stdin/stdout/stderr (also when it
 * is blocked in a read or in a full stdout pipe).  force=1 additionally parks its
 * thread (LWP_SuspendThread) - for a pure compute loop that never does any I/O;
 * its resources are leaked and it never runs again.  Returns 1 once the program
 * is finished/stopped, 0 if it is still running (call again, with force=1 after
 * a short grace period). */
int wii_spawn_kill(wii_proc *p, int force);

/* Join the thread and free everything.  Returns -1 (and does nothing) if the
 * program is still running. */
int wii_spawn_free(wii_proc *p);

/* For the assert()/abort() overrides of the MAIN program (see main.c).
 * If the calling thread is a spawned program's thread: write 'msg' (may be
 * NULL) to that program's stderr, end ONLY that program with 'status' and do
 * not return.  For every other thread it returns 0 and does nothing, so the
 * caller can proceed with the normal fatal path.  This is what keeps a
 * failing child from taking the whole application down to the system menu. */
int wii_spawn_abort_current(int status, const char *msg);

#ifdef __cplusplus
}
#endif
#endif
