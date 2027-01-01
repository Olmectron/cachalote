// The console's texture formats, made RGBA. They are stored in blocks of 32 bytes (64 for RGBA8), each a small rectangle of texels.
#include <algorithm>

#include "render.h"

namespace {
struct Shape { u8 bw, bh, bytes; };
Shape shape(u32 f) {
    switch (f) {
        case 0: case 8: return {8, 8, 32};           // I4, C4
        case 1: case 2: case 9: return {8, 4, 32};   // I8, IA4, C8
        case 6: return {4, 4, 64};                   // RGBA8
        case 14: return {8, 8, 32};                  // CMPR
        case PLAIN: return {1, 1, 4};
        default: return {4, 4, 32};                  // IA8, RGB565, RGB5A3, C14X2
    }
}
constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a) { return r | g << 8 | b << 16 | a << 24; }
constexpr u32 x5(u32 v) { return v << 3 | v >> 2; }
u32 rgb565(u32 v) { const u32 g = v >> 5 & 63; return rgba(x5(v >> 11), g << 2 | g >> 4, x5(v & 31), 255); }
u32 rgb5a3(u32 v) {
    if (v >> 15) return rgba(x5(v >> 10 & 31), x5(v >> 5 & 31), x5(v & 31), 255);
    const u32 a = v >> 12 & 7;
    return rgba((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, a << 5 | a << 2 | a >> 1);
}
u32 ia8(u32 v) { const u32 i = v & 255; return rgba(i, i, i, v >> 8); }
// Sixteen bytes at once, with what the compiler has for any processor. The parts of a point go in pairs of a half each, and those of two halves together are points
using B = u8 __attribute__((vector_size(16)));
using H = u16 __attribute__((vector_size(16)));
using W = u32 __attribute__((vector_size(16)));
B bytes(const u8 *p) { B v; memcpy(&v, p, 16); return v; }
H turned(const u8 *p) { const H v = (H)bytes(p); return v << 8 | v >> 8; }  // (eight numbers of the console's)
void put(u32 *o, const W &v) { memcpy(o, &v, 16); }
void points(const H &rg, const H &ba, u32 *a, u32 *b) {
    put(a, (W)__builtin_shuffle(rg, ba, (H){0, 8, 1, 9, 2, 10, 3, 11})), put(b, (W)__builtin_shuffle(rg, ba, (H){4, 12, 5, 13, 6, 14, 7, 15}));
}
void of565(const H &v, u32 *a, u32 *b) {
    const H r = v >> 11, g = v >> 5 & 63, l = v & 31;
    points((r << 3 | r >> 2) | (g << 2 | g >> 4) << 8, (l << 3 | l >> 2) | 0xFF00, a, b);
}
void of5a3(const H &v, u32 *a, u32 *b) {
    const H whole = (H)((v >> 15) != 0), r = v >> 10 & 31, g = v >> 5 & 31, l = v & 31, t = v >> 12 & 7;
    const H rg = (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8, ba = (l << 3 | l >> 2) | 0xFF00;
    const H few_rg = (v >> 8 & 15) * 17 | (v & 0xF0) * 17 << 4, few_ba = (v & 15) * 17 | (t << 5 | t << 2 | t >> 1) << 8;
    points((rg & whole) | (few_rg & ~whole), (ba & whole) | (few_ba & ~whole), a, b);
}
void grays(const B &i, u32 *o, u32 row) {  // two rows of eight
    put(o, (W)__builtin_shuffle(i, (B){0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3})), put(o + 4, (W)__builtin_shuffle(i, (B){4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7}));
    put(o + row, (W)__builtin_shuffle(i, (B){8, 8, 8, 8, 9, 9, 9, 9, 10, 10, 10, 10, 11, 11, 11, 11})), put(o + row + 4, (W)__builtin_shuffle(i, (B){12, 12, 12, 12, 13, 13, 13, 13, 14, 14, 14, 14, 15, 15, 15, 15}));
}
// Which of a small block's four colors each point of a row has: the bytes of them, for each of the 256 rows there can be
struct Rows {
    alignas(16) u8 of[256][16];
    constexpr Rows() : of() { for (u32 v = 0; v < 256; v++) for (u32 k = 0; k < 16; k++) of[v][k] = (v >> (6 - 2 * (k / 4)) & 3) * 4 + k % 4; }
};
constexpr Rows k_rows;
void dxt(u32 *o, u32 row, const u8 *p) {  // a 4x4 block
    const u32 c0 = be16(p), c1 = be16(p + 2), a = rgb565(c0), b = rgb565(c1), al = a & 0xFF00FF, ag = a & 0xFF00, bl = b & 0xFF00FF, bg = b & 0xFF00;
    u32 c[4] = {a, b};
    if (c0 > c1) c[2] = ((al * 5 + bl * 3) >> 3 & 0xFF00FF) | ((ag * 5 + bg * 3) >> 3 & 0xFF00) | 0xFF000000, c[3] = ((bl * 5 + al * 3) >> 3 & 0xFF00FF) | ((bg * 5 + ag * 3) >> 3 & 0xFF00) | 0xFF000000;  // (the chip's thirds are eighths)
    else c[3] = ((al + bl) >> 1 & 0xFF00FF) | ((ag + bg) >> 1 & 0xFF00), c[2] = c[3] | 0xFF000000;
    const B all = bytes((const u8 *)c);
    for (u32 y = 0; y < 4; y++) put(o + y * row, (W)__builtin_shuffle(all, bytes(k_rows.of[p[4 + y]])));
}
// A whole block, its rows `row` points apart
void block(u32 f, u32 *o, u32 row, const u8 *p, const u32 *colors) {
    switch (f) {
        case 0: for (u32 y = 0; y < 8; y += 4, p += 16, o += 4 * row) {
            const B v = bytes(p), up = v & 0xF0, low = v & 15, i = up | up >> 4, j = low | low << 4;
            grays(__builtin_shuffle(i, j, (B){0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23}), o, row), grays(__builtin_shuffle(i, j, (B){8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31}), o + 2 * row, row);
        } break;
        case 1: grays(bytes(p), o, row), grays(bytes(p + 16), o + 2 * row, row); break;
        case 2: for (u32 y = 0; y < 4; y += 2, p += 16, o += 2 * row) {
            const B v = bytes(p), up = v & 0xF0, low = v & 15, a = up | up >> 4, i = low | low << 4;
            const B l = __builtin_shuffle(i, a, (B){0, 0, 0, 16, 1, 1, 1, 17, 2, 2, 2, 18, 3, 3, 3, 19}), m = __builtin_shuffle(i, a, (B){4, 4, 4, 20, 5, 5, 5, 21, 6, 6, 6, 22, 7, 7, 7, 23});
            const B n = __builtin_shuffle(i, a, (B){8, 8, 8, 24, 9, 9, 9, 25, 10, 10, 10, 26, 11, 11, 11, 27}), q = __builtin_shuffle(i, a, (B){12, 12, 12, 28, 13, 13, 13, 29, 14, 14, 14, 30, 15, 15, 15, 31});
            put(o, (W)l), put(o + 4, (W)m), put(o + row, (W)n), put(o + row + 4, (W)q);
        } break;
        case 3: for (u32 y = 0; y < 4; y += 2, p += 16, o += 2 * row) { const H v = turned(p), i = v & 255; points(i | i << 8, v, o, o + row); } break;
        case 4: of565(turned(p), o, o + row), of565(turned(p + 16), o + 2 * row, o + 3 * row); break;
        case 5: of5a3(turned(p), o, o + row), of5a3(turned(p + 16), o + 2 * row, o + 3 * row); break;
        case 6: for (u32 y = 0; y < 4; y += 2, p += 16, o += 2 * row) { const H ar = (H)bytes(p), gb = (H)bytes(p + 32); points(ar >> 8 | gb << 8, gb >> 8 | ar << 8, o, o + row); } break;
        case 8: for (u32 y = 0; y < 8; y++, o += row) for (u32 x = 0; x < 8; x += 2, p++) o[x] = colors[*p >> 4], o[x + 1] = colors[*p & 15]; break;
        case 9: for (u32 y = 0; y < 4; y++, o += row) for (u32 x = 0; x < 8; x++, p++) o[x] = colors[*p]; break;
        case 14: dxt(o, row, p), dxt(o + 4, row, p + 8), dxt(o + 4 * row, row, p + 16), dxt(o + 4 * row + 4, row, p + 24); break;
        default: for (u32 y = 0; y < 4; y++, o += row) for (u32 x = 0; x < 4; x++) o[x] = 0xFFFF00FF;
    }
}
}  // namespace

u32 texture_bytes(u32 f, u32 w, u32 h) {
    const Shape s = shape(f);
    return (w + s.bw - 1) / s.bw * ((h + s.bh - 1) / s.bh) * s.bytes;
}

u32 texture_block_rows(u32 f) { return shape(f).bh; }

void decode_texture(u8 *out, const u8 *p, u32 w, u32 h, u32 f, const u8 *tlut, u32 tf) {
    if (f == PLAIN) return void(memcpy(out, p, 4 * w * h));
    const Shape s = shape(f);
    u32 *o = (u32 *)out, colors[256], t[64];
    const auto color = [&](u32 k) { const u32 v = be16(tlut + 2 * k); return tf == 0 ? ia8(v) : tf == 1 ? rgb565(v) : rgb5a3(v); };
    if (f == 8 || f == 9) for (u32 k = 0; k < (f == 8 ? 16 : 256); k++) colors[k] = color(k);
    for (u32 y = 0; y < h; y += s.bh, o += s.bh * w)
        for (u32 x = 0; x < w; x += s.bw, p += s.bytes) {
            const u32 cw = std::min<u32>(s.bw, w - x), ch = std::min<u32>(s.bh, h - y);
            const bool whole = cw == s.bw && ch == s.bh;
            u32 *const to = whole ? o + x : t;
            const u32 row = whole ? w : s.bw;
            if (f == 10) for (u32 k = 0; k < 16; k++) to[k / 4 * row + k % 4] = color(be16(p + 2 * k) & 0x3FFF);
            else block(f, to, row, p, colors);
            if (!whole) for (u32 r = 0; r < ch; r++) memcpy(o + r * w + x, t + r * s.bw, 4 * cw);
        }
}
