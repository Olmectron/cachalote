// The Wii's packing: bytes, and copies of those written up to 4096 before. The first byte tells of two kinds: 0x10, with copies of 3 to 18; and 0x11, whose
// copies can be of up to 65808
#pragma once
#include <vector>

#include "../common.h"

// most: only so much of what it holds
inline bool unpack(const u8 *p, size_t n, std::vector<u8> &to, u32 most = 32 << 20) {
    to.clear();
    if (n < 4 || (p[0] != 0x10 && p[0] != 0x11)) return false;
    const u32 size = std::min<u32>(p[1] | p[2] << 8 | p[3] << 16, most);
    size_t at = 4;
    to.reserve(size);
    while (to.size() < size && at < n) {
        for (u32 bits = p[at++], k = 0; k < 8 && to.size() < size; k++, bits <<= 1) {
            if (at >= n) return false;
            if (!(bits & 0x80)) { to.push_back(p[at++]); continue; }
            const u32 kind = p[at] >> 4, more = p[0] == 0x11 && kind < 2 ? kind + 1 : 0;  // (bytes that a longer length takes)
            if (at + 2 + more > n) return false;
            u32 length = p[0] == 0x11 ? kind + 1 : kind + 3;
            if (more == 1) length = ((p[at] & 15) << 4 | p[at + 1] >> 4) + 17;
            else if (more) length = ((p[at] & 15) << 12 | p[at + 1] << 4 | p[at + 2] >> 4) + 273;
            at += more;
            const u32 back = ((p[at] & 15) << 8 | p[at + 1]) + 1;
            at += 2;
            if (back > to.size()) return false;
            for (u32 j = std::min<u32>(length, size - to.size()); j--;) to.push_back(to[to.size() - back]);
        }
    }
    return to.size() == size;
}
