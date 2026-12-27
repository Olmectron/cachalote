// The console's own chip has the letters programs write with when they have none of theirs (mostly to say what went wrong). They aren't here: these are
// made with this program's, and put as the chip has them: a header, each letter's width, and one sheet of cells, 2 bits a point, all packed ("Yay0").
#include <algorithm>

#include "system.h"

namespace {
constexpr u32 k_first = 32, k_count = 95, k_cell = 24, k_across = 21, k_side = 512, k_head = 0x120, k_most = 0x3000;

// Where nothing repeats, a byte as it is; where it does, how far back and how much
std::vector<u8> pack(const std::vector<u8> &from) {
    std::vector<u8> links, bytes;
    std::vector<u32> marks;
    std::vector<s32> last(1 << 16, -1), before(from.size(), -1);
    u32 mark = 0, bits = 0;
    const auto note = [&](u32 bit) { mark = mark << 1 | bit; if (++bits == 32) marks.push_back(mark), bits = 0; };
    const auto pass = [&](size_t at) { if (at + 1 < from.size()) { s32 &l = last[from[at] << 8 | from[at + 1]]; before[at] = l, l = (s32)at; } };
    for (size_t at = 0; at < from.size();) {
        const size_t room = std::min<size_t>(0x111, from.size() - at);
        size_t most = 0, back = 0;
        if (room > 2) for (s32 p = last[from[at] << 8 | from[at + 1]], tries = 256; p >= 0 && at - p <= 0x1000 && tries--; p = before[p]) {
            size_t n = 0;
            while (n < room && from[p + n] == from[at + n]) n++;
            if (n > most) most = n, back = at - p;
        }
        if (most < 3) { note(1), bytes.push_back(from[at]), pass(at++); continue; }
        note(0);
        const u32 link = (u32)(back - 1) | (most < 0x12 ? (u32)(most - 2) << 12 : 0);
        links.push_back(link >> 8), links.push_back(link);
        if (most >= 0x12) bytes.push_back(most - 0x12);
        while (most--) pass(at++);
    }
    if (bits) marks.push_back(mark << (32 - bits));
    std::vector<u8> to(16 + 4 * marks.size());
    memcpy(to.data(), "Yay0", 4), put32(&to[4], from.size()), put32(&to[8], to.size()), put32(&to[12], to.size() + links.size());
    for (size_t k = 0; k < marks.size(); k++) put32(&to[16 + 4 * k], marks[k]);
    to.insert(to.end(), links.begin(), links.end()), to.insert(to.end(), bytes.begin(), bytes.end());
    return to;
}
}  // namespace

std::vector<u8> rom_font(const u16 *letters) {
    std::vector<u8> f(k_head + k_side * k_side / 4);
    const auto w = [&](u32 at, u16 v) { put16(&f[at], v); };
    w(2, k_first), w(4, k_first + k_count - 1), w(6, '?'), w(8, 20), w(10, 4), w(12, k_cell), w(14, k_cell), w(16, k_cell), w(18, k_cell);
    put32(&f[20], k_side * k_side / 2), w(26, k_across), w(28, k_across), w(30, k_side), w(32, k_side), w(34, 0x30);
    put32(&f[36], k_head), put32(&f[40], k_side * k_side / 2);
    for (u32 k = 0; k < 4; k++) f[44 + k] = k * 0x55;  // (how bright each of the four levels is: both halves of it, for a point on the left or the right)
    for (u32 k = 0; k < k_count; k++) {
        const u16 *g = letters + 16 * (k_first + k);
        u32 all = 0;
        for (u32 j = 0; j < 16; j++) all |= g[j];
        const u32 left = all ? __builtin_clz(all << 16) : 0, right = all ? 16 - __builtin_ctz(all) : 6;
        f[0x30 + k] = std::min(k_cell, (right - left) * 3 / 2 + 3);
        // 3 points for each 2 of the letter's: looked at in 16 places each
        const auto lit = [&](u32 x, u32 y) { return x < 16 ? g[y] >> (15 - x) & 1 : 0; };
        for (u32 y = 0; y < k_cell; y++) for (u32 x = 0; x < k_cell; x++) {
            u32 in = 0;
            for (u32 s = 0; s < 16; s++) in += lit(left + (8 * x + 2 * (s & 3) + 1) / 12, (8 * y + 2 * (s >> 2) + 1) / 12);
            const u32 px = k % k_across * k_cell + x, py = k / k_across * k_cell + y;
            // tiles of 8 by 8
            const u32 at = (py / 8 * (k_side / 8) + px / 8) * 64 + py % 8 * 8 + px % 8;
            f[k_head + at / 4] |= (in * 3 + 8) / 16 << (6 - 2 * (at & 3));
        }
    }
    std::vector<u8> p = pack(f);
    LOG("[font] letters of our own: %zu bytes of %u\n", p.size(), k_most);
    if (p.size() > k_most) p.clear();
    return p;
}
