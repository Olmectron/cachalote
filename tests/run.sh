#!/bin/bash
# The translator's check, in WSL or on a Linux PC: bash tests/run.sh [rounds] [first seed] [an instruction's name]
set -e
cd "$(dirname "$0")/.."
OUT=${OUT:-$HOME/cachalote}; mkdir -p $OUT
CXX="aarch64-linux-gnu-g++ -std=c++20 -O1 -w -static -ffp-contract=off"
for f in src/ppc/translate src/ppc/step tests/difftest; do
    o=$OUT/$(basename $f).o
    if [ ! -e $o ] || [ -n "$(find src/ppc src/common.h $f.cpp -newer $o \( -name '*.h' -o -path "$f.cpp" \))" ]; then $CXX -c $f.cpp -o $o & fi
done; wait
$CXX $OUT/translate.o $OUT/step.o $OUT/difftest.o -o $OUT/difftest
[ -n "$BUILD_ONLY" ] || prlimit --core=1:1 qemu-aarch64 $OUT/difftest "$@"
