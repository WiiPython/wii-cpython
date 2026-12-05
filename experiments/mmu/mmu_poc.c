/* mmu_poc.c - proof of concept: per-"process" address spaces and copy-on-write
 * on the Wii's PowerPC 750CL MMU (hashed page table), under libogc.
 *
 * libogc maps all RAM with BAT registers (identity).  Segment 1 (EA 0x10000000)
 * has no BAT, so it is translated through the page table that we build here.
 *   Test A: map a page, read/write through it.
 *   Test B: two segment-register values (VSIDs) map the SAME effective address to
 *           DIFFERENT physical pages  ->  two independent address spaces.
 *   Test C: "fork" by copying the page; Test D: copy-on-write via protection faults.
 *
 * Dolphin does not enforce page protection (even PP=00 / key 1 "no access" pages can
 * be read and written), so Test C copies the page at fork time (works everywhere)
 * and the copy-on-write Test D is skipped there; it is only meaningful on real
 * hardware.
 * Written from the PowerPC 750CL manual only (no code copied from Linux/NPLL).
 * Build:  see experiments/mmu/build.sh
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <malloc.h>
#include <gccore.h>
#include <stdarg.h>
#include <ogc/lwp_watchdog.h>      /* gettime, ticks_to_secs */
#include <tuxedo/ppc/exception.h>

/* Every message goes to the screen (libogc console = stdout) AND to the debug log
 * (Dolphin's OSREPORT).  All printf() calls below use it. */
static void say(const char *fmt, ...)
{
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    fputs(buf, stdout);
    fflush(stdout);
    SYS_Report("%s", buf);
}
#define printf say

#define EA          0x10000000u          /* segment 1, no BAT covers it        */
#define HTAB_SIZE   0x10000u             /* 64 KB = 1024 PTEGs (minimum)       */
#define PHYS(p)     ((uint32_t)(p) & 0x3fffffffu)

static uint8_t *htab;

static inline void sync_(void)  { __asm__ volatile("sync" ::: "memory"); }
static inline void isync_(void) { __asm__ volatile("isync" ::: "memory"); }
static inline void tlbie_(uint32_t ea) { __asm__ volatile("tlbie %0" :: "r"(ea) : "memory"); }
static inline uint32_t mfsr1(void) { uint32_t v; __asm__ volatile("mfsr %0,1" : "=r"(v)); return v; }
static inline void mtsr1(uint32_t v) { __asm__ volatile("mtsr 1,%0" :: "r"(v) : "memory"); isync_(); }
#define MFSPR(n, out) __asm__ volatile("mfspr %0," #n : "=r"(out))

static void flush(void *p, int n) { DCFlushRange(p, n); }

/* --- hashed page table ------------------------------------------------------ */
static uint32_t *pteg_of(uint32_t vsid, uint32_t ea)
{
    uint32_t hash = (vsid & 0x7ffffu) ^ ((ea >> 12) & 0xffffu);
    return (uint32_t *)(htab + (hash & 0x3ffu) * 64);
}

static uint32_t pte_w0(uint32_t vsid, uint32_t ea)
{
    return 0x80000000u | (vsid << 7) | ((ea >> 22) & 0x3f);   /* V, VSID, H=0, API */
}

/* pp: 2 = read/write, 3 = read only (supervisor key 0) */
static void pte_set(uint32_t vsid, uint32_t ea, uint32_t phys, int pp)
{
    uint32_t *g = pteg_of(vsid, ea);
    uint32_t w0 = pte_w0(vsid, ea);
    int i, slot = -1;
    for (i = 0; i < 8; i++) {
        if (g[i * 2] == w0) { slot = i; break; }
        if (slot < 0 && !(g[i * 2] & 0x80000000u)) slot = i;
    }
    if (slot < 0) { printf("PTEG full\n"); return; }
    g[slot * 2] = 0;                 /* invalidate first                          */
    sync_();
    tlbie_(ea); sync_();
    g[slot * 2 + 1] = (phys & ~0xfffu) | (1u << 8) | (1u << 7) | (uint32_t)pp; /* R,C */
    sync_();
    g[slot * 2] = w0;
    flush(g, 64);
    sync_(); isync_();
}

/* --- frames with a reference count ---------------------------------------- */
typedef struct { uint8_t *page; int refs; } frame_t;
static frame_t frames[8];
static int nframes;

static frame_t *new_frame(void)
{
    frame_t *f = &frames[nframes++];
    f->page = memalign(4096, 4096);
    memset(f->page, 0, 4096);
    flush(f->page, 4096);
    f->refs = 1;
    return f;
}

/* "address space" = VSID + the frame it maps at EA */
typedef struct { uint32_t vsid; frame_t *frame; int ro; } space_t;
static space_t spaces[4];

static volatile int cow_faults, other_faults;

static void space_activate(space_t *s) { mtsr1(s->vsid | (1u << 30)); }   /* Ks = 1: supervisor uses key 1 */

static void space_map(space_t *s, frame_t *f, int ro)
{
    s->frame = f; s->ro = ro;
    pte_set(s->vsid, EA, PHYS(f->page), ro ? 1 : 2);   /* key 1: PP=01 read only, PP=10 read/write */
}

/* --- DSI hook ----------------------------------------------------------------- */
static PPCExcptPanicFn prev_panic;

static void dsi_hook(unsigned exid, PPCContext *ctx)
{
    uint32_t dar, dsisr;
    MFSPR(19, dar); MFSPR(18, dsisr);
    if (exid == PPC_EXCPT_DSI && (dsisr & 0x08000000u) && (dar & 0xfffff000u) == EA) {
        uint32_t vsid = mfsr1() & 0xffffffu;
        space_t *s = NULL;
        int i;
        for (i = 0; i < 4; i++) if (spaces[i].vsid == vsid) s = &spaces[i];
        if (s && s->ro && s->frame) {
            frame_t *old = s->frame;
            cow_faults++;
            if (old->refs > 1) {                 /* shared: copy the page         */
                frame_t *nf = new_frame();
                memcpy(nf->page, old->page, 4096);
                flush(nf->page, 4096);
                old->refs--;
                space_map(s, nf, 0);
            } else {                             /* last owner: just make it RW   */
                space_map(s, old, 0);
            }
            return;                              /* libogc restores ctx and rfi's: retry the store */
        }
    }
    other_faults++;
    prev_panic(exid, ctx);
}

static volatile uint32_t *const P = (volatile uint32_t *)EA;
static int fails, checks;
/* Only failures are printed, so everything fits on the 640x480 screen; the
 * totals are shown at the end. */
#define CHECK(c, msg) do { int ok_ = (c); checks++; if (!ok_) { printf("  FAIL: %s\n", msg); fails++; } } while (0)

int main(void)
{
    uint32_t sdr1, sr1_orig, v, i;
    space_t *A = &spaces[0], *B = &spaces[1], *C = &spaces[2];
    frame_t *fa, *fb;

    /* console on the screen (real hardware) and printf -> Dolphin log */
    VIDEO_Init();
    {
        GXRModeObj *rmode = VIDEO_GetPreferredMode(NULL);
        void *xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
        /* same order as libogc's console template */
        VIDEO_Configure(rmode);
        VIDEO_ClearFrameBuffer(rmode, xfb, COLOR_BLACK);
        CON_Init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
        VIDEO_SetNextFramebuffer(xfb);
        VIDEO_SetBlack(false);
        VIDEO_Flush();
        VIDEO_WaitVSync();
        if (rmode->viTVMode & VI_NON_INTERLACE)
            VIDEO_WaitVSync();
    }
    printf("\n=== MMU proof of concept ===\n");
    MFSPR(25, sdr1);
    sr1_orig = mfsr1();
    printf("SDR1 at start: %08lx, SR1 at start: %08lx\n", (unsigned long)sdr1, (unsigned long)sr1_orig);

    htab = memalign(HTAB_SIZE, HTAB_SIZE);
    memset(htab, 0, HTAB_SIZE);
    flush(htab, HTAB_SIZE);
    v = PHYS(htab) & 0xffff0000u;                    /* HTABORG, HTABMASK = 0 (64 KB) */
    __asm__ volatile("mtspr 25,%0" :: "r"(v));
    sync_(); isync_();
    for (i = 0; i < 64; i++) tlbie_(i << 12);
    sync_(); isync_();
    MFSPR(25, v);
    printf("SDR1 now: %08lx (HTAB at %p)\n", (unsigned long)v, htab);

    prev_panic = PPCExcptCurPanicFn;
    PPCExcptCurPanicFn = dsi_hook;

    A->vsid = 0x100; B->vsid = 0x200; C->vsid = 0x300;

    printf("Test A: map one page and use it\n");
    fa = new_frame();
    space_map(A, fa, 0);
    space_activate(A);
    *P = 0xAAAA0001u;
    CHECK(*P == 0xAAAA0001u, "read back through the page table");
    CHECK(*(volatile uint32_t *)fa->page == 0xAAAA0001u, "data landed in the physical frame");

    printf("Test B: same effective address, two address spaces\n");
    fb = new_frame();
    space_map(B, fb, 0);
    space_activate(B);
    CHECK(*P == 0, "space B starts empty");
    *P = 0xBBBB0002u;
    space_activate(A);
    CHECK(*P == 0xAAAA0001u, "space A still has its own value");
    space_activate(B);
    CHECK(*P == 0xBBBB0002u, "space B has its own value");

    /* Test C: fork by copying the pages.  Needs no page protection, so it works in
     * Dolphin too (Dolphin does not enforce protection, see Test D). */
    printf("Test C: fork by copying the page (portable)\n");
    space_activate(A);
    *P = 0x11110000u;                                /* parent state before fork      */
    {
        frame_t *fc = new_frame();
        memcpy(fc->page, fa->page, 4096);            /* the "fork": copy parent memory */
        flush(fc->page, 4096);
        space_map(C, fc, 0);                         /* child: own frame, same address */
    }
    space_activate(C);
    CHECK(*P == 0x11110000u, "child sees the parent's data after fork");
    *P = 0x22220000u;                                /* child writes                  */
    CHECK(*P == 0x22220000u, "child sees its own write");
    space_activate(A);
    CHECK(*P == 0x11110000u, "parent is unaffected by the child's write");
    *P = 0x33330000u;                                /* parent writes                 */
    space_activate(C);
    CHECK(*P == 0x22220000u, "child is unaffected by the parent's write");
    space_activate(A);
    CHECK(*P == 0x33330000u, "parent keeps its own value");

    /* Test D: copy-on-write.  Only meaningful where page protection is enforced
     * (real hardware).  First probe: write to a read-only page. */
    printf("Test D: copy-on-write (needs enforced page protection)\n");
    {
        space_t *D = &spaces[3];
        frame_t *fp = new_frame();
        D->vsid = 0x400;
        space_map(D, fp, 1);                         /* read only                     */
        space_activate(D);
        cow_faults = 0;
        *P = 0x5A5A5A5Au;
        if (cow_faults == 0) {
            printf("  [skip] page protection is not enforced here (Dolphin?)\n");
        } else {
            space_activate(A);
            *P = 0x11110000u;                        /* parent state before fork      */
            fa->refs = 2;                            /* parent + child share the frame */
            space_map(A, fa, 1);                     /* parent: read only now         */
            space_map(D, fa, 1);                     /* child:  same frame, read only */
            space_activate(D);
            CHECK(*P == 0x11110000u, "child sees the parent's data after fork");
            cow_faults = 0;
            *P = 0x22220000u;                        /* child writes -> COW fault     */
            CHECK(cow_faults == 1, "child's write raised exactly one COW fault");
            CHECK(*P == 0x22220000u, "child sees its own write");
            space_activate(A);
            CHECK(*P == 0x11110000u, "parent is unaffected by the child's write");
            *P = 0x33330000u;                        /* parent write: last owner      */
            CHECK(cow_faults == 2, "parent's write raised the second fault");
            space_activate(D);
            CHECK(*P == 0x22220000u, "child unaffected after the parent wrote");
        }
    }
    CHECK(other_faults == 0, "no unexpected faults");

    printf("\n%s: %d of %d checks ok, %d COW fault(s)\n",
           fails ? "RESULT: FAIL" : "RESULT: PASS", checks - fails, checks, (int)cow_faults);
    fflush(stdout);

    /* put the MMU state back as libogc had it, then leave the result on screen for
     * 15 seconds and return to the loader */
    PPCExcptCurPanicFn = prev_panic;
    mtsr1(sr1_orig);
    __asm__ volatile("mtspr 25,%0" :: "r"(sdr1));
    sync_(); isync_();
    for (i = 0; i < 64; i++) tlbie_(i << 12);
    sync_(); isync_();
    printf("Returning in 15 seconds...\n");
    {
        u64 t0 = gettime();
        while (ticks_to_secs(gettime() - t0) < 15)   /* wall clock, 50 or 60 Hz alike */
            VIDEO_WaitVSync();
    }
    return fails != 0;
}
