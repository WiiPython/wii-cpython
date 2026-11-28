/* wii_reclaim.h - end a sub-interpreter whose threads were force-stopped.
 *
 * Problem: a Python child (sub-interpreter) that never returns - `while True:
 * pass`, time.sleep(forever), a deadlock - can only be stopped by parking its OS
 * thread (LWP_SuspendThread).  That thread still HOLDS the interpreter's own GIL
 * and lives in its thread list.  Py_Finalize() later runs
 * finalize_subinterpreters(): _PyThreadState_Attach() on that interpreter waits
 * for its GIL forever, so the whole program hangs at the end.  And a non-daemon
 * threading.Thread of the child would make Py_EndInterpreter() wait in
 * threading._shutdown() for a thread that will never run again.
 *
 * Fix (this function), done right when the child is killed, so nothing is left
 * behind for Py_Finalize():
 *   1. park every OS thread that belongs to the interpreter (park callback);
 *   2. release the interpreter's GIL on behalf of the parked holder;
 *   3. enter the interpreter exactly like finalize_subinterpreters() does, make
 *      its threading._shutdown() a no-op (those threads are parked, joining them
 *      would block), and end it with Py_EndInterpreter() - which removes and
 *      clears all remaining thread states (_PyThreadState_RemoveExcept +
 *      _PyThreadState_DeleteList, the supported path for leftover threads).
 *
 * Shared by Modules/wiitoolsmodule.c (Wii) and the host test.  Needs
 * Py_BUILD_CORE (internal headers).
 */
#ifndef WII_RECLAIM_H
#define WII_RECLAIM_H

#include "Python.h"
#include "internal/pycore_interp.h"
#include "internal/pycore_runtime.h"    // _PyRuntimeState (HEAD_LOCK)
#include "internal/pycore_pystate.h"
#include "internal/pycore_condvar.h"    // PyMUTEX_T / PyCOND_T (pthread types)
#include "internal/pycore_gil.h"
#include <pthread.h>
#include <unistd.h>

/* Called for every OS thread id (PyThreadState.thread_id) of the interpreter. */
typedef void (*wii_park_fn)(unsigned long thread_id);

/* Returns the number of threads that were parked (>= 0), or -1 if `interp` is
 * the calling thread's own interpreter, -2 if no thread state could be made. */
static int
wii_reclaim_interp(PyInterpreterState *interp, wii_park_fn park)
{
    PyThreadState *cur = PyThreadState_Get();
    int parked = 0;
    int i, got = 0;
    struct _gil_runtime_state *gil;
    PyThreadState *ts, *other;

    if (cur->interp == interp)
        return -1;

    /* 1. park the interpreter's threads: they must never run again */
    if (park != NULL) {
        HEAD_LOCK(interp->runtime);
        for (ts = interp->threads.head; ts != NULL; ts = ts->next) {
            if (ts->thread_id != 0) {
                park(ts->thread_id);
                parked++;
            }
        }
        HEAD_UNLOCK(interp->runtime);
    }

    /* 2. the parked holder will never release the GIL: do it for it.  A parked
     * thread cannot be inside the GIL mutex for long; try for ~1 s, then go on
     * without the mutex rather than hang. */
    gil = interp->ceval.gil;
    for (i = 0; i < 100 && !got; i++) {
        if (pthread_mutex_trylock(&gil->mutex) == 0)
            got = 1;
        else
            usleep(10000);
    }
    _Py_atomic_store_int_relaxed(&gil->locked, 0);
    _Py_atomic_store_ptr_relaxed(&gil->last_holder, NULL);
    pthread_cond_signal(&gil->cond);       /* PyCOND_T is a pthread_cond_t here */
    if (got)
        pthread_mutex_unlock(&gil->mutex);

    /* 3. enter and end the interpreter, as finalize_subinterpreters() does */
    /* PyEval_SaveThread()/RestoreThread() are _PyThreadState_Detach()/_Attach() */
    (void)PyEval_SaveThread();                    /* detach the calling thread */
    ts = _PyThreadState_NewBound(interp, _PyThreadState_WHENCE_FINI);
    if (ts == NULL) {
        PyEval_RestoreThread(cur);
        return -2;
    }
    PyEval_RestoreThread(ts);                     /* enter the sub-interpreter */
    /* Py_EndInterpreter() -> make_pre_finalization_calls() loops for as long as
     * interp_has_threads() is true, i.e. while the interpreter still has thread
     * states that the threading module started (_whence == WHENCE_THREADING).
     * Ours are parked and never finish, so that loop would spin forever (100 %
     * CPU).  Mark every other thread state as a plain one: Py_EndInterpreter()
     * then removes and clears them itself (_PyThreadState_RemoveExcept). */
    HEAD_LOCK(interp->runtime);
    for (other = interp->threads.head; other != NULL; other = other->next) {
        if (other != ts)
            other->_whence = _PyThreadState_WHENCE_EXEC;
    }
    HEAD_UNLOCK(interp->runtime);
    /* ... and joining them in threading._shutdown() would block forever too */
    (void)PyRun_SimpleString(
        "import sys\n"
        "_t = sys.modules.get('threading')\n"
        "if _t is not None:\n"
        "    _t._shutdown = lambda: None\n");
    Py_EndInterpreter(ts);
    PyEval_RestoreThread(cur);                    /* back to the main interpreter */
    return parked;
}

#endif
