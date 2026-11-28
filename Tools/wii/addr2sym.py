#!/usr/bin/env python3
"""Resolve the addresses of python-assert.log with wiitest/symbols.map.

usage: addr2sym.py python-assert.log wiitest/symbols.map

Prints every "lr=XXXXXXXX" line of the log as <symbol>+<offset>. The saved LR
is the return address, i.e. the instruction *after* the call, so the symbol
shown is the caller. Addresses inside a loaded .so are not in symbols.map and
are shown as "(module?)".
"""
import bisect
import re
import sys


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    syms = []
    for line in open(sys.argv[2]):
        p = line.split()
        if len(p) == 3 and p[1] in "TtWw":
            syms.append((int(p[0], 16), p[2]))
    syms.sort()
    addrs = [a for a, _ in syms]
    for line in open(sys.argv[1], errors="replace"):
        m = re.search(r"lr=([0-9a-fA-F]{8})", line)
        if not m:
            print(line.rstrip())
            continue
        lr = int(m.group(1), 16)
        i = bisect.bisect_right(addrs, lr) - 1
        if i >= 0 and lr - addrs[i] < 0x10000 and lr < 0x81800000:
            print("%s  %s+0x%x" % (line.rstrip(), syms[i][1], lr - addrs[i]))
        else:
            print("%s  (module?)" % line.rstrip())


main()
