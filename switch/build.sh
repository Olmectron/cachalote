#!/bin/bash
# The console's program, with devkitPro's devkitA64, libnx, switch-mesa and switch-glad. In devkitPro's shell: bash switch/build.sh
# Objects go to $OUT (build/switch), the program to $OUT/cachalote.nro
# GBA=folder: Toronja Loader's source, with its port/gba, for Game Boy Advances of players on other consoles on the controller ports
# TARGET=switch2: for the Switch 2, with ounce-devkit (libounce, its OpenGL and kaiHEN's memory for code), drako3d and uam2 (third_party/), to build/switch2
set -e
cd "$(dirname "$0")/.."
D=${DEVKITPRO:-/opt/devkitpro}; TARGET=${TARGET:-switch}; OUT=${OUT:-build/$TARGET}; mkdir -p $OUT
CXX="$D/devkitA64/bin/aarch64-none-elf-g++"
if [ $TARGET = switch2 ]; then
    NX=$D/libounce; ARCH="$(sed -n 's/^SWITCH2_CPU[[:space:]]*:=[[:space:]]*//p' $NX/switch2_cpu.mk) -mtp=soft -fPIE"
    INC="-D__SWITCH2__ -DDK_GPU_AMPERE=1 -isystem $D/portlibs/switch2/include -isystem $NX/include -Ithird_party/drako3d/compat -Ithird_party/drako3d/include"
    DK=${DK:-build/libs2}; TARGET=switch2 bash switch/libs.sh $DK
    LIBS="-Wl,--wrap=__nx_exit -L$D/portlibs/switch2/lib -L$D/portlibs/switch/lib -L$NX/lib third_party/uam2rt/uam2rt.o $DK/libdk.a $DK/libdrive.a -lglad -lEGL -lkaihen -lnx"  # (its own libEGL must be found first)
else
    NX=$D/libnx; ARCH="-march=armv8-a+crc+crypto+simd -mtune=cortex-a57 -mtp=soft -fPIE"
    INC="-I$NX/include -Ithird_party/deko3d/include"
    DK=${DK:-build/libs}; bash switch/libs.sh $DK
    LIBS="-L$D/portlibs/switch/lib -L$NX/lib $DK/uam.o $DK/libdk.a $DK/libdrive.a -lglad -lEGL -lglapi -ldrm_nouveau -lnx"
fi
FLAGS="$ARCH -std=gnu++20 -O2 -Wall -Wframe-larger-than=65536 -Wno-parentheses -Wno-unused-value -ffp-contract=off -ffunction-sections -fno-rtti -fno-exceptions -D__SWITCH__ $INC -I$D/portlibs/switch/include"
THEIRS=
if [ -n "$GBA" ]; then
    FLAGS="$FLAGS -DTORONJA_GBA -I$GBA/port/gba -I$GBA/third_party/3dsrecomp/runtime -Iswitch/gba"
    THEIRS="$(ls $GBA/port/gba/*.cpp $GBA/port/switch/localplay_switch.cpp 2>/dev/null | grep -v rec_none || true)"
    OUT_OF() { case $1 in "$GBA"/*) echo $OUT/gba_$(basename ${1%.cpp}).o;; *) echo $OUT/$(echo ${1%.cpp} | tr / _).o;; esac; }
else
    OUT_OF() { echo $OUT/$(echo ${1%.cpp} | tr / _).o; }
fi
OURS="$(ls switch/*.cpp n64/*.cpp wiiu/about.cpp wiiu/zar.cpp wiiu/disc.cpp)"  # (of the Wii U, what the list says of its games: another program runs them, carried in this one's file)
# (what consoles that play together must have alike: net/together.h)
echo "extern const char k_build[]; const char k_build[] = \"$(cat src/common.h src/disc/* src/gx/* src/hw/* src/net/* src/ppc/* n64/*.* | cksum | tr ' ' -)\";" > $OUT/build_id.cpp
$CXX $FLAGS -c $OUT/build_id.cpp -o $OUT/build_id.o
L=($OUT/build_id.o)
for f in $THEIRS; do
    o=$(OUT_OF $f)
    if [ ! -e $o ] || [ -n "$(find $GBA/port/gba $f -newer $o \( -name '*.h' -o -path $f \))" ]; then echo "$CXX $FLAGS -Wno-format-truncation -fno-strict-aliasing -c $f -o $o"; fi
done | xargs -P ${JOBS:-4} -I{} sh -c '{}'
for f in src/*/*.cpp $OURS; do
    o=$(OUT_OF $f); L+=($o)
    if [ ! -e $o ] || [ -n "$(find src switch n64 wiiu/*.h $f -newer $o \( -name '*.h' -o -path $f \))" ]; then echo "$CXX $FLAGS -c $f -o $o"; fi
done | xargs -P ${JOBS:-4} -I{} sh -c '{}'
for f in src/*/*.cpp $OURS $THEIRS; do L+=($(OUT_OF $f)); done
if [ $TARGET = switch2 ]; then LIBS="-Wl,--wrap=vi2PresentLayer $LIBS"; else LIBS="-Wl,--wrap=bqQueueBuffer,--wrap=viOpenDisplay $LIBS"; fi  # (how many pictures wait: src/gx/paint_dk.cpp; the screen: `beat` in switch/main.cpp)
LIBS="-Wl,--wrap=fsFileRead,--wrap=fsFileWrite $LIBS"  # (files into the program's memory: switch/memory.cpp)
[ $TARGET = switch2 ] || LIBS="-Wl,--wrap=__libnx_exception_entry $LIBS"  # (faults in translated code: switch/memory.cpp)
$CXX -specs=$NX/switch.specs $ARCH ${L[@]} -Wl,--gc-sections $LIBS -o $OUT/cachalote.elf
VERSION=$(sed -n 's/^#define VERSION "\(.*\)"/\1/p' src/version.h)
$D/tools/bin/nacptool --create "Cachalote" "Olmectron" "$VERSION" $OUT/cachalote.nacp
U=build/wiiu; [ $TARGET = switch ] || U=build/wiiu2
TARGET=$TARGET OUT=$U bash wiiu/switch/build.sh
mkdir -p $OUT/romfs; cp $U/cachalote-u.nro $OUT/romfs/; cksum < $U/cachalote-u.nro | tr -d '\r\n' > $OUT/romfs/cachalote-u.txt
$D/tools/bin/elf2nro $OUT/cachalote.elf $OUT/cachalote.nro --nacp=$OUT/cachalote.nacp --icon=switch/icon.jpg --romfsdir=$OUT/romfs
ls -la $OUT/cachalote.nro
