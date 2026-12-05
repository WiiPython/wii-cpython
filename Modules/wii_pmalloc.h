/* wii_pmalloc.h - private heap and DMA-safe I/O for forked Wii processes.
 *
 * Python's raw allocator (Objects/obmalloc.c) uses wii_p* instead of malloc/free when
 * WII_FORK_PRIV is defined.  The heap lives in the process's private address window
 * (dlfcn/wii_mmu.c), so fork() copies it copy-on-write.  Pointers that do not belong
 * to the window (memory from libc/libogc) are passed on to the libc functions.
 * Without a private window every call simply forwards to libc.
 *
 * The allocator's own state is in libpython's .bss and therefore private as well
 * (see FORK_LD in wiitest/Makefile).
 */
#ifndef WII_PMALLOC_H
#define WII_PMALLOC_H

#include <stddef.h>
#include <sys/types.h>

void *wii_pmalloc(size_t n);
void *wii_pcalloc(size_t n, size_t size);
void *wii_prealloc(void *p, size_t n);
void wii_pfree(void *p);

/* 1 if p lies in the private window (and so must not be handed to DMA). */
int wii_p_is_private(const void *p);

/* read()/write() whose buffer may be private: IOS does DMA with physical addresses
 * and a private page is not at its physical address, so the data is bounced through
 * a buffer from the shared libc heap. */
ssize_t wii_io_read(int fd, void *buf, size_t n);
ssize_t wii_io_write(int fd, const void *buf, size_t n);

/* bytes handed out / bytes still free in the private heap (both 0 without one) */
void wii_pheap_info(size_t *in_use, size_t *free_total);

#endif
