#!/usr/bin/env python3
"""Print the symbols that loadable modules/programs need from the main program.

usage: need_symbols.py NM  ARCHIVE[,ARCHIVE...]  FILE [FILE ...]

Collects the undefined symbols of the .so modules / ELF programs (FILEs), keeps
only those that are *defined* in one of the given static archives (the things
the .dol is linked from), and prints them space-separated.  wiitest/Makefile
turns them into -Wl,-u,<sym> so --gc-sections cannot drop them and they end up
in symbols.map.  With no FILEs it prints nothing.
"""
import subprocess
import sys


def nm(nm_bin, args):
    out = subprocess.run([nm_bin] + args, stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, text=True).stdout
    return out.splitlines()


def main():
    if len(sys.argv) < 4:
        return
    nm_bin, archives = sys.argv[1], [a for a in sys.argv[2].split(",") if a]
    files = sys.argv[3:]
    need = set()
    for f in files:
        for line in nm(nm_bin, ["-u", f]):
            parts = line.split()
            if len(parts) == 2 and parts[0] == "U":
                need.add(parts[1])
    if not need:
        return
    defined = set()
    for a in archives:
        for line in nm(nm_bin, ["--defined-only", "-g", a]):
            parts = line.split()
            if len(parts) == 3 and parts[1] in "TDBRWVSCGA":
                defined.add(parts[2])
    # never force linker-script symbols (__SDATA_START__, __init, ...)
    sys.stdout.write(" ".join(sorted(s for s in need & defined
                                     if not s.startswith("__S"))))


main()
