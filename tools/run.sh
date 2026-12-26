#!/bin/bash
# Runs a program on the PC's runner, in WSL: bash tools/run.sh x86|a64 options... (see the runner's usage)
W=$1; shift
cd ~/cachalote
if [ $W = a64 ]; then exec prlimit --core=1:1 qemu-aarch64 a64/cachalote "$@"; else exec prlimit --core=1:1 x86/cachalote "$@"; fi
