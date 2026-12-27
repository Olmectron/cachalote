#!/bin/bash
# The console's program for Wii U games. In devkitPro's shell: bash wiiu/switch/build.sh. Objects go to $OUT (build/wiiu), the program to $OUT/cachalote-u.nro
set -e
cd "$(dirname "$0")/../.."
D=${DEVKITPRO:-/opt/devkitpro}; OUT=${OUT:-build/wiiu}; mkdir -p $OUT
CXX="$D/devkitA64/bin/aarch64-none-elf-g++"; NX=$D/libnx; ARCH="-march=armv8-a+crc+crypto+simd -mtune=cortex-a57 -mtp=soft -fPIE"
DK=${DK:-build/libs}; [ -e $DK/uam.o ] || bash switch/libs.sh $DK
LIBS="-Wl,--wrap=__libnx_exception_entry -L$D/portlibs/switch/lib -L$NX/lib $DK/uam.o $DK/libdk.a -lz -lnx"
FLAGS="$ARCH -std=gnu++20 -O2 -Wall -Wno-parentheses -Wno-unused-value -Wno-invalid-offsetof -Wno-array-bounds -Wno-stringop-overflow -ffp-contract=off -ffunction-sections -fno-rtti -fno-exceptions -DCAFE -D__SWITCH__ -I$NX/include -Ithird_party/deko3d/include -I$D/portlibs/switch/include"
ALL="$(ls src/ppc/*.cpp src/disc/*.cpp wiiu/*.cpp wiiu/switch/*.cpp | grep -v 'wiiu/pc.cpp\|wiiu/paint_gl.cpp') switch/memory.cpp switch/small.cpp switch/pads.cpp src/icon/seen.cpp $(ls src/input/*.cpp) $(echo src/front/{chosen,settings,cartridges,filters,around,picture,screens}.cpp)"
L=()
for f in $ALL; do L+=($OUT/$(echo ${f%.cpp} | tr / _).o); done
for f in $ALL; do
    o=$OUT/$(echo ${f%.cpp} | tr / _).o
    if [ ! -e $o ] || [ -n "$(find src/ppc src/disc src/icon src/input src/front src/hw src/common.h src/version.h wiiu switch/memory.h switch/pads.h $f -newer $o \( -name '*.h' -o -path $f \))" ]; then echo "$CXX $FLAGS -c $f -o $o"; fi
done | xargs -P ${JOBS:-3} -I{} sh -c '{}'
$CXX -specs=$NX/switch.specs $ARCH ${L[@]} -Wl,--gc-sections $LIBS -o $OUT/cachalote-u.elf
$D/tools/bin/nacptool --create "Cachalote (Wii U)" "Olmectron" "$(sed -n 's/^#define VERSION "\(.*\)"/\1/p' src/version.h)" $OUT/cachalote-u.nacp
$D/tools/bin/elf2nro $OUT/cachalote-u.elf $OUT/cachalote-u.nro --nacp=$OUT/cachalote-u.nacp --icon=switch/icon.jpg
ls -la $OUT/cachalote-u.nro
