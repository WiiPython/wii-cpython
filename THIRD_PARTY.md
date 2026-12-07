# Third-party components

Components that are part of this tree or are linked into the Wii binaries, with their licenses. The license
texts are in the listed files. Versions are the ones found in the tree. This list is not a legal opinion.

## In the source tree

| Component | Version | License | Where | Used in |
|---|---|---|---|---|
| CPython and what it incorporates (expat, HACL\*, zlib wrappers, ...) | 3.15.0a7 | PSF License v2 and the licenses listed in `LICENSE` | `Lib/`, `Objects/`, `Python/`, `Modules/` | everything |
| libcurl | 8.19.0-DEV | curl license | `curl/COPYING`, `curl/LICENSES/` | linked into the .dol |
| Mbed TLS / TF-PSA-Crypto | 4.0.0 | Apache-2.0 **or** GPL-2.0-or-later | `curl/mbedtls/LICENSE`, `curl/mbedtls/tf-psa-crypto/LICENSE` | linked into the .dol |
| GNU gdbm (+ compatibility library) | see `gdbm/src` | GPL (`COPYING` is the GPLv3 text; the headers say "version 2, or (at your option) any later version") | `gdbm/src/COPYING` | linked into the .dol (`dbm.gnu`, `dbm.ndbm`) |
| XZ Utils / liblzma | 5.6.4 | 0BSD / public domain (see file) | `xz/src/COPYING`, `COPYING.0BSD` | linked into the .dol |
| libuuid | 1.0.3 | Modified BSD | `uuid/src/COPYING` | linked into the .dol |
| libffi | 3.8.0 | MIT | `libffi/LICENSE` | built for the Wii |
| SQLite | 3.46.0 | public domain | `sqlite/` | tree only |
| LodePNG | 20250506 | zlib license | `Modules/lodepng/` (header of `lodepng.h`) | wiitools |
| font8x8 | - | public domain | `bitmap/README`, `bitmap/source/font8x8*.h` | text renderer |
| dash (shell by Danish Prakash) | - | MIT | `dash/LICENSE` | native program `dash` |
| GNU coreutils and gnulib | git `b6c6fd9` (2026-12-06) | GPL-3.0-or-later (gnulib parts GPL/LGPL, see file headers) | `dash/coreutils/COPYING` | native programs in `{dev}:/python/bin/` |
| jitterentropy-library | downloaded by `experiments/jent_probe/build.sh` | see `jitterentropy-library/LICENSE` after the download | not in the tree | experiment only |

## Linked from the devkitPro installation (not in the tree)

| Component | License | Where the text is |
|---|---|---|
| libogc / libogc2 (incl. libfat with FatFs, libwiikeyboard, wiiuse, lwbt) | see the license files of each component | `$DEVKITPRO/libogc*/share/licenses/` |
| newlib, libgcc, zlib (portlibs) | their own licenses | devkitPPC / portlibs documentation |

## Notes for distribution

* The .dol links GNU gdbm (GPL), so the .dol as built is a combined work under the GPL; the source of this
  tree must be offered with it (see `NOTICE`).
* Without gdbm in the link line the remaining parts are under permissive licenses (PSF, curl, Apache-2.0 or
  GPL-2.0-or-later for Mbed TLS, BSD, MIT, zlib, public domain).
* The coreutils programs are GPLv3-or-later; give their source (`dash/coreutils/`) to anyone who gets the
  binaries.
