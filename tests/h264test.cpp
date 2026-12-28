// The Wii U's moving pictures (wiiu/h264.h): the first COUNT of a .mp4's go to OUT, one after another as they're shown, each with its colours after its lights (I420),
// for tests/h264test.py to compare. g++ -std=c++20 -O2 -Iwiiu tests/h264test.cpp; ./a.out FILE.mp4 OUT COUNT [2: with another thread]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "h264.h"
using namespace h264;
static std::vector<u8> d;
static u32 big(size_t at) { return d[at] << 24 | d[at + 1] << 16 | d[at + 2] << 8 | d[at + 3]; }
static size_t find(const char *path, size_t from, size_t to) {  // moov/trak/..: where that box's content is
    for (; from + 8 <= to;) {
        u64 n = big(from), head = 8;
        if (n == 1) n = (u64)big(from + 8) << 32 | big(from + 12), head = 16;
        if (!n) n = to - from;
        if (!memcmp(&d[from + 4], path, 4)) return path[4] ? find(path + 5, from + head, from + n) : from + head;
        from += n;
    }
    return 0;
}
int main(int n, char **v) {
    if (n < 4) return 1;
    FILE *f = fopen(v[1], "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END), d.resize(ftell(f)), rewind(f);
    if (fread(d.data(), 1, d.size(), f) != d.size()) return 1;
    fclose(f);
    const std::string stbl = "moov/trak/mdia/minf/stbl/";
    const size_t sizes = find((stbl + "stsz").c_str(), 0, d.size()), places = find((stbl + "stco").c_str(), 0, d.size()), chunks = find((stbl + "stsc").c_str(), 0, d.size()), sd = find((stbl + "stsd").c_str(), 0, d.size());
    size_t c = sd;
    while (memcmp(&d[c], "avcC", 4)) c++;
    c += 4;
    std::vector<u8> head;
    const auto add = [](std::vector<u8> &to, const u8 *p, size_t n) { to.insert(to.end(), {0, 0, 0, 1}), to.insert(to.end(), p, p + n); };
    size_t p = c + 5;
    for (u32 round = 0; round < 2; round++) for (u32 k = d[p++] & (round ? 255 : 31); k; k--) { const u32 l = d[p] << 8 | d[p + 1]; add(head, &d[p + 2], l), p += 2 + l; }
    Decoder x;
    if (n > 4) x.helped(true);
    FILE *const o = fopen(v[2], "wb");
    const u32 count = big(sizes + 8), most = atoi(v[3]);
    u32 w = 0, h = 0, made = 0, sample = 0, bad = 0;
    std::vector<std::vector<u8>> rooms;
    double spent = 0, worst = 0;
    const auto put = [&] {
        for (const auto &t : x.out) {
            const u8 *const y = (const u8 *)t.into, *const q = y + w * h;
            if (made++ < most) {
                fwrite(y, 1, w * h, o);
                std::vector<u8> two(w * h / 2);
                for (u32 k = 0; k < w * h / 4; k++) two[k] = q[2 * k], two[w * h / 4 + k] = q[2 * k + 1];
                fwrite(two.data(), 1, two.size(), o);
            }
        }
        x.out.clear();
    };
    for (u32 chunk = 0, entry = 0; chunk < big(places + 4) && sample < count && made < most; chunk++) {
        while (entry + 1 < big(chunks + 4) && big(chunks + 8 + 12 * (entry + 1)) <= chunk + 1) entry++;
        size_t at = big(places + 8 + 4 * chunk);
        for (u32 k = 0; k < big(chunks + 12 + 12 * entry) && sample < count && made < most; k++, sample++) {
            const u32 size = big(sizes + 4) ? big(sizes + 4) : big(sizes + 12 + 4 * sample);
            std::vector<u8> one = sample ? std::vector<u8>() : head;
            for (size_t q = at; q + 4 < at + size; q += 4 + big(q)) add(one, &d[q + 4], big(q));
            at += size;
            if (!w && Decoder::size_of(head.data(), head.size(), w, h)) for (u32 r = 0; r < 40; r++) rooms.emplace_back(w * h * 3 / 2);
            const auto t0 = std::chrono::steady_clock::now();
            if (!x.decode(one.data(), one.size(), sample, rooms[sample % 40].data(), w)) bad++;
            const double t = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            spent += t, worst = std::max(worst, t);
            put();
        }
    }
    x.flush(), put(), fclose(o);
    printf("%u x %u, %u read, %u made, %u wrong; %.2f ms each, the longest %.2f\n", w, h, sample, made, bad, spent / sample, worst);
}
