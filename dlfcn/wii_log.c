/* wii_log.c - see wii_log.h */
#include "wii_log.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>

/* The always-on trace log is OFF by default (it opened/closed a file on the card
 * for every line).  Build with -DWII_TRACE_LOG to switch it on again. */
#ifdef WII_TRACE_LOG
#  define TRACE_ON 1
#else
#  define TRACE_ON 0
#endif

static const char *const k_paths[] = { "sd:/python-trace.log", "usb:/python-trace.log" };

static volatile int g_lock = 0;        /* 4-byte CAS is native on PPC        */
static int          g_dev = 0;         /* index into k_paths that worked      */
static int          g_ok = 0;          /* a write has succeeded at least once */
static int          g_failures = 0;    /* consecutive total failures          */

/* Threads have different priorities (child programs run strictly below the
 * interpreter, see dlfcn/wii_spawn.c) and there is no time slicing, so a
 * yield-spin would starve a lower-priority lock holder forever (priority
 * inversion) and freeze the system.  Sleep instead - that lets lower threads
 * run - and give up after ~0.4 s: a dropped log line is better than a hang.
 * Returns 1 if the lock was taken. */
static int lock(void)
{
    int expected, tries;
    for (tries = 0; tries < 800; tries++) {
        expected = 0;
        if (__atomic_compare_exchange_n(&g_lock, &expected, 1, 0,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return 1;
        usleep(500);
    }
    return 0;
}

static void unlock(void)
{
    __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE);
}

/* Append to the card: open, write, close (close is what commits on libfat). */
static void append(const char *data, size_t len)
{
    int i, n;

    if (g_failures > 8)
        return;                         /* no usable card: stay quiet */
    for (n = 0; n < 2; n++) {
        i = (g_dev + n) % 2;
        FILE *f = fopen(k_paths[i], "a");
        if (!f)
            continue;
        fwrite(data, 1, len, f);
        fclose(f);
        g_dev = i;
        g_ok = 1;
        g_failures = 0;
        return;
    }
    g_failures++;
}

void wii_log_reset(void)
{
    static const char *const prev_paths[] = {
        "sd:/python-trace.prev.log", "usb:/python-trace.prev.log"
    };
    int i;

    if (!TRACE_ON || !lock())
        return;
    for (i = 0; i < 2; i++) {
        /* only touch a log that already exists: never create a stray file on a
         * device that is not in use */
        FILE *f = fopen(k_paths[i], "r");
        if (!f)
            continue;
        fclose(f);
        /* keep the previous run as python-trace.prev.log: a restart (e.g. after
         * a hang, or with a stale symbols.map) must not destroy the evidence.
         * FAT rename does not overwrite, so remove the old .prev first. */
        remove(prev_paths[i]);
        if (rename(k_paths[i], prev_paths[i]) != 0) {
            f = fopen(k_paths[i], "w");     /* rename failed: truncate instead */
            if (f)
                fclose(f);
        }
    }
    g_failures = 0;
    unlock();
}

void wii_log_raw(const char *data, size_t len)
{
    if (!TRACE_ON || !data || !len)
        return;
    if (!lock())
        return;                         /* never block forever on logging */
    append(data, len);
    unlock();
}

void wii_log(const char *fmt, ...)
{
    char line[400];
    int n;
    va_list ap;

    if (!TRACE_ON)
        return;
    n = snprintf(line, sizeof(line), "[%8lu T%08lx] ",
                 (unsigned long)ticks_to_millisecs(gettime()),
                 (unsigned long)LWP_GetSelf());
    if (n < 0 || n >= (int)sizeof(line) - 2)
        return;
    va_start(ap, fmt);
    {
        int m = vsnprintf(line + n, sizeof(line) - (size_t)n - 1, fmt, ap);
        if (m < 0)
            m = 0;
        if (m > (int)(sizeof(line) - (size_t)n - 2))
            m = (int)(sizeof(line) - (size_t)n - 2);
        n += m;
    }
    va_end(ap);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        n--;                            /* one line per call, no blank lines */
    line[n++] = '\n';
    if (!lock())
        return;                         /* never block forever on logging */
    append(line, (size_t)n);
    unlock();
}

const char *wii_log_path(void)
{
    return g_ok ? k_paths[g_dev] : "";
}
