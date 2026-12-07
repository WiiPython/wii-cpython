"""Zip archives of .pyc files, served from RAM.

zipimport opens the archive again for EVERY module it loads, and every open/seek/read is a slow access to
the SD card.  This importer reads the (small) central directory when it is installed and the WHOLE archive
into memory with ONE read when the first module is needed; after that no module import touches the card.

Public API (any zip, any path; `import ramzip`):

    ramzip.install(path, preload=False)   make the .pyc files of the archive importable; -> the archive's name
                                          (installing the same path again is a no-op)
    ramzip.preload(path)                  read the whole archive into RAM now (otherwise: at the first import)
    ramzip.release(path)                  free the RAM copy (read again from the card if a module is needed)
    ramzip.uninstall(path)                remove the importer and free the RAM copy (imported modules stay)
    ramzip.installed()                    -> list of installed archive paths
    ramzip.modules(path)                  -> sorted names of the modules in the archive
    ramzip.read(path, name)               -> bytes of any file inside the archive (from RAM)

Shipped to {dev}:/python/lib/.  The start-up patch (Python/pylifecycle.c) calls install() for every
{dev}:/python/lib/*.zip.  The archive must hold uncompressed (zip -0) or deflated .pyc files, e.g. made with
`python -m compileall -b --invalidation-mode unchecked-hash pkg` + `zip -0 -r pkg.zip pkg -i '*.pyc'`.
Other files in the archive (cacert.pem, ...) are served through get_data() and importlib.resources.
"""
import sys
import marshal
import struct
import io
import importlib.machinery as _machinery
import importlib._bootstrap_external as _be


class _Archive:
    def __init__(self, path):
        self.path = path
        self.index = {}          # entry name -> (local header offset, compressed size, method)
        self.mods = {}           # module name -> (entry name, is_package)
        self.data = None
        with open(path, 'rb') as f:
            f.seek(0, 2)
            size = f.tell()
            n = min(size, 65536 + 22)
            f.seek(size - n)
            tail = f.read(n)
            i = tail.rfind(b'PK\x05\x06')
            if i < 0:
                raise ValueError('not a zip file: ' + path)
            cdsize, cdoff = struct.unpack_from('<LL', tail, i + 12)
            f.seek(cdoff)
            cd = f.read(cdsize)
        pos = 0
        while pos + 46 <= len(cd) and cd[pos:pos + 4] == b'PK\x01\x02':
            (_, _, _, _, method, _, _, _, csz, _, nl, el, cl, _, _, _, lho) = struct.unpack_from(
                '<4s6H3L5H2L', cd, pos)
            name = cd[pos + 46:pos + 46 + nl].decode('utf-8', 'replace')
            pos += 46 + nl + el + cl
            if name.endswith('/'):
                continue
            self.index[name] = (lho, csz, method)
            if name.endswith('.pyc'):
                base = name[:-4]
                if base.endswith('/__init__') or base == '__init__':
                    self.mods[base[:-9].replace('/', '.') if base != '__init__' else ''] = (name, True)
                else:
                    self.mods[base.replace('/', '.')] = (name, False)
        self.mods.pop('', None)

    def read(self, name):
        lho, csz, method = self.index[name]
        if self.data is None:
            with open(self.path, 'rb') as f:
                self.data = f.read()                     # the one big read
        d = self.data
        nl, el = struct.unpack_from('<HH', d, lho + 26)
        start = lho + 30 + nl + el
        raw = d[start:start + csz]
        if method == 0:
            return raw
        if method == 8:
            import zlib
            return zlib.decompress(raw, -15)
        raise ImportError('unsupported zip compression %d in %s' % (method, self.path))


class _Reader:
    """importlib.resources reader (old ResourceReader API) for one package directory."""
    def __init__(self, arch, pkgdir):
        self._a = arch
        self._d = pkgdir

    def open_resource(self, resource):
        try:
            return io.BytesIO(self._a.read(self._d + resource))
        except KeyError:
            raise FileNotFoundError(resource)

    def resource_path(self, resource):
        raise FileNotFoundError(resource)

    def is_resource(self, path):
        return (self._d + path) in self._a.index

    def contents(self):
        n = len(self._d)
        seen = []
        for k in self._a.index:
            if k.startswith(self._d):
                first = k[n:].split('/', 1)[0]
                if first and first not in seen:
                    seen.append(first)
        return iter(seen)


class _Loader:
    def __init__(self, arch, name, entry, is_pkg):
        self._a = arch
        self._n = name
        self._e = entry
        self._p = is_pkg

    def create_module(self, spec):
        return None

    def exec_module(self, module):
        exec(self.get_code(module.__name__), module.__dict__)

    def get_code(self, fullname):
        raw = self._a.read(self._e)
        if raw[:4] != _be.MAGIC_NUMBER:
            raise ImportError('bad magic number in %s/%s' % (self._a.path, self._e), name=fullname)
        return marshal.loads(memoryview(raw)[16:])

    def get_source(self, fullname):
        return None

    def get_filename(self, fullname):
        return self._a.path + '/' + self._e

    def is_package(self, fullname):
        return self._p

    def get_data(self, path):
        pre = self._a.path + '/'
        path = str(path)
        if path.startswith(pre):
            try:
                return self._a.read(path[len(pre):])
            except KeyError:
                pass
        raise FileNotFoundError(path)

    def get_resource_reader(self, fullname):
        if not self._p:
            return None
        return _Reader(self._a, self._e.rsplit('/', 1)[0] + '/')


class _Finder:
    def __init__(self, arch):
        self._a = arch

    def find_spec(self, fullname, path=None, target=None):
        e = self._a.mods.get(fullname)
        if e is None:
            return None
        entry, is_pkg = e
        spec = _machinery.ModuleSpec(fullname, _Loader(self._a, fullname, entry, is_pkg),
                                     origin=self._a.path + '/' + entry, is_package=is_pkg)
        spec.has_location = True
        if is_pkg:
            spec.submodule_search_locations = [self._a.path + '/' + entry.rsplit('/', 1)[0]]
        return spec

    def invalidate_caches(self):
        pass


_installed = {}                  # path -> finder


def install(path, preload=False):
    """Serve the .pyc files of the zip archive `path` from RAM (in front of PathFinder).
    Only the central directory is read now; the archive itself is read at the first import
    (or right away with preload=True).  Installing a path twice does nothing."""
    path = str(path)
    if path in _installed:
        return path
    finder = _Finder(_Archive(path))
    pos = len(sys.meta_path)
    for i, f in enumerate(sys.meta_path):
        if getattr(f, '__name__', '') == 'PathFinder':
            pos = i
            break
    sys.meta_path.insert(pos, finder)
    _installed[path] = finder
    if preload:
        globals()['preload'](path)
    return path


def _get(path):
    try:
        return _installed[str(path)]._a
    except KeyError:
        raise ValueError('archive not installed: %s' % (path,))


def preload(path):
    """Read the whole archive into RAM now (one read)."""
    a = _get(path)
    if a.data is None:
        with open(a.path, 'rb') as f:
            a.data = f.read()


def release(path):
    """Free the RAM copy; a later import reads the archive again."""
    _get(path).data = None


def uninstall(path):
    """Remove the importer and free the RAM copy (modules that are already imported stay)."""
    path = str(path)
    f = _installed.pop(path, None)
    if f is None:
        raise ValueError('archive not installed: %s' % (path,))
    f._a.data = None
    try:
        sys.meta_path.remove(f)
    except ValueError:
        pass


def installed():
    return list(_installed)


def modules(path):
    return sorted(_get(path).mods)


def read(path, name):
    """Bytes of a file inside the archive, e.g. read('sd:/python/lib/pip.zip', 'pip/py.typed')."""
    try:
        return _get(path).read(name)
    except KeyError:
        raise FileNotFoundError(name)
