#include "rdp.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <deque>

#include "../src/gx/paint.h"
#include "../src/hw/system.h"
#include "gfx.h"

namespace n64 {
namespace {
constexpr u32 ARENA = 8 << 20, ARENA_SIZE = 16 << 20;  // where the textures go, in the other console's memory: nobody else is there. Below it are the copies' names
constexpr u32 STRIDE = 2 * EFB_W;
constexpr u32 MASK = V_POS | V_MTX | V_COL0 | V_TEX0, SIZE = 36;
constexpr u32 TEX_ROWS[2] = {30, 33};                  // where the two textures' matrices are, after the places' ten
constexpr u32 IMAGES = 60, MEMORY = 62;                // how many images are known; and the name for what's only in memory
static_assert(0x01800000 + 0xA0000 * (MEMORY + 1) <= 0x04000000);

u64 mix(u64 h, u64 v) { return h = (h ^ v) * 0xFF51AFD7ED558CCDull, h ^ h >> 32; }
u64 hash_of(const u8 *p, u32 n, u64 h) {
    for (; n >= 8; n -= 8, p += 8) { u64 v; memcpy(&v, p, 8); h = mix(h, v); }
    if (n) { u64 v = 0; memcpy(&v, p, n); h = mix(h, v); }
    return h;
}
constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a) { return r | g << 8 | b << 16 | a << 24; }
constexpr u32 x5(u32 v) { return v << 3 | v >> 2; }
u32 rgb5551(u32 v) { return rgba(x5(v >> 11), x5(v >> 6 & 31), x5(v >> 1 & 31), v & 1 ? 255 : 0); }
u32 ia16(u32 v) { return rgba(v >> 8, v >> 8, v >> 8, v & 255); }
void put_color(u8 (&to)[4], u32 v) { for (u32 k = 0; k < 4; k++) to[k] = v >> (24 - 8 * k); }
// Its depths have 14 bits: three say how many of the eleven others' highest are ones
float depth_of(u32 v) {
    const u32 e = v >> 13 & 7, m = v >> 2 & 0x7FF;
    static constexpr u32 from[8] = {0, 0x20000, 0x30000, 0x38000, 0x3C000, 0x3E000, 0x3F000, 0x3F800}, by[8] = {6, 5, 4, 3, 2, 1, 0, 0};
    return (from[e] + (m << by[e])) / (float)0x3FFFF;
}
}  // namespace

Rdp::Rdp(Machine &m_, System &s_) : m(m_), s(s_), g(*s_.gx) {
    places.resize(12 * 256);
    memset((void *)&told, 0xFF, sizeof told);
    for (float &v : look.proj) v = 0;
    look.proj[0] = look.proj[2] = 1, look.proj[5] = -0.5f, look.flat = true;
}

// ---- commands
u32 Rdp::words(u32 op) {
    op &= 63;
    if (op >= 8 && op < 16) return 8 + (op & 4 ? 16 : 0) + (op & 2 ? 16 : 0) + (op & 1 ? 4 : 0);
    return op == 0x24 || op == 0x25 ? 4 : 2;
}
void Rdp::command(const u32 *w) {
    const u32 op = w[0] >> 24 & 63, a = w[0], b = w[1];
    if (op >= 8 && op < 16) return raw_triangle(w);
    switch (op) {
        case 0x24: case 0x25: return texture_rectangle(w, op & 1);
        case 0x29: sync = true; return;
        case 0x2A: center[1] = b >> 24, width[1] = b >> 16, center[2] = b >> 8, width[2] = b, stale = true; return;
        case 0x2B: center[0] = b >> 8, width[0] = b, stale = true; return;
        case 0x2C: {
            const auto s9 = [](u32 v) { return (s16)((s32)(v << 23) >> 23); };
            convert[0] = s9(a >> 13), convert[1] = s9(a >> 4), convert[2] = s9((a & 15) << 5 | b >> 27), convert[3] = s9(b >> 18), convert[4] = s9(b >> 9), convert[5] = s9(b);
            stale = true;
            return;
        }
        case 0x2D: {
            const u32 to[4] = {a >> 12 & 0xFFF, a & 0xFFF, b >> 12 & 0xFFF, b & 0xFFF};
            if (memcmp(to, scissor, sizeof to)) memcpy(scissor, to, sizeof to), stale = true;
            return;
        }
        case 0x2E: prim_depth = (b >> 16 & 0x7FFF) / 32767.0f, stale = true; return;
        case 0x2F: other_mode(true, 0xFFFFFF, a & 0xFFFFFF), other_mode(false, ~0u, b); return;
        case 0x30: return load_palette(w);
        case 0x32: {
            Tile &t = tiles[b >> 24 & 7];
            t.lo[0] = a >> 12 & 0xFFF, t.lo[1] = a & 0xFFF, t.hi[0] = b >> 12 & 0xFFF, t.hi[1] = b & 0xFFF, stale = true;
            return;
        }
        case 0x33: return load_block(w);
        case 0x34: return load_tile(w);
        case 0x35: {
            Tile &t = tiles[b >> 24 & 7];
            t.format = a >> 21 & 7, t.size = a >> 19 & 3, t.line = a >> 9 & 0x1FF, t.at = a & 0x1FF, t.palette = b >> 20 & 15;
            t.how[1] = b >> 18 & 3, t.mask[1] = b >> 14 & 15, t.shift[1] = b >> 10 & 15, t.how[0] = b >> 8 & 3, t.mask[0] = b >> 4 & 15, t.shift[0] = b & 15;
            for (u8 &k : t.mask) k = std::min<u8>(k, 10);
            stale = true;
            return;
        }
        case 0x36: return fill_rectangle(w);
        case 0x37: fill = b, stale = true; return;
        case 0x38: put_color(fog, b), stale = true; return;
        case 0x39: put_color(blend, b), stale = true; return;
        case 0x3A: put_color(prim, b), prim_least = a >> 8 & 31, prim_lod = a, stale = true; return;
        case 0x3B: put_color(env, b), stale = true; return;
        case 0x3C: if (combine[0] != (a & 0xFFFFFF) || combine[1] != b) combine[0] = a & 0xFFFFFF, combine[1] = b, stale = true; return;
        case 0x3D: from = {b & 0xFFFFFF, (a & 0xFFF) + 1, (u8)(a >> 21 & 7), (u8)(a >> 19 & 3)}; return;
        case 0x3E: depth_image = b & 0xFFFFFF; return;
        case 0x3F: color = {b & 0xFFFFFF, (a & 0xFFF) + 1, (u8)(a >> 21 & 7), (u8)(a >> 19 & 3)}, stale = true; return;
    }
}

// ---- textures: what's loaded
void Rdp::came_from(u32 at, u32 n, u32 addr, u32 stride, u32 dxt) {
    Source o;
    const auto as_wide = [&](u32 line) { return line == stride || (dxt && line >= 8 && !(line & 7) && (2048 + line / 8 - 1) / (line / 8) == dxt); };
    for (u32 k = 0; k < images.size(); k++) {
        const Image &i = images[k];
        if (!(i.whole || i.aside || ((int)k == now && i.dirty)) || addr < i.addr || !as_wide(i.width * i.bytes)) continue;
        const u32 off = addr - i.addr, line = i.width * i.bytes;
        if (off >= line * (to_be_seen(i) ? i.lines : i.low) || (o.image < images.size() && images[o.image].used > i.used)) continue;
        if (((int)k != now || !i.dirty) && sum_of(i) != i.sum) continue;  // (somebody else wrote there)
        o = {k, (float)(off % line) / i.bytes, (float)(off / line)};
        if (g_tell & 2) LOG("    [from] %06x is line %u of image %u at %06x, %u by %u (%u), %s\n", addr, off / line, k, i.addr, i.width, i.lines, i.low, i.whole ? "whole" : i.aside ? "aside" : "now");
    }
    for (u32 k = 0; k < n && at + k < 512; k++) sources[at + k].image = ~0u;
    if (at < 512) sources[at] = o;
}
void Rdp::load_block(const u32 *w) {
    const Tile &t = tiles[w[1] >> 24 & 7];
    const u32 x = w[0] >> 12 & 0xFFF, y = w[0] & 0xFFF, last = w[1] >> 12 & 0xFFF, dxt = w[1] & 0xFFF;
    const u32 bits = 4 << from.size, n = (((last - x + 1) & 0xFFF) * bits / 8 + 7) / 8;  // (in words)
    const u32 at = from.addr + (y * from.width + x) * bits / 8;
    stale = true, loads++;
    for (u32 k = 0, d = 0; k < n && at + 8 * k + 8 <= RAM; k++, d += dxt) {
        const u8 *const p = m.ram + at + 8 * k;
        const bool odd = d >> 11 & 1;
        if (t.size == 3) {  // (red and green in one half of it, and the others in the other)
            for (u32 j = 0; j < 2; j++) {
                const u32 q = ((8 * t.at + 4 * k + 2 * j) ^ (odd << 2)) & 0x7FE;
                memcpy(tmem + q, p + 4 * j, 2), memcpy(tmem + 0x800 + q, p + 4 * j + 2, 2);
            }
            continue;
        }
        u8 *const to = tmem + ((8 * (t.at + k)) & 0xFF8);
        if (odd) memcpy(to, p + 4, 4), memcpy(to + 4, p, 4);
        else memcpy(to, p, 8);
    }
    came_from(t.at, n, at, from.width * bits / 8, dxt);  // (how long a line is may be said only by that)
}
void Rdp::load_tile(const u32 *w) {
    Tile &t = tiles[w[1] >> 24 & 7];
    t.lo[0] = w[0] >> 12 & 0xFFF, t.lo[1] = w[0] & 0xFFF, t.hi[0] = w[1] >> 12 & 0xFFF, t.hi[1] = w[1] & 0xFFF;
    const u32 x = t.lo[0] >> 2, y = t.lo[1] >> 2, across = ((t.hi[0] >> 2) - x + 1) & 0x3FF, down = ((t.hi[1] >> 2) - y + 1) & 0x3FF, bits = 4 << from.size, stride = from.width * bits / 8;
    const u32 at = from.addr + y * stride + x * bits / 8, bytes = across * bits / 8;
    stale = true, loads++;
    for (u32 r = 0; r < down; r++) {
        const u32 p = at + r * stride, swap = (r & 1) << 2;
        if (p + bytes + 8 > RAM) break;
        if (from.size == 3) {
            for (u32 k = 0; k < across; k++) {
                const u32 q = ((8 * (t.at + r * t.line) + 2 * k) ^ swap) & 0x7FE;
                memcpy(tmem + q, m.ram + p + 4 * k, 2), memcpy(tmem + 0x800 + q, m.ram + p + 4 * k + 2, 2);
            }
            continue;
        }
        const u32 to = 8 * (t.at + r * t.line);
        for (u32 k = 0; k < bytes; k += 4) {
            u32 v;
            memcpy(&v, m.ram + p + k, 4), memcpy(tmem + (((to + k) ^ swap) & 0xFFC), &v, std::min(4u, (bytes - k + 3) & ~3u));
        }
    }
    came_from(t.at, std::max<u32>(t.line, 1) * down, at, stride);
}
void Rdp::load_palette(const u32 *w) {
    const Tile &t = tiles[w[1] >> 24 & 7];
    const u32 x = w[0] >> 14 & 0x3FF, y = w[0] >> 2 & 0x3FF, n = ((w[1] >> 14 & 0x3FF) - x + 1) & 0x3FF, at = from.addr + 2 * (y * from.width + x);
    stale = true, loads++;
    for (u32 k = 0; k < n && at + 2 * k + 2 <= RAM && t.at + k < 512; k++) for (u32 j = 0; j < 8; j += 2) memcpy(tmem + 8 * (t.at + k) + j, m.ram + at + 2 * k, 2);
}

// ---- textures: what they're of
void Rdp::decode(const Texels &t, const u32 *xs, u32 w, const u32 *ys, u32 h, u32 *to) const {
    const u32 table = other_h >> 14 & 3;
    const auto color = [&](u32 k) { const u32 v = be16(tmem + 0x800 + 8 * (k & 255)); return table & 1 ? ia16(v) : rgb5551(v); };
    const auto rows = [&](auto texel) {
        for (u32 y = 0; y < h; y++) {
            const u32 row = t.from + ys[y] * t.line, swap = t.chips ? (ys[y] & 1) << 2 : 0;
            for (u32 x = 0; x < w; x++) *to++ = texel(row, swap, xs[x]);
        }
    };
    const auto byte = [&](u32 row, u32 swap, u32 at) { return (u32)t.mem[((row + at) ^ swap) & t.mask]; };
    const auto half = [&](u32 row, u32 swap, u32 x) { return be16(t.mem + (((row + 2 * x) ^ swap) & t.mask & ~1u)); };
    if (t.size == 0) {
        const auto four = [&](u32 row, u32 swap, u32 x) { const u32 v = byte(row, swap, x >> 1); return x & 1 ? v & 15 : v >> 4; };
        if (table >> 1) rows([&](u32 r, u32 s, u32 x) { return color(t.palette << 4 | four(r, s, x)); });
        else if (t.format == 3) rows([&](u32 r, u32 s, u32 x) { const u32 v = four(r, s, x), i = (v >> 1) * 0x49 >> 1; return rgba(i, i, i, v & 1 ? 255 : 0); });
        else rows([&](u32 r, u32 s, u32 x) { return four(r, s, x) * 0x11111111u; });
    } else if (t.size == 1) {
        if (table >> 1) rows([&](u32 r, u32 s, u32 x) { return color(byte(r, s, x)); });
        else if (t.format == 3) rows([&](u32 r, u32 s, u32 x) { const u32 v = byte(r, s, x), i = (v >> 4) * 17; return rgba(i, i, i, (v & 15) * 17); });
        else rows([&](u32 r, u32 s, u32 x) { return byte(r, s, x) * 0x01010101u; });
    } else if (t.size == 2) {
        if (t.format == 1) {  // (two texels share their colors: Y, and U or V)
            rows([&](u32 r, u32 s, u32 x) {
                const float u = (half(r, s, x & ~1u) >> 8) - 128.0f, v = (half(r, s, x | 1) >> 8) - 128.0f, y = half(r, s, x) & 255;
                const auto to8 = [](float f) { return (u32)std::clamp(f, 0.0f, 255.0f); };
                return rgba(to8(y + 1.37f * v), to8(y - 0.34f * u - 0.70f * v), to8(y + 1.73f * u), 255);
            });
        } else if (t.format == 3) rows([&](u32 r, u32 s, u32 x) { return ia16(half(r, s, x)); });
        else rows([&](u32 r, u32 s, u32 x) { return rgb5551(half(r, s, x)); });
    } else if (!t.chips) rows([&](u32 r, u32, u32 x) { const u8 *const p = t.mem + ((r + 4 * x) & t.mask & ~3u); return rgba(p[0], p[1], p[2], p[3]); });
    else rows([&](u32 r, u32 s, u32 x) { const u32 at = ((r + 2 * x) ^ s) & 0x7FE; return rgba(tmem[at], tmem[at + 1], tmem[0x800 + at], tmem[0x801 + at]); });
}
u64 Rdp::content(const Tile &t, u32 w, u32 h, u64 x) const {  // what it reads, of texels up to w and rows up to h
    const u32 all = t.size == 3 ? 0x800 : 0x1000, from = 8 * t.at % all, n = std::min(all, 8 * t.line * (h - 1) + std::max(8u, (w * (t.size == 3 ? 16 : 4 << t.size) + 7) / 8) + 8);
    const auto some = [&](u32 base) { const u32 a = std::min(n, all - from); x = hash_of(tmem + base + from, a, x), x = hash_of(tmem + base, n - a, x); };
    some(0);
    if (t.size == 3) some(0x800);
    if (const u32 table = other_h >> 14 & 3; table >> 1 && t.size < 2) x = mix(t.size ? hash_of(tmem + 0x800, 0x800, x) : hash_of(tmem + 0x800 + 128 * t.palette, 128, x), table);
    return mix(x, t.format | t.size << 4 | t.line << 8 | (u64)t.palette << 20);
}
const Rdp::Slot &Rdp::slot(u64 hash, u32 w, u32 h, u32 levels, const u32 *from) {
    u32 bytes = 0;
    for (u32 l = 0; l < levels; l++) bytes += 4 * std::max(1u, w >> l) * std::max(1u, h >> l);
    const u32 room = (bytes + 31) & ~31u;
    // The oldest ones go: they're next to where the last one was put
    static_assert(ARENA + ARENA_SIZE <= 0x01800000);
    const auto drop = [&] { slots.erase(ring[ring_at].hash), g.texture_time++, ring_at++; };
    if (arena + room > ARENA_SIZE) {
        while (ring_at < ring.size() && ring[ring_at].addr >= arena) drop();
        arena = 0;
    }
    while (ring_at < ring.size() && ring[ring_at].addr < arena + room && ring[ring_at].addr + ring[ring_at].bytes > arena) drop();
    if (ring_at > 4096 && ring_at * 2 > ring.size()) ring.erase(ring.begin(), ring.begin() + ring_at), ring_at = 0;
    memcpy(s.ram(ARENA + arena), from, bytes);
    ring.push_back({arena, room, hash});
    Slot &x = slots[hash] = {ARENA + arena, w, h, levels, hash};
    return arena += room, x;
}
Rdp::Unit Rdp::unit_of(u32 n, u32 index, u32 levels, bool smooth, bool mips) {
    const Tile &t = tiles[index & 7];
    const u32 other = (other_h >> 14 & 3) | smooth << 2 | mips << 3;
    Known &k = known[n];
    const Source &src = sources[t.at];
    if (src.image == ~0u && k.loads == loads && k.other == other && k.levels == levels && k.tile == t) return k.unit;
    Unit u;
    const float plus = smooth ? 0.5f : 0;
    const float by[2] = {t.shift[0] < 11 ? 1.0f / (1 << t.shift[0]) : (float)(1 << (16 - t.shift[0])), t.shift[1] < 11 ? 1.0f / (1 << t.shift[1]) : (float)(1 << (16 - t.shift[1]))};
    if (src.image < images.size()) {  // what was drawn before, used again
        Image &i = images[src.image];
        if ((int)src.image == now && i.dirty) leave(false);
        u.addr = name(src.image, !i.whole || i.aside), u.w = std::min(EFB_W, (u32)(i.width * i.kx)), u.h = std::min(EFB_H, (u32)(i.lines * i.ky));
        u.mode0 = smooth ? 0x90 : 0;
        u.s[0] = by[0] * i.kx / u.w, u.s[1] = (src.x - t.lo[0] / 4.0f + plus) * i.kx / u.w, u.t[0] = by[1] * i.ky / u.h, u.t[1] = (src.y - t.lo[1] / 4.0f + plus) * i.ky / u.h;
        return u;
    }
    const u32 texels = t.line * 16u >> t.size << (t.size == 3);  // (in a row)
    u32 size[2], wrap[2];
    for (u32 c = 0; c < 2; c++) {
        const u32 span = ((t.hi[c] - t.lo[c]) >> 2 & 0x3FF) + 1, of = t.mask[c] ? 1u << t.mask[c] : 0;
        const bool clamped = t.how[c] & 2 || !of;
        size[c] = clamped ? span : of, wrap[c] = clamped ? 0 : t.how[c] & 1 ? 2 : 1;
        if (!of) size[c] = std::min(size[c], std::max(1u, c ? t.line ? 512u / t.line : 1024u : t.line ? texels : 1024u));
    }
    u32 xs[1024], ys[1024], most[2] = {0, 0};
    const auto fold = [&](u32 v, u32 c) {  // where the texel is that's seen at that place
        if (!t.mask[c]) return v;
        const u32 of = 1u << t.mask[c], in = v & (of - 1);
        return t.how[c] & 1 && v & of ? of - 1 - in : in;
    };
    for (u32 x = 0; x < size[0]; x++) xs[x] = fold(x, 0), most[0] = std::max(most[0], xs[x]);
    for (u32 y = 0; y < size[1]; y++) ys[y] = fold(y, 1), most[1] = std::max(most[1], ys[y]);
    u32 deep = 1;
    if (mips) deep = std::min<u32>(levels, 32 - std::countl_zero(std::max(size[0], size[1])));
    u64 h = content(t, most[0] + 1, most[1] + 1, mix((u64)size[0] << 32 | size[1] << 8 | deep, (t.how[0] | t.how[1] << 4) + (t.mask[0] << 8 | t.mask[1] << 12)));
    const auto fits = [&](u32 l) {  // whether the program has a smaller one there, half of the one before each way
        const Tile &o = tiles[(index + l) & 7];
        const auto span = [&](u32 c) { return o.mask[c] && !(o.how[c] & 2) ? 1u << o.mask[c] : ((o.hi[c] - o.lo[c]) >> 2 & 0x3FF) + 1u; };
        return span(0) == std::max(1u, size[0] >> l) && span(1) == std::max(1u, size[1] >> l) && o.format == t.format && o.size == t.size;
    };
    for (u32 l = 1; l < deep; l++) if (fits(l)) h = content(tiles[(index + l) & 7], std::max(1u, size[0] >> l), std::max(1u, size[1] >> l), h);
    h |= 1;
    auto it = slots.find(h);
    if (it == slots.end()) {
        px.resize(2 * size[0] * size[1] + 32);
        decode(in_chip(t), xs, size[0], ys, size[1], px.data());
        u32 *last = px.data(), *to = last + size[0] * size[1];
        for (u32 l = 1; l < deep; l++) {
            const u32 w = std::max(1u, size[0] >> l), d = std::max(1u, size[1] >> l), lw = std::max(1u, size[0] >> (l - 1)), ld = std::max(1u, size[1] >> (l - 1));
            if (fits(l)) decode(in_chip(tiles[(index + l) & 7]), xs, w, ys, d, to);
            else for (u32 y = 0; y < d; y++) for (u32 x = 0; x < w; x++) {
                const u32 a = last[std::min(2 * y, ld - 1) * lw + std::min(2 * x, lw - 1)], b = last[std::min(2 * y, ld - 1) * lw + std::min(2 * x + 1, lw - 1)];
                const u32 c = last[std::min(2 * y + 1, ld - 1) * lw + std::min(2 * x, lw - 1)], e = last[std::min(2 * y + 1, ld - 1) * lw + std::min(2 * x + 1, lw - 1)];
                u32 v = 0;
                for (u32 p = 0; p < 32; p += 8) v |= ((a >> p & 255) + (b >> p & 255) + (c >> p & 255) + (e >> p & 255) + 2) / 4 << p;
                to[y * w + x] = v;
            }
            last = to, to += w * d;
        }
        slot(h, size[0], size[1], deep, px.data()), it = slots.find(h);
    }
    u.addr = it->second.addr, u.w = size[0], u.h = size[1], u.levels = deep;
    u.mode0 = wrap[0] | wrap[1] << 2 | (smooth ? 0x90 : 0) | (deep > 1 ? 2 << 5 : 0), u.mode1 = (deep - 1) * 16 << 8;
    u.s[0] = by[0] / size[0], u.s[1] = (plus - t.lo[0] / 4.0f) / size[0], u.t[0] = by[1] / size[1], u.t[1] = (plus - t.lo[1] / 4.0f) / size[1];
    k = {t, loads, other, levels, u};
    return u;
}

// ---- the images it draws in
u64 Rdp::sum_of(const Image &i) const {
    u64 h = 1;
    const u32 row = i.width * i.bytes, lines = to_be_seen(i) ? i.lines : i.low;  // (how many a texture has is only known by what was drawn: past them there's something else)
    for (u32 k = 0; k < 17 && lines; k++) if (const u32 at = i.addr + std::min(lines * k / 16, lines - 1) * row; at + row <= RAM) h = hash_of(m.ram + at, row, h);
    return h;
}
bool Rdp::to_be_seen(const Image &i) const { return i.times || (seen_images < 2 && i.width == tv_width); }
int Rdp::image_at(u32 addr, u32 w, u32 bytes) {
    for (u32 k = 0; k < images.size(); k++) if (Image &i = images[k]; i.addr == addr && i.width == w && i.bytes == bytes) return i.used = m.fields, k;
    for (Image &i : images) if (i.addr == addr) i.addr = ~0u >> 1, i.whole = i.aside = false, i.times = 0;  // (something else is there now)
    u32 k = images.size();
    for (u32 j = 0; j < images.size(); j++) if (images[j].addr == ~0u >> 1 && (int)j != now) k = j;
    if (k == IMAGES) for (u32 j = k = 0; j < IMAGES; j++) if ((int)j != now && ((int)k == now || images[j].used < images[k].used)) k = j;
    if (k == images.size()) images.emplace_back();
    Image i;
    i.addr = addr, i.width = w, i.bytes = bytes, i.used = m.fields;
    // (one of more points than the television has shown so far comes with as many lines: if it isn't so, it's put right when it's seen)
    if (w == tv_width || w >= 300) i.lines = w > 500 && tv_width < 500 ? 480 : tv_lines, i.kx = (float)EFB_W / w, i.ky = 480.0f / i.lines;
    else i.kx = i.ky = 2;
    return images[k] = i, k;
}
void Rdp::copy(const Image &i, u32 to, bool shown) {
    flush();
    const u32 w = std::min(EFB_W, (u32)(i.width * i.kx)), h = std::min(EFB_H, (u32)(i.lines * i.ky));
    g.bp[0x40] |= 0x10, g.bp[0x41] |= 0x18, g.bp[0x43] = !shown && !to_be_seen(i);
    g.bp[0x49] = 0, g.bp[0x4A] = (w - 1) | (h - 1) << 10, g.bp[0x4B] = to >> 5, g.bp[0x4D] = STRIDE >> 5, g.bp[0x4E] = 256, g.bp[0x4F] = 0xFF00, g.bp[0x50] = 0, g.bp[0x51] = 0xFFFFFF;
    g.bp[0x52] = shown ? 1 << 14 | 1 << 11 : 12 << 3;
    g.chip[0] |= 1;
    g.render->copy(g);
    if (g_tell & 8) {  // (each copy as a file)
        std::vector<u8> is;
        u32 iw = 0, ih = 0;
        static u32 n = 0;
        const bool ok = g.render->look(to, is, iw, ih);
        LOG("  [copy] %u: image of %06x to %06x%s, %ux%u%s\n", n, i.addr, to, shown ? ", shown" : "", iw, ih, ok ? "" : ": nothing there");
        if (FILE *f = ok ? fopen(("copy-" + std::to_string(n++) + ".ppm").c_str(), "wb") : nullptr) { fprintf(f, "P6 %u %u 255\n", iw, ih); for (u32 k = 0; k < iw * ih; k++) fwrite(&is[4 * k], 1, 3, f); fclose(f); }
    }
    told.z = told.blend = told.pixel = ~0u;
}
void Rdp::leave(bool done) {
    if (now < 0) return;
    Image &i = images[now];
    if (!i.dirty) return;
    flush();
    if (done) copy(i, name(now, false), true), i.whole = true, i.aside = false, now = -1;
    else copy(i, name(now, true), false), i.aside = true;
    i.dirty = false, i.sum = sum_of(i);
}
void Rdp::onto() {
    const u32 bytes = color.size == 3 ? 4 : color.size == 2 ? 2 : 1;
    if (now >= 0 && images[now].addr == color.addr && images[now].width == color.width && images[now].bytes == bytes) return;
    const int to = image_at(color.addr, color.width, bytes);
    if (now >= 0 && images[now].dirty) leave(to_be_seen(images[now]) && to_be_seen(images[to]));
    now = to;
    Image &i = images[now];
    if (g_tell & 1) LOG("  [onto] image %d at %06x, %u by %u for %.2f %.2f, %u bytes%s%s%s\n", now, i.addr, i.width, i.lines, i.kx, i.ky, i.bytes, i.whole ? ", whole" : "", i.aside ? ", aside" : "", to_be_seen(i) ? "" : ", not to be seen");
    back = true, stale = true;
}
// Something's about to be drawn in the image, and not all over it: it goes over what was there
void Rdp::put_back() {
    back = false;
    Image &i = images[now];
    const bool keep_rect = rect, keep_as = as_it_is;
    rect = as_it_is = true, quad_used = true;
    const float w = i.width * i.kx, h = i.lines * i.ky, x[4] = {0, w, w, 0}, y[4] = {0, 0, h, h}, u[4] = {0, 1, 1, 0}, v[4] = {0, 0, 1, 1};
    static constexpr u8 white[4] = {255, 255, 255, 255};
    quad_out(x, y, 0, u, v, white);
    rect = keep_rect, as_it_is = keep_as, quad_used = false, stale = true;
}
void Rdp::end_of_picture() {
    sync = false, flush();
    if (now < 0 || !images[now].dirty || !to_be_seen(images[now])) return;
    Image &i = images[now];
    // (the last list ended with this one, nobody has seen it, and it went on)
    if (ended == now && !i.begun) { if (++parts >= 6) parts = 6, in_parts = true; } else if (parts && !--parts) in_parts = false;
    ended = now, i.begun = 0;
    if (!in_parts) leave(true);
}
Rdp::Shows Rdp::shown(const Frame &f) {
    Shows o;
    flush();
    if (!f.on || f.width < 64) return o;
    // (of a picture with 480 lines each field may have every other one: then it's told that they're twice as wide)
    const bool other = f.interlaced && f.width > 700;
    const u32 width = other ? f.width / 2 : f.width, row = width * f.bytes;
    const float tall = other ? f.h * 2 : f.h;
    tv_width = width, tv_lines = tall > 300 ? 480 : tall > 250 ? 288 : 240;
    int at = -1;
    for (u32 k = 0; k < images.size(); k++) if (const Image &i = images[k]; i.width == width && i.bytes == f.bytes && f.origin >= i.addr && f.origin < i.addr + row * std::min(i.lines, 64u) && (i.whole || i.aside || ((int)k == now && i.dirty)))
        if (at < 0 || i.used > images[at].used || (i.used == images[at].used && i.addr > images[at].addr)) at = k;  // (there may be an old one where this one is, in part)
    o.on = true, o.stride = STRIDE;
    if (g_tell & 1) LOG("[n64] field %u: shows %06x, %u wide, %u bytes, %.0f by %.0f from %.1f %.1f: image %d; status %x\n", m.fields, f.origin, f.width, f.bytes, f.w, f.h, f.x, f.y, at, f.status);
    if (at >= 0) {
        Image &i = images[at];
        if (i.lines != tv_lines) return i.lines = tv_lines, i.ky = 480.0f / tv_lines, i.whole = i.aside = i.dirty = false, i.times++, stale = true, o;  // (what it has was drawn for another number of them)
        seen_images += !i.times, i.times++, i.begun = 1;
        if (at == now && i.dirty) leave(true);
        else if (!i.whole || i.aside) {  // (only a texture was made of it: it wasn't known that it was to be seen)
            const int was = now;
            if (was >= 0 && was != at && images[was].dirty) leave(false);
            now = at, back = true, put_back(), flush(), i.dirty = true, leave(true);
            if (was >= 0 && was != at) now = was, back = true;
        }
        if (sum_of(i) == i.sum) {
            const u32 off = f.origin - i.addr;
            u32 x = (off % row) / f.bytes, y = off / row;
            if (f.interlaced) { if (y - i.top + 1 <= 2) y = i.top; else i.top = y; }  // (each field begins a line further than the other)
            const u32 x0 = std::lround((x + f.x) * i.kx), y0 = std::lround((y + f.y) * i.ky), w = i.width * i.kx, h = i.lines * i.ky;
            o.addr = name(at, false) + y0 * STRIDE + 2 * x0, o.width = std::min<u32>(std::lround(f.w * i.kx), w - std::min(w, x0)), o.height = std::min<u32>(std::lround(tall * i.ky), h - std::min(h, y0));
            return o;
        }
    }
    // What's in memory, that the program put there itself
    const u32 w = std::min(width, 640u), h = std::clamp<u32>(std::lround(tall), 1, 480);
    if (f.origin + row * h > RAM) return o.on = false, o;
    px.resize(w * h);
    for (u32 y = 0; y < h; y++) for (u32 x = 0; x < w; x++) {
        const u8 *const p = m.ram + f.origin + y * row + x * f.bytes;
        px[y * w + x] = (f.bytes == 4 ? rgba(p[0], p[1], p[2], 255) : rgb5551(be16(p))) | 0xFF000000;
    }
    const u64 hash = hash_of((const u8 *)px.data(), 4 * w * h, mix(w, h)) | 1;
    const u32 to = name(MEMORY, false);
    const auto place = [&] { return o.addr = to, o.width = EFB_W, o.height = 480, o; };
    static u64 last = 0;
    if (hash == std::exchange(last, hash)) return place();
    if (now >= 0 && images[now].dirty) leave(false);
    const auto it = slots.find(hash);
    const Slot &x = it != slots.end() ? it->second : slot(hash, w, h, 1, px.data());
    Image i;
    i.addr = 0, i.width = w, i.lines = h, i.kx = (float)EFB_W / w, i.ky = 480.0f / h;
    images.push_back(i);
    const int was = now;
    now = images.size() - 1;
    const u32 from = x.addr;
    rect = as_it_is = quad_used = true, known[0] = {}, known[0].unit.addr = from, known[0].unit.w = w, known[0].unit.h = h, known[0].unit.mode0 = 0x90;
    const float q = EFB_W, r = 480, xs[4] = {0, q, q, 0}, ys[4] = {0, 0, r, r}, us[4] = {0, 1, 1, 0}, vs[4] = {0, 0, 1, 1};
    static constexpr u8 white[4] = {255, 255, 255, 255};
    back = false, memory_unit = true, quad_out(xs, ys, 0, us, vs, white), memory_unit = false;
    copy(i, to, true);
    images.pop_back(), known[0] = {};
    now = was, back = now >= 0, rect = as_it_is = quad_used = false, stale = true;
    return place();
}

// ---- what's drawn: the state as the other chip's registers
void Rdp::flush() {
    if (g.ib.size() > g.ib_from) g.render->draw(g), drawn++;
    g.vb_from = g.vb.size(), g.ib_from = g.ib.size(), batch++, rows = 0;
}
void Rdp::settle() {
    if (!stale) return;
    stale = false;
    Regs r = told;
    Image &i = images[now];
    const u32 l = other_l, cyc = as_it_is ? (u32)COPY : cycle();
    const bool seen = to_be_seen(i);
    r.pixel = !seen;
    // where: the scissor, in the frame buffer's points
    {
        const float w = i.width * i.kx, h = i.lines * i.ky;
        const bool whole = quad_used && as_it_is;
        // (a world that stops a point or two before a side, where a television didn't reach, goes to it: behind there's only the sky's color)
        const u32 full = i.width * 4, left = !rect && scissor[0] <= 8 ? 0 : scissor[0], right = !rect && scissor[2] < full && scissor[2] + 8 >= full ? full : scissor[2];
        const u32 x0 = whole ? 0 : std::clamp<float>(std::lround(left / 4.0f * i.kx), 0, EFB_W), x1 = whole ? w : std::clamp<float>(std::lround(right / 4.0f * i.kx), 0, w);
        const u32 y0 = whole ? 0 : std::clamp<float>(std::lround(scissor[1] / 4.0f * i.ky), 0, EFB_H), y1 = whole ? h : std::clamp<float>(std::lround(scissor[3] / 4.0f * i.ky), 0, h);
        if (!whole && !clear_depth) i.low = std::max(i.low, std::min(i.lines, (scissor[3] + 3) / 4u));
        // (nothing in it: one that ends before it begins)
        r.scissor[0] = x0 << 12 | y0, r.scissor[1] = (std::max(x1, 1u) - 1) << 12 | (std::max(y1, 1u) - 1);
        if (x1 <= x0 || y1 <= y0) r.scissor[0] = 1 << 12 | 1, r.scissor[1] = 0;
    }
    // what its color is made of
    struct Cycle { u32 c[4], a[4]; };
    const u32 hi = combine[0], lo = combine[1];
    Cycle y[2] = {{{hi >> 20 & 15, lo >> 28, hi >> 15 & 31, lo >> 15 & 7}, {hi >> 12 & 7, lo >> 12 & 7, hi >> 9 & 7, lo >> 9 & 7}},
                  {{hi >> 5 & 15, lo >> 24 & 15, hi & 31, lo >> 6 & 7}, {lo >> 21 & 7, lo >> 3 & 7, lo >> 18 & 7, lo & 7}}};
    bool twice = cyc == TWO, mips = false, one_texture = false;
    const bool by_far = (other_h >> 16 & 1) && !rect && look.levels && cyc <= TWO;
    if (cyc == ONE) y[0] = y[1];
    const auto tidy = [](Cycle &k) {
        if (k.c[0] > 7) k.c[0] = 8;
        if (k.c[1] > 7) k.c[1] = 8;
        if (k.c[2] > 15) k.c[2] = 16;
        if (k.c[2] == 16 || (k.c[0] == k.c[1] && k.c[0] < 6) || (k.c[0] == 8 && k.c[1] == 8)) k.c[0] = k.c[1] = 8, k.c[2] = 16;
        if (k.a[2] == 7 || k.a[0] == k.a[1]) k.a[0] = k.a[1] = k.a[2] = 7;
    };
    tidy(y[0]), tidy(y[1]);
    if (twice && by_far) {  // between two sizes of it by how far it is: that's one texture with its smaller ones
        const Cycle &k = y[0];
        const bool rgb = k.c[0] == 2 && k.c[1] == 1 && k.c[2] == 13 && k.c[3] == 1, alpha = k.a[0] == 2 && k.a[1] == 1 && k.a[2] == 0 && k.a[3] == 1;
        if (rgb) y[0].c[0] = y[0].c[1] = 8, y[0].c[2] = 16, y[0].c[3] = 1, mips = one_texture = true;
        if (alpha) y[0].a[0] = y[0].a[1] = y[0].a[2] = 7, y[0].a[3] = 1;
    } else if (by_far) mips = true;
    const auto plain = [](const Cycle &k) { return k.c[2] == 16 && k.c[3] == 0 && k.a[2] == 7 && k.a[3] == 0; };
    if (twice && plain(y[1])) twice = false;
    u32 uses = 0;  // 1, 2: textures; 4: prim, 8: env, 16: shade, 32: chance, 64: the key's and the conversion's numbers, 128: how far
    for (u32 n = 0; n <= twice; n++) {
        const u32 first = n ? 2 : 1, second = n ? 1 : 2;
        for (u32 j = 0; j < 4; j++) {
            switch (const u32 x = y[n].c[j]) {
                case 1: uses |= first; break;
                case 2: uses |= second; break;
                case 3: uses |= 4; break;
                case 4: uses |= 16; break;
                case 5: uses |= 8; break;
                case 6: uses |= j == 1 || j == 2 ? 64 : 0; break;
                case 7: uses |= j == 0 ? 32 : j == 1 ? 64 : 0; break;
                default: if (j == 2) uses |= x == 8 ? first : x == 9 ? second : x == 10 ? 4 : x == 11 ? 16 : x == 12 ? 8 : x == 13 ? 128 : x == 14 ? 64 : x == 15 ? 64 : 0;
            }
            switch (y[n].a[j]) {
                case 0: uses |= j == 2 ? 128 : 0; break;
                case 1: uses |= first; break;
                case 2: uses |= second; break;
                case 3: uses |= 4; break;
                case 4: uses |= 16; break;
                case 5: uses |= 8; break;
                case 6: uses |= j == 2 ? 64 : 0; break;
            }
        }
    }
    u32 kind = 1 | twice << 1, blender = 0, mixed = 0;
    if (cyc >= COPY) {
        uses = cyc == COPY, twice = false, kind = cyc == COPY ? 1 | 4 : 1;
        y[0] = {{8, 8, 16, 3}, {7, 7, 7, 3}};
        if (cyc == COPY && l & 1 && !as_it_is) kind |= 1 << 6;
    } else {
        // what's left out
        if (l & 1) { if (l & 2) kind |= 2 << 4, uses |= 32; else if (blend[3]) kind |= 1 << 4, uses |= 256; }
        const auto step = [&](u32 n) { return (l >> (30 - 2 * n) & 3) | (l >> (26 - 2 * n) & 3) << 2 | (l >> (22 - 2 * n) & 3) << 4 | (l >> (18 - 2 * n) & 3) << 6; };
        const auto same = [](u32 v) { const u32 p = v & 3, a = v >> 2 & 3, q = v >> 4 & 3, b = v >> 6; return p == 0 && q == 0 && (b == 0 || (a == 3 && b == 2)); };
        const auto of = [&](u32 v, u32 which) {  // what of the fog's color, the blender's and the vertex's it needs
            const u32 p = v & 3, a = v >> 2 & 3, q = v >> 4 & 3;
            if (which & 1) uses |= p == 2 ? 256 : p == 3 ? 512 : 0;
            if (which & 2) uses |= q == 2 ? 256 : q == 3 ? 512 : 0;
            uses |= a == 1 ? 512 : a == 2 ? 16 : 0;
        };
        const u32 first = step(0), last = cyc == TWO ? step(1) : first;
        if (cyc == TWO && (first & 3) != 1 && (first >> 4 & 3) != 1 && !same(first)) blender |= first | 1 << 8, of(first, 3);
        const u32 p = last & 3, a = last >> 2 & 3, q = last >> 4 & 3, b = last >> 6;
        const bool forced = l >> 14 & 1, by_cover = l >> 13 & 1, covers = l >> 12 & 1;
        u32 how = 0;
        if (p != 1 && q != 1) how = same(last) ? 0 : 1;
        else if (p != 1) {
            if (!forced || b == 1) how = p ? 2 : 0;
            else if (a == 3) mixed = 1 | 1 << 5;                                     // (nothing of it)
            else how = 2, mixed = 1 | 4 << 8 | (b == 0 ? 5 : b == 2 ? 1 : 0) << 5;
        } else if (q != 1) how = 3, mixed = 1 | (b == 0 ? 5 : 1) << 8 | (a == 3 ? 0 : 4) << 5;
        else mixed = 1 | 1 << 5;
        // (its own alpha is how much of the point it covers: all)
        if (how >= 2 && a == 0 && by_cover && !covers) kind |= 1 << 8, mixed = how == 2 ? 0 : mixed;
        if (covers) kind |= (mixed ? 2 : 1) << 6;
        if (!mixed && how == 2) how = 1;
        blender |= last << 9 | how << 17;
        if (!how) blender &= 0x1FF; else of(last, how == 1 ? 3 : how == 2 ? 1 : 2);
    }
    if (clear_depth) uses = 0, kind = 1;
    if (!seen && !mixed && cyc != FILL) kind |= 1 << 8;
    if (one_texture) uses &= ~2u;
    const u32 gens = uses & 2 ? 2 : uses & 1;
    r.blend = clear_depth ? 0 : 8 | mixed | (seen ? 0 : 16);
    r.chip[0] = kind, r.chip[3] = blender;
    r.chip[1] = y[0].c[0] << 20 | y[0].c[2] << 15 | y[0].a[0] << 12 | y[0].a[2] << 9, r.chip[2] = y[0].c[1] << 28 | y[0].c[3] << 15 | y[0].a[1] << 12 | y[0].a[3] << 9;
    if (twice) r.chip[1] |= y[1].c[0] << 5 | y[1].c[2], r.chip[2] |= y[1].c[1] << 24 | y[1].a[0] << 21 | y[1].a[2] << 18 | y[1].c[3] << 6 | y[1].a[1] << 3 | y[1].a[3];
    if (r.chip[0] & 4) r.chip[1] = r.chip[2] = 0;
    // the numbers it takes
    const auto put = [](s16 (&to)[4], const u8 (&v)[4]) { for (u32 k = 0; k < 4; k++) to[k] = v[k]; };
    if (cyc == FILL) {
        u8 c[4];
        const u32 v = color.size == 3 ? fill : __builtin_bswap32(rgb5551(fill >> 16));
        put_color(c, v), put(r.colors[0], c);
    } else if (uses & 4) put(r.colors[0], prim);
    if (uses & 8) put(r.colors[1], env);
    if (uses & 512) put(r.colors[2], fog);
    if (uses & 256) put(r.colors[3], blend);
    if (uses & (64 | 32)) {
        r.others[0][0] = prim_lod, r.others[0][1] = convert[4], r.others[0][2] = convert[5], r.others[0][3] = uses & 32 ? m.fields * 37 & 255 : 0;
        put(r.others[1], center), put(r.others[2], width);
    }
    if (uses & 128) r.others[3][0] = 0;
    // the textures
    const u32 tile = rect ? rect_tile : look.tile + (mips && (other_h >> 18 & 1)), filter = other_h >> 12 & 3;
    const bool smooth = filter && cyc < COPY;
    if (quad_used && as_it_is) {
        if (!memory_unit) {
            Unit u;
            u.addr = name(now, !i.whole || i.aside), u.w = std::min(EFB_W, (u32)(i.width * i.kx)), u.h = std::min(EFB_H, (u32)(i.lines * i.ky)), u.s[0] = u.t[0] = 1;
            r.unit[0] = u;
        } else r.unit[0] = known[0].unit, r.unit[0].s[0] = r.unit[0].t[0] = 1;
    } else for (u32 n = 0; n < gens; n++) if (given && !n) r.unit[0] = *given;
    else if (uses >> n & 1) r.unit[n] = unit_of(n, tile + n, look.levels + 1, smooth, mips && !n);
    r.gens = gens;
    // depth
    const bool fixed = l >> 2 & 1, deep = cyc < COPY && (rect ? fixed : look.depth || fixed), compares = deep && l >> 4 & 1, writes = deep && l >> 5 & 1;
    r.z = clear_depth ? 1 | 7 << 1 | 1 << 4 : compares || writes ? 1 | (compares ? 3 : 7) << 1 | writes << 4 : 0;
    const float decal = compares && (l >> 10 & 3) == 3 ? 1 / 4096.0f : 0;
    r.gen = gens | 1 << 4 | (std::max(gens, 1u) - 1) << 10;
    if (rect) {
        const float p[6] = {2.0f / EFB_W, -1, -2.0f / EFB_H, 1, 1, -1}, v[6] = {EFB_W / 2.0f, -(EFB_H / 2.0f), 16777216.0f, EFB_W / 2.0f + 342, EFB_H / 2.0f + 342, (1 - decal) * 16777216.0f};
        memcpy(r.proj, p, sizeof p), memcpy(r.view, v, sizeof v), r.flat = 1;
    } else {
        memcpy(r.proj, look.proj, sizeof r.proj), r.flat = look.flat;
        const float far = fixed ? prim_depth : look.middle[2] + look.scale[2], range = fixed ? 0 : 2 * look.scale[2];
        const float v[6] = {look.scale[0] * i.kx, look.scale[1] * i.ky, range * 16777216.0f, look.middle[0] * i.kx + 342, look.middle[1] * i.ky + 342, (far - decal) * 16777216.0f};
        memcpy(r.view, v, sizeof v);
        r.gen |= (look.cull & 3) << 14 | (u32)look.clamps << 30;
    }
    if (memcmp(&r, &told, sizeof r)) {
        flush();
        if ((int)(&i - images.data()) != now) return stale = true, settle();
        regs = r, apply();
        if (g_tell & 2) LOG("    draw: %s%s combine %06x %08x other %06x %08x; chip %x %x %x %x, z %x blend %x gens %u cull %u, texture %08x %ux%u, prim %02x%02x%02x%02x env %02x%02x%02x%02x fog %02x%02x%02x%02x, scissor %u %u %u %u\n", rect ? "rectangle" : "triangles", clear_depth ? " of depth" : "",
            combine[0], combine[1], other_h, other_l, r.chip[0], r.chip[1], r.chip[2], r.chip[3], r.z, r.blend, r.gens, r.gen >> 14 & 3, r.unit[0].addr, r.unit[0].w, r.unit[0].h, prim[0], prim[1], prim[2], prim[3], env[0], env[1], env[2], env[3], fog[0], fog[1], fog[2], fog[3], scissor[0] / 4, scissor[1] / 4, scissor[2] / 4, scissor[3] / 4);
    }
}
void Rdp::apply() {
    const Regs &r = regs, &t = told;
    const auto reg = [&](u32 k, u32 v) { const bool other = g.bp[k] != v; g.bp[k] = v; return other; };
    const auto flt = [](float f) { return std::bit_cast<u32>(f); };
    if (reg(0x00, r.gen)) g.fresh |= Gx::OF_KEY;
    reg(0x40, r.z), reg(0x41, r.blend), reg(0x42, 0), reg(0x43, r.pixel), reg(0x20, r.scissor[0]), reg(0x21, r.scissor[1]), reg(0x59, 0), reg(0x22, 0), reg(0xF3, 0x3F0000), reg(0xF1, 0);
    if (memcmp(g.chip, r.chip, sizeof g.chip)) memcpy(g.chip, r.chip, sizeof g.chip), g.fresh |= Gx::OF_KEY;
    if (r.gens != t.gens) {
        reg(0x28, (r.gens ? 1 << 6 : 0) | (r.gens > 1 ? (1 | 1 << 3 | 1 << 6) << 12 : 0));
        g.xf_reg[0x09] = 1, g.xf_reg[0x0E] = g.xf_reg[0x10] = 1, g.xf_reg[0x0F] = g.xf_reg[0x11] = 0, g.xf_reg[0x12] = 0, g.xf_reg[0x3F] = r.gens, g.xf_reg[0x40] = g.xf_reg[0x41] = 5 << 7, g.fresh |= Gx::OF_KEY;
    }
    for (u32 n = 0; n < r.gens; n++) if (!(r.unit[n] == t.unit[n])) {
        const Unit &u = r.unit[n];
        bool sized = reg(0x88 + n, (u.w - 1) | (u.h - 1) << 10 | PLAIN << 20);
        reg(0x80 + n, u.mode0), reg(0x84 + n, u.mode1), reg(0x94 + n, u.addr >> 5), sized |= reg(0x30 + 2 * n, u.w - 1), sized |= reg(0x31 + 2 * n, u.h - 1);
        if (sized) g.fresh |= Gx::OF_TEX;
        const float rows[2][4] = {{u.s[0], 0, 0, u.s[1]}, {0, u.t[0], 0, u.t[1]}};
        memcpy(g.xf + 4 * TEX_ROWS[n], rows, sizeof rows), g.dirty_xf = true, g.xf_new |= 1ull << TEX_ROWS[n] / 8 | 1ull << (TEX_ROWS[n] + 1) / 8;
    }
    if (memcmp(r.proj, t.proj, sizeof r.proj) || r.flat != t.flat) {
        for (u32 k = 0; k < 6; k++) g.xf_reg[0x20 + k] = flt(r.proj[k]);
        if (g.xf_reg[0x26] != r.flat) g.xf_reg[0x26] = r.flat, g.fresh |= Gx::OF_KEY;
        g.fresh |= Gx::OF_PROJ;
    }
    if (memcmp(r.view, t.view, sizeof r.view)) for (u32 k = 0; k < 6; k++) g.xf_reg[0x1A + k] = flt(r.view[k]), g.fresh |= Gx::OF_VIEW;
    if (memcmp(r.colors, t.colors, sizeof r.colors) || memcmp(r.others, t.others, sizeof r.others)) memcpy(g.tev_color, r.colors, sizeof r.colors), memcpy(g.tev_const, r.others, sizeof r.others), g.fresh |= Gx::OF_TEV;
    told = r;
}

// ---- triangles
u32 Rdp::place(const float (*r)[4]) {
    if (!(++place_count & 255)) place_count++;  // (0 is the one that changes nothing)
    memcpy(&places[12 * (place_count & 255)], r, 48);
    return place_count;
}
u16 Rdp::add(Vertex &v) {
    if (v.batch == batch) return v.index;
    u32 row = 0;
    while (row < rows && in_row[row] != v.place) row++;
    if (row == rows) {
        in_row[rows++] = v.place;
        float *const to = g.xf + 12 * row;
        static constexpr float as_it_is[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        const float *const is = v.place ? &places[12 * (v.place & 255)] : as_it_is;
        if (memcmp(to, is, 48)) memcpy(to, is, 48), g.dirty_xf = true, g.xf_new |= 1ull << 3 * row / 8 | 1ull << (3 * row + 2) / 8;
    }
    if (g.layout.mask != MASK) g.layout = layout_of(MASK), g.mode = 0, g.fresh |= Gx::OF_KEY;
    v.batch = batch, v.index = (g.vb.size() - g.vb_from) / SIZE;
    u8 *const p = g.vb.add(SIZE);
    const u8 which[12] = {(u8)(3 * row), (u8)TEX_ROWS[0], (u8)TEX_ROWS[1], 0};
    memcpy(p, v.at, 12), memcpy(p + 12, which, 12), memcpy(p + 24, v.color, 4), memcpy(p + 28, &v.s, 4), memcpy(p + 32, &v.t, 4);
    return v.index;
}
void Rdp::triangle(Vertex &a, Vertex &b, Vertex &c) {
    if (a.out & b.out & c.out || (look.cull == 3 && !rect)) return;
    if (stale && !rect) onto();
    if (back) put_back();
    settle();
    const u32 had = rows;
    u32 more = 0;
    for (const Vertex *const v : {&a, &b, &c}) if (v->batch != batch) {
        bool there = false;
        for (u32 k = 0; k < rows; k++) there |= in_row[k] == v->place;
        more += !there;
    }
    // (with pictures in between each thing goes by itself, to be found in the next one)
    if (rows + more > std::size(in_row) || (more && had && g.render->between) || g.vb.size() - g.vb_from > 65000 * SIZE) flush();
    u16 at[3];
    if (look.smooth || rect) at[0] = add(a), at[1] = add(b), at[2] = add(c);
    else {
        Vertex q[3] = {a, b, c};
        for (u32 k = 0; k < 3; k++) memcpy(q[k].color, a.color, look.shade ? 3 : 4), q[k].batch = 0, at[k] = add(q[k]);
    }
    memcpy(g.ib.add(3), at, 6), triangles++;
    images[now].dirty |= !clear_depth;
}
void Rdp::quad_out(const float (&x)[4], const float (&y)[4], float z, const float (&u)[4], const float (&v)[4], const u8 *rgba) {
    for (u32 k = 0; k < 4; k++) {
        quad[k] = {};
        quad[k].at[0] = x[k], quad[k].at[1] = y[k], quad[k].at[2] = z, quad[k].s = u[k], quad[k].t = v[k], memcpy(quad[k].color, rgba, 4);
    }
    stale = true;
    triangle(quad[0], quad[1], quad[2]), triangle(quad[0], quad[2], quad[3]);
}
bool Rdp::full_cover(float x0, float y0, float x1, float y1) const {
    const Image &i = images[now];
    x0 = std::max(x0, scissor[0] / 4.0f), y0 = std::max(y0, scissor[1] / 4.0f), x1 = std::min(x1, scissor[2] / 4.0f), y1 = std::min(y1, scissor[3] / 4.0f);
    return x1 - x0 >= i.width * 0.9f && y1 - y0 >= i.lines * 0.8f;
}
void Rdp::rectangle(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1, bool turned, u32 tile, bool textured) {
    if (x1 <= x0 || y1 <= y0) return;
    stale = true;
    if (!clear_depth || now < 0) onto();
    if (back && !clear_depth) {
        if (cycle() == FILL && full_cover(x0, y0, x1, y1)) back = false;
        else put_back();
    }
    const bool keep = back;
    back = false;
    const Image &i = images[now];
    rect = true, rect_tile = tile, stale = true;
    const float x[4] = {x0 * i.kx, x1 * i.kx, x1 * i.kx, x0 * i.kx}, y[4] = {y0 * i.ky, y0 * i.ky, y1 * i.ky, y1 * i.ky};
    const float u[4] = {s0, turned ? s0 : s1, s1, turned ? s1 : s0}, v[4] = {t0, turned ? t1 : t0, t1, turned ? t0 : t1};
    static constexpr u8 none[4]{};
    (void)textured;
    quad_out(x, y, clear_depth ? depth_of(fill >> 16) : prim_depth, u, v, none);
    rect = false, stale = true, back = keep;
}
void Rdp::fill_rectangle(const u32 *w) {
    float x1 = (w[0] >> 12 & 0xFFF) / 4.0f, y1 = (w[0] & 0xFFF) / 4.0f, x0 = (w[1] >> 12 & 0xFFF) / 4.0f, y0 = (w[1] & 0xFFF) / 4.0f;
    const u32 cyc = cycle();
    if (cyc >= COPY) x0 = std::floor(x0), y0 = std::floor(y0), x1 = std::floor(x1) + 1, y1 = std::floor(y1) + 1;
    // (what darkens the whole picture is often a point short: the last one is right of where a television's ends)
    else if (now >= 0) { const Image &i = images[now]; if (!x0 && x1 == i.width - 1) x1 = i.width; if (!y0 && y1 == i.lines - 1) y1 = i.lines; }
    clear_depth = color.addr == depth_image && cyc == FILL;
    if (clear_depth && now >= 0) if (const Image &i = images[now]; i.width != color.width) { clear_depth = false; return; }  // (that of something else)
    rectangle(x0, y0, x1, y1, 0, 0, 0, 0, false, 0, false), clear_depth = false;
}
void Rdp::texture_rectangle(const u32 *w, bool turned) {
    float x1 = (w[0] >> 12 & 0xFFF) / 4.0f, y1 = (w[0] & 0xFFF) / 4.0f, x0 = (w[1] >> 12 & 0xFFF) / 4.0f, y0 = (w[1] & 0xFFF) / 4.0f;
    const u32 cyc = cycle();
    float s0 = (s16)(w[2] >> 16) / 32.0f, t0 = (s16)w[2] / 32.0f, ds = (s16)(w[3] >> 16) / 1024.0f, dt = (s16)w[3] / 1024.0f;
    if (cyc >= COPY) x0 = std::floor(x0), y0 = std::floor(y0), x1 = std::floor(x1) + 1, y1 = std::floor(y1) + 1, ds /= cyc == COPY ? 4 : 1;
    // (the chip looks at each of its points where it begins, and not at its middle as others do)
    if (cyc < COPY && other_h >> 12 & 3) s0 -= ds / 2, t0 -= dt / 2;
    const float across = turned ? y1 - y0 : x1 - x0, down = turned ? x1 - x0 : y1 - y0;
    rectangle(x0, y0, x1, y1, s0, t0, s0 + ds * across, t0 + dt * down, turned, w[1] >> 24 & 7, true);
}
// One of the chip's own triangles: three edges and how each thing changes along them. Programs that draw by themselves give them so, and the sky of some
void Rdp::raw_triangle(const u32 *w) {
    const u32 op = w[0] >> 24 & 63, tile = w[0] >> 16 & 7;
    const auto s14 = [](u32 v) { return (s32)(v << 18) >> 18; };
    const auto fixed = [](u32 v) { return (s32)v / 65536.0f; };
    const float yl = s14(w[0]) / 4.0f, ym = s14(w[1] >> 16) / 4.0f, yh = s14(w[1]) / 4.0f, xl = fixed(w[2]), dxl = fixed(w[3]), xh = fixed(w[4]), dxh = fixed(w[5]), xm = fixed(w[6]), dxm = fixed(w[7]);
    const float top = std::floor(yh);
    w += 8;
    struct Plane { float at = 0, x = 0, y = 0, e = 0; } p[8]{};  // red, green, blue, alpha, s, t, w, z
    const auto read = [&](u32 first, u32 n) {  // (each is its whole part and, two lines below, what's after the point)
        for (u32 k = 0; k < n; k++) {
            const auto get = [&](u32 row) { const u32 sh = k & 1 ? 0 : 16; return (s32)((w[row * 2 + k / 2] >> sh & 0xFFFF) << 16 | (w[(row + 2) * 2 + k / 2] >> sh & 0xFFFF)) / 65536.0f; };
            p[first + k] = {get(0), get(1), get(5), get(4)};
        }
        w += 16;
    };
    if (op & 4) read(0, 4);
    if (op & 2) read(4, 3);
    if (op & 1) p[7] = {fixed(w[0]), fixed(w[1]), fixed(w[3]), fixed(w[2])};
    const auto edge = [&](float y) { return xh + dxh * (y - top); };
    const float ys[4] = {yh, ym, yl, ym}, xs[4] = {edge(yh), xl, edge(yl), edge(ym)}, first = xm + dxm * (yh - top);
    const float corners[5][2] = {{xs[0], ys[0]}, {first, yh}, {ym > yh ? xm + dxm * (ym - top) : xl, ym}, {xl + dxl * (yl - ym), yl}, {xs[2], yl}};
    if (color.addr == 0) return;
    stale = true, onto();
    const Image &i = images[now];
    const Look keep = look;
    const bool persp = other_h >> 19 & 1 && op & 2;
    Vertex v[5];
    float deep = 0;
    for (u32 k = 0; k < 5; k++) {
        const float x = corners[k][0], y = corners[k][1], from = edge(y);
        const auto at = [&](u32 q) { return p[q].at + p[q].e * (y - top) + p[q].x * (x - from); };
        const float far = persp ? 32768.0f / std::max(at(6), 1.0f) : 1;
        v[k].at[0] = (2 * x / i.width - 1) * far, v[k].at[1] = (1 - 2 * y / i.lines) * far, v[k].at[2] = -far;
        v[k].s = at(4) / 32 * (persp ? far : 1), v[k].t = at(5) / 32 * (persp ? far : 1), deep += at(7) / 32768 / 5;
        for (u32 c = 0; c < 4; c++) v[k].color[c] = op & 4 ? (u8)std::clamp(at(c), 0.0f, 255.0f) : 255;
    }
    deep = std::clamp(deep, 0.0f, 1.0f);
    look.proj[0] = look.proj[2] = 1, look.proj[1] = look.proj[3] = look.proj[5] = 0, look.proj[4] = 1 - deep, look.flat = false;
    look.scale[0] = i.width / 2.0f, look.scale[1] = -(i.lines / 2.0f), look.scale[2] = 0.5f, look.middle[0] = i.width / 2.0f, look.middle[1] = i.lines / 2.0f, look.middle[2] = 0.5f;
    look.cull = 0, look.depth = op & 1, look.smooth = true, look.tile = tile, look.levels = 0, look.clamps = true;
    for (u32 k = 1; k + 1 < 5; k++) triangle(v[0], v[k], v[k + 1]);
    look = keep, stale = true;
}
void Rdp::sprite(const float (&x)[4], const float (&y)[4], const float (&u)[4], const float (&v)[4], u32 tile) {
    stale = true, onto();
    if (back) put_back();
    const Image &i = images[now];
    rect = true, rect_tile = tile, stale = true;
    float xs[4], ys[4];
    for (u32 k = 0; k < 4; k++) xs[k] = x[k] * i.kx, ys[k] = y[k] * i.ky;
    static constexpr u8 none[4]{};
    quad_out(xs, ys, prim_depth, u, v, none);
    rect = false, stale = true;
}
void Rdp::background(u32 from, u32 w, u32 h, u32 format, u32 size, u32 palette, float x, float y, float wide, float tall, float s0, float t0, float ds, float dt, bool turned) {
    const u32 line = (w << size) / 2;
    if (from + line * h > RAM || w > 1024 || h > 1024) return;
    Unit u;
    const bool smooth = other_h >> 12 & 3 && cycle() < COPY;
    came_from(511, 1, from, line);
    if (const Source src = sources[511]; src.image < images.size()) {  // (a picture that was drawn)
        Image &i = images[src.image];
        if ((int)src.image == now && i.dirty) leave(false);
        u.addr = name(src.image, !i.whole || i.aside), u.w = std::min(EFB_W, (u32)(i.width * i.kx)), u.h = std::min(EFB_H, (u32)(i.lines * i.ky)), u.mode0 = smooth ? 0x90 : 0;
        u.s[0] = i.kx / u.w, u.s[1] = src.x * i.kx / u.w, u.t[0] = i.ky / u.h, u.t[1] = src.y * i.ky / u.h;
    } else {
        u64 hash = hash_of(m.ram + from, line * h, mix((u64)w << 32 | h, format << 4 | size));
        if (size < 2) hash = mix(size ? hash_of(tmem + 0x800, 0x800, hash) : hash_of(tmem + 0x800 + 128 * palette, 128, hash), other_h >> 14 & 3);
        hash |= 1;
        auto it = slots.find(hash);
        if (it == slots.end()) {
            u32 to[1024];
            for (u32 k = 0; k < 1024; k++) to[k] = k;
            px.resize(w * h);
            decode({m.ram, from, RAM - 1, line, (u8)format, (u8)size, (u8)palette, false}, to, w, to, h, px.data());
            slot(hash, w, h, 1, px.data()), it = slots.find(hash);
        }
        u.addr = it->second.addr, u.w = w, u.h = h, u.mode0 = 1 | 1 << 2 | (smooth ? 0x90 : 0), u.s[0] = 1.0f / w, u.t[0] = 1.0f / h;
    }
    const float s1 = s0 + wide * ds, t1 = t0 + tall * dt;
    const float xs[4] = {x, x + wide, x + wide, x}, ys[4] = {y, y, y + tall, y + tall}, ss[4] = {turned ? s1 : s0, turned ? s0 : s1, turned ? s0 : s1, turned ? s1 : s0}, ts[4] = {t0, t0, t1, t1};
    given = &u, sprite(xs, ys, ss, ts, 0), flush(), given = nullptr, told.unit[0] = {}, stale = true;
}

}  // namespace n64
