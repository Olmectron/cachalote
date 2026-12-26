#!/bin/bash
# bash tests/cable/build.sh ITS_SOURCE OUT.dol, in devkitPro's shell. ITS_SOURCE: Toronja Loader's
set -e
cd "$(dirname "$0")"
D=${DEVKITPRO:-/opt/devkitpro}; W=$(mktemp -d); A=$D/devkitARM/bin/arm-none-eabi; P=$D/devkitPPC/bin/powerpc-eabi
$A-as $1/port/gba/pc/joy_test.s -o $W/t.elf; $A-objcopy -O binary $W/t.elf $W/t.bin
(echo "static const unsigned char gba_bin[] = {"; od -An -v -tu1 $W/t.bin | sed 's/  */,/g; s/^,//; s/$/,/'; echo "}; static const unsigned gba_bin_size = sizeof gba_bin;") > $W/gba_bin.h
$P-gcc -DGEKKO -mogc -mcpu=750 -meabi -mhard-float -O2 -I$D/libogc/include -I$W cable.c -L$D/libogc/lib/cube -logc -lm -o $W/cable.elf
$D/tools/bin/elf2dol $W/cable.elf $2; ls -la $2
