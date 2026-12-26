#!/bin/bash
# bash tests/lan/run.sh RUNNER lan.dol [fields]: two copies of the PC's runner (pc/build.sh with GBA=), each with the program, joined by the adapter.
# GBX_WAY, GBX_LOSS and GBX_DELAY: as tests/joylink.sh
Q=; file -L "$1" | grep -q aarch64 && Q=qemu-aarch64
W=$(mktemp -d); mkdir $W/1 $W/2; F=${3:-1200}
for k in 1 2; do (cd $W/$k; GBX_ADDR=$((${A:-0} + k)) timeout ${T:-50} stdbuf -oL $Q $1 --no-gl --frames $F --pace --together $((2 - k)) --cable "$2" > log 2>&1) & done; wait
for k in 1 2; do echo "-- $k"; grep -av "^\[gba\]" $W/$k/log | tail -14; done; rm -r $W
