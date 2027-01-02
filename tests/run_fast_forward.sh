#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export work
printf '%s\n' tests/fast_forward.cpp src/input/{options,controls,mic}.cpp src/front/{settings,screens,around,cartridges,filters,gameboy}.cpp src/mods/{codes,search}.cpp src/net/shelf.cpp |
    xargs -P "${JOBS:-4}" -n 1 bash -c 'g++ -std=c++20 -O1 -ffunction-sections -fdata-sections -c "$1" -o "$work/${1##*/}.o"' --
g++ -Wl,--gc-sections "$work"/*.o -o "$work/fast"
(cd "$work"; ./fast)
