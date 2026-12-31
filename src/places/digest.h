// The sums that Windows' way of saying who one is, and its signatures, are made of: MD4 (RFC 1320), MD5 (RFC 1321), SHA-256 (FIPS 180-4), and HMAC (RFC 2104).
#pragma once
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "../common.h"

namespace digest {
using Sixteen = std::array<u8, 16>;
using ThirtyTwo = std::array<u8, 32>;
namespace of {
template <class Block> void pieces(const u8 *p, size_t n, bool big, Block block) {  // of 64 bytes, the last ones with what the three end with
    size_t k = 0;
    for (; k + 64 <= n; k += 64) block(p + k);
    u8 t[128]{};
    const size_t rest = n - k, all = rest < 56 ? 64 : 128;
    if (rest) memcpy(t, p + k, rest);
    t[rest] = 0x80;
    const u64 bits = (u64)n * 8;
    if (big) put64(t + all - 8, bits); else memcpy(t + all - 8, &bits, 8);
    for (size_t j = 0; j < all; j += 64) block(t + j);
}
}  // namespace of
inline Sixteen md4(const u8 *p, size_t n) {
    u32 s[4] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476};
    of::pieces(p, n, false, [&](const u8 *b) {
        u32 x[16], v[4];
        memcpy(x, b, 64), memcpy(v, s, 16);
        static const u8 order[3][16] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15}, {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15}};
        static const u8 by[3][4] = {{3, 7, 11, 19}, {3, 5, 9, 13}, {3, 9, 11, 15}};
        for (u32 k = 0; k < 48; k++) {
            u32 &a = v[(48 - k) & 3];
            const u32 B = v[(49 - k) & 3], C = v[(50 - k) & 3], D = v[(51 - k) & 3], r = k / 16;
            const u32 f = r == 0 ? (B & C) | (~B & D) : r == 1 ? (B & C) | (B & D) | (C & D) : B ^ C ^ D;
            a = std::rotl(a + f + x[order[r][k & 15]] + (r == 0 ? 0 : r == 1 ? 0x5A827999 : 0x6ED9EBA1), by[r][k & 3]);
        }
        for (u32 k = 0; k < 4; k++) s[k] += v[k];
    });
    Sixteen to;
    return memcpy(to.data(), s, 16), to;
}
inline Sixteen md5(const u8 *p, size_t n) {
    static const std::array<u32, 64> sines = [] { std::array<u32, 64> t; for (u32 k = 0; k < 64; k++) t[k] = (u32)(s64)(std::fabs(std::sin((double)(k + 1))) * 4294967296.0); return t; }();
    static const u8 by[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    u32 s[4] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476};
    of::pieces(p, n, false, [&](const u8 *b) {
        u32 x[16], A = s[0], B = s[1], C = s[2], D = s[3];
        memcpy(x, b, 64);
        for (u32 k = 0; k < 64; k++) {
            const u32 r = k / 16, f = r == 0 ? (B & C) | (~B & D) : r == 1 ? (D & B) | (~D & C) : r == 2 ? B ^ C ^ D : C ^ (B | ~D), g = r == 0 ? k : r == 1 ? 5 * k + 1 : r == 2 ? 3 * k + 5 : 7 * k;
            const u32 t = D;
            D = C, C = B, B += std::rotl(A + f + sines[k] + x[g & 15], by[r][k & 3]), A = t;
        }
        s[0] += A, s[1] += B, s[2] += C, s[3] += D;
    });
    Sixteen to;
    return memcpy(to.data(), s, 16), to;
}
inline ThirtyTwo sha256(const u8 *p, size_t n) {
    // the fractions of the roots of the first primes: square ones to begin with, cube ones for each round
    static const auto roots = [] {
        std::array<u32, 72> t;
        for (u32 q = 2, k = 0; k < 64; q++) {
            bool prime = true;
            for (u32 d = 2; d * d <= q; d++) prime &= q % d != 0;
            if (!prime) continue;
            const auto fraction = [&](bool cube) {  // (whole numbers: a double hasn't room for all of it in every place)
                u64 v = 0;  // floor(root * 2^32)
                for (int bit = 35; bit >= 0; bit--) {
                    const u64 w = v | 1ull << bit;
                    const unsigned __int128 two = (unsigned __int128)w * w;
                    if (cube ? (two >> 32) * w <= (unsigned __int128)q << 64 && (two * w) <= (unsigned __int128)q << 96 : two <= (unsigned __int128)q << 64) v = w;
                }
                return (u32)v;
            };
            if (k < 8) t[64 + k] = fraction(false);
            t[k++] = fraction(true);
        }
        return t;
    }();
    u32 s[8];
    memcpy(s, &roots[64], 32);
    of::pieces(p, n, true, [&](const u8 *b) {
        u32 w[64], v[8];
        for (u32 k = 0; k < 16; k++) w[k] = be32(b + 4 * k);
        for (u32 k = 16; k < 64; k++) {
            const u32 x = w[k - 15], y = w[k - 2];
            w[k] = w[k - 16] + (std::rotr(x, 7) ^ std::rotr(x, 18) ^ x >> 3) + w[k - 7] + (std::rotr(y, 17) ^ std::rotr(y, 19) ^ y >> 10);
        }
        memcpy(v, s, 32);
        for (u32 k = 0; k < 64; k++) {
            const u32 e = v[4], a = v[0];
            const u32 t = v[7] + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & v[5]) ^ (~e & v[6])) + roots[k] + w[k];
            const u32 u = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 28), v[4] += t, v[0] = t + u;
        }
        for (u32 k = 0; k < 8; k++) s[k] += v[k];
    });
    ThirtyTwo to;
    for (u32 k = 0; k < 8; k++) put32(&to[4 * k], s[k]);
    return to;
}
template <class Sum> auto hmac(Sum sum, const u8 *key, size_t n, const u8 *p, size_t size) {  // (the keys here never have more than 64 bytes)
    std::vector<u8> in(64 + size, 0x36), out(64, 0x5C);
    for (size_t k = 0; k < n && k < 64; k++) in[k] ^= key[k], out[k] ^= key[k];
    if (size) memcpy(&in[64], p, size);
    const auto first = sum(in.data(), in.size());
    out.insert(out.end(), first.begin(), first.end());
    return sum(out.data(), out.size());
}
}  // namespace digest
