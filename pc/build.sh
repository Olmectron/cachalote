#!/bin/bash
# Builds the PC's runner in WSL or on Linux: bash pc/build.sh [x86|a64]. In ~/cachalote/<which>/cachalote
# GBA=folder: Toronja Loader's source, for the link with other consoles: other programs on this PC, each with its GBX_ADDR (in ~/cachalote/<which>-link)
set -e
cd "$(dirname "$0")/.."
W=${1:-x86}; OUT=${OUT:-$HOME/cachalote}/$W${GBA:+-link}; mkdir -p $OUT
[ $W = a64 ] && CXX="aarch64-linux-gnu-g++ -static -DNO_GL" || CXX=g++
SKIP=n64/make_a64.cpp; [ $W = a64 ] && SKIP="src/gx/render.cpp\|src/gx/paint.cpp\|n64/make_x64.cpp"
FLAGS="-std=c++20 -O2 -Wall -Wno-parentheses -Wno-unused-value -ffp-contract=off"; [ $W = a64 ] || FLAGS="$FLAGS -mavx2"
L=($OUT/build_id.o)
if [ -n "$GBA" ]; then
    FLAGS="$FLAGS -DTORONJA_GBA -I$GBA/port/gba -I$GBA/third_party/3dsrecomp/runtime"
    for f in $(ls $GBA/port/gba/*.cpp | grep -v "/rec") $GBA/port/gba/rec_none.cpp $GBA/port/gba/pc/localplay_pc.cpp; do
        o=$OUT/gba_$(basename ${f%.cpp}).o; L+=($o)
        if [ ! -e $o ] || [ $f -nt $o ]; then echo "$CXX $FLAGS -w -fno-strict-aliasing -c $f -o $o" >> $OUT/theirs.$$; fi
    done
    [ -e $OUT/theirs.$$ ] && xargs -P ${JOBS:-4} -I{} sh -c '{}' < $OUT/theirs.$$; rm -f $OUT/theirs.$$
fi
echo "extern const char k_build[]; const char k_build[] = \"$(cat src/common.h src/disc/* src/gx/* src/hw/* src/net/* src/ppc/* n64/*.* | cksum | tr ' ' -)\";" > $OUT/build_id.cpp
$CXX $FLAGS -c $OUT/build_id.cpp -o $OUT/build_id.o
ALL="$(ls src/*/*.cpp n64/*.cpp pc/main.cpp pc/dsp_real.cpp wiiu/about.cpp wiiu/zar.cpp wiiu/disc.cpp | grep -v $SKIP)"
for f in $ALL; do
    o=$OUT/$(echo ${f%.cpp} | tr / _).o; L+=($o)
    if [ ! -e $o ] || [ -n "$(find src n64 wiiu/*.h $f -newer $o \( -name '*.h' -o -path $f \))" ]; then echo "$CXX $FLAGS -c $f -o $o"; fi
done | xargs -P ${JOBS:-4} -I{} sh -c '{}'
for f in $ALL; do L+=($OUT/$(echo ${f%.cpp} | tr / _).o); done
[ $W = a64 ] && LIBS= || LIBS="-lEGL -lGL -lz"
$CXX ${L[@]} -o $OUT/cachalote $LIBS
