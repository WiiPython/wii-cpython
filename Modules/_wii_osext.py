"""os functions and constants that the Wii's posixmodule lacks, emulated in Python.

Shipped to {dev}:/python/lib/.  The start-up patch (Python/pylifecycle.c) gives `os` a
module-level __getattr__ that looks a missing name up in EXPORTS and caches it in `os`,
so this file is only imported when something asks for one of these names.

Features a FAT volume or the Wii cannot provide (links, mkfifo/mknod, xattr, pseudo terminals,
namespaces, timerfd, ...) fail with the errno a Linux box gives on a vfat mount (end of this file).
"""
import os
import sys
import _thread

_seek_lock = _thread.allocate_lock()

# ---- constants (Linux values) -----------------------------------------------------
EXPORTS = {
    # sysexits.h
    'EX_USAGE': 64, 'EX_DATAERR': 65, 'EX_NOINPUT': 66, 'EX_NOUSER': 67, 'EX_NOHOST': 68,
    'EX_UNAVAILABLE': 69, 'EX_SOFTWARE': 70, 'EX_OSERR': 71, 'EX_OSFILE': 72,
    'EX_CANTCREAT': 73, 'EX_IOERR': 74, 'EX_TEMPFAIL': 75, 'EX_PROTOCOL': 76,
    'EX_NOPERM': 77, 'EX_CONFIG': 78,
    # getpriority()
    'PRIO_PROCESS': 0, 'PRIO_PGRP': 1, 'PRIO_USER': 2,
    # statvfs flags
    'ST_NODEV': 4, 'ST_NOEXEC': 8, 'ST_SYNCHRONOUS': 16, 'ST_MANDLOCK': 64,
    'ST_WRITE': 128, 'ST_APPEND': 256, 'ST_NOATIME': 1024, 'ST_NODIRATIME': 2048,
    'ST_RELATIME': 4096,
    # waitid() codes
    'CLD_EXITED': 1, 'CLD_KILLED': 2, 'CLD_DUMPED': 3, 'CLD_TRAPPED': 4, 'CLD_STOPPED': 5,
    'CLD_CONTINUED': 6,
    # posix_fadvise()
    'POSIX_FADV_NORMAL': 0, 'POSIX_FADV_RANDOM': 1, 'POSIX_FADV_SEQUENTIAL': 2,
    'POSIX_FADV_WILLNEED': 3, 'POSIX_FADV_DONTNEED': 4, 'POSIX_FADV_NOREUSE': 5,
    # preadv()/pwritev()/splice() flags
    'RWF_HIPRI': 1, 'RWF_DSYNC': 2, 'RWF_SYNC': 4, 'RWF_NOWAIT': 8, 'RWF_APPEND': 16,
    'SPLICE_F_MOVE': 1, 'SPLICE_F_NONBLOCK': 2, 'SPLICE_F_MORE': 4,
    # dlopen() flags
    'RTLD_LAZY': 1, 'RTLD_NOW': 2, 'RTLD_NOLOAD': 4, 'RTLD_DEEPBIND': 8,
    'RTLD_LOCAL': 0, 'RTLD_GLOBAL': 0x100, 'RTLD_NODELETE': 0x1000,
    # posix_spawn() file actions
    'POSIX_SPAWN_OPEN': 0, 'POSIX_SPAWN_CLOSE': 1, 'POSIX_SPAWN_DUP2': 2,
    'POSIX_SPAWN_CLOSEFROM': 3,
    # wait flags
    'WSTOPPED': 2, 'WEXITED': 4, 'WCONTINUED': 8, 'WNOWAIT': 0x01000000,
    # open() flags that mean nothing on FAT
    'O_ASYNC': 0x2000, 'O_LARGEFILE': 0,
}
EXPORTS['O_NDELAY'] = getattr(os, 'O_NONBLOCK', 0x4000)
EXPORTS['O_FSYNC'] = getattr(os, 'O_SYNC', 0x101000)


def _export(func):
    EXPORTS[func.__name__] = func
    return func


# The Wii has no users: report the same non-root user everywhere (a root uid would make
# pip print "Running pip as the 'root' user ...").
_UID = 1000
_GID = 1000


@_export
def getuid(): return _UID
@_export
def geteuid(): return _UID
@_export
def getgid(): return _GID
@_export
def getegid(): return _GID
@_export
def getresuid(): return (_UID, _UID, _UID)
@_export
def getresgid(): return (_GID, _GID, _GID)
@_export
def getgroups(): return [_GID]
@_export
def getgrouplist(user, group, /): return [group]
@_export
def getlogin(): return 'wii'


def _noop_id(name):
    def f(*args, **kwargs):
        return None
    f.__name__ = f.__qualname__ = name
    return f


for _n in ('setuid', 'setgid', 'seteuid', 'setegid', 'setreuid', 'setregid',
           'setresuid', 'setresgid', 'initgroups', 'setpgid', 'setpgrp', 'tcsetpgrp',
           'posix_fadvise', 'lockf', 'login_tty', 'sync'):
    EXPORTS[_n] = _noop_id(_n)


@_export
def chown(path, uid, gid, *, dir_fd=None, follow_symlinks=True):
    # FAT has no owners: only check that the path exists.
    os.stat(path, follow_symlinks=follow_symlinks)


@_export
def lchown(path, uid, gid):
    os.lstat(path)


@_export
def fchown(fd, uid, gid):
    os.fstat(fd)


# ---- process groups / sessions ----------------------------------------------------
@_export
def getpgid(pid):
    return pid if pid else os.getpid()


@_export
def getsid(pid):
    return pid if pid else os.getpid()


@_export
def getpgrp():
    return os.getpid()


@_export
def setsid():
    return os.getpid()


@_export
def tcgetpgrp(fd):
    return os.getpid()


# ---- wait3 / wait4 / wait macros --------------------------------------------------
def _rusage():
    try:
        import resource
        return resource.struct_rusage((0.0, 0.0) + (0,) * 14)
    except Exception:
        return (0.0, 0.0) + (0,) * 14


@_export
def wait4(pid, options):
    r, st = os.waitpid(pid, options)
    return r, st, _rusage()


@_export
def wait3(options):
    r, st = os.waitpid(-1, options)
    return r, st, _rusage()


@_export
def WCOREDUMP(status):
    return bool(status & 0x80)


@_export
def WIFCONTINUED(status):
    return status == 0xffff


# ---- positioned and vectored I/O --------------------------------------------------
@_export
def pread(fd, length, offset, /):
    with _seek_lock:
        old = os.lseek(fd, 0, 1)
        try:
            os.lseek(fd, offset, 0)
            return os.read(fd, length)
        finally:
            os.lseek(fd, old, 0)


@_export
def pwrite(fd, data, offset, /):
    with _seek_lock:
        old = os.lseek(fd, 0, 1)
        try:
            os.lseek(fd, offset, 0)
            return os.write(fd, data)
        finally:
            os.lseek(fd, old, 0)


@_export
def readv(fd, buffers, /):
    total = 0
    for buf in buffers:
        mv = memoryview(buf).cast('B')
        data = os.read(fd, len(mv))
        mv[:len(data)] = data
        total += len(data)
        if len(data) < len(mv):
            break
    return total


@_export
def writev(fd, buffers, /):
    total = 0
    for buf in buffers:
        mv = memoryview(buf).cast('B')
        n = os.write(fd, mv)
        total += n
        if n < len(mv):
            break
    return total


@_export
def preadv(fd, buffers, offset, flags=0, /):
    with _seek_lock:
        old = os.lseek(fd, 0, 1)
        try:
            os.lseek(fd, offset, 0)
            return readv(fd, buffers)
        finally:
            os.lseek(fd, old, 0)


@_export
def pwritev(fd, buffers, offset, flags=0, /):
    with _seek_lock:
        old = os.lseek(fd, 0, 1)
        try:
            os.lseek(fd, offset, 0)
            return writev(fd, buffers)
        finally:
            os.lseek(fd, old, 0)


def _copy(out_fd, in_fd, count, off_in, off_out):
    """Copy up to `count` bytes; an offset of None means the descriptor's own position."""
    done = 0
    while done < count:
        n = min(65536, count - done)
        data = pread(in_fd, n, off_in + done) if off_in is not None else os.read(in_fd, n)
        if not data:
            break
        view = memoryview(data)
        pos = 0
        while pos < len(view):
            if off_out is not None:
                w = pwrite(out_fd, view[pos:], off_out + done + pos)
            else:
                w = os.write(out_fd, view[pos:])
            if w <= 0:
                return done + pos
            pos += w
        done += len(data)
    return done


@_export
def sendfile(out_fd, in_fd, offset, count, headers=(), trailers=(), flags=0):
    return _copy(out_fd, in_fd, count, offset, None)


@_export
def copy_file_range(src, dst, count, offset_src=None, offset_dst=None):
    return _copy(dst, src, count, offset_src, offset_dst)


@_export
def posix_fallocate(fd, offset, length, /):
    need = offset + length
    size = os.fstat(fd).st_size
    if size < need:
        try:
            os.ftruncate(fd, need)
            size = os.fstat(fd).st_size
        except OSError:
            pass
        # not every device can grow a file with ftruncate(): write the missing zeros
        while size < need:
            n = min(65536, need - size)
            w = pwrite(fd, bytes(n), size)
            if w <= 0:
                raise OSError(28, 'No space left on device')
            size += w


# ---- device numbers (Linux encoding) ----------------------------------------------
@_export
def major(device, /):
    return ((device >> 8) & 0xfff) | ((device >> 32) & ~0xfff)


@_export
def minor(device, /):
    return (device & 0xff) | ((device >> 12) & ~0xff)


@_export
def makedev(major, minor, /):
    return (((major & 0xfff) << 8) | ((major & ~0xfff) << 32)
            | (minor & 0xff) | ((minor & ~0xff) << 12))


# ---- terminal ---------------------------------------------------------------------
@_export
def get_terminal_size(fd=1, /):
    try:
        import wiitools
        cols, rows = wiitools.CON_GetMetrics()
    except Exception:
        cols = rows = 0
    if cols <= 0 or rows <= 0:
        cols, rows = 80, 30
    return os.terminal_size((cols, rows))


@_export
def ttyname(fd, /):
    if 0 <= fd <= 2:
        return '/dev/tty'
    raise OSError(25, 'Inappropriate ioctl for device')


@_export
def ctermid():
    return '/dev/tty'


# ---- system information -----------------------------------------------------------
@_export
def getloadavg():
    return (0.0, 0.0, 0.0)


EXPORTS['confstr_names'] = {'CS_PATH': 0}


@_export
def confstr(name, /):
    if name in ('CS_PATH', 0):
        return '/bin:/usr/bin'
    raise ValueError('unrecognized configuration name')


# ---- memfd_create -----------------------------------------------------------------
EXPORTS.update({
    'MFD_CLOEXEC': 1, 'MFD_ALLOW_SEALING': 2, 'MFD_HUGETLB': 4, 'MFD_HUGE_SHIFT': 26,
    'MFD_HUGE_MASK': 0x3f,
    'MFD_HUGE_64KB': 16 << 26, 'MFD_HUGE_512KB': 19 << 26, 'MFD_HUGE_1MB': 20 << 26,
    'MFD_HUGE_2MB': 21 << 26, 'MFD_HUGE_8MB': 23 << 26, 'MFD_HUGE_16MB': 24 << 26,
    'MFD_HUGE_32MB': 25 << 26, 'MFD_HUGE_256MB': 28 << 26, 'MFD_HUGE_512MB': 29 << 26,
    'MFD_HUGE_1GB': 30 << 26, 'MFD_HUGE_2GB': 31 << 26, 'MFD_HUGE_16GB': 34 << 26,
})


@_export
def memfd_create(name, flags=1):
    """Anonymous file in RAM.  The flags are accepted but have no effect (no exec, no
    sealing, no huge pages on the Wii); the name is only checked."""
    name = os.fsdecode(name)
    if len(os.fsencode(name)) > 249:
        raise OSError(22, 'Invalid argument')
    if flags & ~(1 | 2 | 4 | (0x3f << 26)):
        raise OSError(22, 'Invalid argument')
    import wiitools
    return wiitools.memfd_create()


# ---- file system size -------------------------------------------------------------
_statvfs_result = None


def _make_statvfs_result(values):
    global _statvfs_result
    if _statvfs_result is None:
        from collections import namedtuple
        _statvfs_result = namedtuple(
            'statvfs_result',
            'f_bsize f_frsize f_blocks f_bfree f_bavail f_files f_ffree f_favail '
            'f_flag f_namemax f_fsid')
        _statvfs_result.__module__ = 'os'
    return _statvfs_result(*values)


@_export
def statvfs(path):
    if isinstance(path, int):
        return fstatvfs(path)
    import wiitools
    return _make_statvfs_result(wiitools.statvfs(os.fsdecode(os.fspath(path))))


@_export
def fstatvfs(fd, /):
    # libsysbase cannot map a descriptor back to its path: answer for the device the
    # program runs from (sys.prefix = "sd:/python" or "usb:/python").
    import sys
    os.fstat(fd)                                  # EBADF for a bad descriptor
    dev = sys.prefix.split(':', 1)[0] + ':/' if ':' in sys.prefix else '/'
    return statvfs(dev)


# ---- priorities / process groups --------------------------------------------------
# The Wii scheduler has one priority per THREAD (LWP 0..127, Python threads run at 0), so
# "nice" is kept per process id and applied to the calling thread as 64 - nice (above the
# Python worker threads for every nice value).
_nice = {}


def _prio_pid(which, who):
    if which not in (0, 1, 2):
        raise ValueError('invalid which')
    return who or os.getpid()


@_export
def getpriority(which, who):
    return _nice.get(_prio_pid(which, who), 0)


@_export
def setpriority(which, who, priority):
    pid = _prio_pid(which, who)
    priority = max(-20, min(19, int(priority)))
    _nice[pid] = priority
    if pid == os.getpid():
        try:
            import wiitools
            wiitools.lwp_set_priority(64 - priority)
        except Exception:
            pass


@_export
def nice(increment):
    new = max(-20, min(19, _nice.get(os.getpid(), 0) + int(increment)))
    setpriority(0, 0, new)
    return new


@_export
def killpg(pgid, signal, /):
    # a process group is one process on the Wii
    return os.kill(pgid, signal)


# ---- scheduler / CPU affinity -----------------------------------------------------
# The Wii has one CPU and a priority-based LWP scheduler.  The POSIX scheduling policy and
# parameter are only remembered per process id (setting them changes nothing), the
# affinity is always {0}.
EXPORTS.update({'SCHED_OTHER': 0, 'SCHED_FIFO': 1, 'SCHED_RR': 2, 'SCHED_BATCH': 3,
                'SCHED_IDLE': 5, 'SCHED_RESET_ON_FORK': 0x40000000})
_SCHED_RANGE = {0: (0, 0), 1: (1, 99), 2: (1, 99), 3: (0, 0), 5: (0, 0)}
_sched = {}                  # pid -> (policy, priority)


class sched_param(tuple):
    """Scheduling parameter; only sched_priority exists."""
    __slots__ = ()
    n_fields = 1
    n_sequence_fields = 1
    n_unnamed_fields = 0

    def __new__(cls, sched_priority):
        return tuple.__new__(cls, (int(sched_priority),))

    sched_priority = property(lambda self: self[0])

    def __repr__(self):
        return 'os.sched_param(sched_priority=%d)' % self[0]


EXPORTS['sched_param'] = sched_param


def _sched_pid(pid):
    me = os.getpid()
    if pid == 0 or pid == me:
        return me
    if not isinstance(pid, int) or pid < 0:
        raise OSError(22, 'Invalid argument')
    os.kill(pid, 0)                       # ProcessLookupError for an unknown pid
    return pid


@_export
def sched_get_priority_min(policy):
    try:
        return _SCHED_RANGE[policy & ~0x40000000][0]
    except KeyError:
        raise OSError(22, 'Invalid argument') from None


@_export
def sched_get_priority_max(policy):
    try:
        return _SCHED_RANGE[policy & ~0x40000000][1]
    except KeyError:
        raise OSError(22, 'Invalid argument') from None


@_export
def sched_getscheduler(pid):
    return _sched.get(_sched_pid(pid), (0, 0))[0]


@_export
def sched_getparam(pid):
    return sched_param(_sched.get(_sched_pid(pid), (0, 0))[1])


def _sched_set(pid, policy, param):
    pid = _sched_pid(pid)
    lo, hi = _SCHED_RANGE.get(policy & ~0x40000000, (None, None))
    if lo is None:
        raise OSError(22, 'Invalid argument')
    prio = param[0] if isinstance(param, tuple) else param.sched_priority
    if not lo <= prio <= hi:
        raise OSError(22, 'Invalid argument')
    _sched[pid] = (policy, prio)


@_export
def sched_setscheduler(pid, policy, param, /):
    _sched_set(pid, policy, param)


@_export
def sched_setparam(pid, param, /):
    pid = _sched_pid(pid)
    _sched_set(pid, _sched.get(pid, (0, 0))[0], param)


@_export
def sched_rr_get_interval(pid):
    _sched_pid(pid)
    return 0.01                           # libogc time slice (10 ms)


@_export
def sched_getaffinity(pid):
    _sched_pid(pid)
    return {0}


@_export
def sched_setaffinity(pid, mask, /):
    _sched_pid(pid)
    mask = set(mask)
    if not mask:
        raise OSError(22, 'Invalid argument')
    if mask != {0}:
        raise OSError(22, 'Invalid argument')


# ---- spawning ---------------------------------------------------------------------
def _spawn(search, path, argv, env, file_actions, setpgroup, resetids, setsid,
           setsigmask, setsigdef, scheduler):
    if file_actions:
        raise NotImplementedError('posix_spawn file_actions are not supported on the Wii')
    if env is None:
        env = os.environ
    fn = os.spawnvpe if search else os.spawnve
    return fn(os.P_NOWAIT, path, argv, env)


@_export
def posix_spawn(path, argv, env, /, *, file_actions=None, setpgroup=None, resetids=False,
                setsid=False, setsigmask=(), setsigdef=(), scheduler=None):
    return _spawn(False, path, argv, env, file_actions, setpgroup, resetids, setsid,
                  setsigmask, setsigdef, scheduler)


@_export
def posix_spawnp(path, argv, env, /, *, file_actions=None, setpgroup=None, resetids=False,
                 setsid=False, setsigmask=(), setsigdef=(), scheduler=None):
    return _spawn(True, path, argv, env, file_actions, setpgroup, resetids, setsid,
                  setsigmask, setsigdef, scheduler)


# ---- waitid -----------------------------------------------------------------------
EXPORTS.update({'P_ALL': 0, 'P_PID': 1, 'P_PGID': 2})
import collections
_waitid_result = collections.namedtuple(
    'waitid_result', 'si_pid si_uid si_signo si_status si_code')
_waitid_result.__module__ = 'os'
EXPORTS['waitid_result'] = _waitid_result


@_export
def waitid(idtype, id, options, /):
    """Built on os.waitpid: P_ALL waits for any child, P_PID / P_PGID for the child `id` (a process
    group is one process).  WNOHANG returns None while the child is still running.  WNOWAIT cannot
    leave the child waitable, so it is accepted but the child is reaped."""
    if idtype not in (0, 1, 2):
        raise ValueError('invalid idtype')
    if not options & (4 | 2 | 8):                # WEXITED | WSTOPPED | WCONTINUED
        raise OSError(22, 'Invalid argument')
    pid = -1 if idtype == 0 else id
    r = os.waitpid(pid, 1 if options & 1 else 0)  # WNOHANG = 1
    if not r or r[0] == 0:
        return None
    cpid, status = r
    if os.WIFEXITED(status):
        code, st = 1, os.WEXITSTATUS(status)       # CLD_EXITED
    else:
        code, st = (3 if os.WCOREDUMP(status) else 2), os.WTERMSIG(status)   # CLD_DUMPED / CLD_KILLED
    return _waitid_result(cpid, getuid(), 17, st, code)   # SIGCHLD = 17


# ---- getrandom --------------------------------------------------------------------
EXPORTS.update({'GRND_NONBLOCK': 1, 'GRND_RANDOM': 2})


@_export
def getrandom(size, flags=0):
    """Random bytes from os.urandom (there is no separate blocking pool on the Wii)."""
    if size < 0:
        raise ValueError('negative argument not allowed')
    if flags & ~(1 | 2):
        raise OSError(22, 'Invalid argument')
    return os.urandom(size)


# ---- eventfd ----------------------------------------------------------------------
EXPORTS.update({'EFD_CLOEXEC': 0x80000, 'EFD_NONBLOCK': 0x800, 'EFD_SEMAPHORE': 1})


@_export
def eventfd(initval, flags=0):
    """Counter descriptor (dlfcn/wii_pipe.c).  read()/write() move 8 bytes in native byte order."""
    if initval < 0 or initval > 0xffffffff:
        raise OverflowError('initval out of range')
    if flags & ~(0x80000 | 0x800 | 1):
        raise OSError(22, 'Invalid argument')
    import wiitools
    return wiitools.eventfd(initval, flags & (0x800 | 1))


@_export
def eventfd_read(fd):
    return int.from_bytes(os.read(fd, 8), sys.byteorder)


@_export
def eventfd_write(fd, value):
    if value < 0 or value > 0xfffffffffffffffe:
        raise OverflowError('value out of range')
    os.write(fd, int(value).to_bytes(8, sys.byteorder))


# ---- things a Linux box with a FAT32 root answers with an error ---------------------------------
# FAT has no links, special files, extended attributes, ...  These functions fail with the errno
# (and message) Linux gives on a vfat mount, so scripts see the same exceptions as on a PC.
import errno as _errno

_MSG = {
    'EPERM': 'Operation not permitted', 'ENOENT': 'No such file or directory',
    'EEXIST': 'File exists', 'EINVAL': 'Invalid argument', 'ENOTSUP': 'Operation not supported',
    'ENOSYS': 'Function not implemented', 'ENOTTY': 'Inappropriate ioctl for device',
    'ESRCH': 'No such process', 'EBADF': 'Bad file descriptor',
}


def _fail(name, *files):
    """Raise OSError(errno.<name>, <Linux message>, file, None, file2) (a subclass such as
    PermissionError is picked by the errno, like in C)."""
    code = getattr(_errno, name)
    args = [code, _MSG[name]]
    if files:
        args += [files[0], None] + list(files[1:2])
    raise OSError(*args)


def _exists(path, follow=True):
    try:
        os.stat(path)
        return True
    except OSError:
        return False


def _fspath(p):
    return os.fsdecode(os.fspath(p)) if not isinstance(p, int) else p


# hard and symbolic links (the os functions of the same name are redirected here at start-up)
def fs_link(src, dst, *, src_dir_fd=None, dst_dir_fd=None, follow_symlinks=True):
    if not _exists(src):
        _fail('ENOENT', src, dst)
    if _exists(dst):
        _fail('EEXIST', src, dst)
    _fail('EPERM', src, dst)          # vfat: "ln: failed to create hard link: Operation not permitted"


def fs_symlink(src, dst, target_is_directory=False, *, dir_fd=None):
    if _exists(dst):
        _fail('EEXIST', src, dst)
    _fail('EPERM', src, dst)          # vfat does not support symbolic links


def fs_readlink(path, *, dir_fd=None):
    if not _exists(path):
        _fail('ENOENT', path)
    _fail('EINVAL', path)             # not a symbolic link


@_export
def mkfifo(path, mode=0o666, *, dir_fd=None):
    if _exists(path):
        _fail('EEXIST', path)
    _fail('EPERM', path)


@_export
def mknod(path, mode=0o600, device=0, *, dir_fd=None):
    if _exists(path):
        _fail('EEXIST', path)
    if (mode & 0o170000) in (0, 0o100000):      # a plain file is allowed everywhere
        os.close(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, mode & 0o7777))
        return
    _fail('EPERM', path)


# extended attributes: not supported by vfat
EXPORTS.update({'XATTR_CREATE': 1, 'XATTR_REPLACE': 2, 'XATTR_SIZE_MAX': 65536})


def _xattr(path, attr):
    if not isinstance(path, int) and not _exists(path):
        _fail('ENOENT', path)
    _fail('ENOTSUP', path)


@_export
def getxattr(path, attribute, *, follow_symlinks=True):
    _xattr(path, attribute)


@_export
def setxattr(path, attribute, value, flags=0, *, follow_symlinks=True):
    _xattr(path, attribute)


@_export
def removexattr(path, attribute, *, follow_symlinks=True):
    _xattr(path, attribute)


@_export
def listxattr(path=None, *, follow_symlinks=True):
    _xattr('.' if path is None else path, None)


# splice: Linux needs a pipe on one side, else EINVAL
@_export
def splice(src, dst, count, offset_src=None, offset_dst=None, flags=0):
    import stat
    s, d = os.fstat(src), os.fstat(dst)
    if not (stat.S_ISFIFO(s.st_mode) or stat.S_ISFIFO(d.st_mode)):
        _fail('EINVAL')
    if offset_src is not None and stat.S_ISFIFO(s.st_mode) or offset_dst is not None and stat.S_ISFIFO(d.st_mode):
        raise OSError(29, 'Illegal seek')                # ESPIPE
    return _copy(dst, src, count, offset_src, offset_dst)


# pseudo terminals: there is no /dev/ptmx
@_export
def openpty():
    _fail('ENOENT', '/dev/ptmx')


@_export
def posix_openpt(oflag, /):
    _fail('ENOENT', '/dev/ptmx')


@_export
def forkpty():
    _fail('ENOENT', '/dev/ptmx')


@_export
def grantpt(fd, /):
    os.fstat(fd)
    _fail('ENOTTY')


@_export
def unlockpt(fd, /):
    os.fstat(fd)
    _fail('ENOTTY')


@_export
def ptsname(fd, /):
    os.fstat(fd)
    _fail('ENOTTY')


# namespaces / pidfd / timerfd: refused like a kernel without the feature
EXPORTS.update({
    'CLONE_VM': 0x100, 'CLONE_FS': 0x200, 'CLONE_FILES': 0x400, 'CLONE_SIGHAND': 0x800,
    'CLONE_THREAD': 0x10000, 'CLONE_NEWNS': 0x20000, 'CLONE_SYSVSEM': 0x40000,
    'CLONE_NEWTIME': 0x80, 'CLONE_NEWCGROUP': 0x2000000, 'CLONE_NEWUTS': 0x4000000,
    'CLONE_NEWIPC': 0x8000000, 'CLONE_NEWUSER': 0x10000000, 'CLONE_NEWPID': 0x20000000,
    'CLONE_NEWNET': 0x40000000,
    'PIDFD_NONBLOCK': 0x800, 'P_PIDFD': 3,
    'TFD_CLOEXEC': 0x80000, 'TFD_NONBLOCK': 0x800, 'TFD_TIMER_ABSTIME': 1,
    'TFD_TIMER_CANCEL_ON_SET': 2,
    # open() flags without a meaning here (Linux values)
    'O_NOATIME': 0x40000, 'O_PATH': 0x200000, 'O_TMPFILE': 0x410000,
})


@_export
def unshare(flags):
    _fail('EPERM')                      # needs CAP_SYS_ADMIN, the Wii user is not root


@_export
def setns(fd, nstype=0):
    os.fstat(fd)
    _fail('EINVAL')


@_export
def pidfd_open(pid, flags=0):
    # Like a kernel before Linux 5.3.  Nothing else may happen here: subprocess calls this at import
    # time (_can_use_pidfd_open) and only needs an OSError; os.kill() would import _wii_proc.
    _fail('ENOSYS')


@_export
def timerfd_create(clockid, /, *, flags=0):
    _fail('ENOSYS')


def _tfd(fd):
    os.fstat(fd)
    _fail('EINVAL')                     # not a timer descriptor


@_export
def timerfd_settime(fd, /, *, flags=0, initial=0.0, interval=0.0):
    _tfd(fd)


@_export
def timerfd_settime_ns(fd, /, *, flags=0, initial=0, interval=0):
    _tfd(fd)


@_export
def timerfd_gettime(fd, /):
    _tfd(fd)


@_export
def timerfd_gettime_ns(fd, /):
    _tfd(fd)
