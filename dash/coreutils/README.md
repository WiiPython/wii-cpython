# GNU coreutils for the Wii

A trimmed copy of <https://github.com/coreutils/coreutils> (`src/`) and its gnulib (`lib/`), built as PPC-ELF
programs for `{dev}:/python/bin/` (loaded by `dlfcn/wii_spawn.c`, started from Python's `subprocess`/`os.system`).
Build: `make bin-modules` (top level) or `make coreutils-bin`; `make -C dash/coreutils` directly.

* `Makefile` drives the compiler directly (no autotools).  `P_<name>` = sources of a program, `D_<name>` = its
  defines.  `SKIP` lists programs that compile but are not shipped (`make SKIP=` builds them too).
* `lib/config.h` and the gnulib wrapper headers were generated once by coreutils' `./configure` (cross build
  for powerpc-eabi, `--disable-nls --without-libgmp ...`); `lib/signal.h`, `lib/sys/time.h` and
  `lib/sys/select.h` are replaced by a plain `#include_next` (the gnulib wrappers collide with newlib).
  `libsrcs.txt` is the list of gnulib sources that are compiled into `libcu.a`.
* `wii_shim.c` replaces what newlib/libsysbase/libogc lack or get wrong (see the comments there):
  descriptors 0/1/2 (routed to the program's redirected stdio streams), `getprogname`, `pipe`, users/groups,
  `uname`, clocks, `nanosleep` (10 ms pieces), `utime`, `access`, `secure_getenv`, `c_strtod`, and the
  64 bit integer <-> double conversions (libgcc's are not position independent: `(long long) 2.5` was garbage).
* `src/ioblksize.h`: `IO_BUFSIZE` is 16 KB under `WII_COREUTILS` (programs run on a 128 KB thread stack).
* `src/wii-fptest.c` is a diagnostics program for the floating point helpers (not shipped by default).

## Status (Dolphin, test `wiitest` style run through `subprocess`)

Works: echo printf true false cat wc sort uniq tr head tail cut seq basename dirname expr uname id whoami tac nl
fold paste sleep test expand od numfmt date mktemp printenv md5sum sha*sum base64 sum cksum ls touch mkdir rmdir ...
(about 80 programs are built, 36 of them have a test case).

Compiled but not shipped (`SKIP`): rm cp mv du chmod chown chgrp ginstall (recursion needs fchdir/openat emulation,
Python's built-ins do these), factor (prints nothing).  Not built at all: stat (no `struct statfs`), df and
other programs `configure` left out (kill, stty, who, uptime, timeout, nice, hostname, ...).
