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
u32 gray(u32 i) { return i * 0x01010101u; }

void dxt(u32 *t, const u8 *p) {  // a 4x4 block; t: 4 rows of 8 texels
    const u32 c0 = be16(p), c1 = be16(p + 2);
    u32 c[4] = {rgb565(c0), rgb565(c1)};
    auto mix = [&](u32 a, u32 b, u32 shift) {
        u32 r = 0;
        for (u32 k = 0; k < 24; k += 8) {
            const u32 x = c[a] >> k & 255, y = c[b] >> k & 255;
            r |= (shift == 1 ? (x + y) / 2 : (x * 5 + y * 3) >> 3) << k;  // (the chip's thirds are eighths)
        }
        return r;
    };
    if (c0 > c1) c[2] = mix(0, 1, 3) | 0xFF000000, c[3] = mix(1, 0, 3) | 0xFF000000;
    else c[2] = mix(0, 1, 1) | 0xFF000000, c[3] = mix(0, 1, 1);
    for (u32 y = 0; y < 4; y++) for (u32 x = 0; x < 4; x++) t[8 * y + x] = c[p[4 + y] >> (6 - 2 * x) & 3];
}
}  // namespace

u32 texture_bytes(u32 f, u32 w, u32 h) {
    const Shape s = shape(f);
    return (w + s.bw - 1) / s.bw * ((h + s.bh - 1) / s.bh) * s.bytes;
}
void texture_shape(u32 f, u32 &bw, u32 &bh, u32 &bytes) {
    const Shape s = shape(f);
    bw = s.bw, bh = s.bh, bytes = s.bytes;
}

void decode_texture(u8 *out, const u8 *p, u32 w, u32 h, u32 f, const u8 *tlut, u32 tf) {
    const Shape s = shape(f);
    u32 *o = (u32 *)out, t[64];
    auto palette = [&](u32 k) { const u32 v = be16(tlut + 2 * k); return tf == 0 ? ia8(v) : tf == 1 ? rgb565(v) : rgb5a3(v); };
    for (u32 y = 0; y < h; y += s.bh)
        for (u32 x = 0; x < w; x += s.bw, p += s.bytes) {
            const u32 n = s.bw * s.bh;
            switch (f) {
                case 0: for (u32 k = 0; k < n; k++) t[k] = gray((k & 1 ? p[k / 2] & 15 : p[k / 2] >> 4) * 17); break;
                case 1: for (u32 k = 0; k < n; k++) t[k] = gray(p[k]); break;
                case 2: for (u32 k = 0; k < n; k++) { const u32 i = (p[k] & 15) * 17; t[k] = rgba(i, i, i, (p[k] >> 4) * 17); } break;
                case 3: for (u32 k = 0; k < n; k++) t[k] = ia8(be16(p + 2 * k)); break;
                case 4: for (u32 k = 0; k < n; k++) t[k] = rgb565(be16(p + 2 * k)); break;
                case 5: for (u32 k = 0; k < n; k++) t[k] = rgb5a3(be16(p + 2 * k)); break;
                case 6: for (u32 k = 0; k < n; k++) t[k] = rgba(p[2 * k + 1], p[2 * k + 32], p[2 * k + 33], p[2 * k]); break;
                case 8: for (u32 k = 0; k < n; k++) t[k] = palette(k & 1 ? p[k / 2] & 15 : p[k / 2] >> 4); break;
                case 9: for (u32 k = 0; k < n; k++) t[k] = palette(p[k]); break;
                case 10: for (u32 k = 0; k < n; k++) t[k] = palette(be16(p + 2 * k) & 0x3FFF); break;
                case 14: dxt(t, p), dxt(t + 4, p + 8), dxt(t + 32, p + 16), dxt(t + 36, p + 24); break;
                default: for (u32 k = 0; k < n; k++) t[k] = 0xFFFF00FF;
            }
            const u32 cw = std::min<u32>(s.bw, w - x), ch = std::min<u32>(s.bh, h - y);
            for (u32 r = 0; r < ch; r++) memcpy(o + (y + r) * w + x, t + r * s.bw, 4 * cw);
        }
}
