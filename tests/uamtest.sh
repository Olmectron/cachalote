#!/bin/bash
# tests/uamtest.cpp for the console: bash tests/uamtest.sh OUT, in devkitPro's shell, after switch/libs.sh. It reads /cachalote/uamtest/*.bin (saves/ID/programs.bin of some games)
set -e
cd "$(dirname "$0")/.."
D=${DEVKITPRO:-/opt/devkitpro}; NX=$D/libnx; OUT=${1:-build}; A=$D/devkitA64/bin/aarch64-none-elf-
ARCH="-march=armv8-a+crc+crypto+simd -mtune=cortex-a57 -mtp=soft -fPIE"
cat > $OUT/uamtest_main.cpp <<'M'
#include <dirent.h>
#include <switch.h>
#include <string>
#include <vector>
#define main uamtest
#include "tests/uamtest.cpp"
#undef main
int main() {
    freopen("sdmc:/cachalote/uamtest.txt", "w", stdout);
    std::vector<std::string> f = {"uamtest", "3", "1"};
    if (DIR *d = opendir("sdmc:/cachalote/uamtest")) { while (dirent *e = readdir(d)) f.push_back(std::string("sdmc:/cachalote/uamtest/") + e->d_name); closedir(d); }
    std::vector<char *> a;
    for (std::string &s : f) a.push_back(s.data());
    for (const char *n : {"2", "3"}) f[1] = n, a[1] = f[1].data(), uamtest(a.size(), a.data());
    fclose(stdout);
}
M
${A}g++ $ARCH -std=gnu++20 -O2 -w -D__SWITCH__ -I. -I$NX/include $OUT/uamtest_main.cpp src/gx/shaders.cpp switch/small.cpp $EXTRA -specs=$NX/switch.specs build/libs/uam.o -L$NX/lib -lnx -o $OUT/uamtest.elf
$D/tools/bin/elf2nro $OUT/uamtest.elf $OUT/uamtest.nro; ls -la $OUT/uamtest.nro
