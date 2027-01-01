#include "gx.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "../hw/system.h"
#include "feeder.h"
#include "render.h"

Gx::Gx(System &s) : sys(s), share([](void *g, const Vertices &v) { ((Gx *)g)->read_vertices(v); }, this) { bp[0xFE] = 0xFFFFFF; }
Gx::~Gx() { share.helper(false), keep(nullptr); }
void Gx::keep(u8 *p) {  // the commands themselves have vertices: they're freed when those were read
    if (p) kept.push_back(p);
    if (share.busy()) return;
    for (u8 *k : kept) free(k);
    kept.clear();
}

Layout layout_of(u32 mask) {
    static const u8 bytes[14] = {12, 12, 12, 24, 4, 4, 8, 8, 8, 8, 8, 8, 8, 8};
    Layout l;
    l.mask = mask;
    for (u32 k = 0; k < 14; k++) if (mask >> k & 1) l.at[k] = l.size, l.size += bytes[k];
    return l;
}

// ---- the command stream
static constexpr size_t STATE_FROM = offsetof(Gx, bp), STATE_SIZE = offsetof(Gx, dirty_xf) - STATE_FROM;
void Gx::record(const char *path) {
    recording = fopen(path, "wb");
    if (!recording) return;
    fwrite((u8 *)this + STATE_FROM, 1, STATE_SIZE, recording), fwrite(sys.mem, 1, 0x01800000, recording);
    if (sys.wii) fwrite(sys.mem + 0x10000000, 1, 0x04000000, recording);
    recorded.assign(sys.mem, sys.mem + 0x01800000);
    if (sys.wii) recorded.insert(recorded.end(), sys.mem + 0x10000000, sys.mem + 0x14000000);
}
void Gx::record_changes() {
    constexpr u32 PAGE = 4096;
    for (u32 at = 0; at < recorded.size(); at += PAGE) {
        const u32 from = at < 0x01800000 ? at : at - 0x01800000 + 0x10000000, n = PAGE;
        if (!memcmp(&recorded[at], sys.mem + from, PAGE)) continue;
        memcpy(&recorded[at], sys.mem + from, PAGE);
        fputc(NOW_THERE, recording), fwrite(&from, 4, 1, recording), fwrite(&n, 4, 1, recording), fwrite(&recorded[at], 1, PAGE, recording);
    }
}
bool Gx::play(const char *path) {
    std::vector<u8> all;
    if (FILE *f = fopen(path, "rb")) {
        fseek(f, 0, SEEK_END), all.resize(ftell(f)), rewind(f);
        if (fread(all.data(), 1, all.size(), f) != all.size()) all.clear();
        fclose(f);
    }
    return play(all);
}
bool Gx::play(const std::vector<u8> &all) {
    const u8 *p = all.data(), *const end = p + all.size();
    if (all.size() < STATE_SIZE + 0x01800000 + (sys.wii ? 0x04000000 : 0)) return false;
    const auto take = [&](void *to, u32 n) { memcpy(to, p, n), p += n; };
    take((u8 *)this + STATE_FROM, STATE_SIZE), take(sys.mem, 0x01800000);
    if (sys.wii) take(sys.mem + 0x10000000, 0x04000000);
    dirty_xf = true, fresh = OF_ALL, xf_new = ~0ull, texture_time++;
    for (const Plan *&p : plans) p = nullptr;
    bases_known = false, playing = true, carry.clear();
    for (; p < end; p += std::min<size_t>(end - p, 1 << 16)) feed(p, std::min<size_t>(end - p, 1 << 16));
    flush(), playing = false;
    return true;
}

void Gx::feed(const u8 *p, u32 n) {
    piece++;
    u8 *b = (u8 *)malloc(n);
    memcpy(b, p, n), feed_own(b, n);
}
u64 Gx::handed() const { return sys.feeder && sys.feeder->reader.background ? sys.feeder->reader.so_far() : piece; }
void Gx::feed_own(u8 *p, u32 n) {
    if (recording) record_changes();
    if (!carry.empty()) {  // the rest of a command comes first
        const u32 before = carry.size();
        u8 *b = (u8 *)malloc(before + n);
        memcpy(b, carry.data(), before), memcpy(b + before, p, n), free(p);
        p = b, n += before;
    }
    const u32 told = tellings, done = parse(p, n, 0);
    if (recording) fwrite(p, 1, done, recording);
    carry.assign(p + done, p + n);
    if (tellings != told) share.all();  // (the program may change what they're read from when it's told)
    keep(p);
}

u32 Gx::parse(const u8 *start, u32 size, u32 depth) {  // how many bytes were whole commands
    const u8 *p = start, *end = start + size;
    while (p < end) {
        const u32 left = end - p, c = *p;
        if (c >= 0x80) {
            if (left < 3) break;
            const u32 count = be16(p + 1), each = (plans[c & 7] ? *plans[c & 7] : plan(c & 7)).size;
            if ((u64)left < 3 + (u64)count * each) break;
            __builtin_prefetch(p + 3 + count * each), __builtin_prefetch(p + 67 + count * each);  // (the next command: nothing has read there yet)
            if (count) primitive(c, p + 3, count);
            p += 3 + count * each;
            continue;
        }
        switch (c >> 3) {
            case 0:
                if (playing && c == NOW_THERE) {
                    u32 at[2];
                    if (left < 9 || (memcpy(at, p + 1, 8), left < 9 + at[1])) return p - start;
                    if (sys.is_ram(at[0], at[1])) share.all(), memcpy(sys.mem + at[0], p + 9, at[1]);
                    p += 9 + at[1];
                    break;
                }
                do p++; while (p < end && !*p);  // (they fill a list to its end)
                break;
            case 1:  // 0x08
                if (left < 6) return p - start;
                load_cp(p[1], be32(p + 2)), p += 6;
                break;
            case 2: {  // 0x10
                if (left < 5) return p - start;
                const u32 n = be16(p + 1) + 1;
                if (left < 5 + 4 * n) return p - start;
                load_xf(be16(p + 3), n, p + 5), p += 5 + 4 * n;
                break;
            }
            case 4: case 5: case 6: case 7: {  // 0x20 to 0x38: from one of the arrays
                if (left < 5) return p - start;
                const u32 a = 12 + (c >> 3) - 4, v = be16(p + 3), n = (v >> 12) + 1;
                const u32 from = array_base[a] + be16(p + 1) * array_stride[a];
                if (sys.is_ram(from, 4 * n)) load_xf(v & 0xFFF, n, sys.ram(from));
                p += 5;
                break;
            }
            case 8: {  // 0x40: a list
                if (left < 9) return p - start;
                const u32 from = sys.bus(be32(p + 1)), n = be32(p + 5);
                if (depth < 2 && sys.is_ram(from, n)) parse(sys.ram(from), n, depth + 1);
                p += 9;
                break;
            }
            case 9: p++; break;  // 0x48: the vertex cache forgets
            case 12:  // 0x61
                if (left < 5) return p - start;
                load_bp(be32(p + 1)), p += 5;
                break;
            default: {
                static u32 told = 0;
                if (told++ < 10) LOG("[gx] no such command: %02x, %zu bytes in, depth %u\n", c, (size_t)(p - start), depth);
                if (told == 1) {
                    LOG("[gx] around it:");
                    for (const u8 *q = p - std::min<size_t>(p - start, 48); q < std::min(p + 32, end); q++) LOG(q == p ? " >%02x" : " %02x", *q);
                    LOG("\n");
                }
                p++;
            }
        }
    }
    return p - start;
}

void Gx::load_cp(u32 r, u32 v) {
    const u32 k = r & 15;
    auto set = [&](u32 &x) { if (x != v) { x = v; for (const Plan *&p : plans) p = nullptr; } };
    switch (r >> 4) {
        case 3: if (mtx_a != v) flush(), mtx_a = v; break;
        case 4: if (mtx_b != v) flush(), mtx_b = v; break;
        case 5: if ((vcd_lo ^ v) & 0x1FF) flush(), fresh |= OF_KEY;  // (whose matrices are its own: divisors)
            set(vcd_lo); break;
        case 6: set(vcd_hi); break;
        case 7: case 8: case 9: if (u32 &x = vat[(r >> 4) - 7][k & 7]; x != v) x = v, plans[k & 7] = nullptr; break;
        case 10: if (array_base[k] != sys.bus(v)) array_base[k] = sys.bus(v), bases_known = false; break;
        case 11: v &= 255, set(array_stride[k]); break;
    }
}

// What comes of each register. (Those with nothing here are read where they're used: the scissor, the depth's, the textures' places, the copies')
static constexpr auto k_of_bp = [] {
    std::array<u16, 256> of{};
    const auto are = [&](u32 from, u32 to, u32 what) { for (u32 r = from; r <= to; r++) of[r] |= what; };
    are(0x00, 0x00, Gx::OF_KEY), are(0x06, 0x0E, Gx::OF_IND), are(0x10, 0x1F, Gx::OF_KEY), are(0x25, 0x2F, Gx::OF_KEY), are(0x30, 0x3F, Gx::OF_TEX), are(0x40, 0x43, Gx::OF_KEY), are(0x42, 0x42, Gx::OF_ALPHA);
    are(0x88, 0x8B, Gx::OF_TEX), are(0xA8, 0xAB, Gx::OF_TEX), are(0xC0, 0xDF, Gx::OF_KEY), are(0xE0, 0xE7, Gx::OF_TEV), are(0xEE, 0xF2, Gx::OF_FOG), are(0xF1, 0xF1, Gx::OF_KEY);
    are(0xF3, 0xF3, Gx::OF_KEY | Gx::OF_ALPHA), are(0xF4, 0xF4, Gx::OF_ALPHA), are(0xF5, 0xFD, Gx::OF_KEY);
    return of;
}();
static constexpr auto k_of_xf = [] {
    std::array<u16, 0x60> of{};
    const auto are = [&](u32 from, u32 to, u32 what) { for (u32 r = from; r <= to; r++) of[r] |= what; };
    are(0x09, 0x09, Gx::OF_KEY), are(0x0A, 0x0D, Gx::OF_LIGHT), are(0x0E, 0x12, Gx::OF_KEY), are(0x18, 0x19, Gx::OF_INDEX), are(0x1A, 0x1F, Gx::OF_VIEW), are(0x20, 0x26, Gx::OF_PROJ), are(0x26, 0x26, Gx::OF_KEY);
    are(0x3F, 0x57, Gx::OF_KEY);
    return of;
}();

void Gx::load_xf(u32 r, u32 n, const u8 *p) {
    if (n <= 16 && r + n <= 0x5F4) {  // (matrices: nearly all there is, a few words at a time and hundreds of times a picture)
        typedef u8 B16 __attribute__((vector_size(16)));
        typedef u32 U4 __attribute__((vector_size(16)));
        constexpr B16 turned = {3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12};
        U4 v[4], other = {};
        u32 k = 0, rest = 0;
        for (; k + 4 <= n; k += 4) {
            B16 b; U4 was;
            memcpy(&b, p + 4 * k, 16), memcpy(&was, xf + r + k, 16);
            v[k / 4] = (U4)__builtin_shuffle(b, turned), other |= v[k / 4] ^ was;
        }
        for (; k < n; k++) v[k / 4][k % 4] = be32(p + 4 * k), rest |= v[k / 4][k % 4] ^ std::bit_cast<u32>(xf[r + k]);
        if (!(other[0] | other[1] | other[2] | other[3] | rest)) return;
        flush(), memcpy(xf + r, v, 4 * n), dirty_xf = true, xf_new |= 1ull << (r >> 5) | 1ull << ((r + n - 1) >> 5);
        return;
    }
    for (u32 k = 0; k < n; k++, r++, p += 4) {
        const u32 v = be32(p);
        if (r >= 0x680 && r < 0x1000) continue;  // (nothing's there)
        if (r < 0x680) {
            const float f = std::bit_cast<float>(v);
            if (r >= 0x600 && (r & 15) == 3) {
                u32 &c = light_color[(r - 0x600) >> 4 & 7];
                if (c != v) flush(), c = v, dirty_xf = true, xf_new |= 1ull << (r >> 5);
            } else if (std::bit_cast<u32>(xf[r]) != v) flush(), xf[r] = f, dirty_xf = true, xf_new |= 1ull << (r >> 5), fresh |= r >= 0x5F4 && r < 0x600 ? OF_KEY : 0;  // (shader_key looks at that one)
        } else if (r >= 0x1000 && r < 0x1060) {
            u32 &x = xf_reg[r - 0x1000];
            if (x != v) flush(), x = v, fresh |= k_of_xf[r - 0x1000];
        }
    }
}

void Gx::load_bp(u32 w) {
    const u32 r = w >> 24;
    u32 v = w & 0xFFFFFF;
    if (r == 0xFE) { bp_mask = v; return; }
    v = (bp[r] & ~bp_mask) | (v & bp_mask);
    bp_mask = 0xFFFFFF;
    const bool same = bp[r] == v;
    if (r >= 0xE0 && r < 0xE8) {  // the combiner's colors: two registers each, two sets behind one address
        const u32 k = (r - 0xE0) >> 1;
        auto s11 = [](u32 x) { return (s16)((s32)(x << 21) >> 21); };
        bp[r] = v;
        s16 *c = v >> 23 & 1 ? tev_const[k] : tev_color[k];
        const s16 lo = v >> 23 & 1 ? (s16)(v & 0xFF) : s11(v), hi = v >> 23 & 1 ? (s16)(v >> 12 & 0xFF) : s11(v >> 12);
        s16 &low = c[r & 1 ? 2 : 0], &high = c[r & 1 ? 1 : 3];
        if (low != lo || high != hi) flush(), low = lo, high = hi, fresh |= OF_TEV;
        return;
    }
    switch (r) {
        case 0x45:
            flush(), bp[r] = v;
            tellings += v >> 1 & 1;
            if (render && v & 2) render->all_drawn(*this);
            return;  // (who asked is told by the Feeder, when all until here was read)
        case 0x47: case 0x48:
            flush(), tellings++;
            if (render) render->all_drawn(*this);
            return;
        case 0x52:
            flush(), bp[r] = v;
            if (render) { const u64 t0 = ticks_now(); render->copy(*this), g_spent.drawing += ticks_now() - t0, g_spent.copies++, g_spent.pictures += bp[0x52] >> 14 & 1; }
            return;
        case 0x65: {
            const u32 from = sys.bus(bp[0x64] << 5), to = (v & 0x3FF) << 9, n = (v >> 10 & 0x7FF) << 5;
            if (to + n > sizeof tmem / 2 || !sys.is_ram(from, n) || !memcmp(tmem + 0x80000 + to, sys.ram(from), n)) return;  // (the same again, as a rule)
            flush(), memcpy(tmem + 0x80000 + to, sys.ram(from), n), texture_time++, palettes++;
            return;
        }
        case 0x66: texture_time++, said_in = piece; return;
        case 0x55: case 0x56:
            flush(), bp[r] = v;
            box.side[r == 0x55 ? 0 : 2] = v & 0x3FF, box.side[r == 0x55 ? 1 : 3] = v >> 10 & 0x3FF;
            if (r == 0x55) box.left = ++box.unasked <= 8 ? 4096 : 0;
            return;
    }
    if (same) return;
    flush();
    fresh |= r == 0x40 && !((bp[r] ^ v) & 0x11) ? 0 : k_of_bp[r];  // (of the depth's, the program is told only whether it's tested and written)
    bp[r] = v;
}

// ---- vertices
namespace {
constexpr u8 k_comp[8] = {1, 1, 2, 2, 4, 4, 4, 4}, k_color[8] = {2, 3, 4, 2, 3, 4, 4, 4};
struct TexFmt { u32 count, fmt, shift; };
TexFmt tex_fmt(const u32 (&vat)[3][8], u32 f, u32 t) {
    const u32 a = vat[0][f], b = vat[1][f], c = vat[2][f];
    switch (t) {
        case 0: return {a >> 21 & 1, a >> 22 & 7, a >> 25 & 31};
        case 1: return {b & 1, b >> 1 & 7, b >> 4 & 31};
        case 2: return {b >> 9 & 1, b >> 10 & 7, b >> 13 & 31};
        case 3: return {b >> 18 & 1, b >> 19 & 7, b >> 22 & 31};
        case 4: return {b >> 27 & 1, b >> 28 & 7, c & 31};
        case 5: return {c >> 5 & 1, c >> 6 & 7, c >> 9 & 31};
        case 6: return {c >> 14 & 1, c >> 15 & 7, c >> 18 & 31};
        default: return {c >> 23 & 1, c >> 24 & 7, c >> 27 & 31};
    }
}
inline u32 color(const u8 *p, u32 fmt) {  // to RGBA bytes, R lowest
    auto x = [](u32 v, u32 bits) { return bits == 4 ? v * 17 : bits == 5 ? v << 3 | v >> 2 : v << 2 | v >> 4; };
    switch (fmt) {
        case 0: { const u32 v = be16(p); return x(v >> 11, 5) | x(v >> 5 & 63, 6) << 8 | x(v & 31, 5) << 16 | 0xFF000000; }
        case 1: case 2: return p[0] | p[1] << 8 | p[2] << 16 | 0xFF000000;
        case 3: { const u32 v = be16(p); return x(v >> 12, 4) | x(v >> 8 & 15, 4) << 8 | x(v >> 4 & 15, 4) << 16 | x(v & 15, 4) << 24; }
        case 4: { const u32 v = p[0] << 16 | p[1] << 8 | p[2]; return x(v >> 18, 6) | x(v >> 12 & 63, 6) << 8 | x(v >> 6 & 63, 6) << 16 | x(v & 63, 6) << 24; }
        default: return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;
    }
}

// One part of `count` vertices, each a function of its own for the format, how many numbers, and where they are: the innermost loop
typedef float F4 __attribute__((vector_size(16)));
template <u32 FMT> inline F4 four(const u8 *p) {  // (reads up to 16 bytes, whatever is used of them)
    if constexpr (FMT < 2) {
        typedef u8 B8 __attribute__((vector_size(8)));
        typedef s16 H4 __attribute__((vector_size(8)));
        B8 b;
        memcpy(&b, p, 8);
        const B8 none{};
        H4 h = (H4)__builtin_shuffle(b, none, (B8){0, 8, 1, 8, 2, 8, 3, 8});
        if (FMT == 1) h = (H4)((H4)(h << 8) >> 8);
        return __builtin_convertvector(h, F4);
    } else if constexpr (FMT < 4) {
        typedef u8 B8 __attribute__((vector_size(8)));
        typedef u16 U4 __attribute__((vector_size(8)));
        typedef s16 H4 __attribute__((vector_size(8)));
        B8 b;
        memcpy(&b, p, 8);
        b = __builtin_shuffle(b, (B8){1, 0, 3, 2, 5, 4, 7, 6});
        if constexpr (FMT == 2) return __builtin_convertvector((U4)b, F4);
        else return __builtin_convertvector((H4)b, F4);
    } else {
        typedef u8 B16 __attribute__((vector_size(16)));
        B16 b;
        memcpy(&b, p, 16);
        return (F4)__builtin_shuffle(b, (B16){3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12});
    }
}
template <u32 KIND, class One> inline void each_vertex(const Column &c, const u8 *in, u32 in_step, const u8 *array, u8 *out, u32 out_step, u32 count, One one) {
    for (in += c.from, out += c.to; count; count--, in += in_step, out += out_step) {
        if constexpr (KIND == 1) one(in, out);
        else one(array + (KIND == 2 ? *in : be16(in)) * c.stride, out);
    }
}
template <u32 FMT, u32 N, u32 KIND> void numbers(const Column &c, const u8 *in, u32 in_step, const u8 *array, u8 *out, u32 out_step, u32 count) {
    const float s = c.scale;
    const F4 scale = {s, s, s, s};
    each_vertex<KIND>(c, in, in_step, array, out, out_step, count, [&](const u8 *from, u8 *to) {
        F4 v = four<FMT>(from);
        if constexpr (FMT < 4) v *= scale;
        if constexpr (N == 1) v[1] = 0;            // a texture coordinate of one number
        if constexpr (N == 4) v[2] = 0;            // a place of two
        memcpy(to, &v, N < 3 ? 8 : 12);
    });
}
template <u32 FMT, u32 KIND> void colors(const Column &c, const u8 *in, u32 in_step, const u8 *array, u8 *out, u32 out_step, u32 count) {
    each_vertex<KIND>(c, in, in_step, array, out, out_step, count, [](const u8 *from, u8 *to) { const u32 v = color(from, FMT); memcpy(to, &v, 4); });
}
template <u32 FMT, u32 N> constexpr ColumnReader k_kinds[3] = {numbers<FMT, N, 1>, numbers<FMT, N, 2>, numbers<FMT, N, 3>};
template <u32 N> ColumnReader numbers_reader(u32 fmt, u32 kind) {
    switch (fmt) {
        case 0: return k_kinds<0, N>[kind - 1];
        case 1: return k_kinds<1, N>[kind - 1];
        case 2: return k_kinds<2, N>[kind - 1];
        case 3: return k_kinds<3, N>[kind - 1];
        default: return k_kinds<4, N>[kind - 1];
    }
}
template <u32 FMT> constexpr ColumnReader k_colors[3] = {colors<FMT, 1>, colors<FMT, 2>, colors<FMT, 3>};
ColumnReader colors_reader(u32 fmt, u32 kind) {
    switch (fmt) {
        case 0: return k_colors<0>[kind - 1];
        case 1: case 2: return k_colors<1>[kind - 1];
        case 3: return k_colors<3>[kind - 1];
        case 4: return k_colors<4>[kind - 1];
        default: return k_colors<5>[kind - 1];
    }
}
}  // namespace

const Plan &Gx::plan(u32 f) {
    if (plans[f]) return *plans[f];
    if (plans_made == PLANS) {  // (all are used: when nobody reads by them they can be made again)
        share.all(), plans_made = 0;
        for (const Plan *&p : plans) p = nullptr;
    }
    Plan &r = plan_store[plans_made++];
    plans[f] = &r;
    const u32 a = vat[0][f];
    r.n = 0, r.mask = V_POS;
    if (vcd_lo & 0x1FF) r.mask |= V_MTX;
    if (vcd_lo >> 11 & 3) r.mask |= V_NRM | (a >> 9 & 1 ? V_NBT : 0);
    if (vcd_lo >> 13 & 3) r.mask |= V_COL0;
    if (vcd_lo >> 15 & 3) r.mask |= V_COL1;
    for (u32 t = 0; t < 8; t++) if (vcd_hi >> 2 * t & 3) r.mask |= V_TEX0 << t;
    const Layout l = layout_of(r.mask);
    r.out = l.size, r.mtx_at = l.at[1], r.mtx = vcd_lo & 0x1FF;
    const bool dequant = a >> 30 & 1;
    auto scale_of = [&](u32 fmt, u32 shift) { return fmt >= 4 || (fmt < 2 && !dequant) ? 1.0f : 1.0f / (float)(1u << shift); };
    u32 at = std::popcount(vcd_lo & 0x1FF);
    auto column = [&](ColumnReader read, u32 kind, u32 array, u32 inside, u32 bytes, u32 to, float scale) {
        r.columns[r.n++] = {read, at, to, kind, array, inside, bytes, array_stride[array], scale};
    };
    auto next = [&](u32 kind, u32 direct) { at += kind == 1 ? direct : kind - 1; };
    if (const u32 k = vcd_lo >> 9 & 3) {
        const u32 fmt = a >> 1 & 7, n = a & 1 ? 3 : 2, bytes = n * k_comp[fmt];
        column(n == 3 ? numbers_reader<3>(fmt, k) : numbers_reader<4>(fmt, k), k, 0, 0, bytes, 0, scale_of(fmt, a >> 4 & 31)), next(k, bytes);
    }
    if (const u32 k = vcd_lo >> 11 & 3) {
        const u32 fmt = a >> 10 & 7, n = a >> 9 & 1 ? 3 : 1, each = 3 * k_comp[fmt];
        const bool split = n == 3 && a >> 31;  // (an index for each of the three)
        const float scale = fmt == 1 ? 1 / 64.0f : fmt == 3 ? 1 / 16384.0f : fmt == 0 ? 1 / 128.0f : fmt == 2 ? 1 / 32768.0f : 1.0f;
        for (u32 j = 0; j < n; j++) {
            column(numbers_reader<3>(fmt, k), k, 1, j * each, each, l.at[2] + 12 * j, scale);
            if (k == 1 || split || j == n - 1) next(k, each);
        }
    }
    for (u32 c = 0; c < 2; c++) if (const u32 k = vcd_lo >> (13 + 2 * c) & 3) {
        const u32 fmt = a >> (14 + 4 * c) & 7;
        column(colors_reader(fmt, k), k, 2 + c, 0, 4, l.at[4 + c], 1), next(k, k_color[fmt]);
    }
    for (u32 t = 0; t < 8; t++) if (const u32 k = vcd_hi >> 2 * t & 3) {
        const TexFmt x = tex_fmt(vat, f, t);
        const u32 bytes = (x.count + 1) * k_comp[x.fmt];
        column(x.count ? numbers_reader<2>(x.fmt, k) : numbers_reader<1>(x.fmt, k), k, 4 + t, 0, bytes, l.at[6 + t], scale_of(x.fmt, x.shift)), next(k, bytes);
    }
    r.size = at;
    return r;
}

// Room in the vertices' or the indexes' place. It may move to be larger: not while others write there
template <class T> T *Gx::room(Pile<T> &to, size_t n) {
    if (to.n + n + 16 > to.room) share.all();
    return to.add(n);
}

void Gx::primitive(u32 cmd, const u8 *p, u32 count) {
    const Plan &r = plan(cmd & 7);
    const u32 kind = cmd >> 3 & 7, want = kind < 5 ? 0 : kind < 7 ? 1 : 2;
    vertices += count, g_spent.vertices += count;
    if (!render && !box.left) return;
    if (layout.mask != r.mask || mode != want || waiting + count > 65535 || ib.size() - ib_from > 200000) {
        flush();
        if (layout.mask != r.mask) layout = layout_of(r.mask), fresh |= OF_KEY;
        mode = want;
    }
    if (!bases_known) {
        if (bases_made == BASES) share.all(), bases_made = 0;
        memcpy(bases[bases_made++], array_base, sizeof array_base), bases_known = true;
    }
    const u32 n = count, triangles = n < 3 ? 0 : kind < 2 ? n / 4 * 2 + (n % 4 == 3) : kind == 2 ? n / 3 : n - 2;
    const u32 indexes = kind < 5 ? 3 * triangles : kind == 5 ? n / 2 * 2 : kind == 6 ? 2 * (n - 1) : n;
    u8 *const out = room(vb, count * layout.size);
    share.add({&r, bases[bases_made - 1], p, out, room(ib, indexes), count, waiting, kind, mtx_a, mtx_b});
    waiting += count;
}

void Gx::read_vertices(const Vertices &w) {
    const Plan &r = *w.plan;
    const u32 count = w.count, first = w.first, size = r.out, kind = w.kind, mtx_a = w.mtx_a, mtx_b = w.mtx_b;
    const u8 *const p = w.from;
    u8 *const out = w.out;
    will_write(out, count * size);
    if (r.mask & V_MTX) {
        const u8 m[12] = {(u8)(mtx_a & 63), (u8)(mtx_a >> 6 & 63), (u8)(mtx_a >> 12 & 63), (u8)(mtx_a >> 18 & 63), (u8)(mtx_a >> 24 & 63),
                          (u8)(mtx_b & 63), (u8)(mtx_b >> 6 & 63), (u8)(mtx_b >> 12 & 63), (u8)(mtx_b >> 18 & 63)};
        u8 *to = out + r.mtx_at;
        for (u32 v = 0; v < count; v++) memcpy(to + v * size, m, 12);
        const u8 *from = p;
        for (u32 k = 0; k < 9; k++) if (r.mtx >> k & 1) { for (u32 v = 0; v < count; v++) to[v * size + k] = from[v * r.size] & 63; from++; }
    }
    for (u32 k = 0; k < r.n; k++) {
        const Column &c = r.columns[k];
        if (c.kind == 1) { c.read(c, p, r.size, nullptr, out, size, count); continue; }
        // (the highest index says whether all of it is in memory: the highest there can be, mostly, and then the one there is)
        u32 most = c.kind == 2 ? 255 : 65535;
        const u32 at = w.arrays[c.array] + c.inside;
        if (sys.is_ram(at, most * c.stride + c.bytes)) { c.read(c, p, r.size, sys.ram(at), out, size, count); continue; }
        most = 0;
        const u8 *q = p + c.from;
        if (c.kind == 2) for (u32 v = 0; v < count; v++, q += r.size) most = std::max<u32>(most, *q);
        else for (u32 v = 0; v < count; v++, q += r.size) most = std::max<u32>(most, be16(q));
        if (sys.is_ram(at, most * c.stride + c.bytes)) { c.read(c, p, r.size, sys.ram(at), out, size, count); continue; }
        static const u8 zeros[64]{};
        for (u32 v = 0; v < count; v++) {
            const u8 *one = p + v * r.size;
            const u32 from = at + (c.kind == 2 ? one[c.from] : be16(one + c.from)) * c.stride;
            Column alone = c;
            alone.stride = 0;
            c.read(alone, one, r.size, sys.is_ram(from, c.bytes) ? sys.ram(from) : zeros, out + v * size, size, 1);
        }
    }
    if (count < 1u + (kind < 5 ? 2 : kind < 7)) return;
    u16 *i = w.indexes;
    auto put = [&](u32 x) { *i++ = first + x; };
    auto tri = [&](u32 x, u32 y, u32 z) { put(x), put(y), put(z); };
    switch (kind) {
        case 0: case 1:
            for (u32 k = 0; k + 3 < count; k += 4) tri(k, k + 1, k + 2), tri(k, k + 2, k + 3);
            if (count % 4 == 3) tri(count - 3, count - 2, count - 1);
            break;
        case 2: for (u32 k = 0; k + 2 < count; k += 3) tri(k, k + 1, k + 2); break;
        case 3: for (u32 k = 0; k + 2 < count; k++) k & 1 ? tri(k + 1, k, k + 2) : tri(k, k + 1, k + 2); break;
        case 4: for (u32 k = 1; k + 1 < count; k++) tri(0, k, k + 1); break;
        case 5: for (u32 k = 0; k + 1 < count; k += 2) put(k), put(k + 1); break;
        case 6: for (u32 k = 0; k + 1 < count; k++) put(k), put(k + 1); break;
        case 7: for (u32 k = 0; k < count; k++) put(k); break;
    }
}

// The rectangle grows by what's about to be drawn: what of each triangle is before the eye, on the screen and inside of the scissor's. The chip looks at groups of
// two by two points. It counts only the points it writes: a figure's own, and not what's transparent around it, which here is counted
void Gx::into_box() {
    box.left--;
    const u32 cull = bp[0] >> 14 & 3, corners = mode == 0 ? 3 : mode == 1 ? 2 : 1;
    if (!layout.size || (cull == 3 && mode == 0)) return;
    share.all();
    const auto reg = [&](u32 r) { return std::bit_cast<float>(xf_reg[r]); };
    const float sx = reg(0x1A), sy = reg(0x1B), ox = reg(0x1D) - 342, oy = reg(0x1E) - 342, p[6] = {reg(0x20), reg(0x21), reg(0x22), reg(0x23), reg(0x24), reg(0x25)};
    const bool straight = xf_reg[0x26] & 1;
    const int off_x = (int)(bp[0x59] & 0x3FF) * 2, off_y = (int)(bp[0x59] >> 10 & 0x3FF) * 2;
    const int edge[4] = {std::max((int)(bp[0x20] >> 12 & 0x7FF) - off_x, 0), std::min((int)(bp[0x21] >> 12 & 0x7FF) - off_x, (int)EFB_W - 1),
                         std::max((int)(bp[0x20] & 0x7FF) - off_y, 0), std::min((int)(bp[0x21] & 0x7FF) - off_y, (int)EFB_H - 1)};
    const float wide = mode ? (bp[0x22] >> (mode == 2 ? 8 : 0) & 255) / 12.0f : 0;  // (a line's or a point's, half of it: it's told in sixths)
    struct At { float x, y, w; };
    const auto seen = [&](u32 v) {
        const u8 *const from = vb.data() + vb_from + v * layout.size;
        float a[3], e[3];
        memcpy(a, from, 12);
        const float *m = xf + 4 * ((layout.mask & V_MTX ? from[layout.at[1]] : mtx_a) & 63);
        for (u32 r = 0; r < 3; r++) e[r] = m[4 * r] * a[0] + m[4 * r + 1] * a[1] + m[4 * r + 2] * a[2] + m[4 * r + 3];
        const float w = straight ? 1 : -e[2], by_x = straight ? 1 : e[2], x = p[0] * e[0] + p[1] * by_x, y = p[2] * e[1] + p[3] * by_x;
        return At{x * sx + w * ox, y * sy + w * oy, w};
    };
    constexpr float NEAR = 1e-4f;
    for (size_t k = ib_from; k + corners <= ib.size(); k += corners) {
        At in[3], out[6];
        u32 n = 0;
        for (u32 c = 0; c < corners; c++) in[c] = seen(ib[k + c]);
        for (u32 c = 0; c < corners; c++) {
            const At &a = in[c], &b = in[(c + 1) % corners];
            if (a.w >= NEAR) out[n++] = a;
            if ((a.w >= NEAR) != (b.w >= NEAR)) { const float t = (NEAR - a.w) / (b.w - a.w); out[n++] = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, NEAR}; }
        }
        if (!n) continue;
        float least[2] = {1e9f, 1e9f}, most[2] = {-1e9f, -1e9f}, area = 0;
        for (u32 c = 0; c < n; c++) out[c].x /= out[c].w, out[c].y /= out[c].w;
        for (u32 c = 0; c < n; c++) {
            const At &a = out[c], &b = out[(c + 1) % n];
            area += a.x * b.y - b.x * a.y;
            least[0] = std::min(least[0], a.x), least[1] = std::min(least[1], a.y), most[0] = std::max(most[0], a.x), most[1] = std::max(most[1], a.y);
        }
        if (mode == 0 && (area == 0 || (cull == 1 && area < 0) || (cull == 2 && area > 0))) continue;
        for (u32 c = 0; c < 2; c++) {  // (the points whose middle is inside)
            const int from = std::max((int)std::ceil(std::clamp(least[c] - wide, -2000.0f, 2000.0f) - 0.5f), edge[2 * c]);
            const int to = std::min((int)std::ceil(std::clamp(most[c] + wide, -2000.0f, 2000.0f) - 0.5f) - 1, edge[2 * c + 1]);
            least[c] = from, most[c] = to;
        }
        if (least[0] > most[0] || least[1] > most[1]) continue;
        for (u32 c = 0; c < 2; c++)
            box.side[2 * c] = std::min(box.side[2 * c], (u32)least[c] & ~1u), box.side[2 * c + 1] = std::max(box.side[2 * c + 1], (u32)most[c] | 1);
    }
}

void Gx::flush() {
    if (box.left && ib.size() > ib_from) into_box();
    if (!render) share.all(), vb.clear(), ib.clear();
    if (ib.size() > ib_from && render) { const u64 t0 = ticks_now(); render->draw(*this), g_spent.drawing += ticks_now() - t0, g_spent.draws++; }
    vb_from = vb.size(), ib_from = ib.size(), waiting = 0;
}

u32 Gx::peek(u32 at) { g_spent.peeks++; return flush(), render ? render->peek(*this, at >> 2 & 0x3FF, at >> 12 & 0x3FF, at >> 22 & 1) : 0; }
void Gx::poke(u32, u32) {}
