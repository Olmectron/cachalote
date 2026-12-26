// The Zstandard decoder against the system's library: g++ -std=c++20 -O2 tests/zstdtest.cpp src/disc/zstd.cpp -lzstd
#include <zstd.h>

#include <cstdio>
#include <random>

#include "../src/disc/zstd.h"

int main() {
    std::mt19937 r(1);
    u32 wrong = 0, n = 0;
    for (; n < 1500; n++) {
        std::vector<u8> a(r() % (n % 10 ? 40000 : 600000)), z(ZSTD_compressBound(a.size())), b;
        const u32 kind = r() % 5, few = 1 + r() % 255;
        for (size_t k = 0; k < a.size(); k++)
            a[k] = kind == 0 ? r() : kind == 1 ? r() % few : kind == 2 ? (r() % 9 && k > 300 ? a[k - 1 - r() % few] : r()) : kind == 3 ? __builtin_ctz(r() | 1u << 31) * few : k > 5000 && r() % 500 ? a[k - 5000] : r();
        z.resize(ZSTD_compress(z.data(), z.size(), a.data(), a.size(), 1 + r() % (a.size() > 100000 ? 9 : 22)));
        if (!zstd_decode(z.data(), z.size(), b) || a != b) { if (wrong++ < 5) printf("round %u: %zu bytes of kind %u, %zu packed, came out %zu\n", n, a.size(), kind, z.size(), b.size()); }
        for (u32 k = 0; k < 3 && !z.empty(); k++) z[r() % z.size()] = r(), zstd_decode(z.data(), r() % (z.size() + 1), b);  // (damaged: it must only not crash)
    }
    printf("%u rounds, %u wrong\n", n, wrong);
    return wrong != 0;
}
