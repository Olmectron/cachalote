// A disc's decryption, by tables and by the processor's own instructions: both must say the same number, and the standard's own example (FIPS 197, C.1) be right.
// g++ -std=c++20 -O2 -I. tests/aestest.cpp src/disc/*.cpp, and aarch64-linux-gnu-g++ -static -march=armv8-a+crypto with the same, under qemu
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "src/disc/disc.h"
void log_line(const char *, ...) {}
int main() {
    static u8 in[1 << 20], out[1 << 20];
    u8 key[16], iv[16];
    for (u32 k = 0; k < 16; k++) key[k] = k, iv[k] = 0;
    const u8 c[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    aes_decrypt(key, iv, c, out, 16);
    bool good = true;
    for (u32 k = 0; k < 16; k++) good &= out[k] == k * 0x11;
    printf("the standard's: %s\n", good ? "right" : "WRONG");
    srand(1);
    for (u8 &x : in) x = rand();
    u64 h = 14695981039346656037ull;
    const auto sum = [&](const u8 *p, u32 n) { for (u32 k = 0; k < n; k++) h = (h ^ p[k]) * 1099511628211ull; };
    for (u32 t = 0; t < 400; t++) {
        for (u32 k = 0; k < 16; k++) key[k] = rand(), iv[k] = rand();
        const u32 n = rand() % 4096 / 16 * 16, at = rand() % 1000 * 16;
        if (t & 1) memcpy(out, in + at, n), aes_decrypt(key, iv, out, out, n); else aes_decrypt(key, iv, in + at, out, n);
        sum(out, n), sum(iv, 16);
    }
    printf("%016llx\n", (unsigned long long)h);
    return !good;
}
