// The graphics chip: it reads the packets, keeps its registers, and says to the painter what's to be drawn, with the program's data turned into what a
// host's chip reads. What's been turned is kept until the program writes over it: it has to say so (caches), and gpu_changed hears it.
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <memory>
#include <unordered_map>

#include "flat.h"
#include "paint.h"
#include "stream.h"

Painter *g_painter;
FILE *g_tell;
u32 g_draws, g_draws_left, g_draws_late, g_programs_made;
void (*g_gpu_elsewhere)(u32, u32, u32);
u64 (*g_gpu_time)() = now;
std::atomic<u32> g_chip_done;

namespace {
// ---- what the program has written, by pages of 16 KB: each has the number of its last change
constexpr u32 PAGE = 14;
u32 g_page[1 << (32 - PAGE)], g_change = 1;
u32 changed_in(u32 at0, u32 size) {
    u32 v = 0;
    for (u32 p = at0 >> PAGE, e = (at0 + std::max(1u, size) - 1) >> PAGE; p <= e; p++) v = std::max(v, g_page[p]);
    return v;
}
u64 hash_of(const u8 *p, size_t n, u64 h = 0x9E3779B97F4A7C15) {
    const auto mix = [&](u64 v) { h = (h ^ v) * 0xD6E8FEB86659FD93, h ^= h >> 32; };
#ifdef __ARM_FEATURE_CRC32
    if (n >= 64) {  // (each of those multiplications waits for the one before; these are four at once)
        u32 a = h, b = h >> 32, c = ~a, d = ~b;
        for (; n >= 32; p += 32, n -= 32) { u64 v[4]; memcpy(v, p, 32), a = __builtin_aarch64_crc32x(a, v[0]), b = __builtin_aarch64_crc32x(b, v[1]), c = __builtin_aarch64_crc32x(c, v[2]), d = __builtin_aarch64_crc32x(d, v[3]); }
        mix(a | (u64)b << 32), mix(c | (u64)d << 32);
    }
#endif
    for (; n >= 8; p += 8, n -= 8) { u64 v; memcpy(&v, p, 8), mix(v); }
    if (n) { u64 v = 0; memcpy(&v, p, n), mix(v); }
    return h;
}

u64 mixed(u64 v) { return v *= 0x9E3779B97F4A7C15, v ^ v >> 32; }

std::unordered_map<u32, std::unique_ptr<Chip>> g_contexts;
Chip g_loose, *g = &g_loose;          // the registers now: of a context, or of none
u32 g_frame = 1;

void swap16(u8 *to, const u8 *from, u32 n) { for (u32 k = 0; k + 2 <= n; k += 2) { u16 v; memcpy(&v, from + k, 2), v = __builtin_bswap16(v), memcpy(to + k, &v, 2); } }
void swap32(u8 *to, const u8 *from, u32 n) { for (u32 k = 0; k + 4 <= n; k += 4) { u32 v; memcpy(&v, from + k, 4), v = __builtin_bswap32(v), memcpy(to + k, &v, 4); } }

// ---- pictures
struct Pic {
    Surf s;
    u32 host = 0, bytes = 0, bytes_more = 0;   // of its first level, of the others
    bool drawn = false, stale = false;         // what it has isn't in the program's memory; something else has been drawn over it
    u32 change = 0, used = 0;
    u64 hash = 0;
    std::map<ViewKind, u32> views;
    u32 wrote = 0, since = 0, feeds[2]{};      // when it was last drawn on, since when it's been in each picture, and when each screen last had something of it
};
std::vector<std::unique_ptr<Pic>> g_pics;
u32 g_moved = 1;  // changes when a picture comes or goes, or when what one has is no longer what it had been: what was found before is looked for again
std::unordered_multimap<u32, Pic *> g_pic_at;

u64 hash_picture(const Pic &p) {
    if (!p.s.image) return 0;
    // (of large ones, some lines: enough to know that a picture's been changed)
    u64 h = 1;
    const u32 n = p.bytes, step = n > 1 << 20 ? 4096 : 256;
    if (step == 256) h = hash_of(g_mem + p.s.image, n, h);
    else for (u32 k = 0; k + 256 <= n; k += step) h = hash_of(g_mem + p.s.image + k, 256, h);
    if (p.bytes_more) h = hash_of(g_mem + p.s.mipmaps, std::min(p.bytes_more, 1u << 16), h);
    return h;
}
void load_picture(Pic &p) {
    Level l[14];
    levels_of(p.s, l);
    std::vector<u8> rows;
    const u32 bytes = format_bits(p.s.format) / 8;
    for (u32 k = 0; k < p.s.mips; k++) {
        const u32 at0 = k ? p.s.mipmaps + l[k].at : p.s.image;
        if (!at0) continue;
        rows.resize((size_t)l[k].width * l[k].height * bytes);
        for (u32 n = 0; n < l[k].depth; n++) untile(p.s, l[k], n, g_mem + at0, rows.data(), l[k].width * bytes), g_painter->fill(p.host, k, n, l[k].width, l[k].height, rows.data(), l[k].width * bytes);
    }
}
Pic *new_picture(const Surf &s, bool target, bool depth) {
    auto p = std::make_unique<Pic>();
    p->s = s;
    Level l[14];
    p->bytes_more = levels_of(s, l), p->bytes = l[0].size;
    PictureKind k;
    k.dim = s.dim, k.width = s.width, k.height = s.height, k.depth = s.depth, k.levels = s.mips, k.format = s.format, k.target = target, k.depth_target = depth;
    p->host = g_painter->picture(k), p->used = g_frame;
    g_pic_at.emplace(s.image, p.get()), g_moved++;
    return g_pics.emplace_back(std::move(p)).get();
}
// ---- what isn't drawn
// The program draws two screens and the time for both may not be there, or nobody sees one. What ends in one alone is found by who's read by whom, down to the
// picture each screen gets, and then a picture may go without it: always, if it isn't seen, and else as often as the time asks for. Only what's been drawn in
// every picture for a while: what's drawn once, for later, is always drawn
struct Read { Pic *from, *to; };
std::vector<Read> g_reads;            // of this picture
Pic *g_shown[2]{}, *g_seen_pic = nullptr, *g_on_pic = nullptr;
u32 g_without = 0, g_each = 1;  // the screen that this picture goes without, from 1; and one of how many is whole
void reads(Pic *from, Pic *to) {
    static struct { Pic *from, *to; u32 frame; } said[1024];
    if (!from || !from->drawn || from == to) return;
    auto &s = said[mixed((u64)from * 31 + (u64)to) >> 54];
    if (s.from == from && s.to == to && s.frame == g_frame) return;
    s = {from, to, g_frame}, g_reads.push_back({from, to});
}
void wrote(Pic *p) {
    if (p->wrote == g_frame) return;
    if (p->wrote + 3 < g_frame) p->since = g_frame;
    p->wrote = g_frame;
}
bool only_there(const Pic *p) {  // it's the screen's that isn't drawn now and nobody else's
    const u32 there = g_without - 1;
    return p->since + 10 <= g_frame && p->feeds[there] > p->since && (!p->feeds[!there] || p->feeds[!there] + 120 < g_frame);
}
void choose_screens() {  // when a picture's done: which had what, and what the next goes without
    for (u32 s = 0; s < 2; s++) if (g_shown[s]) {
        g_shown[s]->feeds[s] = g_frame;
        for (bool more = true; more;) {
            more = false;
            for (size_t k = g_reads.size(); k--;) if (const Read &x = g_reads[k]; x.to->feeds[s] == g_frame && x.from->feeds[s] != g_frame) x.from->feeds[s] = g_frame, more = true;
        }
    }
    g_reads.clear(), g_shown[0] = g_shown[1] = nullptr;
    static const int asked = getenv("WITHOUT") ? atoi(getenv("WITHOUT")) : -1, every = getenv("WHOLE") ? atoi(getenv("WHOLE")) : 0;  // (tests: a screen, always; or one of so many)
    const u32 seen = g_painter->seen(), lesser = seen & 4 ? 1 : 2;
    const float whole = g_painter->took[0], less = g_painter->took[1] ? g_painter->took[1] : whole * .6f, time = 16.683f * std::max(1u, fields_a_picture());
    u32 each = 1;
    if (whole > time * (g_each > 1 ? .85f : .96f) && whole - less > whole * .1f) for (each = 2; each < 4 && (whole + (each - 1) * less) / each > time * .96f;) each++;
    if (g_each != each && std::exchange(g_each, each) == 1) LOG("[pictures] both screens take %.1f ms and one %.1f: one of %u is whole\n", whole, less, each);
    static u32 turn = 0;
    const u32 n = every ? every : g_each;
    g_without = asked >= 0 ? asked : !(seen & 2) ? 2 : !(seen & 1) ? 1 : ++turn % n ? lesser : 0;
}

void drop_picture(Pic *p) {
    std::erase_if(g_reads, [&](const Read &x) { return x.from == p || x.to == p; });
    for (Pic *&x : g_shown) if (x == p) x = nullptr;
    g_moved++;
    g_painter->let_go_picture(p->host);
    for (auto [a, b] = g_pic_at.equal_range(p->s.image); a != b; ++a) if (a->second == p) { g_pic_at.erase(a); break; }
    std::erase_if(g_pics, [&](const auto &x) { return x.get() == p; });
}
bool same_kind(u32 a, u32 b) { return format_bits(a) == format_bits(b) && format_blocks(a) == format_blocks(b); }
bool same_shape(const Surf &a, const Surf &b) { return a.width == b.width && a.height == b.height && a.depth == b.depth && (a.dim == DIM_3D) == (b.dim == DIM_3D); }

// The one to draw on
Pic *target_of(const Surf &s, bool depth) {
    if (!s.image) return nullptr;
    static struct { Surf s; bool depth; u32 moved; Pic *p; } found[64];
    auto &f = found[(s.image >> 8 ^ s.image >> 14) & 63];
    if (f.moved == g_moved && f.s == s && f.depth == depth) return f.p->used = g_frame, f.p;
    Pic *best = nullptr;
    for (auto [a, b] = g_pic_at.equal_range(s.image); a != b; ++a) if (Pic *p = a->second; same_shape(p->s, s) && same_kind(p->s.format, s.format) && p->s.is_depth == depth && p->s.mips >= s.mips && (!best || p->used >= best->used)) best = p;
    if (!best) {
        Surf t = s;
        t.is_depth = depth, best = new_picture(t, true, depth);
        if (changed_in(s.image, best->bytes) && !depth) load_picture(*best);
        LOG("[pictures] to draw on: %08x %ux%ux%u format %03x mode %u levels %u%s\n", s.image, s.width, s.height, s.depth, s.format, s.mode, s.mips, depth ? ", depth" : "");
    }
    best->used = g_frame;
    if (std::exchange(best->stale, false)) g_moved++;
    if (!best->drawn) best->drawn = true, best->hash = hash_picture(*best), best->change = g_change, g_moved++;
    // what else was there isn't any more
    for (const auto &p : g_pics) if (p.get() != best && !p->stale && p->s.image < s.image + best->bytes && s.image < p->s.image + p->bytes) {
        if (p->s.image == s.image && same_shape(p->s, s) && p->s.is_depth == depth) continue;
        p->stale = true, g_moved++;
    }
    f = {s, depth, g_moved, best};
    return best;
}
// The one a texture's registers say, and how it's seen
Pic *texture_of(const u32 *r, ViewKind &v) {
    if (r[6] >> 30 != 2 || !r[2]) return nullptr;
    Surf s;
    s.dim = r[0] & 7, s.mode = r[0] >> 3 & 15, s.is_depth = r[0] >> 7 & 1, s.width = (r[0] >> 19) + 1, s.height = s.dim == DIM_1D ? 1 : (r[1] & 0x1FFF) + 1;
    const u32 d = (r[1] >> 13 & 0x1FFF) + 1, num = r[4] >> 8 & 3, sign = r[4] & 3;
    s.depth = s.dim == DIM_CUBE ? d * 6 : d, s.mips = (r[5] & 15) + 1;
    s.format = r[1] >> 26 | (num == 2 ? 8 : num == 1 ? (sign == 1 ? 3 : 1) : r[4] >> 11 & 1 ? 4 : sign == 1 ? 2 : 0) << 8;
    s.pitch = ((r[0] >> 8 & 0x7FF) + 1) * 8 / (format_blocks(s.format) ? 4 : 1);
    s.swizzle = mode_macro(s.mode) ? r[2] & 7 : 0, s.image = (mode_macro(s.mode) ? r[2] & ~7u : r[2]) << 8, s.mipmaps = r[3] << 8;
    if (s.mode == TILE_DEFAULT) s.mode = TILE_SPECIAL;
    v = {s.dim, s.format, (r[4] >> 16 & 7) | (r[4] >> 19 & 7) << 3 | (r[4] >> 22 & 7) << 6 | (r[4] >> 25 & 7) << 9, r[4] >> 28, (r[5] & 15) + 1 - (r[4] >> 28), r[5] >> 4 & 0x1FFF, 1};
    v.slices = s.dim == DIM_CUBE ? s.depth : s.dim == DIM_1D_ARRAY || s.dim == DIM_2D_ARRAY || s.dim == DIM_2D_MS_ARRAY ? (r[5] >> 17 & 0x1FFF) + 1 - v.first_slice : 1;
    Pic *best = nullptr;
    for (auto [a, b] = g_pic_at.equal_range(s.image); a != b; ++a) if (Pic *p = a->second; same_kind(p->s.format, s.format) && !p->stale) {
        if (p->drawn ? p->s.width == s.width && p->s.height == s.height : same_shape(p->s, s) && p->s.mode == s.mode && p->s.swizzle == s.swizzle && p->s.pitch == s.pitch && p->s.mips == s.mips && p->s.format == s.format)
            if (!best || p->drawn > best->drawn || p->used > best->used) best = p;
    }
    if (best && best->drawn && (changed_in(s.image, best->bytes) > best->change)) {  // drawn by the chip, and then written by the program?
        if (const u64 h = hash_picture(*best); h != best->hash) best->hash = h, best->drawn = false, g_moved++, load_picture(*best);
        best->change = g_change;
    }
    if (!best) {
        // (a slice or a level of one that's been drawn, by its own address: the picture's there with another beginning)
        for (const auto &p : g_pics) if (p->drawn && !p->stale && p->s.image < s.image && s.image < p->s.image + p->bytes && same_kind(p->s.format, s.format) && p->s.width == s.width && p->s.height == s.height) {
            const u32 each = p->bytes / std::max(1u, p->s.depth);
            if (each && (s.image - p->s.image) % each == 0) { v.first_slice += (s.image - p->s.image) / each, p->used = g_frame; return p.get(); }
        }
        best = new_picture(s, false, false), load_picture(*best), best->hash = hash_picture(*best), best->change = g_change;
    } else if (!best->drawn && changed_in(s.image, best->bytes) > best->change) {
        const u64 h = hash_picture(*best);
        if (h != best->hash) best->hash = h, load_picture(*best);
        best->change = g_change;
    }
    best->used = g_frame;
    if (v.first_level >= best->s.mips) v.first_level = best->s.mips - 1;
    v.levels = std::min(v.levels, best->s.mips - v.first_level);
    const u32 slices = std::max(1u, best->s.depth);
    if (best->s.dim != DIM_3D) v.first_slice = std::min(v.first_slice, slices - 1), v.slices = std::min(v.slices, slices - v.first_slice);
    return best;
}
u32 view_of(Pic &p, const ViewKind &v) {
    const auto [f, made] = p.views.try_emplace(v, 0);
    if (made) f->second = g_painter->view(p.host, v);
    return f->second;
}
// What a texture's registers say, as the painter knows it (0: nothing). Most are the same ones over and over
u32 seen_by(const u32 *r) {
    struct Found { u32 r[7]; u32 moved, looked, view; Pic *p; };
    static Found found[1024];
    u64 h = (r[0] | (u64)r[1] << 32) * 0x9E3779B97F4A7C15 ^ (r[2] | (u64)r[4] << 32);
    h = (h ^ h >> 32 ^ r[5]) * 0xD6E8FEB86659FD93;
    Found &f = found[h >> 54];
    if (f.moved == g_moved && !memcmp(f.r, r, sizeof f.r) && (f.looked == g_change || changed_in(f.p->s.image, f.p->bytes) <= f.p->change)) return f.looked = g_change, g_seen_pic = f.p, f.p->used = g_frame, f.view;
    ViewKind v;
    Pic *const p = g_seen_pic = texture_of(r, v);
    if (!p) return 0;
    memcpy(f.r, r, sizeof f.r), f.view = view_of(*p, v), f.p = p, f.moved = g_moved, f.looked = g_change;
    return f.view;
}
void tidy() {  // what nobody has asked for in a while
    if (g_frame % 60) return;
    std::vector<Pic *> old;
    for (const auto &p : g_pics) if (g_frame - p->used > (p->stale ? 60 : 1200)) old.push_back(p.get());
    for (Pic *p : old) drop_picture(p);
}

// ---- programs
struct Program { u32 host = 0; u64 hash = 0; Shader s; };
std::unordered_map<u64, Program> g_programs;
// The same but for what kinds of pictures they read, of which only those of the units they use matter
struct Family { Program *last = nullptr; u64 kinds = 0; u32 units = 0xFFFF; };
Flat<Family> g_families;
u64 g_loops[3];         // the loops' registers, hashed
bool g_loops_new = true;
struct Code { u32 change = 0, looked = 0; u64 hash = 0; };
Flat<Code> g_code;  // by address and size
u64 code_hash(u32 at0, u32 size) {
    Code &c = g_code[mixed((u64)at0 << 32 | size)];
    if (c.looked == g_change) return c.hash;
    if (const u32 v = changed_in(at0, size) + 1; c.change != v) c.change = v, c.hash = hash_of(g_mem + at0, size);
    c.looked = g_change;
    return c.hash;
}
struct Turn { u8 at, unit, count; };  // numbers of `unit` bytes in a vertex
u32 unit_of(u32 format, u32 &bytes) {
    static const u8 k_bytes[20] = {1, 1, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 16, 16}, k_unit[20] = {1, 1, 2, 2, 1, 4, 4, 2, 2, 4, 1, 4, 4, 4, 2, 2, 4, 4, 4, 4};
    const u32 k = std::min(19u, format & 63);
    return bytes = k_bytes[k], k_unit[k];
}
struct Fetch {
    u32 change = 0;
    u64 hash = 0;
    std::vector<Attribute> reads;
    // and what that is for a drawing
    Drawing::Input inputs[16];
    u32 input_count = 0, buffer_mask = 0, instance_mask = 0;
    struct { u32 how = 0, all = 0; std::vector<Turn> turns; } buffers[16];
    void prepare() {
        input_count = buffer_mask = instance_mask = 0;
        for (auto &b : buffers) b.how = b.all = 0, b.turns.clear();
        for (const Attribute &a : reads) {
            if (a.buffer >= 16 || input_count >= 16) continue;
            u32 bytes;
            const u32 unit = (unit_of(a.format, bytes), a.swap == 2 ? 4u : a.swap == 1 ? 2u : 1u);
            buffers[a.buffer].turns.push_back({(u8)a.offset, (u8)unit, (u8)(bytes / unit)}), instance_mask |= (u32)(a.instance != 0) << a.buffer;
            inputs[input_count++] = {a.location, a.format, a.buffer, a.offset, a.instance != 0}, buffer_mask |= 1 << a.buffer;
        }
        for (auto &b : buffers) {
            std::sort(b.turns.begin(), b.turns.end(), [](const Turn &x, const Turn &y) { return x.at < y.at; });
            for (const Turn &x : b.turns) b.how = b.how * 31 + (x.at | x.unit << 8 | x.count << 16), b.all |= x.unit;
        }
    }
};
Fetch &fetch_of(u32 at0) {
    static std::unordered_map<u32, Fetch> kept;
    static struct { u32 at0 = ~0u, looked = 0; Fetch *f = nullptr; } last[64];
    auto &l = last[(at0 >> 8 ^ at0 >> 14) & 63];
    if (l.at0 == at0 && l.looked == g_change) return *l.f;
    Fetch &f = kept[at0];
    l = {at0, g_change, &f};
    if (const u32 v = changed_in(at0, 528) + 1; f.change != v) {
        f.change = v, read_fetch(at0, f.reads), f.hash = 1;
        for (const Attribute &a : f.reads) { const u32 w[7] = {a.location, a.buffer, a.offset, a.format, a.sel, a.swap, a.instance}; f.hash = hash_of((const u8 *)w, sizeof w, f.hash); }
        f.prepare();
    }
    return f;
}
bool in_pixels(const u32 *r) { return (r[R_VTE] & 0x10F) == 0x100; }  // no viewport: the corners' places come in the target's pixels
Program *program_of(u32 stage, u32 mode = 4) {
    const u32 *const r = g->context;
    PartKey k;
    k.stage = stage, k.ring = stage == STAGE_VS && r[R_MODE] == 2;
    const u32 which = stage == STAGE_PS ? R_PGM_PS : stage == STAGE_GS ? R_PGM_GS : k.ring ? R_PGM_ES : R_PGM_VS;
    k.code = r[which] << 8, k.size = r[which + 1] << 3;
    if (!k.code || !k.size || k.size > 1 << 20) return nullptr;
    u64 h = code_hash(k.code, k.size) + stage;
    const auto more = [&](const void *p, size_t n) { h = hash_of((const u8 *)p, n, h); };
    if (stage == STAGE_PS) {
        k.alpha = r[R_ALPHA_TEST] & 8 ? r[R_ALPHA_TEST] & 7 : 7;
        more(r + R_PS_IN_CONTROL_0, 8), more(r + R_PS_INPUT, 4 * (r[R_PS_IN_CONTROL_0] & 31)), more(&k.alpha, 4);
    } else if (stage == STAGE_GS) {
        k.copy = r[R_PGM_VS] << 8, k.copy_size = r[R_PGM_SIZE_VS] << 3, k.window = in_pixels(r);
        k.shape = mode == 1 ? 1 : mode == 2 || mode == 3 ? 2 : mode == 10 || mode == 11 ? 4 : mode == 12 || mode == 13 ? 5 : 3;
        if (!k.copy || !k.copy_size || k.copy_size > 1 << 16) return nullptr;
        const u64 copy = code_hash(k.copy, k.copy_size);
        more(&copy, 8), more(&k.window, 4), more(&k.shape, 4), more(r + R_VS_OUT_ID, 40), more(r + R_VS_OUT_CNTL, 4), more(r + R_GS_VERT_ITEMSIZE, 4), more(r + R_GS_OUT, 4);
    } else {
        const u64 fetch = fetch_of(r[R_PGM_FS] << 8).hash;
        if (k.ring) more(&k.ring, 4);
        more(r + R_SEMANTIC, 128), more(r + R_VS_OUT_ID, 40), more(r + R_VS_OUT_CNTL, 4), more(&fetch, 8);
        if (k.window = in_pixels(r)) more(&k.window, 4);
    }
    if (std::exchange(g_loops_new, false)) for (u32 n = 0; n < 3; n++) g_loops[n] = hash_of((const u8 *)(g->loop + n * 32), 128);
    more(&g_loops[stage], 8);
    const auto kinds = [&](u32 units) {
        u64 v = 1;
        for (; units; units &= units - 1) {
            const u32 *const t = g->resource + (RES_BASE[stage] + std::countr_zero(units)) * 7;
            v = (v ^ (t[0] & 7) ^ (t[1] >> 26) << 3 ^ (t[4] & 0x303) << 9 ^ (t[6] >> 30) << 19) * 0xD6E8FEB86659FD93, v ^= v >> 32;
        }
        return v;
    };
    Family &family = g_families[h];
    if (family.last && family.kinds == kinds(family.units)) return family.last;
    shader_textures(*g, k), more(k.dims, 32);
    const auto [f, made] = g_programs.try_emplace(h);
    Program &p = f->second;
    static const bool texts = getenv("SHADERS") || getenv("PAINT");  // (tests that want them)
    if (made && !texts && (p.host = g_painter->program_known(h, p.s))) p.hash = h;
    else if (made) {
        p.s = translate_shader(*g, k), p.hash = h, g_programs_made++;
        if (!p.s.wrong.empty()) LOG("[programs] %s %08x (%u bytes): %s\n", stage == STAGE_PS ? "pixels'" : stage == STAGE_GS ? "geometry's" : "vertices'", k.code, k.size, p.s.wrong.c_str());
        static const char *keep = getenv("SHADERS");
        if (keep) {
            char name[300];
            snprintf(name, sizeof name, "%s/%016llx.%s", keep, (unsigned long long)h, stage == STAGE_PS ? "frag" : stage == STAGE_GS ? "geom" : "vert");
            if (FILE *x = fopen(name, "wb")) fwrite(p.s.glsl.data(), 1, p.s.glsl.size(), x), fclose(x);
            snprintf(name, sizeof name, "%s/%016llx.bin", keep, (unsigned long long)h);
            if (FILE *x = fopen(name, "wb")) fwrite(g_mem + k.code, 1, k.size, x), fclose(x);
        }
        static const char *const instead = getenv("PAINT");  // (a test, HASH:EXPRESSION: that one paints what it has worked out by its end instead of its colour)
        if (const char *what = instead ? strchr(instead, ':') : nullptr; what && stage == STAGE_PS && h == strtoull(instead, nullptr, 16))
            if (const size_t end = p.s.glsl.rfind('}'); end != std::string::npos) p.s.glsl.insert(end, "\to0 = " + std::string(what + 1) + ";\n");
        p.host = g_painter->program(p.s, h), p.s.glsl = {};
    }
    if (!family.last) family.units = 0;
    for (const Shader::Tex &t : p.s.textures) family.units |= 1u << (t.unit & 15);
    family.last = &p, family.kinds = kinds(family.units);
    return &p;
}

// ---- vertices, and which
struct Kept { Spot at; u32 size = 0, change = 0, used = 0, seen = 0, looked = 0; };
Flat<Kept> g_kept;
// The program's data turned by `turn`: from the frame's memory the first time, and kept when it's asked for again without having been changed
template <class T> Spot turned(u32 at0, u32 size, u32 how, u32 out_size, T turn) {
    Kept &k = g_kept[hash_of((const u8 *)std::array<u32, 4>{at0, size, how, out_size}.data(), 16)];
    const u32 v = k.looked == g_change ? k.change : changed_in(at0, size) + 1;
    k.looked = g_change;
    if (k.change == v && k.at.data && (k.seen >= 2 || k.used == g_frame)) return k.used = g_frame, k.at;
    if (k.seen >= 2 && k.at.data) g_painter->let_go(k.at, k.size), k.at = {}, k.seen = 0;
    if (k.change != v) k.change = v, k.seen = 0;
    if (k.used != g_frame) k.seen++;
    k.used = g_frame, k.size = out_size;
    k.at = k.seen >= 2 ? g_painter->keep(out_size) : g_painter->room(out_size);
    if (k.at.data) turn(k.at.data);
    return k.at;
}
void tidy_kept() {
    if (g_frame % 60) return;
    g_kept.again(g_kept.slots.size(), [](const Kept &k) {
        if (g_frame - k.used <= 300) return true;
        if (k.seen >= 2 && k.at.data) g_painter->let_go(k.at, k.size);
        return false;
    });
}

struct Range { u32 least = ~0u, most = 0, change = 0, looked = 0; };
Flat<Range> g_ranges;

void say_once(const char *what) { static std::mutex one; static std::map<std::string, bool> told; std::lock_guard l(one); if (!told[what]) told[what] = true, LOG("[chip] %s\n", what); }

void draw(u32 mode, u32 count, u32 indices, u32 kind, u32 first, u32 instances) {
    g_draws++;
    if (!g_painter || !count) return;
    const u32 *const r = g->context;
    const auto left_out = [&](const char *why) {
        static std::map<u64, bool> told;  // (each of them once in the log)
        if (const u64 which = (u64)r[R_PGM_PS] << 32 ^ (g->color[0].on ? g->color[0].s.image : 0) ^ (u8)why[0]; told.size() < 40 && !std::exchange(told[which], true))
            LOG("[chip] left out, %s: %u points, pixels' %08x, vertices' %08x, on %08x %ux%ux%u/%u+%u format %03x\n", why, count, r[R_PGM_PS] << 8, (r[R_MODE] == 2 ? r[R_PGM_ES] : r[R_PGM_VS]) << 8,
                g->color[0].on ? g->color[0].s.image : 0, g->color[0].s.width, g->color[0].s.height, g->color[0].s.depth, g->color[0].slice, g->color[0].slices, g->color[0].s.format);
        if (g_tell) fprintf(g_tell, "%u: left out, %s: mode %x count %u, ps %08x (%u) vs %08x (%u) es %08x gs %08x, on %08x %ux%u, depth %08x\n", g_draws, why, mode, count, r[R_PGM_PS] << 8, r[R_PGM_SIZE_PS],
                            r[R_PGM_VS] << 8, r[R_PGM_SIZE_VS], r[R_PGM_ES] << 8, r[R_PGM_GS] << 8, g->color[0].on ? g->color[0].s.image : 0, g->color[0].s.width, g->color[0].s.height, g->depth.s.image);
    };
    if (r[R_STREAMS] & 1) {
        std::vector<u32> which(indices ? count : 0);
        for (u32 k = 0; k < which.size(); k++) which[k] = first + (kind == 9 ? (u32)*at<b32>(indices + 4 * k) : kind == 1 ? *at<u32>(indices + 4 * k) : kind == 4 ? (u32)*at<b16>(indices + 2 * k) : *at<u16>(indices + 2 * k));
        if (!indices && first) { which.resize(count); for (u32 k = 0; k < count; k++) which[k] = first + k; }
        std::vector<std::pair<u32, u32>> wrote;
        const char *const why = stream_out(*g, code_hash(r[R_PGM_VS] << 8, r[R_PGM_SIZE_VS] << 3), fetch_of(r[R_PGM_FS] << 8).reads, mode, count, instances, which.empty() ? nullptr : which.data(), changed_in, wrote);
        if (why) left_out(why);
        for (const auto &[at0, size] : wrote) gpu_here(1, at0, size);
    }
    if (mode & 0x80) return say_once("a tessellated drawing");
    if (r[R_CLIP] >> 22 & 1) return r[R_STREAMS] & 1 ? void() : left_out("nothing goes to the pixels");
    // Corners given in pixels go through a viewport all the same, one of 8192 by 8192 that the program's end knows of
    struct View {
        u32 *const r, kept[7]; const bool is;
        View(u32 *to) : r(to), is(in_pixels(to)) {
            if (!is) return;
            static const float k_view[6] = {4096, 4096, -4096, 4096, .5f, .5f};
            memcpy(kept, r + R_VIEW, 24), kept[6] = r[R_CLIP], memcpy(r + R_VIEW, k_view, 24), r[R_CLIP] = 3 << 26 | 1 << 24;
        }
        ~View() { if (is) memcpy(r + R_VIEW, kept, 24), r[R_CLIP] = kept[6]; }
    } const view(g->context);
    static Drawing d;
    d.input_count = d.buffer_mask = d.index_size = 0, d.programs[2] = 0;
    for (u32 n = 0; n < 3; n++) d.block_mask[n] = d.texture_count[n] = 0;
    d.chip = g;
    // on what
    Program *const pixels = program_of(STAGE_PS), *const points = program_of(STAGE_VS), *const between = r[R_MODE] == 2 ? program_of(STAGE_GS, mode) : nullptr;
    if (!points || !pixels || !points->host || !pixels->host || (r[R_MODE] == 2 && (!between || !between->host))) return left_out("no program");
    d.programs[0] = points->host, d.programs[1] = pixels->host;
    if (between) d.programs[2] = between->host;
    const u32 control = r[R_COLOR_CONTROL], mask = (control >> 4 & 7) == 1 ? 0 : r[R_TARGET_MASK] & r[R_SHADER_MASK];
    u32 width = 1 << 14, height = 1 << 14, ons = 0;
    Pic *its[9];  // what's drawn on, for who's read by whom
    bool needed = !g_without;
    const auto to = [&](Drawing::To &t, const Chip::Target &c, bool depth) {
        t = {};
        if (!c.on) return;
        Pic *p = target_of(c.s, depth);
        if (!p) return;
        if (!depth || r[R_DEPTH_CONTROL] & 5) wrote(p), needed = needed || !only_there(p);
        its[ons++] = p;
        t = {p->host, c.mip, c.slice, c.s.format};
        width = std::min(width, std::max(1u, c.s.width >> c.mip)), height = std::min(height, std::max(1u, c.s.height >> c.mip));
    };
    // A picture smaller than what's drawn, among bigger ones (a quarter's left bound beside the screen's, say): this chip writes what falls in each, those of today
    // draw on what's common to all. It's left out, then, and the big one's whole
    u32 on = 0, reach[2] = {};
    const auto is = [&](u32 k, u32 y) { const Chip::Target &c = g->color[k]; return std::max(1u, (y ? c.s.height : c.s.width) >> c.mip); };
    for (u32 k = 0; k < 8; k++) if (mask >> (4 * k) & 15 && pixels->s.outputs >> k & 1 && g->color[k].on) on |= 1 << k, reach[0] = std::max(reach[0], is(k, 0)), reach[1] = std::max(reach[1], is(k, 1));
    if (on & (on - 1)) {
        for (u32 y = 0; y < 2; y++) reach[y] = std::min(reach[y], (u32)std::max(0.f, std::fabs(std::bit_cast<float>(r[R_VIEW + 2 * y])) + std::bit_cast<float>(r[R_VIEW + 2 * y + 1])));
        for (u32 k = 0; k < 8; k++) if (on >> k & 1 && (is(k, 0) < reach[0] || is(k, 1) < reach[1])) on &= ~(1 << k);
    }
    for (u32 k = 0; k < 8; k++) if (on >> k & 1) to(d.color[k], g->color[k], false); else d.color[k] = {};
    const u32 z = r[R_DEPTH_CONTROL];
    if (z & 3) to(d.depth, g->depth, true); else d.depth = {};
    if (width == 1 << 14) return left_out("no target");
    if (!needed) return g_draws_left++, void();
    // One of its programs may still be being made, for a second in the worst. Things that are seen through, over what's drawn again in every picture, appear when
    // it's done; for the others the picture waits
    if (control >> 8 & 1 && (z & 6) != 6) {  // (mixed with what's there, and no depth of its own)
        bool again = true, made = true;
        for (u32 k = 0; k < ons; k++) again = again && its[k]->since + 10 <= g_frame;
        for (u32 k = 0; k < 3; k++) if (d.programs[k]) made = made && g_painter->ready(d.programs[k]);
        if (again && !made) return g_draws_late++, void();
    }
    if (z & 3 && d.depth.picture) for (u32 k = 0; k + 1 < ons; k++) reads(its[ons - 1], its[k]);
    d.width = width, d.height = height;
    // which vertices
    d.mode = mode, d.count = count, d.first = first, d.instances = std::max(1u, instances);
    u32 most = first + count - 1;
    if (indices) {
        const u32 size = kind == 1 || kind == 9 ? 4 : 2, how = mode << 8 | kind;
        const bool big = kind == 4 || kind == 9;
        const auto index = [&](u32 k) -> u32 { if (size == 2) return big ? (u32)*at<b16>(indices + 2 * k) : *at<u16>(indices + 2 * k); return big ? (u32)*at<b32>(indices + 4 * k) : *at<u32>(indices + 4 * k); };
        Range &x = g_ranges[mixed((u64)indices << 32 | count << 4 | kind)];
        if (const u32 v = x.looked == g_change ? x.change : changed_in(indices, count * size) + 1; x.looked = g_change, x.change != v) {
            x = {~0u, 0, v, g_change};
            for (u32 k = 0; k < count; k++) { const u32 i = index(k); if (i == (size == 2 ? 0xFFFF : 0xFFFFFFFF)) continue; x.least = std::min(x.least, i), x.most = std::max(x.most, i); }
        }
        if (x.least > x.most) return;
        most = x.most + first, d.index_size = size;
        if (mode == 0x13) {  // four corners: two triangles
            d.mode = 4, d.count = count / 4 * 6;
            d.indices = turned(indices, count * size, how, d.count * size, [&](u8 *o) {
                static const u8 k_of[6] = {0, 1, 2, 0, 2, 3};
                for (u32 k = 0; k < d.count; k++) { const u32 i = index(k / 6 * 4 + k_of[k % 6]); if (size == 2) ((u16 *)o)[k] = i; else ((u32 *)o)[k] = i; }
            });
        } else d.indices = turned(indices, count * size, how, count * size, [&](u8 *o) { const u8 *p = g_mem + indices; if (!big) memcpy(o, p, count * size); else if (size == 2) swap16(o, p, count * 2); else swap32(o, p, count * 4); });
    } else if (mode == 0x13) {
        d.mode = 4, d.count = count / 4 * 6, d.index_size = 4, d.indices = g_painter->room(d.count * 4);
        static const u8 k_of[6] = {0, 1, 2, 0, 2, 3};
        for (u32 k = 0; k < d.count; k++) ((u32 *)d.indices.data)[k] = k / 6 * 4 + k_of[k % 6];
    }
    if (d.mode == 0x14) d.mode = 6;   // (quads in a strip are triangles in a strip)
    // Rectangles by three of their corners each, or one with the fourth
    static const bool k_three = getenv("RECTS");  // (a test: without that fourth one)
    if (k_three && d.mode == 0x11 && d.count == 4) d.count = 3;
    d.rects = d.mode == 0x11 && (d.count != 4 || d.index_size);
    if (d.mode == 0x11) d.mode = d.rects ? 4 : 6;
    const Fetch &fetch = fetch_of(r[R_PGM_FS] << 8);
    d.inputs = fetch.inputs, d.input_count = fetch.input_count, d.buffer_mask = fetch.buffer_mask, d.instance_mask = fetch.instance_mask, d.layout = fetch.hash;
    for (u32 left = d.buffer_mask; left; left &= left - 1) {
        const u32 b = std::countr_zero(left);
        const bool each = d.instance_mask >> b & 1;
        const u32 *v = g->resource + (RES_FETCH + b) * 7;
        const u32 where = v[0], stride = v[2] >> 8 & 0x7FF;
        if (!where) return;
        // (from the buffer's beginning: what comes before the first one used is little, most times)
        u32 size = std::min(v[1] + 1, stride ? (each ? d.instances : most + 1) * stride : 64u);
        if (stride && !each && (u64)(most + 1) * stride > v[1] + 1ull) size = v[1] + 1;
        size = (size + 3) & ~3u;
        const std::vector<Turn> &t = fetch.buffers[b].turns;
        const u32 all = fetch.buffers[b].all;
        u32 how = fetch.buffers[b].how * 31 + stride;
        if (all == 4) how = 4;
        if (all == 1) how = 1;
        d.buffers[b] = {turned(where, size, how, size, [&](u8 *o) {
            const u8 *p = g_mem + where;
            if (all == 4) return swap32(o, p, size);
            memcpy(o, p, size);
            if (all == 1) return;
            for (u32 k = 0; k < size; k += std::max(1u, stride)) {
                for (u32 j = 0; j < t.size(); j++) {
                    const Turn &x = t[j];
                    if (j && t[j - 1].at == x.at) continue;
                    if (k + x.at + x.unit * x.count > size) continue;
                    if (x.unit == 4) swap32(o + k + x.at, p + k + x.at, 4 * x.count); else if (x.unit == 2) swap16(o + k + x.at, p + k + x.at, 2 * x.count);
                }
                if (!stride) break;
            }
        }), size, stride};
    }
    // what its programs read. (Blocks are as the chip has them already: the program turns their numbers itself)
    for (u32 n = 0; n < (between ? 3 : 2); n++) {
        const Shader &s = (n == 2 ? between : n ? pixels : points)->s;
        const u32 stage = n == 2 ? STAGE_GS : n ? STAGE_PS : STAGE_VS, alu = n == 2 ? R_ALU_GS : n ? R_ALU_PS : R_ALU_VS, alu_size = n == 2 ? R_ALU_SIZE_GS : n ? R_ALU_SIZE_PS : R_ALU_SIZE_VS;
        for (u32 k = 0; k < 16; k++) if (s.blocks[k]) {
            const u32 where = r[alu + k] << 8, have = r[alu_size + k] << 8, size = s.blocks[k] * 16;
            const u32 real = std::min(size, std::max(16u, have));
            if (where) d.blocks[n][k] = {turned(where, real, 0xB10C, size, [&](u8 *o) { memcpy(o, g_mem + where, real); if (size > real) memset(o + real, 0, size - real); }), size};
            else { d.blocks[n][k] = {g_painter->room(size), size}; memset(d.blocks[n][k].at.data, 0, size); }
            d.block_mask[n] |= 1 << k;
        }
        if (s.constants && n < 2) d.blocks[n][15] = {g_painter->room(s.constants * 16), s.constants * 16}, memcpy(d.blocks[n][15].at.data, g->constant + stage * 0x400, s.constants * 16), d.block_mask[n] |= 1 << 15;
        for (const Shader::Tex &t : s.textures) {
            if (d.texture_count[n] == 16) break;
            const u32 *reg = g->resource + (RES_BASE[stage] + t.unit) * 7;
            const u32 sampler = stage * 18 + std::min(17u, (u32)t.sampler);
            g_seen_pic = nullptr;
            d.textures[n][d.texture_count[n]++] = {seen_by(reg), g->sampler + 3 * sampler, g->border[stage][std::min(17u, (u32)t.sampler)], t.shadow, t.points};
            for (u32 j = 0; j < ons; j++) reads(g_seen_pic, its[j]);
        }
    }
    d.alpha = std::bit_cast<float>(r[R_ALPHA_REF]);
    d.uses_alpha = ((r[R_ALPHA_TEST] & 15) != 15 && r[R_ALPHA_TEST] & 8) || pixels->s.outputs & Shader::PLACE;
    if (g_tell) {
        const auto f = [&](u32 k) { return std::bit_cast<float>(r[k]); };
        fprintf(g_tell, "%u: ps %016llx vs %016llx mode %x count %u x%u%s", g_draws, (unsigned long long)pixels->hash, (unsigned long long)points->hash, mode, count, d.instances, indices ? " indexed" : "");
        fprintf(g_tell, " fetch %08x:", r[R_PGM_FS] << 8);
        for (const Attribute &a : fetch.reads) fprintf(g_tell, " %u=b%u+%u f%x", a.location, a.buffer, a.offset, a.format);
        fprintf(g_tell, " semantics");
        for (u32 k = 0; k < 32 && r[R_SEMANTIC + k] != ~0u; k++) fprintf(g_tell, " %x", r[R_SEMANTIC + k]);
        for (u32 k = 0; k < 8; k++) if (d.color[k].picture) fprintf(g_tell, " on%u %08x/%u/%u %ux%u mask %x blend %d:%08x", k, g->color[k].s.image, g->color[k].mip, g->color[k].slice, g->color[k].s.width, g->color[k].s.height, mask >> 4 * k & 15, control >> (8 + k) & 1, r[R_BLEND + k]);
        if (d.depth.picture) fprintf(g_tell, " depth %08x/%u control %x", g->depth.s.image, g->depth.slice, z);
        fprintf(g_tell, " alpha %x view %.1f %.1f %.1f %.1f %.3f %.3f faces %x", r[R_ALPHA_TEST], f(R_VIEW), f(R_VIEW + 1), f(R_VIEW + 2), f(R_VIEW + 3), f(R_VIEW + 4), f(R_VIEW + 5), r[R_SC_MODE]);
        for (u32 n = 0; n < 2; n++) for (const Shader::Tex &t : (n ? pixels : points)->s.textures) {
            const u32 *q = g->resource + (RES_BASE[n ? STAGE_PS : STAGE_VS] + t.unit) * 7, *w = g->sampler + 3 * ((n ? STAGE_PS : STAGE_VS) * 18 + t.sampler);
            fprintf(g_tell, " %s%u:%08x(%08x,%08x) %ux%u f%02x dim%u lv%u sam%u:%08x,%08x", n ? "t" : "vt", t.unit, q[0], q[2], (q[0] >> 3 & 15) >= 4 ? (q[2] & ~7u) << 8 : q[2] << 8, (q[0] >> 19) + 1, (q[1] & 0x1FFF) + 1, q[1] >> 26, q[0] & 7, (q[5] & 15) + 1, t.sampler, w[0], w[1]);
        }
        fputc('\n', g_tell);
        static const bool all = getenv("TELL_ALL");
        for (u32 n = 0; n < 2 && all; n++) for (u32 k = 0; k < 16; k++) if (d.block_mask[n] >> k & 1) {
            const float *v = (const float *)d.blocks[n][k].at.data;
            fprintf(g_tell, "    %s block %u at %08x, %u:", n ? "pixels'" : "vertices'", k, k == 15 ? 0 : r[(n ? R_ALU_PS : R_ALU_VS) + k] << 8, d.blocks[n][k].size);
            for (u32 j = 0; j < std::min(d.blocks[n][k].size / 4, 128u); j++) fprintf(g_tell, "%s%.4g", j % 4 ? " " : " | ", v[j]);
            fputc('\n', g_tell);
        }
        for (u32 k = 0; k < 16 && all; k++) if (d.buffer_mask >> k & 1) {
            const u32 *v = g->resource + (RES_FETCH + k) * 7;
            fprintf(g_tell, "    buffer %u at %08x, %u of %u by %u:", k, v[0], d.buffers[k].size, v[1] + 1, d.buffers[k].stride);
            for (u32 j = 0; j < std::min(d.buffers[k].size / 4, 24u); j++) fprintf(g_tell, " %.4g", ((const float *)d.buffers[k].at.data)[j]);
            fputc('\n', g_tell);
        }
        if (d.index_size && all) { fprintf(g_tell, "    indices at %08x, first %u:", indices, first); for (u32 j = 0; j < std::min(12u, d.count); j++) fprintf(g_tell, " %u", d.index_size == 2 ? ((const u16 *)d.indices.data)[j] : ((const u32 *)d.indices.data)[j]); fputc('\n', g_tell); }
    }
    g_painter->draw(d);
}

// ---- packets
Chip::Target target(const b32 *p) {
    Chip::Target t;
    t.s.dim = p[0], t.s.width = p[1], t.s.height = p[2], t.s.depth = std::max(1u, (u32)p[3]), t.s.mips = std::max(1u, (u32)p[4]), t.s.format = p[5], t.s.aa = 0, t.s.mode = p[7];
    t.s.swizzle = p[8] >> 8 & 7, t.s.pitch = p[9], t.s.image = p[10], t.s.mipmaps = p[11], t.mip = p[12], t.slice = p[13], t.slices = p[14], t.on = t.s.image != 0;
    return t;
}
Drawing::To to_draw_on(const Chip::Target &t, bool depth) {
    Pic *p = g_on_pic = target_of(t.s, depth);
    if (p) wrote(p);
    return p ? Drawing::To{p->host, t.mip, t.slice, t.s.format} : Drawing::To{};
}
void clear(const b32 *p) {
    const u32 what = p[0];
    float c[4];
    for (u32 k = 0; k < 4; k++) c[k] = std::bit_cast<float>((u32)p[1 + k]);
    Drawing::To color{}, depth{};
    bool needed = !g_without;
    if (what & 4) color = to_draw_on(target(p + 7), false), needed = needed || (g_on_pic && !only_there(g_on_pic));
    if (what & 3) depth = to_draw_on(target(p + 22), true), needed = needed || (g_on_pic && !only_there(g_on_pic));
    if (!needed) return;
    g_painter->clear(color, depth, (color.picture ? 4 : 0) | (depth.picture ? what & 3 : 0), c, std::bit_cast<float>((u32)p[5]), p[6]);
}
std::pair<u32, u32> copy_in_memory(const Chip::Target &a, const Chip::Target &b) {  // where to, and how much
    Level l[14], m[14];
    levels_of(a.s, l), levels_of(b.s, m);
    const Level &s = l[std::min(13u, a.mip)], &t = m[std::min(13u, b.mip)];
    const u32 bytes = format_bits(a.s.format) / 8;
    if (format_bits(b.s.format) / 8 != bytes) return say_once("a copy between two kinds"), std::pair{0u, 0u};
    std::vector<u8> rows((size_t)std::max(s.width, t.width) * std::max(s.height, t.height) * bytes);
    const u32 stride = std::max(s.width, t.width) * bytes, to0 = b.mip ? b.s.mipmaps + t.at : b.s.image;
    untile(a.s, s, a.slice, g_mem + (a.mip ? a.s.mipmaps + s.at : a.s.image), rows.data(), stride), tile(b.s, t, b.slice, rows.data(), stride, g_mem + to0);
    return {to0, t.size};
}
void copy(const b32 *p) {
    const Chip::Target a = target(p + 2), b = target(p + 17);
    if (static const bool tell = getenv("COPIES"); tell) LOG("[copy] %08x %ux%ux%u format %03x mode %u /%u/%u to %08x %ux%ux%u format %03x mode %u /%u/%u\n", a.s.image, a.s.width, a.s.height, a.s.depth, a.s.format, a.s.mode, a.mip, a.slice,
                                                              b.s.image, b.s.width, b.s.height, b.s.depth, b.s.format, b.s.mode, b.mip, b.slice);
    if (!a.s.image || !b.s.image) return;
    // in memory when neither's been drawn: it's only another place, or another order
    Pic *from = nullptr;
    for (auto [x, y] = g_pic_at.equal_range(a.s.image); x != y; ++x) if (Pic *q = x->second; q->drawn && !q->stale && q->s.width == a.s.width && q->s.height == a.s.height) from = q;
    if (!from) {
        const auto [at0, size] = copy_in_memory(a, b);
        if (size) gpu_here(1, at0, size);
        return;
    }
    if (!g_painter) return;
    const Drawing::To x{from->host, a.mip, a.slice, a.s.format}, y = to_draw_on(b, p[1]);
    if (y.picture) reads(from, g_on_pic);
    if (y.picture && (!g_without || !only_there(g_on_pic))) g_painter->copy(x, y, std::max(1u, a.s.width >> a.mip), std::max(1u, a.s.height >> a.mip), std::max(1u, b.s.width >> b.mip), std::max(1u, b.s.height >> b.mip));
}
void run(u32 list, u32 words, u32 deep) {
    const b32 *p = at<b32>(list), *const end = p + words;
    while (p < end) {
        const u32 h = *p++;
        if (h >> 30 == 2 || !h) continue;  // (what fills a list up to a round size)
        const u32 op = h >> 8 & 255, n = (h >> 16 & 0x3FFF) + 1;
        if (h >> 30 != 3 || p + n > end) { LOG("[chip] what isn't a packet: %08x at %08x\n", h, ea(p - 1)); return; }
        const auto fill = [&](u32 *to, u32 most) { for (u32 k = 1, at0 = p[0]; k < n; k++, at0++) if (at0 < most) to[at0] = p[k]; };
        switch (op) {
            case PK_SET_CONTEXT: fill(g->context, 0x400); break;
            case PK_SET_CONST: fill(g->constant, 0x800); break;
            case PK_SET_RESOURCE: fill(g->resource, 0x200 * 7); break;
            case PK_SET_SAMPLER: fill(g->sampler, 162); break;
            case PK_SET_LOOP: fill(g->loop, 96), g_loops_new = true; break;
            case PK_BORDER: if (p[0] < 54) for (u32 k = 0; k < 4; k++) g->border[p[0] / 18][p[0] % 18][k] = std::bit_cast<float>((u32)p[1 + k]); break;
            case PK_CALL: if (deep < 8) run(p[0], p[1], deep + 1); break;
            case PK_NOTHING: break;
            case PK_STATE: {
                const u32 which = p[0];
                g_loops_new = true;
                if (!which) { if (g != &g_loose) g_loose = *g, g = &g_loose; break; }
                auto &c = g_contexts[which];
                if (!c || p[1]) c = std::make_unique<Chip>();
                g = c.get();
                break;
            }
            case PK_COLOR: if (p[0] < 8) g->color[p[0]] = target(p + 1); break;
            case PK_DEPTH: g->depth = target(p + 1); break;
            case PK_CLEAR:
                if (g_tell) fprintf(g_tell, "clear %u: colour %08x/%u depth %08x/%u with %g %g %g %g, %g\n", (u32)p[0], (u32)p[17], (u32)p[20], (u32)p[32], (u32)p[35], std::bit_cast<float>((u32)p[1]), std::bit_cast<float>((u32)p[2]), std::bit_cast<float>((u32)p[3]), std::bit_cast<float>((u32)p[4]), std::bit_cast<float>((u32)p[5]));
                if (g_painter) clear(p);
                break;
            case PK_COPY: if (g_tell) fprintf(g_tell, "copy %08x/%u/%u to %08x/%u/%u\n", (u32)p[12], (u32)p[14], (u32)p[15], (u32)p[27], (u32)p[29], (u32)p[30]); copy(p); break;
            case PK_SCAN: if (g_painter) {
                const Chip::Target t = target(p + 1);
                const u32 which = p[0] == 4;
                g_on_pic = target_of(t.s, false);
                if (g_on_pic && !(g_without == which + 1 && only_there(g_on_pic))) g_shown[which] = g_on_pic, g_painter->scan(which, {g_on_pic->host, t.mip, t.slice, t.s.format}, t.s.width, t.s.height, p[16]);
                break;
            }
            break;
            case PK_SWAP: if (g_tell) fprintf(g_tell, "---- a picture's done\n"); if (g_painter) g_painter->less = g_without != 0, g_painter->swap(), choose_screens(), g_frame++, tidy(), tidy_kept(); break;
            case PK_DRAW: draw(p[0], p[1], p[2], p[3], p[4], p[5]); break;
            case PK_STREAM: if (p[0] < 4) g_streams[p[0]] = {p[2], p[1], p[3], g_streams[p[0]].filled}; break;
            case PK_STREAM_AT: if (p[0] < 4) g_streams[p[0]].filled = p[2] || !p[1] ? 0 : (u32)*at<b32>(p[1]); break;
            case PK_STREAM_KEEP: if (p[0] < 4 && p[1]) *at<b32>(p[1]) = g_streams[p[0]].filled; break;
            case PK_TIME: *at<b64>(p[0]) = g_gpu_time(); break;
            default: LOG("[chip] a packet of the kind %02x\n", op);
        }
        p += n;
    }
}
}  // namespace

void gpu_changed(u32 at0, u32 size);
// Of rows one after another in a way that the chip doesn't know (mode 16), a copy is the processor's work and it's done when the call's back: programs read it at once
void gpu_copy_now(const b32 *p) {
    const Chip::Target a = target(p + 2), b = target(p + 17);
    if (!a.s.image || !b.s.image) return;
    if (const auto [at0, size] = copy_in_memory(a, b); size) gpu_changed(at0, size);
}

void gpu_state(FILE *f, bool save) {
    static_assert(std::is_trivially_copyable_v<Chip>);
    u32 n = (u32)g_contexts.size(), now0 = 0;
    for (const auto &[a, c] : g_contexts) if (c.get() == g) now0 = a;
    const auto word = [&](u32 &v) { if (save) fwrite(&v, 4, 1, f); else if (fread(&v, 4, 1, f) != 1) v = 0; };
    const auto chip = [&](Chip &c) { if (save) fwrite(&c, sizeof c, 1, f); else if (fread(&c, sizeof c, 1, f) != 1) LOG("[chip] what was kept isn't whole\n"); };
    word(n), word(now0), chip(g_loose);
    if (save) for (auto &[a, c] : g_contexts) { u32 at0 = a; word(at0), chip(*c); }
    else {
        for (; n; n--) { u32 at0; word(at0), chip(*(g_contexts[at0] = std::make_unique<Chip>())); }
        g = now0 ? g_contexts[now0].get() : &g_loose, g_loops_new = true;
        for (u32 &p : g_page) p = 1;
    }
}
std::vector<Drawn> drawn_now() {
    std::vector<Drawn> v;
    for (const auto &p : g_pics) if (p->drawn && p->used + 3 > g_frame) v.push_back({p->host, p->s.image, p->s.width, p->s.height, p->s.depth, p->s.format, p->s.is_depth});
    return v;
}
#ifndef __SWITCH__  // (more than one of the program's processors may have something to say. The console's sees to that itself)
static std::atomic_flag g_saying;
struct Saying { Saying() { while (g_saying.test_and_set(std::memory_order_acquire)) {} } ~Saying() { g_saying.clear(std::memory_order_release); } };
#else
struct Saying { Saying() {} };
#endif
void gpu_run(u32 list, u32 words) { const Saying one; g_gpu_elsewhere ? g_gpu_elsewhere(0, list, words) : gpu_here(0, list, words); }
void gpu_changed(u32 at0, u32 size) { const Saying one; g_gpu_elsewhere ? g_gpu_elsewhere(1, at0, size) : gpu_here(1, at0, size); }
void gpu_here(u32 what, u32 at0, u32 size) {
    if (!what) return run(at0, size, 0), g_chip_done.fetch_add(1, std::memory_order_release), void();
    if (!size) return;  // (they do ask for none: it isn't all of the memory)
    g_change++;
    const u64 end = std::min<u64>((u64)at0 + size - 1, 0xFFFFFFFF);
    for (u64 p = at0 >> PAGE; p <= end >> PAGE; p++) g_page[p] = g_change;
}
void gpu_field(u32) {}
