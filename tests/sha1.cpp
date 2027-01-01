// The sum of what the Wii's shop sold (src/disc/wad.cpp), plain and by the processor's own instructions: both must say the same number, and the standard's own examples be right.
// g++ -std=c++20 -O2 -I. tests/sha1.cpp src/disc/*.cpp, and aarch64-linux-gnu-g++ -static -march=armv8-a+crypto with the same, under qemu
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "src/disc/disc.h"
void log_line(const char *, ...) {}
int main() {
    bool good = true;
    const auto is = [&](const char *t, const char *what) {
        char s[41];
        const auto h = sha1((const u8 *)t, strlen(t));
        for (u32 k = 0; k < 20; k++) snprintf(s + 2 * k, 3, "%02x", h[k]);
        good &= !strcmp(s, what);
    };
    is("", "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    is("abc", "a9993e364706816aba3e25717850c26c9cd0d89d");
    is("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    printf("the standard's: %s\n", good ? "right" : "WRONG");
    static u8 in[1 << 16];
    srand(1);
    for (u8 &x : in) x = rand();
    u64 all = 14695981039346656037ull;
    for (u32 n = 0; n < 3000; n++) {
        const u32 at = rand() % 1000, size = n < 300 ? n : rand() % 60000;
        for (const u8 x : sha1(in + at, size)) all = (all ^ x) * 1099511628211ull;
    }
    printf("%016llx\n", (unsigned long long)all);
    return !good;
}
