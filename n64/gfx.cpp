// The programs for the coprocessor that draw: lists of commands for a microcode, which transforms vertices, lights them and gives triangles to the drawing chip.
// Every game has one of a few kinds, told by what it says of itself in its data. Nothing of the microcode's own is run: each command is done here at once.
#include "gfx.h"

#include <algorithm>
#include <cmath>

#include "../src/gx/gx.h"
#include "../src/gx/render.h"
#include "rdp.h"

namespace n64 {
namespace {
enum Kind : u8 { UNKNOWN, FAST, EX, EX2, SPRITES, SPRITES2 };
struct Microcode { u32 code = 0, data = 0; u64 sum = 0; Kind kind = UNKNOWN; bool no_near = false, by_w = false; };

typedef float Mtx[4][4];
constexpr Mtx k_one = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
void mul(Mtx to, const Mtx a, const Mtx b) {
    Mtx r;
    for (u32 i = 0; i < 4; i++) for (u32 j = 0; j < 4; j++) r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
    memcpy(to, r, sizeof r);
}
// What geometry mode says, where each kind has it
enum : u32 { M_DEPTH = 1, M_TEXTURE = 2, M_SHADE = 4, M_FOG = 0x10000, M_LIGHT = 0x20000, M_GEN = 0x40000, M_GEN_LINEAR = 0x80000, M_POINTS = 0x400000 };
}  // namespace

struct Gfx::Lists {
    Lists(Machine &m_, System &s) : m(m_), rdp(m_, s), g(rdp.g) { memcpy(stack[0], k_one, sizeof k_one), memcpy(projection, k_one, sizeof k_one); }
    Machine &m;
    Rdp rdp;
    Gx &g;
    Microcode is;
    std::vector<Microcode> seen;
    u32 segment[16]{};
    u32 at(u32 a) const { return (segment[a >> 24 & 15] + (a & 0xFFFFFF)) & 0xFFFFFF; }
    const u8 *ram(u32 a, u32 n) const { static const u8 none[4096]{}; return a + n <= RAM ? m.ram + a : none; }

    bool know(u32 code, u32 data);
    u32 run(u32 from);
    bool special(u32 op, u32 w0, u32 w1);

    // ---- matrices
    Mtx stack[32], projection, forced, whole, split;
    u32 depth = 0;
    bool moved = true, is_forced = false, splits = false;
    float view[3][4]{}, place_rows[3][4]{};
    u32 place = 0;
    void matrix(u32 a, bool proj, bool load, bool push);
    void pop(u32 n) { depth -= std::min(depth, n), moved = true; }
    void read_matrix(Mtx to, u32 a) const;
    void apart(const Mtx p);
    void prepare();

    // ---- vertices
    Vertex v[256];
    u32 mode = 0, many = 0;
    struct Light { float color[3]{}; u8 kc = 0, kl = 0, kq = 0; float way[3]{}, where[3]{}; } lights[14];
    float looks[2][3] = {{1, 0, 0}, {0, 1, 0}};
    float turned[14][3]{}, looked[2][3]{};
    bool lit = false;
    void light_at(Light &l, const u8 *p);
    void turn(const float *way, float *to) const;
    void ready_lights();
    float fog_by = 0, fog_from = 0, scale[2]{1, 1};
    bool texture = false;
    u32 tile = 0, levels = 0;
    float port[6]{160, 120, 0.5f, 160, 120, 0.5f};
    void viewport(u32 a);
    void vertices(u32 a, u32 n, u32 to);
    void change(u32 k, u32 where, u32 w);
    bool none_seen(u32 a, u32 b) const;
    void look();
    bool looks_other = true;
    u32 triangles = 0, loaded = 0, commands = 0;
    void tri(u32 a, u32 b, u32 c) { if (looks_other) look(); triangles++, rdp.triangle(v[a & 255], v[b & 255], v[c & 255]); }

    // ---- words and memory
    void move_word(u32 index, u32 offset, u32 w);
    void move_memory(u32 what, u32 offset, u32 a, u32 n);
    void geometry(u32 keep, u32 set) { mode = (mode & keep) | set, looks_other = true; }
    void set_texture(u32 w0, u32 w1, bool on) {
        texture = on, tile = w0 >> 8 & 7, levels = w0 >> 11 & 7, looks_other = true;
        for (u32 k = 0; k < 2; k++) { const u32 x = w1 >> (k ? 0 : 16) & 0xFFFF; scale[k] = x == 0xFFFF ? 1 : x / 65536.0f; }
    }

    // ---- sprites
    u32 flags[4]{};
    float turns[4] = {1, 0, 0, 1}, moves[2]{}, base[2]{1, 1};
    void load_sprite(u32 a);
    void sprite(u32 a, u32 how);  // 0: as it's said, 1: put where the matrix says, 2: turned by it too
    void background(u32 a, bool scaled);

    std::vector<u32> half;
    u32 raw[44]{}, raw_n = 0, raw_next = 0;  // a command of the chip's own given word by word, one in each of the list's: where the next has to be
    void to_chip(u32 w) { raw[raw_n++] = w; if (raw_n >= Rdp::words(raw[0] >> 24)) raw_n = 0, rdp.command(raw); }
};

bool Gfx::Lists::know(u32 code, u32 data) {
    u64 sum = 0;
    for (u32 k = 0; k < 256; k += 8) { u64 x; memcpy(&x, ram(data + 8 * k, 8), 8), sum = (sum ^ x) * 0xFF51AFD7ED558CCDull, sum ^= sum >> 32; }
    if (is.code == code && is.data == data && is.sum == sum) return is.kind;
    for (const Microcode &x : seen) if (x.code == code && x.data == data && x.sum == sum) return is = x, is.kind;
    Microcode n{code, data, sum};
    std::string says;
    const u8 *const p = ram(data, 0x900);
    for (u32 k = 0; k < 0x800 && says.empty(); k++) if (!memcmp(p + k, "RSP", 3)) for (u32 j = k; p[j] >= 32 && p[j] < 127 && says.size() < 90; j++) says += (char)p[j];
    const auto has = [&](const char *t) { return says.find(t) != says.npos; };
    const bool second = has("fifo 2.") || has("xbus 2.") || has("dram 2.") || has(" 2.0") || has("ZEX");
    if (has("SW Version")) n.kind = FAST;
    else if (has("S2DEX")) n.kind = second ? SPRITES2 : SPRITES;
    else if (has("Gfx ucode")) n.kind = second ? EX2 : EX;
    n.no_near = has(".NoN"), n.by_w = has("ZEX");
    LOG("[n64] microcode \"%s\": %s\n", says.c_str(), n.kind == FAST ? "fast" : n.kind == EX ? "ex" : n.kind == EX2 ? "ex2" : n.kind == SPRITES ? "sprites" : n.kind == SPRITES2 ? "sprites 2" : "unknown");
    return seen.push_back(n), is = n, is.kind;
}

// ---- matrices. Those of the console have a row for each axis of what's turned, and a vertex is a row before them
void Gfx::Lists::read_matrix(Mtx to, u32 a) const {
    const u8 *const p = ram(a, 64);
    for (u32 k = 0; k < 16; k++) to[k / 4][k % 4] = (s32)(be16(p + 2 * k) << 16 | be16(p + 32 + 2 * k)) / 65536.0f;
}
void Gfx::Lists::matrix(u32 a, bool proj, bool load, bool push) {
    Mtx x;
    read_matrix(x, a), moved = true, is_forced = false;
    if (proj) { if (load) memcpy(projection, x, sizeof x); else mul(projection, x, projection); return; }
    if (push && depth + 1 < std::size(stack)) memcpy(stack[depth + 1], stack[depth], sizeof x), depth++;
    if (load) memcpy(stack[depth], x, sizeof x); else mul(stack[depth], x, stack[depth]);
}
// A projection, which may have the camera's place in it, as the other chip has them: a matrix that only moves and turns, and the few numbers that make a picture
void Gfx::Lists::apart(const Mtx p) {
    if (splits && !memcmp(p, split, sizeof split)) return;
    memcpy(split, p, sizeof split), splits = true, rdp.stale = true;
    const float r[4][4] = {{p[0][0], p[1][0], p[2][0], p[3][0]}, {p[0][1], p[1][1], p[2][1], p[3][1]}, {p[0][2], p[1][2], p[2][2], p[3][2]}, {p[0][3], p[1][3], p[2][3], p[3][3]}};
    const auto dot = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    float *const to = rdp.look.proj;
    const float s = std::sqrt(dot(r[3], r[3]));
    if ((rdp.look.flat = s < 1e-6f)) {
        const float c = r[3][3] ? r[3][3] : 1;
        for (u32 k = 0; k < 3; k++) {
            const float n = std::sqrt(dot(r[k], r[k]));
            for (u32 j = 0; j < 3; j++) view[k][j] = n > 0 ? r[k][j] / n : j == k;
            view[k][3] = 0;
            to[2 * k] = (k == 2 ? n / 2 : n) / c, to[2 * k + 1] = k == 2 ? (r[2][3] / c - 1) / 2 : r[k][3] / c;
        }
        return;
    }
    const float n[3] = {r[3][0] / s, r[3][1] / s, r[3][2] / s}, far = r[3][3] / s;
    for (u32 k = 0; k < 2; k++) {
        const float b = dot(r[k], n), x[3] = {r[k][0] - b * n[0], r[k][1] - b * n[1], r[k][2] - b * n[2]}, a = std::max(std::sqrt(dot(x, x)), 1e-9f);
        for (u32 j = 0; j < 3; j++) view[k][j] = x[j] / a;
        view[k][3] = (r[k][3] - b * far) / a, to[2 * k] = a / s, to[2 * k + 1] = -b / s;
    }
    const float d = dot(r[2], n), e = r[2][3] - d * far;
    for (u32 j = 0; j < 3; j++) view[2][j] = -n[j];
    view[2][3] = -far, to[4] = (s - d) / 2 / s, to[5] = e / 2 / s;
}
void Gfx::Lists::prepare() {
    if (!moved) return;
    moved = lit = false;
    const Mtx &now = stack[depth];
    const bool plain = !is_forced && !now[0][3] && !now[1][3] && !now[2][3] && now[3][3] == 1;
    if (is_forced) memcpy(whole, forced, sizeof whole); else mul(whole, now, projection);
    if (plain) {
        apart(projection);
        for (u32 r = 0; r < 3; r++) for (u32 i = 0; i < 4; i++) place_rows[r][i] = view[r][0] * now[i][0] + view[r][1] * now[i][1] + view[r][2] * now[i][2] + (i == 3 ? view[r][3] : 0);
    } else apart(whole), memcpy(place_rows, view, sizeof view);
    place = rdp.place(place_rows);
}
void Gfx::Lists::viewport(u32 a) {
    const u8 *const p = ram(a, 16);
    for (u32 k = 0; k < 2; k++) port[k] = (s16)be16(p + 2 * k) / 4.0f, port[3 + k] = (s16)be16(p + 8 + 2 * k) / 4.0f;
    port[2] = (s16)be16(p + 4) / 1023.0f, port[5] = (s16)be16(p + 12) / 1023.0f;
}

// ---- lights
void Gfx::Lists::light_at(Light &l, const u8 *p) {
    for (u32 k = 0; k < 3; k++) l.color[k] = p[k], l.way[k] = (s8)p[8 + k] / 127.0f, l.where[k] = (s16)be16(p + 8 + 2 * k);
    l.kc = p[3], l.kl = p[7], l.kq = p[14], lit = false;
}
void Gfx::Lists::turn(const float *way, float *to) const {
    const Mtx &now = stack[depth];
    float n = 0;
    for (u32 i = 0; i < 3; i++) to[i] = now[i][0] * way[0] + now[i][1] * way[1] + now[i][2] * way[2], n += to[i] * to[i];
    n = n > 0 ? 1 / std::sqrt(n) : 0;
    for (u32 i = 0; i < 3; i++) to[i] *= n;
}
void Gfx::Lists::ready_lights() {
    lit = true;
    for (u32 k = 0; k < many; k++) turn(lights[k].way, turned[k]);
    for (u32 k = 0; k < 2; k++) turn(looks[k], looked[k]);
}

// ---- vertices
void Gfx::Lists::vertices(u32 a, u32 n, u32 to) {
    if (to + n > std::size(v)) return;
    prepare();
    if (rdp.look.scale[0] != port[0] || rdp.look.scale[1] != -port[1] || rdp.look.scale[2] != port[2] || memcmp(rdp.look.middle, port + 3, 12))
        rdp.look.scale[0] = port[0], rdp.look.scale[1] = -port[1], rdp.look.scale[2] = port[2], memcpy(rdp.look.middle, port + 3, 12), rdp.stale = true;
    const bool light = mode & M_LIGHT, fog = mode & M_FOG, gen = light && mode & M_GEN, points = light && is.by_w && mode & M_POINTS;
    if (light && !lit) ready_lights();
    const u8 *p = ram(a, 16 * n);
    loaded += n;
    if (g_tell & 16) {
        LOG("    vertices: %u to %u, first %d %d %d of color %08x, mode %x, depth %u; whole", n, to, (s16)be16(p), (s16)be16(p + 2), (s16)be16(p + 4), be32(p + 12), mode, depth);
        for (const auto &r : whole) LOG(" (%.3g %.3g %.3g %.3g)", r[0], r[1], r[2], r[3]);
        LOG("; seen as");
        for (const auto &r : place_rows) LOG(" (%.3g %.3g %.3g %.3g)", r[0], r[1], r[2], r[3]);
        LOG("; by %.3g %.3g %.3g %.3g %.3g %.3g, flat %d; port %g %g %g %g %g %g\n", rdp.look.proj[0], rdp.look.proj[1], rdp.look.proj[2], rdp.look.proj[3], rdp.look.proj[4], rdp.look.proj[5], rdp.look.flat, port[0], port[1], port[2], port[3], port[4], port[5]);
    }
    for (Vertex *o = v + to; n--; p += 16, o++) {
        o->batch = 0, o->place = place;
        for (u32 k = 0; k < 3; k++) o->at[k] = (s16)be16(p + 2 * k);
        float *const c = o->clip;
        for (u32 k = 0; k < 4; k++) c[k] = o->at[0] * whole[0][k] + o->at[1] * whole[1][k] + o->at[2] * whole[2][k] + whole[3][k];
        const float w = 2 * c[3];
        o->out = (c[0] < -w) | (c[0] > w) << 1 | (c[1] < -w) << 2 | (c[1] > w) << 3 | (!is.no_near && c[2] < -c[3]) << 4 | (c[2] > c[3]) << 5;
        o->s = (s16)be16(p + 8) / 32.0f * scale[0], o->t = (s16)be16(p + 10) / 32.0f * scale[1];
        if (light) {
            const float q[3] = {(s8)p[12] / 127.0f, (s8)p[13] / 127.0f, (s8)p[14] / 127.0f};
            const auto along = [&](const float *d) { return q[0] * d[0] + q[1] * d[1] + q[2] * d[2]; };
            float col[3] = {lights[many].color[0], lights[many].color[1], lights[many].color[2]};
            for (u32 k = 0; k < many; k++) {
                const Light &l = lights[k];
                float by;
                if (points && l.kc) {  // (one that's somewhere, and is seen less from farther)
                    const Mtx &now = stack[depth];
                    float far[3], is_far = 0, way[3];
                    for (u32 j = 0; j < 3; j++) far[j] = l.where[j] - (o->at[0] * now[0][j] + o->at[1] * now[1][j] + o->at[2] * now[2][j] + now[3][j]), is_far += far[j] * far[j];
                    turn(far, way);
                    by = along(way) / (l.kc / 8.0f + l.kl * std::sqrt(is_far) / 262140.0f + l.kq * is_far / 65535.0f);
                } else by = along(turned[k]);
                if (by > 0) for (u32 j = 0; j < 3; j++) col[j] += by * l.color[j];
            }
            for (u32 j = 0; j < 3; j++) o->color[j] = (u8)std::min(col[j], 255.0f);
            o->color[3] = p[15];
            if (gen) {
                const float x = along(looked[0]), y = along(looked[1]);
                const auto turn_of = [&](float d) { d = std::clamp(d, -1.0f, 1.0f); return mode & M_GEN_LINEAR ? std::acos(-d) / 3.14159265f : (d + 1) / 2; };
                o->s = turn_of(x) * 1024 * scale[0], o->t = turn_of(y) * 1024 * scale[1];
            }
        } else memcpy(o->color, p + 12, 4);
        if (fog) o->color[3] = c[3] > 0 ? (u8)std::clamp(c[2] / c[3] * fog_by + fog_from, 0.0f, 255.0f) : 0;
    }
}
void Gfx::Lists::change(u32 k, u32 where, u32 w) {
    Vertex &o = v[k & 255];
    o.batch = 0;
    switch (where) {
        case 0x10: for (u32 j = 0; j < 4; j++) o.color[j] = w >> (24 - 8 * j); break;
        case 0x14: o.s = (s16)(w >> 16) / 32.0f, o.t = (s16)w / 32.0f; break;
        case 0x18: {  // where it is on the screen: a place that is seen there
            const auto &l = rdp.look;
            const float x = ((s16)(w >> 16) / 4.0f - l.middle[0]) / l.scale[0], y = ((s16)w / 4.0f - l.middle[1]) / l.scale[1];
            const float z = l.flat ? 0 : -(o.clip[3] > 0 ? o.clip[3] : 1);
            o.at[0] = l.flat ? (x - l.proj[1]) / l.proj[0] : (x * -z - l.proj[1] * z) / l.proj[0], o.at[1] = l.flat ? (y - l.proj[3]) / l.proj[2] : (y * -z - l.proj[3] * z) / l.proj[2], o.at[2] = z;
            o.place = 0, o.out = 0;
            break;
        }
    }
}
bool Gfx::Lists::none_seen(u32 a, u32 b) const {
    u32 all = ~0u;
    for (u32 k = a; k <= b && k < std::size(v); k++) all &= v[k].out;
    return all;
}
void Gfx::Lists::look() {
    looks_other = false;
    Rdp::Look l = rdp.look;
    const bool two = is.kind == EX2;
    l.cull = (mode >> (two ? 9 : 12) & 1) | (mode >> (two ? 10 : 13) & 1) << 1;  // (what's in front of one of these chips is behind for the other)
    l.depth = mode & M_DEPTH, l.shade = mode & M_SHADE, l.smooth = mode & (two ? 0x200000 : 0x200), l.textured = texture, l.tile = tile, l.levels = levels, l.clamps = is.no_near;
    if (memcmp(&l, &rdp.look, sizeof l)) rdp.look = l, rdp.stale = true;
}

// ---- words and memory of the coprocessor's
void Gfx::Lists::move_word(u32 index, u32 offset, u32 w) {
    switch (index) {
        case 2: many = std::min(is.kind == EX2 ? w / 24 : (w - 0x80000000) / 32 - 1, 12u), lit = false; break;
        case 6: segment[offset >> 2 & 15] = w & 0xFFFFFF; break;
        case 8: fog_by = (s16)(w >> 16), fog_from = (s16)w; break;
        case 0xA: {
            const u32 each = is.kind == EX2 ? 24 : 32;
            if (offset / each < std::size(lights) && !(offset % each)) for (u32 k = 0; k < 3; k++) lights[offset / each].color[k] = w >> (24 - 8 * k) & 255;
            break;
        }
        case 0xC: if (is.kind != EX2) change(offset / 40, offset % 40, w); else if (!w) is_forced = false, moved = true; break;
    }
}
void Gfx::Lists::move_memory(u32 what, u32 offset, u32 a, u32 n) {
    const auto see = [&](u32 k) { const u8 *const p = ram(a, 16); for (u32 j = 0; j < 3; j++) looks[k][j] = (s8)p[8 + j] / 127.0f; lit = false; };
    if (is.kind == EX2) {
        if (what == 8) viewport(a);
        else if (what == 10) {
            if (offset < 48) see(offset / 24);
            else if ((offset - 48) / 24 < std::size(lights)) light_at(lights[(offset - 48) / 24], ram(a, 16));
        } else if (what == 14 && n >= 64) read_matrix(forced, a), is_forced = moved = true;
        return;
    }
    if (what == 0x80) viewport(a);
    else if (what == 0x82) see(1);
    else if (what == 0x84) see(0);
    else if (what >= 0x86 && what <= 0x94) light_at(lights[(what - 0x86) / 2], ram(a, 16));
    else if (what >= 0x98 && what <= 0x9E) {  // (a matrix in four parts, the last of them first)
        static const u8 part[4] = {1, 2, 3, 0};
        const u8 *const p = ram(a, 16);
        static u8 all[64];
        memcpy(all + 16 * part[(what - 0x98) / 2], p, 16);
        if (what == 0x9C) {
            for (u32 k = 0; k < 16; k++) forced[k / 4][k % 4] = (s32)(be16(all + 2 * k) << 16 | be16(all + 32 + 2 * k)) / 65536.0f;
            is_forced = moved = true;
        }
    }
}

// ---- sprites: pictures from the cartridge put on the screen as they are, moved, turned or made larger
void Gfx::Lists::load_sprite(u32 a) {
    const u8 *const p = ram(a, 24);
    const u32 type = be32(p), image = at(be32(p + 4)), to = be16(p + 8), x = be16(p + 10), y = be16(p + 12), id = be16(p + 14) / 4 & 3, flag = be32(p + 16), mask = be32(p + 20);
    if ((flags[id] & mask) == flag) return;
    flags[id] = (flags[id] & ~mask) | flag;
    const auto send = [&](u32 w0, u32 w1) { const u32 w[2] = {w0, w1}; rdp.command(w); };
    if (type == 0x30) send(0xFD100000, image), send(0xF5000000 | (to & 0x1FF), 7 << 24), send(0xF0000000, 7 << 24 | (x & 0x3FF) << 14);
    else if (type == 0x1033) send(0xFD100000, image), send(0xF5100000 | (to & 0x1FF), 7 << 24), send(0xF3000000, 7 << 24 | (((x + 1) * 4 - 1) & 0xFFF) << 12 | (y & 0xFFF));
    else if (type == 0xFC1034) send(0xFD100000 | (x & 0xFFF), image), send(0xF5100000 | ((x + 1) >> 2 & 0x1FF) << 9 | (to & 0x1FF), 7 << 24), send(0xF4000000, 7 << 24 | (x << 2 & 0xFFF) << 12 | (y & 0xFFF));
}
void Gfx::Lists::sprite(u32 a, u32 how) {
    const u8 *const p = ram(a, 24);
    const float x = (s16)be16(p) / 4.0f, y = (s16)be16(p + 8) / 4.0f, sx = std::max(be16(p + 2) / 1024.0f, 1e-4f), sy = std::max(be16(p + 10) / 1024.0f, 1e-4f), w = be16(p + 4) / 32.0f, h = be16(p + 12) / 32.0f;
    const auto send = [&](u32 w0, u32 w1) { const u32 c[2] = {w0, w1}; rdp.command(c); };
    send(0xF5000000 | (p[20] & 7) << 21 | (p[21] & 3) << 19 | (be16(p + 16) & 0x1FF) << 9 | (be16(p + 18) & 0x1FF), (p[22] & 15) << 20 | 2 << 18 | 2 << 8);
    send(0xF2000000, ((u32)std::max(w * 4 - 4, 0.0f) & 0xFFF) << 12 | ((u32)std::max(h * 4 - 4, 0.0f) & 0xFFF));
    const float across[4] = {0, 1, 1, 0}, down[4] = {0, 0, 1, 1};
    float xs[4], ys[4], ss[4], ts[4];
    const bool smooth = rdp.other_h >> 12 & 3;
    for (u32 k = 0; k < 4; k++) {
        const float px = x + across[k] * w / sx, py = y + down[k] * h / sy;
        xs[k] = how == 0 ? px : how == 1 ? px / base[0] + moves[0] : turns[0] * px + turns[1] * py + moves[0];
        ys[k] = how == 0 ? py : how == 1 ? py / base[1] + moves[1] : turns[2] * px + turns[3] * py + moves[1];
        ss[k] = (p[23] & 1 ? 1 - across[k] : across[k]) * w - (smooth ? sx * (how == 1 ? base[0] : 1) / 2 : 0), ts[k] = (p[23] & 16 ? 1 - down[k] : down[k]) * h - (smooth ? sy * (how == 1 ? base[1] : 1) / 2 : 0);
    }
    rdp.sprite(xs, ys, ss, ts, 0);
}
void Gfx::Lists::background(u32 a, bool scaled) {
    const u8 *const p = ram(a, 40);
    const float w = be16(p + 2) / 4.0f, h = be16(p + 10) / 4.0f, x = (s16)be16(p + 4) / 4.0f, y = (s16)be16(p + 12) / 4.0f;
    const float sx = scaled && be16(p + 28) ? be16(p + 28) / 1024.0f : 1, sy = scaled && be16(p + 30) ? be16(p + 30) / 1024.0f : 1;
    const float fw = std::min(be16(p + 6) / 4.0f, w / sx), fh = std::min(be16(p + 14) / 4.0f, h / sy), s = be16(p) / 32.0f, t = be16(p + 8) / 32.0f;
    if (w < 1 || h < 1) return;
    rdp.background(at(be32(p + 16)), w, h, p[22], p[23], be16(p + 24) & 15, x, y, fw, fh, s, t, sx, sy, be16(p + 26) & 1);
}

// ---- the lists
bool Gfx::Lists::special(u32 op, u32 w0, u32 w1) {  // commands of the sprites' microcodes. False: it isn't one of its own
    const bool two = is.kind == SPRITES2;
    const u32 a = at(w1);
    const auto load = [&] { load_sprite(a); };
    enum What { RECT, TURNED, LOAD, LOAD_TURNED, LOAD_RECT, LOAD_RECT_PUT, SCALED, COPY, MODE, RECT_PUT, MOVE, NOT } what = NOT;
    if (two) switch (op) {
        case 1: what = RECT; break; case 2: what = TURNED; break; case 5: what = LOAD; break; case 6: what = LOAD_TURNED; break; case 7: what = LOAD_RECT; break; case 8: what = LOAD_RECT_PUT; break;
        case 9: what = SCALED; break; case 10: what = COPY; break; case 11: what = MODE; break; case 0xDA: what = RECT_PUT; break; case 0xDC: what = MOVE; break;
    } else switch (op) {
        case 1: what = SCALED; break; case 2: what = COPY; break; case 3: what = RECT; break; case 4: what = TURNED; break; case 5: what = MOVE; break; case 0xB1: what = MODE; break; case 0xB2: what = RECT_PUT; break;
        case 0xC1: what = LOAD; break; case 0xC2: what = LOAD_TURNED; break; case 0xC3: what = LOAD_RECT; break; case 0xC4: what = LOAD_RECT_PUT; break;
    }
    switch (what) {
        case RECT: sprite(a, 0); break;
        case RECT_PUT: sprite(a, 1); break;
        case TURNED: sprite(a, 2); break;
        case LOAD: load(); break;
        case LOAD_RECT: load(), sprite(a + 24, 0); break;
        case LOAD_RECT_PUT: load(), sprite(a + 24, 1); break;
        case LOAD_TURNED: load(), sprite(a + 24, 2); break;
        case SCALED: background(a, true); break;
        case COPY: background(a, false); break;
        case MODE: break;
        case MOVE: {
            const bool part = w0 >> 16 & 255;
            const u8 *p = ram(a, 24);
            if (!part) for (u32 k = 0; k < 4; k++, p += 4) turns[k] = (s32)be32(p) / 65536.0f;
            for (u32 k = 0; k < 2; k++) moves[k] = (s16)be16(p + 2 * k) / 4.0f, base[k] = std::max(be16(p + 4 + 2 * k) / 1024.0f, 1e-4f);
            break;
        }
        default: return false;
    }
    return true;
}
u32 Gfx::Lists::run(u32 pc) {
    u32 back[32], deep = 0, half1 = 0;
    commands = triangles = loaded = 0;
    half.clear();
    pc &= 0xFFFFF8;
    const auto call = [&](u32 to, bool comes_back) { if (comes_back && deep < std::size(back)) back[deep++] = pc; pc = to & 0xFFFFF8; };
    for (;; commands++) {
        if (pc + 8 > RAM || commands > 1000000) { LOG("[n64] a list that goes nowhere: %06x\n", pc); break; }
        const u32 w0 = be32(m.ram + pc), w1 = be32(m.ram + pc + 4), op = w0 >> 24;
        pc += 8;
        if (g_tell & 4) LOG("  %06x: %08x %08x\n", pc - 8, w0, w1);
        const bool two = is.kind == EX2 || is.kind == SPRITES2;
        // what the drawing chip does itself, which all of them only hand over
        if (op >= 0xE4 && !(two && op == 0xF1)) {
            if (op == 0xE4 || op == 0xE5) {
                u32 w[4] = {w0, w1, 0, 0};
                const auto is_half = [&](u32 a) { const u32 x = be32(ram(a, 4)); return !(x & 0xFFFFFF) && (two ? x >> 24 == 0xE1 || x >> 24 == 0xF1 : x >> 24 >= 0xB2 && x >> 24 <= 0xB4); };
                if (is_half(pc)) w[2] = be32(ram(pc + 4, 4)), w[3] = be32(ram(pc + 12, 4)), pc += 16;
                else w[2] = be32(ram(pc, 4)), w[3] = be32(ram(pc + 4, 4)), pc += 8;
                rdp.command(w);
            } else { const u32 w[2] = {w0, op >= 0xFD ? at(w1) : w1}; rdp.command(w); }
            continue;
        }
        if ((is.kind == SPRITES || is.kind == SPRITES2) && special(op, w0, w1)) continue;
        if (two) {
            switch (op) {
                case 0x01: if (const u32 n = w0 >> 12 & 255, end = w0 >> 1 & 127; n && n <= end) vertices(at(w1), n, end - n); break;
                case 0x02: change((w0 & 0xFFFF) / 2, w0 >> 16 & 255, w1); break;
                case 0x03: if (none_seen((w0 & 0xFFFF) / 2, (w1 & 0xFFFF) / 2)) { if (!deep) goto over; pc = back[--deep]; } break;
                case 0x04: {
                    const Vertex &o = v[(w0 & 0xFFF) / 2 & 255];
                    const float z = o.clip[3] > 0 ? (o.clip[2] / o.clip[3] * port[2] + port[5]) * 1023 * 65536 : 0;
                    if (is.by_w ? o.clip[3] <= (float)(s32)w1 : z <= (float)(s32)w1) call(at(half1), false);
                    break;
                }
                case 0x05: tri(w0 >> 17 & 127, w0 >> 9 & 127, w0 >> 1 & 127); break;
                case 0x06: case 0x07: tri(w0 >> 17 & 127, w0 >> 9 & 127, w0 >> 1 & 127), tri(w1 >> 17 & 127, w1 >> 9 & 127, w1 >> 1 & 127); break;
                case 0xD7: set_texture(w0, w1, w0 >> 1 & 127); break;
                case 0xD8: pop(w1 / 64); break;
                case 0xD9: geometry(w0 & 0xFFFFFF, w1); break;
                case 0xDA: matrix(at(w1), w0 & 4, w0 & 2, !(w0 & 1)); break;
                case 0xDB: move_word(w0 >> 16 & 255, w0 & 0xFFFF, w1); break;
                case 0xDC: move_memory(w0 & 255, (w0 >> 8 & 255) * 8, at(w1), ((w0 >> 19 & 31) + 1) * 8); break;
                case 0xDD: know(at(w1), at(half1)), looks_other = true; break;
                case 0xDE: call(at(w1), !(w0 >> 16 & 255)); break;
                case 0xDF: if (!deep) goto over; pc = back[--deep]; break;
                case 0xE1: half1 = w1; break;
                case 0xE2: case 0xE3: {
                    const u32 n = (w0 & 255) + 1, sh = 32 - std::min(32u, (w0 >> 8 & 255) + n);
                    rdp.other_mode(op == 0xE3, (n >= 32 ? ~0u : (1u << n) - 1) << sh, w1);
                    break;
                }
            }
            continue;
        }
        const u32 each = is.kind == FAST ? 10 : 2;
        switch (op) {
            case 0x01: matrix(at(w1), w0 >> 16 & 1, w0 >> 17 & 1, w0 >> 18 & 1); break;
            case 0x03: move_memory(w0 >> 16 & 255, 0, at(w1), 16); break;
            case 0x04:
                if (is.kind == FAST) vertices(at(w1), (w0 >> 20 & 15) + 1, w0 >> 16 & 15);
                else if (const u32 n = w0 >> 10 & 63) vertices(at(w1), n, w0 >> 17 & 127);
                break;
            case 0x06: call(at(w1), !(w0 >> 16 & 255)); break;
            case 0xAF: if (is.kind != FAST) know(at(w1), at(half1)), looks_other = true; break;
            case 0xB0: {
                if (is.kind == FAST) break;
                const Vertex &o = v[(w0 & 0xFFF) / 2 & 255];
                const float z = o.clip[3] > 0 ? (o.clip[2] / o.clip[3] * port[2] + port[5]) * 1023 * 65536 : 0;
                if (z <= (float)(s32)w1) call(at(half1), false);
                break;
            }
            case 0xB1:
                if (is.kind == FAST) { for (u32 k = 0; k < 4; k++) if (const u32 a = w1 >> 8 * k & 15, b = w1 >> (8 * k + 4) & 15, c = w0 >> 4 * k & 15; a | b | c) tri(a, b, c); }
                else tri(w0 >> 17 & 127, w0 >> 9 & 127, w0 >> 1 & 127), tri(w1 >> 17 & 127, w1 >> 9 & 127, w1 >> 1 & 127);
                break;
            case 0xB2:
                if (is.kind == FAST) { if (raw_n && raw_next == pc) to_chip(w1), raw_next += 8; }
                else change((w0 & 0xFFFF) / 2, w0 >> 16 & 255, w1);
                break;
            case 0xB3: if (raw_n && raw_next == pc) to_chip(w1), raw_next += 8; break;
            case 0xB4:
                half1 = w1;
                if (raw_n && raw_next == pc) to_chip(w1), raw_next += 8;
                else if (w1 >> 24 >= 0xC8 && w1 >> 24 < 0xD0) raw_n = 0, to_chip(w1), raw_next = pc + 8;  // (a triangle of the chip's own)
                break;
            case 0xB5: if (is.kind != FAST) { const u32 a = w1 >> 17 & 127, b = w1 >> 9 & 127, c = w1 >> 1 & 127, d = w1 >> 25 & 127; tri(a, b, c), tri(a, c, d); } break;
            case 0xB6: geometry(~w1, 0); break;
            case 0xB7: geometry(~0u, w1); break;
            case 0xB8: if (!deep) goto over; pc = back[--deep]; break;
            case 0xB9: case 0xBA: { const u32 n = w0 & 255, sh = w0 >> 8 & 31; rdp.other_mode(op == 0xBA, (n >= 32 ? ~0u : (1u << n) - 1) << sh, w1); break; }
            case 0xBB: set_texture(w0, w1, w0 & 255); break;
            case 0xBC: move_word(w0 & 255, w0 >> 8 & 0xFFFF, w1); break;
            case 0xBD: pop(1); break;
            case 0xBE: {
                const u32 a = (w0 & 0xFFFF) / (4 * each), b = (w1 & 0xFFFF) / (4 * each);
                if (is.kind == FAST ? b && none_seen(a, b - 1) : none_seen((w0 & 0xFFFF) / 2, (w1 & 0xFFFF) / 2)) { if (!deep) goto over; pc = back[--deep]; }
                break;
            }
            case 0xBF: {
                const u32 a = (w1 >> 16 & 255) / each, b = (w1 >> 8 & 255) / each, c = (w1 & 255) / each, first = is.kind == FAST ? w1 >> 24 : 0;
                if (first == 1) tri(b, c, a); else if (first == 2) tri(c, a, b); else tri(a, b, c);
                break;
            }
        }
    }
over:
    return commands * 10 + loaded * 40 + triangles * 40;
}

// ---- what the machine asks
Gfx::Gfx(Machine &m_) : m(m_) {}
Gfx::~Gfx() {}
void Gfx::attach(System &s) { does = std::make_unique<Lists>(m, s); }
bool Gfx::is_list(const u8 *t) { return !does || does->know(be32(t + 16) & 0xFFFFFF, be32(t + 24) & 0xFFFFFF); }
u32 Gfx::run_task(const u8 *t) {
    lists++;
    if (!does) return m.schedule(Machine::E_DP, 200000), 100000;
    does->looks_other = true;
    const u32 took = does->run(be32(t + 48) & 0xFFFFFF);
    done(took);
    if (g_tell & 1) LOG("[n64] field %u: list %u, %u commands, %u vertices, %u triangles, %u drawn; kind %u, end %u\n", m.fields, lists, does->commands, does->loaded, does->triangles, does->rdp.triangles, does->is.kind, m.at[Machine::E_DP] != Machine::NEVER);
    does->rdp.triangles = 0;
    return took;
}
void Gfx::done(u32 took) {
    if (!does->rdp.sync) return does->rdp.flush();
    // (a picture of 480 lines took the chip more than half a field, whatever there was in it: a few screens have nothing else to go by)
    const bool large = does->rdp.large();
    does->rdp.end_of_picture();
    u32 after = large ? std::max<u32>(took + 20000, m.field_time() * 6 / 10) : took + 20000;
    if (m.rom.pace > 1) {
        // (always at the same point of a field, so that each is seen for as long as the others)
        const u64 now = m.time(), began = m.at[Machine::E_SHOW] - m.field_time(), least = began + (u64)(ended + m.rom.pace > m.fields ? ended + m.rom.pace - m.fields : 0) * m.field_time() + m.field_time() / 2;
        if (now + after < least) after = least - now;
        ended = m.fields + (now + after - began) / m.field_time();
    }
    m.schedule(Machine::E_DP, after);
}
void Gfx::raw_list(const u8 *p, u32 n) {
    raws++;
    if (!does) return m.schedule(Machine::E_DP, 1000);
    for (u32 k = 0; k + 4 <= n; k += 4) does->to_chip(be32(p + k));
    done(2000);
}
Gfx::Shown Gfx::shown(const Frame &f) {
    if (!does) return {};
    static const std::vector<u32> watched = [] { std::vector<u32> v; for (const char *p = getenv("WATCH64"); p && *p; p += *p == ',') { char *e; v.push_back(strtoul(p, &e, 16) & (RAM - 4)); if (e == p) break; p = e; } return v; }();
    static std::vector<u32> were(watched.size(), 0);
    for (size_t k = 0; k < watched.size(); k++) if (const u32 v = be32(m.ram + watched[k]); v != were[k]) printf("[watch] %u %06x: %08x -> %08x\n", m.fields, watched[k], were[k], v), were[k] = v;
    if (g_tell & 32) if (FILE *to = fopen(("memory-" + std::to_string(m.fields) + ".bin").c_str(), "wb")) fwrite(m.ram, 1, RAM, to), fclose(to);
    const Rdp::Shows o = does->rdp.shown(f);
    return {o.addr, o.stride, o.width, o.height, o.on};
}
void Gfx::memory_changed(u32, u32) {}

}  // namespace n64
