"""Wii process layer: subprocess / os.system without fork() and exec().

The Wii (libogc) has no processes.  This module emulates them inside the one
running interpreter:

  * "python ..."            -> runs in a *sub-interpreter* (own sys.modules,
                               own sys.argv/stdio) on a worker thread.
  * <prefix>/bin/<name>     -> .py scripts and "#!" scripts (python / sh).
                               ELF binaries are reserved for a native spawn
                               loader (see _run_elf).
  * built-in commands       -> echo, ls, cat, cp, grep ... implemented here,
                               used when no file with that name is in bin/.
  * sh / dash / bash        -> a small built-in shell (; && || | > >> < 2>&1,
                               $VARS, globbing, cd/export/exit).

Streams are in-memory pipes.  Child threads must never touch the terminal/GX
(see memory note), so output that is *inherited* from the parent is queued and
written by the main thread whenever it calls wait()/poll()/communicate()/
os.system().  Limits: cwd and os.environ are process-global (they are applied
for the lifetime of a child and restored afterwards); kill() is cooperative.
"""
import sys
import os
import io
import re
import errno
import time
import threading
import collections
import weakref

PIPE = -1
STDOUT = -2
DEVNULL = -3

_wt = None


def _log(msg):
    """Durable one-line trace to {sd,usb}:/python-trace.log (crash-safe).

    Every call opens/appends/closes the file on the card, so after a crash the
    last line shows how far the process layer got.  Never raises."""
    global _wt
    try:
        if _wt is None:
            import wiitools
            _wt = wiitools
        _wt.log(msg)
    except Exception:
        pass


def trace(on=True):
    """Log every Python function call (all threads) to the durable trace log.

    Very slow (one SD write per call) - only for hunting a crash: the last
    "py>" line in python-trace.log is the last Python function that was entered.
    Does not trace inside sub-interpreters (their own sys.setprofile).
    """
    def prof(frame, event, arg):
        if event == "call":
            co = frame.f_code
            _log("py> %s:%d %s" % (co.co_filename.rsplit("/", 1)[-1],
                                   frame.f_lineno, co.co_name))
    if on:
        threading.setprofile(prof)
        sys.setprofile(prof)
        _log("trace: ON")
    else:
        threading.setprofile(None)
        sys.setprofile(None)
        _log("trace: OFF")


_pid_lock = threading.Lock()
_next_pid = [100]
# pid -> Proc, for os.kill()/os.waitpid().  _procs is weak (a Popen that is
# garbage collected just disappears); _owned keeps the children started by
# os.spawn*(P_NOWAIT) alive until somebody waits for them.  Both are per
# interpreter: a child can only see the processes it started itself.
_procs = weakref.WeakValueDictionary()
_owned = {}
_ctx_lock = threading.RLock()
_inherit = collections.deque()      # (fd, bytes) written by child threads


def bin_dirs():
    """Directories searched for commands: {dev}:/python/bin."""
    return [sys.prefix + "/bin"]


# ------------------------------------------------------------------ streams --
class _Buf:
    def __init__(self):
        self.cv = threading.Condition()
        self.data = bytearray()
        self.wclosed = False
        self.rclosed = False


class _PipeR(io.RawIOBase):
    def __init__(self, buf):
        io.RawIOBase.__init__(self)
        self._b = buf

    def readable(self):
        return True

    def readinto(self, mv):
        b = self._b
        with b.cv:
            while not b.data and not b.wclosed:
                b.cv.wait(0.05)
            n = min(len(mv), len(b.data))
            mv[:n] = b.data[:n]
            del b.data[:n]
            return n

    def close(self):
        self._b.rclosed = True
        io.RawIOBase.close(self)


class _PipeW(io.RawIOBase):
    def __init__(self, buf):
        io.RawIOBase.__init__(self)
        self._b = buf

    def writable(self):
        return True

    def write(self, data):
        b = self._b
        if b.rclosed:
            raise BrokenPipeError(errno.EPIPE, "Broken pipe")
        with b.cv:
            b.data += bytes(data)
            b.cv.notify_all()
        return len(data)

    def close(self):
        if not self.closed:
            with self._b.cv:
                self._b.wclosed = True
                self._b.cv.notify_all()
        io.RawIOBase.close(self)


def make_pipe():
    """Like os.pipe(), but in memory: returns (reader, writer)."""
    b = _Buf()
    return _PipeR(b), _PipeW(b)


class _Null:
    def read(self, n=-1):
        return b""

    def write(self, data):
        return len(data)

    def close(self):
        pass


class _Inherit:
    """Output that goes to the parent's stdout/stderr (drained by main thread)."""
    def __init__(self, fd):
        self.fd = fd

    def write(self, data):
        _inherit.append((self.fd, bytes(data)))
        return len(data)

    def read(self, n=-1):
        return b""

    def close(self):
        pass


class _FileEnd:
    """Adapter for a user supplied file object / fd; never closes it."""
    def __init__(self, f):
        if isinstance(f, int):
            f = io.FileIO(f, "r+", closefd=False)
        self.f = getattr(f, "buffer", f)
        self.text = isinstance(f, io.TextIOBase) and self.f is f

    def write(self, data):
        if self.text:
            self.f.write(bytes(data).decode("utf-8", "replace"))
        else:
            self.f.write(bytes(data))
        return len(data)

    def read(self, n=-1):
        d = self.f.read(n)
        return d.encode() if isinstance(d, str) else d

    def close(self):
        try:
            self.f.flush()
        except Exception:
            pass


class _Guard:
    """Raises BrokenPipeError once the owning process was killed."""
    def __init__(self, sink, proc):
        self._s = sink
        self._p = proc

    def write(self, data):
        if self._p._killed:
            raise BrokenPipeError(errno.EPIPE, "killed")
        return self._s.write(data)

    def read(self, n=-1):
        return self._s.read(n)

    def close(self):
        self._s.close()


def _drain():
    """Write queued inherited child output (main thread only)."""
    if threading.current_thread() is not threading.main_thread():
        return
    while True:
        try:
            fd, data = _inherit.popleft()
        except IndexError:
            break
        s = sys.stdout if fd == 1 else sys.stderr
        try:
            s.write(data.decode("utf-8", "replace"))
            s.flush()
        except Exception:
            pass


try:
    import atexit
    atexit.register(_drain)
except Exception:
    pass


def _w(sink, text):
    sink.write(text.encode("utf-8", "replace"))


# ---------------------------------------------------------------- processes --
class _Ctx:
    """Apply cwd/env for the lifetime of a child and ALWAYS restore them.

    cwd and os.environ are process-global on the Wii, so a child that does
    os.chdir() or modifies os.environ (or `cd x` in a shell) would otherwise
    change the parent's cwd/env for good - a real process cannot do that.  The
    values at start are saved and put back when the child ends, even if it
    changed them itself.  (Children running at the same time share the state:
    a restore happens when each of them ends.)"""
    def __init__(self, env, cwd):
        self.env, self.cwd = env, cwd

    def __enter__(self):
        with _ctx_lock:
            try:
                self.oldcwd = os.getcwd()
            except OSError:
                self.oldcwd = None
            self.oldenv = dict(os.environ)
            if self.cwd:
                os.chdir(self.cwd)
            if self.env is not None:
                os.environ.clear()
                os.environ.update(self.env)

    def __exit__(self, *a):
        with _ctx_lock:
            if dict(os.environ) != self.oldenv:
                os.environ.clear()
                os.environ.update(self.oldenv)
            if self.oldcwd is not None:
                try:
                    if os.getcwd() != self.oldcwd:
                        os.chdir(self.oldcwd)
                except OSError:
                    pass


_cur = threading.local()     # .proc = the Proc whose thread this is


def _is_killed():
    """True if the process running on the calling thread was killed.  Long
    running built-ins (sleep, the shell) poll this to end promptly."""
    p = getattr(_cur, "proc", None)
    return bool(p is not None and p._killed)


def _adopt(child):
    """Register `child` as a child of the calling process, so kill() reaches it
    (e.g. the commands of a shell pipeline).  Kills it at once if we are dead."""
    p = getattr(_cur, "proc", None)
    if p is not None:
        p.children.append(child)
        if p._killed:
            child.kill(p._kill_sig)


def _helper_thread(target, args=()):
    """A daemon thread where the interpreter allows it.  A sub-interpreter made
    with the 'isolated' config refuses daemon threads ("daemon threads are
    disabled in this (sub)interpreter"), and a child that starts children is
    exactly that, so fall back to a normal thread there."""
    try:
        return threading.Thread(target=target, args=args, daemon=True)
    except RuntimeError:
        return threading.Thread(target=target, args=args)


class Proc:
    def __init__(self, argv, runner, stdin, stdout, stderr, env, cwd):
        with _pid_lock:
            _next_pid[0] += 1
            self.pid = _next_pid[0]
        _procs[self.pid] = self
        self._waited = False
        self.argv = argv
        self.returncode = None
        self.done = threading.Event()
        self.children = []
        self._killed = False
        self._kill_sig = 9
        self._runner = runner
        self._in = stdin
        self._out = _Guard(stdout, self)
        self._err = _Guard(stderr, self)
        self._env, self._cwd = env, cwd
        self._t = threading.Thread(target=self._main)
        self._t.start()

    def _main(self):
        code = 1
        _cur.proc = self
        _log("proc %d start: %s" % (self.pid, " ".join(self.argv)[:120]))
        try:
            with _Ctx(self._env, self._cwd):
                code = self._runner(self.argv, self._in, self._out, self._err)
            if code is None:
                code = 0
        except SystemExit as e:
            c = e.code
            code = 0 if c is None else (c if isinstance(c, int) else 1)
        except BrokenPipeError:
            code = 141
        except BaseException as e:
            try:
                import traceback
                _w(self._err._s, traceback.format_exc())
            except Exception:
                pass
            code = 1
        finally:
            if self._killed:
                code = -self._kill_sig
            self.returncode = code
            _log("proc %d exit rc=%s" % (self.pid, code))
            for s in (self._out._s, self._err._s):
                try:
                    s.close()
                except Exception:
                    pass
            self.done.set()

    def kill(self, sig=9):
        """Kill this process and everything it started.  The runner of the
        process (python child / ELF program / shell / built-in) notices the flag
        and stops; the exit status becomes -sig."""
        if not self._killed:
            _log("proc %d: kill(%d) requested" % (self.pid, sig))
        self._killed = True
        self._kill_sig = sig
        for c in list(self.children):
            c.kill(sig)

    def _reap(self):
        # On the Wii nothing frees the stack of a thread that is not joined
        # (libogc has no pthread_detach), so join it as soon as it is finished.
        self._waited = True          # waitpid() of this pid: ECHILD from now on
        t, self._t = self._t, None
        if t is not None and t is not threading.current_thread():
            t.join(2.0)

    def wait(self, timeout=None):
        end = None if timeout is None else time.monotonic() + timeout
        while not self.done.wait(0.02):
            _drain()
            if end is not None and time.monotonic() >= end:
                return None
        _drain()
        self._reap()
        return self.returncode


def spawn(argv, stdin=None, stdout=None, stderr=None, env=None, cwd=None):
    """Start a "process"; raises OSError if the command cannot be found."""
    runner = _resolve(list(argv), cwd)
    return Proc(list(argv), runner,
                stdin if stdin is not None else _Null(),
                stdout if stdout is not None else _Inherit(1),
                stderr if stderr is not None else _Inherit(2), env, cwd)


def system(cmd):
    """os.system(): run `cmd` through the built-in shell, return wait status."""
    p = spawn(["sh", "-c", cmd])
    rc = p.wait()
    return ((rc & 0xff) << 8) if rc >= 0 else ((-rc) & 0x7f)


# ------------------------------------------------ os.kill / waitpid / spawn* --
# Installed (as lazy wrappers) by the start-up patches in Python/pylifecycle.c.
# The pid is Proc.pid (the same number Popen.pid and the trace log show).
def _wait_status(rc):
    """Exit code / -signal -> POSIX wait status."""
    return ((rc & 0xff) << 8) if rc >= 0 else ((-rc) & 0x7f)


def _find_proc(pid):
    return _owned.get(pid) or _procs.get(pid)


def os_kill(pid, sig):
    sig = int(sig)
    if pid == os.getpid():
        if sig:
            import signal
            signal.raise_signal(sig)
        return
    if pid <= 0:
        raise OSError(errno.ENOSYS, "process groups are not supported on the Wii")
    global _wt
    try:                                   # children made by the real os.fork()
        if _wt is None:
            import wiitools
            _wt = wiitools
        if _wt.fork_available() and _wt.fork_kill(pid, sig):
            return
    except AttributeError:
        pass
    p = _find_proc(pid)
    if p is None or p._waited:
        raise ProcessLookupError(errno.ESRCH, os.strerror(errno.ESRCH))
    if sig and not p.done.is_set():
        p.kill(sig)


def _fork_wait(pid):
    """Children made by the real os.fork() (dlfcn/wii_fork.c), never blocks.
    None: the caller has no such child; (0, 0): they all still run; else (pid, status)."""
    global _wt
    try:
        if _wt is None:
            import wiitools
            _wt = wiitools
        if not _wt.fork_available():
            return None
        return _wt.fork_wait(pid if pid > 0 else -1, True)
    except Exception:
        return None


def os_waitpid(pid, options=0):
    nohang = bool(options & 1)             # WNOHANG
    while True:
        fr = _fork_wait(pid)
        if fr is not None and fr[0]:
            return fr
        if pid > 0:
            p = _find_proc(pid)
            cands = [p] if p is not None and not p._waited else []
        else:                              # -1 / 0 / <-1: any child
            cands = {}
            for q in list(_owned.values()) + list(_procs.values()):
                if not q._waited:
                    cands[q.pid] = q
            cands = list(cands.values())
        if not cands:
            if fr is not None:             # forked children exist, none has ended yet
                if nohang:
                    return 0, 0
                time.sleep(0.01)
                continue
            raise ChildProcessError(errno.ECHILD, os.strerror(errno.ECHILD))
        for p in cands:
            if p.done.is_set():
                p.wait()                   # drains output, joins the thread
                _owned.pop(p.pid, None)
                return p.pid, _wait_status(p.returncode)
        _drain()
        if nohang:
            return 0, 0
        if len(cands) == 1:
            cands[0].done.wait(0.02)
        else:
            time.sleep(0.02)


def os_wait():
    return os_waitpid(-1, 0)


def os_spawnve(mode, file, args, env=None):
    if mode not in (0, 1):                 # P_WAIT, P_NOWAIT(O)
        raise OSError(errno.ENOSYS, "only P_WAIT and P_NOWAIT are supported")
    argv = [os.fsdecode(a) for a in args]
    if file:
        file = os.fsdecode(file)
        if argv:
            argv[0] = file
        else:
            argv = [file]
    if not argv or not argv[0]:
        raise ValueError("spawn: argv must not be empty")
    if env is not None:
        env = {os.fsdecode(k): os.fsdecode(v) for k, v in env.items()}
    p = spawn(argv, env=env)
    if mode == 0:
        rc = p.wait()
        return rc                          # exit code, or -signal
    _owned[p.pid] = p
    return p.pid


def os_spawnv(mode, file, args):
    return os_spawnve(mode, file, args, None)


os_spawnvp = os_spawnv                      # a bare name is looked up by _resolve
os_spawnvpe = os_spawnve


def os_spawnl(mode, file, *args):
    return os_spawnve(mode, file, args, None)


def os_spawnle(mode, file, *args):
    return os_spawnve(mode, file, args[:-1], args[-1])


os_spawnlp = os_spawnl
os_spawnlpe = os_spawnle


# os.exec*(): "replace the current process".  There is no process image to
# replace, so run the program as a child, wait for it and end the CURRENT process
# with its exit status (SystemExit: in a python child that ends only the child,
# in the main program it ends the script).  It never returns, like the real one;
# a program that cannot be found raises OSError first, also like the real one.
def os_execve(file, args, env=None):
    if not args:
        raise ValueError("execv() arg 2 must not be empty")
    for f in (sys.stdout, sys.stderr):
        try:
            f.flush()
        except Exception:
            pass
    rc = os_spawnve(0, file, args, env)
    raise SystemExit(rc if rc >= 0 else 128 + (-rc))


def os_execv(file, args):
    os_execve(file, args, None)


os_execvp = os_execv
os_execvpe = os_execve


def os_execl(file, *args):
    os_execve(file, args, None)


def os_execle(file, *args):
    os_execve(file, args[:-1], args[-1])


os_execlp = os_execl
os_execlpe = os_execle


# ---------------------------------------------------------------- resolving --
_SHELLS = ("sh", "dash", "bash", "ash")


def _resolve(argv, cwd=None):
    if not argv or not argv[0]:
        raise FileNotFoundError(errno.ENOENT, "No such file or directory", "")
    name = argv[0]
    base = os.path.basename(name)
    if base.startswith("python") or name == sys.executable:
        return _py_runner(argv[1:])
    if "/" in name or ":" in name:
        p = name
        if cwd and not _is_abs(p):
            p = cwd.rstrip("/") + "/" + p
        if os.path.isfile(p):
            return _file_runner(p, argv)
        search = base                       # /bin/ls -> bin/ls or builtin ls
    else:
        search = name
    for d in bin_dirs():
        for ext in ("", ".elf", ".py", ".sh"):
            p = d + "/" + search + ext
            if os.path.isfile(p):
                return _file_runner(p, argv)
    if search in _SHELLS:
        return _sh_runner
    fn = BUILTINS.get(search)
    if fn is not None:
        return lambda a, i, o, e: fn(a, i, o, e)
    raise FileNotFoundError(errno.ENOENT, "No such file or directory", name)


def _is_abs(p):
    return p.startswith("/") or (":/" in p[:8])


def _file_runner(path, argv):
    with open(path, "rb") as f:
        head = f.read(160)
    if head[:4] == b"\x7fELF":
        return _run_elf(path)
    if head[:2] == b"#!":
        line = head[2:].split(b"\n", 1)[0].decode("utf-8", "replace")
        if "python" in line:
            return _py_runner([path] + argv[1:])
        if "sh" in line:
            return _script_runner(path)
        raise OSError(errno.ENOEXEC, "Exec format error", path)
    if path.endswith(".py"):
        return _py_runner([path] + argv[1:])
    return _script_runner(path)


def _run_elf(path):
    """Run a PPC-ELF program (.so exporting main) via wiitools.elf_*.

    The program's stdout/stderr go to C ring buffers (its newlib streams are
    redirected, see dlfcn/wii_spawn.c); this runner pumps them into the Python
    sinks (pipe / inherit / file), exactly like stdout=PIPE / None in Python.
    """
    try:
        import wiitools
    except ImportError:
        wiitools = None
    if wiitools is None or not hasattr(wiitools, "elf_start"):
        raise OSError(errno.ENOEXEC, "ELF programs need wiitools.elf_start", path)

    def run(argv, stdin, stdout, stderr):
        try:
            _log("elf-runner: elf_start %s" % path)
            h = wiitools.elf_start(path, list(argv))
            _log("elf-runner: started handle %d" % h)
        except OSError as ex:
            _w(stderr, "%s: %s\n" % (argv[0], ex))
            return 126
        lk = threading.Lock()
        state = {"closed": False}

        def feed():
            # stdin source -> program stdin (non-blocking writes, retry when full)
            try:
                while True:
                    d = stdin.read(4096)
                    if not d:
                        break
                    d = bytes(d)
                    while d:
                        with lk:
                            if state["closed"]:
                                return
                            n = wiitools.elf_stdin_write(h, d)
                        if n < 0:
                            return
                        d = d[n:]
                        if n == 0:
                            time.sleep(0.005)
            except Exception:
                pass
            finally:
                with lk:
                    if not state["closed"]:
                        try:
                            wiitools.elf_stdin_close(h)
                        except Exception:
                            pass
        feeder = _helper_thread(feed)
        feeder.start()

        eof = {1: False, 2: False}
        sinks = {1: stdout, 2: stderr}
        status = None
        try:
            while True:
                busy = False
                for fd in (1, 2):
                    if eof[fd]:
                        continue
                    d = wiitools.elf_read(h, fd, 4096)
                    if d is None:
                        eof[fd] = True
                    elif d:
                        try:
                            sinks[fd].write(d)
                        except BrokenPipeError:
                            pass            # killed: discard the rest of the output
                        busy = True
                if eof[1] and eof[2]:
                    while status is None:
                        status = wiitools.elf_poll(h)
                        if status is None:
                            time.sleep(0.002)
                    break
                if stdout._p._killed:
                    # 1) polite: the program ends at its next stdio access (also
                    #    when blocked in I/O).  2) after 1 s: park its thread
                    #    (compute loop without I/O); its memory is leaked.
                    t0 = state.setdefault("kill_t0", time.monotonic())
                    forced = time.monotonic() - t0 > 1.0
                    if forced and "forced" not in state:
                        state["forced"] = True
                        _log("elf-runner: kill: grace period over, forcing")
                    done = wiitools.elf_kill(h, forced)
                    if not state.get("kill_logged"):
                        state["kill_logged"] = True
                        _log("elf-runner: elf_kill(force=%s) -> %s" % (forced, done))
                if not busy:
                    time.sleep(0.005)
        finally:
            if status is not None:
                with lk:
                    state["closed"] = True
                    try:
                        wiitools.elf_free(h)
                    except Exception:
                        pass
                # free the feeder thread's stack (a thread that is never joined
                # keeps it for ever); give up quickly if it is blocked in read()
                feeder.join(0.3)
        return status
    return run


def _script_runner(path):
    def run(argv, i, o, e):
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            text = f.read()
        return _Shell(path, argv[1:], i, o, e).run_text(text)
    return run


# ----------------------------------------------------- python sub-interpreter --
_CHILD = r'''
import sys, io, builtins
# kill(): the parent puts a message into qkill; the child ends (SystemExit(137))
# the next time it writes to stdout/stderr or reads stdin.
_dead = False
def _check():
    global _dead
    if not _dead:
        try:
            qkill.get(False)
            _dead = True
        except Exception:
            pass
    if _dead:
        raise SystemExit(137)
class _BOut:
    def __init__(s, tag): s.tag = tag
    def write(s, b):
        _check()
        qout.put((s.tag, bytes(b))); return len(b)
    def flush(s): pass
class _Out(io.TextIOBase):
    encoding = "utf-8"; errors = "replace"
    def __init__(s, tag):
        s.tag = tag; s.buffer = _BOut(tag.upper())
    def writable(s): return True
    def isatty(s): return False
    def write(s, t):
        _check()
        if t: qout.put((s.tag, t))
        return len(t)
    def flush(s): pass
class _In(io.TextIOBase):
    encoding = "utf-8"
    def __init__(s): s.buf = b""; s.eof = False
    def readable(s): return True
    def isatty(s): return False
    def _fill(s):
        _check()
        if s.eof: return False
        c = qin.get()
        _check()
        if c is None:
            s.eof = True; return False
        s.buf += c; return True
    def readline(s, size=-1):
        while b"\n" not in s.buf and s._fill(): pass
        i = s.buf.find(b"\n")
        i = len(s.buf) if i < 0 else i + 1
        line, s.buf = s.buf[:i], s.buf[i:]
        return line.decode("utf-8", "replace")
    def read(s, n=-1):
        if n is None or n < 0:
            while s._fill(): pass
            d, s.buf = s.buf, b""
        else:
            while len(s.buf) < n and s._fill(): pass
            d, s.buf = s.buf[:n], s.buf[n:]
        return d.decode("utf-8", "replace")
sys.stdout = _Out("o"); sys.stderr = _Out("e"); sys.stdin = _In()
sys.argv = list(wii_argv)
# exit()/quit() come from the `site` module; make sure they exist in this
# interpreter so a script ending in exit(0) returns 0 instead of a NameError.
def _quit(code=None): raise SystemExit(code)
if not hasattr(builtins, "exit"): builtins.exit = _quit
if not hasattr(builtins, "quit"): builtins.quit = _quit
# The Wii startup patches (abspath/isabs for 'sd:/', uname, umask, chmod,
# replace, os.system, ...) were applied to the MAIN interpreter only; a
# sub-interpreter has fresh os/posixpath/importlib.  Apply them here too, or e.g.
# runpy.run_path('sd:/x.py') fails with 'sd:/sd:/x.py'.
if wii_patch_src:
    try:
        exec(compile(wii_patch_src, "<wii-patches>", "exec"),
             {"__name__": "__wii_patches__"})
    except BaseException:
        import traceback
        traceback.print_exc()
# os.getpid()/os.getppid() of this child (see the patches: os._wii_ids)
try:
    import os as _o2
    _o2._wii_ids[:] = [wii_pid, wii_ppid]
except Exception:
    pass
# os._exit() and os.abort() would end the WHOLE Wii (libc _exit / abort, not just
# this child).  A child must only be able to end itself: turn them into SystemExit.
try:
    import os as _os
    def _child_exit(code=0):
        raise SystemExit(code)
    _os._exit = _child_exit
    _os.abort = lambda: _child_exit(134)
except Exception:
    pass
_code = 0
try:
    if wii_mode == "code":
        exec(compile(wii_target, "<string>", "exec"), {"__name__": "__main__"})
    elif wii_mode == "module":
        import runpy
        runpy.run_module(wii_target, run_name="__main__", alter_sys=True)
    else:
        # Like "python script.py": read + exec the file directly.  runpy.run_path
        # is avoided on purpose (heavy imports / path-hook probing that fails on
        # sd:/ paths inside a sub-interpreter).
        import os
        with open(wii_target, "rb") as _f:
            _src = _f.read()
        sys.path.insert(0, os.path.dirname(wii_target) or ".")
        exec(compile(_src, wii_target, "exec"),
             {"__name__": "__main__", "__file__": wii_target})
except SystemExit as _e:
    _c = _e.code
    if _c is None: _code = 0
    elif isinstance(_c, int): _code = _c
    else:
        sys.stderr.write(str(_c) + "\n"); _code = 1
except BaseException:
    import traceback
    traceback.print_exc(); _code = 1
# A real "python" process does not end while threads started by the threading
# module are still running: wait for them here, BEFORE reporting the exit code,
# so the parent sees the child as running until then (and subprocess.run(timeout)
# can kill it).  Otherwise the later interpreter close() would block on them.
try:
    _t = sys.modules.get("threading")
    if _t is not None:
        _t._shutdown()
except BaseException:
    pass
qout.put(("x", _code))
'''


def _parse_py_args(args):
    """python [-u -B -O ...] (-c code | -m mod | script) [args]"""
    i = 0
    while i < len(args) and args[i].startswith("-") and args[i] not in ("-c", "-m", "-"):
        i += 1
    if i >= len(args):
        raise OSError(errno.ENOEXEC, "interactive python is not supported here", "python")
    if args[i] == "-c":
        return "code", args[i + 1], ["-c"] + args[i + 2:]
    if args[i] == "-m":
        return "module", args[i + 1], [args[i + 1]] + args[i + 2:]
    return "file", args[i], args[i:]


def _feed_stdin(src, qin):
    try:
        while True:
            d = src.read(4096)
            if not d:
                break
            qin.put(bytes(d))
    except Exception:
        pass
    try:
        qin.put(None)
    except Exception:
        pass


def _py_runner(pyargs):
    mode, target, argv = _parse_py_args(list(pyargs))

    def run(_argv, stdin, stdout, stderr):
        import concurrent.interpreters as ci
        _log("py-child: creating sub-interpreter for %s %s" % (mode, target[:80]))
        interp = ci.create()
        _log("py-child: sub-interpreter created")
        qout = ci.create_queue()
        qin = ci.create_queue()
        qkill = ci.create_queue()
        interp.prepare_main(qin=qin, qout=qout, qkill=qkill, wii_argv=tuple(argv),
                            wii_mode=mode, wii_target=target,
                            wii_pid=stdout._p.pid, wii_ppid=os.getpid(),
                            # the Wii startup patches (pylifecycle.c) for the child
                            wii_patch_src=getattr(sys, "_wii_patch_src", ""))
        feeder = _helper_thread(_feed_stdin, (stdin, qin))
        feeder.start()
        state = {"lwp": None}

        def go():
            try:
                try:
                    import wiitools
                    state["lwp"] = wiitools.lwp_self()   # for a forced kill
                    # LWP scale: 127 = highest, 0 = lowest.  Python threads
                    # (pthread_create) run at the LOWEST level, LWP 0, so 0 is
                    # the most we can give: the child then only time-slices with
                    # them instead of outranking (and starving) them.  Any
                    # higher value froze the whole system on a busy loop.
                    wiitools.lwp_set_priority(0)
                except Exception:
                    pass
                interp.exec(_CHILD)
            except BaseException as ex:
                qout.put(("e", "%s\n" % (ex,)))
                qout.put(("x", 1))
        # daemon: a force-stopped (suspended) thread must not block interpreter exit
        th = _helper_thread(go)
        th.start()

        def put(sink, data):
            try:
                sink.write(data)
            except BrokenPipeError:
                pass                         # killed: discard remaining output

        code = 1
        kill_t0 = None
        while True:
            if stdout._p._killed:
                if kill_t0 is None:
                    # 1) polite: the child ends (SystemExit 137) at its next
                    #    stdout/stderr write or stdin read.
                    kill_t0 = time.monotonic()
                    _log("py-child: kill requested")
                    try:
                        qkill.put(True)
                        qin.put(None)
                    except Exception:
                        pass
                elif time.monotonic() - kill_t0 > 1.5:
                    # 2) runaway (never writes / reads): park its thread.  It runs
                    #    in its own sub-interpreter (own GIL), the rest keeps going;
                    #    the interpreter is leaked on purpose.
                    _log("py-child: kill: grace period over, suspending its thread")
                    try:
                        import wiitools
                        if state["lwp"]:
                            wiitools.lwp_suspend(state["lwp"])
                    except Exception:
                        pass
                    # The parked thread still holds this interpreter's own GIL and
                    # lives in its thread list: Py_Finalize() would later wait for
                    # that GIL forever (and warn about "remaining subinterpreters").
                    # End the interpreter NOW, properly: park all its threads,
                    # release its GIL for the parked holder, Py_EndInterpreter().
                    try:
                        import wiitools
                        n = wiitools.reclaim_interp(interp.id)
                        _log("py-child: sub-interpreter ended after a forced "
                             "stop (%d thread(s) parked)" % n)
                    except Exception as ex:
                        _log("py-child: reclaim_interp FAILED: %r - Py_Finalize "
                             "will hang on this interpreter" % (ex,))
                    return -9
            try:
                tag, val = qout.get_nowait()
            except ci.QueueEmpty:
                # Do NOT use qout.get(timeout=...): Queue.get() does
                # int(timeout), so 0.1 becomes 0 and the loop would spin without
                # sleeping.  That starves the child thread, which runs at the
                # lowest priority (no time slicing) -> the system hangs.
                time.sleep(0.01)
                continue
            if tag == "o":
                put(stdout, val.encode("utf-8", "replace"))
            elif tag == "O":
                put(stdout, val)
            elif tag == "e":
                put(stderr, val.encode("utf-8", "replace"))
            elif tag == "E":
                put(stderr, val)
            elif tag == "x":
                code = val
                break
        th.join()
        feeder.join(0.3)        # see _run_elf: only a joined thread frees its stack
        try:
            interp.close()
        except Exception:
            pass
        return code
    return run


# ----------------------------------------------------------------- built-ins --
def _files(i, argv, o, e, name):
    """Yield (label, bytes) for the file operands, or stdin if none."""
    if not argv:
        yield "-", i.read()
        return
    for a in argv:
        try:
            with open(a, "rb") as f:
                yield a, f.read()
        except OSError as ex:
            _w(e, "%s: %s: %s\n" % (name, a, ex.strerror or ex))


def b_echo(a, i, o, e):
    args = a[1:]
    nl = True
    if args and args[0] == "-n":
        nl = False
        args = args[1:]
    _w(o, " ".join(args) + ("\n" if nl else ""))
    return 0


def b_cat(a, i, o, e):
    for _, d in _files(i, a[1:], o, e, "cat"):
        o.write(d)
    return 0


def b_pwd(a, i, o, e):
    _w(o, os.getcwd() + "\n")
    return 0


def b_ls(a, i, o, e):
    flags = "".join(x[1:] for x in a[1:] if x.startswith("-") and len(x) > 1)
    paths = [x for x in a[1:] if not x.startswith("-")] or ["."]
    rc = 0
    for p in paths:
        try:
            if os.path.isdir(p):
                names = sorted(os.listdir(p))
                if "a" not in flags:
                    names = [n for n in names if not n.startswith(".")]
                if len(paths) > 1:
                    _w(o, p + ":\n")
                base = p
            else:
                names, base = [p], ""
            for n in names:
                full = (base.rstrip("/") + "/" + n) if base else n
                if "l" in flags:
                    st = os.stat(full)
                    kind = "d" if os.path.isdir(full) else "-"
                    _w(o, "%s %8d %s\n" % (kind, st.st_size, n))
                else:
                    _w(o, n + ("/" if "F" in flags and os.path.isdir(full) else "") + "\n")
        except OSError as ex:
            _w(e, "ls: %s: %s\n" % (p, ex.strerror or ex))
            rc = 1
    return rc


def b_mkdir(a, i, o, e):
    parents = "-p" in a
    rc = 0
    for p in [x for x in a[1:] if not x.startswith("-")]:
        try:
            (os.makedirs if parents else os.mkdir)(p, exist_ok=parents)
        except OSError as ex:
            _w(e, "mkdir: %s: %s\n" % (p, ex.strerror or ex))
            rc = 1
    return rc


def b_rm(a, i, o, e):
    import shutil
    rec = any(x in a for x in ("-r", "-R", "-rf", "-fr"))
    force = any(x in a for x in ("-f", "-rf", "-fr"))
    rc = 0
    for p in [x for x in a[1:] if not x.startswith("-")]:
        try:
            if os.path.isdir(p):
                if rec:
                    shutil.rmtree(p)
                else:
                    raise IsADirectoryError(errno.EISDIR, "is a directory")
            else:
                os.remove(p)
        except OSError as ex:
            if not force:
                _w(e, "rm: %s: %s\n" % (p, ex.strerror or ex))
                rc = 1
    return rc


def b_rmdir(a, i, o, e):
    rc = 0
    for p in a[1:]:
        try:
            os.rmdir(p)
        except OSError as ex:
            _w(e, "rmdir: %s: %s\n" % (p, ex.strerror or ex))
            rc = 1
    return rc


def b_cp(a, i, o, e):
    import shutil
    rec = any(x in a for x in ("-r", "-R"))
    ops = [x for x in a[1:] if not x.startswith("-")]
    if len(ops) < 2:
        _w(e, "cp: missing operand\n")
        return 1
    dst = ops[-1]
    rc = 0
    for s in ops[:-1]:
        try:
            if os.path.isdir(s):
                if not rec:
                    raise IsADirectoryError(errno.EISDIR, "is a directory (use -r)")
                shutil.copytree(s, dst + "/" + os.path.basename(s.rstrip("/"))
                                if os.path.isdir(dst) else dst)
            else:
                shutil.copyfile(s, dst + "/" + os.path.basename(s)
                                if os.path.isdir(dst) else dst)
        except OSError as ex:
            _w(e, "cp: %s: %s\n" % (s, ex.strerror or ex))
            rc = 1
    return rc


def b_mv(a, i, o, e):
    import shutil
    ops = [x for x in a[1:] if not x.startswith("-")]
    if len(ops) < 2:
        _w(e, "mv: missing operand\n")
        return 1
    dst = ops[-1]
    rc = 0
    for s in ops[:-1]:
        try:
            shutil.move(s, dst)
        except (OSError, shutil.Error) as ex:
            _w(e, "mv: %s: %s\n" % (s, ex))
            rc = 1
    return rc


def b_touch(a, i, o, e):
    for p in a[1:]:
        try:
            with open(p, "ab"):
                pass
        except OSError as ex:
            _w(e, "touch: %s: %s\n" % (p, ex.strerror or ex))
            return 1
    return 0


def _n_opt(a, default=10):
    n, rest, k = default, [], 1
    while k < len(a):
        if a[k] == "-n" and k + 1 < len(a):
            n = int(a[k + 1]); k += 2; continue
        if a[k].startswith("-n"):
            n = int(a[k][2:]); k += 1; continue
        if a[k].startswith("-") and a[k][1:].isdigit():
            n = int(a[k][1:]); k += 1; continue
        rest.append(a[k]); k += 1
    return n, rest


def b_head(a, i, o, e):
    n, rest = _n_opt(a)
    for _, d in _files(i, rest, o, e, "head"):
        o.write(b"".join(d.splitlines(True)[:n]))
    return 0


def b_tail(a, i, o, e):
    n, rest = _n_opt(a)
    for _, d in _files(i, rest, o, e, "tail"):
        o.write(b"".join(d.splitlines(True)[-n:] if n else []))
    return 0


def b_wc(a, i, o, e):
    flags = "".join(x[1:] for x in a[1:] if x.startswith("-"))
    ops = [x for x in a[1:] if not x.startswith("-")]
    for label, d in _files(i, ops, o, e, "wc"):
        cols = []
        if not flags or "l" in flags:
            cols.append(d.count(b"\n"))
        if not flags or "w" in flags:
            cols.append(len(d.split()))
        if not flags or "c" in flags:
            cols.append(len(d))
        _w(o, " ".join(str(c) for c in cols) + ("" if label == "-" else " " + label) + "\n")
    return 0


def b_grep(a, i, o, e):
    flags = "".join(x[1:] for x in a[1:] if x.startswith("-") and len(x) > 1)
    ops = [x for x in a[1:] if not (x.startswith("-") and len(x) > 1)]
    if not ops:
        _w(e, "grep: missing pattern\n")
        return 2
    pat, files = ops[0], ops[1:]
    rx = re.compile(pat, re.I if "i" in flags else 0)
    found = False
    multi = len(files) > 1
    for label, d in _files(i, files, o, e, "grep"):
        cnt = 0
        for n, line in enumerate(d.decode("utf-8", "replace").splitlines(), 1):
            hit = bool(rx.search(line)) != ("v" in flags)
            if hit:
                found = True
                cnt += 1
                if "c" not in flags:
                    pre = (label + ":" if multi else "") + (str(n) + ":" if "n" in flags else "")
                    _w(o, pre + line + "\n")
        if "c" in flags:
            _w(o, "%d\n" % cnt)
    return 0 if found else 1


def b_sort(a, i, o, e):
    rev = "-r" in a
    ops = [x for x in a[1:] if not x.startswith("-")]
    lines = []
    for _, d in _files(i, ops, o, e, "sort"):
        lines += d.decode("utf-8", "replace").splitlines()
    for l in sorted(lines, reverse=rev):
        _w(o, l + "\n")
    return 0


def b_tee(a, i, o, e):
    d = i.read()
    o.write(d)
    for p in [x for x in a[1:] if not x.startswith("-")]:
        with open(p, "ab" if "-a" in a else "wb") as f:
            f.write(d)
    return 0


def b_sleep(a, i, o, e):
    try:
        end = time.monotonic() + float(a[1])
    except (IndexError, ValueError):
        _w(e, "sleep: invalid time interval\n")
        return 1
    # sleep in short slices so kill() takes effect within ~50 ms
    while True:
        left = end - time.monotonic()
        if left <= 0 or _is_killed():
            break
        time.sleep(min(left, 0.05))
    return 0


def b_true(a, i, o, e):
    return 0


def b_false(a, i, o, e):
    return 1


def b_clear(a, i, o, e):
    _w(o, "\x1b[2J\x1b[H")
    return 0


def b_env(a, i, o, e):
    for k in sorted(os.environ):
        _w(o, "%s=%s\n" % (k, os.environ[k]))
    return 0


def b_printenv(a, i, o, e):
    if len(a) == 1:
        return b_env(a, i, o, e)
    v = os.environ.get(a[1])
    if v is None:
        return 1
    _w(o, v + "\n")
    return 0


def b_uname(a, i, o, e):
    _w(o, "Wii\n" if "-a" not in a else "Wii wii 1.0 libogc powerpc\n")
    return 0


def b_which(a, i, o, e):
    rc = 0
    for n in a[1:]:
        try:
            _resolve([n])
            _w(o, n + "\n")
        except OSError:
            rc = 1
    return rc


def b_basename(a, i, o, e):
    _w(o, os.path.basename(a[1].rstrip("/")) + "\n")
    return 0


def b_dirname(a, i, o, e):
    _w(o, (os.path.dirname(a[1].rstrip("/")) or ".") + "\n")
    return 0


def b_date(a, i, o, e):
    _w(o, time.strftime("%a %b %d %H:%M:%S %Y") + "\n")
    return 0


def b_test(a, i, o, e):
    args = a[1:]
    if a[0] == "[":
        if not args or args[-1] != "]":
            _w(e, "[: missing ]\n")
            return 2
        args = args[:-1]
    neg = False
    if args and args[0] == "!":
        neg, args = True, args[1:]
    r = False
    try:
        if len(args) == 1:
            r = args[0] != ""
        elif len(args) == 2:
            op, x = args
            r = {"-e": lambda: os.path.exists(x), "-f": lambda: os.path.isfile(x),
                 "-d": lambda: os.path.isdir(x), "-z": lambda: x == "",
                 "-n": lambda: x != "", "-s": lambda: os.path.getsize(x) > 0}[op]()
        elif len(args) == 3:
            x, op, y = args
            r = {"=": lambda: x == y, "==": lambda: x == y, "!=": lambda: x != y,
                 "-eq": lambda: int(x) == int(y), "-ne": lambda: int(x) != int(y),
                 "-lt": lambda: int(x) < int(y), "-le": lambda: int(x) <= int(y),
                 "-gt": lambda: int(x) > int(y), "-ge": lambda: int(x) >= int(y)}[op]()
    except (KeyError, ValueError, OSError):
        return 2
    return 0 if (r != neg) else 1


# Every command is a native program in {dev}:/python/bin/ now (GNU coreutils, grep, which, clear, ...);
# only the shell's own cd/export/exit are built in (see _Shell).  The b_* functions above are no longer
# used; setting WII_PY_BUILTINS=1 in the environment brings the old Python versions back as a fallback
# for commands that have no file in bin/.
BUILTINS = {} if not os.environ.get("WII_PY_BUILTINS") else {
    "echo": b_echo, "cat": b_cat, "pwd": b_pwd, "ls": b_ls, "mkdir": b_mkdir,
    "rm": b_rm, "rmdir": b_rmdir, "cp": b_cp, "mv": b_mv, "touch": b_touch,
    "head": b_head, "tail": b_tail, "wc": b_wc, "grep": b_grep, "sort": b_sort,
    "tee": b_tee, "sleep": b_sleep, "true": b_true, "false": b_false,
    "clear": b_clear, "env": b_env, "printenv": b_printenv, "uname": b_uname,
    "which": b_which, "basename": b_basename, "dirname": b_dirname,
    "date": b_date, "test": b_test, "[": b_test,
}


# ---------------------------------------------------------------- mini shell --
_VAR_RE = re.compile(r"\$(\?|\$|#|@|\*|[0-9]+|[A-Za-z_][A-Za-z0-9_]*|\{[^}]*\})")


class _Shell:
    def __init__(self, name, args, i, o, e):
        self.name, self.args = name, list(args)
        self.i, self.o, self.e = i, o, e
        self.vars = {}
        self.last = 0
        self.exiting = None

    # -- expansion
    def _var(self, m):
        k = m.group(1)
        if k[0] == "{":
            k = k[1:-1]
        if k == "?":
            return str(self.last)
        if k == "$":
            return "100"
        if k == "#":
            return str(len(self.args))
        if k in ("@", "*"):
            return " ".join(self.args)
        if k.isdigit():
            n = int(k)
            return self.name if n == 0 else (self.args[n - 1] if n <= len(self.args) else "")
        if k in self.vars:
            return self.vars[k]
        return os.environ.get(k, "")

    def expand(self, w):
        w = _VAR_RE.sub(self._var, w)
        if w == "~" or w.startswith("~/"):
            w = os.environ.get("HOME", sys.prefix) + w[1:]
        if any(c in w for c in "*?["):
            import glob
            g = sorted(glob.glob(w))
            if g:
                return g
        return [w]

    # -- running
    def run_text(self, text):
        status = 0
        lines = text.split("\n")
        k = 0
        while k < len(lines) and self.exiting is None and not _is_killed():
            line = lines[k]
            k += 1
            while line.endswith("\\") and k < len(lines):
                line = line[:-1] + lines[k]
                k += 1
            s = line.strip()
            if not s or s.startswith("#"):
                continue
            status = self.run_line(s)
        return self.exiting if self.exiting is not None else status

    def run_line(self, line):
        import shlex
        try:
            lx = shlex.shlex(line, posix=True, punctuation_chars="|&;<>()")
            lx.wordchars += "$:%+@,{}=~"
            lx.commenters = "#"
            toks = list(lx)
        except ValueError as ex:
            _w(self.e, "sh: syntax error: %s\n" % ex)
            return self._set(2)
        # split into and-or lists
        seq, cur, conn = [], [], ";"
        for t in toks:
            if t in (";", "&&", "||"):
                seq.append((conn, cur))
                cur, conn = [], t
            else:
                cur.append(t)
        seq.append((conn, cur))
        status = self.last
        for conn, pl in seq:
            if not pl or _is_killed():
                continue
            if conn == "&&" and self.last != 0:
                continue
            if conn == "||" and self.last == 0:
                continue
            status = self.run_pipeline(pl)
            if self.exiting is not None:
                break
        return status

    def _set(self, rc):
        self.last = rc
        return rc

    def run_pipeline(self, toks):
        bg = False
        if toks and toks[-1] == "&":
            bg, toks = True, toks[:-1]
        stages, cur = [], []
        for t in toks:
            if t == "|":
                stages.append(cur)
                cur = []
            else:
                cur.append(t)
        stages.append(cur)
        if len(stages) == 1 and not bg:
            r = self._shell_builtin(stages[0])
            if r is not None:
                return self._set(r)
        procs, opened = [], []
        prev_r = None
        try:
            for n, st in enumerate(stages):
                last = n == len(stages) - 1
                argv, env, ins, outs, errs, own = self._parse_cmd(st)
                if ins is None:
                    ins = prev_r if prev_r is not None else self.i
                if last:
                    nxt_r = None
                    if outs is None:
                        outs = self.o
                else:
                    nxt_r, w = make_pipe()
                    if outs is None:
                        outs = w
                if errs is None:
                    errs = self.e
                elif errs == "out":
                    errs = outs
                if not argv:
                    for k, v in env.items():
                        self.vars[k] = v
                    prev_r = nxt_r
                    continue
                e2 = None
                if env:
                    e2 = dict(os.environ)
                    e2.update(env)
                # keep the shell's own streams open: wrap so close() is a no-op
                child = spawn(argv, _Keep(ins), _Keep(outs, own or not last),
                              _Keep(errs), e2)
                _adopt(child)            # kill() of this shell reaches the command
                procs.append(child)
                prev_r = nxt_r
        except OSError as ex:
            _w(self.e, "sh: %s: %s\n" % (st[0] if st else "", "not found"
               if ex.errno == errno.ENOENT else ex.strerror))
            for p in procs:
                p.wait()
            return self._set(127 if ex.errno == errno.ENOENT else 126)
        if bg:
            return self._set(0)
        rc = 0
        for p in procs:
            rc = p.wait()
        return self._set(rc if rc is not None else 1)

    def _parse_cmd(self, toks):
        argv, env = [], {}
        ins = outs = errs = None
        own = False
        k = 0
        while k < len(toks):
            t = toks[k]
            fd = None
            if t in ("1", "2") and k + 1 < len(toks) and toks[k + 1] in (">", ">>", ">&"):
                fd, t = int(t), toks[k + 1]
                k += 1
            if t in ("<", ">", ">>", ">&") and k + 1 < len(toks):
                tgt = "".join(self.expand(toks[k + 1])[:1])
                k += 2
                if t == "<":
                    ins = _Null() if tgt == "/dev/null" else open(tgt, "rb")
                elif t == ">&":
                    if tgt == "1":
                        errs = "out"
                    elif tgt == "2":
                        outs = self.e
                elif tgt == "/dev/null":
                    sink = _Null()
                    if fd == 2:
                        errs = sink
                    else:
                        outs = sink
                else:
                    sink = open(tgt, "ab" if t == ">>" else "wb")
                    if fd == 2:
                        errs = sink
                    else:
                        outs, own = sink, True
                continue
            if not argv and "=" in t and re.match(r"^[A-Za-z_][A-Za-z0-9_]*=", t):
                key, _, val = t.partition("=")
                env[key] = "".join(self.expand(val)[:1])
            else:
                argv.extend(self.expand(t))
            k += 1
        return argv, env, ins, outs, errs, own

    def _shell_builtin(self, toks):
        """cd / exit / export / ... must run inside the shell itself."""
        if not toks:
            return 0
        words = []
        for t in toks:
            if t in ("<", ">", ">>", ">&", "|"):
                return None
            words.extend(self.expand(t))
        if not words:
            return None
        c = words[0]
        if c == "cd":
            try:
                os.chdir(words[1] if len(words) > 1 else os.environ.get("HOME", sys.prefix))
                return 0
            except OSError as ex:
                _w(self.e, "cd: %s\n" % (ex.strerror or ex))
                return 1
        if c == "exit":
            self.exiting = int(words[1]) if len(words) > 1 and words[1].lstrip("-").isdigit() else self.last
            return self.exiting
        if c == "export":
            for w in words[1:]:
                k, _, v = w.partition("=")
                if _:
                    os.environ[k] = v
                elif k in self.vars:
                    os.environ[k] = self.vars[k]
            return 0
        if c == "unset":
            for w in words[1:]:
                self.vars.pop(w, None)
                os.environ.pop(w, None)
            return 0
        if c == "shift":
            self.args = self.args[1:]
            return 0
        if c in (":", "set", "umask", "trap"):
            return 0
        if c in (".", "source") and len(words) > 1:
            try:
                with open(words[1], "r", encoding="utf-8", errors="replace") as f:
                    return self.run_text(f.read())
            except OSError as ex:
                _w(self.e, "%s: %s\n" % (words[1], ex.strerror or ex))
                return 1
        if re.match(r"^[A-Za-z_][A-Za-z0-9_]*=", c) and len(words) == 1:
            k, _, v = c.partition("=")
            self.vars[k] = v
            return 0
        return None


class _Keep:
    """Stream wrapper whose close() only closes when `close` is True."""
    def __init__(self, s, close=False):
        self._s = s
        self._c = close

    def write(self, d):
        return self._s.write(d)

    def read(self, n=-1):
        return self._s.read(n)

    def close(self):
        # pipe write ends must close so the reader sees EOF
        if self._c or isinstance(self._s, _PipeW):
            self._s.close()


def _sh_runner(argv, i, o, e):
    args = argv[1:]
    while args and args[0] in ("-e", "-x", "-u", "-s", "-l", "-i"):
        args = args[1:]
    if args and args[0] == "-c":
        if len(args) < 2:
            _w(e, "sh: -c requires an argument\n")
            return 2
        name = args[2] if len(args) > 2 else "sh"
        return _Shell(name, args[3:], i, o, e).run_text(args[1])
    if args:
        try:
            with open(args[0], "r", encoding="utf-8", errors="replace") as f:
                text = f.read()
        except OSError as ex:
            _w(e, "sh: %s: %s\n" % (args[0], ex.strerror or ex))
            return 127
        return _Shell(args[0], args[1:], i, o, e).run_text(text)
    return _Shell("sh", [], i, o, e).run_text(i.read().decode("utf-8", "replace"))


# -------------------------------------------------------------------- Popen --
class Popen:
    """Drop-in replacement for subprocess.Popen on the Wii."""

    def __init__(self, args, bufsize=-1, executable=None, stdin=None,
                 stdout=None, stderr=None, preexec_fn=None, close_fds=True,
                 shell=False, cwd=None, env=None, universal_newlines=None,
                 startupinfo=None, creationflags=0, restore_signals=True,
                 start_new_session=False, pass_fds=(), *, user=None,
                 group=None, extra_groups=None, encoding=None, errors=None,
                 text=None, umask=-1, pipesize=-1, process_group=None):
        self.args = args
        self.encoding, self.errors = encoding, errors
        self.universal_newlines = bool(text or universal_newlines or encoding or errors)
        self.returncode = None
        self.stdin = self.stdout = self.stderr = None
        if isinstance(args, (str, bytes, os.PathLike)):
            args = [os.fsdecode(args)]
            argv = ["sh", "-c", os.fsdecode(self.args)] if shell else args
        else:
            argv = [os.fsdecode(a) for a in args]
            if shell:
                argv = ["sh", "-c"] + argv
        if executable is not None:
            argv[0] = os.fsdecode(executable)
        if env is not None:
            env = {os.fsdecode(k): os.fsdecode(v) for k, v in env.items()}
        if cwd is not None:
            cwd = os.fsdecode(cwd)

        c_in = c_out = c_err = None
        if stdin == PIPE:
            c_in, w = make_pipe()
            self.stdin = self._wrap_w(w)
        elif stdin == DEVNULL or stdin is None:
            c_in = _Null()
        else:
            c_in = _FileEnd(stdin)
        if stdout == PIPE:
            r, c_out = make_pipe()
            self.stdout = self._wrap_r(r)
        elif stdout == DEVNULL:
            c_out = _Null()
        elif stdout is None:
            c_out = _Inherit(1)
        else:
            c_out = _FileEnd(stdout)
        if stderr == PIPE:
            r, c_err = make_pipe()
            self.stderr = self._wrap_r(r)
        elif stderr == STDOUT:
            c_err = c_out
        elif stderr == DEVNULL:
            c_err = _Null()
        elif stderr is None:
            c_err = _Inherit(2)
        else:
            c_err = _FileEnd(stderr)
        self._proc = spawn(argv, c_in, c_out, c_err, env, cwd)
        self.pid = self._proc.pid

    def _wrap_r(self, raw):
        b = io.BufferedReader(raw)
        if self.universal_newlines:
            return io.TextIOWrapper(b, self.encoding or "utf-8", self.errors or "strict")
        return b

    def _wrap_w(self, raw):
        b = io.BufferedWriter(raw)
        if self.universal_newlines:
            return io.TextIOWrapper(b, self.encoding or "utf-8", self.errors or "strict",
                                    write_through=True)
        return b

    def __repr__(self):
        return "<Popen: returncode: %s args: %r>" % (self.returncode, self.args)

    def poll(self):
        _drain()
        if self.returncode is None and self._proc.done.is_set():
            self.returncode = self._proc.returncode
            self._proc._reap()
        return self.returncode

    def wait(self, timeout=None):
        if self.returncode is None:
            rc = self._proc.wait(timeout)
            if rc is None and not self._proc.done.is_set():
                import subprocess
                raise subprocess.TimeoutExpired(self.args, timeout)
            self.returncode = self._proc.returncode
        return self.returncode

    def communicate(self, input=None, timeout=None):
        if self.stdin is not None:
            try:
                if input is not None:
                    self.stdin.write(input)
                self.stdin.close()
            except (BrokenPipeError, ValueError):
                pass
        elif input is not None:
            raise ValueError("stdin was not a PIPE")
        res = {}

        errs = []

        def rd(k, f):
            try:
                res[k] = f.read()
            except Exception as ex:      # was: silently None (callers then died in .decode()); report it
                res[k] = None
                errs.append(ex)
        ths = []
        for k, f in (("o", self.stdout), ("e", self.stderr)):
            if f is not None:
                t = threading.Thread(target=rd, args=(k, f))
                t.start()
                ths.append(t)
        self.wait(timeout)
        for t in ths:
            t.join()
        for f in (self.stdout, self.stderr):
            if f is not None:
                try:
                    f.close()
                except Exception:
                    pass
        if errs:
            raise errs[0]
        return res.get("o"), res.get("e")

    def send_signal(self, sig):
        if self.returncode is None:
            self._proc.kill(int(sig))

    def terminate(self):
        self.send_signal(15)

    def kill(self):
        self.send_signal(9)

    def __enter__(self):
        return self

    def __exit__(self, exc_type, value, tb):
        for f in (self.stdout, self.stderr, self.stdin):
            if f is not None:
                try:
                    f.close()
                except Exception:
                    pass
        self.wait()
