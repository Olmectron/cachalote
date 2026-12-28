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
constexpr u32 PER_STAGE = 3;  // color, alpha, and the rest: map, coordinate, channel, constants, swaps, indirect

const char *k_block = R"(
BLOCK uniform U {
    vec4 mtx[64]; vec4 nrm[32]; vec4 post[64]; vec4 lights[40];
    vec4 amb[2]; vec4 mat[2]; vec4 proj[4]; vec4 view;
    vec4 tex_scale[8]; vec4 coord_size[8];
    vec4 color[4]; vec4 konst[4]; vec4 color8[4]; vec4 konst8[4]; ivec4 ind[6]; vec4 alpha_ref; ivec4 index[3]; vec4 fog; vec4 fog_color;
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
static bool can_be_quick(const ShaderKey &k) {  // what compares colors, or takes them for places or depths, wants them exact
    if (k.v[K_GEN] >> 16 & 7 || k.v[K_ZTEX] >> 2 & 3) return false;
    for (u32 n = 0; n <= (k.v[K_GEN] >> 10 & 15); n++) for (u32 part = 0; part < 2; part++) if ((k.v[K_STAGES + 4 * n + part] >> 16 & 3) == 3) return false;
    return true;
}
static ShaderKey renewed(ShaderKey k) {  // (keys of before this was in them, or of the other way)
    k.v[K_OUT] = (k.v[K_OUT] & ~QUICK) | (g_quick_colors && can_be_quick(k) ? QUICK : 0);
    if (k.n > K_POST + 8 && k.v[K_DUAL]) for (u32 t = 0; t < 8; t++) if (t < k.v[K_TEXGENS] && (k.v[K_POST + t] & 0x13F) == NOTHING_AT) k.v[K_POST + t] |= SAME_AFTER;
    return k;
}
// Whether a coordinate is divided for each pixel
static bool projected(const ShaderKey &k, u32 t) {
    const u32 x = k.v[K_TEX + t], type = x >> 4 & 7;
    return type == 1 || (type == 0 && (x >> 1 & 1 || (k.v[K_DUAL] && !(k.v[K_POST + t] & SAME_AFTER))));
}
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

ShaderKey shader_key(const Gx &g, bool alpha_pass) {
    ShaderKey k;
    const u32 gen = g.bp[0], chans = std::min(g.xf_reg[0x09] & 3, 2u), gens = std::min(g.xf_reg[0x3F] & 15, 8u), stages = (gen >> 10 & 15) + 1, inds = std::min(gen >> 16 & 7, 4u);
    k.add(g.layout.mask), k.add((gen & 0x73C00) | (gen & 15)), k.add(chans);
    for (u32 c = 0; c < 4; c++) k.add((c & 1) < chans ? g.xf_reg[0x0E + c] & 0x7FFF : 0);
    k.add(gens), k.add(g.xf_reg[0x12] & 1);
    for (u32 t = 0; t < 8; t++) k.add(t < gens ? g.xf_reg[0x40 + t] : 0);
    const auto nothing = [&] { for (u32 j = 0; j < 12; j++) if (g.xf[0x500 + 4 * NOTHING_AT + j] != (j % 5 ? 0 : 1)) return false; return true; };
    for (u32 t = 0; t < 8; t++) {
        const u32 after = t < gens && k.v[K_DUAL] ? g.xf_reg[0x50 + t] & 0x13F : 0;
        k.add(after == NOTHING_AT && nothing() ? after | SAME_AFTER : after);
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
    if (g_quick_colors && can_be_quick(k)) k.v[K_OUT] |= QUICK;
    return k;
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
    for (u32 t = 0; t < gens; t++) o("WAY(%u) out vec%u t%u;\n", 2 + t, projected(k, t) ? 3 : 2, t);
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
        o("    made[%u] = r, t%u = %s;\n  }\n", t, t, form(projected(k, t) ? "vec3(r.xy * coord_size[%u].xy, r.z)" : "r.xy * coord_size[%u].xy", t).c_str());  // (in texels)
    }
    o("}\n");
    return o.s;
}

std::string fragment_shader(const ShaderKey &k) {
    Text o;
    const u32 gen = k.v[K_GEN], gens = k.v[K_TEXGENS], stages = (gen >> 10 & 15) + 1, inds = std::min(gen >> 16 & 7, 4u);
    const u32 out = k.v[K_OUT], zt = k.v[K_ZTEX] >> 2 & 3;
    const bool quick = out & QUICK;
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
    if (quick) for (const char *type : {"float", "vec3"}) o("%s lowest(%s v) { return low(whole(v)); }\n", type, type);
    auto tex = [](u32 m, const std::string &uv) {
        const std::string n = std::to_string(m);
        return "whole(texture(map[" + n + "], (" + uv + ") * tex_scale[" + n + "].xy) * 255.001)";  // (a bit more than 255: from the middle, up)
    };
    o("void main() {\n");
    if (inds) o("  int bump = 0;\n");
    else o("  const int bump = 0;\n");
    if (quick) o("  vec4 tn = vec4(1.0), rn = vec4(0.0), ran0 = clamp(c0, 0.0, 1.0), ran1 = clamp(c1, 0.0, 1.0), ras0 = ran0 * 255.0, ras1 = ran1 * 255.0;\n");
    else o("  vec4 ras0 = whole(clamp(c0, 0.0, 1.0) * 255.001), ras1 = whole(clamp(c1, 0.0, 1.0) * 255.001);\n");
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
        std::string unit = {}; // it from 0 to 1, if that's somewhere already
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
        } else if (on && quick) o("  tn = texture(map[%u], %s * tex_scale[%u].xy).%s, tx = tn * 255.0;\n", map, uv.c_str(), map, swapped("", x[3] >> 24).c_str() + 1);
        else if (on) o("  tx = %s.%s;\n", tex(map, uv).c_str(), swapped("", x[3] >> 24).c_str() + 1);
        if (!on) o("  tx = vec4(255.0);\n");
        const bool flat = chan != 0 && chan != 1 && chan != 5 && chan != 6;
        if (!flat) o("  rs = %s;\n", chan == 0 ? swapped("ras0", alp >> 24).c_str() : chan == 1 ? swapped("ras1", alp >> 24).c_str() : chan == 5 ? "vec4(bump)" : "vec4(bump | bump >> 5)");
        if (quick && chan < 2) o("  rn = %s;\n", swapped(chan ? "ran1" : "ran0", alp >> 24).c_str());
        // where a color or an alpha comes from
        auto from = [&](u32 s, bool alpha) -> Val {
            if (alpha) s = s < 4 ? 2 * s + 1 : s == 4 ? 9 : s == 5 ? 11 : s == 6 ? 14 : 15;
            if (s < 8) {
                const int *r = range[s >> 1][s & 1];
                const std::string v = regs[s >> 1];
                const std::string first = !still[s >> 1][s & 1] ? "" : "color8[" + std::to_string(s >> 1) + (s & 1 ? "].a" : "].rgb");
                return {s & 1 ? (alpha ? v + ".a" : "vec3(" + v + ".a)") : v + ".rgb", r[0], r[1], s & 1 && !alpha && !first.empty() ? "vec3(" + first + ")" : first};
            }
            if (s < 10) return !on ? number(255, alpha) : Val{s == 8 ? "tx.rgb" : alpha ? "tx.a" : "vec3(tx.a)", 0, 255, {}, s == 8 ? "tn.rgb" : alpha ? "tn.a" : "vec3(tn.a)"};
            if (s < 12) return flat ? number(0, alpha) : Val{s == 10 ? "rs.rgb" : alpha ? "rs.a" : "vec3(rs.a)", 0, 255, {}, s == 10 ? "rn.rgb" : alpha ? "rn.a" : "vec3(rn.a)"};
            return s == 14 ? konst(alpha ? sel >> 5 & 31 : sel & 31, alpha) : number(s == 12 ? 255 : s == 13 ? 128 : 0, alpha);
        };
        o("  {\n");
        Val in[2][3];
        for (u32 part = 0; part < 2; part++) for (u32 j = 0; j < 3; j++) {
            Val v = part ? from(alp >> (13 - 3 * j) & 7, true) : from(col >> (12 - 4 * j) & 15, false);
            if (v.lo < 0 || v.hi > 255) v = {!v.cut.empty() ? v.cut : quick ? "low(whole(" + v.s + "))" : "low(" + v.s + ")", 0, 255};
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
                else if (quick) {
                    const std::string by = c.lo == c.hi ? form("%.8f", (c.lo + (c.lo >> 7)) / 256.0) : chan < 2 || on ? c.unit.empty() ? c.s + " * 0.0039215688" : c.unit : c.s + " * 0.0039215688";
                    way = {a.is(0) ? "(" + b.s + " * (" + by + "))" : "(" + a.s + " + (" + b.s + " - " + a.s + ") * (" + by + "))", 0, 255};
                    if (times > 1) way = {"(" + way.s + " * " + std::to_string(times) + ".0)", 0, 255 * times};
                }
                else {
                    const std::string by = c.lo == c.hi ? number(c.lo + (c.lo >> 7), part).s : "(" + c.s + " + step(128.0, " + c.s + "))";
                    const std::string sum = a.is(0) ? b.s + " * " + by : b.is(0) ? a.s + " * (256.0 - " + by + ")" : a.s + " * 256.0 + (" + b.s + " - " + a.s + ") * " + by;
                    // (+ 128, or 127 before it's taken away, and shifted right: the nearest number, and from the middle up, or down. Halves come later: only shifted)
                    if (scale == 3) way = {"below((" + sum + ") / 256.0)", 0, 255};
                    else way = {form("whole((%s) * %.12f)", sum.c_str(), times / 256.0 * (sub ? 1 - 1.0 / (1 << 18) : 1 + 1.0 / (1 << 18))), 0, 255 * times};
                }
                const bool plain = !(quick && way.s[0] == '(' && !c.is(0) && !c.is(255) && !(a.s == b.s || (a.is(0) && b.is(0)))) && way.s.compare(0, 6, "whole(") && way.s.compare(0, 6, "below(");
                if (plain && times > 1 && !way.is(0)) way = {way.s + " * " + std::to_string(times) + ".0", way.lo * times, way.hi * times};
                lo = (d.lo + bias) * times + (sub ? -way.hi : way.lo), hi = (d.hi + bias) * times + (sub ? -way.lo : way.hi);
                if (!d.is(0)) r = d.s;
                if (bias) r = r.empty() ? number(bias, part).s : "(" + r + (bias > 0 ? " + 128.0)" : " - 128.0)");
                if (!r.empty() && times > 1) r += " * " + std::to_string(times) + ".0";
                if (!way.is(0)) r = r.empty() ? (sub ? "-" + way.s : way.s) : r + (sub ? " - " : " + ") + way.s;
                if (r.empty()) r = number(0, part).s;
                if (scale == 3) r = quick ? "(" + r + ") * 0.5" : "below((" + r + ") * 0.5)", lo = lo >> 1, hi = hi >> 1;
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
    auto cut = [&](u32 r, u32 part) { return range[r][part][0] < 0 || range[r][part][1] > 255 ? quick ? "lowest" : "low" : quick && part && may_discard ? "whole" : ""; };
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

void fill_uniforms(const Gx &g, Uniforms &u, u64 matrices, bool registers) {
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
    for (u32 c = 0; c < 2; c++) color(u.amb[c], g.xf_reg[0x0A + c]), color(u.mat[c], g.xf_reg[0x0C + c]);
    auto reg = [&](u32 r) { return std::bit_cast<float>(g.xf_reg[r]); };
    memset(u.proj, 0, sizeof u.proj);
    const float p[6] = {reg(0x20), reg(0x21), reg(0x22), reg(0x23), reg(0x24), reg(0x25)};
    u.proj[0][0] = p[0], u.proj[1][1] = p[2], u.proj[2][2] = p[4], u.proj[2][3] = p[5];
    if (g.xf_reg[0x26] & 1) u.proj[0][3] = p[1], u.proj[1][3] = p[3], u.proj[3][3] = 1;
    else u.proj[0][2] = p[1], u.proj[1][2] = p[3], u.proj[3][2] = -1;
    const float sx = reg(0x1A), sy = reg(0x1B), ox = reg(0x1D) - 342, oy = reg(0x1E) - 342;
    u.view[0] = sx * 2 / EFB_W, u.view[1] = sy * 2 / EFB_H, u.view[2] = ox * 2 / EFB_W - 1, u.view[3] = oy * 2 / EFB_H - 1;
    for (u32 t = 0; t < 8; t++) {
        const u32 im = g.bp[(t & 4 ? 0xA8 : 0x88) + (t & 3)], w = (im & 0x3FF) + 1, h = (im >> 10 & 0x3FF) + 1;
        u.tex_scale[t][0] = 1.0f / w, u.tex_scale[t][1] = 1.0f / h, u.tex_scale[t][2] = w, u.tex_scale[t][3] = h;
        u.coord_size[t][0] = (g.bp[0x30 + 2 * t] & 0xFFFF) + 1, u.coord_size[t][1] = (g.bp[0x31 + 2 * t] & 0xFFFF) + 1;
    }
    for (u32 c = 0; c < 4; c++) for (u32 k = 0; k < 4; k++) u.color[c][k] = g.tev_color[c][k], u.konst[c][k] = g.tev_const[c][k], u.color8[c][k] = g.tev_color[c][k] & 255, u.konst8[c][k] = g.tev_const[c][k] & 255;
    auto s11 = [](u32 v) { return (s32)(v << 21) >> 21; };
    for (u32 m = 0; m < 3; m++) {
        const u32 a = g.bp[6 + 3 * m], b = g.bp[7 + 3 * m], c = g.bp[8 + 3 * m], scale = (a >> 22 & 3) | (b >> 22 & 3) << 2 | (c >> 22 & 3) << 4;
        const u32 e = scale > 48 ? scale - 32 : scale;  // (it moves the offset so many places less 17 to the left, and 32 of them are none)
        u.ind[2 * m][0] = s11(a), u.ind[2 * m][1] = s11(b), u.ind[2 * m][2] = s11(c), u.ind[2 * m][3] = e << 24;
        u.ind[2 * m + 1][0] = s11(a >> 11), u.ind[2 * m + 1][1] = s11(b >> 11), u.ind[2 * m + 1][2] = s11(c >> 11), u.ind[2 * m + 1][3] = 0;
    }
    const u32 a = g.xf_reg[0x18], b = g.xf_reg[0x19];
    for (u32 k = 0; k < 9; k++) u.index[k / 4][k % 4] = (k < 5 ? a >> 6 * k : b >> 6 * (k - 5)) & 63;
    u.alpha_ref[0] = g.bp[0xF3] & 255, u.alpha_ref[1] = g.bp[0xF3] >> 8 & 255, u.alpha_ref[2] = g.bp[0x42] & 255, u.alpha_ref[3] = g.bp[0xF4] & 0xFFFFFF;
    // Fog: a / (b - z) - c, or a * z - c. The chip has z in 24 bits and shifts it right before it takes it from b.
    auto f20 = [](u32 v) { return std::bit_cast<float>((v >> 19 & 1) << 31 | (v >> 11 & 255) << 23 | (v & 0x7FF) << 12); };
    const float shift = (float)(1u << std::min(g.bp[0xF0] & 31, 24u));
    u.fog[0] = f20(g.bp[0xEE]) * (g.bp[0xF1] >> 20 & 1 ? 1 : shift), u.fog[1] = g.bp[0xEF] * shift / 16777216.0f, u.fog[2] = f20(g.bp[0xF1]), u.fog[3] = 12582912;  // (whole())
    for (u32 k = 0; k < 4; k++) u.fog_color[k] = k < 3 ? g.bp[0xF2] >> (16 - 8 * k) & 255 : 0.498f;  // (below())
}
