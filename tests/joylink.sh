#!/bin/bash
# The controller ports with Toronja Loader's Game Boy Advance at the other end, each a program of its own on this PC, after pc/build.sh x86:
# bash tests/joylink.sh ITS_SOURCE [fields]. GBX_LOSS (in a hundred) and GBX_DELAY (ms) make the network worse; with GBX_WAY=1
# it's the consoles' own wireless, as localplay_pc.cpp there imitates it
set -e
cd "$(dirname "$0")/.."
G=$(realpath $1); OUT=${OUT:-$HOME/cachalote}; W=$OUT/joylink; mkdir -p $W $W/a $W/b
CXX="g++ -std=c++20 -O2 -w -fno-strict-aliasing -I$G/port/gba -I$G/third_party/3dsrecomp/runtime"
for f in $(ls $G/port/gba/*.cpp | grep -v "/rec") $G/port/gba/rec_none.cpp $G/port/gba/pc/localplay_pc.cpp $G/port/gba/pc/main.cpp; do
    o=$W/$(basename ${f%.cpp}).o; [ -e $o ] && [ -z "$(find $G/port/gba $f -newer $o \( -name '*.h' -o -path $f \))" ] || echo "$CXX -c $f -o $o"
done | xargs -P 4 -I{} sh -c '{}'
g++ $W/*.o -o $W/../joylink-player -lpthread
$CXX -DTORONJA_GBA -c tests/joytest.cpp -o $W/a/joytest.o & $CXX -DTORONJA_GBA -c src/hw/joy.cpp -o $W/a/joy.o & $CXX -DTORONJA_GBA -c src/hw/joy_gba.cpp -o $W/a/joy_gba.o; wait
g++ $(ls $OUT/x86/src_*.o | grep -v _joy) $W/a/*.o $(ls $W/*.o | grep -v "/main.o") -o $W/../joylink-gamecube -lEGL -lGL -lz -lpthread
g++ $(ls $OUT/x86/src_*.o | grep -v _joy) $OUT/x86/pc_main.o $W/a/joy.o $W/a/joy_gba.o $(ls $W/*.o | grep -v "/main.o") -o $W/../joylink-cachalote -lEGL -lGL -lz -lpthread  # (cachalote with --gba: for tests/cable)
T=${PROGRAM:-$W/b/joy_test.bin}  # pc/joy_test.s, by devkitARM: arm-none-eabi-as, then arm-none-eabi-objcopy -O binary
[ -e $T ] || { arm-none-eabi-as $G/port/gba/pc/joy_test.s -o $W/a/t.elf && arm-none-eabi-objcopy -O binary $W/a/t.elf $T; }
N=${2:-1200}
(cd $W; GBX_ADDR=1 timeout 60 $OUT/joylink-gamecube $T $N) & A=$!; sleep 0.3
GBX_ADDR=2 timeout 60 $OUT/joylink-player none -R $([ "$GBX_WAY" = 1 ] && echo auto || echo join) -f $((N * 2)) -o $W/b -k 300:A,400:,500:sR,600: | tail -4; wait $A
