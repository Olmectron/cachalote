// The transform unit and the texture combiners as GLSL, one program for each setting of their registers. The combiners count in whole
// numbers as the chip does, 8-bit inputs and 11-bit results, but kept in floats, which hold them all exactly: graphics chips multiply
// those at once and integers in several steps. What's known of a value's range saves cutting and clamping it. And nothing is rounded with
// floor(), which takes the Switch's chip as long as four additions: added to 1.5 * 2^23, a number has no room for what's after its point.
#include <algorithm>
#include <cstdarg>
#include <unordered_set>

#include "paint.h"

namespace {
struct Text {
    std::string s;
    __attribute__((format(printf, 2, 3))) void operator()(const char *f, ...) {
        char b[2048];
        va_list a;
        va_start(a, f), vsnprintf(b, sizeof b, f, a), va_end(a);
        s += b;
    }
};

__attribute__((format(printf, 1, 2))) std::string form(const char *f, ...) {
    char b[2048];
    va_list a;
    va_start(a, f), vsnprintf(b, sizeof b, f, a), va_end(a);
    return b;
}

// where things are in the key
enum { K_MASK, K_GEN, K_CHANS, K_CTRL, K_TEXGENS = K_CTRL + 4, K_DUAL, K_TEX, K_POST = K_TEX + 8, K_OUT = K_POST + 8, K_ALPHA, K_FOG, K_ZTEX, K_IND, K_SCALE, K_STAGES = K_SCALE + 2 };
constexpr u32 QUICK = 0x100;  // in K_OUT: g_quick_colors, where it can be
constexpr u32 UNSEEN = 0x200;  // too: a point without alpha changes nothing where it's written
constexpr u32 KEEPS_ALPHA = 0x400;  // with that: the frame buffer has alpha of its own and it's written, so a little of it isn't nothing
constexpr u32 MIXED = 0x800;   // a frame buffer with six bits of each: the color goes over what's there, by some part of each, so it isn't what's kept
constexpr u32 NO_ALPHA = 0x1000;  // and the alpha isn't written: only the blending sees it
constexpr u32 STRAIGHT = 0x2000;  // nothing in it is farther than the rest: its parts are found without a division
constexpr u32 FOG_BY_PLACE = 0x4000;  // fog_by_place: how far into the fog a point is goes in a straight line between its vertices
constexpr u32 UNASKED = 0x8000;  // nobody sees its alpha: it isn't written, nor is anything blended by it. What's read only for that isn't
constexpr u32 SAME_DIVISOR = 1u << 20;  // in K_TEX: it's divided by the same as an earlier one, whose number is in the three bits above
constexpr u32 MAY_BE_0 = 1u << 24;  // and too: what divides it may be 0, for a whole drawing maybe (a flat one, with a matrix that takes its depth): that's a 1, as the console has it
constexpr u32 AT_VERTEX = 1u << 25;  // and too: each vertex says by which matrix, and those for textures divide by 1: that's done there
constexpr u32 PER_STAGE = 3;  // color, alpha, and the rest: map, coordinate, channel, constants, swaps, indirect

const char *k_block = R"(
BLOCK uniform U {
    vec4 mtx[64]; vec4 nrm[32]; vec4 post[64]; vec4 lights[40];
    vec4 amb[2]; vec4 mat[2]; vec4 proj[4]; vec4 view;
    vec4 tex_scale[8]; vec4 coord_size[8];
    vec4 color[4]; vec4 konst[4]; vec4 color8[4]; vec4 konst8[4];
    vec4 unit_color[4]; vec4 unit_konst[4]; vec4 unit_color8[4]; vec4 unit_konst8[4]; ivec4 ind[6]; vec4 warp[6]; vec4 alpha_ref; vec4 alpha_unit; ivec4 index[3]; vec4 fog; vec4 fog_color; vec4 fog_unit; vec4 fog_by;
};
)";
}  // namespace

// ---- the painters' own passes, without what comes before `main`: that's each one's way of naming things
// The frame buffer's formats when it's copied: which parts go where; `mode` is the copy's format, 16 more with grays, 32 for depth
const char *const k_copy_text = R"(void main() {
    vec4 c = texture(map, rect.xy + uv * rect.zw);
    int f = mode & 15;
    if ((mode & 32) != 0) {
        int z = int(c.r * 16777215.0);
        float h = float(z >> 16) / 255.0, m = float(z >> 8 & 255) / 255.0, l = float(z & 255) / 255.0;
        c = f == 0 || f == 1 ? vec4(h) : f == 3 ? vec4(m, m, m, h) : f == 6 ? vec4(h, m, l, 1.0) : f == 9 ? vec4(m) : f == 10 ? vec4(l) : f == 11 ? vec4(h, h, h, m) : vec4(l, l, l, m);
    } else {
        if ((mode & 64) != 0) c.a = 1.0;
        if ((mode & 16) != 0) {
            float y = dot(c.rgb, vec3(0.257, 0.504, 0.098)) + 16.0 / 255.0;
            c = f == 0 || f == 1 || f == 8 ? vec4(y) : vec4(y, y, y, c.a);
        } else if (f == 0 || f == 1 || f == 8) c = vec4(c.r);
        else if (f == 2 || f == 3) c = vec4(c.rrr, c.a);
        else if (f == 4) c.a = 1.0;
        else if (f == 7) c = vec4(c.a);
        else if (f == 9) c = vec4(c.g);
        else if (f == 10) c = vec4(c.b);
        else if (f == 11) c = vec4(c.rrr, c.g);
        else if (f == 12) c = vec4(c.ggg, c.b);
    }
    frag = c;  // (no `return` before the end: uam makes a jump of it that yuzu doesn't know)
}
)";
const char *const k_show_text = "void main() { frag = vec4(texture(map, vec2(uv.x, 1.0 - uv.y)).rgb, 1.0); }\n";
// A picture larger than it's shown: the mean of all that falls in each of the screen's pixels, of four places between its own
const char *const k_mean_text = "void main() { vec2 a = vec2(uv.x, 1.0 - uv.y), d = vec2(abs(dFdx(uv.x)), abs(dFdy(uv.y))) * 0.25;\n"
                                "frag = vec4((texture(map, a + d).rgb + texture(map, a - d).rgb + texture(map, a + vec2(d.x, -d.y)).rgb + texture(map, a + vec2(-d.x, d.y)).rgb) * 0.25, 1.0); }\n";
std::string brighter_shader(std::string text) {
    static constexpr char is[] = "void main()";
    text.replace(text.find(is), sizeof is - 1, "void as_it_is()");
    return text + "void main() { as_it_is(); frag = vec4(sqrt(frag.rgb), frag.a); }\n";
}
std::string filter_shader(const std::string &text) {
    return "#define PICTURE (shape.xy)\n#define SCALE (shape.zw)\n#define FRAME number\n"
           "vec2 middle(vec2 p) { return (floor(clamp(p, vec2(0.0), shape.xy - 1.0)) + 0.5) / shape.xy; }\n"
           "vec3 pixel(vec2 p) { return texture(map, middle(p)).rgb; }\n"
           "vec3 before(vec2 p) { return texture(old, middle(p)).rgb; }\n"
           "vec3 soft(vec2 p) { return texture(map, p / shape.xy).rgb; }\n"
           "vec3 sharp(vec2 p) { return texture(map, p / shape.xy).rgb; }\n"
           "float bright(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n" + text +
           "\nvoid main() { frag = vec4(filter_at(vec2(uv.x, 1.0 - uv.y) * shape.xy), 1.0); }\n";
}
// An Advance's picture: its points stay square, and only the seams between them are smoothed
const char *const k_tile_text = "void main() { vec2 n = vec2(textureSize(map, 0)), p = vec2(uv.x, 1.0 - uv.y) * n, seam = floor(p + 0.5), each = vec2(abs(dFdx(p.x)), abs(dFdy(p.y)));\n"
                                "frag = vec4(texture(map, (seam + clamp((p - seam) / each, -0.5, 0.5)) / n).rgb, 1.0); }\n";
const char *const k_over_text = "void main() { frag = texture(map, vec2(uv.x, 1.0 - uv.y)); }\n";
const char *const k_yuv_text = R"(void main() {
    ivec2 n = textureSize(map, 0), p = ivec2(vec2(uv.x * 2.0, 1.0 - uv.y) * vec2(n));
    vec4 c = texelFetch(map, ivec2(p.x / 2, min(p.y, n.y - 1)), 0);
    float y = ((p.x & 1) == 0 ? c.r : c.b) * 1.164 - 0.0729, u = c.g - 0.502, v = c.a - 0.502;
    frag = vec4(y + 1.596 * v, y - 0.392 * u - 0.813 * v, y + 2.017 * u, 1.0);
}
)";

void keep_picture(const std::string &path, const u8 *rgba, u32 w, u32 h) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return;
    fwrite(&w, 4, 1, f), fwrite(&h, 4, 1, f), fwrite(rgba, 4 * w, h, f), fclose(f);
}
// The transform after a coordinate's own is nearly always the one that changes nothing, at the end of its memory, where the console's library puts it
constexpr u32 SAME_AFTER = 0x200, NOTHING_AT = 61;
constexpr u32 ONE_AFTER = 0x400;  // and so with what divides a coordinate: 1
static bool can_be_quick(const ShaderKey &k) {  // what takes colors for places or depths wants them exact, and so does what compares them after they were mixed
    if (k.v[K_ZTEX] >> 2 & 3) return false;
    // (a texture's places moved by another one's colors: the plain way, with a matrix of the three and all their bits. What's between two of them is a place between, then)
    if (k.v[K_GEN] >> 16 & 7) for (u32 n = 0; n <= (k.v[K_GEN] >> 10 & 15); n++) {
        const u32 ind = k.v[K_STAGES + 4 * n + 3] & 0x1FFFFF, chan = k.v[K_STAGES + 4 * n + 2] >> 7 & 7, ws = ind >> 13 & 7, wt = ind >> 16 & 7;
        if (chan == 5 || chan == 6 || ind >> 20 & 1 || (ind && (ind >> 2 & 3 || (ind >> 9 & 3 && ind >> 11 & 3) || (ws && ws != 6) || (wt && wt != 6)))) return false;
    }
    bool whole[8] = {1, 1, 1, 1, 1, 1, 1, 1};  // each register's color and alpha: it's a whole number, whatever way it's reckoned (a texture's, a constant, or what a comparison leaves)
    for (u32 n = 0; n <= (k.v[K_GEN] >> 10 & 15); n++) {
        const u32 *x = &k.v[K_STAGES + 4 * n];
        const auto color = [&](u32 s) { return s >= 8 || whole[s]; };  // (a color's place by what a stage takes: each register's color and its alpha, in turns)
        const auto alpha = [&](u32 s) { return s >= 4 || whole[2 * s + 1]; };
        bool is[2];
        for (u32 part = 0; part < 2; part++) {
            const u32 e = x[part], bias = e >> 16 & 3, scale = e >> 20 & 3, nothing = part ? 7 : 15;
            const u32 a = part ? e >> 13 & 7 : e >> 12 & 15, b = part ? e >> 10 & 7 : e >> 8 & 15, c = part ? e >> 7 & 7 : e >> 4 & 15, d = part ? e >> 4 & 7 : e & 15;
            const auto at = [&](u32 s) { return part ? alpha(s) : color(s); };
            if (bias == 3) {
                if (!(part && scale == 3 ? alpha(a) && alpha(b) : color(x[0] >> 12 & 15) && color(x[0] >> 8 & 15))) return false;
                is[part] = at(c) && at(d);
            } else is[part] = !bias && !scale && (d == nothing ? c == nothing && at(a) : at(d) && (c == nothing ? a == nothing : a == nothing && b == nothing));  // (a copy: two textures' are whole, not their sum)
        }
        whole[2 * (x[0] >> 22 & 3)] = is[0], whole[2 * (x[1] >> 22 & 3) + 1] = is[1];
    }
    return true;
}
constexpr u32 CHIP = 1u << 31;  // in K_GEN: another console's chip makes its colors (Gx::chip, whose words end the key)
static ShaderKey renewed(ShaderKey k) {  // (keys of before this was in them, or of the other way)
    if (k.v[K_GEN] & CHIP) return k;
    k.v[K_OUT] = g_quick_colors && can_be_quick(k) ? k.v[K_OUT] | QUICK : k.v[K_OUT] & ~(QUICK | STRAIGHT | MIXED | NO_ALPHA | FOG_BY_PLACE | UNASKED);
    if (!(k.v[K_OUT] & QUICK)) for (u32 t = 0; t < 8; t++) k.v[K_TEX + t] &= SAME_DIVISOR - 1;
    if (k.n > K_POST + 8 && k.v[K_DUAL]) for (u32 t = 0; t < 8; t++) if (t < k.v[K_TEXGENS] && (k.v[K_POST + t] & 0x13F) == NOTHING_AT) k.v[K_POST + t] |= SAME_AFTER;
    return k;
}
// Whether a coordinate is divided for each pixel
static bool projected(const ShaderKey &k, u32 t) {
    const u32 x = k.v[K_TEX + t], type = x >> 4 & 7;
    return type == 1 || (type == 0 && !(x & AT_VERTEX) && (x >> 1 & 1 || (k.v[K_DUAL] && !(k.v[K_POST + t] & (SAME_AFTER | ONE_AFTER)))));
}
u32 coordinates_of(const ShaderKey &k, Coordinate (&to)[8]) {
    const u32 n = std::min(k.v[K_TEXGENS], 8u);
    for (u32 t = 0; t < n; t++) {
        const u32 x = k.v[K_TEX + t], q = k.v[K_POST + t];
        to[t] = {(x >> 4 & 7) == 0, !(x >> 2 & 1), (x >> 1 & 1) && !(x & AT_VERTEX), (q >> 8 & 1) != 0, k.v[K_DUAL] && !(q & SAME_AFTER), !(q & ONE_AFTER), x >> 7 & 31, q & 63};
    }
    return n;
}
static bool shares(const ShaderKey &k, u32 t) { return k.v[K_TEX + t] & SAME_DIVISOR; }  // by the same as another: that one says it
std::vector<ShaderKey> read_keys(const std::string &path, FILE *&to) {
    std::vector<ShaderKey> known;
    std::unordered_set<ShaderKey, ShaderKeyHash> seen;
    u32 head = 0;
    bool whole = false;
    if (FILE *f = open_file(path.c_str(), "rb")) {
        ShaderKey k;
        long good = 4;
        whole = true;
        if (fread(&head, 4, 1, f) == 1 && head == SHADER_KEYS) while (fread(&k.n, 4, 1, f) == 1 && k.n && k.n <= std::size(k.v) && fread(k.v, 4, k.n, f) == k.n) {
            const ShaderKey as = renewed(k);
            good += 4 + 4 * k.n, whole &= as == k;
            if (seen.insert(as).second) known.push_back(as);
            else whole = false;
        }
        whole = whole && head == SHADER_KEYS && !fseek(f, 0, SEEK_END) && ftell(f) == good, fclose(f);
    }
    if (whole && (to = fopen(path.c_str(), "ab"))) return known;
    to = open_file(path.c_str(), "wb");  // (written again: the end of a file cut short goes)
    if (!to) return known;
    head = SHADER_KEYS, fwrite(&head, 4, 1, to);
    for (const ShaderKey &k : known) fwrite(&k.n, 4, 1, to), fwrite(k.v, 4, k.n, to);
    fflush(to);
    return known;
}

// Blended by its alpha, or not at all, and no depth: a point without alpha leaves what's there as it was
static bool needs_alpha(const Gx &g) {
    const u32 blend = g.bp[0x41], from = blend >> 8 & 7, to = blend >> 5 & 7;
    return (blend & 1) && !(blend >> 11 & 1) && (from == 4 || from == 0) && (to == 5 || to == 1) && (g.bp[0x40] & 0x11) != 0x11;
}
// Programs draw what they've faded out: whole windows, one over another, that nobody sees and the chip blends as if they were. If the alpha that comes out is
// something times the first color's, a drawing whose corners have none can be left out
bool fades(const Gx &g) {
    if (!needs_alpha(g) || !(g.xf_reg[0x09] & 3) || g.xf_reg[0x10] & 2) return false;
    if (g.bp[0x42] >> 8 & 1 && g.bp[0x41] >> 4 & 1 && (g.bp[0x43] & 7) == 1) return false;  // (a constant one is written)
    bool none[4];  // the registers that are 0 then
    for (u32 n = 0; n < 4; n++) none[n] = !g.tev_color[n][3];
    u32 to = 0;
    for (u32 n = 0; n <= (g.bp[0] >> 10 & 15); n++) {
        const u32 a = g.bp[0xC1 + 2 * n], colors = g.bp[0x28 + n / 2] >> (n & 1 ? 19 : 7) & 7;
        const bool its = colors == 7 || (!colors && (g.bp[0xF7 + 2 * (a & 3)] >> 2 & 3) == 3);
        const auto is = [&](u32 at) { const u32 x = a >> at & 7; return x < 4 ? none[x] : x == 5 ? its : x == 7; };
        const bool d = is(4), c = is(7);
        none[to = a >> 22 & 3] = d && ((a >> 16 & 3) == 3 ? c : !(a >> 16 & 3) && is(13) && (is(10) || c));  // (a comparison gives the third, or nothing)
    }
    return none[to];
}

static bool nothing_after(const Gx &g) {
    for (u32 j = 0; j < 12; j++) if (g.xf[0x500 + 4 * NOTHING_AT + j] != (j % 5 ? 0 : 1)) return false;
    return true;
}
// Most programs have all their coordinates divided for each pixel, nearly all by 1. A bit for each whose matrix gives it no other number, and from the
// ninth for the one after it. One that gives 0 is the same: the console divides by 1 then.
// Then four bits for each: 8, and the number of an earlier one that's divided by the same. Then one: MAY_BE_0
u64 divisors(const Gx &g) {
    const u32 gens = std::min(g.xf_reg[0x3F] & 15, 8u);
    const bool dual = g.xf_reg[0x12] & 1;
    u64 r = 0;
    struct { const float *row; u32 from; } own[8]{};  // each one's last row, where that's what divides it, and what it's of
    for (u32 t = 0; t < gens; t++) {
        const u32 x = g.xf_reg[0x40 + t], after = g.xf_reg[0x50 + t], j = (t < 4 ? g.xf_reg[0x18] >> 6 * (t + 1) : g.xf_reg[0x19] >> 6 * (t - 4)) + 2;
        if (x >> 4 & 7) continue;
        const float *m = g.xf + 4 * (j & 63), *n = g.xf + 0x500 + 4 * ((after + 2) & 63);
        const bool flat = !(x >> 2 & 1) || (x >> 7 & 31) >= 5;  // (what's transformed has a 1 there itself)
        const bool as_it_is = !dual || ((after & 0x13F) == NOTHING_AT && nothing_after(g));  // (nothing's done to it after)
        bool one = !(x >> 1 & 1);
        const auto is_one = [&](const float *m) { const float by = (flat ? m[2] : 0) + m[3]; return !m[0] && !m[1] && (flat || !m[2]) ? by == 1 ? 1 : by == 0 && as_it_is ? 2 : 0 : 0; };
        if (!one && !(g.vcd_lo >> (t + 1) & 1)) {
            if (const int by = is_one(m)) r |= 1u << t, one = by == 1;
        } else if (!one) {  // (each vertex says which matrix: all of those for textures. If it's another one, what's divided by is so at the vertices)
            bool all = as_it_is;
            for (u32 row = 32; all && row < 64; row += 3) all = is_one(g.xf + 4 * row);
            if (all) r |= 1u << t;
        }
        if (dual && !n[0] && !n[1] && ((one && !(after >> 8 & 1)) || !n[2]))
            if (const float by = (one && !(after >> 8 & 1) ? n[2] : 0) + n[3]; by == 1 || by == 0) r |= 256u << t;
        if (one || r >> t & 1) continue;
        if (!as_it_is || !m[3]) r |= 1ull << (48 + t);
        if (g.vcd_lo & 0x1FF || !as_it_is) continue;
        own[t] = {m, x & 0xF84};
        for (u32 u = 0; u < t; u++) if (own[u].row && own[u].from == own[t].from && !memcmp(own[u].row, m, 16)) {
            r |= (u64)(8 | u) << (16 + 4 * t);
            break;
        }
    }
    return r;
}

// Fog: a / (b - z) - c, or a * z - c. The chip has z in 24 bits and shifts it right before it takes it from b
struct Fog { float a, b, c; };
static Fog fog_of(const Gx &g) {
    const auto f20 = [](u32 v) { return std::bit_cast<float>((v >> 19 & 1) << 31 | (v >> 11 & 255) << 23 | (v & 0x7FF) << 12); };
    const float shift = (float)(1u << std::min(g.bp[0xF0] & 31, 24u));
    return {f20(g.bp[0xEE]) * (g.bp[0xF1] >> 20 & 1 ? 1 : shift), g.bp[0xEF] * shift / 16777216.0f, f20(g.bp[0xF1])};
}
// And that z is what the projection made of a point's distance d: b' - e / d. Programs have their b from the same two planes as the projection, so what's left
// is a / e * d - c: no division, and it's found at the vertices. Its a / e, or 0 if it isn't so by more than a 256th of the fog
float fog_by_place(const Gx &g) {
    const auto reg = [&](u32 r) { return std::bit_cast<float>(g.xf_reg[r]); };
    if (!(g.bp[0xF1] >> 21 & 7) || g.bp[0xF1] >> 20 & 1 || g.xf_reg[0x26] & 1) return 0;
    const Fog fog = fog_of(g);
    const double far_z = std::clamp(reg(0x1F) / 16777216.0, 0.0, 1.0), range = far_z - std::clamp((reg(0x1F) - reg(0x1C)) / 16777216.0, 0.0, 1.0);
    const double e = -range * reg(0x25), off = fog.b - (far_z - range * reg(0x24));
    if (!(e > 0) || !(fog.a > 0) || !(1 + fog.c > 0) || std::abs(off) * (1 + fog.c) * (1 + fog.c) * 256 > fog.a) return 0;
    return fog.a / e;
}

// One of another chip's: its vertices are made as any other's, with a color and up to two places in textures that only their matrices change
static ShaderKey chip_key(const Gx &g) {
    ShaderKey k;
    const u32 gens = std::min(g.xf_reg[0x3F] & 15, 2u), stages = std::max(gens, 1u);
    k.add(g.layout.mask), k.add(CHIP | (stages - 1) << 10 | gens), k.add(1);
    for (u32 c = 0; c < 4; c++) k.add(!(c & 1));
    k.add(gens), k.add(0);
    for (u32 t = 0; t < 8; t++) k.add(t < gens ? g.xf_reg[0x40 + t] & 0x3FFFF : 0);
    for (u32 t = 0; t < 8; t++) k.add(0);
    k.add(QUICK | (g.xf_reg[0x26] & 1 ? STRAIGHT : 0));
    for (u32 n = K_OUT + 1; n < K_STAGES; n++) k.add(0);
    for (u32 n = 0; n < stages; n++) k.add(0), k.add(0), k.add(gens ? n | n << 3 | 1 << 6 : 0), k.add(0);
    for (const u32 x : g.chip) k.add(x);
    return k;
}

ShaderKey shader_key(const Gx &g, bool alpha_pass) {
    if (g.chip[0]) return chip_key(g);
    ShaderKey k;
    const u32 gen = g.bp[0], chans = std::min(g.xf_reg[0x09] & 3, 2u), gens = std::min(g.xf_reg[0x3F] & 15, 8u), stages = (gen >> 10 & 15) + 1, inds = std::min(gen >> 16 & 7, 4u);
    k.add(g.layout.mask), k.add((gen & 0x73C00) | (gen & 15)), k.add(chans);
    for (u32 c = 0; c < 4; c++) k.add((c & 1) < chans ? g.xf_reg[0x0E + c] & 0x7FFF : 0);
    k.add(gens), k.add(g.xf_reg[0x12] & 1);
    for (u32 t = 0; t < 8; t++) k.add(t < gens ? g.xf_reg[0x40 + t] & 0x3FFFF : 0);
    for (u32 t = 0; t < 8; t++) {
        const u32 after = t < gens && k.v[K_DUAL] ? g.xf_reg[0x50 + t] & 0x13F : 0;
        k.add(after == NOTHING_AT && nothing_after(g) ? after | SAME_AFTER : after);
    }
    // (points that change nothing are left out: a layer of writing over the picture is mostly that)
    const u32 unseen = alpha_pass || !needs_alpha(g) ? 0 : UNSEEN | (g.bp[0x41] >> 4 & 1 && (g.bp[0x43] & 7) == 1 ? KEEPS_ALPHA : 0);
    k.add((g.bp[0x43] & 7) | (g.bp[0x42] >> 8 & 1) << 3 | (u32)alpha_pass << 4 | (g.bp[0x43] >> 6 & 1) << 5 | unseen);
    k.add(g.bp[0xF3] >> 16 & 0xFF);
    k.add(g.bp[0xF1] >> 20 & 15);  // the fog's kind, and orthographic
    k.add(g.bp[0x43] >> 6 & 1 ? 0 : g.bp[0xF5] & 15);  // depth from a texture: not when it's tested before the textures, the one written is the pixel's own then
    k.add(inds ? g.bp[0x27] : 0);
    k.add(inds ? g.bp[0x25] : 0), k.add(inds > 2 ? g.bp[0x26] : 0);
    for (u32 n = 0; n < stages; n++) {
        const u32 ref = g.bp[0x28 + n / 2] >> (n & 1 ? 12 : 0) & 0x3FF, sel = g.bp[0xF6 + n / 2] >> (n & 1 ? 14 : 4) & 0x3FF, alpha = g.bp[0xC1 + 2 * n];
        const u32 ras = alpha & 3, tex = alpha >> 2 & 3;
        auto swap = [&](u32 t) { return (g.bp[0xF6 + 2 * t] & 15) | (g.bp[0xF7 + 2 * t] & 15) << 4; };
        k.add(g.bp[0xC0 + 2 * n]), k.add((alpha & ~15u) | swap(ras) << 24);
        const u32 ind = inds ? g.bp[0x10 + n] & 0x1FFFFF : 0;
        k.add(ref | sel << 10), k.add(ind | swap(tex) << 24);
    }
    if (g_quick_colors && can_be_quick(k)) {
        const u32 blend = g.bp[0x41], six = (g.bp[0x43] & 7) != 1 ? 0 : (blend >> 11 & 1 || (blend & 1 && (blend & 0x7E0) != 0x100) ? MIXED : 0) | (blend >> 4 & 1 ? 0 : NO_ALPHA);
        const bool asked = alpha_pass || (blend >> 4 & 1 && (g.bp[0x43] & 7) == 1) || ((blend & 0x801) == 1 && ((blend >> 8 & 6) == 4 || (blend >> 5 & 6) == 4));
        k.v[K_OUT] |= QUICK | (asked ? 0 : UNASKED) | (g.xf_reg[0x26] & 1 ? STRAIGHT : 0) | (fog_by_place(g) > 0 ? FOG_BY_PLACE : 0) | six;
        const u64 one = divisors(g);
        for (u32 t = 0; t < gens; t++) {
            if (one >> t & 1) g.vcd_lo >> (t + 1) & 1 ? k.v[K_TEX + t] |= AT_VERTEX : k.v[K_TEX + t] &= ~2u;
            if (one >> t & 256 && k.v[K_DUAL] && !(k.v[K_POST + t] & SAME_AFTER)) k.v[K_POST + t] |= ONE_AFTER;
            if (const u32 as = one >> (16 + 4 * t) & 15; as & 8) k.v[K_TEX + t] |= SAME_DIVISOR * (1 | (as & 7) << 1);
            if (one >> (48 + t) & 1) k.v[K_TEX + t] |= MAY_BE_0;
        }
    }
    return k;
}

// The texture a coordinate is first used for. 8: none
static u32 map_of(const ShaderKey &k, u32 t) {
    const u32 last = k.v[K_TEXGENS] ? k.v[K_TEXGENS] - 1 : 0;
    for (u32 n = 0; n <= (k.v[K_GEN] >> 10 & 15); n++) if (const u32 ref = k.v[K_STAGES + 4 * n + 2]; ref >> 6 & 1 && std::min(ref >> 3 & 7, last) == t) return ref & 7;
    for (u32 n = 0; n < std::min(k.v[K_GEN] >> 16 & 7, 4u); n++) if (const u32 ref = k.v[K_IND] >> 6 * n & 63; std::min(ref >> 3 & 7, last) == t) return ref & 7;
    return 8;
}

std::string vertex_shader(const ShaderKey &k) {
    Text o;
    const u32 mask = k.v[K_MASK], gens = k.v[K_TEXGENS], chans = k.v[K_CHANS];
    o("%s", k_block);
    o("layout(location = 0) in vec3 pos;\n");
    if (mask & V_MTX) o("layout(location = 1) in uvec4 m0;\nlayout(location = 2) in uvec4 m1;\nlayout(location = 3) in uvec4 m2;\n");
    if (mask & V_NRM) o("layout(location = 4) in vec3 nrm0;\n");
    if (mask & V_NBT) o("layout(location = 5) in vec3 tan0;\nlayout(location = 6) in vec3 bin0;\n");
    if (mask & V_COL0) o("layout(location = 7) in vec4 col0;\n");
    if (mask & V_COL1) o("layout(location = 8) in vec4 col1;\n");
    for (u32 t = 0; t < 8; t++) if (mask & V_TEX0 << t) o("layout(location = %u) in vec2 tex%u;\n", 9 + t, t);
    for (u32 c = 0; c < 2; c++) o("WAY(%u) out vec4 c%u;\n", c, c);
    for (u32 t = 0; t < gens; t++) o("WAY(%u) out vec%u t%u;\n", 2 + t, projected(k, t) && !shares(k, t) ? 3 : 2, t);
    if (k.v[K_OUT] & FOG_BY_PLACE) o("WAY(%u) out float far;\n", 2 + gens);
    if (gens) o("vec3 made[%u];\n", gens);
    o("vec3 row3(uint i, vec4 v) { return vec3(dot(mtx[i & 63u], v), dot(mtx[(i + 1u) & 63u], v), dot(mtx[(i + 2u) & 63u], v)); }\n");
    // (a light left at nothing over nothing gives nothing)
    if ((k.v[K_CTRL] | k.v[K_CTRL + 1] | k.v[K_CTRL + 2] | k.v[K_CTRL + 3]) >> 9 & 1) o("float part(float n, float d) { return d != 0.0 ? n / d : n > 0.0 ? 1.0 : 0.0; }\n");
    o("void main() {\n");
    if (mask & V_MTX) o("  uint mi = m0.x;\n");
    else o("  uint mi = uint(index[0].x);\n");
    o("  vec3 p = row3(mi, vec4(pos, 1.0));\n");
    if (mask & V_NRM) {
        o("  uint ni = mi & 31u;\n  mat3 nm = transpose(mat3(nrm[ni].xyz, nrm[(ni + 1u) & 31u].xyz, nrm[(ni + 2u) & 31u].xyz));\n");
        o("  vec3 nn = nm * nrm0;\n  vec3 n = length(nn) > 0.0 ? normalize(nn) : vec3(0.0);\n");
    } else o("  vec3 n = vec3(0.0);\n");
    o("  vec4 clip = vec4(dot(proj[0], vec4(p, 1.0)), dot(proj[1], vec4(p, 1.0)), dot(proj[2], vec4(p, 1.0)), dot(proj[3], vec4(p, 1.0)));\n");
    // The viewport is applied here, over the whole frame buffer: what's outside the console's viewport isn't cut by the console either.
    // Its first line is the texture's first: y points down.
    // Flat pictures are often drawn right at the near or the far end: a rounding error mustn't cut them.
    o("  float z = clip.z * 2.0 + clip.w, edge = clip.w < 0.0 == z < 0.0 ? clip.w : -clip.w;\n  if (abs(z - edge) < 1e-5 * abs(clip.w)) z = edge;\n");
    o("  gl_Position = vec4(clip.x * view.x + clip.w * view.z, clip.y * view.y + clip.w * view.w, z, clip.w);\n");
    if (k.v[K_OUT] & FOG_BY_PLACE) o("  far = clip.w * fog_by.x - fog.z;\n");
    // the two colors
    const bool have0 = mask & V_COL0, have1 = mask & V_COL1;
    const char *in0 = have0 ? "col0" : have1 ? "col1" : "vec4(1.0)", *in1 = have1 ? "col1" : in0;
    for (u32 c = 0; c < 2; c++) {
        const char *in = c ? in1 : in0;
        if (c >= chans) { o("  c%u = %s;\n", c, chans ? "vec4(0.0)" : in); continue; }
        o("  {\n    vec4 r;\n");
        for (u32 part = 0; part < 2; part++) {
            const u32 x = k.v[K_CTRL + c + 2 * part];
            const char *sw = part ? "a" : "rgb", *type = part ? "float" : "vec3";
            const u32 lights = (x >> 2 & 15) | (x >> 11 & 15) << 4, diffuse = x >> 7 & 3;
            o("    { %s m = %s.%s;\n", type, x & 1 ? in : c ? "mat[1]" : "mat[0]", sw);
            if (x & 2) {
                o("      %s sum = %s.%s;\n", type, x >> 6 & 1 ? in : c ? "amb[1]" : "amb[0]", sw);
                for (u32 l = 0; l < 8; l++) {
                    if (!(lights >> l & 1)) continue;
                    const u32 b = 5 * l;
                    o("      { vec3 d = lights[%u].xyz - p; float at = 1.0;\n", b + 3);
                    if (!(x >> 9 & 1)) o("        d = length(d) > 0.0 ? normalize(d) : vec3(0.0);\n");
                    else if (x >> 10 & 1) {  // a spot
                        o("        float q = dot(d, d), len = sqrt(q); d = len > 0.0 ? d / len : vec3(0.0);\n");
                        o("        float cs = max(0.0, dot(d, lights[%u].xyz));\n", b + 4);
                        o("        at = part(max(0.0, dot(lights[%u].xyz, vec3(1.0, cs, cs * cs))), dot(lights[%u].xyz, vec3(1.0, len, q)));\n", b + 1, b + 2);
                    } else {  // a highlight
                        o("        d = length(lights[%u].xyz) > 0.0 ? normalize(lights[%u].xyz) : vec3(0.0);\n", b + 3, b + 3);
                        o("        float cs = dot(n, d) >= 0.0 ? max(0.0, dot(n, lights[%u].xyz)) : 0.0;\n", b + 4);
                        o("        at = part(max(0.0, dot(lights[%u].xyz, vec3(1.0, cs, cs * cs))), dot(lights[%u].xyz, vec3(1.0, cs, cs * cs)));\n", b + 1, b + 2);
                    }
                    const char *dif = diffuse == 0 ? "1.0" : diffuse == 1 ? "dot(d, n)" : "max(0.0, dot(d, n))";
                    o("        sum += lights[%u].%s * (at * %s); }\n", b, sw, dif);
                }
                o("      m *= clamp(sum, 0.0, 1.0);\n");
            }
            o("      r.%s = m; }\n", sw);
        }
        o("    c%u = r;\n  }\n", c);
    }
    for (u32 t = 0; t < gens; t++) {
        const u32 x = k.v[K_TEX + t], type = x >> 4 & 7, src = x >> 7 & 31;
        o("  {\n");
        if (type == 2 || type == 3) o("    vec3 r = vec3(%s.rg, 1.0);\n", type == 2 ? "c0" : "c1");
        else {
            std::string in = "vec4(0.0, 0.0, 1.0, 1.0)";
            if (src == 0) in = "vec4(pos, 1.0)";
            else if (src == 1 && mask & V_NRM) in = "vec4(nrm0, 1.0)";
            else if (src == 3 && mask & V_NBT) in = "vec4(tan0, 1.0)";
            else if (src == 4 && mask & V_NBT) in = "vec4(bin0, 1.0)";
            else if (src >= 5 && src < 13 && mask & V_TEX0 << (src - 5)) in = "vec4(tex" + std::to_string(src - 5) + ", 1.0, 1.0)";
            o("    vec4 i = %s;\n", in.c_str());
            if (!(x >> 2 & 1)) o("    i.z = 1.0;\n");
            if (type == 1) o("    vec3 r = made[%u];\n", std::min(x >> 12 & 7, t ? t - 1 : 0));  // (bumps by a light's direction: without the bump)
            else {
                static const char *vtx[8] = {"m0.y", "m0.z", "m0.w", "m1.x", "m1.y", "m1.z", "m1.w", "m2.x"};
                if (mask & V_MTX) o("    uint j = %s;\n", vtx[t]);
                else o("    uint j = uint(index[%u][%u]);\n", (t + 1) / 4, (t + 1) % 4);
                o("    vec3 r = vec3(dot(mtx[j], i), dot(mtx[(j + 1u) & 63u], i), %s);\n", x >> 1 & 1 ? "dot(mtx[(j + 2u) & 63u], i)" : "1.0");
            }
        }
        if (k.v[K_DUAL] && type == 0 && !(k.v[K_POST + t] & SAME_AFTER)) {
            const u32 q = k.v[K_POST + t], j = q & 63;
            if (q >> 8 & 1) o("    r = length(r) > 0.0 ? normalize(r) : r;\n");
            o("    r = vec3(dot(post[%u], vec4(r, 1.0)), dot(post[%u], vec4(r, 1.0)), dot(post[%u], vec4(r, 1.0)));\n", j, (j + 1) & 63, (j + 2) & 63);
        }
        const u32 map = k.v[K_OUT] & QUICK ? map_of(k, t) : 8;  // (in texels, or as much of that texture)
        const std::string at = form("r.xy * coord_size[%u].xy", t) + (map < 8 ? form(" * tex_scale[%u].xy", map) : "");
        if (x & AT_VERTEX) o("    r.xy *= 1.0 / (r.z + float(r.z == 0.0));\n");
        o("    made[%u] = r, t%u = %s;\n  }\n", t, t, projected(k, t) && !shares(k, t) ? form("vec3(%s, r.z)", at.c_str()).c_str() : at.c_str());
    }
    o("}\n");
    return o.s;
}

// The quick ones: nothing is rounded on the way, and 255 is 1, so that what's cut there is cut by the chip as it writes it, at no cost. What a point takes is
// how long its longest chain of waits is, more than how much there is to do: all the textures are asked for at once, before anything else, and what else has to
// be waited for is while they come
static std::string quick_shader(const ShaderKey &k) {
    Text o;
    const u32 gens = k.v[K_TEXGENS], stages = (k.v[K_GEN] >> 10 & 15) + 1, last = gens ? gens - 1 : 0, out = k.v[K_OUT], chans = k.v[K_CHANS];
    const u32 f0 = k.v[K_ALPHA] & 7, f1 = k.v[K_ALPHA] >> 3 & 7, op = k.v[K_ALPHA] >> 6 & 3;
    const bool may_discard = !(f0 == 7 && f1 == 7 && op < 2);
    if (may_discard && out >> 5 & 1) o("#extension GL_ARB_shader_image_load_store : require\nlayout(early_fragment_tests) in;\n");
    o("%s", k_block);
    const char *way = out & STRAIGHT ? "EVEN " : "";
    o("WAY(0) %sin vec4 c0;\nWAY(1) %sin vec4 c1;\n", way, way);
    for (u32 t = 0; t < gens; t++) o("WAY(%u) %sin vec%u t%u;\n", 2 + t, way, projected(k, t) && !shares(k, t) ? 3 : 2, t);
    if (out & FOG_BY_PLACE) o("WAY(%u) in float far;\n", 2 + gens);
    o("MAPS uniform sampler2D map[8];\nWAY(0) out vec4 frag;\n");
    // whole(), below(): as the exact ones'. lowest(): the lowest eight bits of a number with more. cut(): of the nearest whole number, the highest six of eight and the highest two
    // again below. It's cut to a multiple of four by what it's added to, where those are four apart; and the two come by themselves when that's a bit more than
    // itself again, for what it's written to takes the nearest. (The one and a half that's taken away is in the block: a compiler put it together with the large
    // number, where it's lost, and the nearest multiple was taken instead of the one below)
    for (const char *type : {"float", "vec3"}) {
        o("%s whole(%s v) { EXACT %s r = v + 12582912.0; return r - fog.w; }\n", type, type, type);
        o("%s lowest(%s v) { %s n = whole(v * 255.0); EXACT %s r = n / 256.0 - fog_color.w; return (n - 256.0 * whole(r)) * 0.003921568627; }\n", type, type, type, type);
        if ((out & 7) == 1) o("%s cut(%s v) { EXACT %s r = v * 255.0 - fog_by.y; r = r + 50331648.0; r = r - fog_unit.w; return r * 0.003982843137 - 0.001838235294; }\n", type, type, type);
    }
    o("void main() {\n");
    // the textures: each with the coordinate it's asked for with, once
    u32 asked[16], n_asked = 0;
    u8 which[16]{};
    const u32 inds = std::min(k.v[K_GEN] >> 16 & 7, 4u);
    for (u32 n = 0; n < stages; n++) if (const u32 ref = k.v[K_STAGES + 4 * n + 2]; ref >> 6 & 1) {
        const u32 by = inds ? k.v[K_STAGES + 4 * n + 3] & 0x7E673 : 0;  // (which moves it, less what matrix and what's taken from it, and what's left of its own place)
        const u32 it = (ref & 7) | std::min(ref >> 3 & 7, last) << 3 | (by & 0x7E600 ? by << 6 : 0);
        which[n] = std::find(asked, asked + n_asked, it) - asked;
        if (which[n] == n_asked) asked[n_asked++] = it;
    }
    if (!gens) o("  vec2 uv0 = vec2(0.0);\n");
    for (u32 t = 0; t < gens; t++) {
        if (projected(k, t) && shares(k, t)) o("  vec2 uv%u = t%u * d%u;\n", t, t, k.v[K_TEX + t] >> 21 & 7);
        else if (projected(k, t) && (k.v[K_MASK] & V_MTX || k.v[K_TEX + t] & (MAY_BE_0 | 0x70))) o("  float d%u = 1.0 / (t%u.z + float(t%u.z == 0.0));\n  vec2 uv%u = t%u.xy * d%u;\n", t, t, t, t, t, t);
        else if (projected(k, t)) o("  float d%u = 1.0 / t%u.z;\n  vec2 uv%u = t%u.xy * d%u;\n", t, t, t, t, t);
        else o("  vec2 uv%u = t%u;\n", t, t);
    }
    const auto place = [&](u32 t, u32 m) {
        const u32 first = gens ? map_of(k, t) : m;
        return form("uv%u", t) + (first == m ? "" : form(" * (tex_scale[%u].zw * tex_scale[%u].xy)", first, m));
    };
    for (u32 n = 0; n < inds; n++) {
        const u32 ref = k.v[K_IND] >> 6 * n & 63, sc = k.v[K_SCALE + n / 2] >> (n & 1 ? 8 : 0) & 255;
        bool wanted = false;
        for (u32 j = 0; j < n_asked; j++) wanted |= asked[j] >> 15 & 3 && std::min(asked[j] >> 6 & 3, inds - 1) == n;
        if (wanted) o("  vec3 i%u = texture(map[%u], %s%s).abg;\n", n, ref & 7, place(std::min(ref >> 3 & 7, last), ref & 7).c_str(), sc ? form(" * vec2(%.10f, %.10f)", 1.0 / (1 << (sc & 15)), 1.0 / (1 << (sc >> 4))).c_str() : "");
    }
    for (u32 n = 0; n < n_asked; n++) {
        const u32 m = asked[n] & 7, by = asked[n] >> 6, bias = by >> 4 & 7, id = by >> 9 & 3;
        std::string at = place(asked[n] >> 3 & 7, m);
        if (by >> 13 & 63) at = form("(%s) * vec2(%u.0, %u.0)", at.c_str(), !(by >> 13 & 7), !(by >> 16 & 7));  // (nothing of its own that way)
        if (id) {
            const std::string i = form("i%u", std::min(by & 3, inds - 1)), from = !bias ? i : i + form(" - vec3(%u.0, %u.0, %u.0) * 0.5019607843", bias & 1, bias >> 1 & 1, bias >> 2);
            const char *less = bias == 7 ? "vec4(%s, 1.0)" : "%s", *part = bias == 7 ? "" : ".xyz";
            const std::string of = form(less, bias == 7 ? i.c_str() : from.c_str());
            at += form(" + vec2(dot(warp[%u]%s, %s), dot(warp[%u]%s, %s)) * tex_scale[%u].xy", 2 * (id - 1), part, of.c_str(), 2 * id - 1, part, of.c_str(), m);
        }
        o("  vec4 s%u = texture(map[%u], %s);\n", n, m, at.c_str());
    }
    // The two colors. What's the same for all of a drawing is taken from where it is. (They were cut at the vertices: it's cut again, at
    // no cost, because it's found where that's said, while the textures come, and not where it's used, when they have)
    for (u32 c = 0; c < 2; c++) {
        if (c >= chans && chans) { o("  vec4 l%u = vec4(0.0);\n", c); continue; }
        const auto same = [&](u32 part) { return c < chans && !(k.v[K_CTRL + c + 2 * part] & 3); };
        const std::string color = same(0) ? form("mat[%u].rgb", c) : form("clamp(c%u.rgb, 0.0, 1.0)", c), alpha = same(1) ? form("mat[%u].a", c) : form("clamp(c%u.a, 0.0, 1.0)", c);
        o("  vec4 l%u = %s;\n", c, same(0) || same(1) ? form("vec4(%s, %s)", color.c_str(), alpha.c_str()).c_str() : form("clamp(c%u, 0.0, 1.0)", c).c_str());
    }
    // (and how much of the fog it has)
    const u32 kind = k.v[K_FOG] >> 1 & 7;
    if (kind) {
        if (out & FOG_BY_PLACE) o("  float fg = clamp(far, 0.0, 1.0);\n");
        else {
            o("  float z = gl_FragCoord.z;\n  float ze = %s;\n", k.v[K_FOG] & 1 ? "fog.x * z" : "fog.x / max(fog.y - z, 1e-7)");
            o("  float fg = clamp(ze - fog.z, 0.0, 1.0);\n");
        }
        if (kind == 4) o("  fg = 1.0 - exp2(-8.0 * fg);\n");
        else if (kind == 5) o("  fg = 1.0 - exp2(-8.0 * fg * fg);\n");
        else if (kind == 6) o("  fg = exp2(-8.0 * (1.0 - fg));\n");
        else if (kind == 7) o("  fg = exp2(-8.0 * (1.0 - fg) * (1.0 - fg));\n");
    }
    o("  vec4 prev = unit_color[0], r0 = unit_color[1], r1 = unit_color[2], r2 = unit_color[3];\n");
    // A value: three colors or an alpha, and between what it is, as the console counts
    struct Val {
        std::string s;
        int lo, hi;
        std::string cut = {};  // its lowest eight bits, if they're somewhere already
        bool is(int v) const { return lo == v && hi == v; }
    };
    static const char *regs[4] = {"prev", "r0", "r1", "r2"};
    int range[4][2][2];
    bool still[4][2];
    for (auto &r : range) for (auto &p : r) p[0] = -1024, p[1] = 1023;
    for (auto &r : still) r[0] = r[1] = true;
    const auto unit = [](double v) { return form("%.10f", v / 255); };
    const auto number = [&](int v, bool alpha) { return Val{alpha ? "(" + unit(v) + ")" : "vec3(" + unit(v) + ")", v, v}; };
    const auto konst = [&](u32 s, bool alpha) {
        static const char *part[4] = {"r", "g", "b", "a"};
        if (s < 8) return number((8 - s) * 255 / 8 + ((8 - s) * 255 % 8 >= 4), alpha);
        if (s < 12) return number(0, alpha);
        if (s < 16) {
            const std::string v = "[" + std::to_string(s - 12) + (alpha ? "].a" : "].rgb");
            return Val{"unit_konst" + v, -1024, 1023, "unit_konst8" + v};
        }
        const std::string v = "[" + std::to_string((s - 16) & 3) + "]." + part[(s - 16) >> 2 & 3];
        return alpha ? Val{"unit_konst" + v, -1024, 1023, "unit_konst8" + v} : Val{"vec3(unit_konst" + v + ")", -1024, 1023, "vec3(unit_konst8" + v + ")"};
    };
    const auto swapped = [](const std::string &v, u32 s) {
        static const char p[] = "rgba";
        const char w[] = {p[s & 3], p[s >> 2 & 3], p[s >> 4 & 3], p[s >> 6 & 3], 0};
        return v + "." + w;
    };
    for (u32 n = 0; n < stages; n++) {
        const u32 *x = &k.v[K_STAGES + 4 * n], col = x[0], alp = x[1], ref = x[2] & 0x3FF, sel = x[2] >> 10, chan = ref >> 7 & 7;
        const bool on = ref >> 6 & 1;
        o("  {  // stage %u\n", n);
        if (on) o("    vec4 tx = %s;\n", swapped(form("s%u", which[n]), x[3] >> 24).c_str());
        if (chan < 2) o("    vec4 rs = %s;\n", swapped(chan ? "l1" : "l0", alp >> 24).c_str());
        const auto from = [&](u32 s, bool alpha) -> Val {
            if (alpha) s = s < 4 ? 2 * s + 1 : s == 4 ? 9 : s == 5 ? 11 : s == 6 ? 14 : 15;
            if (s < 8) {
                const int *r = range[s >> 1][s & 1];
                const std::string v = regs[s >> 1], first = !still[s >> 1][s & 1] ? "" : "unit_color8[" + std::to_string(s >> 1) + (s & 1 ? "].a" : "].rgb");
                return {s & 1 ? (alpha ? v + ".a" : "vec3(" + v + ".a)") : v + ".rgb", r[0], r[1], s & 1 && !alpha && !first.empty() ? "vec3(" + first + ")" : first};
            }
            if (s < 10) return !on ? number(255, alpha) : Val{s == 8 ? "tx.rgb" : alpha ? "tx.a" : "vec3(tx.a)", 0, 255};
            if (s < 12) return chan > 1 ? number(0, alpha) : Val{s == 10 ? "rs.rgb" : alpha ? "rs.a" : "vec3(rs.a)", 0, 255};
            return s == 14 ? konst(alpha ? sel >> 5 & 31 : sel & 31, alpha) : number(s == 12 ? 255 : s == 13 ? 128 : 0, alpha);
        };
        Val in[2][3];
        for (u32 part = 0; part < 2; part++) for (u32 j = 0; j < 3; j++) {
            Val v = part ? from(alp >> (13 - 3 * j) & 7, true) : from(col >> (12 - 4 * j) & 15, false);
            if (v.lo < 0 || v.hi > 255) v = {!v.cut.empty() ? v.cut : "lowest(" + v.s + ")", 0, 255};
            const std::string name = std::string(part ? "a" : "c") + "abc"[j];
            if (v.lo != v.hi) o("    %s %s = %s;\n", part ? "float" : "vec3", name.c_str(), v.s.c_str()), v.s = name;
            in[part][j] = v;
        }
        int now[2][2];
        for (u32 part = 0; part < 2; part++) {
            // (d + bias, and the way from a to b by c), times 1, 2, 4 or a half
            const u32 e = part ? alp : col, bi = e >> 16 & 3, sub = e >> 18 & 1, scale = e >> 20 & 3;
            const Val &a = in[part][0], &b = in[part][1], &c = in[part][2], d = from(part ? alp >> 4 & 7 : col & 15, part);
            if (bi == 3) {  // comparisons, of the nearest whole numbers
                const Val &ra = part && scale == 3 ? a : in[0][0], &rb = part && scale == 3 ? b : in[0][1];
                const auto whole = [&](const Val &v) {
                    const std::string all = v.lo == v.hi ? (part && scale == 3 ? form("%d.0", v.lo) : form("vec3(%d.0)", v.lo)) : "whole(" + v.s + (scale == 0 ? ".r" : "") + " * 255.0)";
                    return scale == 3 ? all : scale == 0 ? all + (v.lo == v.hi ? ".r" : "") : scale == 1 ? "dot(" + all + ".rg, vec2(1.0, 256.0))" : "dot(" + all + ", vec3(1.0, 256.0, 65536.0))";
                };
                const std::string first = d.is(0) ? "" : d.s + " + ", half = unit(0.5);
                const auto fixed = [&](u32 j) {  // a constant: that's a whole number as it is
                    if (part && scale == 3) { const u32 s = alp >> (13 - 3 * j) & 7; return s >= 6 || (s < 4 && still[s][1]); }
                    const u32 s = col >> (12 - 4 * j) & 15;
                    return s >= 12 || (s < 8 && still[s >> 1][s & 1]);
                };
                const bool one = fixed(0) || fixed(1);
                // (more by half a one at least: that's the same if one is whole, and asks less)
                if (scale == 3 && !part && !sub && one) o("    vec3 rc = %s%s * vec3(greaterThan(%s, %s + %s));\n", first.c_str(), c.s.c_str(), ra.s.c_str(), rb.s.c_str(), half.c_str());
                else if (scale == 3 && !part) o("    vec3 rc = %s%s * vec3(%s(%s, %s));\n", first.c_str(), c.s.c_str(), sub ? "equal" : "greaterThan", whole(ra).c_str(), whole(rb).c_str());
                else if (!sub && (scale == 0 || scale == 3) && one) {
                    const char *at = scale == 0 ? ".r" : "";
                    o("    %s %s = %s(%s%s > %s%s + %s ? %s : %s);\n", part ? "float" : "vec3", part ? "ra" : "rc", first.c_str(), ra.s.c_str(), at, rb.s.c_str(), at, half.c_str(), c.s.c_str(), part ? "0.0" : "vec3(0.0)");
                } else o("    %s %s = %s(%s %s %s ? %s : %s);\n", part ? "float" : "vec3", part ? "ra" : "rc", first.c_str(), whole(ra).c_str(), sub ? "==" : ">", whole(rb).c_str(), c.s.c_str(), part ? "0.0" : "vec3(0.0)");
                now[part][0] = d.lo, now[part][1] = d.hi + c.hi;
                if (const int least = e >> 19 & 1 ? 0 : -1024, most = e >> 19 & 1 ? 255 : 1023; now[part][0] < least || now[part][1] > most) {
                    o("    %s = clamp(%s, %s, %s);\n", part ? "ra" : "rc", part ? "ra" : "rc", unit(least).c_str(), unit(most).c_str());
                    for (int &v : now[part]) v = std::clamp(v, least, most);
                }
                continue;
            }
            const int times = scale == 3 ? 1 : 1 << scale, bias = bi == 1 ? 128 : bi == 2 ? -128 : 0;
            Val way;
            const bool none = a.is(0) && b.is(0);
            if (c.is(0) || a.s == b.s || none) way = a;
            else if (c.is(255)) way = b;
            else {
                const std::string by = c.lo == c.hi ? form("%.8f", (c.lo + (c.lo >> 7)) / 256.0) : c.s;
                way = {a.is(0) ? b.s + " * " + by : b.is(0) ? "(" + a.s + " - " + a.s + " * " + by + ")" : "(" + a.s + " + (" + b.s + " - " + a.s + ") * " + by + ")", 0, 255};
            }
            int lo = (d.lo + bias) * times + (sub ? -way.hi : way.lo) * times, hi = (d.hi + bias) * times + (sub ? -way.lo : way.hi) * times;
            std::string r = d.is(0) ? "" : d.s;
            if (bias) r = r.empty() ? number(bias, part).s : "(" + r + (bias > 0 ? " + " : " - ") + unit(128) + ")";
            if (!way.is(0)) r = r.empty() ? (sub ? "-(" + way.s + ")" : way.s) : r + (sub ? " - " : " + ") + way.s;
            if (r.empty()) r = number(0, part).s;
            if (times > 1) r = "(" + r + ") * " + std::to_string(times) + ".0";
            if (scale == 3) r = "(" + r + ") * 0.5", lo = lo >> 1, hi = hi >> 1;
            if (const bool most = e >> 19 & 1; most ? lo < 0 || hi > 255 : lo < -1024 || hi > 1023)
                r = "clamp(" + r + (most ? ", 0.0, 1.0)" : ", " + unit(-1024) + ", " + unit(1023) + ")"), lo = std::clamp(lo, most ? 0 : -1024, most ? 255 : 1023), hi = std::clamp(hi, most ? 0 : -1024, most ? 255 : 1023);
            now[part][0] = lo, now[part][1] = hi;
            o("    %s %s = %s;\n", part ? "float" : "vec3", part ? "ra" : "rc", r.c_str());
        }
        const u32 tc = col >> 22 & 3, ta = alp >> 22 & 3;
        memcpy(range[tc][0], now[0], sizeof now[0]), memcpy(range[ta][1], now[1], sizeof now[1]);
        still[tc][0] = still[ta][1] = false;
        o("    %s.rgb = rc; %s.a = ra;\n  }\n", regs[tc], regs[ta]);
    }
    const u32 lc = k.v[K_STAGES + 4 * (stages - 1)] >> 22 & 3, la = k.v[K_STAGES + 4 * (stages - 1) + 1] >> 22 & 3;
    const auto cut = [&](u32 r, u32 part) { return range[r][part][0] < 0 || range[r][part][1] > 255 ? "lowest" : ""; };
    o("  vec4 r = vec4(%s(%s.rgb), %s(%s.a));\n", cut(lc, 0), regs[lc], cut(la, 1), regs[la]);
    if (g_try & 16) o("  r = %s;\n", n_asked ? "s0" : "vec4(1.0)");
    // The alpha test, of the nearest whole number: what each reference is begins half a one below it, and ends half a one above
    const auto test = [](u32 f, const char *from, const char *to) {
        const std::string low = form("r.a < alpha_unit.%s", from), high = form("r.a > alpha_unit.%s", to), least = form("r.a > alpha_unit.%s", from), most = form("r.a < alpha_unit.%s", to);
        return f == 0 ? "false" : f == 1 ? low : f == 2 ? least + " && " + most : f == 3 ? most : f == 4 ? high : f == 5 ? low + " || " + high : f == 6 ? least : "true";
    };
    static const char *joins[4] = {"&&", "||", "!=", "=="};
    if (may_discard) o("  if (!((%s) %s (%s))) discard;\n", test(f0, "x", "y").c_str(), joins[op], test(f1, "z", "w").c_str());
    const bool least_4 = (out & 7) == 1 && !(out & KEEPS_ALPHA), tested = may_discard && !least_4 && (op == 0 ? f0 == 4 || f1 == 4 : op == 1 && f0 == 4 && f1 == 4);  // (more than something: not 0)
    if (out & UNSEEN && !tested) o("  if (r.a < %s) discard;\n", unit(least_4 ? 4 : 0.5).c_str());
    if (kind) o("  r.rgb = mix(r.rgb, fog_unit.rgb, fg);\n");
    if (out >> 4 & 1) o("  r.a = alpha_ref.z * 0.003921568627;\n");
    const bool six = (out & 7) == 1;
    o("  frag = vec4(%s, %s);\n}\n", six && !(out & MIXED) ? "cut(r.rgb)" : "r.rgb", six && !(out & NO_ALPHA) && !(out >> 4 & 1) ? "cut(r.a)" : out & UNASKED ? "1.0" : "r.a");
    return o.s;
}

// The Nintendo 64's (n64/rdp.cpp says what the words are): its combiner, which makes (a - b) * c + d once or twice, and the part of its blender that doesn't need what's
// drawn already. 255 is 1
static std::string chip_shader(const ShaderKey &k) {
    Text o;
    const u32 *const w = &k.v[k.n - 4], gens = k.v[K_TEXGENS];
    const bool twice = w[0] >> 1 & 1, as_it_is = w[0] >> 2 & 1;
    const char *const way = k.v[K_OUT] & STRAIGHT ? "EVEN " : "";
    o("%s", k_block);
    o("WAY(0) %sin vec4 c0;\nWAY(1) %sin vec4 c1;\n", way, way);
    for (u32 t = 0; t < gens; t++) o("WAY(%u) %sin vec2 t%u;\n", 2 + t, way, t);
    o("MAPS uniform sampler2D map[8];\nWAY(0) out vec4 frag;\n");
    o("float chance() { return fract(sin(dot(floor(gl_FragCoord.xy * 0.5), vec2(12.9898, 78.233)) + unit_konst[0].w * 40.0) * 43758.5453); }\n");
    o("void main() {\n");
    for (u32 t = 0; t < gens; t++) o("  vec4 s%u = texture(map[%u], t%u);\n", t, t, t);
    for (u32 t = gens; t < 2; t++) o("  vec4 s%u = vec4(0.0);\n", t);
    o("  vec4 shade = clamp(c0, 0.0, 1.0), r = vec4(0.0);\n");
    if (as_it_is) o("  r = s0;\n");
    else for (u32 n = 0; n <= twice; n++) {
        const u32 hi = w[1], lo = w[2];
        // (each second cycle has the other texture first)
        const char *const first = n ? "s1" : "s0", *const second = n ? "s0" : "s1";
        const auto color = [&](u32 x, u32 which) -> std::string {  // which: a, b, c, d
            const bool c = which == 2;
            switch (x) {
                case 0: return n ? "r.rgb" : "vec3(0.0)";
                case 1: return form("%s.rgb", first);
                case 2: return form("%s.rgb", second);
                case 3: return "unit_color[0].rgb";
                case 4: return "shade.rgb";
                case 5: return "unit_color[1].rgb";
                case 6: return which == 1 ? "unit_konst[1].rgb" : c ? "unit_konst[2].rgb" : "vec3(1.0)";
                case 7: return which == 0 ? "vec3(chance())" : which == 1 ? "unit_konst[0].yyy" : c && n ? "r.aaa" : "vec3(0.0)";
            }
            if (!c || x > 15) return "vec3(0.0)";
            static const char *const more[8] = {"", "", "unit_color[0].aaa", "shade.aaa", "unit_color[1].aaa", "unit_konst[3].xxx", "unit_konst[0].xxx", "unit_konst[0].zzz"};
            return x == 8 ? form("%s.aaa", first) : x == 9 ? form("%s.aaa", second) : more[x - 8];
        };
        const auto alpha = [&](u32 x, bool c) -> std::string {
            switch (x) {
                case 0: return c ? "unit_konst[3].x" : n ? "r.a" : "0.0";
                case 1: return form("%s.a", first);
                case 2: return form("%s.a", second);
                case 3: return "unit_color[0].a";
                case 4: return "shade.a";
                case 5: return "unit_color[1].a";
                case 6: return c ? "unit_konst[0].x" : "1.0";
            }
            return "0.0";
        };
        const auto all = [](const std::string &a, const std::string &b, const std::string &c, const std::string &d, bool three) {
            const std::string none = three ? "vec3(0.0)" : "0.0", one = three ? "vec3(1.0)" : "1.0";
            if (c == none || a == b) return d;
            const std::string by = c == one ? "" : " * " + c;
            if (b == d && b != none) return "mix(" + b + ", " + a + ", " + c + ")";
            const std::string way = b == none ? a + by : a == none ? "-" + b + by : "(" + a + " - " + b + ")" + by;
            return d == none ? way : way + " + " + d;
        };
        const u32 at[2][4] = {{hi >> 20 & 15, lo >> 28, hi >> 15 & 31, lo >> 15 & 7}, {hi >> 5 & 15, lo >> 24 & 15, hi & 31, lo >> 6 & 7}};
        const u32 aa[2][4] = {{hi >> 12 & 7, lo >> 12 & 7, hi >> 9 & 7, lo >> 9 & 7}, {lo >> 21 & 7, lo >> 3 & 7, lo >> 18 & 7, lo & 7}};
        const auto &x = at[n], &y = aa[n];
        o("  r = vec4(%s, %s);\n", all(color(x[0], 0), color(x[1], 1), color(x[2], 2), color(x[3], 3), true).c_str(), all(alpha(y[0], false), alpha(y[1], false), alpha(y[2], true), alpha(y[3], false), false).c_str());
        if (!n && twice) o("  r = clamp(r, -0.5, 1.5);\n");  // (one bit more than eight, and a sign)
    }
    o("  r = clamp(r, 0.0, 1.0);\n");
    const u32 test = w[0] >> 4 & 3, covers = w[0] >> 6 & 3;
    if (test == 1) o("  if (r.a < unit_color[3].a - 0.002) discard;\n");
    else if (test == 2) o("  if (r.a < chance()) discard;\n");
    if (covers) o("  if (r.a < %s) discard;\n", covers == 1 ? "0.5" : "0.125");
    // the blender: its first step, if there are two, and what of the last one is done here
    static const char *const from[4] = {"r.rgb", "r.rgb", "unit_color[3].rgb", "unit_color[2].rgb"}, *const by[4] = {"r.a", "unit_color[2].a", "shade.a", "0.0"};
    const auto blended = [&](u32 m) {
        const u32 p = m & 3, a = m >> 2 & 3, q = m >> 4 & 3, b = m >> 6 & 3;
        const std::string x = a == 3 ? "" : form("%s * %s", from[p], by[a]);
        if (b == 0) return a == 3 ? std::string(from[q]) : form("mix(%s, %s, %s)", from[q], from[p], by[a]);
        if (b == 3) return x.empty() ? std::string("vec3(0.0)") : x;
        return x.empty() ? std::string(from[q]) : x + " + " + from[q];
    };
    if (w[3] >> 8 & 1) o("  r.rgb = %s;\n", blended(w[3] & 255).c_str());
    const u32 last = w[3] >> 9 & 255, how = w[3] >> 17 & 7;
    if (how == 1) o("  r.rgb = %s;\n", blended(last).c_str());
    else if (how == 2) o("  r = vec4(%s, %s);\n", from[last & 3], by[last >> 2 & 3]);       // (over what's there, by this alpha)
    else if (how == 3) o("  r = vec4(%s, %s);\n", from[last >> 4 & 3], by[last >> 2 & 3]);  // (what's there by this alpha, and this over it)
    if (w[0] >> 8 & 1) o("  r.a = 1.0;\n");
    o("  frag = r;\n}\n");
    return o.s;
}

std::string fragment_shader(const ShaderKey &k) {
    if (k.v[K_GEN] & CHIP) return chip_shader(k);
    if (k.v[K_OUT] & QUICK) return quick_shader(k);
    Text o;
    const u32 gen = k.v[K_GEN], gens = k.v[K_TEXGENS], stages = (gen >> 10 & 15) + 1, inds = std::min(gen >> 16 & 7, 4u);
    const u32 out = k.v[K_OUT], zt = k.v[K_ZTEX] >> 2 & 3;
    const u32 f0 = k.v[K_ALPHA] & 7, f1 = k.v[K_ALPHA] >> 3 & 7, op = k.v[K_ALPHA] >> 6 & 3;
    const bool may_discard = !(f0 == 7 && f1 == 7 && op < 2);
    // (the depth is compared and written before the alpha is known when a register says so)
    if (may_discard && out >> 5 & 1 && zt != 1 && zt != 2) o("#extension GL_ARB_shader_image_load_store : require\nlayout(early_fragment_tests) in;\n");
    o("%s", k_block);
    o("WAY(0) in vec4 c0;\nWAY(1) in vec4 c1;\n");
    for (u32 t = 0; t < gens; t++) o("WAY(%u) in vec%u t%u;\n", 2 + t, projected(k, t) ? 3 : 2, t);
    o("MAPS uniform sampler2D map[8];\nWAY(0) out vec4 frag;\n");
    // whole(): the nearest whole number. (The one it's added to is in the program, the one that's taken away in the block: compilers don't see that nothing is left)
    // below(): the one below, of a number with eight bits after its point, at most. (What's taken away first is in the block too: a constant would be put together with the other one, and lost)
    // EXACT: what keeps a compiler from putting sums in another order, where it does (the painters say)
    for (const char *type : {"float", "vec3", "vec4"}) o("%s whole(%s v) { EXACT %s r = v + 12582912.0; return r - fog.w; }\n", type, type, type);
    for (const char *type : {"float", "vec3"}) o("%s low(%s v) { EXACT %s r = v / 256.0 - fog_color.w; return v - 256.0 * whole(r); }\n", type, type, type);
    for (const char *type : {"float", "vec3", "vec4"}) o("%s below(%s v) { EXACT %s r = v - fog_color.w; return whole(r); }\n", type, type, type);
    auto tex = [](u32 m, const std::string &uv) {
        const std::string n = std::to_string(m);
        return "whole(texture(map[" + n + "], (" + uv + ") * tex_scale[" + n + "].xy) * 255.001)";  // (a bit more than 255: from the middle, up)
    };
    o("void main() {\n");
    if (inds) o("  int bump = 0;\n");
    else o("  const int bump = 0;\n");
    o("  vec4 ras0 = whole(clamp(c0, 0.0, 1.0) * 255.001), ras1 = whole(clamp(c1, 0.0, 1.0) * 255.001);\n");
    o("  vec4 prev = color[0], r0 = color[1], r1 = color[2], r2 = color[3], tx = vec4(255.0), rs = vec4(0.0);\n");
    // coordinates in texels
    for (u32 t = 0; t < gens; t++) {
        if (projected(k, t)) o("  vec2 uv%u = t%u.xy / (t%u.z == 0.0 ? 1.0 : t%u.z);\n", t, t, t, t);
        else o("  vec2 uv%u = t%u;\n", t, t);
    }
    if (!gens) o("  vec2 uv0 = vec2(0.0);\n");
    const u32 last = gens ? gens - 1 : 0;
    for (u32 n = 0; n < inds; n++) {
        const u32 ref = k.v[K_IND] >> (6 * n) & 63, m = ref & 7, t = std::min(ref >> 3 & 7, last);
        const u32 sc = k.v[K_SCALE + n / 2] >> (n & 1 ? 8 : 0) & 255;
        const std::string at = "uv" + std::to_string(t) + " / vec2(" + std::to_string(1u << (sc & 15)) + ".0, " + std::to_string(1u << (sc >> 4)) + ".0)";
        o("  ivec3 i%u = ivec3(%s.abg);\n", n, tex(m, at).c_str());
    }
    if (inds) o("  vec2 before = vec2(0.0);\n");
    // A value: three colors or an alpha, and between what it is
    struct Val {
        std::string s;
        int lo, hi;
        std::string cut = {};  // its lowest eight bits, if they're somewhere already
        bool is(int v) const { return lo == v && hi == v; }
    };
    static const char *regs[4] = {"prev", "r0", "r1", "r2"};
    int range[4][2][2];  // of the registers' colors and alphas
    bool still[4][2];     // what they had when the program began
    for (auto &r : range) for (auto &p : r) p[0] = -1024, p[1] = 1023;
    for (auto &r : still) r[0] = r[1] = true;
    auto number = [](int v, bool alpha) { const std::string n = std::to_string(v) + ".0"; return Val{alpha ? "(" + n + ")" : "vec3(" + n + ")", v, v}; };
    auto konst = [&](u32 s, bool alpha) {
        static const char *part[4] = {"r", "g", "b", "a"};
        if (s < 8) return number((8 - s) * 255 / 8 + ((8 - s) * 255 % 8 >= 4), alpha);
        if (s < 12) return number(0, alpha);
        if (s < 16) {
            const std::string v = "[" + std::to_string(s - 12) + (alpha ? "].a" : "].rgb");
            return Val{"konst" + v, -1024, 1023, "konst8" + v};
        }
        const std::string v = "[" + std::to_string((s - 16) & 3) + "]." + part[(s - 16) >> 2 & 3];
        return alpha ? Val{"konst" + v, -1024, 1023, "konst8" + v} : Val{"vec3(konst" + v + ")", -1024, 1023, "vec3(konst8" + v + ")"};
    };
    auto swapped = [](const char *v, u32 s) {
        static const char p[] = "rgba";
        // (the table has R and G in one register's low four bits, B and A in the next one's)
        const char w[] = {p[s & 3], p[s >> 2 & 3], p[s >> 4 & 3], p[s >> 6 & 3], 0};
        return std::string(v) + "." + w;
    };
    for (u32 n = 0; n < stages; n++) {
        const u32 *x = &k.v[K_STAGES + 4 * n], col = x[0], alp = x[1], ref = x[2] & 0x3FF, sel = x[2] >> 10, ind = x[3];
        const u32 map = ref & 7, t = std::min(ref >> 3 & 7, last), chan = ref >> 7 & 7;
        const bool on = ref >> 6 & 1;
        o("  // stage %u\n", n);
        std::string uv = "uv" + std::to_string(t);
        bool added = false;  // a stage after this one adds its coordinate to this one's: it counts without a texture, or an offset, too
        for (u32 j = n + 1; inds && j < stages; j++) added |= k.v[K_STAGES + 4 * j + 3] >> 20 & 1;
        if (added && !(ind & 0x1FFFFF)) o("  before = %s;\n", uv.c_str());
        if (inds && ind & 0x1FFFFF) {
            const u32 st = std::min(ind & 3, inds - 1), fmt = ind >> 2 & 3, bi = ind >> 4 & 7, bump = ind >> 7 & 3, m = ind >> 9 & 15, ws = ind >> 13 & 7, wt = ind >> 16 & 7;
            const u32 bits = fmt == 0 ? 255 : fmt == 1 ? 31 : fmt == 2 ? 15 : 7;
            o("  {\n    ivec3 q = i%u;\n", st);
            if (bump) o("    bump = q.%c & %d;\n", "xyz"[bump - 1], fmt == 0 ? 0xF8 : ~bits & 0xFF);
            o("    q = q & %u;\n", bits);
            const char *add = fmt == 0 ? "-128" : "1";
            o("    q += ivec3(%s, %s, %s);\n", bi & 1 ? add : "0", bi & 2 ? add : "0", bi & 4 ? add : "0");
            o("    vec2 off = vec2(0.0);\n");
            if (m & 3) {
                const u32 id = (m & 3) - 1, kind = m >> 2;
                if (kind == 0) o("    off = vec2(dot(ind[%u].xyz, q), dot(ind[%u].xyz, q)) / 1024.0 * exp2(float(ind[%u].w >> 24) - 17.0);\n", 2 * id, 2 * id + 1, 2 * id);
                else o("    off = %s * float(q.%c) / 256.0 * exp2(float(ind[%u].w >> 24) - 17.0);\n", uv.c_str(), kind == 1 ? 'x' : 'y', 2 * id);
            }
            auto wrap = [&](u32 w, const char *c) {
                if (w == 0) return uv + "." + c;
                if (w == 6) return std::string("0.0");
                return "mod(" + uv + "." + c + ", " + std::to_string(256 >> (w - 1)) + ".0)";
            };
            o("    vec2 at = vec2(%s, %s) + off", wrap(ws, "x").c_str(), wrap(wt, "y").c_str());
            if (ind >> 20 & 1) o(" + before");
            o(";\n    before = at;\n");
            if (on) o("    tx = %s.%s;\n", tex(map, "at").c_str(), swapped("", x[3] >> 24).c_str() + 1);
            o("  }\n");
        } else if (on) o("  tx = %s.%s;\n", tex(map, uv).c_str(), swapped("", x[3] >> 24).c_str() + 1);
        if (!on) o("  tx = vec4(255.0);\n");
        const bool flat = chan != 0 && chan != 1 && chan != 5 && chan != 6;
        if (!flat) o("  rs = %s;\n", chan == 0 ? swapped("ras0", alp >> 24).c_str() : chan == 1 ? swapped("ras1", alp >> 24).c_str() : chan == 5 ? "vec4(bump)" : "vec4(bump | bump >> 5)");
        // where a color or an alpha comes from
        auto from = [&](u32 s, bool alpha) -> Val {
            if (alpha) s = s < 4 ? 2 * s + 1 : s == 4 ? 9 : s == 5 ? 11 : s == 6 ? 14 : 15;
            if (s < 8) {
                const int *r = range[s >> 1][s & 1];
                const std::string v = regs[s >> 1];
                const std::string first = !still[s >> 1][s & 1] ? "" : "color8[" + std::to_string(s >> 1) + (s & 1 ? "].a" : "].rgb");
                return {s & 1 ? (alpha ? v + ".a" : "vec3(" + v + ".a)") : v + ".rgb", r[0], r[1], s & 1 && !alpha && !first.empty() ? "vec3(" + first + ")" : first};
            }
            if (s < 10) return !on ? number(255, alpha) : Val{s == 8 ? "tx.rgb" : alpha ? "tx.a" : "vec3(tx.a)", 0, 255};
            if (s < 12) return flat ? number(0, alpha) : Val{s == 10 ? "rs.rgb" : alpha ? "rs.a" : "vec3(rs.a)", 0, 255};
            return s == 14 ? konst(alpha ? sel >> 5 & 31 : sel & 31, alpha) : number(s == 12 ? 255 : s == 13 ? 128 : 0, alpha);
        };
        o("  {\n");
        Val in[2][3];
        for (u32 part = 0; part < 2; part++) for (u32 j = 0; j < 3; j++) {
            Val v = part ? from(alp >> (13 - 3 * j) & 7, true) : from(col >> (12 - 4 * j) & 15, false);
            if (v.lo < 0 || v.hi > 255) v = {!v.cut.empty() ? v.cut : "low(" + v.s + ")", 0, 255};
            const std::string name = std::string(part ? "a" : "c") + "abc"[j];
            if (v.lo != v.hi) o("    %s %s = %s;\n", part ? "float" : "vec3", name.c_str(), v.s.c_str()), v.s = name;
            in[part][j] = v;
        }
        int now[2][2];
        for (u32 part = 0; part < 2; part++) {
            const u32 e = part ? alp : col, bi = e >> 16 & 3, sub = e >> 18 & 1, scale = e >> 20 & 3;
            const char *type = part ? "float" : "vec3", *res = part ? "ra" : "rc";
            const Val &a = in[part][0], &b = in[part][1], &c = in[part][2], d = from(part ? alp >> 4 & 7 : col & 15, part);
            const Val &ra = in[0][0], &rb = in[0][1];
            int lo, hi;
            std::string r;
            if (bi == 3) {  // comparisons
                const char *cmp = sub ? "==" : ">";
                auto whole = [&](const Val &v) {
                    return scale == 0 ? v.s + ".r" : scale == 1 ? "dot(" + v.s + ".rg, vec2(1.0, 256.0))" : "dot(" + v.s + ", vec3(1.0, 256.0, 65536.0))";
                };
                if (scale < 3) r = d.s + " + (" + whole(ra) + " " + cmp + " " + whole(rb) + " ? " + c.s + (part ? " : 0.0)" : " : vec3(0.0))");
                else if (part) r = d.s + " + (" + a.s + " " + cmp + " " + b.s + " ? " + c.s + " : 0.0)";
                else r = d.s + " + " + c.s + " * vec3(" + (sub ? "equal" : "greaterThan") + "(" + a.s + ", " + b.s + "))";
                lo = d.lo, hi = d.hi + c.hi;
            } else {
                // d + bias, times 1, 2 or 4, and the way from a to b by c / 256, which counts to 256
                const int times = scale == 3 ? 1 : 1 << scale, bias = bi == 1 ? 128 : bi == 2 ? -128 : 0;
                Val way;
                if (c.is(0) || a.s == b.s || (a.is(0) && b.is(0))) way = a;
                else if (c.is(255)) way = b;
                else {
                    const std::string by = c.lo == c.hi ? number(c.lo + (c.lo >> 7), part).s : "(" + c.s + " + step(128.0, " + c.s + "))";
                    const std::string sum = a.is(0) ? b.s + " * " + by : b.is(0) ? a.s + " * (256.0 - " + by + ")" : a.s + " * 256.0 + (" + b.s + " - " + a.s + ") * " + by;
                    // (+ 128, or 127 before it's taken away, and shifted right: the nearest number, and from the middle up, or down. Halves come later: only shifted)
                    if (scale == 3) way = {"below((" + sum + ") / 256.0)", 0, 255};
                    else way = {form("whole((%s) * %.12f)", sum.c_str(), times / 256.0 * (sub ? 1 - 1.0 / (1 << 18) : 1 + 1.0 / (1 << 18))), 0, 255 * times};
                }
                const bool plain = way.s.compare(0, 6, "whole(") && way.s.compare(0, 6, "below(");
                if (plain && times > 1 && !way.is(0)) way = {way.s + " * " + std::to_string(times) + ".0", way.lo * times, way.hi * times};
                lo = (d.lo + bias) * times + (sub ? -way.hi : way.lo), hi = (d.hi + bias) * times + (sub ? -way.lo : way.hi);
                if (!d.is(0)) r = d.s;
                if (bias) r = r.empty() ? number(bias, part).s : "(" + r + (bias > 0 ? " + 128.0)" : " - 128.0)");
                if (!r.empty() && times > 1) r += " * " + std::to_string(times) + ".0";
                if (!way.is(0)) r = r.empty() ? (sub ? "-" + way.s : way.s) : r + (sub ? " - " : " + ") + way.s;
                if (r.empty()) r = number(0, part).s;
                if (scale == 3) r = "below((" + r + ") * 0.5)", lo = lo >> 1, hi = hi >> 1;
            }
            const int least = e >> 19 & 1 ? 0 : -1024, most = e >> 19 & 1 ? 255 : 1023;
            if (lo < least || hi > most) r = "clamp(" + r + ", " + std::to_string(least) + ".0, " + std::to_string(most) + ".0)", lo = std::clamp(lo, least, most), hi = std::clamp(hi, least, most);
            now[part][0] = lo, now[part][1] = hi;
            o("    %s %s = %s;\n", type, res, r.c_str());
        }
        const u32 tc = col >> 22 & 3, ta = alp >> 22 & 3;
        memcpy(range[tc][0], now[0], sizeof now[0]), memcpy(range[ta][1], now[1], sizeof now[1]);
        still[tc][0] = still[ta][1] = false;
        o("    %s.rgb = rc; %s.a = ra;\n  }\n", regs[tc], regs[ta]);
    }
    const u32 lc = k.v[K_STAGES + 4 * (stages - 1)] >> 22 & 3, la = k.v[K_STAGES + 4 * (stages - 1) + 1] >> 22 & 3;
    auto cut = [&](u32 r, u32 part) { return range[r][part][0] < 0 || range[r][part][1] > 255 ? "low" : ""; };
    o("  vec4 r = vec4(%s(%s.rgb), %s(%s.a));\n", cut(lc, 0), regs[lc], cut(la, 1), regs[la]);
    if (g_try & 16) o("  r = vec4(%s);\n", gens ? tex(k.v[K_STAGES + 2] & 7, "uv0").c_str() : "255.0");
    // the alpha test
    auto test = [](u32 f, const char *ref) {
        static const char *ops[8] = {"", "<", "==", "<=", ">", "!=", ">=", ""};
        return f == 0 ? std::string("false") : f == 7 ? std::string("true") : std::string("r.a ") + ops[f] + " " + ref;
    };
    static const char *joins[4] = {"&&", "||", "!=", "=="};
    if (may_discard) o("  if (!((%s) %s (%s))) discard;\n", test(f0, "alpha_ref.x").c_str(), joins[op], test(f1, "alpha_ref.y").c_str());
    if (out & UNSEEN) o("  if (r.a < %s) discard;\n", (out & 7) == 1 && !(out & KEEPS_ALPHA) ? "4.0" : "0.5");
    // depth from the last stage's texture, 8, 16 or 24 bits of it: in place of the pixel's own, or added to it
    if (zt == 1 || zt == 2) {
        static const char *part[4] = {"iz.a", "iz.a << 8 | iz.r", "iz.r << 16 | iz.g << 8 | iz.b", "0"};
        o("  ivec4 iz = ivec4(tx);\n  int zt = ((%s) + int(alpha_ref.w)%s) & 16777215;\n  gl_FragDepth = float(zt) / 16777215.0;\n", part[k.v[K_ZTEX] & 3], zt == 1 ? " + int(gl_FragCoord.z * 16777215.0)" : "");
    }
    // fog
    if (k.v[K_FOG] >> 1 & 7) {
        const u32 kind = k.v[K_FOG] >> 1 & 7;
        o("  float z = gl_FragCoord.z;\n  float ze = %s;\n", k.v[K_FOG] & 1 ? "fog.x * z" : "fog.x / max(fog.y - z, 1e-7)");
        o("  float fg = clamp(ze - fog.z, 0.0, 1.0);\n");
        if (kind == 4) o("  fg = 1.0 - exp2(-8.0 * fg);\n");
        else if (kind == 5) o("  fg = 1.0 - exp2(-8.0 * fg * fg);\n");
        else if (kind == 6) o("  fg = exp2(-8.0 * (1.0 - fg));\n");
        else if (kind == 7) o("  fg = exp2(-8.0 * (1.0 - fg) * (1.0 - fg));\n");
        o((out & 7) == 1 ? "  r.rgb = whole(mix(r.rgb, fog_color.rgb, fg));\n" : "  r.rgb = mix(r.rgb, fog_color.rgb, fg);\n");  // (what it's written to rounds it)
    }
    if (out >> 4 & 1) o("  r.a = alpha_ref.z;\n");
    if ((out & 7) == 1) o("  vec4 six = below(r / 4.0);\n  frag = (six * 4.0 + below(six / 16.0)) / 255.0;\n}\n");  // (RGBA6: and its highest two again below)
    else o("  frag = r / 255.0;\n}\n");
    return o.s;
}

void fill_uniforms(const Gx &g, Uniforms &u, u64 matrices, u32 registers) {
    auto color = [](float *o, u32 v) { for (u32 k = 0; k < 4; k++) o[k] = (v >> (24 - 8 * k) & 255) / 255.0f; };
    for (u64 left = matrices & 0xFFFFFFFFFFFFFull; left; left &= left - 1) {
        const u32 bit = std::countr_zero(left);
        if (bit < 8) memcpy((u8 *)u.mtx + 128 * bit, g.xf + 32 * bit, 128);
        else if (bit >= 40 && bit < 48) memcpy((u8 *)u.post + 128 * (bit - 40), g.xf + 32 * bit, 128);
        else if (bit >= 32 && bit < 35) for (u32 k = 32 * (bit - 32) / 3; k <= (32 * (bit - 32) + 31) / 3; k++) memcpy(u.nrm[k], g.xf + 0x400 + 3 * k, 12);
        else if (bit >= 48) for (u32 l = 2 * (bit - 48); l < 2 * (bit - 48) + 2; l++) {
            const float *x = g.xf + 0x600 + 16 * l;
            color(u.lights[l][0], g.light_color[l]);
            for (u32 p = 0; p < 4; p++) memcpy(u.lights[l][1 + p], x + 4 + 3 * p, 12);
        }
    }
    if (!registers) return;
    const auto is = [&](u32 what) { return registers & what; };
    auto reg = [&](u32 r) { return std::bit_cast<float>(g.xf_reg[r]); };
    if (is(Gx::OF_LIGHT)) for (u32 c = 0; c < 2; c++) color(u.amb[c], g.xf_reg[0x0A + c]), color(u.mat[c], g.xf_reg[0x0C + c]);
    if (is(Gx::OF_PROJ)) {
        memset(u.proj, 0, sizeof u.proj);
        const float p[6] = {reg(0x20), reg(0x21), reg(0x22), reg(0x23), reg(0x24), reg(0x25)};
        u.proj[0][0] = p[0], u.proj[1][1] = p[2], u.proj[2][2] = p[4], u.proj[2][3] = p[5];
        if (g.xf_reg[0x26] & 1) u.proj[0][3] = p[1], u.proj[1][3] = p[3], u.proj[3][3] = 1;
        else u.proj[0][2] = p[1], u.proj[1][2] = p[3], u.proj[3][2] = -1;
    }
    if (is(Gx::OF_VIEW)) {
        const float sx = reg(0x1A), sy = reg(0x1B), ox = reg(0x1D) - 342, oy = reg(0x1E) - 342;
        u.view[0] = sx * 2 / EFB_W, u.view[1] = sy * 2 / EFB_H, u.view[2] = ox * 2 / EFB_W - 1, u.view[3] = oy * 2 / EFB_H - 1;
    }
    if (is(Gx::OF_TEX)) for (u32 t = 0; t < 8; t++) {
        const u32 im = g.bp[(t & 4 ? 0xA8 : 0x88) + (t & 3)], w = (im & 0x3FF) + 1, h = (im >> 10 & 0x3FF) + 1;
        u.tex_scale[t][0] = 1.0f / w, u.tex_scale[t][1] = 1.0f / h, u.tex_scale[t][2] = w, u.tex_scale[t][3] = h;
        u.coord_size[t][0] = (g.bp[0x30 + 2 * t] & 0xFFFF) + 1, u.coord_size[t][1] = (g.bp[0x31 + 2 * t] & 0xFFFF) + 1;
    }
    if (is(Gx::OF_TEV)) for (u32 c = 0; c < 4; c++) for (u32 k = 0; k < 4; k++)
        u.color[c][k] = g.tev_color[c][k], u.konst[c][k] = g.tev_const[c][k], u.color8[c][k] = g.tev_color[c][k] & 255, u.konst8[c][k] = g.tev_const[c][k] & 255;
    if (is(Gx::OF_TEV)) for (const auto &[to, from] : {std::pair{u.unit_color, u.color}, {u.unit_konst, u.konst}, {u.unit_color8, u.color8}, {u.unit_konst8, u.konst8}})
        for (u32 c = 0; c < 4; c++) for (u32 k = 0; k < 4; k++) to[c][k] = from[c][k] * (1 / 255.0f);
    if (is(Gx::OF_IND)) for (u32 m = 0; m < 3; m++) {
        const auto s11 = [](u32 v) { return (s32)(v << 21) >> 21; };
        const u32 a = g.bp[6 + 3 * m], b = g.bp[7 + 3 * m], c = g.bp[8 + 3 * m], scale = (a >> 22 & 3) | (b >> 22 & 3) << 2 | (c >> 22 & 3) << 4;
        const u32 e = scale & 31;  // (it moves the offset so many places less 17 to the left. Programs give a sixth bit, which the chip doesn't look at)
        u.ind[2 * m][0] = s11(a), u.ind[2 * m][1] = s11(b), u.ind[2 * m][2] = s11(c), u.ind[2 * m][3] = e << 24;
        u.ind[2 * m + 1][0] = s11(a >> 11), u.ind[2 * m + 1][1] = s11(b >> 11), u.ind[2 * m + 1][2] = s11(c >> 11), u.ind[2 * m + 1][3] = 0;
        for (u32 j = 2 * m; j < 2 * m + 2; j++) {
            const float by = std::ldexp(1.0f, (int)e - 17) / 1024;
            for (u32 k = 0; k < 3; k++) u.warp[j][k] = u.ind[j][k] * by * 255;
            u.warp[j][3] = (u.ind[j][0] + u.ind[j][1] + u.ind[j][2]) * by * -128;
        }
    }
    if (is(Gx::OF_INDEX)) {
        const u32 a = g.xf_reg[0x18], b = g.xf_reg[0x19];
        for (u32 k = 0; k < 9; k++) u.index[k / 4][k % 4] = (k < 5 ? a >> 6 * k : b >> 6 * (k - 5)) & 63;
    }
    if (is(Gx::OF_ALPHA)) u.alpha_ref[0] = g.bp[0xF3] & 255, u.alpha_ref[1] = g.bp[0xF3] >> 8 & 255, u.alpha_ref[2] = (g.bp[0x42] & 0xFC) | (g.bp[0x42] >> 6 & 3), u.alpha_ref[3] = g.bp[0xF4] & 0xFFFFFF;
    if (is(Gx::OF_ALPHA)) for (u32 k = 0; k < 4; k++) u.alpha_unit[k] = (u.alpha_ref[k / 2] + (k & 1 ? 0.5f : -0.5f)) * (1 / 255.0f);
    if (!is(Gx::OF_FOG)) return;
    const Fog fog = fog_of(g);
    u.fog[0] = fog.a, u.fog[1] = fog.b, u.fog[2] = fog.c, u.fog[3] = 12582912;  // (whole())
    u.fog_by[0] = fog_by_place(g), u.fog_by[1] = 1.5f /* (cut()) */, u.fog_by[2] = u.fog_by[3] = 0;
    for (u32 k = 0; k < 4; k++) u.fog_color[k] = k < 3 ? g.bp[0xF2] >> (16 - 8 * k) & 255 : 0.498f;  // (below())
    for (u32 k = 0; k < 4; k++) u.fog_unit[k] = k < 3 ? u.fog_color[k] * (1 / 255.0f) : 50331648;  // (cut())
}
