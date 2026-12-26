#!/bin/bash
# tests/icontest.cpp, in WSL or on a Linux PC
set -e
cd "$(dirname "$0")/.."
OUT=${OUT:-$HOME/cachalote}; mkdir -p $OUT
g++ -std=c++20 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -ffunction-sections -fdata-sections -Wl,--gc-sections -DICON_SUM=0xcb2f43ed7969d410ull tests/icontest.cpp src/icon/*.cpp src/front/banner.cpp \
    src/disc/*.cpp src/gx/texture*.cpp src/hw/nand.cpp src/hw/store.cpp -o $OUT/icontest -lz
$OUT/icontest
