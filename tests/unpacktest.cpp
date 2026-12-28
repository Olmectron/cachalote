// The Wii U's zlib (wiiu/unpack.cpp) against the system's: random texts packed with each window kind, given and taken in pieces of random sizes
// g++ -std=c++20 -O2 -Isrc -Iwiiu tests/unpacktest.cpp -lz
#include <zlib.h>
#include <random>
#include <cstdio>
#define inflateInit2_ our_init2
#define inflateInit_ our_init
#define inflateReset our_reset
#define inflateEnd our_end
#define inflate our_inflate
#include "../wiiu/unpack.cpp"
#undef inflateInit2_
#undef inflateInit_
#undef inflateReset
#undef inflateEnd
#undef inflate
u8 *g_mem; Library *g_libraries; Thread *g_now;
void plat_lock() {} void plat_unlock() {}
void log_line(const char *, ...) {}
bool putting_off(const Cpu &) { return false; }
int main() {
    g_mem = (u8 *)calloc(1, 64 << 20);
    std::mt19937 r(5);
    int bad = 0, n = 0;
    for (int t = 0; t < 600; t++) {
        const size_t size = r() % (t % 10 ? 60000 : 900000);
        std::vector<u8> d(size);
        const int kind = r() % 4;
        for (size_t k = 0; k < size; k++) d[k] = kind == 0 ? r() : kind == 1 ? "abcde \n"[r() % 7] : kind == 2 && k > 300 ? d[k - 1 - r() % 300] : (u8)(k >> 8);
        const int w[] = {15, -15, 31, 47}, how = w[t % 4];
        z_stream z{};
        deflateInit2(&z, r() % 10, Z_DEFLATED, how == 47 ? 31 : how, 8, r() % 5);
        std::vector<u8> p(size + size / 100 + 1000);
        z.next_in = d.data(), z.avail_in = size, z.next_out = p.data(), z.avail_out = p.size();
        deflate(&z, Z_FINISH), p.resize(z.total_out), deflateEnd(&z);
        const size_t packed = p.size();
        for (int k = 0; k < 40; k++) p.push_back(r());  // (what follows isn't its)
        Zlib &o = *(Zlib *)(g_mem + 0x1000);
        memset(&o, 0, sizeof o);
        our_init2(&o, how, 0, 0);
        std::vector<u8> got;
        size_t at0 = 0; int e = 0;
        const size_t most = t % 3 == 0 ? 5 : t % 3 == 1 ? 3000 : 1 << 20;
        for (int k = 0; k < 3000000 && e >= 0 && e != 1; k++) {
            const size_t in = std::min<size_t>(p.size() - at0, 1 + r() % most);
            size_t out = 1 + r() % most;
            if (t % 2) out = std::min(out, size - got.size());  // (as much room as it needs, and no more: it must see that it's over)
            memcpy(g_mem + (2 << 20), &p[at0], in);
            o.in = 2 << 20, o.in_left = in, o.out = 32 << 20, o.out_left = out;
            e = our_inflate(&o, 0);
            at0 += in - o.in_left;
            got.insert(got.end(), g_mem + (32 << 20), g_mem + (32 << 20) + (out - o.out_left));
            if (e == -5) e = 0;
        }
        n++;
        if (e != 1 || got != d || at0 != packed || o.in_total != packed || o.out_total != size) { if (bad++ < 6) printf("WRONG %d: how %d end %d, %zu of %zu, read %zu of %zu\n", t, how, e, got.size(), size, at0, packed); }
    }
    printf("%d of %d right\n", n - bad, n);
    return bad != 0;
}
