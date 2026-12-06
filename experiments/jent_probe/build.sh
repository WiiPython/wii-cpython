#!/bin/sh
# Build jent_probe.dol (needs devkitPPC + libogc + git/network for the first run).
# The library is not part of this repository: it is cloned here (BSD-3-Clause or GPLv2,
# see jitterentropy-library/LICENSE) and compiled WITHOUT optimization as it requires.
set -e
D=${DEVKITPPC:-/opt/devkitpro/devkitPPC}
cd "$(dirname "$0")"
[ -d jitterentropy-library ] || git clone --depth 1 https://github.com/smuellerDD/jitterentropy-library.git jitterentropy-library
mkdir -p obj
OBJS=
for f in jitterentropy-library/src/*.c jitterentropy-library/arch/*.c; do
  o=obj/$(basename "$f" .c).o
  $D/bin/powerpc-eabi-gcc -O0 -g -std=gnu99 -mrvl -mcpu=750 -meabi -mhard-float -DGEKKO \
    -Ijitterentropy-library/src -Ijitterentropy-library/arch -Ijitterentropy-library \
    -c "$f" -o "$o"
  OBJS="$OBJS $o"
done
$D/bin/powerpc-eabi-gcc -O1 -g -std=gnu99 -Wall -mrvl -mcpu=750 -meabi -mhard-float -DGEKKO \
  -I/opt/devkitpro/libogc/include -I/opt/devkitpro/libogc/include/ogc -Ijitterentropy-library \
  -T$D/powerpc-eabi/lib/rvl.ld jent_probe.c $OBJS -L/opt/devkitpro/libogc/lib/wii \
  -lwiiuse -lbte -logc -lm -o jent_probe.elf
/opt/devkitpro/tools/bin/elf2dol jent_probe.elf jent_probe.dol
