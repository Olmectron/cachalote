#!/bin/bash
# The controller ports with a make-believe Game Boy Advance, in WSL or on a Linux PC, after pc/build.sh x86: bash tests/joy.sh
set -e
cd "$(dirname "$0")/.."
OUT=${OUT:-$HOME/cachalote}/x86
g++ -std=c++20 -O2 -w -c tests/joytest.cpp -o $OUT/joytest.o
g++ $(ls $OUT/src_*.o $OUT/wiiu_*.o) $OUT/joytest.o -o $OUT/joytest -lEGL -lGL -lz
timeout 60 $OUT/joytest; timeout 60 $OUT/joytest apart
