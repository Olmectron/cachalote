// A picture to a texture's blocks: a row at a time, against a point at a time.
// g++ -std=c++20 -O2 tests/blocks.cpp && ./a.out
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

#include "../src/gx/blocks.h"

int main() {
    std::mt19937 rnd(5);
    u32 right = 0, wrong = 0;
    for (u32 n = 0; n < 4000; n++) {
        const u32 format = rnd() % 12, cols = n & 1 ? 1 + rnd() % 70 : 8 * (1 + rnd() % 9), rows = n & 1 ? 1 + rnd() % 40 : 4 * (1 + rnd() % 10), pitch = cols + rnd() % 9;
        const u32 pw = n % 5 ? cols : 1 + rnd() % cols, ph = n % 5 ? rows : 1 + rnd() % rows, stride = (cols + 7) / 4 * 64;
        std::vector<u8> px(4 * pitch * (rows + 8)), a(stride * (rows + 8), 0xCD), b = a;
        for (u8 &x : px) x = rnd() >> 7;
        blocks::plain(a.data(), stride, format, cols, rows, px.data(), pw, ph, pitch), blocks::make(b.data(), stride, format, cols, rows, px.data(), pw, ph, pitch);
        a == b ? right++ : wrong++;
        if (a != b) printf("format %u, %ux%u of %ux%u\n", format, cols, rows, pw, ph);
    }
    printf("%u right, %u wrong\n", right, wrong);
    std::vector<u8> px(4 * 512 * 240, 0x55), to(320 * 240 * 4);
    for (u32 format : {4u, 5u, 6u, 11u, 8u}) for (u32 way = 0; way < 2; way++) {
        const auto from = std::chrono::steady_clock::now();
        for (u32 k = 0; k < 50; k++) (way ? blocks::make : blocks::plain)(to.data(), format == 6 ? 5120 : format == 8 ? 1280 : 2560, format, 320, 240, px.data(), 320, 240, 512);
        printf("format %u, %s: %.3f ms\n", format, way ? "a row at a time" : "a point at a time", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / 50);
    }
    return wrong != 0;
}
