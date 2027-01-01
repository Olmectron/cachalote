// The textures' formats, all of them and at any size: what src/gx/texture.cpp makes has to be what making it a point at a time does (decode_plain.h); and how long it takes
//   g++ -std=gnu++20 -O2 tests/decode.cpp src/gx/texture.cpp -o decode && ./decode
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

#include "../src/gx/render.h"
#include "decode_plain.h"

int main() {
    static constexpr u32 formats[] = {0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 14, 7};
    std::mt19937 any(1);
    std::vector<u8> in(1 << 23), tlut(32768);
    for (u8 &b : in) b = any();
    for (u8 &b : tlut) b = any();
    u32 wrong = 0, tried = 0;
    for (u32 f : formats) for (u32 k = 0; k < 400; k++) {
        const u32 w = 1 + any() % 70, h = 1 + any() % 40, tf = k % 3;
        std::vector<u8> a(4 * w * h + 64, 0xAA), b = a;
        const u8 *from = &in[any() % 65536 & ~31u];
        decode_texture(a.data(), from, w, h, f, tlut.data(), tf), plain::decode(b.data(), from, w, h, f, tlut.data(), tf), tried++;
        if (a != b && ++wrong < 9) printf("format %u, %u by %u: another\n", f, w, h);
    }
    std::vector<u8> out(4 << 20);
    for (u32 f : formats) {
        double ms[2];
        for (u32 how = 0; how < 2; how++) {
            const auto t0 = std::chrono::steady_clock::now();
            for (u32 k = 0; k < 8; k++) (how ? decode_texture : plain::decode)(out.data(), in.data(), 1024, 1024, f, tlut.data(), 1);
            ms[how] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 8;
        }
        printf("format %2u: %6.2f ms, now %5.2f\n", f, ms[0], ms[1]);
    }
    printf("%u tried, %u wrong\n", tried, wrong);
    return wrong != 0;
}
