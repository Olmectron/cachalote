// zlib's format (RFC 1950 and 1951), unpacked in one go.
#pragma once
#include <algorithm>
#include <memory>

#include "../src/common.h"

struct Inflate {
    const u8 *in, *in_end;
    u8 *out, *const first, *const out_end;
    u64 bits = 0;
    u32 have = 0;
    bool bad = false;
    void fill() { while (have <= 56) bits |= (u64)(in < in_end ? *in : 0) << have, in++, have += 8; }
    u32 take(u32 n) { if (have < n) fill(); const u32 v = (u32)(bits & ((1ull << n) - 1)); return bits >>= n, have -= n, v; }
    struct Codes {  // a table by the next ten bits; longer codes are looked for one bit at a time
        u16 quick[1024], count[16], symbol[288];
        bool make(const u8 *length, u32 n) {
            u16 at[16], code[16];
            memset(count, 0, sizeof count), memset(quick, 0, sizeof quick);
            for (u32 k = 0; k < n; k++) count[length[k]]++;
            count[0] = 0, at[0] = at[1] = 0, code[0] = code[1] = 0;
            for (u32 k = 1; k < 15; k++) at[k + 1] = at[k] + count[k], code[k + 1] = (code[k] + count[k]) << 1;
            for (u32 k = 0; k < n; k++) if (const u32 l = length[k]) {
                symbol[at[l]++] = k;
                u32 c = code[l]++, turned = 0;
                if (l > 10) continue;
                for (u32 j = 0; j < l; j++) turned |= (c >> j & 1) << (l - 1 - j);
                for (; turned < 1024; turned += 1 << l) quick[turned] = k << 4 | l;
            }
            return true;
        }
    };
    u32 symbol(const Codes &c) {
        if (have < 15) fill();
        if (const u16 q = c.quick[bits & 1023]) return bits >>= q & 15, have -= q & 15, q >> 4;
        s32 code = 0, start = 0, at = 0;
        for (u32 l = 1; l < 16; l++) {
            code |= bits & 1, bits >>= 1, have--;
            if (code - c.count[l] < start) return c.symbol[at + code - start];
            at += c.count[l], start = (start + c.count[l]) << 1, code <<= 1;
        }
        return bad = true, 256;
    }
    bool run() {
        static const u16 k_len[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const u8 k_len_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static const u8 k_order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const auto c = std::make_unique<Codes[]>(2);
        for (bool last = false; !last && !bad;) {
            last = take(1);
            const u32 kind = take(2);
            if (kind == 0) {
                take(have & 7);
                const u32 n = take(16);
                take(16);
                for (u32 k = 0; k < n; k++) { if (out == out_end) return false; *out++ = take(8); }
                continue;
            }
            if (kind == 3) return false;
            u8 length[320]{};
            if (kind == 1) {
                for (u32 k = 0; k < 288; k++) length[k] = k < 144 ? 8 : k < 256 ? 9 : k < 280 ? 7 : 8;
                c[0].make(length, 288), memset(length, 5, 30), c[1].make(length, 30);
            } else {
                const u32 n = take(5) + 257, m = take(5) + 1, k_ = take(4) + 4;
                for (u32 k = 0; k < k_; k++) length[k_order[k]] = take(3);
                c[0].make(length, 19), memset(length, 0, 19);
                for (u32 k = 0; k < n + m && !bad;) {
                    const u32 s = symbol(c[0]);
                    if (s < 16) { length[k++] = s; continue; }
                    const u32 v = s == 16 && k ? length[k - 1] : 0, r = s == 16 ? 3 + take(2) : s == 17 ? 3 + take(3) : 11 + take(7);
                    if (k + r > n + m) return false;
                    for (u32 j = 0; j < r; j++) length[k++] = v;
                }
                u8 far[32]{};
                memcpy(far, length + n, m), memset(length + n, 0, sizeof length - n), c[0].make(length, n), c[1].make(far, m);
            }
            while (!bad) {
                const u32 s = symbol(c[0]);
                if (s < 256) { if (out == out_end) return false; *out++ = s; continue; }
                if (s == 256) break;
                if (s > 285) return false;
                const u32 n = k_len[s - 257] + take(k_len_more[s - 257]), d = symbol(c[1]);
                if (d > 29) return false;
                const u32 more = d < 4 ? 0 : d / 2 - 1, back = d < 4 ? d + 1 : ((2 + (d & 1)) << more) + 1 + take(more);
                if (back > (u32)(out - first) || n > (size_t)(out_end - out)) return false;
                for (u32 k = 0; k < n; k++, out++) *out = out[-(s32)back];
            }
        }
        return !bad;
    }
};
inline bool inflate_zlib(const u8 *from, size_t n, u8 *to, size_t size) {
    if (n < 6) return false;
    Inflate i{from + 2, from + n, to, to, to + size};
    return i.run() && i.out == i.out_end;
}
