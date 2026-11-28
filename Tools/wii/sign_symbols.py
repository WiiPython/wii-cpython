#!/usr/bin/env python3
"""Create the SIGNED symbols.map for a linked .elf.

usage: sign_symbols.py NM ELF OUT_MAP

Runs `NM --defined-only ELF`, reads the build id of this link (the absolute
symbol `wii_build_id_sym`, defined by wiitest/Makefile via --defsym and compiled
into the .dol), and writes OUT_MAP as

    # WIISYM1 build=<8 hex> crc=<8 hex> lines=<n>
    <nm output ...>

crc is the CRC32 (zlib) of everything after the first line.  At start-up the
loader (dlfcn/wii_dlfcn.c) refuses a map whose header is missing, whose crc does
not match (corrupt/truncated/edited) or whose build id differs from the id
baked into the running .dol (map from another build).
"""
import subprocess
import sys
import zlib


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    nm, elf, out = sys.argv[1:]
    body = subprocess.run([nm, "--defined-only", elf], stdout=subprocess.PIPE,
                          check=True).stdout
    build = None
    for line in body.splitlines():
        p = line.split()
        if len(p) == 3 and p[2] == b"wii_build_id_sym":
            build = int(p[0], 16)
            break
    if build is None:
        sys.exit("sign_symbols: %s has no wii_build_id_sym (link with "
                 "-Wl,--defsym,wii_build_id_sym=0x<id>)" % elf)
    header = ("# WIISYM1 build=%08x crc=%08x lines=%d\n"
              % (build, zlib.crc32(body) & 0xffffffff, body.count(b"\n")))
    with open(out, "wb") as f:
        f.write(header.encode("ascii"))
        f.write(body)
    sys.stdout.write("signed %s: build=%08x, %d symbols\n"
                     % (out, build, body.count(b"\n")))


main()
