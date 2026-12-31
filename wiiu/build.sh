#!/bin/bash
# Builds the PC's runner of Wii U programs in WSL or on Linux: bash wiiu/build.sh [x86|a64]. In ~/tgw-u/<which>/cachalote-u
set -e
cd "$(dirname "$0")/.."
W=${1:-x86}; OUT=${OUT:-$HOME/tgw-u}/$W; mkdir -p $OUT
[ $W = a64 ] && CXX="aarch64-linux-gnu-g++ -static -DNO_GL" || CXX=g++
FLAGS="-std=c++20 -O2 -g1 -DCAFE -Wall -Wno-parentheses -Wno-unused-value -Wno-invalid-offsetof -Wno-array-bounds -Wno-stringop-overflow -ffp-contract=off"
ALL="$(ls src/ppc/*.cpp src/disc/*.cpp wiiu/*.cpp) src/input/link.cpp src/input/controls.cpp src/input/mic.cpp"
[ $W = a64 ] && ALL=$(echo $ALL | tr ' ' '\n' | grep -v "wiiu/paint_gl")
L=()
for f in $ALL; do
    o=$OUT/$(echo ${f%.cpp} | tr / _).o; L+=($o)
    case $f in src/*) with=;; *) with=wiiu;; esac
    if [ ! -e $o ] || [ -n "$(find src/ppc src/disc src/input src/hw src/common.h $with -newer $o \( -name '*.h' -o -path $f \))" ]; then echo "$CXX $FLAGS -c $f -o $o"; fi
done > $OUT/todo.$$
xargs -P ${JOBS:-3} -I{} sh -c '{}' < $OUT/todo.$$ || { rm -f $OUT/todo.$$; exit 1; }
rm -f $OUT/todo.$$
[ $W = a64 ] && LIBS= || LIBS="-lEGL -lGL -lz"
$CXX ${L[@]} -o $OUT/cachalote-u $LIBS
echo built $OUT/cachalote-u
