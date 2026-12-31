// A picture's points, four bytes each, to the blocks the console's textures are made of: for the programs that read what they've drawn (render.cpp)
#pragma once
#include <algorithm>

#include "../common.h"

namespace blocks {
// Any size of picture for any size of texture, a point at a time
inline void plain(u8 *to, u32 stride, u32 format, u32 cols, u32 rows, const u8 *px, u32 pw, u32 ph, u32 pitch) {
    const bool small = format == 0, bytes = format == 1 || format == 2 || (format >= 7 && format <= 10), same = pw == cols && ph == rows;
    const u32 across = small || bytes ? 8 : 4, down = small ? 8 : 4, size = format == 6 ? 64 : 32;
    for (u32 y = 0; y < rows; y += down) for (u32 x = 0; x < cols; x += across) {
        u8 *const b = to + y / down * stride + x / across * size;
        for (u32 j = 0; j < down; j++) for (u32 i = 0; i < across; i++) {
            const u32 row = same ? std::min(ph - 1, y + j) : std::min(ph - 1, (2 * (y + j) + 1) * ph / (2 * rows)), col = same ? std::min(pw - 1, x + i) : std::min(pw - 1, (2 * (x + i) + 1) * pw / (2 * cols));
            const u8 *const p = &px[4 * (row * pitch + col)];
            const u32 n = j * across + i;
            switch (format) {
                case 0: b[n / 2] = n & 1 ? (b[n / 2] & 0xF0) | p[0] >> 4 : p[0] & 0xF0; break;
                case 2: b[n] = (p[3] & 0xF0) | p[0] >> 4; break;
                case 1: case 7: case 8: case 9: case 10: b[n] = p[0]; break;
                case 4: put16(b + 2 * n, (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3); break;
                case 5: put16(b + 2 * n, p[3] >= 0xE0 ? 0x8000 | (p[0] >> 3) << 10 | (p[1] >> 3) << 5 | p[2] >> 3 : (p[3] >> 5) << 12 | (p[0] >> 4) << 8 | (p[1] >> 4) << 4 | p[2] >> 4); break;
                case 6: b[2 * n] = p[3], b[2 * n + 1] = p[0], b[32 + 2 * n] = p[1], b[33 + 2 * n] = p[2]; break;
                default: b[2 * n] = p[3], b[2 * n + 1] = p[0]; break;
            }
        }
    }
}
// A block's row at a time, where the sizes are the same and whole blocks: an emulator among the discs' programs has each of its pictures brought, 320x240 and
// several times over, and a point at a time that was ten thousandths of a second of each sixtieth
inline void make(u8 *to, u32 stride, u32 format, u32 cols, u32 rows, const u8 *px, u32 pw, u32 ph, u32 pitch) {
    if (pw != cols || ph != rows || rows & 3 || cols & (format >= 7 && format <= 10 ? 7 : 3) || format < 3) return plain(to, stride, format, cols, rows, px, pw, ph, pitch);
    typedef u32 Four __attribute__((vector_size(16)));
    typedef u16 Half __attribute__((vector_size(8)));
    const auto points = [&](u32 x, u32 y) { Four v; return memcpy(&v, px + 4 * (y * pitch + x), 16), v; };
    const auto keep = [](u8 *b, Four v) { const Half h = __builtin_convertvector(v, Half); memcpy(b, &h, 8); };
    const auto turned = [](Four v) { return v >> 8 | v << 8; };
    for (u32 y = 0; y < rows; y++) {
        u8 *b = to + y / 4 * stride + (y & 3) * 8;
        if (format >= 7 && format <= 10) for (u32 x = 0; x < cols; x += 8, b += 32) {
            const Half n = __builtin_convertvector(points(x, y) & 255, Half), m = __builtin_convertvector(points(x + 4, y) & 255, Half);
            for (u32 i = 0; i < 4; i++) b[i] = n[i], b[4 + i] = m[i];
        } else if (format == 4) for (u32 x = 0; x < cols; x += 4, b += 32) {
            const Four p = points(x, y);
            keep(b, turned((p & 0xF8) << 8 | (p >> 5 & 0x7E0) | (p >> 19 & 0x1F)));
        } else if (format == 5) for (u32 x = 0; x < cols; x += 4, b += 32) {
            const Four p = points(x, y), a = p >> 24, whole = (Four)(a >= 0xE0);
            keep(b, turned((whole & (0x8000 | (p & 0xF8) << 7 | (p >> 6 & 0x3E0) | (p >> 19 & 0x1F))) | (~whole & (a >> 5 << 12 | (p & 0xF0) << 4 | (p >> 8 & 0xF0) | (p >> 20 & 15)))));
        } else if (format == 6) for (u32 x = 0; x < cols; x += 4, b += 64) {
            const Four p = points(x, y);
            keep(b, p >> 24 | (p & 255) << 8), keep(b + 32, p >> 8 & 0xFFFF);
        } else for (u32 x = 0; x < cols; x += 4, b += 32) {
            const Four p = points(x, y);
            keep(b, p >> 24 | (p & 255) << 8);
        }
    }
}
}  // namespace blocks
