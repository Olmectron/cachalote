// A QR code (ISO/IEC 18004) of some bytes, as a square of ones: the smallest that has room for them, with its lowest level of correction (L), which is enough on a screen.
#pragma once
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "../common.h"

namespace qr {
struct Code {
    int side = 0;          // 0: it's too long for one
    std::vector<u8> dark;
    bool at(int x, int y) const { return dark[y * side + x]; }
};
// for each version, the codewords of correction a block has, and how many blocks there are, of level L
inline constexpr u8 k_fix[40] = {7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30};
inline constexpr u8 k_blocks[40] = {1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25};

inline int room(int v) {  // all the codewords of a version: what its patterns leave
    int bits = (16 * v + 128) * v + 64;
    if (v >= 2) { const int n = v / 7 + 2; bits -= (25 * n - 10) * n - 55; if (v >= 7) bits -= 36; }
    return bits / 8;
}
inline int holds(int v) { return room(v) - k_fix[v - 1] * k_blocks[v - 1]; }
inline std::vector<int> places(int v) {  // of the small squares' middles
    if (v < 2) return {};
    const int n = v / 7 + 2, last = 4 * v + 10, step = v == 32 ? 26 : (v * 4 + n * 2 + 1) / (n * 2 - 2) * 2;
    std::vector<int> p(n, 6);
    for (int k = 1; k < n; k++) p[k] = last - step * (n - 1 - k);
    return p;
}
inline u8 times(u8 a, u8 b) { u32 r = 0; for (int k = 7; k >= 0; k--) r = r << 1 ^ (r >> 7) * 0x11D, r ^= (b >> k & 1) * a; return (u8)r; }
inline std::vector<u8> fixing(const std::vector<u8> &data, int n) {  // what's left of dividing it by (x-1)(x-2)(x-4)...
    std::vector<u8> by(n, 0), left(n, 0);
    by[n - 1] = 1;
    for (int k = 0, root = 1; k < n; k++, root = times((u8)root, 2)) for (int j = 0; j < n; j++) { by[j] = times(by[j], (u8)root); if (j + 1 < n) by[j] ^= by[j + 1]; }
    for (const u8 d : data) {
        const u8 f = d ^ left[0];
        left.erase(left.begin()), left.push_back(0);
        for (int j = 0; j < n; j++) left[j] ^= times(by[j], f);
    }
    return left;
}

struct Maker {
    int v, n;
    std::vector<u8> dark, fixed;  // fixed: of the patterns
    explicit Maker(int version) : v(version), n(4 * version + 17), dark(n * n), fixed(n * n) {}
    void set(int x, int y, bool d) { if (x >= 0 && y >= 0 && x < n && y < n) dark[y * n + x] = d, fixed[y * n + x] = 1; }
    void patterns() {
        for (int k = 0; k < n; k++) set(6, k, k % 2 == 0), set(k, 6, k % 2 == 0);
        for (const auto &[cx, cy] : {std::pair{3, 3}, {n - 4, 3}, {3, n - 4}}) for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) {
            const int far = std::max(std::abs(x), std::abs(y));
            set(cx + x, cy + y, far != 2 && far != 4);
        }
        const std::vector<int> p = places(v);
        const int m = (int)p.size();
        for (int a = 0; a < m; a++) for (int b = 0; b < m; b++) {
            if ((!a && !b) || (!a && b == m - 1) || (a == m - 1 && !b)) continue;
            for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) set(p[a] + x, p[b] + y, std::max(std::abs(x), std::abs(y)) != 1);
        }
        format(0);
        if (v < 7) return;
        u32 left = (u32)v;
        for (int k = 0; k < 12; k++) left = left << 1 ^ (left >> 11) * 0x1F25;
        const u32 bits = (u32)v << 12 | left;
        for (int k = 0; k < 18; k++) { const int a = n - 11 + k % 3, b = k / 3; set(a, b, bits >> k & 1), set(b, a, bits >> k & 1); }
    }
    void format(int mask) {
        const u32 data = 1 << 3 | (u32)mask;  // (1: level L)
        u32 left = data;
        for (int k = 0; k < 10; k++) left = left << 1 ^ (left >> 9) * 0x537;
        const u32 bits = (data << 10 | left) ^ 0x5412;
        const auto bit = [&](int k) { return bool(bits >> k & 1); };
        for (int k = 0; k <= 5; k++) set(8, k, bit(k));
        set(8, 7, bit(6)), set(8, 8, bit(7)), set(7, 8, bit(8));
        for (int k = 9; k < 15; k++) set(14 - k, 8, bit(k));
        for (int k = 0; k < 8; k++) set(n - 1 - k, 8, bit(k));
        for (int k = 8; k < 15; k++) set(8, n - 15 + k, bit(k));
        set(8, n - 8, true);
    }
    void put(const std::vector<u8> &all) {  // two columns at a time, from the right, up and down
        size_t k = 0;
        for (int right = n - 1; right >= 1; right -= 2) {
            if (right == 6) right = 5;
            for (int j = 0; j < n; j++) for (int c = 0; c < 2; c++) {
                const int x = right - c, y = (right + 1) & 2 ? j : n - 1 - j;
                if (!fixed[y * n + x] && k < all.size() * 8) dark[y * n + x] = all[k >> 3] >> (7 - (k & 7)) & 1, k++;
            }
        }
    }
    void mask(int m) {
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
            if (fixed[y * n + x]) continue;
            const int a = x * y;
            const bool f[8] = {(x + y) % 2 == 0, y % 2 == 0, x % 3 == 0, (x + y) % 3 == 0, (x / 3 + y / 2) % 2 == 0, a % 2 + a % 3 == 0, (a % 2 + a % 3) % 2 == 0, ((x + y) % 2 + a % 3) % 2 == 0};
            dark[y * n + x] ^= f[m];
        }
    }
    int ugly() const {  // the standard's count of what's hard to read
        int sum = 0, darks = 0;
        for (int way = 0; way < 2; way++) for (int a = 0; a < n; a++) {
            const auto at = [&](int b) { return b >= 0 && b < n ? (way ? dark[b * n + a] : dark[a * n + b]) : (u8)0; };
            for (int b = 0, run = 0; b < n; b++) run = b && at(b) == at(b - 1) ? run + 1 : 1, sum += run == 5 ? 3 : run > 5 ? 1 : 0;
            for (int b = -4; b + 7 <= n + 4; b++) {
                if (!(at(b) && !at(b + 1) && at(b + 2) && at(b + 3) && at(b + 4) && !at(b + 5) && at(b + 6))) continue;
                sum += 40 * (!at(b - 1) && !at(b - 2) && !at(b - 3) && !at(b - 4)) + 40 * (!at(b + 7) && !at(b + 8) && !at(b + 9) && !at(b + 10));
            }
        }
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
            const u8 d = dark[y * n + x];
            darks += d, sum += x && y && d == dark[y * n + x - 1] && d == dark[(y - 1) * n + x] && d == dark[(y - 1) * n + x - 1] ? 3 : 0;
        }
        return sum + std::abs(darks * 20 - n * n * 10) / (n * n) * 10;
    }
};

inline Code make(const std::string &s) {
    int v = 1;
    while (v <= 40 && (int)s.size() + (v < 10 ? 2 : 3) > holds(v)) v++;
    if (v > 40) return {};
    // its bytes, one after another: what they are (bytes, 4), how many, and themselves; then what fills it
    std::vector<u8> data;
    u32 waits = 0, have = 0;
    const auto put = [&](u32 bits, int n) { for (int k = n - 1; k >= 0; k--) if (waits = waits << 1 | (bits >> k & 1), ++have == 8) data.push_back((u8)waits), waits = have = 0; };
    put(4, 4), put((u32)s.size(), v < 10 ? 8 : 16);
    for (const char c : s) put((u8)c, 8);
    put(0, 4);
    for (u8 f = 0xEC; (int)data.size() < holds(v); f ^= 0xEC ^ 0x11) data.push_back(f);
    // in blocks, the last ones one longer, each with its correction; and a byte of each in turn
    const int blocks = k_blocks[v - 1], fix = k_fix[v - 1], all = room(v), shorts = blocks - all % blocks, one = all / blocks - fix;
    std::vector<std::vector<u8>> b, e;
    for (int k = 0, at = 0; k < blocks; k++) {
        const int m = one + (k >= shorts);
        b.emplace_back(data.begin() + at, data.begin() + at + m), e.push_back(fixing(b.back(), fix)), at += m;
    }
    std::vector<u8> out;
    for (int j = 0; j <= one; j++) for (const auto &w : b) if (j < (int)w.size()) out.push_back(w[j]);
    for (int j = 0; j < fix; j++) for (const auto &w : e) out.push_back(w[j]);
    Maker m(v);
    m.patterns(), m.put(out);
    int best = 0, least = 1 << 30;
    for (int k = 0; k < 8; k++) {
        m.mask(k), m.format(k);
        if (const int u = m.ugly(); u < least) least = u, best = k;
        m.mask(k);
    }
    return m.mask(best), m.format(best), Code{m.n, std::move(m.dark)};
}
}  // namespace qr
