#!/bin/bash
# deko3d and uam (third_party/), for the Switch 1's program: bash switch/libs.sh OUT; made once, kept in OUT
# DK_DEBUG=1: with deko3d's checks (another OUT)
set -e
cd "$(dirname "$0")/.."
D=${DEVKITPRO:-/opt/devkitpro}; OUT=${1:-build/libs}; mkdir -p $OUT/uam $OUT/dk
A=$D/devkitA64/bin/aarch64-none-elf-; ARCH="-march=armv8-a+crc+crypto+simd -mtune=cortex-a57 -mtp=soft -fPIE -O2 -g0 -w -ffunction-sections -D__SWITCH__ -I$D/libnx/include"
CHECKS=-DNDEBUG=1; [ -z "$DK_DEBUG" ] || CHECKS=-DDEBUG=1  # (deko3d's own checks of each call)
K=third_party/deko3d; U=third_party/uam
{
    for f in $K/source/*.cpp $K/source/maxwell/*.cpp; do
        o=$OUT/dk/$(echo ${f#$K/source/} | tr / _).o
        [ -e $o ] || echo "${A}g++ $ARCH -fno-rtti -fno-exceptions -std=gnu++17 -D__DK_INTERNAL__ $CHECKS -I$K/include -I$K/generated -I$K/source -I$K/source/maxwell -c $f -o $o"
    done
    I=$(sed -n "s#^-I#-I$U/#p" $U/sources.txt | tr -d '\r' | tr '\n' ' ')
    for f in $(grep -v '^#\|^-I' $U/sources.txt | tr -d '\r') source/uam_lib.cpp; do
        o=$OUT/uam/$(echo $f | tr / _).o
        case $f in *.cpp) c="g++ -std=gnu++17";; *) c="gcc -std=gnu99";; esac
        [ -e $o ] || echo "$A$c $ARCH -fsigned-char -DNDEBUG -DDESKTOP -D_USE_MATH_DEFINES -D_GNU_SOURCE -DHAVE_POSIX_MEMALIGN -DPACKAGE_STRING='\"uam\"' -DPACKAGE_VERSION='\"1\"' $I -I$U/source -c $U/$f -o $o"
    done
} > $OUT/todo
xargs -P 4 -d '\n' -I{} sh -c '{}' < $OUT/todo
[ $OUT/libdk.a -nt $OUT/todo ] || { rm -f $OUT/libdk.a; ${A}gcc-ar rcs $OUT/libdk.a $OUT/dk/*.o; }
# (uam has Mesa's names, as switch-mesa's libraries: one object that shows only what's called)
[ $OUT/uam.o -nt $OUT/todo ] || {
    ${A}g++ -r -nostdlib -Wl,--force-group-allocation -o $OUT/uam-all.o $OUT/uam/*.o
    R=; for n in malloc calloc realloc free strdup strndup; do R="$R --redefine-sym $n=small_$n"; done  # (switch/small.cpp)
    ${A}objcopy --keep-global-symbol=uam_compile_mem --keep-global-symbol=uam_free --keep-global-symbol=uam_id $R --redefine-sym aligned_alloc=small_aligned $OUT/uam-all.o $OUT/uam.o; rm $OUT/uam-all.o
}
ls -la $OUT/libdk.a $OUT/uam.o
