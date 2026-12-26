#!/bin/bash
# bash tests/lan/build.sh OUT.dol [lan or peek], in devkitPro's shell
set -e
cd "$(dirname "$0")"
D=${DEVKITPRO:-/opt/devkitpro}; W=$(mktemp -d); P=$D/devkitPPC/bin/powerpc-eabi
$P-gcc -DGEKKO -mogc -mcpu=750 -meabi -mhard-float -O2 -I$D/libogc/include ${2:-lan}.c -L$D/libogc/lib/cube -lbba -logc -lm -o $W/lan.elf
$D/tools/bin/elf2dol $W/lan.elf $1; cp $W/lan.elf ${1%.dol}.elf; ls -la $1
