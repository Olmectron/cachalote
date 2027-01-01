#!/bin/bash
# tests/report.cpp, in WSL or on a Linux PC
set -e
cd "$(dirname "$0")/.."
OUT=${OUT:-$HOME/cachalote}; mkdir -p $OUT
g++ -std=c++20 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined tests/report.cpp src/net/report.cpp src/net/page.cpp -o $OUT/reporttest -lpthread
$OUT/reporttest
