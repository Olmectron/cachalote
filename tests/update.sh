#!/bin/bash
# tests/update.cpp, in WSL or on a Linux PC; with "switch" or "switch2", from GitHub itself
set -e
cd "$(dirname "$0")/.."
OUT=${OUT:-$HOME/cachalote}; mkdir -p $OUT
g++ -std=c++20 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -ffunction-sections -fdata-sections -Wl,--gc-sections tests/update.cpp src/net/update.cpp src/icon/*.cpp src/front/picture.cpp src/disc/*.cpp src/hw/nand.cpp src/hw/store.cpp src/front/banner.cpp \
    src/gx/texture*.cpp -o $OUT/updatetest -lz -lpthread
$OUT/updatetest "$@"
