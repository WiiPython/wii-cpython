/* Python interpreter top-level routines, including init/exit */

#include "Python.h"
#include "pycore_audit.h"         // _PySys_ClearAuditHooks()
#include "pycore_call.h"          // _PyObject_CallMethod()
#include "pycore_ceval.h"         // _PyEval_FiniGIL()
#include "pycore_codecs.h"        // _PyCodec_Lookup()
#include "pycore_context.h"       // _PyContext_Init()
#include "pycore_crossinterp.h"   // _PyXI_Init(), _PyXI_InitTypes()
#include "pycore_dict.h"          // _PyDict_Fini()
#include "pycore_exceptions.h"    // _PyExc_InitTypes()
#include "pycore_fileutils.h"     // _Py_ResetForceASCII()
#include "pycore_floatobject.h"   // _PyFloat_InitTypes()
#include "pycore_freelist.h"      // _PyObject_ClearFreeLists()
#include "pycore_global_objects_fini_generated.h"  // _PyStaticObjects_CheckRefcnt()
#include "pycore_initconfig.h"    // _PyStatus_OK()
#include "pycore_interpolation.h" // _PyInterpolation_InitTypes()
#include "pycore_long.h"          // _PyLong_InitTypes()
#include "pycore_moduleobject.h"  // _PyModule_InitModuleDictWatcher()
#include "pycore_object.h"        // _PyDebug_PrintTotalRefs()
#include "pycore_obmalloc.h"      // _PyMem_init_obmalloc()
#include "pycore_optimizer.h"     // _Py_Executors_InvalidateAll
#include "pycore_pathconfig.h"    // _PyPathConfig_UpdateGlobal()
#include "pycore_pyerrors.h"      // _PyErr_Occurred()
#include "pycore_pylifecycle.h"   // _PyErr_Print()
#include "pycore_pymem.h"         // _PyObject_DebugMallocStats()
#include "pycore_pystate.h"       // _PyThreadState_GET()
#include "pycore_runtime.h"       // _Py_ID()
#include "pycore_runtime_init.h"  // _PyRuntimeState_INIT
#include "pycore_setobject.h"     // _PySet_NextEntry()
#include "pycore_stats.h"         // _PyStats_InterpInit()
#include "pycore_sysmodule.h"     // _PySys_ClearAttrString()
#include "pycore_traceback.h"     // _Py_DumpTracebackThreads()
#include "pycore_typeobject.h"    // _PyTypes_InitTypes()
#include "pycore_typevarobject.h" // _Py_clear_generic_types()
#include "pycore_unicodeobject.h" // _PyUnicode_InitTypes()
#include "pycore_uniqueid.h"      // _PyObject_FinalizeUniqueIdPool()
#include "pycore_warnings.h"      // _PyWarnings_InitState()
#include "pycore_weakref.h"       // _PyWeakref_GET_REF()
#ifdef _Py_JIT
#include "pycore_jit.h"           // _PyJIT_Fini()
#endif

//#define EXTERN_SD_IMPORT_TEST
//#define OS_REPORT_PYTHON_PRINT

#ifdef EXTERN_SD_IMPORT_TEST
#undef EXTERN_SD_IMPORT_TEST
#endif

#include "opcode.h"

#include <locale.h>               // setlocale()
#ifdef OS_REPORT_PYTHON_PRINT
#include <stdio.h>                // printf(), fflush()
#endif
#include <stdlib.h>               // getenv()
#ifdef HAVE_UNISTD_H
#  include <unistd.h>             // isatty()
#endif

#if defined(__APPLE__)
#  include <AvailabilityMacros.h>
#  include <TargetConditionals.h>
#  include <mach-o/loader.h>
// The os_log unified logging APIs were introduced in macOS 10.12, iOS 10.0,
// tvOS 10.0, and watchOS 3.0;
#  if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE
#    define HAS_APPLE_SYSTEM_LOG 1
#  elif defined(TARGET_OS_OSX) && TARGET_OS_OSX
#    if defined(MAC_OS_X_VERSION_10_12) && MAC_OS_X_VERSION_MIN_REQUIRED >= MAC_OS_X_VERSION_10_12
#      define HAS_APPLE_SYSTEM_LOG 1
#    else
#      define HAS_APPLE_SYSTEM_LOG 0
#    endif
#  else
#    define HAS_APPLE_SYSTEM_LOG 0
#  endif

#  if HAS_APPLE_SYSTEM_LOG
#    include <os/log.h>
#  endif
#endif

#ifdef HAVE_SIGNAL_H
#  include <signal.h>             // SIG_IGN
#endif

#ifdef HAVE_LANGINFO_H
#  include <langinfo.h>           // nl_langinfo(CODESET)
#endif

#ifdef HAVE_FCNTL_H
#  include <fcntl.h>              // F_GETFD
#endif

#ifdef MS_WINDOWS
#  undef BYTE
#endif

#define PUTS(fd, str) (void)_Py_write_noraise(fd, str, (int)strlen(str))


/* Forward declarations */
static PyStatus add_main_module(PyInterpreterState *interp);
static PyStatus init_import_site(void);
static PyStatus init_set_builtins_open(void);
static PyStatus init_sys_streams(PyThreadState *tstate);
#ifdef __ANDROID__
static PyStatus init_android_streams(PyThreadState *tstate);
#endif
#if defined(__APPLE__) && HAS_APPLE_SYSTEM_LOG
static PyStatus init_apple_streams(PyThreadState *tstate);
#endif
static void wait_for_thread_shutdown(PyThreadState *tstate);
static void finalize_subinterpreters(void);
static void call_ll_exitfuncs(_PyRuntimeState *runtime);

#define TP(msg) ((void)0)

/* The following places the `_PyRuntime` structure in a location that can be
 * found without any external information. This is meant to ease access to the
 * interpreter state for various runtime debugging tools, but is *not* an
 * officially supported feature */

/* Suppress deprecation warning for PyBytesObject.ob_shash */
_Py_COMP_DIAG_PUSH
_Py_COMP_DIAG_IGNORE_DEPR_DECLS

GENERATE_DEBUG_SECTION(PyRuntime, _PyRuntimeState _PyRuntime)
= _PyRuntimeState_INIT(_PyRuntime, _Py_Debug_Cookie);
_Py_COMP_DIAG_POP


static int runtime_initialized = 0;

PyStatus
_PyRuntime_Initialize(void)
{
    /* XXX We only initialize once in the process, which aligns with
       the static initialization of the former globals now found in
       _PyRuntime.  However, _PyRuntime *should* be initialized with
       every Py_Initialize() call, but doing so breaks the runtime.
       This is because the runtime state is not properly finalized
       currently. */
    if (runtime_initialized) {
        return _PyStatus_OK();
    }
    runtime_initialized = 1;

    return _PyRuntimeState_Init(&_PyRuntime);
}

void
_PyRuntime_Finalize(void)
{
    _PyRuntimeState_Fini(&_PyRuntime);
    runtime_initialized = 0;
}

int
Py_IsFinalizing(void)
{
    return _PyRuntimeState_GetFinalizing(&_PyRuntime) != NULL;
}

/* Hack to force loading of object files */
int (*_PyOS_mystrnicmp_hack)(const char *, const char *, Py_ssize_t) = \
    PyOS_mystrnicmp; /* Python/pystrcmp.o */


/* APIs to access the initialization flags
 *
 * Can be called prior to Py_Initialize.
 */

int
_Py_IsCoreInitialized(void)
{
    return _PyRuntime.core_initialized;
}

int
Py_IsInitialized(void)
{
    return _PyRuntime.initialized;
}


/* Helper functions to better handle the legacy C locale
 *
 * The legacy C locale assumes ASCII as the default text encoding, which
 * causes problems not only for the CPython runtime, but also other
 * components like GNU readline.
 *
 * Accordingly, when the CLI detects it, it attempts to coerce it to a
 * more capable UTF-8 based alternative as follows:
 *
 *     if (_Py_LegacyLocaleDetected()) {
 *         _Py_CoerceLegacyLocale();
 *     }
 *
 * See the documentation of the PYTHONCOERCECLOCALE setting for more details.
 *
 * Locale coercion also impacts the default error handler for the standard
 * streams: while the usual default is "strict", the default for the legacy
 * C locale and for any of the coercion target locales is "surrogateescape".
 */

int
_Py_LegacyLocaleDetected(int warn)
{
#ifndef MS_WINDOWS
    if (!warn) {
        const char *locale_override = getenv("LC_ALL");
        if (locale_override != NULL && *locale_override != '\0') {
            /* Don't coerce C locale if the LC_ALL environment variable
               is set */
            return 0;
        }
    }

    /* On non-Windows systems, the C locale is considered a legacy locale */
    /* XXX (ncoghlan): some platforms (notably Mac OS X) don't appear to treat
     *                 the POSIX locale as a simple alias for the C locale, so
     *                 we may also want to check for that explicitly.
     */
    const char *ctype_loc = setlocale(LC_CTYPE, NULL);
    if (ctype_loc == NULL) {
        return 0;
    }
    return (strcmp(ctype_loc, "C") == 0 || strcmp(ctype_loc, "POSIX") == 0);
#else
    /* Windows uses code pages instead of locales, so no locale is legacy */
    return 0;
#endif
}

#ifndef MS_WINDOWS
static const char *_C_LOCALE_WARNING =
    "Python runtime initialized with LC_CTYPE=C (a locale with default ASCII "
    "encoding), which may cause Unicode compatibility problems. Using C.UTF-8, "
    "C.utf8, or UTF-8 (if available) as alternative Unicode-compatible "
    "locales is recommended.\n";

static void
emit_stderr_warning_for_legacy_locale(_PyRuntimeState *runtime)
{
    const PyPreConfig *preconfig = &runtime->preconfig;
    if (preconfig->coerce_c_locale_warn && _Py_LegacyLocaleDetected(1)) {
        PySys_FormatStderr("%s", _C_LOCALE_WARNING);
    }
}
#endif   /* !defined(MS_WINDOWS) */

typedef struct _CandidateLocale {
    const char *locale_name; /* The locale to try as a coercion target */
} _LocaleCoercionTarget;

static _LocaleCoercionTarget _TARGET_LOCALES[] = {
    {"C.UTF-8"},
    {"C.utf8"},
    {"UTF-8"},
    {NULL}
};


int
_Py_IsLocaleCoercionTarget(const char *ctype_loc)
{
    const _LocaleCoercionTarget *target = NULL;
    for (target = _TARGET_LOCALES; target->locale_name; target++) {
        if (strcmp(ctype_loc, target->locale_name) == 0) {
            return 1;
        }
    }
    return 0;
}


#ifdef PY_COERCE_C_LOCALE
static const char C_LOCALE_COERCION_WARNING[] =
    "Python detected LC_CTYPE=C: LC_CTYPE coerced to %.20s (set another locale "
    "or PYTHONCOERCECLOCALE=0 to disable this locale coercion behavior).\n";

static int
_coerce_default_locale_settings(int warn, const _LocaleCoercionTarget *target)
{
    const char *newloc = target->locale_name;

    /* Reset locale back to currently configured defaults */
    _Py_SetLocaleFromEnv(LC_ALL);

    /* Set the relevant locale environment variable */
    if (setenv("LC_CTYPE", newloc, 1)) {
        fprintf(stderr,
                "Error setting LC_CTYPE, skipping C locale coercion\n");
        return 0;
    }
    if (warn) {
        fprintf(stderr, C_LOCALE_COERCION_WARNING, newloc);
    }

    /* Reconfigure with the overridden environment variables */
    _Py_SetLocaleFromEnv(LC_ALL);
    return 1;
}
#endif

int
_Py_CoerceLegacyLocale(int warn)
{
    int coerced = 0;
#ifdef PY_COERCE_C_LOCALE
    char *oldloc = NULL;

    oldloc = _PyMem_RawStrdup(setlocale(LC_CTYPE, NULL));
    if (oldloc == NULL) {
        return coerced;
    }

    const char *locale_override = getenv("LC_ALL");
    if (locale_override == NULL || *locale_override == '\0') {
        /* LC_ALL is also not set (or is set to an empty string) */
        const _LocaleCoercionTarget *target = NULL;
        for (target = _TARGET_LOCALES; target->locale_name; target++) {
            const char *new_locale = setlocale(LC_CTYPE,
                                               target->locale_name);
            if (new_locale != NULL) {
#if !defined(_Py_FORCE_UTF8_LOCALE) && defined(HAVE_LANGINFO_H) && defined(CODESET)
                /* Also ensure that nl_langinfo works in this locale */
                char *codeset = nl_langinfo(CODESET);
                if (!codeset || *codeset == '\0') {
                    /* CODESET is not set or empty, so skip coercion */
                    new_locale = NULL;
                    _Py_SetLocaleFromEnv(LC_CTYPE);
                    continue;
                }
#endif
                /* Successfully configured locale, so make it the default */
                coerced = _coerce_default_locale_settings(warn, target);
                goto done;
            }
        }
    }
    /* No C locale warning here, as Py_Initialize will emit one later */

    setlocale(LC_CTYPE, oldloc);

done:
    PyMem_RawFree(oldloc);
#endif
    return coerced;
}

/* _Py_SetLocaleFromEnv() is a wrapper around setlocale(category, "") to
 * isolate the idiosyncrasies of different libc implementations. It reads the
 * appropriate environment variable and uses its value to select the locale for
 * 'category'. */
char *
_Py_SetLocaleFromEnv(int category)
{
    char *res;
#ifdef __ANDROID__
    const char *locale;
    const char **pvar;
#ifdef PY_COERCE_C_LOCALE
    const char *coerce_c_locale;
#endif
    const char *utf8_locale = "C.UTF-8";
    const char *env_var_set[] = {
        "LC_ALL",
        "LC_CTYPE",
        "LANG",
        NULL,
    };

    /* Android setlocale(category, "") doesn't check the environment variables
     * and incorrectly sets the "C" locale at API 24 and older APIs. We only
     * check the environment variables listed in env_var_set. */
    for (pvar=env_var_set; *pvar; pvar++) {
        locale = getenv(*pvar);
        if (locale != NULL && *locale != '\0') {
            if (strcmp(locale, utf8_locale) == 0 ||
                    strcmp(locale, "en_US.UTF-8") == 0) {
                return setlocale(category, utf8_locale);
            }
            return setlocale(category, "C");
        }
    }

    /* Android uses UTF-8, so explicitly set the locale to C.UTF-8 if none of
     * LC_ALL, LC_CTYPE, or LANG is set to a non-empty string.
     * Quote from POSIX section "8.2 Internationalization Variables":
     * "4. If the LANG environment variable is not set or is set to the empty
     * string, the implementation-defined default locale shall be used." */

#ifdef PY_COERCE_C_LOCALE
    coerce_c_locale = getenv("PYTHONCOERCECLOCALE");
    if (coerce_c_locale == NULL || strcmp(coerce_c_locale, "0") != 0) {
        /* Some other ported code may check the environment variables (e.g. in
         * extension modules), so we make sure that they match the locale
         * configuration */
        if (setenv("LC_CTYPE", utf8_locale, 1)) {
            fprintf(stderr, "Warning: failed setting the LC_CTYPE "
                            "environment variable to %s\n", utf8_locale);
        }
    }
#endif
    res = setlocale(category, utf8_locale);
#else /* !defined(__ANDROID__) */
    res = setlocale(category, "");
#endif
    _Py_ResetForceASCII();
    return res;
}


static int
interpreter_update_config(PyThreadState *tstate, int only_update_path_config)
{
    const PyConfig *config = &tstate->interp->config;

    if (!only_update_path_config) {
        PyStatus status = _PyConfig_Write(config, tstate->interp->runtime);
        if (_PyStatus_EXCEPTION(status)) {
            _PyErr_SetFromPyStatus(status);
            return -1;
        }
    }

    if (_Py_IsMainInterpreter(tstate->interp)) {
        PyStatus status = _PyPathConfig_UpdateGlobal(config);
        if (_PyStatus_EXCEPTION(status)) {
            _PyErr_SetFromPyStatus(status);
            return -1;
        }
    }

    tstate->interp->long_state.max_str_digits = config->int_max_str_digits;

    // Update the sys module for the new configuration
    if (_PySys_UpdateConfig(tstate) < 0) {
        return -1;
    }
    return 0;
}


/* Global initializations.  Can be undone by Py_Finalize().  Don't
   call this twice without an intervening Py_Finalize() call.

   Every call to Py_InitializeFromConfig, Py_Initialize or Py_InitializeEx
   must have a corresponding call to Py_Finalize.

   Locking: you must hold the interpreter lock while calling these APIs.
   (If the lock has not yet been initialized, that's equivalent to
   having the lock, but you cannot use multiple threads.)

*/

static PyStatus
pyinit_core_reconfigure(_PyRuntimeState *runtime,
                        PyThreadState **tstate_p,
                        const PyConfig *config)
{
    PyStatus status;
    PyThreadState *tstate = _PyThreadState_GET();
    if (!tstate) {
        return _PyStatus_ERR("failed to read thread state");
    }
    *tstate_p = tstate;

    PyInterpreterState *interp = tstate->interp;
    if (interp == NULL) {
        return _PyStatus_ERR("can't make main interpreter");
    }
    assert(interp->_ready);

    status = _PyConfig_Write(config, runtime);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyConfig_Copy(&interp->config, config);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    config = _PyInterpreterState_GetConfig(interp);

    if (config->_install_importlib) {
        status = _PyPathConfig_UpdateGlobal(config);
        if (_PyStatus_EXCEPTION(status)) {
            return status;
        }
    }
    return _PyStatus_OK();
}


static PyStatus
pycore_init_runtime(_PyRuntimeState *runtime,
                    const PyConfig *config)
{
    if (runtime->initialized) {
        return _PyStatus_ERR("main interpreter already initialized");
    }

    PyStatus status = _PyConfig_Write(config, runtime);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    /* Py_Finalize leaves _Py_Finalizing set in order to help daemon
     * threads behave a little more gracefully at interpreter shutdown.
     * We clobber it here so the new interpreter can start with a clean
     * slate.
     *
     * However, this may still lead to misbehaviour if there are daemon
     * threads still hanging around from a previous Py_Initialize/Finalize
     * pair :(
     */
    _PyRuntimeState_SetFinalizing(runtime, NULL);

    _Py_InitVersion();
    _Py_DumpTraceback_Init();

    status = _Py_HashRandomization_Init(config);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyImport_Init();
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyInterpreterState_Enable(runtime);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    return _PyStatus_OK();
}


static PyStatus
init_interp_settings(PyInterpreterState *interp,
                     const PyInterpreterConfig *config)
{
    assert(interp->feature_flags == 0);

    if (config->use_main_obmalloc) {
        interp->feature_flags |= Py_RTFLAGS_USE_MAIN_OBMALLOC;
    }
    else if (!config->check_multi_interp_extensions) {
        /* The reason: PyModuleDef.m_base.m_copy leaks objects between
           interpreters. */
        return _PyStatus_ERR("per-interpreter obmalloc does not support "
                             "single-phase init extension modules");
    }
#ifdef Py_GIL_DISABLED
    if (!_Py_IsMainInterpreter(interp) &&
        !config->check_multi_interp_extensions)
    {
        return _PyStatus_ERR("The free-threaded build does not support "
                             "single-phase init extension modules in "
                             "subinterpreters");
    }
#endif

    if (config->allow_fork) {
        interp->feature_flags |= Py_RTFLAGS_FORK;
    }
    if (config->allow_exec) {
        interp->feature_flags |= Py_RTFLAGS_EXEC;
    }
    // Note that fork+exec is always allowed.

    if (config->allow_threads) {
        interp->feature_flags |= Py_RTFLAGS_THREADS;
    }
    if (config->allow_daemon_threads) {
        interp->feature_flags |= Py_RTFLAGS_DAEMON_THREADS;
    }

    if (config->check_multi_interp_extensions) {
        interp->feature_flags |= Py_RTFLAGS_MULTI_INTERP_EXTENSIONS;
    }

    switch (config->gil) {
    case PyInterpreterConfig_DEFAULT_GIL: break;
    case PyInterpreterConfig_SHARED_GIL: break;
    case PyInterpreterConfig_OWN_GIL: break;
    default:
        return _PyStatus_ERR("invalid interpreter config 'gil' value");
    }

    return _PyStatus_OK();
}


static void
init_interp_create_gil(PyThreadState *tstate, int gil)
{
    TP("create_gil: enter");
    /* finalize_interp_delete() comment explains why _PyEval_FiniGIL() is
       only called here. */
    // XXX This is broken with a per-interpreter GIL.
    TP("create_gil: before _PyEval_FiniGIL");
    _PyEval_FiniGIL(tstate->interp);

    /* Auto-thread-state API */
    TP("create_gil: before _PyGILState_SetTstate");
    _PyGILState_SetTstate(tstate);

    int own_gil = (gil == PyInterpreterConfig_OWN_GIL);

    /* Create the GIL and take it */
    TP("create_gil: before _PyEval_InitGIL");
    _PyEval_InitGIL(tstate, own_gil);
    TP("create_gil: ok");
}

static int
builtins_dict_watcher(PyDict_WatchEvent event, PyObject *dict, PyObject *key, PyObject *new_value)
{
    PyInterpreterState *interp = _PyInterpreterState_GET();
#ifdef _Py_TIER2
    if (interp->rare_events.builtin_dict < _Py_MAX_ALLOWED_BUILTINS_MODIFICATIONS) {
        _Py_Executors_InvalidateAll(interp, 1);
    }
#endif
    RARE_EVENT_INTERP_INC(interp, builtin_dict);
    return 0;
}

static PyStatus
pycore_create_interpreter(_PyRuntimeState *runtime,
                          const PyConfig *src_config,
                          PyThreadState **tstate_p)
{
    TP("create_interp: enter");
    PyStatus status;
    PyInterpreterState *interp;
    TP("create_interp: before _PyInterpreterState_New");
    status = _PyInterpreterState_New(NULL, &interp);
    if (_PyStatus_EXCEPTION(status)) {
        TP("create_interp: _PyInterpreterState_New failed");
        return status;
    }
    assert(interp != NULL);
    assert(_Py_IsMainInterpreter(interp));
    _PyInterpreterState_SetWhence(interp, _PyInterpreterState_WHENCE_RUNTIME);
    interp->_ready = 1;

    /* Initialize the module dict watcher early, before any modules are created */
    TP("create_interp: before module dict watcher");
    if (_PyModule_InitModuleDictWatcher(interp) != 0) {
        TP("create_interp: module dict watcher failed");
        return _PyStatus_ERR("failed to initialize module dict watcher");
    }

    TP("create_interp: before config copy");
    status = _PyConfig_Copy(&interp->config, src_config);
    if (_PyStatus_EXCEPTION(status)) {
        TP("create_interp: config copy failed");
        return status;
    }

    /* Auto-thread-state API */
    TP("create_interp: before GILState init");
    status = _PyGILState_Init(interp);
    if (_PyStatus_EXCEPTION(status)) {
        TP("create_interp: GILState init failed");
        return status;
    }

    PyInterpreterConfig config = _PyInterpreterConfig_LEGACY_INIT;
    // The main interpreter always has its own GIL and supports single-phase
    // init extensions.
    config.gil = PyInterpreterConfig_OWN_GIL;
    config.check_multi_interp_extensions = 0;
    TP("create_interp: before init_interp_settings");
    status = init_interp_settings(interp, &config);
    if (_PyStatus_EXCEPTION(status)) {
        TP("create_interp: init_interp_settings failed");
        return status;
    }

    // This could be done in init_interpreter() (in pystate.c) if it
    // didn't depend on interp->feature_flags being set already.
    TP("create_interp: before _PyObject_InitState");
    status = _PyObject_InitState(interp);
    if (_PyStatus_EXCEPTION(status)) {
        TP("create_interp: _PyObject_InitState failed");
        return status;
    }

#ifdef Py_STATS
    // initialize pystats.  This must be done after the settings are loaded.
    status = _PyStats_InterpInit(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
#endif

    // initialize the interp->obmalloc state.  This must be done after
    // the settings are loaded (so that feature_flags are set) but before
    // any calls are made to obmalloc functions.
    TP("create_interp: before obmalloc init");
    if (_PyMem_init_obmalloc(interp) < 0) {
        TP("create_interp: obmalloc init failed");
        return _PyStatus_NO_MEMORY();
    }

    TP("create_interp: before tracemalloc init");
    status = _PyTraceMalloc_Init();
    if (_PyStatus_EXCEPTION(status)) {
        TP("create_interp: tracemalloc init failed");
        return status;
    }

    TP("create_interp: before ThreadState_New");
    PyThreadState *tstate = _PyThreadState_New(interp,
                                               _PyThreadState_WHENCE_INIT);
    if (tstate == NULL) {
        TP("create_interp: ThreadState_New failed");
        return _PyStatus_ERR("can't make first thread");
    }
    runtime->main_tstate = tstate;
    _PyThreadState_Bind(tstate);

    TP("create_interp: before create_gil");
    init_interp_create_gil(tstate, config.gil);
    TP("create_interp: ok");

    *tstate_p = tstate;
    return _PyStatus_OK();
}


static PyStatus
pycore_init_global_objects(PyInterpreterState *interp)
{
    PyStatus status;

    _PyFloat_InitState(interp);

    status = _PyUnicode_InitGlobalObjects(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    _PyUnicode_InitState(interp);

    if (_Py_IsMainInterpreter(interp)) {
        _Py_GetConstant_Init();
    }

    return _PyStatus_OK();
}


static PyStatus
pycore_init_types(PyInterpreterState *interp)
{
    PyStatus status;

    status = _PyTypes_InitTypes(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyLong_InitTypes(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyUnicode_InitTypes(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyFloat_InitTypes(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    if (_PyExc_InitTypes(interp) < 0) {
        return _PyStatus_ERR("failed to initialize an exception type");
    }

    status = _PyExc_InitGlobalObjects(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyExc_InitState(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyErr_InitTypes(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyContext_Init(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyXI_InitTypes(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyInterpolation_InitTypes(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyDateTime_InitTypes(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    return _PyStatus_OK();
}

static PyStatus
pycore_init_builtins(PyThreadState *tstate)
{
    PyInterpreterState *interp = tstate->interp;

    PyObject *bimod = _PyBuiltin_Init(interp);
    if (bimod == NULL) {
        goto error;
    }

    PyObject *modules = _PyImport_GetModules(interp);
    if (_PyImport_FixupBuiltin(tstate, bimod, "builtins", modules) < 0) {
        goto error;
    }

    PyObject *builtins_dict = PyModule_GetDict(bimod);
    if (builtins_dict == NULL) {
        goto error;
    }
    interp->builtins = Py_NewRef(builtins_dict);

    PyObject *isinstance = PyDict_GetItemWithError(builtins_dict, &_Py_ID(isinstance));
    if (!isinstance) {
        goto error;
    }
    interp->callable_cache.isinstance = isinstance;

    PyObject *len = PyDict_GetItemWithError(builtins_dict, &_Py_ID(len));
    if (!len) {
        goto error;
    }
    interp->callable_cache.len = len;

    PyObject *all = PyDict_GetItemWithError(builtins_dict, &_Py_ID(all));
    if (!all) {
        goto error;
    }

    PyObject *any = PyDict_GetItemWithError(builtins_dict, &_Py_ID(any));
    if (!any) {
        goto error;
    }

    interp->common_consts[CONSTANT_ASSERTIONERROR] = PyExc_AssertionError;
    interp->common_consts[CONSTANT_NOTIMPLEMENTEDERROR] = PyExc_NotImplementedError;
    interp->common_consts[CONSTANT_BUILTIN_TUPLE] = (PyObject*)&PyTuple_Type;
    interp->common_consts[CONSTANT_BUILTIN_ALL] = all;
    interp->common_consts[CONSTANT_BUILTIN_ANY] = any;
    interp->common_consts[CONSTANT_BUILTIN_LIST] = (PyObject*)&PyList_Type;
    interp->common_consts[CONSTANT_BUILTIN_SET] = (PyObject*)&PySet_Type;

    for (int i=0; i < NUM_COMMON_CONSTANTS; i++) {
        assert(interp->common_consts[i] != NULL);
    }

    PyObject *list_append = _PyType_Lookup(&PyList_Type, &_Py_ID(append));
    if (list_append == NULL) {
        goto error;
    }
    interp->callable_cache.list_append = list_append;

    PyObject *object__getattribute__ = _PyType_Lookup(&PyBaseObject_Type, &_Py_ID(__getattribute__));
    if (object__getattribute__ == NULL) {
        goto error;
    }
    interp->callable_cache.object__getattribute__ = object__getattribute__;

    if (_PyType_InitSlotDefs(interp) < 0) {
        return _PyStatus_ERR("failed to init slotdefs");
    }

    if (_PyBuiltins_AddExceptions(bimod) < 0) {
        return _PyStatus_ERR("failed to add exceptions to builtins");
    }

    interp->builtins_copy = PyDict_Copy(interp->builtins);
    if (interp->builtins_copy == NULL) {
        goto error;
    }
    Py_DECREF(bimod);

    if (_PyImport_InitDefaultImportFunc(interp) < 0) {
        goto error;
    }

    assert(!_PyErr_Occurred(tstate));
    return _PyStatus_OK();

error:
    Py_XDECREF(bimod);
    return _PyStatus_ERR("can't initialize builtins module");
}


static PyStatus
pycore_interp_init(PyThreadState *tstate)
{
    _PyThreadStateImpl *_tstate = (_PyThreadStateImpl *)tstate;
    if (_tstate->c_stack_hard_limit == 0) {
        _Py_InitializeRecursionLimits(tstate);
    }
    PyInterpreterState *interp = tstate->interp;
    PyStatus status;
    PyObject *sysmod = NULL;

    // Create singletons before the first PyType_Ready() call, since
    // PyType_Ready() uses singletons like the Unicode empty string (tp_doc)
    // and the empty tuple singletons (tp_bases).
    status = pycore_init_global_objects(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyCode_Init(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyDtoa_Init(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    // The GC must be initialized before the first GC collection.
    status = _PyGC_Init(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = pycore_init_types(interp);
    if (_PyStatus_EXCEPTION(status)) {
        goto done;
    }

    if (_PyWarnings_InitState(interp) < 0) {
        return _PyStatus_ERR("can't initialize warnings");
    }

    status = _PyAtExit_Init(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PySys_Create(tstate, &sysmod);
    if (_PyStatus_EXCEPTION(status)) {
        goto done;
    }

    status = pycore_init_builtins(tstate);
    if (_PyStatus_EXCEPTION(status)) {
        goto done;
    }

    status = _PyXI_Init(interp);
    if (_PyStatus_EXCEPTION(status)) {
        goto done;
    }

    const PyConfig *config = _PyInterpreterState_GetConfig(interp);

    status = _PyImport_InitCore(tstate, sysmod, config->_install_importlib);
    if (_PyStatus_EXCEPTION(status)) {
        goto done;
    }

done:
    /* sys.modules['sys'] contains a strong reference to the module */
    Py_XDECREF(sysmod);
    return status;
}

static PyStatus
pyinit_config(_PyRuntimeState *runtime,
              PyThreadState **tstate_p,
              const PyConfig *config)
{
    TP("pyinit_config: enter");
    PyStatus status = pycore_init_runtime(runtime, config);
    if (_PyStatus_EXCEPTION(status)) {
        TP("pyinit_config: pycore_init_runtime failed");
        return status;
    }

    PyThreadState *tstate;
    TP("pyinit_config: before create_interpreter");
    status = pycore_create_interpreter(runtime, config, &tstate);
    if (_PyStatus_EXCEPTION(status)) {
        TP("pyinit_config: create_interpreter failed");
        return status;
    }
    *tstate_p = tstate;

    TP("pyinit_config: before interp_init");
    status = pycore_interp_init(tstate);
    if (_PyStatus_EXCEPTION(status)) {
        TP("pyinit_config: interp_init failed");
        return status;
    }

    /* Only when we get here is the runtime core fully initialized */
    runtime->core_initialized = 1;
    TP("pyinit_config: ok");
    return _PyStatus_OK();
}


PyStatus
_Py_PreInitializeFromPyArgv(const PyPreConfig *src_config, const _PyArgv *args)
{
    PyStatus status;

    if (src_config == NULL) {
        return _PyStatus_ERR("preinitialization config is NULL");
    }

    status = _PyRuntime_Initialize();
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    _PyRuntimeState *runtime = &_PyRuntime;

    if (runtime->preinitialized) {
        /* If it's already configured: ignored the new configuration */
        return _PyStatus_OK();
    }

    /* Note: preinitializing remains 1 on error, it is only set to 0
       at exit on success. */
    runtime->preinitializing = 1;

    PyPreConfig config;

    status = _PyPreConfig_InitFromPreConfig(&config, src_config);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyPreConfig_Read(&config, args);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = _PyPreConfig_Write(&config);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    runtime->preinitializing = 0;
    runtime->preinitialized = 1;
    return _PyStatus_OK();
}


PyStatus
Py_PreInitializeFromBytesArgs(const PyPreConfig *src_config, Py_ssize_t argc, char **argv)
{
    _PyArgv args = {.use_bytes_argv = 1, .argc = argc, .bytes_argv = argv};
    return _Py_PreInitializeFromPyArgv(src_config, &args);
}


PyStatus
Py_PreInitializeFromArgs(const PyPreConfig *src_config, Py_ssize_t argc, wchar_t **argv)
{
    _PyArgv args = {.use_bytes_argv = 0, .argc = argc, .wchar_argv = argv};
    return _Py_PreInitializeFromPyArgv(src_config, &args);
}


PyStatus
Py_PreInitialize(const PyPreConfig *src_config)
{
    return _Py_PreInitializeFromPyArgv(src_config, NULL);
}


PyStatus
_Py_PreInitializeFromConfig(const PyConfig *config,
                            const _PyArgv *args)
{
    assert(config != NULL);

    PyStatus status = _PyRuntime_Initialize();
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    _PyRuntimeState *runtime = &_PyRuntime;

    if (runtime->preinitialized) {
        /* Already initialized: do nothing */
        return _PyStatus_OK();
    }

    PyPreConfig preconfig;

    _PyPreConfig_InitFromConfig(&preconfig, config);

    if (!config->parse_argv) {
        return Py_PreInitialize(&preconfig);
    }
    else if (args == NULL) {
        _PyArgv config_args = {
            .use_bytes_argv = 0,
            .argc = config->argv.length,
            .wchar_argv = config->argv.items};
        return _Py_PreInitializeFromPyArgv(&preconfig, &config_args);
    }
    else {
        return _Py_PreInitializeFromPyArgv(&preconfig, args);
    }
}


/* Begin interpreter initialization
 *
 * On return, the first thread and interpreter state have been created,
 * but the compiler, signal handling, multithreading and
 * multiple interpreter support, and codec infrastructure are not yet
 * available.
 *
 * The import system will support builtin and frozen modules only.
 * The only supported io is writing to sys.stderr
 *
 * If any operation invoked by this function fails, a fatal error is
 * issued and the function does not return.
 *
 * Any code invoked from this function should *not* assume it has access
 * to the Python C API (unless the API is explicitly listed as being
 * safe to call without calling Py_Initialize first)
 */
static PyStatus
pyinit_core(_PyRuntimeState *runtime,
            const PyConfig *src_config,
            PyThreadState **tstate_p)
{
    TP("10.0,3");
    PyStatus status;
    TP("10.0,6");
    status = _Py_PreInitializeFromConfig(src_config, NULL);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    TP("10.1");
    PyConfig config;
    PyConfig_InitPythonConfig(&config);

    status = _PyConfig_Copy(&config, src_config);
    if (_PyStatus_EXCEPTION(status)) {
        goto done;
    }
    TP("10.2");
    // Read the configuration, but don't compute the path configuration
    // (it is computed in the main init).
    status = _PyConfig_Read(&config, 0);
    if (_PyStatus_EXCEPTION(status)) {
        goto done;
    }
    TP("10.3");
    {
        char msg[64];
        snprintf(msg, sizeof(msg), "core_initialized=%d", runtime->core_initialized);
        TP(msg);
    }
    if (!runtime->core_initialized) {
        TP("10.3.1");
        TP("hello");
        status = pyinit_config(runtime, tstate_p, &config);
    }
    else {
        TP("10.3.2");
        status = pyinit_core_reconfigure(runtime, tstate_p, &config);
    }
    TP("10.3.3");
    if (_PyStatus_EXCEPTION(status)) {
        TP("10.3.4");
        goto done;
    }
    TP("10.4");
done:
    TP("10.5");
    PyConfig_Clear(&config);
    return status;
}


/* Py_Initialize() has already been called: update the main interpreter
   configuration. Example of bpo-34008: Py_Main() called after
   Py_Initialize(). */
static PyStatus
pyinit_main_reconfigure(PyThreadState *tstate)
{
    if (interpreter_update_config(tstate, 0) < 0) {
        return _PyStatus_ERR("fail to reconfigure Python");
    }
    return _PyStatus_OK();
}


#ifdef Py_DEBUG
static void
run_presite(PyThreadState *tstate)
{
    PyInterpreterState *interp = tstate->interp;
    const PyConfig *config = _PyInterpreterState_GetConfig(interp);

    if (!config->run_presite) {
        return;
    }

    PyObject *presite_modname = PyUnicode_FromWideChar(
        config->run_presite,
        wcslen(config->run_presite)
    );
    if (presite_modname == NULL) {
        fprintf(stderr, "Could not convert pre-site module name to unicode\n");
    }
    else {
        PyObject *presite = PyImport_Import(presite_modname);
        if (presite == NULL) {
            fprintf(stderr, "pre-site import failed:\n");
            _PyErr_Print(tstate);
        }
        Py_XDECREF(presite);
        Py_DECREF(presite_modname);
    }
}
#endif


static PyStatus
init_interp_main(PyThreadState *tstate)
{
    assert(!_PyErr_Occurred(tstate));

    TP("31.1");

    PyStatus status;
    int is_main_interp = _Py_IsMainInterpreter(tstate->interp);
    PyInterpreterState *interp = tstate->interp;
    const PyConfig *config = _PyInterpreterState_GetConfig(interp);
    TP("31.2");
    if (!config->_install_importlib) {
        /* Special mode for freeze_importlib: run with no import system
         *
         * This means anything which needs support from extension modules
         * or pure Python code in the standard library won't work.
         */
        if (is_main_interp) {
            interp->runtime->initialized = 1;
        }
        return _PyStatus_OK();
    }
    TP("31.3");
    TP("31.3.0");

    // Initialize the import-related configuration.
    status = _PyConfig_InitImportConfig(&interp->config);
    TP("31.3.1");
    if (_PyStatus_EXCEPTION(status)) {
        TP("31.3.2");
        return status;
    }
    TP("31.3.3");
    if (interpreter_update_config(tstate, 1) < 0) {
        TP("31.3.4");
        return _PyStatus_ERR("failed to update the Python config");
    }
    TP("31.3.5");
    status = _PyImport_InitExternal(tstate);
    TP("31.3.6");
    if (_PyStatus_EXCEPTION(status)) {
        TP("31.3.7");
        return status;
    }
    TP("31.4");

    if (is_main_interp) {
        /* initialize the faulthandler module */
        status = _PyFaulthandler_Init(config->faulthandler);
        if (_PyStatus_EXCEPTION(status)) {
            return status;
        }
    }

    status = _PyUnicode_InitEncodings(tstate);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    TP("31.5");

    if (is_main_interp) {
        if (_PySignal_Init(config->install_signal_handlers) < 0) {
            return _PyStatus_ERR("can't initialize signals");
        }

        if (config->tracemalloc) {
           if (_PyTraceMalloc_Start(config->tracemalloc) < 0) {
                return _PyStatus_ERR("can't start tracemalloc");
            }
        }

#ifdef PY_HAVE_PERF_TRAMPOLINE
        if (config->perf_profiling) {
            _PyPerf_Callbacks *cur_cb;
            if (config->perf_profiling == 1) {
                cur_cb = &_Py_perfmap_callbacks;
            }
            else {
                cur_cb = &_Py_perfmap_jit_callbacks;
            }
            if (_PyPerfTrampoline_SetCallbacks(cur_cb) < 0 ||
                    _PyPerfTrampoline_Init(config->perf_profiling) < 0) {
                return _PyStatus_ERR("can't initialize the perf trampoline");
            }
        }
#endif
    }
    TP("31.6");

    status = init_sys_streams(tstate);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

    status = init_set_builtins_open();
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

#ifdef __ANDROID__
    status = init_android_streams(tstate);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
#endif
#if defined(__APPLE__) && HAS_APPLE_SYSTEM_LOG
    if (config->use_system_logger) {
        status = init_apple_streams(tstate);
        if (_PyStatus_EXCEPTION(status)) {
            return status;
        }
    }
#endif

#ifdef Py_DEBUG
    run_presite(tstate);
#endif

    status = add_main_module(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    TP("31.7");

    if (is_main_interp) {
        /* Initialize warnings. */
        PyObject *warnoptions;
        if (PySys_GetOptionalAttrString("warnoptions", &warnoptions) < 0) {
            return _PyStatus_ERR("can't initialize warnings");
        }
        TP("31.8");
        if (warnoptions != NULL && PyList_Check(warnoptions) &&
            PyList_Size(warnoptions) > 0)
        {
            PyObject *warnings_module = PyImport_ImportModule("warnings");
            if (warnings_module == NULL) {
                fprintf(stderr, "'import warnings' failed; traceback:\n");
                _PyErr_Print(tstate);
            }
            Py_XDECREF(warnings_module);
        }
        Py_XDECREF(warnoptions);

        interp->runtime->initialized = 1;
    }
    TP("31.9");

    if (config->site_import) {
        status = init_import_site();
        if (_PyStatus_EXCEPTION(status)) {
            return status;
        }
    }

    // Initialize lazy imports based on configuration. Do this after site
    // module is imported to avoid circular imports during startup.
    if (config->lazy_imports != -1) {
        PyImport_LazyImportsMode lazy_mode;
        if (config->lazy_imports == 1) {
            lazy_mode = PyImport_LAZY_ALL;
        }
        else {
            lazy_mode = PyImport_LAZY_NONE;
        }
        if (PyImport_SetLazyImportsMode(lazy_mode) < 0) {
            return _PyStatus_ERR("failed to set lazy imports mode");
        }
    }
    TP("31.10");
    // If config->lazy_imports == -1, use the default mode, no change needed.

    if (is_main_interp) {
#ifndef MS_WINDOWS
        emit_stderr_warning_for_legacy_locale(interp->runtime);
#endif
    }

    // Turn on experimental tier 2 (uops-based) optimizer
    // This is also needed when the JIT is enabled
#ifdef _Py_TIER2
    if (is_main_interp) {
        int enabled = 1;
#if _Py_TIER2 & 2
        enabled = 0;
#endif
        char *env = Py_GETENV("PYTHON_JIT");
        if (env && *env != '\0') {
            // PYTHON_JIT=0|1 overrides the default
            enabled = *env != '0';
        }
        if (enabled) {
#ifdef _Py_JIT
            // perf profiler works fine with tier 2 interpreter, so
            // only checking for a "real JIT".
            if (config->perf_profiling > 0) {
                (void)PyErr_WarnEx(
                    PyExc_RuntimeWarning,
                    "JIT deactivated as perf profiling support is active",
                    0);
            } else
#endif
            {
                interp->jit = true;
            }
        }
    }
#endif

    if (!is_main_interp) {
        // The main interpreter is handled in Py_Main(), for now.
        if (config->sys_path_0 != NULL) {
            PyObject *path0 = PyUnicode_FromWideChar(config->sys_path_0, -1);
            if (path0 == NULL) {
                return _PyStatus_ERR("can't initialize sys.path[0]");
            }
            PyObject *sysdict = interp->sysdict;
            if (sysdict == NULL) {
                Py_DECREF(path0);
                return _PyStatus_ERR("can't initialize sys.path[0]");
            }
            PyObject *sys_path = PyDict_GetItemWithError(sysdict, &_Py_ID(path));
            if (sys_path == NULL) {
                Py_DECREF(path0);
                return _PyStatus_ERR("can't initialize sys.path[0]");
            }
            int res = PyList_Insert(sys_path, 0, path0);
            Py_DECREF(path0);
            if (res) {
                return _PyStatus_ERR("can't initialize sys.path[0]");
            }
        }
    }
    TP("31.11");


    interp->dict_state.watchers[0] = &builtins_dict_watcher;
    if (PyDict_Watch(0, interp->builtins) != 0) {
        return _PyStatus_ERR("failed to set builtin dict watcher");
    }
    TP("31.12");

    assert(!_PyErr_Occurred(tstate));

    return _PyStatus_OK();
}


/* Update interpreter state based on supplied configuration settings
 *
 * After calling this function, most of the restrictions on the interpreter
 * are lifted. The only remaining incomplete settings are those related
 * to the main module (sys.argv[0], __main__ metadata)
 *
 * Calling this when the interpreter is not initializing, is already
 * initialized or without a valid current thread state is a fatal error.
 * Other errors should be reported as normal Python exceptions with a
 * non-zero return code.
 */
static PyStatus
pyinit_main(PyThreadState *tstate)
{
    TP("30.1");
    PyInterpreterState *interp = tstate->interp;
    TP("30.2");
    if (!interp->runtime->core_initialized) {
        TP("30.3");
        return _PyStatus_ERR("runtime core not initialized");
    }

    if (interp->runtime->initialized) {
        TP("30.4");
        return pyinit_main_reconfigure(tstate);
    }
    TP("30.5");
    PyStatus status = init_interp_main(tstate);
    TP("30.6");
    if (_PyStatus_EXCEPTION(status)) {
        TP("30.7");
        return status;
    }
    TP("30.8");
    return _PyStatus_OK();
}

#ifdef __WII__
#include <fat.h>
#include <ogc/lwp.h>          /* LWP_SetThreadPriority, LWP_GetSelf */
#include <dirent.h>               // opendir() for device-availability probe
#include <sys/stat.h>            // mkdir() for the pip config dir
#include <string.h>              // strcmp/strncmp/strchr for config.ini parsing
#include "../dlfcn/wii_dlfcn.h"
#include "../bitmap/include/render_text.h"

/* --- Wii device resolution (sd:/ vs usb:/) + config.ini -------------------
 * The import prefix is chosen at boot from an available storage device.
 * config.ini (key=value, only key: default-device=sd|usb) lives under
 * {dev}:/python/config.ini.  See docs/superpowers/specs/2026-10-01-*. */

/* 1 if the device root (e.g. "sd:/") is mounted/accessible. */
static int wii_device_available(const char *dev_root)
{
    DIR *d = opendir(dev_root);
    if (d) { closedir(d); return 1; }
    return 0;
}

/* Read default-device from {confdev}:/{prefix}/config.ini into out[n].
 * Returns 1 if the key was found, else 0. */
static int wii_read_default_device(const char *confdev, const char *prefix,
                                   char *out, size_t n)
{
    char path[96];
    snprintf(path, sizeof(path), "%s:/%s/config.ini", confdev, prefix);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[160];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || *p == '\0') continue;
        if (strncmp(p, "default-device", 14) == 0) {
            char *eq = strchr(p, '=');
            if (eq) {
                eq++;
                while (*eq == ' ' || *eq == '\t') eq++;
                char *end = eq;
                while (*end && *end != '\n' && *end != '\r'
                       && *end != ' ' && *end != '\t') end++;
                size_t len = (size_t)(end - eq);
                if (len > 0 && len < n) {
                    memcpy(out, eq, len);
                    out[len] = '\0';
                    found = 1;
                }
            }
        }
    }
    fclose(f);
    return found;
}

/* Create {confdev}:/{prefix}/config.ini with default-device=dev (best effort). */
static void wii_write_default_device(const char *confdev, const char *prefix,
                                     const char *dev)
{
    char path[96];
    snprintf(path, sizeof(path), "%s:/%s/config.ini", confdev, prefix);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "# Wii Python loader config\ndefault-device=%s\n", dev);
    fclose(f);
}

/* 1 if `key` exists (as `key=` or `key<space>`) in {confdev}:/{prefix}/config.ini. */
static int wii_config_has_key(const char *confdev, const char *prefix,
                              const char *key)
{
    char path[96];
    snprintf(path, sizeof(path), "%s:/%s/config.ini", confdev, prefix);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[160];
    size_t klen = strlen(key);
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || *p == '\0') continue;
        if (strncmp(p, key, klen) == 0
            && (p[klen] == '=' || p[klen] == ' ' || p[klen] == '\t')) {
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

/* Append `key=value` to config.ini (best effort). Caller ensures key is absent. */
static void wii_append_config_key(const char *confdev, const char *prefix,
                                  const char *key, const char *value)
{
    char path[96];
    snprintf(path, sizeof(path), "%s:/%s/config.ini", confdev, prefix);
    FILE *f = fopen(path, "a");
    if (!f) return;
    fprintf(f, "%s=%s\n", key, value);
    fclose(f);
}
#endif

#ifdef OS_REPORT_PYTHON_PRINT
static void
wiiio_write_stdout_raw(const char *data, Py_ssize_t len)
{
    if (len <= 0 || data == NULL) {
        return;
    }

    SYS_Report("%.*s", (int)len, data);
}
#endif

/* Minimal stdout/stderr bridge for Python 3 (PyFile_SetTerminalPrintHook was removed) */
static PyObject *wiiio_write(PyObject *self, PyObject *args) {
    (void)self;
    PyObject *obj;
    const char *data = NULL;
    Py_ssize_t len = 0;
    PyObject *tmp = NULL;

    if (!PyArg_ParseTuple(args, "O", &obj)) {
        return NULL;
    }

    if (PyUnicode_Check(obj)) {
        data = PyUnicode_AsUTF8AndSize(obj, &len);
        if (!data) return NULL;
    } else if (PyBytes_Check(obj)) {
        if (PyBytes_AsStringAndSize(obj, (char **)&data, &len) < 0) return NULL;
    } else {
        tmp = PyObject_Str(obj);
        if (!tmp) return NULL;
        data = PyUnicode_AsUTF8AndSize(tmp, &len);
        if (!data) {
            Py_DECREF(tmp);
            return NULL;
        }
    }

    if (len > 0 && data) {
#ifdef OS_REPORT_PYTHON_PRINT
        wiiio_write_stdout_raw(data, len);
#else
        #ifdef __WII__
        /* Stream-Semantik: Bytes anhängen, nur bei echtem '\n' umbrechen.
           So landet print("a", b) in EINER Zeile statt in mehreren, und es
           wird ohne VSync gezeichnet (schnell). */
        terminal_write(data, (int)len);
        #endif
#endif
    }

    Py_XDECREF(tmp);
    return PyLong_FromSsize_t(len);
}
#ifdef EXTERN_SD_IMPORT_TEST
static PyObject *wiiio_cprintf(PyObject *self, PyObject *args) {
    (void)self;
    PyObject *obj;
    const char *data = NULL;
    Py_ssize_t len = 0;
    PyObject *tmp = NULL;

    if (!PyArg_ParseTuple(args, "O", &obj)) {
        return NULL;
    }

    if (PyUnicode_Check(obj)) {
        data = PyUnicode_AsUTF8AndSize(obj, &len);
        if (!data) return NULL;
    } else if (PyBytes_Check(obj)) {
        if (PyBytes_AsStringAndSize(obj, (char **)&data, &len) < 0) return NULL;
    } else {
        tmp = PyObject_Str(obj);
        if (!tmp) return NULL;
        data = PyUnicode_AsUTF8AndSize(tmp, &len);
        if (!data) {
            Py_DECREF(tmp);
            return NULL;
        }
    }

    if (len > 0 && data) {
#ifdef OS_REPORT_PYTHON_PRINT
        wiiio_write_stdout_raw(data, len);
#else
        char *buf = (char *)PyMem_Malloc((size_t)len + 1);
        if (!buf) {
            Py_XDECREF(tmp);
            return PyErr_NoMemory();
        }
        memcpy(buf, data, (size_t)len);
        buf[len] = '\0';

        terminal_print(buf);
        PyMem_Free(buf);
#endif
    }

    Py_XDECREF(tmp);
    return PyLong_FromSsize_t(len);
}
#endif

static PyObject *wiiio_flush(PyObject *self, PyObject *args) {
    (void)self;
    (void)args;
#ifdef OS_REPORT_PYTHON_PRINT
    fflush(stdout);
#endif
    Py_RETURN_NONE;
}

static PyMethodDef WiiIOMethods[] = {
    {"write", wiiio_write, METH_VARARGS, "Write to Wii terminal"},
#ifdef EXTERN_SD_IMPORT_TEST
    {"cprintf", wiiio_cprintf, METH_VARARGS, "Write with C printf"},
#endif
    {"flush", wiiio_flush, METH_VARARGS, "Flush (no-op)"},
    {NULL, NULL, 0, NULL}
};

static struct PyModuleDef WiiIOModule = {
    PyModuleDef_HEAD_INIT,
    "wiiio",
    NULL,
    -1,
    WiiIOMethods,
    NULL,
    NULL,
    NULL,
    NULL
};

PyStatus
Py_Init_Custom(const char** import_paths, size_t *count,
               const char *symbols_map_path)
{
    char *script;
    size_t script_len;
    int rc;
    const char *wii_dev = "sd";      /* active storage device: "sd" or "usb" */
    char wii_symmap[128] = "";       /* {dev}:/<symbols_map_path> (used later) */
    /* import_paths[0] is the prefix root (relative), e.g. "python". */
    const char *wii_prefix_rel =
        (import_paths && count && *count > 0 && import_paths[0])
        ? import_paths[0] : "python";

#ifdef WII_FORK_PRIV
    {   /* fork() callbacks: hand the forking thread's per-thread state to the child */
        extern void _Py_wii_fork_install(void);
        _Py_wii_fork_install();
    }
#endif

#if defined(WII_BUILD)
    /* Priority scale: LWP 127 = highest, 0 = lowest, and there is no time
     * slicing between threads of equal priority.  Child programs run at LWP 0
     * (dlfcn/wii_spawn.c); the calling (main) thread and every Python thread
     * (Modules/_threadmodule.c) must be strictly above, or a busy loop in a child
     * starves them all.  Set it explicitly instead of relying on the libogc
     * default of the main thread. */
    LWP_SetThreadPriority(LWP_GetSelf(), 64);

    if (!fatInitDefault()) {
        PyStatus s;
        s._type = _PyStatus_TYPE_ERROR;
        s.func = "Check your SD/USB-Stick";
        s.err_msg = "fatInitDefault returned ERROR!";
        s.exitcode = 0;
        return s;
    }

    /* --- resolve active device (sd/usb) from availability + config.ini --- */
    {
        int avail_sd  = wii_device_available("sd:/");
        int avail_usb = wii_device_available("usb:/");
        if (!avail_sd && !avail_usb) {
            PyStatus s;
            s._type = _PyStatus_TYPE_ERROR;
            s.func = "Py_Init_Custom";
            s.err_msg = "no storage device (sd:/ or usb:/) available";
            s.exitcode = 0;
            return s;
        }
        /* config.ini home: prefer SD, else USB */
        const char *confdev = avail_sd ? "sd" : "usb";
        char want[16] = "";
        if (wii_read_default_device(confdev, wii_prefix_rel, want, sizeof(want))) {
            int want_sd  = (strcmp(want, "sd")  == 0);
            int want_usb = (strcmp(want, "usb") == 0);
            int want_avail = (want_sd && avail_sd) || (want_usb && avail_usb);
            if (want_avail) {
                wii_dev = want_sd ? "sd" : "usb";
            } else {
                /* default-device not reachable -> use the available one,
                 * and record the fallback so pip can warn at install time. */
                wii_dev = avail_sd ? "sd" : "usb";
                if ((want_sd || want_usb) && strcmp(want, wii_dev) != 0) {
                    char fb[32];
                    snprintf(fb, sizeof(fb), "%s->%s", want, wii_dev);
                    setenv("WII_DEVICE_FALLBACK", fb, 1);
                }
            }
        } else {
            /* no config.ini -> use available (prefer SD) and create it */
            wii_dev = avail_sd ? "sd" : "usb";
            wii_write_default_device(confdev, wii_prefix_rel, wii_dev);
        }
        /* Record the libogc version this .dol was built against (info only,
         * readable from Python). Fill-if-missing: never overwrite an existing
         * value, so an sd card shared between libogc1/libogc2 builds keeps the
         * first-written entry. Value comes from the compile-time WII_LIBOGC. */
        if (!wii_config_has_key(confdev, wii_prefix_rel, "libogc")) {
            char lv[8];
            snprintf(lv, sizeof(lv), "%d", WII_LIBOGC);
            wii_append_config_key(confdev, wii_prefix_rel, "libogc", lv);
        }
    }
#endif
    
    PyConfig config;
    PyConfig_InitIsolatedConfig(&config);
    config.use_environment = 0;
    config.site_import = 0;
    config.user_site_directory = 0;
    config.install_signal_handlers = 0;
    config.use_hash_seed = 1;
    config.hash_seed = 0;
    /* Ensure frozen importlib bootstrap is enabled. */
    config.use_frozen_modules = 1;
    config._install_importlib = 1;
    //config.utf8_mode = 1;

    /* Device-aware setup.  import_paths[0] is the PREFIX root (relative):
     *   prefix/home/exec_prefix = {dev}:/{arg0}   (e.g. {dev}:/python)
     *   executable              = {dev}:/{arg0}/python
     * Every import_paths[i] additionally adds the import entry
     * {dev}:/{arg_i}/lib (loop below), so arg0 also yields {dev}:/{arg0}/lib. */
    PyConfig_SetString(&config, &config.program_name, L"python");
    {
        char _p[128];
        wchar_t *_w;
        #define WII_SET_CFG(field, suffix) do { \
            snprintf(_p, sizeof(_p), "%s:/%s%s", wii_dev, wii_prefix_rel, suffix); \
            _w = Py_DecodeLocale(_p, NULL); \
            if (_w) { PyConfig_SetString(&config, &(field), _w); PyMem_RawFree(_w); } \
        } while (0)
        WII_SET_CFG(config.executable,       "/python");
        WII_SET_CFG(config.home,             "");
        WII_SET_CFG(config.prefix,           "");
        WII_SET_CFG(config.exec_prefix,      "");
        WII_SET_CFG(config.base_prefix,      "");
        WII_SET_CFG(config.base_exec_prefix, "");
        #undef WII_SET_CFG
    }
    config.module_search_paths_set = 1;

    /* import entries: each relative path p -> {dev}:/{p}/lib */
    if (import_paths && count) {
        for (size_t i = 0; i < *count; i++) {
            char _p[128];
            snprintf(_p, sizeof(_p), "%s:/%s/lib", wii_dev, import_paths[i]);
            wchar_t *wpath = Py_DecodeLocale(_p, NULL);
            if (!wpath) {
                return (PyStatus){
                    _PyStatus_TYPE_ERROR,
                    "Py_Init_Custom",
                    "path decode failed",
                    0
                };
            }
            PyWideStringList_Append(&config.module_search_paths, wpath);
            PyMem_RawFree(wpath);
        }
    }

#if defined(WII_BUILD)
    /* symbols.map path for the .so loader: {dev}:/<symbols_map_path>. */
    if (symbols_map_path && symbols_map_path[0]) {
        snprintf(wii_symmap, sizeof(wii_symmap), "%s:/%s", wii_dev, symbols_map_path);
    }
    /* Environment for pip/tempfile (read at runtime via os.environ). */
    {
        char _e[128];
        snprintf(_e, sizeof(_e), "%s:/%s/pip/pip.conf", wii_dev, wii_prefix_rel);
        setenv("PIP_CONFIG_FILE", _e, 1);
        /* Create the pip config dir + an empty pip.conf skeleton at runtime
         * (not shipped in wii-folder). */
        FILE *_pc = fopen(_e, "r");
        if (_pc) {
            fclose(_pc);
        } else {
            char _pd[128];
            snprintf(_pd, sizeof(_pd), "%s:/%s/pip", wii_dev, wii_prefix_rel);
            mkdir(_pd, 0777);   /* ensure config dir exists; ignore EEXIST */
            FILE *_pw = fopen(_e, "w");
            if (_pw) {
                fprintf(_pw, "[global]\n"
                             "# index-url = http://HOST:PORT/simple/\n"
                             "# trusted-host = HOST\n");
                fclose(_pw);
            }
        }
        snprintf(_e, sizeof(_e), "%s:/%s/tmp", wii_dev, wii_prefix_rel);
        setenv("TMPDIR", _e, 1);
    }
#endif

    PyConfig_SetString(&config, &config.filesystem_encoding, L"utf-8");
    PyConfig_SetString(&config, &config.filesystem_errors, L"surrogatepass");

    {
        PyStatus status = Py_InitializeFromConfig(&config);
        
        if (PyStatus_Exception(status)) {
            PyConfig_Clear(&config);
            return status;
        }
    }
    PyConfig_Clear(&config);

    if (!Py_IsInitialized()) {
        PyStatus s;
        s._type = _PyStatus_TYPE_ERROR;
        s.func = "ERROR";
        s.err_msg = "Python is not initalized!";
        s.exitcode = 0;
        return s;
    }

    {
        PyObject *wiiio = PyModule_Create(&WiiIOModule);
        if (wiiio) {
            PySys_SetObject("stdout", wiiio);
            PySys_SetObject("__stdout__", wiiio);
            PySys_SetObject("stderr", wiiio);
            PySys_SetObject("__stderr__", wiiio);
            Py_DECREF(wiiio);
        }
    }

    /* Set sys.stdin to WiiStdin (WPAD picker + USB keyboard).
     * wiitools is a builtin module, so the import always works here. */
    {
        PyObject *wt = PyImport_ImportModule("wiitools");
        if (wt) {
            PyObject *cls = PyObject_GetAttrString(wt, "WiiStdin");
            if (cls) {
                PyObject *inst = PyObject_CallNoArgs(cls);
                if (inst) {
                    PySys_SetObject("stdin",    inst);
                    PySys_SetObject("__stdin__", inst);
                    Py_DECREF(inst);
                }
                Py_DECREF(cls);
            }
            Py_DECREF(wt);
        }
        PyErr_Clear();
    }

    /* Install the Wii startup patches (abspath/isabs for 'sd:/', uname, umask,
     * sysconf, chmod, replace, os.system, ...).  The script is kept as a string so
     * it can ALSO be run inside every sub-interpreter: a new interpreter has its
     * own fresh os/posixpath/importlib without these patches (e.g. runpy.run_path
     * produced 'sd:/sd:/...').  It is exposed as sys._wii_patch_src below and
     * handed to children by Modules/_wii_proc.py. */
    static const char wii_patch_src[] =
        "import sys, os\n"
        "import importlib.machinery\n"
        "\n"
        "# Make os.path.abspath() Wii-aware: posixpath.isabs('sd:/x') is False\n"
        "# (does not start with '/'), so abspath() prepends cwd ('sd:/') and\n"
        "# produces 'sd:/sd:/x'.  This breaks tempfile.mkstemp(), certifi, etc.\n"
        "# Treat device-prefixed paths ('sd:/', 'usb:/', 'fat:/', ...) — i.e. a\n"
        "# ':' immediately before the first '/' — as absolute.\n"
        "import posixpath as _pp\n"
        "def _wii_isabs(s):\n"
        "    s = os.fspath(s)\n"
        "    if isinstance(s, bytes):\n"
        "        if s[:1] == b'/':\n"
        "            return True\n"
        "        _i = s.find(b'/')\n"
        "        return _i > 0 and s[_i-1:_i] == b':'\n"
        "    if s[:1] == '/':\n"
        "        return True\n"
        "    _i = s.find('/')\n"
        "    return _i > 0 and s[_i-1:_i] == ':'\n"
        "_pp.isabs = _wii_isabs\n"
        "os.path.isabs = _wii_isabs\n"
        "# posixpath.abspath() in 3.13+ inlines `path.startswith('/')` instead of\n"
        "# calling isabs(), so patch abspath() itself to use _wii_isabs.\n"
        "def _wii_abspath(p):\n"
        "    p = os.fspath(p)\n"
        "    if not _wii_isabs(p):\n"
        "        if isinstance(p, bytes):\n"
        "            p = _pp.join(os.getcwdb(), p)\n"
        "        else:\n"
        "            p = _pp.join(os.getcwd(), p)\n"
        "    return _pp.normpath(p)\n"
        "_pp.abspath = _wii_abspath\n"
        "os.path.abspath = _wii_abspath\n"
        "# realpath uses _joinrealpath (symlink resolution) which ALSO assumes\n"
        "# POSIX '/'-absolute paths and mangles 'sd:/...' into 'sd://sd:/...'.\n"
        "# FAT/libfat has no symlinks, so realpath == abspath here.\n"
        "def _wii_realpath(p, *args, **kwargs):\n"
        "    return _wii_abspath(p)\n"
        "_pp.realpath = _wii_realpath\n"
        "os.path.realpath = _wii_realpath\n"
        "# Full device-aware path module (python/lib/wiipath.py): 'sd:' / 'usb:' are\n"
        "# drives like 'C:' on Windows - isabs/join/split/dirname/normpath/abspath/\n"
        "# relpath/commonpath and pathlib.  It replaces the functions inside posixpath\n"
        "# (so os.path and every importer see it).  The three small patches above are\n"
        "# only the fallback for a card without wiipath.py.\n"
        "try:\n"
        "    import wiipath as _wiipath\n"
        "    _wiipath.install()\n"
        "except ImportError:\n"
        "    pass\n"
        "# _path_isabs in _bootstrap_external.py is fixed in the source, but the\n"
        "# runtime patch here stays as a fallback (active even before regen-importlib).\n"
        "import importlib._bootstrap_external as _be\n"
        "def _wii_be_isabs(p):\n"
        "    if not p: return False\n"
        "    if p[:1] == '/': return True\n"
        "    _i = p.find('/')\n"
        "    return _i > 0 and p[_i-1:_i] == ':'\n"
        "_be._path_isabs = _wii_be_isabs\n"
        "# sys._stdlib_dir must be set so FrozenImporter._resolve_filename() can\n"
        "# compute pkgdir for frozen packages.  However, _fix_up_module() is called\n"
        "# during bootstrap -- before this PyRun_SimpleString -- so importlib.__path__\n"
        "# is already [] by the time we get here.  We therefore also patch __path__\n"
        "# directly so PathFinder can search sd:/python/lib/importlib/ for submodules\n"
        "# like importlib.metadata.\n"
        "if not getattr(sys, '_stdlib_dir', None) and sys.prefix:\n"
        "    sys._stdlib_dir = sys.prefix + '/lib'\n"
        "import importlib as _il\n"
        "_il_path = sys._stdlib_dir + '/importlib'\n"
        "if _il_path not in _il.__path__:\n"
        "    _il.__path__.insert(0, _il_path)\n"
        "del _il, _il_path\n"
        "# Wii: libogc has no uname()/gethostname().  platform.uname() (used by\n"
        "# uuid and pip via platform.system()) tries os.uname() first and only\n"
        "# falls back to socket.gethostname() on AttributeError.  Provide a fake\n"
        "# os.uname() so platform works without needing socket.gethostname.\n"
        "if not hasattr(os, 'uname'):\n"
        "    import collections as _coll\n"
        "    _UnameResult = _coll.namedtuple('uname_result',\n"
        "        'sysname nodename release version machine')\n"
        "    os.uname = lambda: _UnameResult('Wii', 'wii', '1.0', 'libogc', 'powerpc')\n"
        "# os.system(): newlib system() is a stub.  Route it to the in-process\n"
        "# Wii process layer (built-in shell, python sub-interpreters).\n"
        "def _wii_system(command):\n"
        "    import _wii_proc\n"
        "    return _wii_proc.system(command)\n"
        "os.system = _wii_system\n"
        "# os.getpid()/getppid()/kill()/waitpid()/wait()/spawn*(): newlib's versions are\n"
        "# stubs that fail with ENOSYS.  There are no real processes; these work on the\n"
        "# in-process \"processes\" of the Wii process layer (Modules/_wii_proc.py), the pid\n"
        "# is the number shown by Popen.pid.  _wii_ids = [pid, ppid] of the current process\n"
        "# (a python child gets its own values from the parent).\n"
        "_wii_ids = [1, 0]\n"
        "os._wii_ids = _wii_ids\n"
        "os.getpid = lambda: _wii_ids[0]\n"
        "os.getppid = lambda: _wii_ids[1]\n"
        "def _wii_lazy(_name):\n"
        "    def _f(*a, **k):\n"
        "        import _wii_proc\n"
        "        return getattr(_wii_proc, 'os_' + _name)(*a, **k)\n"
        "    _f.__name__ = _name\n"
        "    _f.__qualname__ = _name\n"
        "    return _f\n"
        "for _n in ('kill', 'waitpid', 'wait', 'spawnv', 'spawnve', 'spawnvp', 'spawnvpe',\n"
        "           'spawnl', 'spawnle', 'spawnlp', 'spawnlpe', 'execv', 'execve',\n"
        "           'execvp', 'execvpe', 'execl', 'execle', 'execlp', 'execlpe'):\n"
        "    setattr(os, _n, _wii_lazy(_n))\n"
        "os.P_WAIT, os.P_NOWAIT, os.P_NOWAITO = 0, 1, 1\n"
        "# Every <prefix>/lib/*.zip goes into sys.path (in front of the directory itself): a package\n"
        "# shipped as ONE zip of uncompressed .pyc (e.g. pip.zip) is read with one open() instead of\n"
        "# hundreds of stat/open calls on the slow SD card.  One directory listing at start-up.\n"
        "try:\n"
        "    for _n in sorted(os.listdir(sys.prefix + '/lib'), reverse=True):\n"
        "        if _n.endswith('.zip'):\n"
        "            _z = sys.prefix + '/lib/' + _n\n"
        "            if _z not in sys.path:\n"
        "                sys.path.insert(0, _z)\n"
        "except OSError:\n"
        "    pass\n"
        "# link/symlink/readlink: newlib fails with ENOSYS; a FAT volume on Linux answers\n"
        "# EPERM / EPERM / EINVAL (Modules/_wii_osext.py: fs_*).\n"
        "def _wii_fs(_name):\n"
        "    def _f(*a, **k):\n"
        "        import _wii_osext\n"
        "        return getattr(_wii_osext, 'fs_' + _name)(*a, **k)\n"
        "    _f.__name__ = _name\n"
        "    _f.__qualname__ = _name\n"
        "    return _f\n"
        "for _n in ('link', 'symlink', 'readlink'):\n"
        "    setattr(os, _n, _wii_fs(_n))\n"
        "# A real fork() exists only in a program started as an emulated process\n"
        "# (dlfcn/wii_fork.c: private address space per process, copy-on-write).  Then\n"
        "# the native os.fork() is kept (it calls the wrapped fork()); the child just\n"
        "# learns its new pid/ppid.  Otherwise fail with a clear message instead of\n"
        "# newlib's bare ENOSYS.\n"
        "try:\n"
        "    import wiitools as _wt\n"
        "    _wii_fork_ok = _wt.fork_available() and hasattr(os, 'register_at_fork')\n"
        "except Exception:\n"
        "    _wii_fork_ok = False\n"
        "if _wii_fork_ok:\n"
        "    def _wii_fork_child():\n"
        "        _wii_ids[:] = list(_wt.fork_ids())\n"
        "    os.register_at_fork(after_in_child=_wii_fork_child)\n"
        "else:\n"
        "    def _wii_fork():\n"
        "        import errno\n"
        "        raise OSError(errno.ENOSYS, 'fork() is not supported on the Wii '\n"
        "                      '(use subprocess, os.spawn*() or os.exec*())')\n"
        "    os.fork = _wii_fork\n"
        "# os.putenv/unsetenv (pyconfig has no HAVE_PUTENV) and os.cpu_count (no sysconf\n"
        "# _SC_NPROCESSORS_ONLN): the Wii has exactly one CPU.\n"
        "try:\n"
        "    import wiitools as _wt2\n"
        "    if not hasattr(os, 'putenv'):\n"
        "        os.putenv = _wt2.putenv\n"
        "    if not hasattr(os, 'unsetenv'):\n"
        "        os.unsetenv = _wt2.unsetenv\n"
        "    if not hasattr(os, 'pipe'):\n"
        "        os.pipe = _wt2.pipe\n"
        "        os.pipe2 = lambda flags=0: _wt2.pipe()\n"
        "except Exception:\n"
        "    pass\n"
        "os.cpu_count = lambda: 1\n"
        "if not hasattr(os, 'WNOHANG'):\n"
        "    os.WNOHANG = 1\n"
        "if not hasattr(os, 'WIFEXITED'):\n"
        "    os.WIFEXITED = lambda s: (s & 0x7f) == 0\n"
        "    os.WEXITSTATUS = lambda s: (s >> 8) & 0xff\n"
        "    os.WIFSIGNALED = lambda s: (s & 0x7f) != 0 and (s & 0x7f) != 0x7f\n"
        "    os.WTERMSIG = lambda s: s & 0x7f\n"
        "# os.umask: FAT/libfat has no Unix permission mask; pip's current_umask()\n"
        "# calls os.umask(0).  Return 0 (0o666 & ~0 == 0o666, fine on FAT).\n"
        "if not hasattr(os, 'umask'):\n"
        "    os.umask = lambda mask=0: 0\n"
        "# os.sysconf: POSIX sysconf() is absent on Wii. asyncio/selector_events.py\n"
        "# calls os.sysconf('SC_IOV_MAX') at import time to cap sendmsg iovec count.\n"
        "if not hasattr(os, 'sysconf'):\n"
        "    _wii_sysconf_map = {'SC_IOV_MAX': 1024, 'SC_OPEN_MAX': 64,\n"
        "                        'SC_NGROUPS_MAX': 0, 'SC_CLK_TCK': 60,\n"
        "                        'SC_PAGE_SIZE': 4096, 'SC_PAGESIZE': 4096,\n"
        "                        'SC_NPROCESSORS_ONLN': 1, 'SC_NPROCESSORS_CONF': 1}\n"
        "    def _wii_sysconf(name):\n"
        "        if isinstance(name, str):\n"
        "            return _wii_sysconf_map.get(name, -1)\n"
        "        return -1\n"
        "    os.sysconf = _wii_sysconf\n"
        "    os.sysconf_names = {k: i for i, k in enumerate(_wii_sysconf_map)}\n"
        "# os.chmod exists but the underlying chmod() returns ENOSYS on FAT (no\n"
        "# Unix permission bits).  pip's wheel install calls os.chmod on every\n"
        "# generated file -> make it a no-op (permissions are meaningless on FAT).\n"
        "os.chmod = lambda *a, **k: None\n"
        "# os.replace/os.rename on libfat (FAT) do NOT atomically overwrite an\n"
        "# existing destination (they fail with EEXIST); POSIX rename does.\n"
        "# pip's wheel install uses os.replace(tmp, final) -> remove dst first.\n"
        "_wii_orig_replace = os.replace\n"
        "def _wii_replace(src, dst, *a, **k):\n"
        "    try:\n"
        "        os.remove(dst)\n"
        "    except OSError:\n"
        "        pass\n"
        "    return _wii_orig_replace(src, dst, *a, **k)\n"
        "os.replace = _wii_replace\n"
        "_wii_orig_rename = os.rename\n"
        "def _wii_rename(src, dst, *a, **k):\n"
        "    try:\n"
        "        os.remove(dst)\n"
        "    except OSError:\n"
        "        pass\n"
        "    return _wii_orig_rename(src, dst, *a, **k)\n"
        "os.rename = _wii_rename\n"
        "# errno: some socket error codes used by urllib3's connection-broken\n"
        "# detection may be missing on Wii; make sure they exist.\n"
        "import errno as _wii_errno\n"
        "for _en, _ev in (('ESHUTDOWN', 110), ('EPROTOTYPE', 107),\n"
        "                 ('ECONNRESET', 104), ('EPIPE', 32), ('ENOTCONN', 128)):\n"
        "    if not hasattr(_wii_errno, _en):\n"
        "        setattr(_wii_errno, _en, _ev)\n"
        "# Everything else the Wii's posixmodule lacks (getuid, pread, sendfile, wait4,\n"
        "# get_terminal_size, EX_* ...) lives in Modules/_wii_osext.py on the card.  `os`\n"
        "# gets a module-level __getattr__ that imports it on the first missing name\n"
        "# (this must stay the LAST hasattr-free part of the patch: a hasattr(os, ...)\n"
        "# after it would import the module at start-up).\n"
        "_wii_osext_state = []\n"
        "def _wii_os_getattr(name):\n"
        "    if not name.startswith('_'):\n"
        "        if not _wii_osext_state:\n"
        "            try:\n"
        "                import _wii_osext\n"
        "                _wii_osext_state.append(_wii_osext.EXPORTS)\n"
        "            except Exception:\n"
        "                _wii_osext_state.append({})\n"
        "        if name in _wii_osext_state[0]:\n"
        "            _v = _wii_osext_state[0][name]\n"
        "            setattr(os, name, _v)\n"
        "            return _v\n"
        "    raise AttributeError(\"module 'os' has no attribute \" + repr(name))\n"
        "os.__getattr__ = _wii_os_getattr\n"
#if 0  /* WiiSourceFinder disabled: sd:/ path issues are fixed in
          _bootstrap_external.py (_path_isabs, _get_supported_file_loaders)
          and sys._stdlib_dir points FrozenImporter to the SD stdlib dir. */
        "\n"
        "# Avoid importlib.util.spec_from_file_location() here.\n"
        "# It normalizes non-POSIX paths like 'sd:/foo.py' via os.path.abspath(),\n"
        "# which (with cwd='sd:/') becomes 'sd:/sd:/foo.py'.\n"
        "def _wii_spec(fullname, loader, path):\n"
        "    spec = importlib.machinery.ModuleSpec(fullname, loader, origin=path)\n"
        "    spec.has_location = True\n"
        "    return spec\n"
        "import importlib.abc as _importlib_abc\n"
        "class WiiSourceLoader(_importlib_abc.SourceLoader):\n"
        "    def __init__(self, name, path, is_package=False, pkg_path=None):\n"
        "        self.name = name\n"
        "        self.path = path\n"
        "        self.is_package = is_package\n"
        "        self.pkg_path = pkg_path\n"
        "    def get_filename(self, name):\n"
        "        return self.path\n"
        "    def get_data(self, path):\n"
        "        with open(path, 'rb') as _f:\n"
        "            return _f.read()\n"
        "    def create_module(self, spec):\n"
        "        return None\n"
        "    def get_resource_reader(self, name):\n"
        "        # Reuse CPython's standard FileReader (importlib.resources) so\n"
        "        # importlib.resources.files()/as_file() work for SD packages.\n"
        "        # Without this the resources machinery falls back to\n"
        "        # CompatibilityFiles -> OrphanPath ('Can't open orphan path'),\n"
        "        # which breaks e.g. certifi.where() -> requests -> pip.\n"
        "        # FileReader uses pathlib.Path(self.path).parent, which is\n"
        "        # correct for sd:/ paths.\n"
        "        import importlib.resources.readers as _r\n"
        "        return _r.FileReader(self)\n"
        "    def exec_module(self, module):\n"
        "        module.__file__ = self.path\n"
        "        if self.is_package:\n"
        "            module.__path__ = [self.pkg_path]\n"
        "            module.__package__ = self.name\n"
        "        try:\n"
        "            if getattr(module, '__spec__', None) is not None:\n"
        "                module.__spec__.origin = self.path\n"
        "        except Exception:\n"
        "            pass\n"
        "        with open(self.path, 'rb') as _f:\n"
        "            data = _f.read()\n"
        "        if not data:\n"
        "            return  # empty __init__.py is a valid empty package\n"
        #ifdef EXTERN_SD_IMPORT_TEST
        "        if self.path.startswith('sd:'):\n"
        "            try:\n"
        "                import wiiio as _wiiio\n"
        "                #_wiiio.cprintf('[WiiSourceLoader] sd import: ' + self.path + '\\n')\n"
        "                #_wiiio.cprintf('[WiiSourceLoader] byte length: ' + str(len(data)) + '\\n')\n"
        "                #_wiiio.cprintf('[WiiSourceLoader] first 128 bytes: ' + repr(data[:128]) + '\\n')\n"
        "            except Exception:\n"
        "                pass\n"
#endif
        "        _slash = self.path.rfind('/')\n"
        "        _pdir = self.path[:_slash] if _slash >= 0 else 'sd:'\n"
        "        _base = self.path[_slash+1:] if _slash >= 0 else self.path\n"
        "        _pyc = (_pdir + '/__pycache__/'\n"
        "            + (_base[:-3] if _base.endswith('.py') else _base) + '.pyc')\n"
        "        _pyc_code = None\n"
        "        try:\n"
        "            import marshal as _m, struct as _s\n"
        "            _st = os.stat(self.path)\n"
        "            _sm, _ss = int(_st.st_mtime), _st.st_size\n"
        "            with open(_pyc, 'rb') as _f:\n"
        "                _raw = _f.read()\n"
        "            if len(_raw) >= 9 and _raw[:1] == b'\\x00':\n"
        "                _pm, _ps = _s.unpack_from('<II', _raw, 1)\n"
        "                if _pm == _sm and _ps == _ss:\n"
        "                    _pyc_code = _m.loads(_raw[9:])\n"
        "        except Exception:\n"
        "            pass\n"
        "        if _pyc_code is not None:\n"
        "            exec(_pyc_code, module.__dict__)\n"
        "            return\n"
        "        try:\n"
        "            code = compile(data, self.path, 'exec')\n"
        "        except SyntaxError as e:\n"
        "            #print('[WiiSourceLoader] SyntaxError in', self.path, ':', e)\n"
        "            raise\n"
        "        try:\n"
        "            import marshal as _m, struct as _s\n"
        "            _st = os.stat(self.path)\n"
        "            try:\n"
        "                os.mkdir(_pdir + '/__pycache__')\n"
        "            except OSError:\n"
        "                pass\n"
        "            _raw = (b'\\x00'\n"
        "                + _s.pack('<II', int(_st.st_mtime), _st.st_size)\n"
        "                + _m.dumps(code))\n"
        "            with open(_pyc, 'wb') as _f:\n"
        "                _f.write(_raw)\n"
        "        except Exception:\n"
        "            pass\n"
        "        exec(code, module.__dict__)\n"
        "class WiiSourceFinder:\n"
        "    def find_spec(self, fullname, path=None, target=None):\n"
        "        # Never shadow a built-in module with an SD .so of the same\n"
        "        # name.  E.g. _datetime is both built-in (Modules/config.c) and\n"
        "        # shipped as _datetime.so; loading the .so via dlopen gives its\n"
        "        # static types a broken metaclass (type(datetime).__name__ == '')\n"
        "        # which later trips PyType_Ready ('Type does not define the\n"
        "        # tp_name field.').  Let BuiltinImporter handle built-ins.\n"
        "        if fullname in sys.builtin_module_names:\n"
        "            return None\n"
        "        _name = fullname.split('.')[-1]\n"
        "        _parent = '/'.join(fullname.split('.')[:-1])\n"
        "        _roots = []\n"
        "        for _p in sys.path:\n"
        "            if _p.startswith(('sd:', 'usb:')):\n"
        "                _roots.append(_p if _p.endswith('/') else _p + '/')\n"
        "        if not _roots:\n"
        "            _roots = ['sd:/', 'usb:/']\n"
        "        if path is not None:\n"
        "            _bases = [_p for _p in path\n"
        "                if _p.startswith('sd:') or _p.startswith('usb:')]\n"
        "            # Fallback for frozen/namespace parents whose __path__ has\n"
        "            # no sd: entry (e.g. frozen 'importlib' -> __path__ == []):\n"
        "            # rebuild the parent dir from the sd: roots so submodules\n"
        "            # like importlib.metadata._meta are still found on the SD.\n"
        "            if _parent:\n"
        "                for _r in _roots:\n"
        "                    _b = _r + _parent\n"
        "                    if _b not in _bases:\n"
        "                        _bases.append(_b)\n"
        "        else:\n"
        "            _bases = ['sd:/', 'usb:/']\n"
        "            for _r in _roots:\n"
        "                if _r not in _bases:\n"
        "                    _bases.append(_r)\n"
        "        for _base in _bases:\n"
        "            if not _base.endswith('/'):\n"
        "                _base = _base + '/'\n"
        "            _so = _base + _name + '.so'\n"
        "            try:\n"
        "                if os.path.isfile(_so):\n"
        "                    _el = importlib.machinery.ExtensionFileLoader(\n"
        "                        fullname, _so)\n"
        "                    return _wii_spec(fullname, _el, _so)\n"
        "            except Exception:\n"
        "                pass\n"
        "            _mod = _base + _name + '.py'\n"
        "            try:\n"
        "                if os.path.isfile(_mod):\n"
        "                    return _wii_spec(fullname,\n"
        "                        WiiSourceLoader(fullname, _mod), _mod)\n"
        "            except Exception:\n"
        "                pass\n"
        "            _pkg_dir = _base + _name\n"
        "            _init = _pkg_dir + '/__init__.py'\n"
        "            try:\n"
        "                if os.path.isfile(_init):\n"
        "                    _ldr = WiiSourceLoader(fullname, _init,\n"
        "                        is_package=True, pkg_path=_pkg_dir)\n"
        "                    _spec = importlib.machinery.ModuleSpec(\n"
        "                        fullname, _ldr, origin=_init)\n"
        "                    _spec.has_location = True\n"
        "                    _spec.submodule_search_locations = [_pkg_dir]\n"
        "                    return _spec\n"
        "            except Exception:\n"
        "                pass\n"
        "            try:\n"
        "                if os.path.isdir(_pkg_dir):\n"
        "                    _spec = importlib.machinery.ModuleSpec(fullname, None)\n"
        "                    _spec.submodule_search_locations = [_pkg_dir]\n"
        "                    return _spec\n"
        "            except Exception:\n"
        "                pass\n"
        "        return None\n"
        "sys.meta_path.insert(0, WiiSourceFinder())\n"
#endif
    ;
    (void)PyRun_SimpleString(wii_patch_src);
    {
        /* hand the same script to sub-interpreters (see above) */
        PyObject *src = PyUnicode_FromString(wii_patch_src);
        if (src != NULL) {
            (void)PySys_SetObject("_wii_patch_src", src);
            Py_DECREF(src);
        }
        else {
            PyErr_Clear();
        }
    }

#if defined(WII_BUILD)
    /* Symbol-Map laden: Wii-Aequivalent zu --export-dynamic.
     * Ohne sie kann wii_dlopen() externe Symbole (.so -> libpython) nicht
     * aufloesen und jeder C-Extension-Import schlaegt fehl.
     * Failure is non-fatal: .so imports will crash, but pure-Python code works. */
    if (wii_symmap[0]) {
        long n = wii_dl_load_symbol_map(wii_symmap);
        if (n < 0) {
            extern const char *wii_dlerror(void);
            const char *why = wii_dlerror();
            PySys_WriteStderr("wii_dl: warning: symbol map not loaded (%s) "
                              "-- .so imports will fail\n  reason: %s\n",
                              wii_symmap, why ? why : "unknown");
        }
        else
            PySys_WriteStderr("wii_dl: loaded %ld symbols from %s\n",
                              n, wii_symmap);
    }
#endif

    /* GC: previously disabled on Wii because GC traversal crashed with a DSI on
     * stale type pointers (dlopen'd .so types, partially-initialised
     * importlib.metadata types from circular bootstrap imports).  Leaving GC off
     * makes cyclic garbage accumulate until MemoryError (e.g. loading many
     * modules), so it is re-enabled here.  The importlib.metadata partial-init
     * is now cleaned up (see below) and manual gc.collect() runs without
     * crashing, so the original fault should no longer reproduce.
     *
     * gc.freeze() (called AFTER the importlib.metadata pre-load below) moves all
     * current startup objects (interned strings, frozen stdlib, pre-loaded
     * importlib.metadata, built-in types) into the permanent generation: GC
     * never traverses them again, so even if one of those older objects had a
     * fragile type pointer it can't trigger the DSI.  Only NEW cyclic garbage
     * created after startup is collected.
     * If a DSI in gc traversal still reproduces, capture the faulting type and
     * fix its lifecycle rather than disabling GC wholesale again. */
    (void)PyRun_SimpleString("import gc; gc.enable()\n");
    PyErr_Clear();

    /* Pre-load importlib.metadata so it is fully initialized before user code
     * runs.  pip's import chain does `import importlib.metadata` at module
     * level in several files.  The frozen _bootstrap_external.py can trigger
     * a partial import of importlib.metadata via PathFinder.invalidate_caches()
     * during startup; if pip then tries the same import before the first one
     * completes, Python's circular-import guard raises
     * "cannot import name '_meta' from partially initialized module
     * 'importlib.metadata'", which corrupts the module state and causes
     * subsequent crashes (bad ob_type in maybe_tracked / PyTuple_FromArray).
     * _bootstrap_external.py now also cleans up partial importlib.metadata
     * state from sys.modules after ImportError, so this pre-load gets a
     * clean slate. */
    (void)PyRun_SimpleString(
        "try:\n"
        "    import importlib.metadata\n"
        "except Exception:\n"
        "    pass\n"
    );
    PyErr_Clear();

    /* Freeze all startup objects into the permanent GC generation now that
     * importlib.metadata and the built-in/frozen stdlib are loaded.  These are
     * never traversed by GC again (protects against the historical stale-type
     * DSI), while cyclic garbage created later by user code is still collected. */
    (void)PyRun_SimpleString("import gc; gc.freeze()\n");
    PyErr_Clear();

    return _PyStatus_OK();
}

PyStatus
Py_InitializeFromConfig(const PyConfig *config)
{
    TP("1.1");
    if (config == NULL) {
        TP("1.2");
        return _PyStatus_ERR("initialization config is NULL");
    }
    TP("1.3");
    PyStatus status;

    status = _PyRuntime_Initialize();
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    TP("1.4");
    _PyRuntimeState *runtime = &_PyRuntime;
    TP("1.5");
    PyThreadState *tstate = NULL;
    TP("1.5.1");
    status = pyinit_core(runtime, config, &tstate);
    TP("1.5.2");
    if (_PyStatus_EXCEPTION(status)) {
        TP("1.5.3");
        return status;
    }
    TP("1.6");
    config = _PyInterpreterState_GetConfig(tstate->interp);
    TP("1.6.1");

    if (config->_init_main) {
        TP("1.6.2");
        status = pyinit_main(tstate);
        TP("1.6.3");
        if (_PyStatus_EXCEPTION(status)) {
            TP("1.6.4");
            return status;
        }
    }
    TP("1.7");

    return _PyStatus_OK();
}


void
Py_InitializeEx(int install_sigs)
{
    PyStatus status;

    status = _PyRuntime_Initialize();
    if (_PyStatus_EXCEPTION(status)) {
        Py_ExitStatusException(status);
    }
    _PyRuntimeState *runtime = &_PyRuntime;

    if (runtime->initialized) {
        /* bpo-33932: Calling Py_Initialize() twice does nothing. */
        return;
    }

    PyConfig config;
    _PyConfig_InitCompatConfig(&config);

    config.install_signal_handlers = install_sigs;

    status = Py_InitializeFromConfig(&config);
    PyConfig_Clear(&config);
    if (_PyStatus_EXCEPTION(status)) {
        Py_ExitStatusException(status);
    }
}

void
Py_Initialize(void)
{
    Py_InitializeEx(1);
}


PyStatus
_Py_InitializeMain(void)
{
    PyStatus status = _PyRuntime_Initialize();
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    PyThreadState *tstate = _PyThreadState_GET();
    return pyinit_main(tstate);
}


static void
finalize_modules_delete_special(PyThreadState *tstate, int verbose)
{
    // List of names to clear in sys
    static const char * const sys_deletes[] = {
        "path", "argv", "ps1", "ps2", "last_exc",
        "last_type", "last_value", "last_traceback",
        "__interactivehook__",
        // path_hooks and path_importer_cache are cleared
        // by _PyImport_FiniExternal().
        // XXX Clear meta_path in _PyImport_FiniCore().
        "meta_path",
        NULL
    };

    static const char * const sys_files[] = {
        "stdin", "__stdin__",
        "stdout", "__stdout__",
        "stderr", "__stderr__",
        NULL
    };

    PyInterpreterState *interp = tstate->interp;
    if (verbose) {
        PySys_WriteStderr("# clear builtins._\n");
    }
    if (PyDict_SetItemString(interp->builtins, "_", Py_None) < 0) {
        PyErr_FormatUnraisable("Exception ignored while "
                               "setting builtin variable _");
    }

    const char * const *p;
    for (p = sys_deletes; *p != NULL; p++) {
        if (_PySys_ClearAttrString(interp, *p, verbose) < 0) {
            PyErr_FormatUnraisable("Exception ignored while "
                                   "clearing sys.%s", *p);
        }
    }
    for (p = sys_files; *p != NULL; p+=2) {
        const char *name = p[0];
        const char *orig_name = p[1];
        if (verbose) {
            PySys_WriteStderr("# restore sys.%s\n", name);
        }
        PyObject *value;
        if (PyDict_GetItemStringRef(interp->sysdict, orig_name, &value) < 0) {
            PyErr_FormatUnraisable("Exception ignored while "
                                   "restoring sys.%s", name);
        }
        if (value == NULL) {
            value = Py_NewRef(Py_None);
        }
        if (PyDict_SetItemString(interp->sysdict, name, value) < 0) {
            PyErr_FormatUnraisable("Exception ignored while "
                                   "restoring sys.%s", name);
        }
        Py_DECREF(value);
    }
}


static PyObject*
finalize_remove_modules(PyObject *modules, int verbose)
{
    PyObject *weaklist = PyList_New(0);
    if (weaklist == NULL) {
        PyErr_FormatUnraisable("Exception ignored while removing modules");
    }

#define STORE_MODULE_WEAKREF(name, mod) \
        if (weaklist != NULL) { \
            PyObject *wr = PyWeakref_NewRef(mod, NULL); \
            if (wr) { \
                PyObject *tup = PyTuple_Pack(2, name, wr); \
                if (!tup || PyList_Append(weaklist, tup) < 0) { \
                    PyErr_FormatUnraisable("Exception ignored while removing modules"); \
                } \
                Py_XDECREF(tup); \
                Py_DECREF(wr); \
            } \
            else { \
                PyErr_FormatUnraisable("Exception ignored while removing modules"); \
            } \
        }

#define CLEAR_MODULE(name, mod) \
        if (PyModule_Check(mod)) { \
            if (verbose && PyUnicode_Check(name)) { \
                PySys_FormatStderr("# cleanup[2] removing %U\n", name); \
            } \
            STORE_MODULE_WEAKREF(name, mod); \
            if (PyObject_SetItem(modules, name, Py_None) < 0) { \
                PyErr_FormatUnraisable("Exception ignored while removing modules"); \
            } \
        }

    if (PyDict_CheckExact(modules)) {
        Py_ssize_t pos = 0;
        PyObject *key, *value;
        while (PyDict_Next(modules, &pos, &key, &value)) {
            CLEAR_MODULE(key, value);
        }
    }
    else {
        PyObject *iterator = PyObject_GetIter(modules);
        if (iterator == NULL) {
            PyErr_FormatUnraisable("Exception ignored while removing modules");
        }
        else {
            PyObject *key;
            while ((key = PyIter_Next(iterator))) {
                PyObject *value = PyObject_GetItem(modules, key);
                if (value == NULL) {
                    PyErr_FormatUnraisable("Exception ignored while removing modules");
                    Py_DECREF(key);
                    continue;
                }
                CLEAR_MODULE(key, value);
                Py_DECREF(value);
                Py_DECREF(key);
            }
            if (PyErr_Occurred()) {
                PyErr_FormatUnraisable("Exception ignored while removing modules");
            }
            Py_DECREF(iterator);
        }
    }
#undef CLEAR_MODULE
#undef STORE_MODULE_WEAKREF

    return weaklist;
}


static void
finalize_clear_modules_dict(PyObject *modules)
{
    if (PyDict_CheckExact(modules)) {
        PyDict_Clear(modules);
    }
    else {
        if (PyObject_CallMethodNoArgs(modules, &_Py_ID(clear)) == NULL) {
            PyErr_FormatUnraisable("Exception ignored while clearing sys.modules");
        }
    }
}


static void
finalize_restore_builtins(PyThreadState *tstate)
{
    PyInterpreterState *interp = tstate->interp;
    PyObject *dict = PyDict_Copy(interp->builtins);
    if (dict == NULL) {
        PyErr_FormatUnraisable("Exception ignored while restoring builtins");
    }
    PyDict_Clear(interp->builtins);
    if (PyDict_Update(interp->builtins, interp->builtins_copy)) {
        PyErr_FormatUnraisable("Exception ignored while restoring builtins");
    }
    Py_XDECREF(dict);
}


static void
finalize_modules_clear_weaklist(PyInterpreterState *interp,
                                PyObject *weaklist, int verbose)
{
    // First clear modules imported later
    for (Py_ssize_t i = PyList_GET_SIZE(weaklist) - 1; i >= 0; i--) {
        PyObject *tup = PyList_GET_ITEM(weaklist, i);
        PyObject *name = PyTuple_GET_ITEM(tup, 0);
        PyObject *mod = _PyWeakref_GET_REF(PyTuple_GET_ITEM(tup, 1));
        if (mod == NULL) {
            continue;
        }
        assert(PyModule_Check(mod));
        PyObject *dict = _PyModule_GetDict(mod);  // borrowed reference
        if (dict == interp->builtins || dict == interp->sysdict) {
            Py_DECREF(mod);
            continue;
        }
        if (verbose && PyUnicode_Check(name)) {
            PySys_FormatStderr("# cleanup[3] wiping %U\n", name);
        }
        _PyModule_Clear(mod);
        Py_DECREF(mod);
    }
}


static void
finalize_clear_sys_builtins_dict(PyInterpreterState *interp, int verbose)
{
    // Clear sys dict
    if (verbose) {
        PySys_FormatStderr("# cleanup[3] wiping sys\n");
    }
    _PyModule_ClearDict(interp->sysdict);

    // Clear builtins dict
    if (verbose) {
        PySys_FormatStderr("# cleanup[3] wiping builtins\n");
    }
    _PyModule_ClearDict(interp->builtins);
}


/* Clear modules, as good as we can */
// XXX Move most of this to import.c.
static void
finalize_modules(PyThreadState *tstate)
{
    PyInterpreterState *interp = tstate->interp;

    // Invalidate all executors and turn off JIT:
    interp->jit = false;
    interp->compiling = false;
#ifdef _Py_TIER2
    _Py_Executors_InvalidateAll(interp, 0);
#endif

    // Stop watching __builtin__ modifications
    if (PyDict_Unwatch(0, interp->builtins) < 0) {
        // might happen if interp is cleared before watching the __builtin__
        PyErr_Clear();
    }
    PyObject *modules = _PyImport_GetModules(interp);
    if (modules == NULL) {
        // Already done
        return;
    }
    int verbose = _PyInterpreterState_GetConfig(interp)->verbose;

    // Delete some special builtins._ and sys attributes first.  These are
    // common places where user values hide and people complain when their
    // destructors fail.  Since the modules containing them are
    // deleted *last* of all, they would come too late in the normal
    // destruction order.  Sigh.
    //
    // XXX Perhaps these precautions are obsolete. Who knows?
    finalize_modules_delete_special(tstate, verbose);

    // Remove all modules from sys.modules, hoping that garbage collection
    // can reclaim most of them: set all sys.modules values to None.
    //
    // We prepare a list which will receive (name, weakref) tuples of
    // modules when they are removed from sys.modules.  The name is used
    // for diagnosis messages (in verbose mode), while the weakref helps
    // detect those modules which have been held alive.
    PyObject *weaklist = finalize_remove_modules(modules, verbose);

    // Clear the modules dict
    finalize_clear_modules_dict(modules);

    // Restore the original builtins dict, to ensure that any
    // user data gets cleared.
    finalize_restore_builtins(tstate);

    // Collect garbage
#ifndef WII_BUILD
    // On Wii: skip -- GC traversal DSI-crashes after module dicts are
    // cleared (type pointers from dlopen'd .so modules become stale).
    _PyGC_CollectNoFail(tstate);
#endif

    // Dump GC stats before it's too late, since it uses the warnings
    // machinery.
    _PyGC_DumpShutdownStats(interp);

    if (weaklist != NULL) {
        // Now, if there are any modules left alive, clear their globals to
        // minimize potential leaks.  All C extension modules actually end
        // up here, since they are kept alive in the interpreter state.
        //
        // The special treatment of "builtins" here is because even
        // when it's not referenced as a module, its dictionary is
        // referenced by almost every module's __builtins__.  Since
        // deleting a module clears its dictionary (even if there are
        // references left to it), we need to delete the "builtins"
        // module last.  Likewise, we don't delete sys until the very
        // end because it is implicitly referenced (e.g. by print).
        //
        // Since dict is ordered in CPython 3.6+, modules are saved in
        // importing order.  First clear modules imported later.
        finalize_modules_clear_weaklist(interp, weaklist, verbose);
        Py_DECREF(weaklist);
    }

    // Clear sys and builtins modules dict
    finalize_clear_sys_builtins_dict(interp, verbose);

    // Clear module dict copies stored in the interpreter state:
    // clear PyInterpreterState.modules_by_index and
    // clear PyModuleDef.m_base.m_copy (of extensions not using the multi-phase
    // initialization API)
    _PyImport_ClearModulesByIndex(interp);

    // Clear the dict of lazily loaded module nname to submodule names
    _PyImport_ClearLazyModules(interp);

    // Clear and delete the modules directory.  Actual modules will
    // still be there only if imported during the execution of some
    // destructor.
    _PyImport_ClearModules(interp);

    // Collect garbage once more
#ifndef WII_BUILD
    // On Wii: same reason as above -- skip to avoid DSI on stale types.
    _PyGC_CollectNoFail(tstate);
#endif
}


/* Flush stdout and stderr */

static int
file_is_closed(PyObject *fobj)
{
    int r;
    PyObject *tmp = PyObject_GetAttrString(fobj, "closed");
    if (tmp == NULL) {
        PyErr_Clear();
        return 0;
    }
    r = PyObject_IsTrue(tmp);
    Py_DECREF(tmp);
    if (r < 0)
        PyErr_Clear();
    return r > 0;
}


static int
flush_std_files(void)
{
    PyObject *file;
    int status = 0;

    if (PySys_GetOptionalAttr(&_Py_ID(stdout), &file) < 0) {
        status = -1;
    }
    else if (file != NULL && file != Py_None && !file_is_closed(file)) {
        if (_PyFile_Flush(file) < 0) {
            status = -1;
        }
    }
    if (status < 0) {
        PyErr_FormatUnraisable("Exception ignored while flushing sys.stdout");
    }
    Py_XDECREF(file);

    if (PySys_GetOptionalAttr(&_Py_ID(stderr), &file) < 0) {
        PyErr_Clear();
        status = -1;
    }
    else if (file != NULL && file != Py_None && !file_is_closed(file)) {
        if (_PyFile_Flush(file) < 0) {
            PyErr_Clear();
            status = -1;
        }
    }
    Py_XDECREF(file);

    return status;
}

/* Undo the effect of Py_Initialize().

   Beware: if multiple interpreter and/or thread states exist, these
   are not wiped out; only the current thread and interpreter state
   are deleted.  But since everything else is deleted, those other
   interpreter and thread states should no longer be used.

   (XXX We should do better, e.g. wipe out all interpreters and
   threads.)

   Locking: as above.

*/


static void
finalize_interp_types(PyInterpreterState *interp)
{
    _PyTypes_FiniExtTypes(interp);
    _PyUnicode_FiniTypes(interp);
    _PySys_FiniTypes(interp);
    _PyXI_FiniTypes(interp);
    _PyExc_Fini(interp);
    _PyFloat_FiniType(interp);
    _PyLong_FiniTypes(interp);
    _PyThread_FiniType(interp);
    // XXX fini collections module static types (_PyStaticType_Dealloc())
    // XXX fini IO module static types (_PyStaticType_Dealloc())
    _PyErr_FiniTypes(interp);
    _PyTypes_FiniTypes(interp);

    _PyTypes_Fini(interp);
#ifdef Py_GIL_DISABLED
    _PyObject_FinalizeUniqueIdPool(interp);
#endif

    _PyCode_Fini(interp);

    // Call _PyUnicode_ClearInterned() before _PyDict_Fini() since it uses
    // a dict internally.
    _PyUnicode_ClearInterned(interp);

    _PyUnicode_Fini(interp);

#ifndef Py_GIL_DISABLED
    // With Py_GIL_DISABLED:
    // the freelists for the current thread state have already been cleared.
    struct _Py_freelists *freelists = _Py_freelists_GET();
    _PyObject_ClearFreeLists(freelists, 1);
#endif

#ifdef Py_DEBUG
    _PyStaticObjects_CheckRefcnt(interp);
#endif
}


static void
finalize_interp_clear(PyThreadState *tstate)
{
    int is_main_interp = _Py_IsMainInterpreter(tstate->interp);

    _PyXI_Fini(tstate->interp);
    _PyExc_ClearExceptionGroupType(tstate->interp);
    _Py_clear_generic_types(tstate->interp);
    _PyTypes_FiniCachedDescriptors(tstate->interp);

    /* Clear interpreter state and all thread states */
    _PyInterpreterState_Clear(tstate);

    /* Clear all loghooks */
    /* Both _PySys_Audit function and users still need PyObject, such as tuple.
       Call _PySys_ClearAuditHooks when PyObject available. */
    if (is_main_interp) {
        _PySys_ClearAuditHooks(tstate);
    }

    if (is_main_interp) {
        _Py_HashRandomization_Fini();
        _PyArg_Fini();
        _Py_ClearFileSystemEncoding();
        _PyPerfTrampoline_Fini();
    }

    finalize_interp_types(tstate->interp);

    /* Finalize dtoa at last so that finalizers calling repr of float doesn't crash */
    _PyDtoa_Fini(tstate->interp);

    /* Free any delayed free requests immediately */
    _PyMem_FiniDelayed(tstate->interp);

    /* finalize_interp_types may allocate Python objects so we may need to
       abandon mimalloc segments again */
    _PyThreadState_ClearMimallocHeaps(tstate);
}


static void
finalize_interp_delete(PyInterpreterState *interp)
{
    /* Cleanup auto-thread-state */
    _PyGILState_Fini(interp);

    /* We can't call _PyEval_FiniGIL() here because destroying the GIL lock can
       fail when it is being awaited by another running daemon thread (see
       bpo-9901). Instead pycore_create_interpreter() destroys the previously
       created GIL, which ensures that Py_Initialize / Py_FinalizeEx can be
       called multiple times. */

    PyInterpreterState_Delete(interp);
}


/* Conceptually, there isn't a good reason for Py_Finalize()
   to be called in any other thread than the one where Py_Initialize()
   was called.  Consequently, it would make sense to fail if the thread
   or thread state (or interpreter) don't match.  However, such
   constraints have never been enforced, and, as unlikely as it may be,
   there may be users relying on the unconstrained behavior.  Thus,
   we do our best here to accommodate that possibility. */

static PyThreadState *
resolve_final_tstate(_PyRuntimeState *runtime)
{
    PyThreadState *main_tstate = runtime->main_tstate;
    assert(main_tstate != NULL);
    assert(main_tstate->thread_id == runtime->main_thread);
    PyInterpreterState *main_interp = _PyInterpreterState_Main();
    assert(main_tstate->interp == main_interp);

    PyThreadState *tstate = _PyThreadState_GET();
    if (_Py_IsMainThread()) {
        if (tstate != main_tstate) {
            /* This implies that Py_Finalize() was called while
               a non-main interpreter was active or while the main
               tstate was temporarily swapped out with another.
               Neither case should be allowed, but, until we get around
               to fixing that (and Py_Exit()), we're letting it go. */
            (void)PyThreadState_Swap(main_tstate);
        }
    }
    else {
        /* This is another unfortunate case where Py_Finalize() was
           called when it shouldn't have been.  We can't simply switch
           over to the main thread.  At the least, however, we can make
           sure the main interpreter is active. */
        if (!_Py_IsMainInterpreter(tstate->interp)) {
            /* We don't go to the trouble of updating runtime->main_tstate
               since it will be dead soon anyway. */
            main_tstate =
                _PyThreadState_New(main_interp, _PyThreadState_WHENCE_FINI);
            if (main_tstate != NULL) {
                _PyThreadState_Bind(main_tstate);
                (void)PyThreadState_Swap(main_tstate);
            }
            else {
                /* Fall back to the current tstate.  It's better than nothing. */
                // XXX No it's not
                main_tstate = tstate;
            }
        }
    }
    assert(main_tstate != NULL);

    /* We might want to warn if main_tstate->current_frame != NULL. */

    return main_tstate;
}

#ifdef Py_GIL_DISABLED
#define ASSERT_WORLD_STOPPED(interp) assert(interp->runtime->stoptheworld.world_stopped)
#else
#define ASSERT_WORLD_STOPPED(interp)
#endif

static int
interp_has_threads(PyInterpreterState *interp)
{
    /* This needs to check for non-daemon threads only, otherwise we get stuck
     * in an infinite loop. */
    assert(interp != NULL);
    ASSERT_WORLD_STOPPED(interp);
    assert(interp->threads.head != NULL);
    if (interp->threads.head->next == NULL) {
        // No other threads active, easy way out.
        return 0;
    }

    // We don't have to worry about locking this because the
    // world is stopped.
    _Py_FOR_EACH_TSTATE_UNLOCKED(interp, tstate) {
        if (tstate->_whence == _PyThreadState_WHENCE_THREADING) {
            return 1;
        }
    }

    return 0;
}

static int
interp_has_pending_calls(PyInterpreterState *interp)
{
    assert(interp != NULL);
    ASSERT_WORLD_STOPPED(interp);
    return interp->ceval.pending.npending != 0;
}

static int
interp_has_atexit_callbacks(PyInterpreterState *interp)
{
    assert(interp != NULL);
    assert(interp->atexit.callbacks != NULL);
    ASSERT_WORLD_STOPPED(interp);
    assert(PyList_CheckExact(interp->atexit.callbacks));
    return PyList_GET_SIZE(interp->atexit.callbacks) != 0;
}

static int
runtime_has_subinterpreters(_PyRuntimeState *runtime)
{
    assert(runtime != NULL);
    HEAD_LOCK(runtime);
    PyInterpreterState *interp = runtime->interpreters.head;
    HEAD_UNLOCK(runtime);
    return interp->next != NULL;
}

static void
make_pre_finalization_calls(PyThreadState *tstate, int subinterpreters)
{
    assert(tstate != NULL);
    PyInterpreterState *interp = tstate->interp;
    /* Each of these functions can start one another, e.g. a pending call
     * could start a thread or vice versa. To ensure that we properly clean
     * call everything, we run these in a loop until none of them run anything. */
    for (;;) {
        assert(!interp->runtime->stoptheworld.world_stopped);

        // Wrap up existing "threading"-module-created, non-daemon threads.
        wait_for_thread_shutdown(tstate);

        // Make any remaining pending calls.
        _Py_FinishPendingCalls(tstate);

        /* The interpreter is still entirely intact at this point, and the
        * exit funcs may be relying on that.  In particular, if some thread
        * or exit func is still waiting to do an import, the import machinery
        * expects Py_IsInitialized() to return true.  So don't say the
        * runtime is uninitialized until after the exit funcs have run.
        * Note that Threading.py uses an exit func to do a join on all the
        * threads created thru it, so this also protects pending imports in
        * the threads created via Threading.
        */

        _PyAtExit_Call(tstate->interp);

        if (subinterpreters) {
            /* Clean up any lingering subinterpreters.

            Two preconditions need to be met here:

                - This has to happen before _PyRuntimeState_SetFinalizing is
                called, or else threads might get prematurely blocked.
                - The world must not be stopped, as finalizers can run.
            */
            finalize_subinterpreters();
        }


        /* Stop the world to prevent other threads from creating threads or
         * atexit callbacks. On the default build, this is simply locked by
         * the GIL. For pending calls, we acquire the dedicated mutex, because
         * Py_AddPendingCall() can be called without an attached thread state.
         */

        PyMutex_Lock(&interp->ceval.pending.mutex);
        // XXX Why does _PyThreadState_DeleteList() rely on all interpreters
        // being stopped?
        _PyEval_StopTheWorldAll(interp->runtime);
        int has_subinterpreters = subinterpreters
                                    ? runtime_has_subinterpreters(interp->runtime)
                                    : 0;
        int should_continue = (interp_has_threads(interp)
                              || interp_has_atexit_callbacks(interp)
                              || interp_has_pending_calls(interp)
                              || has_subinterpreters);
        if (!should_continue) {
            break;
        }
        _PyEval_StartTheWorldAll(interp->runtime);
        PyMutex_Unlock(&interp->ceval.pending.mutex);
    }
    assert(PyMutex_IsLocked(&interp->ceval.pending.mutex));
    ASSERT_WORLD_STOPPED(interp);
}

static int
_Py_Finalize(_PyRuntimeState *runtime)
{
    int status = 0;

    /* Bail out early if already finalized (or never initialized). */
    if (!runtime->initialized) {
        return status;
    }

    /* Get final thread state pointer. */
    PyThreadState *tstate = resolve_final_tstate(runtime);

    // Block some operations.
    tstate->interp->finalizing = 1;

    // This call stops the world and takes the pending calls lock.
    make_pre_finalization_calls(tstate, /*subinterpreters=*/1);

    assert(_PyThreadState_GET() == tstate);

    /* Copy the core config, PyInterpreterState_Delete() free
       the core config memory */
#ifdef Py_REF_DEBUG
    int show_ref_count = tstate->interp->config.show_ref_count;
#endif
#ifdef Py_TRACE_REFS
    int dump_refs = tstate->interp->config.dump_refs;
    wchar_t *dump_refs_file = tstate->interp->config.dump_refs_file;
#endif
#ifdef WITH_PYMALLOC
    int malloc_stats = tstate->interp->config.malloc_stats;
#endif

    /* Ensure that remaining threads are detached */
    ASSERT_WORLD_STOPPED(tstate->interp);

    /* Remaining daemon threads will be trapped in PyThread_hang_thread
       when they attempt to take the GIL (ex: PyEval_RestoreThread()). */
    _PyInterpreterState_SetFinalizing(tstate->interp, tstate);
    _PyRuntimeState_SetFinalizing(runtime, tstate);
    runtime->initialized = 0;
    runtime->core_initialized = 0;

    // XXX Call something like _PyImport_Disable() here?

    /* Remove the state of all threads of the interpreter, except for the
       current thread. In practice, only daemon threads should still be alive,
       except if wait_for_thread_shutdown() has been cancelled by CTRL+C.
       We start the world once we are the only thread state left,
       before we call destructors. */
    PyThreadState *list = _PyThreadState_RemoveExcept(tstate);
    for (PyThreadState *p = list; p != NULL; p = p->next) {
        _PyThreadState_SetShuttingDown(p);
    }
    _PyEval_StartTheWorldAll(runtime);
    PyMutex_Unlock(&tstate->interp->ceval.pending.mutex);

    /* Clear frames of other threads to call objects destructors. Destructors
       will be called in the current Python thread. Since
       _PyRuntimeState_SetFinalizing() has been called, no other Python thread
       can take the GIL at this point: if they try, they will hang in
       _PyThreadState_HangThread. */
    _PyThreadState_DeleteList(list, /*is_after_fork=*/0);

    /* At this point no Python code should be running at all.
       The only thread state left should be the main thread of the main
       interpreter (AKA tstate), in which this code is running right now.
       There may be other OS threads running but none of them will have
       thread states associated with them, nor will be able to create
       new thread states.

       Thus tstate is the only possible thread state from here on out.
       It may still be used during finalization to run Python code as
       needed or provide runtime state (e.g. sys.modules) but that will
       happen sparingly.  Furthermore, the order of finalization aims
       to not need a thread (or interpreter) state as soon as possible.
     */
    // XXX Make sure we are preventing the creating of any new thread states
    // (or interpreters).

    /* Flush sys.stdout and sys.stderr */
    if (flush_std_files() < 0) {
        status = -1;
    }

    /* Disable signal handling */
    _PySignal_Fini();

    /* Collect garbage.  This may call finalizers; it's nice to call these
     * before all modules are destroyed.
     * XXX If a __del__ or weakref callback is triggered here, and tries to
     * XXX import a module, bad things can happen, because Python no
     * XXX longer believes it's initialized.
     * XXX     Fatal Python error: Interpreter not initialized (version mismatch?)
     * XXX is easy to provoke that way.  I've also seen, e.g.,
     * XXX     Exception exceptions.ImportError: 'No module named sha'
     * XXX         in <function callback at 0x008F5718> ignored
     * XXX but I'm unclear on exactly how that one happens.  In any case,
     * XXX I haven't seen a real-life report of either of these.
     */
#ifndef WII_BUILD
    /* On Wii: skip this GC pass. The GC traversal crashes (DSI) when
     * types defined in dlopen'd .so modules are encountered -- the
     * pre-module-cleanup GC is advisory only (upstream already disables
     * the final GC with #if 0 for similar reasons). */
    PyGC_Collect();
#endif

    /* Destroy all modules */
    _PyImport_FiniExternal(tstate->interp);
    finalize_modules(tstate);

    /* Print debug stats if any */
    _PyEval_Fini();


    /* Flush sys.stdout and sys.stderr (again, in case more was printed) */
    if (flush_std_files() < 0) {
        status = -1;
    }

    /* Collect final garbage.  This disposes of cycles created by
     * class definitions, for example.
     * XXX This is disabled because it caused too many problems.  If
     * XXX a __del__ or weakref callback triggers here, Python code has
     * XXX a hard time running, because even the sys module has been
     * XXX cleared out (sys.stdout is gone, sys.excepthook is gone, etc).
     * XXX One symptom is a sequence of information-free messages
     * XXX coming from threads (if a __del__ or callback is invoked,
     * XXX other threads can execute too, and any exception they encounter
     * XXX triggers a comedy of errors as subsystem after subsystem
     * XXX fails to find what it *expects* to find in sys to help report
     * XXX the exception and consequent unexpected failures).  I've also
     * XXX seen segfaults then, after adding print statements to the
     * XXX Python code getting called.
     */
#if 0
    _PyGC_CollectIfEnabled();
#endif

    /* Disable tracemalloc after all Python objects have been destroyed,
       so it is possible to use tracemalloc in objects destructor. */
    _PyTraceMalloc_Fini();

    /* Finalize any remaining import state */
    // XXX Move these up to where finalize_modules() is currently.
    _PyImport_FiniCore(tstate->interp);
    _PyImport_Fini();

    /* unload faulthandler module */
    _PyFaulthandler_Fini();

    /* dump hash stats */
    _PyHash_Fini();

#ifdef Py_TRACE_REFS
    /* Display all objects still alive -- this can invoke arbitrary
     * __repr__ overrides, so requires a mostly-intact interpreter.
     * Alas, a lot of stuff may still be alive now that will be cleaned
     * up later.
     */

    FILE *dump_refs_fp = NULL;
    if (dump_refs_file != NULL) {
        dump_refs_fp = _Py_wfopen(dump_refs_file, L"w");
        if (dump_refs_fp == NULL) {
            fprintf(stderr, "PYTHONDUMPREFSFILE: cannot create file: %ls\n", dump_refs_file);
        }
    }

    if (dump_refs) {
        _Py_PrintReferences(tstate->interp, stderr);
    }

    if (dump_refs_fp != NULL) {
        _Py_PrintReferences(tstate->interp, dump_refs_fp);
    }
#endif /* Py_TRACE_REFS */

    /* At this point there's almost no other Python code that will run,
       nor interpreter state needed.  The only possibility is the
       finalizers of the objects stored on tstate (and tstate->interp),
       which are triggered via finalize_interp_clear().

       For now we operate as though none of those finalizers actually
       need an operational thread state or interpreter.  In reality,
       those finalizers may rely on some part of tstate or
       tstate->interp, and/or may raise exceptions
       or otherwise fail.
     */
    // XXX Do this sooner during finalization.
    // XXX Ensure finalizer errors are handled properly.

    finalize_interp_clear(tstate);

#ifdef _Py_JIT
    /* Free JIT shim memory */
    _PyJIT_Fini();
#endif

#ifdef Py_TRACE_REFS
    /* Display addresses (& refcnts) of all objects still alive.
     * An address can be used to find the repr of the object, printed
     * above by _Py_PrintReferences. */
    if (dump_refs) {
        _Py_PrintReferenceAddresses(tstate->interp, stderr);
    }
    if (dump_refs_fp != NULL) {
        _Py_PrintReferenceAddresses(tstate->interp, dump_refs_fp);
        fclose(dump_refs_fp);
    }
#endif /* Py_TRACE_REFS */

#ifdef WITH_PYMALLOC
    if (malloc_stats) {
        _PyObject_DebugMallocStats(stderr);
    }
#endif

    finalize_interp_delete(tstate->interp);

#ifdef Py_REF_DEBUG
    if (show_ref_count) {
        _PyDebug_PrintTotalRefs();
    }
    _Py_FinalizeRefTotal(runtime);
#endif
    _Py_FinalizeAllocatedBlocks(runtime);

    call_ll_exitfuncs(runtime);

    _PyRuntime_Finalize();
    return status;
}

int
Py_FinalizeEx(void)
{
    return _Py_Finalize(&_PyRuntime);
}

void
Py_Finalize(void)
{
    (void)_Py_Finalize(&_PyRuntime);
}


/* Create and initialize a new interpreter and thread, and return the
   new thread.  This requires that Py_Initialize() has been called
   first.

   Unsuccessful initialization yields a NULL pointer.  Note that *no*
   exception information is available even in this case -- the
   exception information is held in the thread, and there is no
   thread.

   Locking: as above.

*/

static PyStatus
new_interpreter(PyThreadState **tstate_p,
                const PyInterpreterConfig *config, long whence)
{
    PyStatus status;

    status = _PyRuntime_Initialize();
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
    _PyRuntimeState *runtime = &_PyRuntime;

    if (!runtime->initialized) {
        return _PyStatus_ERR("Py_Initialize must be called first");
    }

    /* Issue #10915, #15751: The GIL API doesn't work with multiple
       interpreters: disable PyGILState_Check(). */
    _Py_atomic_store_int_relaxed(&runtime->gilstate.check_enabled, 0);

    // XXX Might new_interpreter() have been called without the GIL held?
    PyThreadState *save_tstate = _PyThreadState_GET();
    PyThreadState *tstate = NULL;
    PyInterpreterState *interp;
    status = _PyInterpreterState_New(save_tstate, &interp);
    if (interp == NULL) {
        goto error;
    }
    _PyInterpreterState_SetWhence(interp, whence);
    interp->_ready = 1;

    /* Initialize the module dict watcher early, before any modules are created */
    if (_PyModule_InitModuleDictWatcher(interp) != 0) {
        goto error;
    }

    /* From this point until the init_interp_create_gil() call,
       we must not do anything that requires that the GIL be held
       (or otherwise exist).  That applies whether or not the new
       interpreter has its own GIL (e.g. the main interpreter). */
    if (save_tstate != NULL) {
        _PyThreadState_Detach(save_tstate);
    }

    /* Copy the current interpreter config into the new interpreter */
    const PyConfig *src_config;
    if (save_tstate != NULL) {
        src_config = _PyInterpreterState_GetConfig(save_tstate->interp);
    }
    else
    {
        /* No current thread state, copy from the main interpreter */
        PyInterpreterState *main_interp = _PyInterpreterState_Main();
        src_config = _PyInterpreterState_GetConfig(main_interp);
    }

    /* This does not require that the GIL be held. */
    status = _PyConfig_Copy(&interp->config, src_config);
    if (_PyStatus_EXCEPTION(status)) {
        goto error;
    }

    /* This does not require that the GIL be held. */
    status = init_interp_settings(interp, config);
    if (_PyStatus_EXCEPTION(status)) {
        goto error;
    }

    // This could be done in init_interpreter() (in pystate.c) if it
    // didn't depend on interp->feature_flags being set already.
    status = _PyObject_InitState(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }

#ifdef Py_STATS
    // initialize pystats.  This must be done after the settings are loaded.
    status = _PyStats_InterpInit(interp);
    if (_PyStatus_EXCEPTION(status)) {
        return status;
    }
#endif

    // initialize the interp->obmalloc state.  This must be done after
    // the settings are loaded (so that feature_flags are set) but before
    // any calls are made to obmalloc functions.
    if (_PyMem_init_obmalloc(interp) < 0) {
        status = _PyStatus_NO_MEMORY();
        goto error;
    }

    tstate = _PyThreadState_New(interp, _PyThreadState_WHENCE_INIT);
    if (tstate == NULL) {
        status = _PyStatus_NO_MEMORY();
        goto error;
    }

    _PyThreadState_Bind(tstate);
    init_interp_create_gil(tstate, config->gil);

    /* No objects have been created yet. */

    status = pycore_interp_init(tstate);
    if (_PyStatus_EXCEPTION(status)) {
        goto error;
    }

    status = init_interp_main(tstate);
    if (_PyStatus_EXCEPTION(status)) {
        goto error;
    }

    *tstate_p = tstate;
    return _PyStatus_OK();

error:
    *tstate_p = NULL;
    if (tstate != NULL) {
        Py_EndInterpreter(tstate);
    } else if (interp != NULL) {
        PyInterpreterState_Delete(interp);
    }
    if (save_tstate != NULL) {
        _PyThreadState_Attach(save_tstate);
    }
    return status;
}

PyStatus
Py_NewInterpreterFromConfig(PyThreadState **tstate_p,
                            const PyInterpreterConfig *config)
{
    long whence = _PyInterpreterState_WHENCE_CAPI;
    return new_interpreter(tstate_p, config, whence);
}

PyThreadState *
Py_NewInterpreter(void)
{
    PyThreadState *tstate = NULL;
    long whence = _PyInterpreterState_WHENCE_LEGACY_CAPI;
    const PyInterpreterConfig config = _PyInterpreterConfig_LEGACY_INIT;
    PyStatus status = new_interpreter(&tstate, &config, whence);
    if (_PyStatus_EXCEPTION(status)) {
        Py_ExitStatusException(status);
    }
    return tstate;
}

/* Delete an interpreter.  This requires that the given thread state
   is current, and that the thread has no remaining frames.
   It is a fatal error to violate these constraints.

   (Py_FinalizeEx() doesn't have these constraints -- it zaps
   everything, regardless.)

   Locking: as above.

*/

void
Py_EndInterpreter(PyThreadState *tstate)
{
    PyInterpreterState *interp = tstate->interp;

    if (tstate != _PyThreadState_GET()) {
        Py_FatalError("thread is not current");
    }
    if (tstate->current_frame != tstate->base_frame) {
        Py_FatalError("thread still has a frame");
    }
    interp->finalizing = 1;

    // This call stops the world and takes the pending calls lock.
    make_pre_finalization_calls(tstate, /*subinterpreters=*/0);

    ASSERT_WORLD_STOPPED(interp);
    /* Remaining daemon threads will automatically exit
       when they attempt to take the GIL (ex: PyEval_RestoreThread()). */
    _PyInterpreterState_SetFinalizing(interp, tstate);

    PyThreadState *list = _PyThreadState_RemoveExcept(tstate);
    for (PyThreadState *p = list; p != NULL; p = p->next) {
        _PyThreadState_SetShuttingDown(p);
    }

    _PyEval_StartTheWorldAll(interp->runtime);
    PyMutex_Unlock(&interp->ceval.pending.mutex);
    _PyThreadState_DeleteList(list, /*is_after_fork=*/0);

    // XXX Call something like _PyImport_Disable() here?

    _PyImport_FiniExternal(tstate->interp);
    finalize_modules(tstate);
    _PyImport_FiniCore(tstate->interp);

    finalize_interp_clear(tstate);
    finalize_interp_delete(tstate->interp);
}

int
_Py_IsInterpreterFinalizing(PyInterpreterState *interp)
{
    /* We check the runtime first since, in a daemon thread,
       interp might be dangling pointer. */
    PyThreadState *finalizing = _PyRuntimeState_GetFinalizing(&_PyRuntime);
    if (finalizing == NULL) {
        finalizing = _PyInterpreterState_GetFinalizing(interp);
    }
    return finalizing != NULL;
}

static void
finalize_subinterpreters(void)
{
    PyThreadState *final_tstate = _PyThreadState_GET();
    PyInterpreterState *main_interp = _PyInterpreterState_Main();
    assert(final_tstate->interp == main_interp);
    _PyRuntimeState *runtime = main_interp->runtime;
    assert(!runtime->stoptheworld.world_stopped);
    assert(_PyRuntimeState_GetFinalizing(runtime) == NULL);
    struct pyinterpreters *interpreters = &runtime->interpreters;

    /* Get the first interpreter in the list. */
    HEAD_LOCK(runtime);
    PyInterpreterState *interp = interpreters->head;
    if (interp == main_interp) {
        interp = interp->next;
    }
    HEAD_UNLOCK(runtime);

    /* Bail out if there are no subinterpreters left. */
    if (interp == NULL) {
        return;
    }

    /* Warn the user if they forgot to clean up subinterpreters. */
    (void)PyErr_WarnEx(
            PyExc_RuntimeWarning,
            "remaining subinterpreters; "
            "close them with Interpreter.close()",
            0);

    /* Swap out the current tstate, which we know must belong
       to the main interpreter. */
    _PyThreadState_Detach(final_tstate);

    /* Clean up all remaining subinterpreters. */
    while (interp != NULL) {
        /* Make a tstate for finalization. */
        PyThreadState *tstate = _PyThreadState_NewBound(interp, _PyThreadState_WHENCE_FINI);
        if (tstate == NULL) {
            // XXX Some graceful way to always get a thread state?
            Py_FatalError("thread state allocation failed");
        }

        /* Enter the subinterpreter. */
        _PyThreadState_Attach(tstate);

        /* Destroy the subinterpreter. */
        Py_EndInterpreter(tstate);
        assert(_PyThreadState_GET() == NULL);

        /* Advance to the next interpreter. */
        HEAD_LOCK(runtime);
        interp = interpreters->head;
        if (interp == main_interp) {
            interp = interp->next;
        }
        HEAD_UNLOCK(runtime);
    }

    /* Switch back to the main interpreter. */
    _PyThreadState_Attach(final_tstate);
}


/* Add the __main__ module */

static PyStatus
add_main_module(PyInterpreterState *interp)
{
    PyObject *m, *d;
    m = PyImport_AddModuleObject(&_Py_ID(__main__));
    if (m == NULL)
        return _PyStatus_ERR("can't create __main__ module");

    d = PyModule_GetDict(m);

    int has_builtins = PyDict_ContainsString(d, "__builtins__");
    if (has_builtins < 0) {
        return _PyStatus_ERR("Failed to test __main__.__builtins__");
    }
    if (!has_builtins) {
        PyObject *bimod = PyImport_ImportModule("builtins");
        if (bimod == NULL) {
            return _PyStatus_ERR("Failed to retrieve builtins module");
        }
        if (PyDict_SetItemString(d, "__builtins__", bimod) < 0) {
            return _PyStatus_ERR("Failed to initialize __main__.__builtins__");
        }
        Py_DECREF(bimod);
    }

    /* Main is a little special - BuiltinImporter is the most appropriate
     * initial setting for its __loader__ attribute. A more suitable value
     * will be set if __main__ gets further initialized later in the startup
     * process.
     */
    PyObject *loader;
    if (PyDict_GetItemStringRef(d, "__loader__", &loader) < 0) {
        return _PyStatus_ERR("Failed to test __main__.__loader__");
    }
    int has_loader = !(loader == NULL || loader == Py_None);
    Py_XDECREF(loader);
    if (!has_loader) {
        PyObject *loader = _PyImport_GetImportlibLoader(interp,
                                                        "BuiltinImporter");
        if (loader == NULL) {
            return _PyStatus_ERR("Failed to retrieve BuiltinImporter");
        }
        if (PyDict_SetItemString(d, "__loader__", loader) < 0) {
            return _PyStatus_ERR("Failed to initialize __main__.__loader__");
        }
        Py_DECREF(loader);
    }
    return _PyStatus_OK();
}

/* Import the site module (not into __main__ though) */

static PyStatus
init_import_site(void)
{
    PyObject *m;
    m = PyImport_ImportModule("site");
    if (m == NULL) {
        return _PyStatus_ERR("Failed to import the site module");
    }
    Py_DECREF(m);
    return _PyStatus_OK();
}

/* returns Py_None if the fd is not valid */
static PyObject*
create_stdio(const PyConfig *config, PyObject* io,
    int fd, int write_mode, const char* name,
    const wchar_t* encoding, const wchar_t* errors)
{
    PyObject *buf = NULL, *stream = NULL, *text = NULL, *raw = NULL, *res;
    const char* mode;
    const char* newline;
    PyObject *line_buffering, *write_through;
    int buffering, isatty;
    const int buffered_stdio = config->buffered_stdio;

    if (!_Py_IsValidFD(fd)) {
        Py_RETURN_NONE;
    }

    /* stdin is always opened in buffered mode, first because it shouldn't
       make a difference in common use cases, second because TextIOWrapper
       depends on the presence of a read1() method which only exists on
       buffered streams.
    */
    if (!buffered_stdio && write_mode)
        buffering = 0;
    else
        buffering = -1;
    if (write_mode)
        mode = "wb";
    else
        mode = "rb";
    buf = _PyObject_CallMethod(io, &_Py_ID(open), "isiOOOO",
                               fd, mode, buffering,
                               Py_None, Py_None, /* encoding, errors */
                               Py_None, Py_False); /* newline, closefd */
    if (buf == NULL)
        goto error;

    if (buffering) {
        raw = PyObject_GetAttr(buf, &_Py_ID(raw));
        if (raw == NULL)
            goto error;
    }
    else {
        raw = Py_NewRef(buf);
    }

#ifdef HAVE_WINDOWS_CONSOLE_IO
    /* Windows console IO is always UTF-8 encoded */
    PyTypeObject *winconsoleio_type = (PyTypeObject *)PyImport_ImportModuleAttr(
            &_Py_ID(_io), &_Py_ID(_WindowsConsoleIO));
    if (winconsoleio_type == NULL) {
        goto error;
    }
    int is_subclass = PyObject_TypeCheck(raw, winconsoleio_type);
    Py_DECREF(winconsoleio_type);
    if (is_subclass) {
        encoding = L"utf-8";
    }
#endif

    text = PyUnicode_FromString(name);
    if (text == NULL || PyObject_SetAttr(raw, &_Py_ID(name), text) < 0)
        goto error;
    res = PyObject_CallMethodNoArgs(raw, &_Py_ID(isatty));
    if (res == NULL)
        goto error;
    isatty = PyObject_IsTrue(res);
    Py_DECREF(res);
    if (isatty == -1)
        goto error;
    if (!buffered_stdio)
        write_through = Py_True;
    else
        write_through = Py_False;
    if (buffered_stdio && (isatty || fd == fileno(stderr)))
        line_buffering = Py_True;
    else
        line_buffering = Py_False;

    Py_CLEAR(raw);
    Py_CLEAR(text);

#ifdef MS_WINDOWS
    /* sys.stdin: enable universal newline mode, translate "\r\n" and "\r"
       newlines to "\n".
       sys.stdout and sys.stderr: translate "\n" to "\r\n". */
    newline = NULL;
#else
    /* sys.stdin: split lines at "\n".
       sys.stdout and sys.stderr: don't translate newlines (use "\n"). */
    newline = "\n";
#endif

    PyObject *encoding_str = PyUnicode_FromWideChar(encoding, -1);
    if (encoding_str == NULL) {
        Py_CLEAR(buf);
        goto error;
    }

    PyObject *errors_str = PyUnicode_FromWideChar(errors, -1);
    if (errors_str == NULL) {
        Py_CLEAR(buf);
        Py_CLEAR(encoding_str);
        goto error;
    }

    stream = _PyObject_CallMethod(io, &_Py_ID(TextIOWrapper), "OOOsOO",
                                  buf, encoding_str, errors_str,
                                  newline, line_buffering, write_through);
    Py_CLEAR(buf);
    Py_CLEAR(encoding_str);
    Py_CLEAR(errors_str);
    if (stream == NULL)
        goto error;

    if (write_mode)
        mode = "w";
    else
        mode = "r";
    text = PyUnicode_FromString(mode);
    if (!text || PyObject_SetAttr(stream, &_Py_ID(mode), text) < 0)
        goto error;
    Py_CLEAR(text);
    return stream;

error:
    Py_XDECREF(buf);
    Py_XDECREF(stream);
    Py_XDECREF(text);
    Py_XDECREF(raw);

    if (PyErr_ExceptionMatches(PyExc_OSError) && !_Py_IsValidFD(fd)) {
        /* Issue #24891: the file descriptor was closed after the first
           _Py_IsValidFD() check was called. Ignore the OSError and set the
           stream to None. */
        PyErr_Clear();
        Py_RETURN_NONE;
    }
    return NULL;
}

/* Set builtins.open to io.open */
static PyStatus
init_set_builtins_open(void)
{
    PyObject *wrapper;
    PyObject *bimod = NULL;
    PyStatus res = _PyStatus_OK();

    if (!(bimod = PyImport_ImportModule("builtins"))) {
        goto error;
    }

    if (!(wrapper = PyImport_ImportModuleAttrString("_io", "open"))) {
        goto error;
    }

    /* Set builtins.open */
    if (PyObject_SetAttrString(bimod, "open", wrapper) == -1) {
        Py_DECREF(wrapper);
        goto error;
    }
    Py_DECREF(wrapper);
    goto done;

error:
#ifdef WII_BUILD
    /* Wii: if _io isn't available yet, avoid hard failure. */
    PyErr_Clear();
    if (bimod != NULL) {
        Py_INCREF(Py_None);
        PyObject_SetAttrString(bimod, "open", Py_None);
    }
    res = _PyStatus_OK();
#else
    res = _PyStatus_ERR("can't initialize io.open");
#endif

done:
    Py_XDECREF(bimod);
    return res;
}


/* Create sys.stdin, sys.stdout and sys.stderr */
static PyStatus
init_sys_streams(PyThreadState *tstate)
{
    PyObject *iomod = NULL;
    PyObject *std = NULL;
    int fd;
    PyObject * encoding_attr;
    PyStatus res = _PyStatus_OK();
    const PyConfig *config = _PyInterpreterState_GetConfig(tstate->interp);

    /* Check that stdin is not a directory
       Using shell redirection, you can redirect stdin to a directory,
       crashing the Python interpreter. Catch this common mistake here
       and output a useful error message. Note that under MS Windows,
       the shell already prevents that. */
#ifndef MS_WINDOWS
    struct _Py_stat_struct sb;
    if (_Py_fstat_noraise(fileno(stdin), &sb) == 0 &&
        S_ISDIR(sb.st_mode)) {
        return _PyStatus_ERR("<stdin> is a directory, cannot continue");
    }
#endif

    if (!(iomod = PyImport_ImportModule("_io"))) {
        goto error;
    }

    /* Set sys.stdin */
    fd = fileno(stdin);
    /* Under some conditions stdin, stdout and stderr may not be connected
     * and fileno() may point to an invalid file descriptor. For example
     * GUI apps don't have valid standard streams by default.
     */
    std = create_stdio(config, iomod, fd, 0, "<stdin>",
                       config->stdio_encoding,
                       config->stdio_errors);
    if (std == NULL)
        goto error;
    PySys_SetObject("__stdin__", std);
    _PySys_SetAttr(&_Py_ID(stdin), std);
    Py_DECREF(std);

    /* Set sys.stdout */
    fd = fileno(stdout);
    std = create_stdio(config, iomod, fd, 1, "<stdout>",
                       config->stdio_encoding,
                       config->stdio_errors);
    if (std == NULL)
        goto error;
    PySys_SetObject("__stdout__", std);
    _PySys_SetAttr(&_Py_ID(stdout), std);
    Py_DECREF(std);

#if 1 /* Disable this if you have trouble debugging bootstrap stuff */
    /* Set sys.stderr, replaces the preliminary stderr */
    fd = fileno(stderr);
    std = create_stdio(config, iomod, fd, 1, "<stderr>",
                       config->stdio_encoding,
                       L"backslashreplace");
    if (std == NULL)
        goto error;

    /* Same as hack above, pre-import stderr's codec to avoid recursion
       when import.c tries to write to stderr in verbose mode. */
    encoding_attr = PyObject_GetAttrString(std, "encoding");
    if (encoding_attr != NULL) {
        const char *std_encoding = PyUnicode_AsUTF8(encoding_attr);
        if (std_encoding != NULL) {
            PyObject *codec_info = _PyCodec_Lookup(std_encoding);
            Py_XDECREF(codec_info);
        }
        Py_DECREF(encoding_attr);
    }
    _PyErr_Clear(tstate);  /* Not a fatal error if codec isn't available */

    if (PySys_SetObject("__stderr__", std) < 0) {
        Py_DECREF(std);
        goto error;
    }
    if (_PySys_SetAttr(&_Py_ID(stderr), std) < 0) {
        Py_DECREF(std);
        goto error;
    }
    Py_DECREF(std);
#endif

    goto done;

error:
#ifdef WII_BUILD
    /* Wii: fall back to None streams to avoid hard failure. */
    PyErr_Clear();
    Py_INCREF(Py_None);
    PySys_SetObject("__stdin__", Py_None);
    _PySys_SetAttr(&_Py_ID(stdin), Py_None);
    Py_INCREF(Py_None);
    PySys_SetObject("__stdout__", Py_None);
    _PySys_SetAttr(&_Py_ID(stdout), Py_None);
    Py_INCREF(Py_None);
    PySys_SetObject("__stderr__", Py_None);
    _PySys_SetAttr(&_Py_ID(stderr), Py_None);
    res = _PyStatus_OK();
#else
    res = _PyStatus_ERR("can't initialize sys standard streams");
#endif

done:
    Py_XDECREF(iomod);
    return res;
}


#ifdef __ANDROID__
#include <android/log.h>

static PyObject *
android_log_write_impl(PyObject *self, PyObject *args)
{
    int prio = 0;
    const char *tag = NULL;
    const char *text = NULL;
    if (!PyArg_ParseTuple(args, "isy", &prio, &tag, &text)) {
        return NULL;
    }

    // Despite its name, this function is part of the public API
    // (https://developer.android.com/ndk/reference/group/logging).
    __android_log_write(prio, tag, text);
    Py_RETURN_NONE;
}


static PyMethodDef android_log_write_method = {
    "android_log_write", android_log_write_impl, METH_VARARGS
};


static PyStatus
init_android_streams(PyThreadState *tstate)
{
    PyStatus status = _PyStatus_OK();
    PyObject *_android_support = NULL;
    PyObject *android_log_write = NULL;
    PyObject *result = NULL;

    _android_support = PyImport_ImportModule("_android_support");
    if (_android_support == NULL) {
        goto error;
    }

    android_log_write = PyCFunction_New(&android_log_write_method, NULL);
    if (android_log_write == NULL) {
        goto error;
    }

    // These log priorities match those used by Java's System.out and System.err.
    result = PyObject_CallMethod(
        _android_support, "init_streams", "Oii",
        android_log_write, ANDROID_LOG_INFO, ANDROID_LOG_WARN);
    if (result == NULL) {
        goto error;
    }

    goto done;

error:
    _PyErr_Print(tstate);
    status = _PyStatus_ERR("failed to initialize Android streams");

done:
    Py_XDECREF(result);
    Py_XDECREF(android_log_write);
    Py_XDECREF(_android_support);
    return status;
}

#endif  // __ANDROID__

#if defined(__APPLE__) && HAS_APPLE_SYSTEM_LOG

static PyObject *
apple_log_write_impl(PyObject *self, PyObject *args)
{
    int logtype = 0;
    const char *text = NULL;
    if (!PyArg_ParseTuple(args, "iy", &logtype, &text)) {
        return NULL;
    }

    // Pass the user-provided text through explicit %s formatting
    // to avoid % literals being interpreted as a formatting directive.
    os_log_with_type(OS_LOG_DEFAULT, logtype, "%s", text);
    Py_RETURN_NONE;
}


static PyMethodDef apple_log_write_method = {
    "apple_log_write", apple_log_write_impl, METH_VARARGS
};


static PyStatus
init_apple_streams(PyThreadState *tstate)
{
    PyStatus status = _PyStatus_OK();
    PyObject *_apple_support = NULL;
    PyObject *apple_log_write = NULL;
    PyObject *result = NULL;

    _apple_support = PyImport_ImportModule("_apple_support");
    if (_apple_support == NULL) {
        goto error;
    }

    apple_log_write = PyCFunction_New(&apple_log_write_method, NULL);
    if (apple_log_write == NULL) {
        goto error;
    }

    // Initialize the logging streams, sending stdout -> Default; stderr -> Error
    result = PyObject_CallMethod(
        _apple_support, "init_streams", "Oii",
        apple_log_write, OS_LOG_TYPE_DEFAULT, OS_LOG_TYPE_ERROR);
    if (result == NULL) {
        goto error;
    }
    goto done;

error:
    _PyErr_Print(tstate);
    status = _PyStatus_ERR("failed to initialize Apple log streams");

done:
    Py_XDECREF(result);
    Py_XDECREF(apple_log_write);
    Py_XDECREF(_apple_support);
    return status;
}

#endif  // __APPLE__ && HAS_APPLE_SYSTEM_LOG


static void
_Py_FatalError_DumpTracebacks(int fd, PyInterpreterState *interp,
                              PyThreadState *tstate)
{
    PUTS(fd, "\n");

    /* display the current Python stack */
#ifndef Py_GIL_DISABLED
    _Py_DumpTracebackThreads(fd, interp, tstate);
#else
    _Py_DumpTraceback(fd, tstate);
#endif
}

/* Print the current exception (if an exception is set) with its traceback,
   or display the current Python stack.

   Don't call PyErr_PrintEx() and the except hook, because Py_FatalError() is
   called on catastrophic cases.

   Return 1 if the traceback was displayed, 0 otherwise. */

static int
_Py_FatalError_PrintExc(PyThreadState *tstate)
{
    PyObject *exc = _PyErr_GetRaisedException(tstate);
    if (exc == NULL) {
        /* No current exception */
        return 0;
    }

    PyObject *ferr;
    if (PySys_GetOptionalAttr(&_Py_ID(stderr), &ferr) < 0) {
        _PyErr_Clear(tstate);
    }
    if (ferr == NULL || ferr == Py_None) {
        /* sys.stderr is not set yet or set to None,
           no need to try to display the exception */
        Py_XDECREF(ferr);
        Py_DECREF(exc);
        return 0;
    }

    PyErr_DisplayException(exc);

    PyObject *tb = PyException_GetTraceback(exc);
    int has_tb = (tb != NULL) && (tb != Py_None);
    Py_XDECREF(tb);
    Py_DECREF(exc);

    /* sys.stderr may be buffered: call sys.stderr.flush() */
    if (_PyFile_Flush(ferr) < 0) {
        _PyErr_Clear(tstate);
    }
    Py_DECREF(ferr);

    return has_tb;
}

/* Print fatal error message and abort */

#ifdef MS_WINDOWS
static void
fatal_output_debug(const char *msg)
{
    /* buffer of 256 bytes allocated on the stack */
    WCHAR buffer[256 / sizeof(WCHAR)];
    size_t buflen = Py_ARRAY_LENGTH(buffer) - 1;
    size_t msglen;

    OutputDebugStringW(L"Fatal Python error: ");

    msglen = strlen(msg);
    while (msglen) {
        size_t i;

        if (buflen > msglen) {
            buflen = msglen;
        }

        /* Convert the message to wchar_t. This uses a simple one-to-one
           conversion, assuming that the this error message actually uses
           ASCII only. If this ceases to be true, we will have to convert. */
        for (i=0; i < buflen; ++i) {
            buffer[i] = msg[i];
        }
        buffer[i] = L'\0';
        OutputDebugStringW(buffer);

        msg += buflen;
        msglen -= buflen;
    }
    OutputDebugStringW(L"\n");
}
#endif


static void
fatal_error_dump_runtime(int fd, _PyRuntimeState *runtime)
{
    PUTS(fd, "Python runtime state: ");
    PyThreadState *finalizing = _PyRuntimeState_GetFinalizing(runtime);
    if (finalizing) {
        PUTS(fd, "finalizing (tstate=0x");
        _Py_DumpHexadecimal(fd, (uintptr_t)finalizing, sizeof(finalizing) * 2);
        PUTS(fd, ")");
    }
    else if (runtime->initialized) {
        PUTS(fd, "initialized");
    }
    else if (runtime->core_initialized) {
        PUTS(fd, "core initialized");
    }
    else if (runtime->preinitialized) {
        PUTS(fd, "preinitialized");
    }
    else if (runtime->preinitializing) {
        PUTS(fd, "preinitializing");
    }
    else {
        PUTS(fd, "unknown");
    }
    PUTS(fd, "\n");
}


static inline void _Py_NO_RETURN
fatal_error_exit(int status)
{
    TP("22.1");
    if (status < 0) {
#if defined(MS_WINDOWS) && defined(Py_DEBUG)
        DebugBreak();
#endif
        TP("22.2");
        abort();
        TP("22.3");
    }
    else {
        TP("22.4");
        exit(status);
        TP("22.5");
    }
    TP("22.6");
}

static inline int
acquire_dict_lock_for_dump(PyObject *obj)
{
#ifdef Py_GIL_DISABLED
    PyMutex *mutex = &obj->ob_mutex;
    if (_PyMutex_LockTimed(mutex, 0, 0) == PY_LOCK_ACQUIRED) {
        return 1;
    }
    return 0;
#else
    return 1;
#endif
}

static inline void
release_dict_lock_for_dump(PyObject *obj)
{
#ifdef Py_GIL_DISABLED
    PyMutex *mutex = &obj->ob_mutex;
    // We can not call PyMutex_Unlock because it's not async-signal-safe.
    // So not to wake up other threads, we just use a simple atomic store in here.
    _Py_atomic_store_uint8(&mutex->_bits, _Py_UNLOCKED);
#endif
}

// Dump the list of extension modules of sys.modules, excluding stdlib modules
// (sys.stdlib_module_names), into fd file descriptor.
//
// This function is called by a signal handler in faulthandler: avoid memory
// allocations and keep the implementation simple. For example, the list is not
// sorted on purpose.
void
_Py_DumpExtensionModules(int fd, PyInterpreterState *interp)
{
    if (interp == NULL) {
        return;
    }
    PyObject *modules = _PyImport_GetModules(interp);
    if (modules == NULL || !PyDict_Check(modules)) {
        return;
    }

    Py_ssize_t pos;
    PyObject *key, *value;

    // Avoid PyDict_GetItemString() which calls PyUnicode_FromString(),
    // memory cannot be allocated on the heap in a signal handler.
    // Iterate on the dict instead.
    PyObject *stdlib_module_names = NULL;
    if (interp->sysdict != NULL) {
        pos = 0;
        if (!acquire_dict_lock_for_dump(interp->sysdict)) {
            // If we cannot acquire the lock, just don't dump the list of extension modules.
            return;
        }
        while (_PyDict_Next(interp->sysdict, &pos, &key, &value, NULL)) {
            if (PyUnicode_Check(key)
               && PyUnicode_CompareWithASCIIString(key, "stdlib_module_names") == 0) {
                stdlib_module_names = value;
                break;
            }
        }
        release_dict_lock_for_dump(interp->sysdict);
    }
    // If we failed to get sys.stdlib_module_names or it's not a frozenset,
    // don't exclude stdlib modules.
    if (stdlib_module_names != NULL && !PyFrozenSet_Check(stdlib_module_names)) {
        stdlib_module_names = NULL;
    }

    // List extensions
    int header = 1;
    Py_ssize_t count = 0;
    pos = 0;
    if (!acquire_dict_lock_for_dump(modules)) {
        // If we cannot acquire the lock, just don't dump the list of extension modules.
        return;
    }
    while (_PyDict_Next(modules, &pos, &key, &value, NULL)) {
        if (!PyUnicode_Check(key)) {
            continue;
        }
        if (!_PyModule_IsExtension(value)) {
            continue;
        }
        // Use the module name from the sys.modules key,
        // don't attempt to get the module object name.
        if (stdlib_module_names != NULL) {
            int is_stdlib_ext = 0;

            Py_ssize_t i = 0;
            PyObject *item;
            Py_hash_t hash;
            // if stdlib_module_names is not NULL, it is always a frozenset.
            while (_PySet_NextEntry(stdlib_module_names, &i, &item, &hash)) {
                if (!PyUnicode_Check(item)) {
                    continue;
                }
                Py_ssize_t len = PyUnicode_GET_LENGTH(item);
                if (PyUnicode_Tailmatch(key, item, 0, len, -1) == 1) {
                    Py_ssize_t key_len = PyUnicode_GET_LENGTH(key);
                    if (key_len == len) {
                        is_stdlib_ext = 1;
                        break;
                    }
                    assert(key_len > len);

                    // Ignore sub-modules of stdlib packages. For example,
                    // ignore "math.integer" if key starts with "math.".
                    Py_UCS4 ch = PyUnicode_ReadChar(key, len);
                    if (ch == '.') {
                        is_stdlib_ext = 1;
                        break;
                    }
                }
            }
            if (is_stdlib_ext) {
                // Ignore stdlib extension
                continue;
            }
        }

        if (header) {
            PUTS(fd, "\nExtension modules: ");
            header = 0;
        }
        else {
            PUTS(fd, ", ");
        }

        _Py_DumpASCII(fd, key);
        count++;
    }
    release_dict_lock_for_dump(modules);

    if (count) {
        PUTS(fd, " (total: ");
        _Py_DumpDecimal(fd, count);
        PUTS(fd, ")");
        PUTS(fd, "\n");
    }
}


static void _Py_NO_RETURN
fatal_error(int fd, int header, const char *prefix, const char *msg,
            int status)
{
    static int reentrant = 0;
    TP("21.1");
    if (reentrant) {
        /* Py_FatalError() caused a second fatal error.
           Example: flush_std_files() raises a recursion error. */
        fatal_error_exit(status);
        TP("21.2");
    }
    reentrant = 1;
    TP("21.3");
    if (header) {
        TP("21.4");
        PUTS(fd, "Fatal Python error: ");
        if (prefix) {
            TP(prefix);
            PUTS(fd, prefix);
            PUTS(fd, ": ");
        }
        if (msg) {
            TP(msg);
            PUTS(fd, msg);
        }
        else {
            TP("<message not set>");
            PUTS(fd, "<message not set>");
        }
        PUTS(fd, "\n");
    }
    TP("21.5");

    _PyRuntimeState *runtime = &_PyRuntime;
    fatal_error_dump_runtime(fd, runtime);

    /* Check if the current thread has a Python thread state
       and holds the GIL.

       tss_tstate is NULL if Py_FatalError() is called from a C thread which
       has no Python thread state.

       tss_tstate != tstate if the current Python thread does not hold the GIL.
       */
    TP("21.6");
    PyThreadState *tstate = _PyThreadState_GET();
    PyInterpreterState *interp = NULL;
    PyThreadState *tss_tstate = PyGILState_GetThisThreadState();
    if (tstate != NULL) {
        interp = tstate->interp;
    }
    else if (tss_tstate != NULL) {
        interp = tss_tstate->interp;
    }
    int has_tstate_and_gil = (tss_tstate != NULL && tss_tstate == tstate);

    if (has_tstate_and_gil) {
        /* If an exception is set, print the exception with its traceback */
        if (!_Py_FatalError_PrintExc(tss_tstate)) {
            /* No exception is set, or an exception is set without traceback */
            _Py_FatalError_DumpTracebacks(fd, interp, tss_tstate);
        }
    }
    else {
        _Py_FatalError_DumpTracebacks(fd, interp, tss_tstate);
    }
    TP("21.7");

    _Py_DumpExtensionModules(fd, interp);

    /* The main purpose of faulthandler is to display the traceback.
       This function already did its best to display a traceback.
       Disable faulthandler to prevent writing a second traceback
       on abort(). */
    _PyFaulthandler_Fini();

    /* Check if the current Python thread hold the GIL */
    if (has_tstate_and_gil) {
        /* Flush sys.stdout and sys.stderr */
        flush_std_files();
    }
    TP("21.8");

#ifdef MS_WINDOWS
    TP("21.8.1");
    fatal_output_debug(msg);
    TP("21.8.2");
#endif /* MS_WINDOWS */

    TP("21.8.3");
    fatal_error_exit(status);
    TP("21.9");
}


#undef Py_FatalError

void _Py_NO_RETURN
Py_FatalError(const char *msg)
{
    fatal_error(fileno(stderr), 1, NULL, msg, -1);
}


void _Py_NO_RETURN
_Py_FatalErrorFunc(const char *func, const char *msg)
{
    TP("errorfunc");
    fatal_error(fileno(stderr), 1, func, msg, -1);
}


void _Py_NO_RETURN
_Py_FatalErrorFormat(const char *func, const char *format, ...)
{
    static int reentrant = 0;
    if (reentrant) {
        /* _Py_FatalErrorFormat() caused a second fatal error */
        fatal_error_exit(-1);
    }
    reentrant = 1;

    FILE *stream = stderr;
    const int fd = fileno(stream);
    if (func) {
        TP(func);
    }
    if (format) {
        TP(format);
    }
    PUTS(fd, "Fatal Python error: ");
    if (func) {
        PUTS(fd, func);
        PUTS(fd, ": ");
    }

    va_list vargs;
    va_start(vargs, format);
    vfprintf(stream, format, vargs);
    va_end(vargs);

    fputs("\n", stream);
    fflush(stream);

    fatal_error(fd, 0, NULL, NULL, -1);
}


void _Py_NO_RETURN
_Py_FatalRefcountErrorFunc(const char *func, const char *msg)
{
    _Py_FatalErrorFormat(func,
                         "%s: bug likely caused by a refcount error "
                         "in a C extension",
                         msg);
}


void _Py_NO_RETURN
Py_ExitStatusException(PyStatus status)
{
    if (_PyStatus_IS_EXIT(status)) {
        exit(status.exitcode);
    }
    else if (_PyStatus_IS_ERROR(status)) {
        fatal_error(fileno(stderr), 1, status.func, status.err_msg, 1);
    }
    else {
        Py_FatalError("Py_ExitStatusException() must not be called on success");
    }
}


static void
handle_thread_shutdown_exception(PyThreadState *tstate)
{
    assert(tstate != NULL);
    assert(_PyErr_Occurred(tstate));
    PyInterpreterState *interp = tstate->interp;
    assert(interp->threads.head != NULL);
    _PyEval_StopTheWorld(interp);

    // We don't have to worry about locking this because the
    // world is stopped.
    _Py_FOR_EACH_TSTATE_UNLOCKED(interp, tstate) {
        if (tstate->_whence == _PyThreadState_WHENCE_THREADING) {
            tstate->_whence = _PyThreadState_WHENCE_THREADING_DAEMON;
        }
    }

    _PyEval_StartTheWorld(interp);
    PyErr_FormatUnraisable("Exception ignored on threading shutdown");
}

/* Wait until threading._shutdown completes, provided
   the threading module was imported in the first place.
   The shutdown routine will wait until all non-daemon
   "threading" threads have completed. */
static void
wait_for_thread_shutdown(PyThreadState *tstate)
{
    PyObject *result;
    PyObject *threading = PyImport_GetModule(&_Py_ID(threading));
    if (threading == NULL) {
        if (_PyErr_Occurred(tstate)) {
            handle_thread_shutdown_exception(tstate);
        }
        /* else: threading not imported */
        return;
    }
    result = PyObject_CallMethodNoArgs(threading, &_Py_ID(_shutdown));
    if (result == NULL) {
        handle_thread_shutdown_exception(tstate);
    }
    else {
        Py_DECREF(result);
    }
    Py_DECREF(threading);
}

int Py_AtExit(void (*func)(void))
{
    struct _atexit_runtime_state *state = &_PyRuntime.atexit;
    PyMutex_Lock(&state->mutex);
    if (state->ncallbacks >= NEXITFUNCS) {
        PyMutex_Unlock(&state->mutex);
        return -1;
    }
    state->callbacks[state->ncallbacks++] = func;
    PyMutex_Unlock(&state->mutex);
    return 0;
}

static void
call_ll_exitfuncs(_PyRuntimeState *runtime)
{
    atexit_callbackfunc exitfunc;
    struct _atexit_runtime_state *state = &runtime->atexit;

    PyMutex_Lock(&state->mutex);
    while (state->ncallbacks > 0) {
        /* pop last function from the list */
        state->ncallbacks--;
        exitfunc = state->callbacks[state->ncallbacks];
        state->callbacks[state->ncallbacks] = NULL;

        PyMutex_Unlock(&state->mutex);
        exitfunc();
        PyMutex_Lock(&state->mutex);
    }
    PyMutex_Unlock(&state->mutex);

    fflush(stdout);
    fflush(stderr);
}

void _Py_NO_RETURN
Py_Exit(int sts)
{
    PyThreadState *tstate = _PyThreadState_GET();
    if (tstate != NULL && _PyThreadState_IsRunningMain(tstate)) {
        _PyInterpreterState_SetNotRunningMain(tstate->interp);
    }
    if (_Py_Finalize(&_PyRuntime) < 0) {
        sts = 120;
    }

    exit(sts);
}


/*
 * The file descriptor fd is considered ``interactive'' if either
 *   a) isatty(fd) is TRUE, or
 *   b) the -i flag was given, and the filename associated with
 *      the descriptor is NULL or "<stdin>" or "???".
 */
int
Py_FdIsInteractive(FILE *fp, const char *filename)
{
    if (isatty(fileno(fp))) {
        return 1;
    }
    if (!_Py_GetConfig()->interactive) {
        return 0;
    }
    return ((filename == NULL)
            || (strcmp(filename, "<stdin>") == 0)
            || (strcmp(filename, "???") == 0));
}


int
_Py_FdIsInteractive(FILE *fp, PyObject *filename)
{
    if (isatty(fileno(fp))) {
        return 1;
    }
    if (!_Py_GetConfig()->interactive) {
        return 0;
    }
    return ((filename == NULL)
            || (PyUnicode_CompareWithASCIIString(filename, "<stdin>") == 0)
            || (PyUnicode_CompareWithASCIIString(filename, "???") == 0));
}


/* Wrappers around sigaction() or signal(). */

PyOS_sighandler_t
PyOS_getsig(int sig)
{
#ifdef HAVE_SIGACTION
    struct sigaction context;
    if (sigaction(sig, NULL, &context) == -1)
        return SIG_ERR;
    return context.sa_handler;
#else
    PyOS_sighandler_t handler;
/* Special signal handling for the secure CRT in Visual Studio 2005 */
#if defined(_MSC_VER) && _MSC_VER >= 1400
    switch (sig) {
    /* Only these signals are valid */
    case SIGINT:
    case SIGILL:
    case SIGFPE:
    case SIGSEGV:
    case SIGTERM:
    case SIGBREAK:
    case SIGABRT:
        break;
    /* Don't call signal() with other values or it will assert */
    default:
        return SIG_ERR;
    }
#endif /* _MSC_VER && _MSC_VER >= 1400 */
    handler = signal(sig, SIG_IGN);
    if (handler != SIG_ERR)
        signal(sig, handler);
    return handler;
#endif
}

/*
 * All of the code in this function must only use async-signal-safe functions,
 * listed at `man 7 signal-safety` or
 * http://www.opengroup.org/onlinepubs/009695399/functions/xsh_chap02_04.html.
 */
PyOS_sighandler_t
PyOS_setsig(int sig, PyOS_sighandler_t handler)
{
#ifdef HAVE_SIGACTION
    /* Some code in Modules/signalmodule.c depends on sigaction() being
     * used here if HAVE_SIGACTION is defined.  Fix that if this code
     * changes to invalidate that assumption.
     */
    struct sigaction context, ocontext;
    context.sa_handler = handler;
    sigemptyset(&context.sa_mask);
    /* Using SA_ONSTACK is friendlier to other C/C++/Golang-VM code that
     * extension module or embedding code may use where tiny thread stacks
     * are used.  https://bugs.python.org/issue43390 */
    context.sa_flags = SA_ONSTACK;
    if (sigaction(sig, &context, &ocontext) == -1)
        return SIG_ERR;
    return ocontext.sa_handler;
#else
    PyOS_sighandler_t oldhandler;
    oldhandler = signal(sig, handler);
#ifdef HAVE_SIGINTERRUPT
    siginterrupt(sig, 1);
#endif
    return oldhandler;
#endif
}
