/* Replacements for the gnulib modules that do not port to the Wii (newlib + libsysbase + libogc).
 * Compiled into libcu.a (see Makefile), so only the parts a program needs are linked. */
#include <config.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include "mountlist.h"

extern const char *program_name;               /* lib/progname.c (set_program_name) */

/* gnulib getprogname: the program sets program_name from argv[0] at start-up. */
const char *
getprogname (void)
{
  const char *p = program_name;
  if (p == NULL)
    return "coreutils";
  const char *s = strrchr (p, '/');
  return s ? s + 1 : p;
}

/* Number of descriptors a process can have: libsysbase has no limit query (its table is
 * dynamic, devices are small), 64 matches newlib's FD_SETSIZE. */
int
getdtablesize (void)
{
  return 64;
}

/* pipe(): libsysbase has none.  dlfcn/wii_pipe.c (libwiidl, in the main program) provides it. */
extern int wii_pipe_create (int fds[2]);
int
pipe (int fds[2])
{
  return wii_pipe_create (fds);
}

/* ---- 64 bit integer <-> double conversions ----
 * libgcc's __fixdfdi/__floatdidf are not position independent: their constants are loaded
 * with R_PPC_ADDR16_HA/LO text relocations, and in a loaded program that yielded garbage
 * ((long long) 2.5 == -2147483646, which broke dtotimespec -> sleep, seq, numfmt).  These
 * versions use 32 bit conversions only (inline code, no libcall) and are linked before libgcc. */
double
__floatdidf (long long x)
{
  int hi = (int) (x >> 32);
  unsigned lo = (unsigned) x;
  return (double) hi * 4294967296.0 + (double) lo;
}

double
__floatundidf (unsigned long long x)
{
  unsigned hi = (unsigned) (x >> 32);
  unsigned lo = (unsigned) x;
  return (double) hi * 4294967296.0 + (double) lo;
}

unsigned long long
__fixunsdfdi (double x)
{
  unsigned hi, lo;
  if (!(x > 0.0))
    return 0;
  if (x >= 18446744073709551616.0)
    return ~0ULL;
  hi = (unsigned) (x / 4294967296.0);
  lo = (unsigned) (x - (double) hi * 4294967296.0);
  return ((unsigned long long) hi << 32) | lo;
}

long long
__fixdfdi (double x)
{
  if (x < 0.0)
    {
      if (x <= -9223372036854775808.0)
        return -9223372036854775807LL - 1;
      return -(long long) __fixunsdfdi (-x);
    }
  if (x >= 9223372036854775808.0)
    return 9223372036854775807LL;
  return (long long) __fixunsdfdi (x);
}

float __floatdisf (long long x) { return (float) __floatdidf (x); }
float __floatundisf (unsigned long long x) { return (float) __floatundidf (x); }
long long __fixsfdi (float x) { return __fixdfdi ((double) x); }
unsigned long long __fixunssfdi (float x) { return __fixunsdfdi ((double) x); }

/* ---- descriptors 0, 1, 2 ----
 * dlfcn/wii_spawn.c redirects only the newlib STREAMS of a program thread (stdin/stdout/stderr
 * are funopen() streams on ring buffers); the raw descriptors 0..2 still belong to the main
 * program's console.  coreutils programs use read(0)/write(1)/fstat(0) directly, so these
 * wrappers route descriptors 0..2 to the streams.  Everything else goes to libsysbase. */
#include <stdio.h>
#include <reent.h>
#include <sys/stat.h>
/* gnulib's wrapper headers rename these to rpl_*; here the real libc names are defined */
#undef read
#undef write
#undef fstat
#undef lseek
#undef isatty
#undef close

ssize_t
read (int fd, void *buf, size_t n)
{
  if (fd != 0)
    return _read_r (_REENT, fd, buf, n);
  if (n == 0)
    return 0;
  int c = getc (stdin);
  if (c == EOF)
    {
      if (ferror (stdin))
        { errno = EIO; return -1; }
      return 0;
    }
  ((unsigned char *) buf)[0] = (unsigned char) c;
  size_t more = stdin->_r > 0 ? (size_t) stdin->_r : 0;   /* what the stream already buffered */
  if (more > n - 1)
    more = n - 1;
  if (more)
    more = fread ((unsigned char *) buf + 1, 1, more, stdin);
  return (ssize_t) (1 + more);
}

ssize_t
write (int fd, const void *buf, size_t n)
{
  FILE *f = fd == 1 ? stdout : fd == 2 ? stderr : NULL;
  if (!f)
    return _write_r (_REENT, fd, buf, n);
  if (n && fwrite (buf, 1, n, f) != n)
    { errno = EIO; return -1; }
  fflush (f);
  return (ssize_t) n;
}

int
fstat (int fd, struct stat *st)
{
  if (fd < 0 || fd > 2)
    return _fstat_r (_REENT, fd, st);
  memset (st, 0, sizeof *st);
  st->st_mode = S_IFIFO | 0600;
  st->st_nlink = 1;
  st->st_ino = (ino_t) (fd + 1);
  return 0;
}

off_t
lseek (int fd, off_t off, int whence)
{
  if (fd >= 0 && fd <= 2)
    { errno = ESPIPE; return (off_t) -1; }
  return _lseek_r (_REENT, fd, off, whence);
}

int
isatty (int fd)
{
  if (fd >= 0 && fd <= 2)
    { errno = ENOTTY; return 0; }
  struct stat st;
  if (_fstat_r (_REENT, fd, &st) < 0)
    return 0;
  return S_ISCHR (st.st_mode);
}

int
close (int fd)
{
  if (fd >= 0 && fd <= 2)
    return 0;                      /* never close the console of the main program */
  return _close_r (_REENT, fd);
}

/* funopen() streams have no descriptor: the standard streams map to 0..2 (sort does
 * fstat (fileno (stdin))). */
#undef fileno
int
fileno (FILE *f)
{
  if (f == stdin)  return 0;
  if (f == stdout) return 1;
  if (f == stderr) return 2;
  return f->_file;
}

/* ---- users and groups: one fixed user "wii" (uid/gid 1000, like os.getuid() in Python) ---- */
#include <pwd.h>
#include <grp.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <spawn.h>
#include "getlocalename_l-unsafe.h"

static struct passwd wii_pw = { (char *) "wii", (char *) "x", 1000, 1000, (char *) "",
                                (char *) "wii", (char *) "sd:/", (char *) "sh" };
static char *wii_gr_mem[] = { NULL };
static struct group wii_gr = { (char *) "wii", (char *) "x", 1000, wii_gr_mem };

struct passwd *getpwnam (const char *n) { return n && !strcmp (n, "wii") ? &wii_pw : NULL; }
struct passwd *getpwuid (uid_t u) { return u == 1000 ? &wii_pw : NULL; }
struct group *getgrnam (const char *n) { return n && !strcmp (n, "wii") ? &wii_gr : NULL; }
struct group *getgrgid (gid_t g) { return g == 1000 ? &wii_gr : NULL; }
static int gr_pos;
void setgrent (void) { gr_pos = 0; }
void endgrent (void) { gr_pos = 0; }
struct group *getgrent (void) { return gr_pos++ == 0 ? &wii_gr : NULL; }
gid_t getgid (void) { return 1000; }
gid_t getegid (void) { return 1000; }
int setreuid (uid_t r, uid_t e) { (void) r; (void) e; return 0; }
int setregid (gid_t r, gid_t e) { (void) r; (void) e; return 0; }

int
uname (struct utsname *u)
{
  memset (u, 0, sizeof *u);
  strcpy (u->sysname, "Wii");
  strcpy (u->nodename, "wii");
  strcpy (u->release, "1");
  strcpy (u->version, "libogc");
  strcpy (u->machine, "ppc");
  return 0;
}

/* ---- ids: the same fixed user as Python's os.getuid() (libpython's stubs say 0) ---- */
#undef getuid
#undef geteuid
uid_t getuid (void) { return 1000; }
uid_t geteuid (void) { return 1000; }

/* ---- clocks and file times: libogc/newlib have only ENOSYS stubs ---- */
#include <time.h>
#include <fcntl.h>
#include <utime.h>
#include <sys/time.h>
#undef clock_gettime
#undef clock_getres
#undef clock_settime
#undef strtold

int
clock_gettime (clockid_t id, struct timespec *ts)
{
  struct timeval tv;
  (void) id;                       /* the RTC does not jump: realtime == monotonic here */
  if (gettimeofday (&tv, NULL) < 0)
    return -1;
  ts->tv_sec = tv.tv_sec;
  ts->tv_nsec = (long) tv.tv_usec * 1000;
  return 0;
}

/* nanosleep: gnulib's replacement waits in select(), which libogc answers with ENXIO.  Sleep in
 * short pieces: a thread that is killed while asleep with a long timer armed crashes libogc's
 * scheduler later (see timemodule.c / selectmodule_wii.c).  `nanosleep` is a macro for
 * rpl_nanosleep here (config.h REPLACE_NANOSLEEP), which is what the programs call. */
int
nanosleep (const struct timespec *req, struct timespec *rem)
{
  long long us;
  if (req->tv_sec < 0 || req->tv_nsec < 0 || req->tv_nsec > 999999999L)
    { errno = EINVAL; return -1; }
  us = (long long) req->tv_sec * 1000000LL + req->tv_nsec / 1000;
  while (us > 0)
    {
      long long piece = us > 10000 ? 10000 : us;
      usleep ((useconds_t) piece);
      us -= piece;
    }
  if (rem)
    { rem->tv_sec = 0; rem->tv_nsec = 0; }
  return 0;
}

int
clock_getres (clockid_t id, struct timespec *ts)
{
  (void) id;
  if (ts)
    { ts->tv_sec = 0; ts->tv_nsec = 1000; }
  return 0;
}

int
clock_settime (clockid_t id, const struct timespec *ts)
{
  (void) id; (void) ts;
  errno = EPERM;
  return -1;
}

/* libfat's devoptab has no utimes_r, so libsysbase's utime()/utimes() always fail with ENOSYS
 * (touch, cp -p, mv across devices then fail).  Setting FAT time stamps is not possible from here:
 * succeed without effect when the file exists (gnulib's utimensat/futimens fall back to these). */
#undef utime
#undef utimes
int
utime (const char *path, const struct utimbuf *times)
{
  struct stat st;
  (void) times;
  return stat (path, &st);
}

int
utimes (const char *path, const struct timeval tv[2])
{
  struct stat st;
  (void) tv;
  return stat (path, &st);
}

/* long double == double on powerpc-eabi, newlib's strtold is not reliable for it */
long double
strtold (const char *s, char **end)
{
  return (long double) strtod (s, end);
}

/* gnulib's c_strtod/cl_strtod parse in a private "C" locale object (newlocale/strtod_l), which
 * newlib on the Wii does not provide in a usable way (sleep, seq, numfmt got garbage).  The Wii
 * only has the C locale, so the plain functions are the right ones.  long double == double. */
double c_strtod (const char *s, char **e) { return strtod (s, e); }
long double c_strtold (const char *s, char **e) { return (long double) strtod (s, e); }
double cl_strtod (const char *s, char **e) { return strtod (s, e); }
long double cl_strtold (const char *s, char **e) { return (long double) strtod (s, e); }

/* There are no setuid programs on the Wii: secure_getenv == getenv (tmpdir.c's path_search needs
 * $TMPDIR; gnulib's version returned NULL here, so tac/sort could not find a temp directory). */
#undef secure_getenv
char *
secure_getenv (const char *name)
{
  return getenv (name);
}

/* FAT has no permissions: every existing file is readable, writable and searchable (rm -r asks
 * "remove write-protected directory?" and fails without a tty when access(W_OK) says no). */
#undef access
int
access (const char *path, int mode)
{
  struct stat st;
  (void) mode;
  return stat (path, &st);
}

/* ---- processes: started programs are emulated by Python's _wii_proc, not by libc ---- */
int execvp (const char *f, char *const argv[]) { (void) f; (void) argv; errno = ENOSYS; return -1; }
pid_t waitpid (pid_t p, int *st, int o) { (void) p; (void) st; (void) o; errno = ECHILD; return -1; }
int
_gl_posix_spawn_internal (pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa,
                          const posix_spawnattr_t *attr, const char *const argv[],
                          const char *const envp[], int use_path)
{
  (void) pid; (void) path; (void) fa; (void) attr; (void) argv; (void) envp; (void) use_path;
  return ENOSYS;
}
int sysctl (int *name, int namelen, void *oldp, size_t *oldlenp, void *newp, size_t newlen)
{
  (void) name; (void) namelen; (void) oldp; (void) oldlenp; (void) newp; (void) newlen;
  errno = ENOSYS;
  return -1;
}
char *ttyname (int fd) { (void) fd; errno = ENOTTY; return NULL; }

/* gnulib locale helper: only the "C" locale exists. */
struct string_with_storage
getlocalename_l_unsafe (int category, locale_t locale)
{
  struct string_with_storage r = { "C", STORAGE_INDEFINITE };
  (void) category; (void) locale;
  return r;
}

/* mountlist: the Wii has no mount table.  Callers (df, stat, du -x) handle an empty list. */
struct mount_entry *
read_file_system_list (bool need_fs_type)
{
  (void) need_fs_type;
  errno = ENOSYS;
  return NULL;
}

void
free_mount_entry (struct mount_entry *entry)
{
  (void) entry;
}

/* ---- links and special files: what Linux answers on a FAT (vfat) volume ------------------------
 * libsysbase's versions fail with ENOSYS ("Function not implemented"); vfat gives EPERM for
 * link/symlink/mknod/mkfifo and EINVAL for readlink of a file that is not a link. */
#include <sys/stat.h>
#undef link
#undef symlink
#undef readlink
#undef mknod
#undef mkfifo

static int
wii_exists (const char *p)
{
  struct stat st;
  return stat (p, &st) == 0;
}

int
link (const char *a, const char *b)
{
  if (!wii_exists (a)) { errno = ENOENT; return -1; }
  errno = wii_exists (b) ? EEXIST : EPERM;
  return -1;
}

int
symlink (const char *a, const char *b)
{
  (void) a;
  errno = wii_exists (b) ? EEXIST : EPERM;
  return -1;
}

ssize_t
readlink (const char *p, char *buf, size_t n)
{
  (void) buf; (void) n;
  errno = wii_exists (p) ? EINVAL : ENOENT;
  return -1;
}

int
mknod (const char *p, mode_t m, dev_t d)
{
  (void) m; (void) d;
  errno = wii_exists (p) ? EEXIST : EPERM;
  return -1;
}

int
mkfifo (const char *p, mode_t m)
{
  return mknod (p, m, 0);
}

/* mkfifoat/mknodat (gnulib's versions need fchdir, which libsysbase lacks): the directory descriptor is
 * ignored, the programs only pass AT_FDCWD or an absolute/relative path that is valid as it is. */
int
mkfifoat (int dirfd, const char *p, mode_t m)
{
  (void) dirfd;
  return mkfifo (p, m);
}

int
mknodat (int dirfd, const char *p, mode_t m, dev_t d)
{
  (void) dirfd;
  return mknod (p, m, d);
}

/* ---- directories and permissions ---------------------------------------------------------------
 * opendirat(): gnulib's version opens the directory with open() and fdopendir(); libsysbase can do
 * neither (no descriptors for directories), so use opendir() on the path (fts runs in NOCHDIR mode here,
 * so the names are full paths and the directory descriptor is never needed). */
#include <dirent.h>
DIR *
opendirat (int dirfd, char const *dir, int extra_flags, int *pnew_fd)
{
  DIR *d = opendir (dir);
  (void) dirfd; (void) extra_flags;
  if (pnew_fd)
    *pnew_fd = -1;
  return d;
}

/* FAT has no permission bits (only a read-only attribute): chmod/chown report success for an existing
   file, as a vfat mount with the "quiet" option does, instead of libsysbase's ENOSYS. */
#undef chmod
#undef fchmod
#undef chown
#undef fchown
#undef lchown
int
chmod (const char *p, mode_t m)
{
  struct stat st;
  (void) m;
  return stat (p, &st);
}

int
fchmod (int fd, mode_t m)
{
  (void) fd; (void) m;
  return 0;
}

int
chown (const char *p, uid_t u, gid_t g)
{
  struct stat st;
  (void) u; (void) g;
  return stat (p, &st);
}

int
fchown (int fd, uid_t u, gid_t g)
{
  (void) fd; (void) u; (void) g;
  return 0;
}

/* getcwd(): gnulib's replacement walks ".." upwards and cannot know the device, so "pwd" printed
 * "/python/tmp" instead of "sd:/python/tmp".  libsysbase's getcwd() returns the path with the device,
 * so rpl_getcwd() (what unistd.h maps getcwd to) just handles the NULL-buffer forms around it. */
#undef getcwd
char *
rpl_getcwd (char *buf, size_t size)
{
  char *r;
  if (buf)
    return size ? getcwd (buf, size) : (errno = EINVAL, (char *) NULL);
  if (!size)
    size = 1024;
  buf = malloc (size);
  if (!buf)
    return NULL;
  r = getcwd (buf, size);
  if (!r)
    free (buf);
  return r;
}
