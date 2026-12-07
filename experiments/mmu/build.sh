#!/bin/sh
# Build an MMU proof of concept (needs devkitPPC + libogc).
#   ./build.sh           -> mmu_poc.dol   (step 1: address spaces, COW)
#   ./build.sh mmu_poc2  -> mmu_poc2.dol  (step 2: address space per thread)
# Run headless in Dolphin:  dolphin-emu-nogui -u <userdir> -p headless -e mmu_poc.dol
# (userdir/Config/Logger.ini with WriteToConsole=True, OSREPORT=True; Dolphin.ini GFXBackend=Null)
set -e
D=${DEVKITPPC:-/opt/devkitpro/devkitPPC}
N=${1:-mmu_poc}
cd "$(dirname "$0")"
EXTRA=
LDS=$D/powerpc-eabi/lib/rvl.ld
[ "$N" = mmu_fork ] && EXTRA=../../dlfcn/wii_mmu.c   # step 3 uses the library module
if [ "$N" = mmu_cow ]; then                          # step 4: library + private-data linker script
  EXTRA=../../dlfcn/wii_mmu.c
  LDS=./cow.ld
fi
WRAP=
if [ "$N" = mmu_proc ]; then                         # step 5: wii_proc_boot()/wii_proc_fork()
  EXTRA="../../dlfcn/wii_mmu.c ../../dlfcn/wii_fork.c ../../dlfcn/wii_pipe.c"
  LDS=./cow.ld
  WRAP="-Wl,--wrap=fork -Wl,--wrap=exit -Wl,--wrap=_exit"
fi
$D/bin/powerpc-eabi-gcc -O1 -g -std=gnu99 -Wall -mrvl -mcpu=750 -meabi -mhard-float -DGEKKO \
  -I/opt/devkitpro/libogc/include -I/opt/devkitpro/libogc/include/ogc \
  -T$LDS $WRAP $N.c $EXTRA -L/opt/devkitpro/libogc/lib/wii -logc -lm -o $N.elf
/opt/devkitpro/tools/bin/elf2dol $N.elf $N.dol
