/* wii_pipe.c - anonymous pipes as a libsysbase device, see wii_pipe.h.
 *
 * Locking: interrupts are disabled around every access to the tables; nothing inside such a
 * section calls into libc (no malloc, no handle lookup), so it cannot block on a libc lock. */
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ogc/machine/processor.h>
#include <ogc/mutex.h>

#include "wii_pipe.h"
#include "wii_fork.h"

#define PIPE_SIZE   16384          /* ring buffer bytes                                    */
#define MAXFD       512            /* upper bound of libsysbase's descriptor numbers       */
#define MAXHOLD     12             /* processes that can hold one descriptor               */

/* Defined by the linker only with -Wl,--wrap=close/dup/dup2; without the wraps the calls in
 * this file are plain libc calls. */
extern int __real_close(int fd) __attribute__((weak));
extern int __real_dup(int fd) __attribute__((weak));
extern int __real_dup2(int oldfd, int newfd) __attribute__((weak));
#define REAL_CLOSE(fd)       (__real_close ? __real_close(fd) : close(fd))
#define REAL_DUP(fd)         (__real_dup ? __real_dup(fd) : dup(fd))
#define REAL_DUP2(a, b)      (__real_dup2 ? __real_dup2(a, b) : dup2(a, b))

typedef struct {
    int head, count;
    int handles;                   /* open() results (pfile_t) still alive                 */
    unsigned char *buf;
} pipe_t;

typedef struct {                   /* the fileStruct of one open() (pipe end or memfd)     */
    int kind;                      /* KIND_PIPE or KIND_MEMFD                              */
    pipe_t *p;                     /* pipe: the shared ring buffer (NULL for a memfd)      */
    int end;                       /* pipe: 0 = read end, 1 = write end                    */
    unsigned char *mbuf;           /* memfd: contents                                      */
    size_t msize, mcap;            /* memfd: file size, allocated bytes                    */
    off_t mpos;                    /* memfd: file offset (shared by dup()ed descriptors)   */
    unsigned long long ev;         /* eventfd: the counter                                 */
    int evflags;                   /* eventfd: EFD_SEMAPHORE / EFD_NONBLOCK                */
} pfile_t;
#define KIND_PIPE   0
#define KIND_MEMFD  1
#define KIND_EVENT  2              /* eventfd: lives on the memfd device                   */
#define EV_SEMAPHORE 1
#define EV_NONBLOCK  0x800
#define EV_MAX       0xfffffffffffffffeULL

typedef struct {                   /* registry: descriptor number -> pipe end              */
    pfile_t *fs;                   /* NULL = free                                          */
    int hold[MAXHOLD];             /* pids holding this descriptor                         */
    int nh;
} fdent_t;

typedef struct {                   /* handed from wii_pipe_create() to pp_open()           */
    int kind;
    pipe_t *p;
    int end;
    pfile_t *fs;                   /* out: the fileStruct libsysbase allocated             */
} open_req_t;

static fdent_t g_fd[MAXFD];
static int g_dev = -1;
static int g_mdev = -1;
static open_req_t *g_open_req;

#define LOCK(l)   _CPU_ISR_Disable(l)
#define UNLOCK(l) _CPU_ISR_Restore(l)

/* ---- helpers (call with interrupts disabled) --------------------------------------- */
static fdent_t *entry(int fd)
{
    if (fd < 0 || fd >= MAXFD || !g_fd[fd].fs) return NULL;
    return &g_fd[fd];
}

static int hold_find(fdent_t *e, int pid)
{
    int i;
    for (i = 0; i < e->nh; i++) if (e->hold[i] == pid) return i;
    return -1;
}

/* Is any descriptor that somebody still holds open for this end of p? */
static int alive(pipe_t *p, int end)
{
    int fd;
    for (fd = 0; fd < MAXFD; fd++) {
        fdent_t *e = &g_fd[fd];
        if (e->fs && e->nh > 0 && e->fs->p == p && e->fs->end == end) return 1;
    }
    return 0;
}

/* ---- the device -------------------------------------------------------------------- */
static int pp_open(struct _reent *r, void *fs, const char *path, int flags, int mode)
{
    pfile_t *f = fs;
    (void)path; (void)flags; (void)mode;
    if (!g_open_req || g_open_req->kind != KIND_PIPE) { r->_errno = ENOENT; return -1; }
    memset(f, 0, sizeof *f);                              /* only wii_pipe_create() opens */
    f->kind = KIND_PIPE;
    f->p = g_open_req->p;
    f->end = g_open_req->end;
    f->p->handles++;
    g_open_req->fs = f;
    g_open_req = NULL;
    return 0;
}

static int pp_close(struct _reent *r, void *fd)
{
    pfile_t *f = fd;
    pipe_t *p = f->p;
    uint32_t level;
    int i, gone;
    (void)r;
    LOCK(level);
    for (i = 0; i < MAXFD; i++)
        if (g_fd[i].fs == f) { g_fd[i].fs = NULL; g_fd[i].nh = 0; }
    gone = --p->handles == 0;
    UNLOCK(level);
    if (gone) {
        free(p->buf);
        free(p);
    }
    return 0;
}

static ssize_t pp_read(struct _reent *r, void *fd, char *ptr, size_t len)
{
    pfile_t *f = fd;
    pipe_t *p = f->p;
    uint32_t level;
    if (f->end != 0) { r->_errno = EBADF; return -1; }
    if (len == 0) return 0;
    for (;;) {
        LOCK(level);
        if (p->count > 0) {
            size_t n = len < (size_t)p->count ? len : (size_t)p->count, i;
            for (i = 0; i < n; i++) ptr[i] = (char)p->buf[(p->head + (int)i) % PIPE_SIZE];
            p->head = (p->head + (int)n) % PIPE_SIZE;
            p->count -= (int)n;
            UNLOCK(level);
            return (ssize_t)n;
        }
        if (!alive(p, 1)) { UNLOCK(level); return 0; }   /* end of file */
        UNLOCK(level);
        usleep(1000);
    }
}

static ssize_t pp_write(struct _reent *r, void *fd, const char *ptr, size_t len)
{
    pfile_t *f = fd;
    pipe_t *p = f->p;
    uint32_t level;
    size_t done = 0;
    if (f->end != 1) { r->_errno = EBADF; return -1; }
    while (done < len) {
        LOCK(level);
        if (!alive(p, 0)) {                     /* no reader left */
            UNLOCK(level);
            if (done) return (ssize_t)done;
            r->_errno = EPIPE;
            return -1;
        }
        if (p->count < PIPE_SIZE) {
            size_t n = len - done, i, space = (size_t)(PIPE_SIZE - p->count);
            if (n > space) n = space;
            for (i = 0; i < n; i++)
                p->buf[(p->head + p->count + (int)i) % PIPE_SIZE] = (unsigned char)ptr[done + i];
            p->count += (int)n;
            done += n;
            UNLOCK(level);
            continue;
        }
        UNLOCK(level);
        usleep(1000);
    }
    return (ssize_t)done;
}

static off_t pp_seek(struct _reent *r, void *fd, off_t pos, int dir)
{
    (void)fd; (void)pos; (void)dir;
    r->_errno = ESPIPE;
    return -1;
}

static int pp_fstat(struct _reent *r, void *fd, struct stat *st)
{
    pfile_t *f = fd;
    (void)r;
    memset(st, 0, sizeof *st);
    st->st_mode = S_IFIFO | (f->end ? 0200 : 0400);
    st->st_nlink = 1;
    st->st_blksize = 4096;
    return 0;
}

static const devoptab_t g_tab = {
    .name = "pipe",
    .structSize = sizeof(pfile_t),
    .open_r = pp_open,
    .close_r = pp_close,
    .write_r = pp_write,
    .read_r = pp_read,
    .seek_r = pp_seek,
    .fstat_r = pp_fstat,
};

/* ---- memfd: an anonymous file in RAM (device "memfd") ------------------------------- */
/* Growing needs malloc/realloc, which must not run with interrupts disabled, so file data
 * is protected by a mutex instead (one for all memfds: they are small and rare). */
static mutex_t g_mm;
static int g_mm_init;

static int mm_open(struct _reent *r, void *fs, const char *path, int flags, int mode)
{
    pfile_t *f = fs;
    (void)path; (void)flags; (void)mode;
    if (!g_open_req || (g_open_req->kind != KIND_MEMFD && g_open_req->kind != KIND_EVENT)) {
        r->_errno = ENOENT;
        return -1;
    }
    memset(f, 0, sizeof *f);
    f->kind = g_open_req->kind;
    g_open_req->fs = f;
    g_open_req = NULL;
    return 0;
}

static int mm_close(struct _reent *r, void *fd)
{
    pfile_t *f = fd;
    uint32_t level;
    int i;
    (void)r;
    LOCK(level);
    for (i = 0; i < MAXFD; i++)
        if (g_fd[i].fs == f) { g_fd[i].fs = NULL; g_fd[i].nh = 0; }
    UNLOCK(level);
    free(f->mbuf);
    f->mbuf = NULL;
    return 0;
}

/* Makes room for `need` bytes (contents between the old size and `need` become zero). */
static int mm_reserve(pfile_t *f, size_t need)
{
    if (need > f->mcap) {
        size_t cap = f->mcap ? f->mcap : 4096;
        unsigned char *nb;
        while (cap < need) cap *= 2;
        nb = realloc(f->mbuf, cap);
        if (!nb) return -1;
        f->mbuf = nb;
        f->mcap = cap;
    }
    if (need > f->msize) memset(f->mbuf + f->msize, 0, need - f->msize);
    return 0;
}

static ssize_t mm_read(struct _reent *r, void *fd, char *ptr, size_t len)
{
    pfile_t *f = fd;
    size_t n = 0;
    if (f->kind == KIND_EVENT) {                 /* eventfd: 8 bytes, blocks while the counter is 0 */
        unsigned long long v;
        if (len < 8) { r->_errno = EINVAL; return -1; }
        LWP_MutexLock(g_mm);
        while (f->ev == 0) {
            if (f->evflags & EV_NONBLOCK) { LWP_MutexUnlock(g_mm); r->_errno = EAGAIN; return -1; }
            LWP_MutexUnlock(g_mm);
            usleep(1000);
            LWP_MutexLock(g_mm);
        }
        if (f->evflags & EV_SEMAPHORE) { v = 1; f->ev--; }
        else { v = f->ev; f->ev = 0; }
        LWP_MutexUnlock(g_mm);
        memcpy(ptr, &v, 8);                      /* native (big endian) byte order, like Linux */
        return 8;
    }
    LWP_MutexLock(g_mm);
    if ((size_t)f->mpos < f->msize) {
        n = f->msize - (size_t)f->mpos;
        if (n > len) n = len;
        memcpy(ptr, f->mbuf + f->mpos, n);
        f->mpos += (off_t)n;
    }
    LWP_MutexUnlock(g_mm);
    return (ssize_t)n;
}

static ssize_t mm_write(struct _reent *r, void *fd, const char *ptr, size_t len)
{
    pfile_t *f = fd;
    size_t end = (size_t)f->mpos + len;
    if (f->kind == KIND_EVENT) {                 /* eventfd: add an 8 byte value to the counter */
        unsigned long long v;
        if (len < 8) { r->_errno = EINVAL; return -1; }
        memcpy(&v, ptr, 8);
        if (v == 0xffffffffffffffffULL) { r->_errno = EINVAL; return -1; }
        LWP_MutexLock(g_mm);
        while (f->ev > EV_MAX - v) {             /* would overflow: wait for a reader */
            if (f->evflags & EV_NONBLOCK) { LWP_MutexUnlock(g_mm); r->_errno = EAGAIN; return -1; }
            LWP_MutexUnlock(g_mm);
            usleep(1000);
            LWP_MutexLock(g_mm);
        }
        f->ev += v;
        LWP_MutexUnlock(g_mm);
        return 8;
    }
    if (len == 0) return 0;
    LWP_MutexLock(g_mm);
    if (mm_reserve(f, end) < 0) {
        LWP_MutexUnlock(g_mm);
        r->_errno = ENOSPC;
        return -1;
    }
    memcpy(f->mbuf + f->mpos, ptr, len);
    f->mpos = (off_t)end;
    if (end > f->msize) f->msize = end;
    LWP_MutexUnlock(g_mm);
    return (ssize_t)len;
}

static off_t mm_seek(struct _reent *r, void *fd, off_t pos, int dir)
{
    pfile_t *f = fd;
    off_t base, np;
    if (f->kind == KIND_EVENT) { r->_errno = ESPIPE; return -1; }
    LWP_MutexLock(g_mm);
    base = dir == 1 ? f->mpos : dir == 2 ? (off_t)f->msize : 0;
    np = base + pos;
    if ((dir != 0 && dir != 1 && dir != 2) || np < 0) {
        LWP_MutexUnlock(g_mm);
        r->_errno = EINVAL;
        return -1;
    }
    f->mpos = np;
    LWP_MutexUnlock(g_mm);
    return np;
}

static int mm_fstat(struct _reent *r, void *fd, struct stat *st)
{
    pfile_t *f = fd;
    (void)r;
    memset(st, 0, sizeof *st);
    st->st_mode = S_IFREG | 0600;
    st->st_nlink = 1;
    st->st_size = (off_t)f->msize;
    st->st_blksize = 4096;
    st->st_blocks = (blkcnt_t)((f->msize + 511) / 512);
    return 0;
}

static int mm_ftruncate(struct _reent *r, void *fd, off_t len)
{
    pfile_t *f = fd;
    if (len < 0 || f->kind == KIND_EVENT) { r->_errno = EINVAL; return -1; }
    LWP_MutexLock(g_mm);
    if ((size_t)len > f->msize && mm_reserve(f, (size_t)len) < 0) {
        LWP_MutexUnlock(g_mm);
        r->_errno = ENOSPC;
        return -1;
    }
    f->msize = (size_t)len;
    LWP_MutexUnlock(g_mm);
    return 0;
}

static int mm_fsync(struct _reent *r, void *fd)
{
    (void)r; (void)fd;
    return 0;
}

static const devoptab_t g_mtab = {
    .name = "memfd",
    .structSize = sizeof(pfile_t),
    .open_r = mm_open,
    .close_r = mm_close,
    .write_r = mm_write,
    .read_r = mm_read,
    .seek_r = mm_seek,
    .fstat_r = mm_fstat,
    .ftruncate_r = mm_ftruncate,
    .fsync_r = mm_fsync,
};

/* ---- API --------------------------------------------------------------------------- */
static int memdev_create(int kind, unsigned long long ev, int evflags);

int wii_memfd_create(void)
{
    return memdev_create(KIND_MEMFD, 0, 0);
}

int wii_eventfd_create(unsigned int initval, int flags)
{
    return memdev_create(KIND_EVENT, initval, flags & (EV_SEMAPHORE | EV_NONBLOCK));
}

static int memdev_create(int kind, unsigned long long ev, int evflags)
{
    open_req_t req;
    int fd, err, pid = wii_proc_pid();
    uint32_t level;
    if (g_mdev < 0) {
        if (!g_mm_init) {
            if (LWP_MutexInit(&g_mm, false) != 0) return -ENOMEM;
            g_mm_init = 1;
        }
        g_mdev = AddDevice(&g_mtab);
        if (g_mdev < 0) return -ENOMEM;
    }
    req.kind = kind;
    req.p = NULL;
    req.end = 0;
    req.fs = NULL;
    LOCK(level);
    g_open_req = &req;
    UNLOCK(level);
    fd = open("memfd:/", O_RDWR);
    err = errno;
    LOCK(level);
    g_open_req = NULL;
    UNLOCK(level);
    if (fd < 0) return -err;
    if (fd >= MAXFD || !req.fs) { REAL_CLOSE(fd); return -EMFILE; }
    req.fs->ev = ev;
    req.fs->evflags = evflags;
    LOCK(level);
    memset(&g_fd[fd], 0, sizeof g_fd[0]);
    g_fd[fd].fs = req.fs;
    g_fd[fd].hold[0] = pid;
    g_fd[fd].nh = 1;
    UNLOCK(level);
    return fd;
}

int wii_pipe_create(int fds[2])
{
    pipe_t *p;
    open_req_t req;
    int end, fd[2] = { -1, -1 }, pid = wii_proc_pid();
    pfile_t *fs[2] = { NULL, NULL };
    uint32_t level;
    if (g_dev < 0) {
        g_dev = AddDevice(&g_tab);
        if (g_dev < 0) return -ENOMEM;
    }
    p = calloc(1, sizeof *p);
    if (!p) return -ENOMEM;
    p->buf = malloc(PIPE_SIZE);
    if (!p->buf) { free(p); return -ENOMEM; }
    for (end = 0; end < 2; end++) {
        int err;
        req.kind = KIND_PIPE;
        req.p = p;
        req.end = end;
        req.fs = NULL;
        LOCK(level);
        g_open_req = &req;
        UNLOCK(level);
        fd[end] = open("pipe:/", end ? O_WRONLY : O_RDONLY);
        err = errno;
        LOCK(level);
        g_open_req = NULL;
        UNLOCK(level);
        if (fd[end] >= 0 && fd[end] < MAXFD && req.fs) { fs[end] = req.fs; continue; }
        if (fd[end] >= 0) { REAL_CLOSE(fd[end]); err = EMFILE; }
        if (end == 1) REAL_CLOSE(fd[0]);        /* last handle frees the pipe */
        else { free(p->buf); free(p); }
        return -err;
    }
    LOCK(level);
    for (end = 0; end < 2; end++) {
        memset(&g_fd[fd[end]], 0, sizeof g_fd[0]);
        g_fd[fd[end]].fs = fs[end];
        g_fd[fd[end]].hold[0] = pid;
        g_fd[fd[end]].nh = 1;
    }
    UNLOCK(level);
    fds[0] = fd[0];
    fds[1] = fd[1];
    return 0;
}

int wii_pipe_isfd(int fd)
{
    uint32_t level;
    int r;
    LOCK(level);
    r = entry(fd) != NULL;
    UNLOCK(level);
    return r;
}

int wii_pipe_poll(int fd, int events)
{
    uint32_t level;
    fdent_t *e;
    pipe_t *p;
    int rev = 0;
    LOCK(level);
    e = entry(fd);
    if (!e) { UNLOCK(level); return -1; }
    if (e->fs->kind == KIND_EVENT) {            /* eventfd: readable while the counter is > 0 */
        if (e->fs->ev > 0) rev |= WII_PIPE_IN;
        if (e->fs->ev < EV_MAX) rev |= WII_PIPE_OUT;
        UNLOCK(level);
        return rev & events;
    }
    if (e->fs->kind == KIND_MEMFD) {            /* like a regular file: always ready */
        UNLOCK(level);
        return events & (WII_PIPE_IN | WII_PIPE_OUT);
    }
    p = e->fs->p;
    if (e->fs->end == 0) {
        if (p->count > 0) rev |= WII_PIPE_IN;
        else if (!alive(p, 1)) rev |= WII_PIPE_IN | WII_PIPE_HUP;
    } else {
        if (!alive(p, 0)) rev |= WII_PIPE_ERR;
        else if (p->count < PIPE_SIZE) rev |= WII_PIPE_OUT;
    }
    UNLOCK(level);
    return rev & (events | WII_PIPE_HUP | WII_PIPE_ERR);
}

void wii_pipe_fork(int parent_pid, int child_pid)
{
    uint32_t level;
    int fd;
    LOCK(level);
    for (fd = 0; fd < MAXFD; fd++) {
        fdent_t *e = entry(fd);
        if (e && hold_find(e, parent_pid) >= 0 && hold_find(e, child_pid) < 0 && e->nh < MAXHOLD)
            e->hold[e->nh++] = child_pid;
    }
    UNLOCK(level);
}

void wii_pipe_proc_gone(int pid)
{
    uint32_t level;
    int fd;
    for (fd = 0; fd < MAXFD; fd++) {
        int last = 0;
        LOCK(level);
        {
            fdent_t *e = entry(fd);
            int i = e ? hold_find(e, pid) : -1;
            if (i >= 0) {
                e->hold[i] = e->hold[--e->nh];
                if (e->nh == 0) { e->fs = NULL; last = 1; }
            }
        }
        UNLOCK(level);
        if (last) REAL_CLOSE(fd);
    }
}

/* ---- wrapped libc calls ------------------------------------------------------------ */
int __wrap_close(int fd)
{
    uint32_t level;
    fdent_t *e;
    int i, last = 0, mine = 0, pid = wii_proc_pid();
    LOCK(level);
    e = entry(fd);
    if (e) {
        mine = 1;
        i = hold_find(e, pid);
        if (i < 0) { UNLOCK(level); errno = EBADF; return -1; }
        e->hold[i] = e->hold[--e->nh];
        if (e->nh == 0) { e->fs = NULL; last = 1; }
    }
    UNLOCK(level);
    if (mine && !last) return 0;               /* another process still holds it */
    return REAL_CLOSE(fd);
}

static void copy_holder(int newfd, int oldfd)
{
    uint32_t level;
    fdent_t *o;
    int pid = wii_proc_pid();
    LOCK(level);
    o = entry(oldfd);
    if (o && newfd >= 0 && newfd < MAXFD && newfd != oldfd) {
        g_fd[newfd].fs = o->fs;
        g_fd[newfd].nh = 1;
        g_fd[newfd].hold[0] = pid;
    }
    UNLOCK(level);
}

int __wrap_dup(int fd)
{
    int n = REAL_DUP(fd);
    if (n >= 0) copy_holder(n, fd);
    return n;
}

int __wrap_dup2(int oldfd, int newfd)
{
    int n;
    if (oldfd != newfd && wii_pipe_isfd(newfd)) __wrap_close(newfd);
    n = REAL_DUP2(oldfd, newfd);
    if (n >= 0) copy_holder(n, oldfd);
    return n;
}
