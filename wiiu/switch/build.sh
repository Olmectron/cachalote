#!/bin/bash
# The console's program for Wii U games. In devkitPro's shell: bash wiiu/switch/build.sh. Objects go to $OUT (build/wiiu), the program to $OUT/cachalote-u.nro
# TARGET=switch2: for the Switch 2, with ounce-devkit, to build/wiiu2
set -e
cd "$(dirname "$0")/../.."
D=${DEVKITPRO:-/opt/devkitpro}; TARGET=${TARGET:-switch}
CXX="$D/devkitA64/bin/aarch64-none-elf-g++"
if [ $TARGET = switch2 ]; then
    OUT=${OUT:-build/wiiu2}; NX=$D/libounce; ARCH="$(sed -n 's/^SWITCH2_CPU[[:space:]]*:=[[:space:]]*//p' $NX/switch2_cpu.mk) -mtp=soft -fPIE"
    DK=${DK:-build/libs2}; TARGET=switch2 bash switch/libs.sh $DK
    INC="-D__SWITCH2__ -DDK_GPU_AMPERE=1 -isystem $D/portlibs/switch2/include -isystem $NX/include -Ithird_party/drako3d/compat -Ithird_party/drako3d/include"
    LIBS="-Wl,--wrap=__nx_exit,--wrap=fsFileRead,--wrap=fsFileWrite -L$D/portlibs/switch2/lib -L$D/portlibs/switch/lib -L$NX/lib third_party/uam2rt/uam2rt.o $DK/libdk.a $DK/libdrive.a -lz -lkaihen -lnx"
else
    OUT=${OUT:-build/wiiu}; NX=$D/libnx; ARCH="-march=armv8-a+crc+crypto+simd -mtune=cortex-a57 -mtp=soft -fPIE"
    DK=${DK:-build/libs}; bash switch/libs.sh $DK
    INC="-I$NX/include -Ithird_party/deko3d/include"
    LIBS="-Wl,--wrap=__libnx_exception_entry,--wrap=fsFileRead,--wrap=fsFileWrite -L$D/portlibs/switch/lib -L$NX/lib $DK/uam.o $DK/libdk.a $DK/libdrive.a -lz -lnx"
fi
mkdir -p $OUT
FLAGS="$ARCH -std=gnu++20 -O2 -Wall -Wframe-larger-than=65536 -Wno-parentheses -Wno-unused-value -Wno-invalid-offsetof -Wno-array-bounds -Wno-stringop-overflow -ffp-contract=off -ffunction-sections -fno-rtti -fno-exceptions -DCAFE -D__SWITCH__ $INC -I$D/portlibs/switch/include"
ALL="$(ls src/ppc/*.cpp src/disc/*.cpp wiiu/*.cpp wiiu/switch/*.cpp | grep -v 'wiiu/pc.cpp\|wiiu/paint_gl.cpp') switch/memory.cpp switch/small.cpp switch/leave.cpp switch/heap.cpp switch/pads.cpp switch/mic.cpp switch/feel.cpp switch/places.cpp $(ls src/places/*.cpp) src/icon/seen.cpp $(ls src/input/*.cpp src/mods/co*.cpp src/mods/search.cpp) $(echo src/front/{chosen,guide,settings,cartridges,gameboy,filters,around,picture,screens}.cpp) src/net/shelf.cpp"
L=()
for f in $ALL; do L+=($OUT/$(echo ${f%.cpp} | tr / _).o); done
for f in $ALL; do
    o=$OUT/$(echo ${f%.cpp} | tr / _).o
    if [ ! -e $o ] || [ -n "$(find src/ppc src/disc src/icon src/input src/front src/hw src/places src/mods src/common.h src/version.h wiiu switch/memory.h switch/heap.h switch/pads.h switch/mic.h switch/feel.h switch/places.h $f -newer $o \( -name '*.h' -o -path $f \))" ]; then echo "$CXX $FLAGS -c $f -o $o"; fi
done | xargs -P ${JOBS:-3} -I{} sh -c '{}'
$CXX -specs=$NX/switch.specs $ARCH ${L[@]} -Wl,--gc-sections $LIBS -o $OUT/cachalote-u.elf
$D/tools/bin/nacptool --create "Cachalote (Wii U)" "Olmectron" "$(sed -n 's/^#define VERSION "\(.*\)"/\1/p' src/version.h)" $OUT/cachalote-u.nacp
$D/tools/bin/elf2nro $OUT/cachalote-u.elf $OUT/cachalote-u.nro --nacp=$OUT/cachalote-u.nacp --icon=switch/icon.jpg
ls -la $OUT/cachalote-u.nro
