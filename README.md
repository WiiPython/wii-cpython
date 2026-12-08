Python for the Wii
=====================================


Copyright © 2001 Python Software Foundation.  All rights reserved.

See the end of this file for further copyright and license information.



General Information
-------------------

__This is a port of Python for the Nintendo Wii.__


__Version:__

  Python 3.15.0a7


__Included components:__

- wiitoolsmodule: Provides Python bindings for many libogc functions.
- libcurl: Available through wiitoolsmodule for network and HTTP/HTTPS operations.
- LodePNG: Available through wiitoolsmodule for PNG image loading and saving.
- compatible with *.so files which were generated as shown in the [example](#build-so-files)
- ssl via mbedTLS (not OpenSSL) and a Wii socket layer over libogc net.
- pip works: install/import/uninstall pure-Python wheels from a (local) index
  into `{dev}:/python/lib` over the network (see the wiitest "pip" menu entries).
- processes without an OS: `subprocess`, `os.system`, `os.pipe`, `os.kill`/`waitpid`, and a real `os.fork()`
  (libogc1 only) with private address spaces; native PPC programs run from `{dev}:/python/bin/`.
- the shell commands are native programs, not built into Python: GNU coreutils (`ls cat cp mv rm du chmod sort ...`),
  a small `grep`, `which`, `clear`, `[`; only `cd`, `export` and `exit` belong to the shell itself.
- `os` functions that the Wii lacks are emulated (`Modules/_wii_osext.py`); features a FAT volume cannot offer
  (links, fifos, xattr, ...) fail with the errors Linux gives on a vfat mount.
- zip archives of `.pyc` are served from RAM (`import ramzip`, `{dev}:/python/lib/*.zip`): one read of the card
  instead of one per module (pip from `pip.zip` imports in about 20 s instead of minutes).
- Licenses: see [NOTICE](./NOTICE) and [THIRD_PARTY.md](./THIRD_PARTY.md).

__Python:__

- Website: https://www.python.org
- Source code: https://github.com/lberwa/wii-cpython
- Issue tracker: https://github.com/lberwa/wii-cpython/issues
- Documentation: https://docs.python.org
- Developer's Guide: https://devguide.python.org/



Build Instructions
-----------------------

__First, install the dependencies__
```bash
sudo apt install libssl-dev cmake
dkp-pacman install wii-dev ppc-zlib ppc-bzip2
```

if you want to build with libogc2:
```bash
dkp-pacman -S libogc2
```
if libogc2 is not avaiable: see [here](#install-libogc2)


__Then, build the PC-build-tool:__
```bash
make build-host -j$(nproc)
```
This builds a Python toolchain on the PC to create frozen Python files for the Wii.



__Build:__
```bash
make py -j$(nproc) LIBOGC=1 # or 2 if you want to use libogc2/
```

This will make a cpython.a.



__or if you want to test it:__
```bash
make -j$(nproc) LIBOGC=1 # or 2 if you want to use libogc2/
```

This will make a cpython.a and a boot.dol in wiitest/.



__Install:__
```bash
sudo make install DEVKITPRO="/PATH/devkitpro" DEVKITPPC="/PATH/devkitpro/devkitPPC" LIBOGC=1 # or 2 if you want to use libogc2/

```

This will copy the `.a` files to `DEVKITPRO/portlibs/ppc/lib`, the Python headers to `portlibs/ppc/include/Python/` (including `pyconfig.h`), the curl headers to `portlibs/ppc/include/curl/`, and the bitmap text-renderer headers (`my_text_renderer.h`, `render_text.h`) to `portlibs/ppc/include/bitmap/`.

When installing a **libogc2** build (`LIBOGC=2`), the five `.a` files whose code actually calls
libogc functions are installed with a trailing `2` so they can coexist with a libogc1 build in the
same portlibs:

| libogc1 (`LIBOGC=1`) | libogc2 (`LIBOGC=2`) |
|---|---|
| `libbitmap.a`      | `libbitmap2.a`      |
| `libcurl.a`        | `libcurl2.a`        |
| `libfatpy.a`       | `libfatpy2.a`       |
| `libpython3.15.a`  | `libpython3.152.a`  |
| `libwiidl.a`       | `libwiidl2.a`       |

`libwiidl` is version-specific because its cache ops differ between the two libogc headers
(`PPCDCacheFlushAsync`/`PPCICacheInvalidate` on libogc1 vs. `DCFlushRange`/`ICInvalidateRange` on
libogc2), so a libogc2-built `libwiidl.a` must not shadow the libogc1 loader. All other libs are
libogc-independent and keep their names (they are byte-identical between the two builds). When you
**link** your homebrew against a libogc2 build, use the `2`-suffixed names accordingly:
`-lbitmap2 -lcurl2 -lfatpy2 -lpython3.152 -lwiidl2`.

__Remove:__
```bash
sudo make remove DEVKITPRO="/PATH/devkitpro"
```

This will delete everything that `make install` placed in portlibs: the `Python/`, `curl/` and `bitmap/` include directories and all installed `.a` files. Other packages in portlibs are not affected. Run `make py` before `make remove` if you have run `make clean` in the meantime (so that `libs/` exists and the file list is accurate).

__Clean:__
```bash
make clean
```

This will clean the build.

> **Important when switching libogc versions:** the libogc version is baked into `build-wii/`
> at configure time (`-DWII_LIBOGC=...` plus the libogc include/lib paths). If you built/installed
> with `LIBOGC=2` and then want to build with `LIBOGC=1` again (or vice versa), run `make clean`
> **first** — otherwise the stale `build-wii/` keeps the previous libogc version and your new build
> links against the wrong libogc.



```bash
rm -rf build-host/
```

This will remove the pc-host .



## Install on the SD card / USB device

Everything lives under `{dev}:/python/` (`{dev}` = `sd` or `usb`, chosen at start-up, see `config.ini`):

```
{dev}:/python/lib/          import path: standard library, .so modules, pip.zip, installed packages
{dev}:/python/bin/          native programs (coreutils, grep, which, ...)
{dev}:/python/symbols.map   signed symbol table of the running .dol
{dev}:/apps/<name>/boot.dol the program (Homebrew Channel layout)
```

```bash
make so-modules        # .so modules, Python shims, native programs -> wii-folder/python/{lib,bin}
make pip-sd            # pip + the standard library -> wii-folder/python/lib
make -C wiitest        # builds wiitest/hello_world.dol and wiitest/symbols.map
```

Copy `wii-folder/python/` to `{dev}:/python/`, `wiitest/hello_world.dol` to `{dev}:/apps/<name>/boot.dol` and
`wiitest/symbols.map` to `{dev}:/python/symbols.map`.  **The .dol and the symbols.map belong together**: every
build gets a new id, and a map from another build is refused at start-up.

pip as one file: compile it with a Python 3.15 of the PC (`python -m compileall -b --invalidation-mode
unchecked-hash pip`), pack the `.pyc` and data files with `zip -0 -r pip.zip pip -i '*.pyc' '*.pem' '*.txt'`, put
`pip.zip` into `{dev}:/python/lib/` and remove the `pip/` directory there.  (`make pip-sd` does not build the zip yet.)

## Tests/Examples:

### Build/main.c

In __[wiitest/](./wiitest)__ you will find examples of how to use it in your __main.c__ and how to write your __Makefile__.



__Example:__

```c
#include <Python.h>
#include <fat.h>
// #include ...
// ...

void init_wii_system() {
	VIDEO_Init(); // init video

    fatInitDefault(); // mount sd/usb
	//...
	//...
}

int main() {
    //################
    //INIT SYSTEHM
    //################
	init_wii_system();
	

    //################
    //INIT PYTHON
    //################
	size_t count = 1;
	
	// if you don't want import paths and no symbol map:
	//Py_Init_Custom(NULL, NULL, NULL);
	
    // All arguments are RELATIVE; Py_Init_Custom prepends the active device
    // (sd:/ or usb:/), chosen from config.ini + which device is mounted.
    //
    // 1st arg (list): import roots. import_paths[0] is the prefix root:
    //   "python"  -> prefix {dev}:/python, import path {dev}:/python/lib,
    //                config.ini + pip.conf live under {dev}:/python/.
    //   further list entries add more import paths ({dev}:/<entry>/lib).
    // 3rd arg: symbols.map path (relative) for the Wii dlopen loader, e.g.
    //   "python/symbols.map" -> {dev}:/python/symbols.map; pass NULL to skip.
    //   (generate it with `nm --defined-only hello_world.elf`)
    //
    // Device choice: {dev}:/python/config.ini holds `default-device=sd|usb`.
    // It is read from sd: first (else usb:) and auto-created if missing.
    // To prefer usb:, set default-device=usb there. If the default device is
    // not mounted, the other is used (pip warns on install).
    PyStatus status = Py_Init_Custom((const char*[]){"python"}, &count,
                                     "path/to/your/symbols.map");
    
    // return if failed to initialize Python
    if (status._type != _PyStatus_TYPE_OK) { 
        return status.exitcode;  
    }
    
    
    //################
    //RUN PYTHON
    //################
    
    // run your file
    int rc = PyRun_SimpleString("import runpy\n" // runpy runs your file
                                "runpy.run_path('sd:/test.py')"); // path=sd:/test.py
    
    //################
    //FINALIZE AND RETURN
    //################
    
    Py_Finalize();
    
    if (rc == 0) {/* script ran successfully */}
    else {/* script returned an error */}
    
    return rc;
}
```

-----------



### Python

#### WiiToolsModule

##### Initializing

First, import wiitools:

```python
import wiitools
```

Then initialize the Wii system:

```python
wiitools.init() # init WPAD, PAD, Network, mount sd/usb and Video
```

If you want to see Python's print() output, initialize it:

```python
wiitools.terminal_init()
```

Otherwise, if you want to see what you render (e.g. wiitools.render_text(...)), initialize this:

```python
wiitools.rendering_init()
```

--------

If you want to use CPython in a game that is already initialized in C, you can put this C code in your C game:

```c
set_main_global("mode_pointer",
					PyLong_FromUnsignedLong((unsigned long)gfx_wii_screenmode()));
set_main_global("framebuffer_pointer",
					PyLong_FromUnsignedLong((unsigned long)gfx_wii_backbuffer())); 
// put pointer into python
```

and run the script with runpy and these arguments:

```c
PyRun_SimpleString(
        "runpy.run_path(_hbc_path,\n"
		"init_globals={'mode_ptr': mode_pointer, 'fb_ptr': framebuffer_pointer},\n"
		"run_name='__main__')\n"
                   );
```

init in python:

```python
wiitools.rendering_adopt(mode_ptr, fb_ptr)
```

----------



##### Game loop

The Python functions are mostly named like in C:

```python
import wiitools as wt

wt.init()

game = True

while game: # Game loop
    if wt.WPAD_ButtonsDown(wt.WPAD_BUTTON_HOME, 0): # key, channel
        game = False
       
    if wt.WPAD_ButtonsHeld(wt.WPAD_BUTTON_A, 0):
        wt.render_text(10, 10, "Player 1 pressed Button A!", 2,   True,
                     # x   y              text              size shadow
                      (255, 255, 255, 255),         0)
                     #  r    g    b    a   angle: 0°↑

    wt.update() # update WPAD, PAD, rendering and VIDEO_WaitVSync: Next frame
```



You can copy [wiitools.pyi](./wiitools.pyi) to your workspace so your IDE knows the wiitools functions.

In wiitools.pyi you can also find all the wiitools functions you can use.

------------



#### Other modules

Copy the contents of the Lib folder to `sd/usb:/python/lib/` (the import path).

With `main.c` passing `"python"` to `Py_Init_Custom`, the import path is
`{dev}:/python/lib`, so these modules are importable. The easiest way to produce
a ready-to-copy tree is `make pip-sd` + `make so-modules`, which populate
`wii-folder/python/lib/` (stdlib, `.so` extensions, and pip).

--------------



### Build *.so files

build:

```bash
powerpc-eabi-gcc \
    -fPIC -fno-plt -shared -nostdlib \
    test.c -o out.so \
    -lgcc
#   the .c file | the .so file
```

usage:

```python
import out
```

------



## Install libogc2

add this line to your *pacman.conf*
```properties
[libogc2-devkitpro]
Server = https://packages.libogc2.org/devkitpro/linux/$arch
```

```bash
sudo nano /opt/devkitpro/pacman/etc/pacman.conf
```


## Changes

- Modified Python to support compilation and execution on the Nintendo Wii.
- Added Wii-specific build configuration and platform support.



Copyright and License Information
---------------------------------


Copyright © 2001 Python Software Foundation.  All rights reserved.

Copyright © 2000 BeOpen.com.  All rights reserved.

Copyright © 1995-2001 Corporation for National Research Initiatives.  All
rights reserved.

Copyright © 1991-1995 Stichting Mathematisch Centrum.  All rights reserved.

See the  [LICENSE](./LICENSE) for information on the history of this software, terms & conditions for usage, and a
DISCLAIMER OF ALL WARRANTIES.

Upstream CPython contains no GNU General Public License (GPL) code.  **This Wii port does:** the Wii
executable is linked with GNU gdbm (GPL) and the tree contains GNU coreutils/gnulib (GPLv3 or later) for the
native programs.  See [NOTICE](./NOTICE) (license of the Wii port, summary of the changes made to Python,
binary distribution) and [THIRD_PARTY.md](./THIRD_PARTY.md) (all third-party components and their licenses).

All trademarks referenced herein are property of their respective holders.
