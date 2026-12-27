// A Wii disc's image or a .wad, opened with a common key's file: what it is, the FNV-1a of its first BYTES read in pieces of odd sizes, and each file's.
// wiidisc IMAGE KEY BYTES. For tests/wiidisc.py
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../src/disc/disc.h"
void log_line(const char *, ...) {}
int main(int, char **v) {
    std::string why;
    const auto d = open_disc(v[1], v[2], why);
    if (!d) return puts(why.c_str()), 1;
    const u64 n = strtoull(v[3], nullptr, 10);
    u64 h = 0xCBF29CE484222325ull;
    u32 step = 1;
    std::vector<u8> b(200000);
    for (u64 k = 0; k < n; k += step, step = step * 7 % 199999 + 1) {
        const u32 m = (u32)std::min<u64>(step, n - k);
        if (!d->read(k, b.data(), m)) return printf("not read at %llu\n", (unsigned long long)k), 1;
        for (u32 j = 0; j < m; j++) h = (h ^ b[j]) * 0x100000001B3ull;
    }
    // (and again from the end, as nothing a game does goes in order)
    u64 back = 0;
    for (u64 k = n; k; ) { const u32 m = (u32)std::min<u64>(31001, k); k -= m, d->read(k, b.data(), m); for (u32 j = 0; j < m; j++) back += b[j]; }
    printf("%.6s %s %s, %016llx %llu", d->id, d->wii ? "Wii" : "GameCube", d->title.c_str(), (unsigned long long)h, (unsigned long long)back);
    for (const auto &f : d->files()) {
        std::vector<u8> all(f.size);
        const bool good = d->read(f.at, all.data(), f.size);
        u64 s = 0xCBF29CE484222325ull;
        for (u8 x : all) s = (s ^ x) * 0x100000001B3ull;
        printf(", %s %u %016llx%s", f.path.c_str(), f.size, (unsigned long long)s, good ? "" : " NOT READ");
    }
    puts("");
}
