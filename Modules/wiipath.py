"""wiipath - device-aware path handling for the Nintendo Wii (libogc / libfat).

libfat names files "sd:/python/x.py" / "usb:/x": a *device* name, a colon and an
absolute path.  posixpath only knows "/x" as absolute, so it treats "sd:/x" as
relative and abspath() builds "sd:/sd:/x" (cwd + path).  Windows has the same
concept ("C:/x") and ntpath handles it - but only for ONE-letter drives, and it
also drags in backslashes, case folding and reserved names that do not apply.

This module is ntpath's drive logic on top of posixpath's rules:

  * a *drive* is `name:` followed by "/" or the end ("sd:/x", "usb:/", "sd:";
    name = letters, digits, "_", "-"; also "C:/x").  "a:b/c" is NOT a drive;
  * "sd:/x" is absolute (drive + root), "sd:" alone is not;
  * "/x" (root without drive) is absolute and keeps the drive it is joined to;
  * the separator is only "/", names are case-preserving (no normcase folding);
  * everything without a drive behaves exactly like posixpath (checked by a
    differential test against posixpath).

install() replaces the public functions inside posixpath itself, so
os.path (which IS posixpath) and every module that already imported it - in
every interpreter that calls install() - use the new behaviour.
"""
import os
import sys
import genericpath
import posixpath as _px

# originals of everything we do not redefine (captured before install())
_orig = {n: getattr(_px, n) for n in _px.__all__ if hasattr(_px, n)}

curdir = '.'
pardir = '..'
extsep = '.'
sep = '/'
pathsep = ':'
defpath = '/bin:/usr/bin'
altsep = None
devnull = '/dev/null'
supports_unicode_filenames = False


def _isname(name):
    """True if `name` (the part before ':') can be a device name."""
    if not name:
        return False
    if isinstance(name, bytes):
        name = name.replace(b'_', b'').replace(b'-', b'')
    else:
        name = name.replace('_', '').replace('-', '')
    return name.isalnum() and name.isascii()


def splitroot(p):
    """Split a pathname into (drive, root, tail).

    "sd:/a/b" -> ("sd:", "/", "a/b");  "/a" -> ("", "/", "a");
    "sd:" -> ("sd:", "", "");          "a/b" -> ("", "", "a/b");
    "a:b/c" -> ("", "", "a:b/c")   (no "/" after the colon: not a drive).
    Like posixpath.splitroot, exactly two leading slashes stay "//".
    """
    p = os.fspath(p)
    if isinstance(p, bytes):
        s, colon, empty = b'/', b':', b''
    else:
        s, colon, empty = '/', ':', ''
    drive = empty
    rest = p
    i = p.find(colon)
    if i > 0:
        j = p.find(s)
        # a drive is "name:/..." or just "name:" - the colon must be the last
        # character or be followed by "/" (libfat paths are always "sd:/x").
        # "a:b/c" is an ordinary relative name, as in posixpath.
        if (j < 0 or i < j) and p[i + 1:i + 2] in (empty, s) and _isname(p[:i]):
            drive = p[:i + 1]
            rest = p[i + 1:]
    if rest[:1] != s:
        return drive, empty, rest
    if rest[1:2] != s or rest[2:3] == s:
        return drive, s, rest[1:]
    return drive, rest[:2], rest[2:]


def splitdrive(p):
    """Split a pathname into (drive, rest): "sd:/a" -> ("sd:", "/a")."""
    d, r, t = splitroot(p)
    return d, r + t


def isabs(s):
    """Absolute = has a root: "/x" and "sd:/x"; not "sd:x" and not "sd:"."""
    return bool(splitroot(s)[1])


def join(a, *p):
    """Join paths like ntpath.join with posix separators.

    A later absolute path wins; a later path with another drive wins entirely;
    a later "/x" keeps the drive of what came before ("sd:/a" + "/b" = "sd:/b").
    """
    a = os.fspath(a)
    try:
        res_d, res_r, res_p = splitroot(a)
        s = '/' if isinstance(a, str) else b'/'
        for b in map(os.fspath, p):
            b_d, b_r, b_p = splitroot(b)
            if b_r:
                if b_d or not res_d:
                    res_d = b_d
                res_r = b_r
                res_p = b_p
                continue
            if b_d and b_d != res_d:
                if b_d.lower() != res_d.lower():
                    # another drive: the first part is ignored entirely
                    res_d, res_r, res_p = b_d, b_r, b_p
                    continue
                res_d = b_d
            # b is relative to what we have
            if res_p and res_p[-1:] != s:
                res_p = res_p + s
            res_p = res_p + b_p
        if res_p and not res_r and res_d:
            return res_d + s + res_p      # "sd:" + "x" -> "sd:/x" ("sd:x" is no drive path)
        return res_d + res_r + res_p
    except (TypeError, AttributeError, BytesWarning):
        genericpath._check_arg_types('join', a, *p)
        raise


def split(p):
    """Split into (head, tail); tail has no slash, head keeps drive and root."""
    p = os.fspath(p)
    s = '/' if isinstance(p, str) else b'/'
    d, r, rest = splitroot(p)
    i = rest.rfind(s) + 1
    head, tail = rest[:i], rest[i:]
    if head and head != s * len(head):
        head = head.rstrip(s)
    return d + r + head, tail


def basename(p):
    """Final component: "sd:/a/b.py" -> "b.py"."""
    return split(p)[1]


def dirname(p):
    """Everything before the final component: "sd:/a/b.py" -> "sd:/a"."""
    return split(p)[0]


def splitext(p):
    p = os.fspath(p)
    if isinstance(p, bytes):
        return genericpath._splitext(p, b'/', None, b'.')
    return genericpath._splitext(p, '/', None, '.')


def normpath(path):
    """Collapse "." / ".." / duplicate slashes; ".." cannot climb above a root."""
    path = os.fspath(path)
    if isinstance(path, bytes):
        s, dot, dotdot, empty = b'/', b'.', b'..', b''
    else:
        s, dot, dotdot, empty = '/', '.', '..', ''
    d, r, rest = splitroot(path)
    new = []
    for c in rest.split(s):
        if c in (empty, dot):
            continue
        if c != dotdot or (not r and not new) or (new and new[-1] == dotdot):
            new.append(c)
        elif new:
            new.pop()
    return (d + r + s.join(new)) or dot


def abspath(path):
    """Absolute, normalised path; relative ones are joined to the cwd.

    "sd:/x" is already absolute (no more "sd:/sd:/x").  "usb:x" (relative to a
    device) uses the cwd when it is on that device, else that device's root.
    """
    path = os.fspath(path)
    if not isabs(path):
        if isinstance(path, bytes):
            cwd, s = os.getcwdb(), b'/'
        else:
            cwd, s = os.getcwd(), '/'
        d, r, t = splitroot(path)
        if d and not r:
            cd = splitroot(cwd)[0]
            if d.lower() != cd.lower():
                path = d + s + t
            else:
                path = join(cwd, t)
        else:
            path = join(cwd, path)
    return normpath(path)


def realpath(filename, *, strict=False):
    """FAT has no symlinks, so this is abspath(); strict=True also checks that
    the path exists."""
    path = abspath(filename)
    d, r, t = splitroot(path)
    if r == '/' * 2 or r == b'/' * 2:
        path = d + r[:1] + t            # posixpath.realpath() collapses "//" to "/"
    if strict is True:
        os.stat(path)
    return path


def relpath(path, start=None):
    """Path of `path` relative to `start` (default: cwd); both on one drive."""
    if not path:
        raise ValueError("no path specified")
    path = os.fspath(path)
    if isinstance(path, bytes):
        s, curdir_, pardir_ = b'/', b'.', b'..'
    else:
        s, curdir_, pardir_ = '/', '.', '..'
    if start is None:
        start = curdir_
    else:
        start = os.fspath(start)
    try:
        start_abs = abspath(normpath(start))
        path_abs = abspath(normpath(path))
        sd, sr, st = splitroot(start_abs)
        pd, pr, pt = splitroot(path_abs)
        if sd.lower() != pd.lower():
            raise ValueError("path is on drive %s, start on drive %s" % (pd, sd))
        start_list = [x for x in st.split(s) if x]
        path_list = [x for x in pt.split(s) if x]
        i = len(genericpath.commonprefix([start_list, path_list]))
        rel = [pardir_] * (len(start_list) - i) + path_list[i:]
        if not rel:
            return curdir_
        return s.join(rel)
    except (TypeError, AttributeError, BytesWarning, DeprecationWarning):
        genericpath._check_arg_types('relpath', path, start)
        raise


def commonpath(paths):
    """Longest common sub-path; all paths must share drive and absoluteness."""
    paths = tuple(map(os.fspath, paths))
    if not paths:
        raise ValueError('commonpath() arg is an empty iterable')
    if isinstance(paths[0], bytes):
        s, dot = b'/', b'.'
    else:
        s, dot = '/', '.'
    try:
        parts = []
        for p in paths:
            # like posixpath.commonpath: no normpath() - ".." is compared literally
            d, r, t = splitroot(p)
            parts.append((d, r, [c for c in t.split(s) if c and c != dot]))
        drives = {d.lower() for d, _, _ in parts}
        if len(drives) != 1:
            raise ValueError("Paths don't have the same drive")
        if len({bool(r) for _, r, _ in parts}) != 1:
            raise ValueError("Can't mix absolute and relative paths")
        d, r, first = parts[0]
        r = r[:1]                       # posixpath.commonpath() never returns "//"
        common = first
        for _, _, comps in parts[1:]:
            n = 0
            while n < len(common) and n < len(comps) and common[n] == comps[n]:
                n += 1
            common = common[:n]
        return d + r + s.join(common)
    except (TypeError, AttributeError):
        genericpath._check_arg_types('commonpath', *paths)
        raise


def ismount(path):
    """A mount point is the root of a device: "sd:/"."""
    try:
        path = os.fspath(path)
        d, r, t = splitroot(abspath(path))
        return bool(r) and not t.strip('/' if isinstance(t, str) else b'/') and genericpath.exists(path)
    except (OSError, ValueError):
        return False


# everything else (exists, isfile, isdir, getsize, getmtime, samefile, islink,
# lexists, expanduser, expandvars, commonprefix, normcase, ...) is unchanged
for _n, _f in _orig.items():
    if _n not in globals():
        globals()[_n] = _f
del _n, _f

__all__ = list(_px.__all__)
if 'splitroot' not in __all__:
    __all__.append('splitroot')


# ------------------------------------------------------------------- pathlib --
# pathlib parses with parser.splitroot/join/realpath (already patched through
# posixpath), but PurePath.is_absolute() has a POSIX shortcut that looks at the
# raw string ("starts with /"), so Path('sd:/x') would not be absolute and
# Path.absolute() would build 'sd:/sd:/x' again.  Fix it - without importing
# pathlib at start-up: a meta-path hook patches it when it is first imported.

def _fix_pathlib(mod):
    def is_absolute(self):
        """True if the path has a root (and drive, if any): 'sd:/x', '/x'."""
        return self.parser.isabs(str(self))
    mod.PurePath.is_absolute = is_absolute


class _PathlibLoader:
    """Forwards to the real loader, then patches pathlib once it is executed."""
    def __init__(self, loader):
        self._loader = loader

    def create_module(self, spec):
        return self._loader.create_module(spec)

    def exec_module(self, module):
        self._loader.exec_module(module)
        try:
            _fix_pathlib(module)
        except Exception:
            pass

    def __getattr__(self, name):
        return getattr(self._loader, name)


class _PathlibFinder:
    """First on sys.meta_path: asks the other finders for 'pathlib' only."""
    @staticmethod
    def find_spec(fullname, path=None, target=None):
        if fullname != 'pathlib':
            return None
        for finder in sys.meta_path:
            if finder is _PathlibFinder:
                continue
            find = getattr(finder, 'find_spec', None)
            if find is None:
                continue
            spec = find(fullname, path, target)
            if spec is not None:
                if spec.loader is not None:
                    spec.loader = _PathlibLoader(spec.loader)
                return spec
        return None


def install():
    """Make posixpath (hence os.path and pathlib) device-aware.  Idempotent."""
    for name in __all__:
        setattr(_px, name, globals()[name])
    mod = sys.modules.get('pathlib')
    if mod is not None:
        _fix_pathlib(mod)
    elif _PathlibFinder not in sys.meta_path:
        sys.meta_path.insert(0, _PathlibFinder)
    return True
