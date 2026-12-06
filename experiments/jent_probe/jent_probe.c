/* jent_probe.c - does jitterentropy (CPU timing jitter RNG) work on the Wii?
 *
 *  1. raw timer: how coarse is the PPC timebase, how much do short loops vary?
 *  2. jent_entropy_init(): the library's own verdict about the timer (error codes
 *     ENOTIME, ECOARSETIME, EMINVARVAR, ESTUCK, EHEALTH ...)
 *  3. 16384 bytes from jent_read_entropy() with the same statistics as ios_probe
 *     (chi-square ideal 255 +- 23, ones 50 %, equal neighbours 0.39 %).
 *
 * Build: ./build.sh (downloads the library on the first run).  Results go to the screen and
 * SYS_Report.  Use on a real Wii: Dolphin's timing is not the console's.
 */
#include <gccore.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <unistd.h>
#include <wiiuse/wpad.h>
#include <ogc/lwp_watchdog.h>

#include "jitterentropy.h"

static void *g_xfb;
static GXRModeObj *g_rmode;

static void out(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    printf("%s\n", buf);
    SYS_Report("%s\n", buf);
}

static inline u32 tb_lo(void)
{
    u32 v;
    __asm__ volatile("mftb %0" : "=r"(v));
    return v;
}

static const char *jent_err(int rc)
{
    switch (rc) {
    case 0: return "ok";
    case ENOTIME: return "ENOTIME (no timer)";
    case ECOARSETIME: return "ECOARSETIME (timer too coarse)";
    case ENOMONOTONIC: return "ENOMONOTONIC";
    case EMINVARVAR: return "EMINVARVAR (variations too small)";
    case ESTUCK: return "ESTUCK (too many stuck values)";
    case EHEALTH: return "EHEALTH";
    case ERCT: return "ERCT";
    default: return "other error";
    }
}

static void timer_stats(void)
{
    enum { N = 4096 };
    static u32 hist[64];
    u32 i, mn = 0xffffffffu, mx = 0, prev, d;
    u64 sum = 0;
    volatile u32 sink = 0;
    prev = tb_lo();
    for (i = 0; i < N; i++) {
        u32 j, t;
        for (j = 0; j < 16; j++) sink += j;      /* a short, fixed piece of work */
        t = tb_lo();
        d = t - prev;
        prev = t;
        if (d < mn) mn = d;
        if (d > mx) mx = d;
        sum += d;
        hist[d < 63 ? d : 63]++;
    }
    out("--- timebase: %d short loops ---", N);
    out("ticks per loop: min %u max %u mean %.2f", (unsigned)mn, (unsigned)mx, (double)sum / N);
    out("tick frequency: %u Hz (CPU ticks per timebase tick ~ %u)",
        (unsigned)TB_TIMER_CLOCK * 1000u, (unsigned)(729u * 1000u * 1000u / (TB_TIMER_CLOCK * 1000u)));
    {
        u32 shown = 0;
        for (i = 0; i < 64 && shown < 6; i++)
            if (hist[i]) { out("  delta %2u%s: %u", (unsigned)i, i == 63 ? "+" : "", (unsigned)hist[i]); shown++; }
    }
}

static void byte_stats(const unsigned char *b, unsigned n)
{
    static u32 cnt[256];
    u32 i, same = 0, ones = 0, distinct = 0;
    double chi = 0, expect = (double)n / 256.0;
    memset(cnt, 0, sizeof cnt);
    for (i = 0; i < n; i++) {
        cnt[b[i]]++;
        if (i && b[i] == b[i - 1]) same++;
        ones += (u32)__builtin_popcount(b[i]);
    }
    for (i = 0; i < 256; i++) {
        double d = (double)cnt[i] - expect;
        chi += d * d / expect;
        if (cnt[i]) distinct++;
    }
    out("distinct byte values: %u of 256", (unsigned)distinct);
    out("chi-square: %.1f (ideal random: 255 +- 23)", chi);
    out("ones: %.2f%% (ideal 50%%)", 100.0 * ones / (8.0 * n));
    out("equal neighbours: %.2f%% (ideal 0.39%%)", 100.0 * same / (n - 1));
}

int main(void)
{
    enum { NBYTES = 16384, CHUNK = 256 };
    static unsigned char data[NBYTES];
    struct rand_data *ec;
    u64 t0, t1;
    int rc;
    unsigned got = 0;

    VIDEO_Init();
    WPAD_Init();
    g_rmode = VIDEO_GetPreferredMode(NULL);
    g_xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(g_rmode));
    console_init(g_xfb, 20, 20, g_rmode->fbWidth, g_rmode->xfbHeight,
                 g_rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(g_rmode);
    VIDEO_SetNextFramebuffer(g_xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    printf("\n\n");

    out("jent_probe: jitterentropy %u", jent_version());
    timer_stats();

    rc = jent_entropy_init();
    out("jent_entropy_init() = %d  %s", rc, jent_err(rc));
    if (rc == 0) {
        ec = jent_entropy_collector_alloc(0, 0);
        if (!ec) {
            out("jent_entropy_collector_alloc failed");
        } else {
            t0 = gettime();
            while (got < NBYTES) {
                ssize_t r = jent_read_entropy(ec, (char *)data + got, CHUNK);
                if (r < 0) { out("jent_read_entropy error %d after %u bytes", (int)r, got); break; }
                got += (unsigned)r;
                if ((got & 4095u) == 0) out("  ... %u bytes", got);
            }
            t1 = gettime();
            out("--- %u jitterentropy bytes in %.2f s ---", got,
                (double)ticks_to_millisecs(t1 - t0) / 1000.0);
            if (got >= 4096) byte_stats(data, got);
            jent_entropy_collector_free(ec);
        }
    }
    out("RESULT done");
    out("(press HOME to exit)");
    for (;;) {
        WPAD_ScanPads();
        if (WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME) break;
        VIDEO_WaitVSync();
    }
    return 0;
}
