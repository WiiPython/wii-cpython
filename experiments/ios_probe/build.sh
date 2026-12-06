#!/bin/sh
# Build ios_probe.dol (needs devkitPPC + libogc).
set -e
D=${DEVKITPPC:-/opt/devkitpro/devkitPPC}
cd "$(dirname "$0")"
$D/bin/powerpc-eabi-gcc -O1 -g -std=gnu99 -Wall -mrvl -mcpu=750 -meabi -mhard-float -DGEKKO \
  -I/opt/devkitpro/libogc/include -I/opt/devkitpro/libogc/include/ogc \
  -T$D/powerpc-eabi/lib/rvl.ld ios_probe.c -L/opt/devkitpro/libogc/lib/wii -lwiiuse -lbte -logc -lm -o ios_probe.elf
/opt/devkitpro/tools/bin/elf2dol ios_probe.elf ios_probe.dol
