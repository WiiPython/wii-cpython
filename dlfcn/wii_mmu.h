/* wii_mmu.h - private address spaces per LWP thread (PowerPC 750CL MMU).
 *
 * libogc identity-maps all RAM with BAT registers.  Segment 1 (effective address
 * 0x10000000..0x1FFFFFFF) has no BAT, so it is translated through a hashed page
 * table that this module owns.  An "address space" is a VSID plus up to
 * WII_MMU_MAX_PAGES private 4 KB frames behind WII_MMU_EA.  A thread that is
 * attached to a space sees THOSE frames at WII_MMU_EA; the scheduler's
 * thread-switch callback reloads segment register 1 on every thread switch.
 * Everything else (code, heap, stacks) stays shared, as before.
 *
 * "fork" of a space = copy of its frames (portable, also works in Dolphin, which
 * does not enforce page protection).  Needs libogc with <tuxedo/thread.h>
 * (KThreadSetSwitchCallback); with libogc2 every call returns -ENOSYS.
 */
#ifndef WII_MMU_H
#define WII_MMU_H

#ifdef __cplusplus
extern "C" {
#endif

#define WII_MMU_EA          0x10000000u
/* Address space per space (costs nothing until touched).  The memory that really backs it is the
 * frame reserve taken from MEM2 (wii_mmu_frames_total()); the heap in wii_pmalloc.c ends where
 * the frames end, so an allocation fails with ENOMEM instead of a page fault with no frame. */
#define WII_MMU_MAX_PAGES   16384       /* 64 MB of address space per space     */
#define WII_MMU_MAX_SPACES  8
#define WII_MMU_PAGE        4096

/* wii_mmu_stat() selectors */
#define WII_MMU_STAT_COW_BREAKS   0     /* write faults resolved by copying a shared page */
#define WII_MMU_STAT_DEMAND       1     /* first-touch faults (zero page allocated)       */
#define WII_MMU_STAT_FRAMES       2     /* frames allocated so far (cumulative)           */
#define WII_MMU_STAT_LIVE         3     /* frames currently referenced by some space      */

/* 1 if the thread-switch hook exists in this libogc, else 0. */
int wii_mmu_available(void);

/* All functions return >= 0 on success, -errno on failure.
 * A page of a space has no frame until it is first touched (zero-fill on demand). */
int wii_mmu_space_new(int pages);            /* -> space id (reads as zero)        */
/* -> id of a copy.  Where the CPU enforces page protection (real hardware) the
 * frames are shared copy-on-write; elsewhere (Dolphin) every present page is copied. */
int wii_mmu_space_fork(int id);
int wii_mmu_space_free(int id);              /* EBUSY while a thread is attached   */
int wii_mmu_space_pages(int id);             /* -> number of pages                 */
int wii_mmu_attach(int id);                  /* calling thread now sees space id   */
int wii_mmu_detach(void);                    /* calling thread back to the default */
int wii_mmu_set_default(int id);             /* space of threads that are not attached; -1 = none */
int wii_mmu_current(void);                /* -> id the caller is attached to, -1 if none */

/* Identity of the calling thread (opaque), and cleanup for a thread that ended
 * while still attached (e.g. a forked child that ran on its private stack and
 * could not detach first).  Call wii_mmu_reap(thread) after it was joined. */
void *wii_mmu_self(void);
/* libogc may reset the scheduler hook when it creates threads; call this right
 * after creating a thread (cheap, idempotent). */
void wii_mmu_refresh(void);
int wii_mmu_reap(void *thread);
/* Suspends and forgets all threads attached to space id, except `except_thr` (may be
 * NULL).  For killing a process: they never run again.  -> number of threads stopped. */
int wii_mmu_suspend_threads(int id, void *except_thr);

/* Copy bytes from/to a space through its physical frames (works from any thread,
 * attached or not).  Returns n on success. */
int wii_mmu_rw(int id, unsigned off, void *buf, unsigned n, int write);

/* 1 if this CPU enforces read-only pages (real hardware), 0 if not (Dolphin),
 * -errno on failure.  Probed once, on first use. */
int wii_mmu_cow_enforced(void);

/* For tests: on = 1 forces copy-on-write sharing even if the CPU does not trap
 * writes (then only wii_mmu_rw() may write to the shared pages); on = 0 probes again. */
void wii_mmu_cow_force(int on);

/* Create a space of `pages` pages, store `image` (image_size bytes) at its start
 * (the initial contents of the private .data), and attach the calling thread.
 * -> space id. */
int wii_mmu_boot(const void *image, unsigned image_size, int pages);

/* Refill the frame reserve used by the page-fault handler (which must not call
 * malloc).  Called by every space operation; call it from allocators too. */
void wii_mmu_maint(void);

/* Number of frames in the reserve block taken from MEM2 (all processes share it); 0 if there is
 * none.  Starts the MMU if needed (the block is reserved once). */
int wii_mmu_frames_total(void);

/* Counters, see WII_MMU_STAT_*. */
int wii_mmu_stat(int which);

#ifdef __cplusplus
}
#endif
#endif
