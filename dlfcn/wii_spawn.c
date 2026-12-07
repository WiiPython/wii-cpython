/* wii_spawn.c - see wii_spawn.h */
#include "wii_spawn.h"
#include "wii_dlfcn.h"
#include "wii_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <setjmp.h>
#include <malloc.h>
#include <reent.h>
#include <ogc/lwp.h>
#include <ogc/system.h>
#include <unistd.h>
#include <ogc/mutex.h>
#include <ogc/cond.h>

#define WII_PIPE_CAP     8192
#define WII_PROC_STACK   (128 * 1024)
#define WII_PROC_GUARD   (16 * 1024)   /* headroom above the stack limit */
/* Priority scale (verified by disassembling this libogc build): LWP_CreateThread
 * and LWP_SetThreadPriority map the LWP priority to the KThread priority as
 *     kprio = 127 - lwp_prio        (KThread: smaller = more important)
 * i.e. LWP 127 is the HIGHEST and LWP 0 the LOWEST priority.  pthread_create()
 * - every Python thread - calls KThreadPrepare(..., 127), the LOWEST priority
 * (= LWP 0).  A child program that computes without I/O must not outrank the
 * interpreter's threads, or it starves the pump, the test thread and kill()
 * (seen: LWP 64, LWP 16 and LWP 0 all froze the whole system on a busy loop).
 * There is NO time slicing between threads of equal priority, so "equal to the
 * Python threads" does not help either: the child has to be strictly BELOW
 * everything else.  LWP 0 is the lowest level, so the main thread
 * (main.c) and every Python thread (Modules/_threadmodule.c, thread_run) are
 * raised to LWP 64 instead.  A busy child then only runs while the others sleep. */
#define WII_PROC_PRIO    0
#define WII_MAX_PROCS    16

/* ---- in-memory pipe (ring buffer, LWP mutex/cond) ------------------------- */
typedef struct {
    mutex_t  mtx;
    cond_t   cv;
    uint8_t *buf;
    size_t   head, len;
    int      wclosed;   /* writer side closed -> reader sees EOF after drain */
    int      rclosed;   /* reader side closed -> writer gets an error        */
    volatile int *kill_flag;   /* owner's "killed" flag: blocking ops give up   */
    volatile int *busy_flag;   /* set while the program thread is inside an op  */
} wpipe;

static int wpipe_init(wpipe *p) {
    memset(p, 0, sizeof(*p));
    p->buf = (uint8_t *)malloc(WII_PIPE_CAP);
    if (!p->buf) return -1;
    LWP_MutexInit(&p->mtx, false);
    LWP_CondInit(&p->cv);
    return 0;
}

static void wpipe_destroy(wpipe *p) {
    if (p->buf) { LWP_CondDestroy(p->cv); LWP_MutexDestroy(p->mtx); free(p->buf); p->buf = NULL; }
}

/* Blocking write (used by the program's thread); returns n or -1. */
static long wpipe_write_block(wpipe *p, const void *data, size_t n) {
    const uint8_t *s = (const uint8_t *)data;
    size_t done = 0;
    LWP_MutexLock(p->mtx);
    while (done < n) {
        if (p->rclosed || (p->kill_flag && *p->kill_flag)) {
            LWP_MutexUnlock(p->mtx);
            return done ? (long)done : -1;
        }
        size_t space = WII_PIPE_CAP - p->len;
        if (space == 0) { LWP_CondWait(p->cv, p->mtx); continue; }
        size_t chunk = n - done < space ? n - done : space;
        for (size_t i = 0; i < chunk; i++)
            p->buf[(p->head + p->len + i) % WII_PIPE_CAP] = s[done + i];
        p->len += chunk;
        done += chunk;
        LWP_CondBroadcast(p->cv);
    }
    LWP_MutexUnlock(p->mtx);
    return (long)done;
}

/* Non-blocking write (Python side); returns bytes accepted, -1 if reader closed. */
static long wpipe_write_nb(wpipe *p, const void *data, size_t n) {
    const uint8_t *s = (const uint8_t *)data;
    LWP_MutexLock(p->mtx);
    if (p->rclosed) { LWP_MutexUnlock(p->mtx); return -1; }
    size_t space = WII_PIPE_CAP - p->len;
    size_t chunk = n < space ? n : space;
    for (size_t i = 0; i < chunk; i++)
        p->buf[(p->head + p->len + i) % WII_PIPE_CAP] = s[i];
    p->len += chunk;
    if (chunk) LWP_CondBroadcast(p->cv);
    LWP_MutexUnlock(p->mtx);
    return (long)chunk;
}

/* Read up to n bytes.  block!=0: wait for data or EOF.  Returns bytes, 0 (nothing
 * yet, only when !block), or -1 at EOF. */
static long wpipe_read(wpipe *p, void *out, size_t n, int block) {
    uint8_t *d = (uint8_t *)out;
    LWP_MutexLock(p->mtx);
    while (p->len == 0) {
        if (p->wclosed) { LWP_MutexUnlock(p->mtx); return -1; }
        if (!block) { LWP_MutexUnlock(p->mtx); return 0; }
        /* only the program's own blocking read gives up on kill (the Python
         * side reads with block=0 and must still drain what is left) */
        if (p->kill_flag && *p->kill_flag) { LWP_MutexUnlock(p->mtx); return -1; }
        LWP_CondWait(p->cv, p->mtx);
    }
    size_t chunk = n < p->len ? n : p->len;
    for (size_t i = 0; i < chunk; i++)
        d[i] = p->buf[(p->head + i) % WII_PIPE_CAP];
    p->head = (p->head + chunk) % WII_PIPE_CAP;
    p->len -= chunk;
    LWP_CondBroadcast(p->cv);
    LWP_MutexUnlock(p->mtx);
    return (long)chunk;
}

static void wpipe_close_w(wpipe *p) {
    LWP_MutexLock(p->mtx);
    p->wclosed = 1;
    LWP_CondBroadcast(p->cv);
    LWP_MutexUnlock(p->mtx);
}

static void wpipe_close_r(wpipe *p) {
    LWP_MutexLock(p->mtx);
    p->rclosed = 1;
    LWP_CondBroadcast(p->cv);
    LWP_MutexUnlock(p->mtx);
}

/* ---- process ---------------------------------------------------------------- */
struct wii_proc {
    lwp_t   thread;
    int     started;
    void   *mod;
    int   (*entry)(int, char **);
    int     argc;
    char  **argv;
    wpipe   in, out, err;
    volatile int done;
    volatile int status;
    volatile int killed;     /* wii_spawn_kill() was called                  */
    volatile int forced;     /* thread was suspended (leaked), not unwound   */
    volatile int in_pipe;    /* program thread is inside a ring-buffer op    */
    jmp_buf jb;
    volatile int jb_valid;
    volatile int in_fault;   /* a CPU fault of this program is being handled */
    unsigned f_exid, f_pc, f_dar;   /* what the CPU reported (see fault code)  */
    void     *stack;         /* the program thread's stack (owned by us)       */
    uint32_t  stack_limit;   /* programs trap (tw) below this address -> r14   */
};

static wii_proc *g_procs[WII_MAX_PROCS];   /* for lookup by LWP_GetSelf() */
static lwp_t     g_threads[WII_MAX_PROCS];

static wii_proc *self_proc(void) {
    lwp_t me = LWP_GetSelf();
    for (int i = 0; i < WII_MAX_PROCS; i++)
        if (g_procs[i] && g_threads[i] == me) return g_procs[i];
    return NULL;
}

/* exit()/abort() redirected here for loaded programs.  Outside a spawned
 * thread they fall through to the real exit(). */
static void wii_spawn_exit(int status) {
    wii_proc *p = self_proc();
    wii_log("spawn: exit(%d) called, in-program=%d", status, p && p->jb_valid);
    if (p && p->jb_valid) {
        p->status = status;
        longjmp(p->jb, 1);
    }
    exit(status);
}

static void wii_spawn_abort(void) {
    /* abort() inside a loaded program: say so on ITS stderr (like the main
     * program's abort hook does), then end only that program. */
    if (wii_spawn_abort_current(134, "abort() called\n") == 0)
        wii_spawn_exit(134);
}

int wii_spawn_abort_current(int status, const char *msg) {
    wii_proc *p = self_proc();
    if (!p || !p->jb_valid)
        return 0;                       /* not a spawned program's thread */
    wii_log("spawn: ABORT in child program, ending only it (status %d): %s",
            status, msg ? msg : "");
    if (msg)
        wpipe_write_nb(&p->err, msg, strlen(msg));
    p->status = status;
    longjmp(p->jb, 1);                  /* ends only this program */
}

/* Process-wide abort()/assert() replacements.  Without them libogc shuts the
 * whole program down straight back to the system menu and the message is gone.
 * They override newlib's (this object is linked before libc), end only a spawned
 * program when called on its thread, and otherwise report on the debug console
 * and exit. */
void __assert_func(const char *file, int line, const char *func, const char *expr)
{
    char msg[320];
    snprintf(msg, sizeof(msg), "assertion \"%s\" failed: file \"%s\", line %d, function: %s\n",
             expr ? expr : "?", file ? file : "?", line, func ? func : "?");
    wii_spawn_abort_current(134, msg);     /* does not return inside a program */
    SYS_Report("assert failed: %s (%s:%d %s)\n", expr ? expr : "?",
               file ? file : "?", line, func ? func : "?");
    _exit(134);
}

void abort(void)
{
    wii_spawn_abort_current(134, "abort() called\n");   /* programs only */
    SYS_Report("abort() called\n");
    _exit(134);
}

/* ---- CPU faults inside a loaded program ---------------------------------------
 * A NULL write, a jump to garbage, an illegal instruction or a misaligned access
 * in a program raises a CPU exception.  libogc's default handler prints a crash
 * dump and stops the whole console.  With the current devkitPro libogc
 * (tuxedo/ppc/exception.h) the default handler calls PPCExcptCurPanicFn(exid, ctx)
 * and afterwards RESTORES the context (pc, msr, registers) and returns with rfi.
 * So the panic function may change ctx->pc: for a fault on a program's thread we
 * redirect execution to wii_spawn_fault_exit(), which then ends only that program
 * through the same longjmp as exit()/abort().  Faults anywhere else (the
 * interpreter, other threads), faults while a fault is already being handled and
 * an obviously broken stack pointer still reach libogc's normal crash dump.
 * Not available with libogc versions that lack tuxedo/ppc/exception.h. */
#if defined(__has_include)
#  if __has_include(<tuxedo/ppc/exception.h>)
#    include <tuxedo/ppc/exception.h>
#    define WII_FAULT_CONTAIN 1
#  endif
#endif

#ifdef WII_FAULT_CONTAIN
static PPCExcptPanicFn g_prev_panic;
static void wii_spawn_fault_exit(wii_proc *p) __attribute__((noreturn));

/* Runs inside the exception handler (interrupts off): no logging, no locks. */
static void wii_fault_panic(unsigned exid, PPCContext *ctx) {
    wii_proc *p;
    uint32_t sp = ctx->gpr[1];
    if ((exid == PPC_EXCPT_DSI || exid == PPC_EXCPT_ISI ||
         exid == PPC_EXCPT_ALIGN || exid == PPC_EXCPT_UNDEF) &&
        (p = self_proc()) != NULL && p->jb_valid && !p->in_fault &&
        (sp & 7) == 0 && sp >= 0x80000000u && sp < 0x94000000u) {
        unsigned dar;
        __asm__ volatile("mfspr %0,19" : "=r"(dar));
        p->in_fault = 1;
        p->f_exid = exid;
        p->f_pc = ctx->pc;
        p->f_dar = dar;
        ctx->gpr[3] = (uint32_t)p;                      /* argument            */
        ctx->gpr[1] = sp - 64;                          /* keep clear of the frame */
        ctx->pc = (uint32_t)(uintptr_t)wii_spawn_fault_exit;
        return;                                          /* libogc resumes there */
    }
    g_prev_panic(exid, ctx);                             /* real crash dump      */
}

static void wii_spawn_fault_exit(wii_proc *p) {
    char msg[160];
    int status = 139;
    const char *what = "Segmentation fault";
    switch (p->f_exid) {
    case PPC_EXCPT_ISI:   what = "Segmentation fault (bad instruction address)"; break;
    case PPC_EXCPT_ALIGN: what = "Bus error (misaligned access)"; status = 135; break;
    case PPC_EXCPT_UNDEF:
        what = "Illegal instruction / trap"; status = 132;
        {   /* "tw 2,r1,rX" = the stack-limit check GCC puts in every prologue */
            uint32_t insn = *(volatile uint32_t *)(uintptr_t)p->f_pc;
            if ((insn & 0xFC0007FEu) == 0x7C000008u && ((insn >> 21) & 31) == 2 &&
                ((insn >> 16) & 31) == 1) {
                what = "Segmentation fault (stack overflow)"; status = 139;
            }
        }
        break;
    default: break;
    }
    snprintf(msg, sizeof(msg), "%s (pc=%08x, address=%08x)\n", what, p->f_pc, p->f_dar);
    wii_log("spawn: CPU FAULT in child program, ending only it (status %d): %s",
            status, msg);
    wpipe_write_nb(&p->err, msg, strlen(msg));
    p->status = status;
    longjmp(p->jb, 1);
}

static void wii_fault_install(void) {
    if (PPCExcptCurPanicFn != wii_fault_panic) {
        g_prev_panic = PPCExcptCurPanicFn;
        PPCExcptCurPanicFn = wii_fault_panic;
    }
}
#else
static void wii_fault_install(void) {}
#endif

/* assert() inside a loaded program: report on ITS stderr, end only it. */
static void wii_spawn_assert_func(const char *file, int line, const char *func,
                                  const char *expr) {
    char msg[320];
    snprintf(msg, sizeof(msg), "assertion \"%s\" failed: file \"%s\", line %d%s%s\n",
             expr ? expr : "?", file ? file : "?", line,
             func ? ", function: " : "", func ? func : "");
    if (wii_spawn_abort_current(134, msg) == 0)
        wii_spawn_exit(134);
}

/* ---- funopen callbacks ------------------------------------------------------- */
/* newlib declares the length type via _READ_WRITE_BUFSIZE_TYPE (int or size_t
 * depending on the toolchain build) - use the macro so both compile. */
/* A killed program ends here, the next time it touches stdin/stdout/stderr
 * (these run on the program's own thread, so longjmp is safe, same as exit()). */
static int cb_in_read(void *c, char *b, _READ_WRITE_BUFSIZE_TYPE n) {
    wpipe *pp = (wpipe *)c;
    long r;
    if (pp->kill_flag && *pp->kill_flag) wii_spawn_exit(137);
    if (pp->busy_flag) *pp->busy_flag = 1;
    r = wpipe_read(pp, b, (size_t)n, 1);
    if (pp->busy_flag) *pp->busy_flag = 0;
    if (pp->kill_flag && *pp->kill_flag) wii_spawn_exit(137);
    return r < 0 ? 0 : (int)r;            /* 0 == EOF for stdio */
}
static int cb_out_write(void *c, const char *b, _READ_WRITE_BUFSIZE_TYPE n) {
    wpipe *pp = (wpipe *)c;
    long r;
    if (pp->kill_flag && *pp->kill_flag) wii_spawn_exit(137);
    if (pp->busy_flag) *pp->busy_flag = 1;
    r = wpipe_write_block(pp, b, (size_t)n);
    if (pp->busy_flag) *pp->busy_flag = 0;
    if (pp->kill_flag && *pp->kill_flag) wii_spawn_exit(137);
    return r < 0 ? -1 : (int)r;
}
static int cb_in_close(void *c)  { wpipe_close_r((wpipe *)c); return 0; }
static int cb_out_close(void *c) { wpipe_close_w((wpipe *)c); return 0; }

static void *proc_main(void *arg) {
    wii_proc *p = (wii_proc *)arg;
    struct _reent *r = _REENT;
    FILE *fin  = funopen(&p->in,  cb_in_read,  NULL, NULL, cb_in_close);
    FILE *fout = funopen(&p->out, NULL, cb_out_write, NULL, cb_out_close);
    FILE *ferr = funopen(&p->err, NULL, cb_out_write, NULL, cb_out_close);
    FILE *orig_in = r->_stdin, *orig_out = r->_stdout, *orig_err = r->_stderr;
    int status = 127;

    wii_log("spawn: thread started (argv0=%s)", p->argv[0] ? p->argv[0] : "?");

    if (fin && fout && ferr) {
        setvbuf(fout, NULL, _IOLBF, 0);
        setvbuf(ferr, NULL, _IONBF, 0);
        /* funopen() streams have fileno() == -1.  Programs that use fileno(stdin) for
         * fstat()/read() (GNU coreutils: sort, tail, ...) get 0/1/2; those descriptors are routed
         * back to the streams by dash/coreutils/wii_shim.c. */
        fin->_file = 0;
        fout->_file = 1;
        ferr->_file = 2;
        r->_stdin = fin;
        r->_stdout = fout;
        r->_stderr = ferr;
        /* A program may overwrite entries of its argv array (GNU tee: argv[0] = "standard output");
         * p->argv[] is freed entry by entry later, so main() gets a copy of the pointer array. */
        char **av = (char **)calloc((size_t)p->argc + 1, sizeof(char *));
        if (av)
            memcpy(av, p->argv, (size_t)p->argc * sizeof(char *));
        if (setjmp(p->jb) == 0) {
            p->jb_valid = 1;
            wii_log("spawn: calling main() of %s", p->argv[0] ? p->argv[0] : "?");
            /* r14 is reserved in this file (-ffixed-r14): the compiler never uses
             * it, so the limit stays put until main() returns.  Libraries that
             * use r14 as a callee-saved register restore it before returning. */
            __asm__ volatile("mr 14,%0" : : "r"(p->stack_limit));
            status = p->entry(p->argc, av ? av : p->argv);
            wii_log("spawn: 1");
        } else {
            status = p->status;     /* set by wii_spawn_exit() */
        }
        wii_log("spawn: 2");
        free(av);
        p->jb_valid = 0;
        wii_log("spawn: 3");
        fflush(fout);
        wii_log("spawn: 4");
        fflush(ferr);
        wii_log("spawn: 5");
    }
    wii_log("spawn: 6");
    p->status = status;
    wii_log("spawn: main() finished, status %d", status);
    /* fclose() runs the close callbacks: writers close -> reader sees EOF. */
    if (fout) fclose(fout); else wpipe_close_w(&p->out);
    if (ferr) fclose(ferr); else wpipe_close_w(&p->err);
    if (fin)  fclose(fin);  else wpipe_close_r(&p->in);
    /* The thread's reent is reclaimed by libogc on thread exit: it must not see
     * our (now closed) FILEs, so put the original stream pointers back. */
    r->_stdin = orig_in;
    r->_stdout = orig_out;
    r->_stderr = orig_err;
    p->done = 1;
    return NULL;
}

static void set_err(char *errbuf, size_t errlen, const char *msg) {
    if (errbuf && errlen) snprintf(errbuf, errlen, "%s", msg);
}

wii_proc *wii_spawn_start(const char *path, int argc, char *const *argv,
                          char *errbuf, size_t errlen) {
    int slot = -1;
    wii_log("spawn: start %s (argc=%d)", path, argc);
    for (int i = 0; i < WII_MAX_PROCS; i++)
        if (!g_procs[i]) { slot = i; break; }
    if (slot < 0) { set_err(errbuf, errlen, "too many running programs"); return NULL; }

    wii_proc *p = (wii_proc *)calloc(1, sizeof(*p));
    if (!p) { set_err(errbuf, errlen, "out of memory"); return NULL; }

    /* exit()/abort() of the program must only end its thread. */
    wii_dl_set_override("exit", (void *)wii_spawn_exit);
    wii_dl_set_override("_exit", (void *)wii_spawn_exit);
    wii_dl_set_override("abort", (void *)wii_spawn_abort);
    wii_dl_set_override("__assert_func", (void *)wii_spawn_assert_func);
    wii_fault_install();   /* CPU faults of the program end only the program */

    p->mod = wii_dlopen(path, WII_RTLD_NOW);
    wii_log("spawn: wii_dlopen(%s) -> %s", path, p->mod ? "ok" : "FAILED");
    if (!p->mod) {
        const char *e = wii_dlerror();
        wii_log("spawn: loader error: %s", e ? e : "?");
        set_err(errbuf, errlen, e ? e : "wii_dlopen failed");
        free(p);
        return NULL;
    }
    p->entry = (int (*)(int, char **))wii_dlsym(p->mod, "main");
    if (!p->entry) {
        set_err(errbuf, errlen, "program has no main()");
        wii_dlclose(p->mod);
        free(p);
        return NULL;
    }

    p->argc = argc;
    p->argv = (char **)calloc((size_t)argc + 1, sizeof(char *));
    if (!p->argv || wpipe_init(&p->in) || wpipe_init(&p->out) || wpipe_init(&p->err)) {
        set_err(errbuf, errlen, "out of memory");
        goto fail;
    }
    for (int i = 0; i < argc; i++) {
        p->argv[i] = strdup(argv[i]);
        if (!p->argv[i]) { set_err(errbuf, errlen, "out of memory"); goto fail; }
    }
    /* let blocking ring-buffer ops notice wii_spawn_kill() */
    p->in.kill_flag  = p->out.kill_flag  = p->err.kill_flag  = &p->killed;
    p->in.busy_flag  = p->out.busy_flag  = p->err.busy_flag  = &p->in_pipe;

    /* Own the stack so its lowest address is known: programs are built with
     * -fstack-limit-register=r14 and trap (twllt) in a function prologue when
     * the stack pointer would drop below r14.  Keep WII_PROC_GUARD bytes of
     * headroom for libc calls and for the fault handling itself. */
    p->stack = memalign(32, WII_PROC_STACK);
    if (!p->stack) { set_err(errbuf, errlen, "out of memory"); goto fail; }
    p->stack_limit = (uint32_t)(uintptr_t)p->stack + WII_PROC_GUARD;

    g_procs[slot] = p;
    if (LWP_CreateThread(&p->thread, proc_main, p, p->stack, WII_PROC_STACK, WII_PROC_PRIO) != 0) {
        g_procs[slot] = NULL;
        set_err(errbuf, errlen, "LWP_CreateThread failed");
        goto fail;
    }
    g_threads[slot] = p->thread;
    p->started = 1;
    return p;

fail:
    if (p->argv) { for (int i = 0; i < argc; i++) free(p->argv[i]); free(p->argv); }
    wpipe_destroy(&p->in); wpipe_destroy(&p->out); wpipe_destroy(&p->err);
    wii_dlclose(p->mod);
    free(p->stack);
    free(p);
    return NULL;
}

long wii_spawn_stdin_write(wii_proc *p, const void *buf, size_t n) {
    return wpipe_write_nb(&p->in, buf, n);
}

void wii_spawn_stdin_close(wii_proc *p) {
    wpipe_close_w(&p->in);
}

long wii_spawn_read(wii_proc *p, int fd, void *buf, size_t n) {
    return wpipe_read(fd == 2 ? &p->err : &p->out, buf, n, 0);
}

int wii_spawn_poll(wii_proc *p, int *status) {
    if (!p->done) return 0;
    if (status) *status = p->status;
    return 1;
}

int wii_spawn_kill(wii_proc *p, int force) {
    if (p->done) return 1;
    if (!p->killed) {
        wii_log("spawn: kill requested (force=%d)", force);
        p->killed = 1;
    }
    /* wake a program blocked in a full stdout / empty stdin ring buffer; it then
     * leaves through the stdio callbacks (cb_*) with status 137. */
    wpipe_close_r(&p->in);           /* also wakes: sets rclosed + broadcast  */
    LWP_MutexLock(p->out.mtx); LWP_CondBroadcast(p->out.cv); LWP_MutexUnlock(p->out.mtx);
    LWP_MutexLock(p->err.mtx); LWP_CondBroadcast(p->err.cv); LWP_MutexUnlock(p->err.mtx);
    if (!force)
        return 0;
    /* Last resort for a program that never touches stdio (pure compute loop):
     * park its thread forever.  Never while it is inside a ring-buffer op (it
     * could hold our mutex).  Its memory, stack and module image are leaked. */
    if (p->in_pipe)
        return 0;                    /* caller retries a moment later */
    wii_log("spawn: FORCE stop - suspending thread %08lx (resources leaked)",
            (unsigned long)p->thread);
    {
        s32 sr = LWP_SuspendThread(p->thread);
        wii_log("spawn: LWP_SuspendThread returned %d", (int)sr);
    }
    p->forced = 1;
    p->status = 137;
    wpipe_close_w(&p->out);
    wpipe_close_w(&p->err);
    p->done = 1;
    wii_log("spawn: force stop complete, program marked done (status 137)");
    return 1;
}

int wii_spawn_free(wii_proc *p) {
    if (!p->done) return -1;
    if (p->forced) {
        /* suspended thread still owns its stack/reent/module: leak on purpose */
        wii_log("spawn: free of a force-stopped program (leaked)");
        for (int i = 0; i < WII_MAX_PROCS; i++)
            if (g_procs[i] == p) g_procs[i] = NULL;
        return 0;
    }
    wii_log("spawn: free (joining thread)");
    void *ret = NULL;
    if (p->started) LWP_JoinThread(p->thread, &ret);
    for (int i = 0; i < WII_MAX_PROCS; i++)
        if (g_procs[i] == p) g_procs[i] = NULL;
    wii_dlclose(p->mod);
    if (p->argv) { for (int i = 0; i < p->argc; i++) free(p->argv[i]); free(p->argv); }
    wpipe_destroy(&p->in); wpipe_destroy(&p->out); wpipe_destroy(&p->err);
    free(p->stack);
    free(p);
    return 0;
}
