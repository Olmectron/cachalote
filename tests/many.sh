#!/bin/bash
# tests/run.sh's check in several processes at once: bash tests/many.sh [rounds each] [an instruction's name]
cd "$(dirname "$0")/.."
OUT=${OUT:-$HOME/cachalote}
BUILD_ONLY=1 OUT=$OUT bash tests/run.sh || exit 1
for s in 0 1 2 3; do prlimit --core=1:1 qemu-aarch64 $OUT/difftest ${1:-1500} $((s * 1000000 + ${FIRST:-1})) $2 > $OUT/p$s.txt 2>&1 & done; wait
head -${LINES_:-45} $OUT/p0.txt; for s in 1 2 3; do echo "--"; tail -2 $OUT/p$s.txt; done
