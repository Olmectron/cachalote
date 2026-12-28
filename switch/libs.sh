#!/bin/bash
# deko3d and uam (third_party/), for the Switch 1's program: bash switch/libs.sh OUT; kept in OUT, and what has changed since is made again
# TARGET=switch2: drako3d, which is deko3d for that chip (its compiler comes made: third_party/uam2rt)
# DK_DEBUG=1: with deko3d's checks (another OUT)
set -e
cd "$(dirname "$0")/.."
D=${DEVKITPRO:-/opt/devkitpro}; OUT=${1:-build/libs}; mkdir -p $OUT/uam $OUT/dk
A=$D/devkitA64/bin/aarch64-none-elf-; ARCH="-march=armv8-a+crc+crypto+simd -mtune=cortex-a57 -mtp=soft -fPIE -O2 -g0 -w -ffunction-sections -D__SWITCH__ -I$D/libnx/include"
newest() { find "$@" -type f \( -name '*.h' -o -name '*.inc' -o -name sources.txt \) -printf '%T@ %p\n' | sort -rn | head -1 | cut -d' ' -f2-; }  # (of the headers: all depends on it)
fresh() { [ $1 -nt $2 ] && [ $1 -nt $H ]; }
stands() { [ -e $1 ] && [ -z "$(find $2 -name '*.o' -newer $1 | head -1)" ]; }  # (none of its parts is newer)
CHECKS=-DNDEBUG=1; [ -z "$DK_DEBUG" ] || CHECKS=-DDEBUG=1  # (deko3d's own checks of each call)
if [ "$TARGET" = switch2 ]; then
    K=third_party/drako3d; NX=$D/libounce; H=$(newest $K)
    ARCH="$(sed -n 's/^SWITCH2_CPU[[:space:]]*:=[[:space:]]*//p' $NX/switch2_cpu.mk) -mtp=soft -fPIE -O2 -g0 -w -ffunction-sections -D__SWITCH__ -I$NX/include"
    declare -A SEEN  # (each name once: the first of the chip's own, the older one's and everyone's)
    for f in $K/source/ampere/*.cpp $K/source/maxwell/*.cpp $K/source/*.cpp; do
        n=$(basename $f .cpp); [ -z "${SEEN[$n]}" ] || continue; SEEN[$n]=1
        fresh $OUT/dk/$n.o $f || echo "${A}g++ $ARCH -fno-rtti -fno-exceptions -std=gnu++17 -D__DK_INTERNAL__ -DDK_GPU_AMPERE=1 $CHECKS -I$K/include -I$K/source/ampere -I$K/source/maxwell -I$K/source -I$K/generated -c $f -o $OUT/dk/$n.o"
    done > $OUT/todo
    xargs -P ${JOBS:-3} -d '\n' -I{} sh -c '{}' < $OUT/todo
    stands $OUT/libdk.a $OUT/dk || { rm -f $OUT/libdk.a; ${A}gcc-ar rcs $OUT/libdk.a $OUT/dk/*.o; }
    ls -la $OUT/libdk.a; exit
fi
K=third_party/deko3d; U=third_party/uam
{
    H=$(newest $K)
    for f in $K/source/*.cpp $K/source/maxwell/*.cpp; do
        o=$OUT/dk/$(echo ${f#$K/source/} | tr / _).o
        fresh $o $f || echo "${A}g++ $ARCH -fno-rtti -fno-exceptions -std=gnu++17 -D__DK_INTERNAL__ $CHECKS -I$K/include -I$K/generated -I$K/source -I$K/source/maxwell -c $f -o $o"
    done
    H=$(newest $U); I=$(sed -n "s#^-I#-I$U/#p" $U/sources.txt | tr -d '\r' | tr '\n' ' ')
    for f in $(grep -v '^#\|^-I' $U/sources.txt | tr -d '\r') source/uam_lib.cpp; do
        o=$OUT/uam/$(echo $f | tr / _).o
        case $f in *.cpp) c="g++ -std=gnu++17";; *) c="gcc -std=gnu99";; esac
        fresh $o $U/$f || echo "$A$c $ARCH -fsigned-char -DNDEBUG -DDESKTOP -D_USE_MATH_DEFINES -D_GNU_SOURCE -DHAVE_POSIX_MEMALIGN -DPACKAGE_STRING='\"uam\"' -DPACKAGE_VERSION='\"1\"' $I -I$U/source -c $U/$f -o $o"
    done
} > $OUT/todo
xargs -P 4 -d '\n' -I{} sh -c '{}' < $OUT/todo
stands $OUT/libdk.a $OUT/dk || { rm -f $OUT/libdk.a; ${A}gcc-ar rcs $OUT/libdk.a $OUT/dk/*.o; }
# (uam has Mesa's names, as switch-mesa's libraries: one object that shows only what's called)
stands $OUT/uam.o $OUT/uam || {
    ${A}g++ -r -nostdlib -Wl,--force-group-allocation -o $OUT/uam-all.o $OUT/uam/*.o
    R=; for n in malloc calloc realloc free strdup strndup; do R="$R --redefine-sym $n=small_$n"; done  # (switch/small.cpp)
    ${A}objcopy --keep-global-symbol=uam_compile_mem --keep-global-symbol=uam_free --keep-global-symbol=uam_id $R --redefine-sym aligned_alloc=small_aligned $OUT/uam-all.o $OUT/uam.o; rm $OUT/uam-all.o
}
ls -la $OUT/libdk.a $OUT/uam.o
