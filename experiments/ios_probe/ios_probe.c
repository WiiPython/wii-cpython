/* ios_probe.c - what does IOS offer for random numbers?  (safe probe, no ioctl guessing)
 *
 * 1. IOS_Open()/IOS_Close() on a fixed list of harmless /dev/ resources: shows which ones
 *    this IOS has (a negative result is the IOS error code).  Nothing else is sent to them:
 *    unknown ioctls on /dev/es or /dev/fs could change titles or the file system.
 * 2. Statistics of the timebase "random" bytes that os.urandom uses today.
 *
 * Build: ./build.sh   Run:  dolphin-emu-nogui -p headless -e ios_probe.dol  (or on the Wii).
 * Results go to the screen and to SYS_Report (Dolphin log with OSREPORT=True).
 */
#include <gccore.h>
#include <ogc/ipc.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <unistd.h>
#include <wiiuse/wpad.h>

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

static const char *const g_dev[] = {
    "/dev/sha", "/dev/aes", "/dev/hmac", "/dev/net/ssl", "/dev/net/ip/top",
    "/dev/stm/immediate", "/dev/sdio/slot0", "/dev/usb/oh0", "/dev/random", "/dev/urandom",
    "/dev/crypto", "/dev/rng",
};

static void probe_devices(void)
{
    unsigned i;
    out("--- IOS_Open on harmless /dev entries (nothing is sent) ---");
    for (i = 0; i < sizeof g_dev / sizeof g_dev[0]; i++) {
        s32 fd = IOS_Open(g_dev[i], 0);
        out("%-22s -> %d%s", g_dev[i], (int)fd, fd >= 0 ? "  (exists)" : "");
        if (fd >= 0) IOS_Close(fd);
    }
}

/* Byte statistics of timebase samples: one byte per call, with a tiny varying delay. */
static void timebase_stats(void)
{
    enum { N = 16384 };
    static u32 cnt[256];
    u32 i, prev = 0, same = 0, ones = 0, distinct = 0;
    double chi = 0, expect = (double)N / 256.0;
    for (i = 0; i < N; i++) {
        u32 a = tb_lo(), j;
        for (j = 0; j < (a & 7u); j++) __asm__ volatile("nop");
        u8 b = (u8)(a ^ (a >> 8) ^ tb_lo());
        cnt[b]++;
        if (i && b == prev) same++;
        prev = b;
        ones += (u32)__builtin_popcount(b);
    }
    for (i = 0; i < 256; i++) {
        double d = (double)cnt[i] - expect;
        chi += d * d / expect;
        if (cnt[i]) distinct++;
    }
    out("--- timebase byte statistics (%d samples) ---", N);
    out("distinct byte values: %u of 256", (unsigned)distinct);
    out("chi-square: %.1f (ideal random: 255 +- 23)", chi);
    out("ones: %.2f%% (ideal 50%%)", 100.0 * ones / (8.0 * N));
    out("equal neighbours: %.2f%% (ideal 0.39%%)", 100.0 * same / (N - 1));
}

int main(void)
{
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

    out("ios_probe: IOS version %d", (int)IOS_GetVersion());
    probe_devices();
    timebase_stats();
    out("RESULT done");
    out("(press HOME to exit)");
    for (;;) {
        WPAD_ScanPads();
        if (WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME) break;
        VIDEO_WaitVSync();
    }
    return 0;
}
