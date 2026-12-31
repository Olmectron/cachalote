// Cafe's graphics library, GX2: each function writes packets for the chip in the program's memory, in a list of ours or, between
// GX2BeginDisplayList and GX2EndDisplayList, in the program's.
#include <algorithm>
#include <bit>
#include <cmath>

#include "latte.h"

void gpu_copy_now(const b32 *packet);  // wiiu/gpu.cpp
Thread *system_thread(const char *name, void (*next)(Cpu &), u32 priority, u32 affinity);  // wiiu/os.cpp
namespace {
struct Surface {  // the program's
    b32 dim, width, height, depth, mips, format, aa, use, image_size, image, mip_size, mipmaps, mode, swizzle, align, pitch, level_at[13];
};
struct Texture { Surface s; b32 first_mip, mips, first_slice, slices, sel, regs[5]; };
struct ColorBuffer { Surface s; b32 mip, first_slice, slices, aa, aa_size, regs[5]; };
struct DepthBuffer { Surface s; b32 mip, first_slice, slices, hiz, hiz_size; bf clear; b32 stencil, regs[7]; };
struct Attribute { b32 location, buffer, offset, format, per_instance, divisor, sel, swap; };
struct FetchShader { b32 kind, resources, size, program, count, divisors, divisor[2]; };
struct VertexShader { b32 regs[52], size, program, mode, blocks[2], vars[2], values[2], loops[2], samplers[2], attributes[2], ring_item, streams, stride[4], buffer[4]; };
struct PixelShader { b32 regs[41], size, program, mode, blocks[2], vars[2], values[2], loops[2], samplers[2], buffer[4]; };
struct GeometryShader { b32 regs[19], size, program, copy_size, copy, mode, blocks[2], vars[2], values[2], loops[2], samplers[2], ring_item, streams, stride[4], buffer[8]; };
static_assert(sizeof(Surface) == 0x74 && sizeof(Texture) == 0x9C && sizeof(ColorBuffer) == 0x9C && sizeof(DepthBuffer) == 0xAC && sizeof(VertexShader) == 0x134 && sizeof(FetchShader) == 0x20);

// ---- where packets go: a list of each processor's, or the program's own
struct List { b32 *at = nullptr, *end = nullptr, *from = nullptr; };
// (ours is in parts: the chip may still be reading the ones before)
List g_ours, g_theirs[CORES];
constexpr u32 PARTS = 8, PART_WORDS = (1 << 20) / PARTS;
u32 g_called;  // words in lists of the program's that have been called since something was sent
u32 g_sent, g_part = PARTS - 1, g_part_sent[PARTS];  // how many lists have gone, and which was each part's last
bool passed(u32 list) { return (s32)(g_chip_done.load(std::memory_order_acquire) - list) >= 0; }
void next_part() {
    g_part = (g_part + 1) % PARTS;
    if (!passed(g_part_sent[g_part])) plat_chip_wait(g_part_sent[g_part]);
    g_ours.from = g_ours.at = at<b32>(SHARED_BASE + g_part * PART_WORDS * 4), g_ours.end = g_ours.from + PART_WORDS;
}
void send() {
    if (g_ours.at == g_ours.from) return;
    g_part_sent[g_part] = ++g_sent, gpu_run(ea(g_ours.from), (u32)(g_ours.at - g_ours.from)), g_ours.from = g_ours.at, g_called = 0;
}
// (Most of what's here is called without the system's lock: a processor's list is only its own, and ours is the one's that began all this. As with the console's)
u32 g_nowhere;
b32 *room(u32 words) {
    List &t = g_theirs[g_mine->core];
    if (t.from) {
        if (t.at + words <= t.end) return std::exchange(t.at, t.at + words);
        static std::atomic<bool> told;
        if (!told.exchange(true)) LOG("[gx2] a list of the program's is too small\n");
        return at<b32>(g_nowhere);
    }
    if (!g_ours.from || g_ours.at + words > g_ours.end) send(), next_part();
    return std::exchange(g_ours.at, g_ours.at + words);
}
template <class... T> void put(u32 op, T... v) {
    b32 *p = room(1 + sizeof...(v));
    *p++ = packet(op, sizeof...(v)), ((*p++ = std::bit_cast<u32>(v)), ...);
}
template <class... T> void reg(u32 first, T... v) { put(PK_SET_CONTEXT, first, v...); }
void regs(u32 op, u32 first, const b32 *from, u32 n) {
    if (!n) return;
    b32 *p = room(2 + n);
    *p++ = packet(op, 1 + n), *p++ = first, memcpy(p, from, 4 * n);
}

// ---- pictures
Surf surf(const Surface *s, bool depth = false) {
    Surf t;
    t.dim = s->dim, t.width = s->width, t.height = s->height, t.depth = std::max(1u, (u32)s->depth), t.mips = std::max(1u, (u32)s->mips), t.format = s->format, t.aa = s->aa, t.mode = s->mode;
    t.is_depth = depth || s->use & 4, t.swizzle = s->swizzle >> 8 & 7, t.pitch = s->pitch, t.image = s->image, t.mipmaps = s->mipmaps;
    return t;
}
void GX2CalcSurfaceSizeAndAlignment(Surface *s) {
    Surf t = surf(s);
    t.pitch = 0;
    Level l[14];
    if (t.mips > 14) t.mips = 14;
    const bool any = !t.mode;
    if (any) t.mode = t.dim == DIM_1D ? TILE_LINEAR : t.dim == DIM_3D ? TILE_2D_THICK : TILE_2D;
    // What's smaller than a tile of tiles both ways has none, when no mode's asked for. (Not one way only: programs give the mode of their files' pictures after
    // this has given the pitch, and of a high and narrow one the pitch has to be that of tiles of tiles)
    const Level first = level_of(t, 0);
    if (any && mode_macro(first.mode) && first.width < first.pitch && first.height < 16 && !t.is_depth && !(s->use & 2)) t.mode = mode_thickness(first.mode) > 1 ? TILE_1D_THICK : TILE_1D;
    const u32 rest = levels_of(t, l);
    s->mode = l[0].mode, s->pitch = l[0].pitch, s->align = l[0].align, s->image_size = l[0].size, s->mip_size = t.mips > 1 ? rest : 0;
    for (u32 k = 0; k < 13; k++) s->level_at[k] = k + 1 < t.mips ? (k ? l[k + 1].at : (l[0].size + l[1].align - 1) / l[1].align * l[1].align) : 0;
    u32 small = 13;  // the first level that isn't of tiles of tiles
    for (u32 k = 0; k < t.mips; k++) if (!mode_macro(l[k].mode)) { small = k; break; }
    s->swizzle = (s->swizzle & 0xFFFF) | (mode_macro(l[0].mode) ? small : 0) << 16;
}
void GX2SetSurfaceSwizzle(Surface *s, u32 v) { if (mode_macro(s->mode)) s->swizzle = (s->swizzle & ~0xFFu << 8) | (v & 255) << 8; }

void GX2InitTextureRegs(Texture *t) {
    const Surface &s = t->s;
    if (!t->slices) t->slices = 1;
    if (!t->mips) t->mips = 1;
    const u32 f = s.format, kind = f >> 8, w = std::max(1u, (u32)s.width), h = std::max(1u, (u32)s.height), sel = t->sel, dim = s.dim;
    const u32 d = dim == DIM_CUBE ? std::max(6u, (u32)s.depth) / 6 : dim == DIM_3D || dim >= DIM_1D_ARRAY ? std::max(1u, (u32)s.depth) : 1;
    const u32 pitch = std::max(1u, format_blocks(f) ? s.pitch * 4 : (u32)s.pitch), sign = kind == 2 || kind == 3 ? 0x55 : 0;
    t->regs[0] = dim | s.mode << 3 | (s.use & 4 ? 1 : 0) << 7 | (std::max(1u, pitch / 8) - 1) << 8 | (w - 1) << 19;
    t->regs[1] = ((h - 1) & 0x1FFF) | (d - 1) << 13 | (f & 63) << 26;
    t->regs[2] = sign | (kind & 1 ? 1 : kind == 8 ? 2 : 0) << 8 | (kind & 1 ? 1 : 0) << 10 | (kind == 4 ? 1 : 0) << 11 | 2 << 14 | (sel >> 24 & 7) << 16 | (sel >> 16 & 7) << 19 | (sel >> 8 & 7) << 22 |
                 (sel & 7) << 25 | (u32)t->first_mip << 28;
    t->regs[3] = ((u32)t->first_mip + t->mips - 1) | (u32)t->first_slice << 4 | ((u32)t->first_slice + t->slices - 1) << 17;
    t->regs[4] = 4 << 2 | 2u << 30;
}
void set_texture(u32 stage, const Texture *t, u32 unit) {
    const u32 low = mode_macro(t->s.mode) ? t->s.swizzle >> 8 & 7 : 0;
    put(PK_SET_RESOURCE, (RES_BASE[stage] + unit) * 7, (u32)t->regs[0], (u32)t->regs[1], t->s.image >> 8 | low, t->s.mipmaps >> 8, (u32)t->regs[2], (u32)t->regs[3], (u32)t->regs[4]);
}
void GX2SetPixelTexture(const Texture *t, u32 unit) { set_texture(STAGE_PS, t, unit); }
void GX2SetVertexTexture(const Texture *t, u32 unit) { set_texture(STAGE_VS, t, unit); }
void GX2SetGeometryTexture(const Texture *t, u32 unit) { set_texture(STAGE_GS, t, unit); }

void GX2InitColorBufferRegs(ColorBuffer *c) {
    const Surface &s = c->s;
    c->regs[0] = (std::max(8u, (u32)s.pitch) / 8 - 1) | (std::max(64u, s.pitch * s.height) / 64 - 1) << 10;
    c->regs[1] = (s.format & 63) << 2 | s.mode << 8, c->regs[2] = (u32)c->first_slice | ((u32)c->first_slice + c->slices - 1) << 13, c->regs[3] = 0, c->regs[4] = 0;
}
void GX2InitDepthBufferRegs(DepthBuffer *d) {
    const Surface &s = d->s;
    for (b32 &r : d->regs) r = 0;
    d->regs[0] = (std::max(8u, (u32)s.pitch) / 8 - 1) | (std::max(64u, s.pitch * s.height) / 64 - 1) << 10;
}
void GX2InitDepthBufferHiZEnable(DepthBuffer *, u32) {}
void GX2CalcColorBufferAuxInfo(ColorBuffer *, b32 *size, b32 *align) { *size = 0x800, *align = 0x800; }
void GX2CalcDepthBufferHiZInfo(DepthBuffer *d, b32 *size, b32 *align) { if (size) *size = std::max(0x800u, d->s.pitch * d->s.height / 16 + 0x7FF & ~0x7FFu); if (align) *align = 0x800; }

template <class T> void put_target(b32 *p, const T *c) {
    const Surface &s = c->s;
    const u32 v[] = {s.dim, s.width, s.height, s.depth, s.mips, s.format, s.aa, s.mode, s.swizzle, s.pitch, s.image, s.mipmaps, c->mip, c->first_slice, c->slices};
    for (u32 k = 0; k < 15; k++) p[k] = v[k];
}
void GX2SetColorBuffer(const ColorBuffer *c, u32 which) { b32 *p = room(17); p[0] = packet(PK_COLOR, 16), p[1] = which, put_target(p + 2, c); }
void GX2SetDepthBuffer(const DepthBuffer *d) { b32 *p = room(17); p[0] = packet(PK_DEPTH, 16), p[1] = 0, put_target(p + 2, d); }
enum : u32 { CLEAR_DEPTH = 1, CLEAR_STENCIL = 2, CLEAR_COLOR = 4 };
void clear(const ColorBuffer *c, const DepthBuffer *d, u32 what, const float *v, float depth, u32 stencil) {
    b32 *p = room(38);
    p[0] = packet(PK_CLEAR, 37), p[1] = what;
    for (u32 k = 0; k < 4; k++) p[2 + k] = std::bit_cast<u32>(v[k]);
    p[6] = std::bit_cast<u32>(depth), p[7] = stencil;
    if (c) put_target(p + 8, c); else memset(p + 8, 0, 60);
    if (d) put_target(p + 23, d); else memset(p + 23, 0, 60);
}
void GX2ClearColor(const ColorBuffer *c, float r, float g, float b, float a) { const float v[4] = {r, g, b, a}; clear(c, nullptr, CLEAR_COLOR, v, 0, 0); }
void GX2ClearDepthStencilEx(const DepthBuffer *d, float depth, u32 stencil, u32 what) { const float v[4]{}; clear(nullptr, d, what & 3, v, depth, stencil & 255); }
void GX2ClearBuffersEx(const ColorBuffer *c, const DepthBuffer *d, float r, float g, float b, float a, float depth, u32 stencil, u32 what) {
    const float v[4] = {r, g, b, a};
    clear(c, d, CLEAR_COLOR | (what & 3), v, depth, stencil & 255);
}
void GX2SetClearDepthStencil(DepthBuffer *d, float depth, u32 stencil) { d->clear = depth, d->stencil = stencil & 255; }
void GX2CopySurface(const Surface *a, u32 mip, u32 slice, const Surface *b, u32 to_mip, u32 to_slice) {
    struct Plain { const Surface &s; b32 mip, first_slice, slices; };
    Plain x{*a, {}, {}, {}}, y{*b, {}, {}, {}};
    x.mip = mip, x.first_slice = slice, x.slices = 1, y.mip = to_mip, y.first_slice = to_slice, y.slices = 1;
    const bool here = a->mode == 16 || b->mode == 16;
    b32 now0[33], *p = here ? now0 : room(33);
    p[0] = packet(PK_COPY, 32), p[1] = a->use & 4 ? 1 : 0, p[2] = b->use & 4 ? 1 : 0, put_target(p + 3, &x), put_target(p + 18, &y);
    if (here) gpu_copy_now(p + 1);
}
void GX2CopySurfaceEx(const Surface *a, u32 mip, u32 slice, const Surface *b, u32 to_mip, u32 to_slice, u32 n, const bs32 *from, const bs32 *to) {
    bool whole = !n;
    for (u32 k = 0; k < n; k++) whole |= from[4 * k] == to[2 * k] && from[4 * k + 1] == to[2 * k + 1];  // (at the same places, what's around them is the same or is to be written yet)
    if (static bool told; !whole && !std::exchange(told, true)) LOG("[gx2] pieces of a picture copied to other places of another aren't done\n");
    if (whole) GX2CopySurface(a, mip, slice, b, to_mip, to_slice);
}
// (pictures here have one sample a pixel whatever they're said to have: what's drawn there is what it comes to)
void GX2ResolveAAColorBuffer(const ColorBuffer *c, const Surface *to, u32 mip, u32 slice) { GX2CopySurface(&c->s, c->mip, c->first_slice, to, mip, slice); }
u32 GX2RCreateSurfaceUserMemory(Surface *s, u32 image, u32 mipmaps, u32 use) { return GX2CalcSurfaceSizeAndAlignment(s), s->image = image, s->mipmaps = mipmaps, s->use = s->use | use, 1; }
void GX2RInvalidateSurface(const Surface *s, s32 level, u32) { if (level <= 0 && s->image) gpu_changed(s->image, s->image_size); if (level && s->mipmaps) gpu_changed(s->mipmaps, s->mip_size); }
u32 GX2GetSurfaceSwizzle(const Surface *s) { return mode_macro(s->mode) ? s->swizzle >> 8 & 255 : 0; }
u32 GX2GetSurfaceFormatBits(u32 format) { return format_bits(format); }
u32 GX2SurfaceIsCompressed(u32 format) { return format_blocks(format); }
u32 GX2GetSystemTVScanMode() { return 4; }     // 720 lines
u32 GX2GetSystemTVAspectRatio() { return 1; }  // 16:9
void GX2SetTVEnable(u32 on) { LOG("[gx2] the television %s at field %llu\n", on ? "on" : "off", (unsigned long long)g_cafe.fields); if (on) g_cafe.seen = true; }
// What's shown is kept in pictures the program says the format of. Of an sRGB one it's what's written there that's turned from light, and not by the program
u32 g_shown[2];
void GX2SetTVBuffer(u32, u32, u32, u32 format, u32) { if (std::exchange(g_shown[0], format) != format) LOG("[gx2] the television's pictures are of format %03x\n", format); }
void GX2SetDRCBuffer(u32, u32, u32, u32 format, u32) { if (std::exchange(g_shown[1], format) != format) LOG("[gx2] the GamePad's pictures are of format %03x\n", format); }
void GX2CopyColorBufferToScanBuffer(const ColorBuffer *c, u32 to) { b32 *p = room(18); p[0] = packet(PK_SCAN, 17), p[1] = to, put_target(p + 2, c), p[17] = g_shown[to == 4] >> 8 == 4; }

// ---- samplers
struct Sampler { b32 r[3]; };
void bits(b32 &r, u32 at, u32 n, u32 v) { const u32 m = ((1u << n) - 1) << at; r = (r & ~m) | (v << at & m); }
void GX2InitSampler(Sampler *s, u32 clamp, u32 filter) {
    s->r[0] = clamp | clamp << 3 | clamp << 6 | filter << 9 | filter << 12, s->r[1] = 0x3FF << 10, s->r[2] = 1u << 31;
}
void GX2InitSamplerClamping(Sampler *s, u32 x, u32 y, u32 z) { bits(s->r[0], 0, 9, x | y << 3 | z << 6); }
void GX2InitSamplerBorderType(Sampler *s, u32 v) { bits(s->r[0], 22, 2, v); }
void GX2InitSamplerXYFilter(Sampler *s, u32 mag, u32 min, u32 aniso) { bits(s->r[0], 9, 3, mag | (aniso ? 4 : 0)), bits(s->r[0], 12, 3, min | (aniso ? 4 : 0)), bits(s->r[0], 19, 3, aniso); }
void GX2InitSamplerZMFilter(Sampler *s, u32 z, u32 mip) { bits(s->r[0], 15, 2, z), bits(s->r[0], 17, 2, mip); }
void GX2InitSamplerDepthCompare(Sampler *s, u32 f) { bits(s->r[0], 26, 3, f); }
void GX2InitSamplerLOD(Sampler *s, float least, float most, float bias) {
    const auto v = [](float x, float a, float b) { return (s32)(std::clamp(x, a, b) * 64); };
    s->r[1] = v(least, 0, 15.98f) | v(most, 0, 15.98f) << 10 | (v(bias, -32, 31.98f) & 0xFFF) << 20;
}
void set_sampler(u32 stage, const Sampler *s, u32 unit) { put(PK_SET_SAMPLER, (stage * 18 + unit) * 3, (u32)s->r[0], (u32)s->r[1], (u32)s->r[2]); }
void GX2SetPixelSampler(const Sampler *s, u32 unit) { set_sampler(STAGE_PS, s, unit); }
void GX2SetVertexSampler(const Sampler *s, u32 unit) { set_sampler(STAGE_VS, s, unit); }
void GX2SetGeometrySampler(const Sampler *s, u32 unit) { set_sampler(STAGE_GS, s, unit); }
void GX2SetPixelSamplerBorderColor(u32 unit, float r, float g, float b, float a) { put(PK_BORDER, STAGE_PS * 18 + unit, r, g, b, a); }
void GX2SetVertexSamplerBorderColor(u32 unit, float r, float g, float b, float a) { put(PK_BORDER, STAGE_VS * 18 + unit, r, g, b, a); }
void GX2SetGeometrySamplerBorderColor(u32 unit, float r, float g, float b, float a) { put(PK_BORDER, STAGE_GS * 18 + unit, r, g, b, a); }

// ---- shaders, and what they read
// A program that reads vertices: a clause for each 16 attributes, and a return; then each attribute's reading. (Some games make theirs without asking.)
u32 fetch_begins(u32 n) { return ((n + 15) / 16 + 1) * 8 + 15 & ~15u; }
u32 GX2CalcFetchShaderSizeEx(u32 n, u32, u32) { return fetch_begins(n) + 16 * n; }  // (no more than that: programs make thousands and count on it)
void GX2InitFetchShaderEx(FetchShader *f, b32 *to, u32 n, const Attribute *a, u32 kind) {
    memset(f, 0, sizeof *f), f->kind = kind, f->size = GX2CalcFetchShaderSizeEx(n, 0, 0), f->program = ea(to), f->count = n;
    u32 *w = (u32 *)to;  // (the chip's words are little endian)
    memset(w, 0, f->size);
    const u32 begin = fetch_begins(n), clauses = (n + 15) / 16;
    for (u32 k = 0; k < clauses; k++) { const u32 m = std::min(16u, n - 16 * k) - 1; w[2 * k] = (begin + 256 * k) / 8, w[2 * k + 1] = 3 << 23 | (m & 7) << 10 | (m >> 3) << 19; }
    w[2 * clauses + 1] = 0x8A000000;
    for (u32 k = 0; k < n; k++) {
        const Attribute &x = a[k];
        static const u8 k_format[20] = {1, 2, 5, 6, 7, 13, 14, 15, 16, 22, 26, 25, 29, 30, 31, 32, 47, 48, 34, 35}, k_bytes[20] = {1, 1, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 16, 16},
                        k_swap[20] = {0, 0, 1, 1, 0, 2, 2, 1, 1, 2, 0, 2, 2, 2, 1, 1, 2, 2, 2, 2};
        const u32 format = std::min(19u, x.format & 63), kind = x.format >> 8, sel = x.sel;
        u32 *p = w + begin / 4 + 4 * k;
        p[0] = 1 | (x.per_instance ? 1 << 5 | 3 << 24 : 0) | (x.buffer + 0xA0) << 8 | (u32)(k_bytes[format] - 1) << 26;
        p[1] = (x.location & 255) | (sel >> 24 & 7) << 9 | (sel >> 16 & 7) << 12 | (sel >> 8 & 7) << 15 | (sel & 7) << 18 | (u32)k_format[format] << 22 | (kind & 1 ? 1 : kind & 8 ? 2 : 0) << 28 | (kind >> 1 & 1) << 30;
        p[2] = (x.offset & 0xFFFF) | (x.swap == 3 ? k_swap[format] : x.swap & 3) << 16 | 1 << 19;
    }
}
void GX2SetFetchShader(const FetchShader *f) { reg(R_PGM_FS, f->program >> 8); }
// (The first values a shader's file gives its uniforms aren't put by these functions: there are programs that give them where they were in the file, not in memory)
void initial(u32 stage, const b32 *loops) {
    if (loops[0] && loops[1]) for (u32 k = 0; k < loops[0]; k++) { const b32 *v = at<b32>(loops[1]) + 2 * k; put(PK_SET_LOOP, stage * 32 + v[0] / 4, (u32)v[1]); }
}
void GX2SetVertexShader(const VertexShader *v) {
    const b32 *r = v->regs;
    if (v->mode == 2) reg(R_PGM_ES, v->program >> 8, v->size >> 3), reg(R_RESOURCES_ES, (u32)r[0]);
    else {
        reg(R_PGM_VS, v->program >> 8, v->size >> 3), reg(R_RESOURCES_VS, (u32)r[0]), reg(R_VS_OUT_CONFIG, (u32)r[2]), reg(R_VS_OUT_CNTL, (u32)r[14]);
        regs(PK_SET_CONTEXT, R_VS_OUT_ID, r + 4, std::min(10u, (u32)r[3]));
    }
    reg(R_PRIMITIVE_ID, (u32)r[1]), reg(R_SEMANTIC_CLEAR, (u32)r[15]), regs(PK_SET_CONTEXT, R_SEMANTIC, r + 17, std::min(32u, (u32)r[16]));
    initial(STAGE_VS, v->loops);
}
void GX2SetPixelShader(const PixelShader *p) {
    const b32 *r = p->regs;
    reg(R_PGM_PS, p->program >> 8, p->size >> 3), reg(R_RESOURCES_PS, (u32)r[0], (u32)r[1]), reg(R_PS_IN_CONTROL_0, (u32)r[2], (u32)r[3]);
    regs(PK_SET_CONTEXT, R_PS_INPUT, r + 5, std::min(32u, (u32)r[4])), reg(R_SHADER_MASK, (u32)r[37]), reg(R_CB_SHADER, (u32)r[38]), reg(R_DB_SHADER, (u32)r[39]), reg(R_INPUT_Z, (u32)r[40]);
    initial(STAGE_PS, p->loops);
}
void GX2SetGeometryShader(const GeometryShader *g) {
    const b32 *r = g->regs;
    reg(R_PGM_GS, g->program >> 8, g->size >> 3), reg(R_RESOURCES_GS, (u32)r[0]), reg(R_GS_OUT, (u32)r[1]), reg(R_GS_MODE, (u32)r[2]), reg(R_VS_OUT_CNTL, (u32)r[3]), reg(R_RESOURCES_VS, (u32)r[4]);
    reg(R_GS_VERT_ITEMSIZE, (u32)r[5]), reg(R_VS_OUT_CONFIG, (u32)r[6]), regs(PK_SET_CONTEXT, R_VS_OUT_ID, r + 8, std::min(10u, (u32)r[7])), reg(R_PGM_VS, g->copy >> 8, g->copy_size >> 3);
    initial(STAGE_GS, g->loops);
}
void GX2SetShaderModeEx(u32 mode) { reg(R_MODE, mode); }
void block(u32 stage, u32 at0, u32 size, u32 data) {
    constexpr u32 k_at[3] = {R_ALU_PS, R_ALU_VS, R_ALU_GS}, k_size[3] = {R_ALU_SIZE_PS, R_ALU_SIZE_VS, R_ALU_SIZE_GS};
    if (at0 < 16) reg(k_at[stage] + at0, data >> 8), reg(k_size[stage] + at0, (size + 255) >> 8);
}
void GX2SetVertexUniformBlock(u32 n, u32 size, u32 data) { block(STAGE_VS, n, size, data); }
void GX2SetPixelUniformBlock(u32 n, u32 size, u32 data) { block(STAGE_PS, n, size, data); }
void GX2SetGeometryUniformBlock(u32 n, u32 size, u32 data) { block(STAGE_GS, n, size, data); }
void GX2SetVertexUniformReg(u32 n, u32 count, const b32 *v) { regs(PK_SET_CONST, 0x400 + (n & 0x3FF), v, count); }
void GX2SetPixelUniformReg(u32 n, u32 count, const b32 *v) { regs(PK_SET_CONST, n & 0x3FF, v, count); }
void GX2SetAttribBuffer(u32 n, u32 size, u32 stride, u32 data) { put(PK_SET_RESOURCE, (RES_FETCH + n) * 7, data, size - 1, stride << 8, 0u, 0u, 0u, 3u << 30); }
u32 gprs(u32 r) { return r & 255; }
u32 GX2GetVertexShaderGPRs(const VertexShader *s) { return gprs(s->regs[0]); }
u32 GX2GetVertexShaderStackEntries(const VertexShader *s) { return s->regs[0] >> 8 & 255; }
u32 GX2GetPixelShaderGPRs(const PixelShader *s) { return gprs(s->regs[0]); }
u32 GX2GetPixelShaderStackEntries(const PixelShader *s) { return s->regs[0] >> 8 & 255; }
u32 GX2GetGeometryShaderGPRs(const GeometryShader *s) { return gprs(s->regs[0]); }
u32 GX2GetGeometryShaderStackEntries(const GeometryShader *s) { return s->regs[0] >> 8 & 255; }
u32 GX2CalcGeometryShaderInputRingBufferSize(u32) { return 0x1000; }   // (nothing is ever kept there)
u32 GX2CalcGeometryShaderOutputRingBufferSize(u32) { return 0x1000; }

void GX2DrawEx(u32 mode, u32 n, u32 first, u32 instances) { put(PK_DRAW, mode, n, 0u, 0u, first, instances); }
void GX2DrawIndexedEx(u32 mode, u32 n, u32 kind, u32 indices, u32 first, u32 instances) { put(PK_DRAW, mode, n, indices, kind, first, instances); }
void GX2DrawIndexedImmediateEx(u32 mode, u32 n, u32 kind, const u8 *indices, u32 first, u32 instances) {  // (its indices go in the list: they aren't where they are for long)
    const u32 bytes = n * (kind & 1 ? 4 : 2), words = (bytes + 3) / 4;
    if (!n || words > 0x3000) return;
    b32 *const p = room(1 + words);
    p[0] = packet(PK_NOTHING, words), memcpy(p + 1, indices, bytes), GX2DrawIndexedEx(mode, n, kind, ea(p + 1), first, instances);
}
void GX2DrawEx2(u32 mode, u32 n, u32 first, u32 instances, u32) { GX2DrawEx(mode, n, first, instances); }

// ---- the rest of what a drawing depends on
void GX2SetViewport(float x, float y, float w, float h, float n, float f) {
    reg(R_VIEW, w / 2, x + w / 2, -h / 2, y + h / 2, (f - n) / 2, (f + n) / 2), reg(R_ZMIN, std::min(n, f), std::max(n, f));
}
// (each of them can be written in a structure of the program's first, and given to the chip after)
u32 scissor_to(u32 x, u32 y) { return x | y << 16; }
u32 blend_of(u32 src, u32 dst, u32 op, u32 apart, u32 asrc, u32 adst, u32 aop) { return src | op << 5 | dst << 8 | asrc << 16 | aop << 21 | adst << 24 | (apart ? 1 : 0) << 29; }
u32 color_of(u32 logic, u32 blend, u32 multi, u32 on) { return (multi ? 2 : 0) | (on ? 0 : 1) << 4 | 1 << 7 | blend << 8 | logic << 16; }
u32 depth_of(u32 depth, u32 write, u32 f, u32 stencil, u32 back, u32 ff, u32 fzpass, u32 fzfail, u32 ffail, u32 bf_, u32 bzpass, u32 bzfail, u32 bfail) {
    return (stencil ? 1 : 0) | (depth ? 2 : 0) | (write ? 4 : 0) | f << 4 | (back ? 1 : 0) << 7 | ff << 8 | ffail << 11 | fzpass << 14 | fzfail << 17 | bf_ << 20 | bfail << 23 | bzpass << 26 | bzfail << 29;
}
u32 stencil_of(u32 mask, u32 write, u32 ref) { return (ref & 255) | (mask & 255) << 8 | (write & 255) << 16; }
u32 faces_of(u32 face, u32 cull_front, u32 cull_back, u32 mode, u32 front, u32 back, u32 offset_front, u32 offset_back, u32 offset_lines) {
    return (cull_front ? 1 : 0) | (cull_back ? 2 : 0) | face << 2 | mode << 3 | front << 5 | back << 8 | (offset_front ? 1 : 0) << 11 | (offset_back ? 1 : 0) << 12 | (offset_lines ? 1 : 0) << 13;
}
u32 masks_of(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h) { return a | b << 4 | c << 8 | d << 12 | e << 16 | f << 20 | g << 24 | h << 28; }
u32 point_of(float w, float h) { return (u32)(h * 8) | (u32)(w * 8) << 16; }

void GX2SetScissor(u32 x, u32 y, u32 w, u32 h) { reg(R_SCISSOR_TL, scissor_to(x, y), scissor_to(x + w, y + h)); }
void GX2SetBlendControl(u32 which, u32 src, u32 dst, u32 op, u32 apart, u32 asrc, u32 adst, u32 aop) { reg(R_BLEND + which, blend_of(src, dst, op, apart, asrc, adst, aop)); }
void GX2SetColorControl(u32 logic, u32 blend, u32 multi, u32 on) { reg(R_COLOR_CONTROL, color_of(logic, blend, multi, on)); }
void GX2SetAlphaTest(u32 on, u32 f, float ref) { reg(R_ALPHA_TEST, f | (on ? 8 : 0)), reg(R_ALPHA_REF, ref); }
void GX2SetAlphaToMask(u32 on, u32 mode) { reg(R_ALPHA_TO_MASK, (on ? 1 : 0) | mode << 8); }
void GX2SetBlendConstantColor(float r, float g, float b, float a) { reg(R_BLEND_COLOR, r, g, b, a); }
void GX2SetDepthStencilControl(u32 depth, u32 write, u32 f, u32 stencil, u32 back, u32 ff, u32 fzpass, u32 fzfail, u32 ffail, u32 bf_, u32 bzpass, u32 bzfail, u32 bfail) {
    reg(R_DEPTH_CONTROL, depth_of(depth, write, f, stencil, back, ff, fzpass, fzfail, ffail, bf_, bzpass, bzfail, bfail));
}
void GX2SetStencilMask(u32 mask, u32 write, u32 ref, u32 bmask, u32 bwrite, u32 bref) { reg(R_STENCIL, stencil_of(mask, write, ref), stencil_of(bmask, bwrite, bref)); }
void GX2SetPolygonControl(u32 face, u32 cull_front, u32 cull_back, u32 mode, u32 front, u32 back, u32 offset_front, u32 offset_back, u32 offset_lines) {
    reg(R_SC_MODE, faces_of(face, cull_front, cull_back, mode, front, back, offset_front, offset_back, offset_lines));
}
void GX2SetCullOnlyControl(u32 face, u32 cull_front, u32 cull_back) { reg(R_SC_MODE, faces_of(face, cull_front, cull_back, 0, 0, 0, 0, 0, 0)); }
void GX2SetDepthOnlyControl(u32 depth, u32 write, u32 f) { reg(R_DEPTH_CONTROL, (depth ? 2 : 0) | (write ? 4 : 0) | f << 4); }
void GX2SetPolygonOffset(float front, float front_slope, float back, float back_slope, float most) {
    reg(R_OFFSET_FRONT, front_slope * 16, front, back_slope * 16, back), reg(R_OFFSET_CLAMP, most);
}

void GX2InitViewportReg(bf *r, float x, float y, float w, float h, float n, float f) {
    const float v[8] = {w / 2, x + w / 2, -h / 2, y + h / 2, (f - n) / 2, (f + n) / 2, std::min(n, f), std::max(n, f)};
    for (u32 k = 0; k < 8; k++) r[k] = v[k];
}
void GX2InitScissorReg(b32 *r, u32 x, u32 y, u32 w, u32 h) { r[0] = scissor_to(x, y), r[1] = scissor_to(x + w, y + h); }
void GX2InitBlendControlReg(b32 *r, u32 which, u32 src, u32 dst, u32 op, u32 apart, u32 asrc, u32 adst, u32 aop) { r[0] = which, r[1] = blend_of(src, dst, op, apart, asrc, adst, aop); }
void GX2InitColorControlReg(b32 *r, u32 logic, u32 blend, u32 multi, u32 on) { r[0] = color_of(logic, blend, multi, on); }
void GX2InitAlphaTestReg(b32 *r, u32 on, u32 f, float ref) { r[0] = f | (on ? 8 : 0), r[1] = std::bit_cast<u32>(ref); }
void GX2InitAlphaToMaskReg(b32 *r, u32 on, u32 mode) { r[0] = (on ? 1 : 0) | mode << 8; }
void GX2InitBlendConstantColorReg(bf *to, float r, float g, float b, float a) { to[0] = r, to[1] = g, to[2] = b, to[3] = a; }
void GX2InitDepthStencilControlReg(b32 *r, u32 depth, u32 write, u32 f, u32 stencil, u32 back, u32 ff, u32 fzpass, u32 fzfail, u32 ffail, u32 bf_, u32 bzpass, u32 bzfail, u32 bfail) {
    r[0] = depth_of(depth, write, f, stencil, back, ff, fzpass, fzfail, ffail, bf_, bzpass, bzfail, bfail);
}
void GX2InitStencilMaskReg(b32 *r, u32 mask, u32 write, u32 ref, u32 bmask, u32 bwrite, u32 bref) { r[0] = stencil_of(mask, write, ref), r[1] = stencil_of(bmask, bwrite, bref); }
void GX2InitPolygonControlReg(b32 *r, u32 face, u32 cull_front, u32 cull_back, u32 mode, u32 front, u32 back, u32 offset_front, u32 offset_back, u32 offset_lines) {
    r[0] = faces_of(face, cull_front, cull_back, mode, front, back, offset_front, offset_back, offset_lines);
}
void GX2InitPolygonOffsetReg(bf *r, float front, float front_slope, float back, float back_slope, float most) { r[0] = front_slope * 16, r[1] = front, r[2] = back_slope * 16, r[3] = back, r[4] = most; }
void GX2InitTargetChannelMasksReg(b32 *r, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h) { r[0] = masks_of(a, b, c, d, e, f, g, h); }
void GX2InitLineWidthReg(b32 *r, float w) { r[0] = (u32)(w * 8); }
void GX2InitPointSizeReg(b32 *r, float w, float h) { r[0] = point_of(w, h); }
void GX2InitPointLimitsReg(b32 *r, float least, float most) { r[0] = (u32)(least * 8) | (u32)(most * 8) << 16; }
void GX2InitAAMaskReg(b32 *r, u32 a, u32 b, u32 c, u32 d) { r[0] = (a & 255) | (b & 255) << 8 | (c & 255) << 16 | (d & 255) << 24; }

void GX2SetViewportReg(const b32 *r) { regs(PK_SET_CONTEXT, R_VIEW, r, 6), regs(PK_SET_CONTEXT, R_ZMIN, r + 6, 2); }
void GX2SetScissorReg(const b32 *r) { regs(PK_SET_CONTEXT, R_SCISSOR_TL, r, 2); }
void GX2SetBlendControlReg(const b32 *r) { reg(R_BLEND + (r[0] & 7), (u32)r[1]); }
void GX2SetColorControlReg(const b32 *r) { reg(R_COLOR_CONTROL, (u32)r[0]); }
void GX2SetAlphaTestReg(const b32 *r) { reg(R_ALPHA_TEST, (u32)r[0]), reg(R_ALPHA_REF, (u32)r[1]); }
void GX2SetAlphaToMaskReg(const b32 *r) { reg(R_ALPHA_TO_MASK, (u32)r[0]); }
void GX2SetBlendConstantColorReg(const b32 *r) { regs(PK_SET_CONTEXT, R_BLEND_COLOR, r, 4); }
void GX2SetDepthStencilControlReg(const b32 *r) { reg(R_DEPTH_CONTROL, (u32)r[0]); }
void GX2SetPolygonControlReg(const b32 *r) { reg(R_SC_MODE, (u32)r[0]); }
void GX2SetLineWidthReg(const b32 *r) { reg(R_LINE, (u32)r[0]); }
void GX2SetPointSizeReg(const b32 *r) { reg(R_POINT_SIZE, (u32)r[0]); }

void GX2SetPrimitiveRestartIndex(u32 v) { reg(R_RESTART_INDEX, v); }
void GX2SetStencilMaskReg(const b32 *r) { regs(PK_SET_CONTEXT, R_STENCIL, r, 2); }
void GX2SetTargetChannelMasksReg(const b32 *r) { reg(R_TARGET_MASK, (u32)r[0]); }
void GX2SetClearDepth(DepthBuffer *d, float v) { d->clear = v; }
void GX2SetClearStencil(DepthBuffer *d, u32 v) { d->stencil = v & 255; }
void GX2ConvertDepthBufferToTextureSurface(const DepthBuffer *d, const Surface *to, u32 mip, u32 slice) { GX2CopySurface(&d->s, d->mip, d->first_slice, to, mip, slice); }
void GX2DrawIndexedEx2(u32 mode, u32 n, u32 kind, u32 indices, u32 first, u32 instances, u32) { GX2DrawIndexedEx(mode, n, kind, indices, first, instances); }
void GX2SetPolygonOffsetReg(const b32 *r) { regs(PK_SET_CONTEXT, R_OFFSET_FRONT, r, 4), regs(PK_SET_CONTEXT, R_OFFSET_CLAMP, r + 4, 1); }
void GX2SetLineWidth(float w) { reg(R_LINE, (u32)(w * 8)); }
void GX2SetPointSize(float w, float h) { reg(R_POINT_SIZE, point_of(w, h)); }
void GX2SetRasterizerClipControl(u32 raster, u32 clip) { reg(R_CLIP, (raster ? 0 : 1) << 22 | (clip ? 0 : 3) << 26 | 1 << 24); }
void GX2SetTargetChannelMasks(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h) { reg(R_TARGET_MASK, masks_of(a, b, c, d, e, f, g, h)); }

// What a program of the vertices writes to memory (stream.cpp): where to, and from where in it
struct OutputStream { b32 size, data, stride, resource[4], context; };
void GX2SetStreamOutEnable(u32 on) { reg(R_STREAMS, on); }
void GX2SetStreamOutBuffer(u32 n, const OutputStream *s) { put(PK_STREAM, n, (u32)s->size, (u32)s->data, (u32)s->stride); }
void GX2SetStreamOutContext(u32 n, const OutputStream *s, u32 mode) { put(PK_STREAM_AT, n, (u32)s->context, mode); }  // 0: on from where it was, 1: from the beginning
void GX2SaveStreamOutContext(u32 n, const OutputStream *s) { put(PK_STREAM_KEEP, n, (u32)s->context); }
void GX2SetSpecialState(u32 which, u32 on) {  // 0: what a clear is drawn with, places in pixels and nothing cut
    if (which == 0) on ? (reg(R_VTE, 0x300), reg(R_CLIP, 1 << 16)) : (reg(R_VTE, 0x43F), GX2SetRasterizerClipControl(1, 1));
}

// ---- contexts and lists
constexpr u32 CONTEXT_LIST = 0x9E00;  // where a context's own list is, in what the program keeps for it
void usual_state() {
    GX2SetShaderModeEx(1), GX2SetDepthStencilControl(1, 1, 1, 0, 0, 7, 2, 0, 0, 7, 2, 0, 0), GX2SetStencilMask(255, 255, 1, 255, 255, 1), GX2SetPolygonControl(0, 0, 0, 0, 2, 2, 0, 0, 0);
    GX2SetColorControl(0xCC, 0, 0, 1);
    for (u32 k = 0; k < 8; k++) GX2SetBlendControl(k, 4, 5, 0, 1, 4, 5, 0);
    GX2SetBlendConstantColor(0, 0, 0, 0), GX2SetAlphaTest(0, 1, 0), GX2SetAlphaToMask(0, 0), GX2SetTargetChannelMasks(15, 15, 15, 15, 15, 15, 15, 15), GX2SetLineWidth(1), GX2SetPointSize(1, 1);
    GX2SetRasterizerClipControl(1, 1), reg(R_VTE, 0x43F), reg(R_RESTART_INDEX, ~0u), reg(R_RESTART_ON, 1u);
}
void GX2SetContextState(u32 state) { put(PK_STATE, state, 0u); }
void GX2SetupContextStateEx(u32 state, u32) {
    b32 *p = at<b32>(state + CONTEXT_LIST);
    memset(p, 0, 32), p[0] = packet(PK_STATE, 2), p[1] = state, p[2] = 0, p[3] = packet(PK_NOTHING, 4);
    put(PK_STATE, state, 1u), usual_state();
}
void GX2GetContextStateDisplayList(u32 state, b32 *list, b32 *size) { *list = state + CONTEXT_LIST, *size = 32; }
void GX2BeginDisplayListEx(b32 *to, u32 size) { List &t = g_theirs[g_mine->core]; t.from = t.at = to, t.end = to + size / 4; }
u32 GX2EndDisplayList() {
    List &t = g_theirs[g_mine->core];
    while ((t.at - t.from) & 7) *t.at++ = 0x80000000;  // (a packet that says nothing, of one word)
    const u32 n = (u32)(t.at - t.from) * 4;
    return t = {}, n;
}
u32 GX2GetCurrentDisplayList(b32 *to, b32 *size) { List &t = g_theirs[g_mine->core]; if (!t.from) return 0; if (to) *to = ea(t.from); if (size) *size = (u32)(t.end - t.from) * 4; return 1; }
void GX2CallDisplayList(u32 list, u32 size) { put(PK_CALL, list, size / 4); }
// This one goes to the chip at once. A program calls so the lists it recorded for the picture before, and records the next one's while they're drawn: if they went
// only with its next flush, it would record first and wait for all of them after. (Unless they're small: each time it's sent takes something)
void GX2DirectCallDisplayList(u32 list, u32 size) {
    static const bool late = getenv("LISTS");  // (a test: as it was)
    put(PK_CALL, list, size / 4), g_called += size / 4;
    if (g_called >= 1000 && !late && !g_theirs[g_mine->core].from) send();
}

void GX2CopyDisplayList(const b32 *from, u32 size) { memcpy(room(size / 4), from, size & ~3u); }
// The program's address in a list that was recorded with none: they come so in some games' files, as the console's own functions write them (what's above writes the same
// registers). It's given as if in one of the structures that say a shader, and each kind has it at a place of its own
void GX2PatchDisplayList(u32 list, u32 kind, u32 at0, u32 shader) {
    constexpr u32 k_at[7] = {0, 12, offsetof(VertexShader, program), offsetof(GeometryShader, copy), offsetof(GeometryShader, program), offsetof(PixelShader, program), 52};  // (1: vertices' reads, 6: a program that doesn't draw)
    if (kind && kind < 7) at<b32>(list + at0)[2] = *at<b32>(shader + k_at[kind]) >> 8;
}

// ---- when things are shown
u32 g_swap_in[16];  // the list each picture ended in
u32 g_swaps, g_flips, g_interval = 1, g_field, g_last_flip_field;
u64 g_last_flip, g_last_field;
constexpr u32 FIELD_KEY = 0xF1E1D000;
void GX2Init() { if (!g_nowhere) g_nowhere = system_alloc(0x40000); if (!g_ours.from) put(PK_NOTHING, 0u); usual_state(); }
u32 GX2Flush() { return send(), 1; }
u32 GX2DrawDone() { return send(), passed(g_sent) ? 1 : (wait(CHIP_KEY), 0); }
u64 GX2GetLastSubmittedTimeStamp() { return g_sent; }
u64 GX2GetRetiredTimeStamp() { return g_chip_done.load(std::memory_order_acquire); }
u32 GX2WaitTimeStamp(u64 t) { return passed((u32)t) ? 1 : (wait(CHIP_KEY), 0); }
void GX2SetSwapInterval(u32 n) { g_interval = n; }
u32 GX2GetSwapInterval() { return g_interval; }
void GX2SwapScanBuffers() { put(PK_SWAP, 0u), send(), g_swap_in[g_swaps++ % 16] = g_sent; if (g_swaps == 300) g_cafe.seen = true; }  // (whoever forgets to turn it on)
void GX2WaitForVsync() { if (std::exchange(g_now->word, 0)) return; wait(FIELD_KEY); }
void GX2WaitForFlip() { if (g_flips >= g_swaps || std::exchange(g_now->word, 0) == 2) return; wait(FIELD_KEY + 1); }
void GX2GetSwapStatus(b32 *swaps, b32 *flips, b64 *flip, b64 *field) { if (swaps) *swaps = g_swaps; if (flips) *flips = g_flips; if (flip) *flip = g_last_flip; if (field) *field = g_last_field; }
void GX2CalcTVSize(u32, u32, u32, b32 *size, b32 *other) { *size = 0x1000, *other = 0; }  // (the picture that's shown is kept elsewhere)
void nothing() {}
void GX2Invalidate(u32 what, u32 from, u32 size) { if (what & 0x40 && size) gpu_changed(from, size); }
void GX2SampleTopGPUCycle(b64 *to) { put(PK_TIME, ea(to)); }
u64 GX2GPUTimeToCPUTime(u64 t) { return t; }
u32 GX2TempGetGPUVersion() { return 2; }
u32 zero() { return 0; }

// ---- GX2R: buffers and pictures whose memory the library sees to, with functions of the program's if it has given them
struct Buffer { b32 flags, each, count, memory; };
constexpr u32 R_FOR_CHIP = 0x5FF, R_WRITES = 1 << 12 | 1 << 14, R_MEM1 = 1 << 17, R_OURS = 1 << 29, R_LOCKED = 1 << 30;
u32 g_take, g_give;  // the program's functions for memory
u32 GX2RGetBufferAlignment(u32 flags) { return flags & 8 ? 0x1000 : 0x100; }
u32 GX2RGetBufferAllocationSize(const Buffer *b) { return (b->each * b->count + 63) & ~63u; }
u32 GX2RBufferExists(const Buffer *b) { return b && b->memory; }
void GX2RSetAllocator(u32 take, u32 give) { g_take = take, g_give = give; }
u32 GX2RIsUserMemory(u32 flags) { return !(flags & R_OURS); }
void GX2RInvalidateMemory(u32, u32 where, u32 size) { if (size) gpu_changed(where, size); }
void GX2RInvalidateBuffer(const Buffer *b, u32) { if (b->memory) gpu_changed(b->memory, b->each * b->count); }
void buffer_made(Cpu &c, u32 at0) { Buffer *b = at<Buffer>(at0); b->memory = c.gpr[3], b->flags = b->flags | R_OURS, c.gpr[3] = c.gpr[3] != 0; }
void GX2RCreateBuffer(Cpu &c, Buffer *b) {
    const u32 size = GX2RGetBufferAllocationSize(b), align = GX2RGetBufferAlignment(b->flags);
    if (g_take) return c.gpr[3] = b->flags, c.gpr[4] = size, c.gpr[5] = align, call_then(c, g_take, buffer_made, ea(b));
    c.gpr[3] = heap_alloc(size, align), buffer_made(c, ea(b));
}
u32 GX2RCreateBufferUserMemory(Buffer *b, u32 memory, u32) { return b->memory = memory, b->flags = b->flags & ~R_OURS, 1; }
void given_back(Cpu &, u32) {}
void give_back(Cpu &c, u32 flags, u32 memory) { if (memory && flags & R_OURS) g_give ? (c.gpr[3] = flags, c.gpr[4] = memory, call_then(c, g_give, given_back, 0)) : heap_free(memory); }
void GX2RDestroyBufferEx(Cpu &c, Buffer *b, u32) { const u32 f = b->flags, m = b->memory; b->memory = 0, b->flags = f & ~(R_OURS | R_LOCKED), give_back(c, f, m); }
u32 GX2RLockBufferEx(Buffer *b, u32) { return b->flags = b->flags | R_LOCKED, b->memory; }
u32 GX2RLockBufferRegionEx(Buffer *b, u32, u32 from, u32) { return b->flags = b->flags | R_LOCKED, b->memory + from; }
void GX2RUnlockBufferEx(Buffer *b, u32) { b->flags = b->flags & ~R_LOCKED, GX2RInvalidateBuffer(b, 0); }
void GX2RSetVertexUniformBlock(const Buffer *b, u32 n, u32 from) { GX2SetVertexUniformBlock(n, b->each * b->count - from, b->memory + from); }
void GX2RSetPixelUniformBlock(const Buffer *b, u32 n, u32 from) { GX2SetPixelUniformBlock(n, b->each * b->count - from, b->memory + from); }
void GX2RSetGeometryUniformBlock(const Buffer *b, u32 n, u32 from) { GX2SetGeometryUniformBlock(n, b->each * b->count - from, b->memory + from); }
void GX2RSetAttributeBuffer(const Buffer *b, u32 n, u32 stride, u32 from) { GX2SetAttribBuffer(n, b->each * b->count - from, stride, b->memory + from); }
void GX2RDrawIndexed(u32 mode, const Buffer *b, u32 kind, u32 n, u32 from, u32 first, u32 instances) { GX2DrawIndexedEx(mode, n, kind, b->memory + from * b->each, first, instances); }
void GX2RBeginDisplayListEx(Buffer *b, u32 size, u32) { GX2BeginDisplayListEx(at<b32>(b->memory), size ? size : b->each * b->count); }
u32 GX2REndDisplayList(Buffer *) { return GX2EndDisplayList(); }
void GX2RCallDisplayList(const Buffer *b, u32 size) { GX2CallDisplayList(b->memory, size); }
void GX2RDirectCallDisplayList(const Buffer *b, u32 size) { GX2DirectCallDisplayList(b->memory, size); }
struct RStream { Buffer b; b32 stride, x[2], context; };
static_assert(sizeof(RStream) == sizeof(OutputStream));
void GX2RSetStreamOutBuffer(u32 n, const RStream *s) { put(PK_STREAM, n, s->b.each * s->b.count, (u32)s->b.memory, (u32)s->stride); }
void surface_made(Cpu &c, u32 at0) {
    Surface *s = at<Surface>(at0);
    s->image = c.gpr[3], s->mipmaps = c.gpr[3] && s->mip_size ? c.gpr[3] + s->level_at[0] : 0, s->use = s->use | R_OURS, c.gpr[3] = c.gpr[3] != 0;
}
void GX2RCreateSurface(Cpu &c, Surface *s, u32 flags) {
    GX2CalcSurfaceSizeAndAlignment(s), s->use = (s->use & 0xF) | (flags & ~0xFu);
    const u32 size = s->mip_size ? s->level_at[0] + s->mip_size : (u32)s->image_size;
    if (g_take) return c.gpr[3] = flags, c.gpr[4] = size, c.gpr[5] = s->align, call_then(c, g_take, surface_made, ea(s));
    c.gpr[3] = heap_alloc(size, s->align), surface_made(c, ea(s));
}
void GX2RDestroySurfaceEx(Cpu &c, Surface *s, u32) { const u32 f = s->use, m = s->image; s->image = 0, s->mipmaps = 0, s->use = f & 0xF, c.gpr[3] = 1, give_back(c, f, m); }
u32 GX2RSurfaceExists(const Surface *s) { return s && s->image; }
u32 GX2RLockSurfaceEx(const Surface *s, s32 level, u32) { return level <= 0 ? (u32)s->image : level == 1 ? (u32)s->mipmaps : s->mipmaps + s->level_at[level - 1]; }

// ---- what the program is told of: a field (2) and a picture shown (3), each time and on a thread of the system's
struct Told { u32 fn, with; } g_told[6];
u32 g_told_of[2];
constexpr u32 EVENTS_KEY = FIELD_KEY + 0x10;
void next_event(Cpu &c) {
    for (u32 k = 0; k < 2; k++) if (const u32 n = k ? g_flips : g_field; g_told[2 + k].fn && g_told_of[k] != n) {
        g_told_of[k] = n - g_told_of[k] > 8 ? n : g_told_of[k] + 1;  // (not all that were missed, if it couldn't be told for long)
        return c.gpr[0] = g_told[2 + k].fn, c.gpr[3] = 2 + k, c.gpr[4] = g_told[2 + k].with, void();
    }
    wait(EVENTS_KEY);
}
void GX2SetEventCallback(u32 kind, u32 fn, u32 with) {
    static bool any;
    if (kind > 5) return;
    if (!g_told[kind].fn && kind - 2 < 2) g_told_of[kind - 2] = kind == 3 ? g_flips : g_field;
    g_told[kind] = {fn, with};
    if (fn && kind - 2 < 2 && !std::exchange(any, true)) system_thread("the pictures' events", next_event, 0, 2);
}
void GX2GetEventCallback(u32 kind, b32 *fn, b32 *with) { if (kind > 5) return; if (fn) *fn = g_told[kind].fn; if (with) *with = g_told[kind].with; }

// Nothing's counted of what a drawing has let see: it's all said to be seen
constexpr u32 SEEN = 0x10000;
u32 GX2QueryGetOcclusionResult(const void *, b64 *n) { return *n = SEEN, 1; }
void GX2InitCounterInfo(b32 *p, u32, u32) { p[0] = 0; }

void GX2GetSurfaceMipPitch(const Surface *s, u32 mip, b32 *pitch) { Level l[14]; Surf t = surf(s); t.mips = std::clamp(t.mips, mip + 1, 14u), levels_of(t, l), *pitch = l[std::min(mip, 13u)].pitch; }
void GX2GetSurfaceMipSliceSize(const Surface *s, u32 mip, b32 *size) { Level l[14]; Surf t = surf(s); t.mips = std::clamp(t.mips, mip + 1, 14u), levels_of(t, l), *size = l[std::min(mip, 13u)].size / std::max(1u, t.depth); }
void GX2GetGPUTimeout(b32 *t) { *t = 10000; }
template <u32 v> u32 number() { return v; }

const Export k_list[] = {
    OURS(GX2DrawIndexedImmediateEx), OURS(GX2DrawEx2), OURS(GX2CopySurfaceEx), OURS(GX2InitViewportReg), OURS(GX2InitScissorReg), OURS(GX2InitBlendControlReg), OURS(GX2InitColorControlReg),
    OURS(GX2InitAlphaTestReg), OURS(GX2InitAlphaToMaskReg), OURS(GX2InitBlendConstantColorReg), OURS(GX2InitDepthStencilControlReg), OURS(GX2InitStencilMaskReg), OURS(GX2InitPolygonControlReg),
    OURS(GX2InitPolygonOffsetReg), OURS(GX2InitTargetChannelMasksReg), OURS(GX2InitLineWidthReg), OURS(GX2InitPointSizeReg), OURS(GX2InitPointLimitsReg), OURS(GX2InitAAMaskReg),
    OURS(GX2SetViewportReg), OURS(GX2SetScissorReg), OURS(GX2SetAlphaToMaskReg), OURS(GX2SetLineWidthReg), OURS(GX2SetPointSizeReg), NAMED("GX2SetPointLimitsReg", nothing),
    NAMED("GX2SetAAMaskReg", nothing), NAMED("GX2SetAAMask", nothing), NAMED("GX2SetAAModeEx", nothing), OURS(GX2RGetBufferAlignment), OURS(GX2RGetBufferAllocationSize), OURS(GX2RBufferExists),
    OURS(GX2RSetAllocator), OURS(GX2RIsUserMemory), OURS(GX2RInvalidateMemory), OURS(GX2RInvalidateBuffer), OURS(GX2RCreateBuffer), OURS(GX2RCreateBufferUserMemory), OURS(GX2RDestroyBufferEx),
    OURS(GX2RLockBufferEx), OURS(GX2RLockBufferRegionEx), OURS(GX2RUnlockBufferEx), OURS(GX2RSetVertexUniformBlock), OURS(GX2RSetPixelUniformBlock), OURS(GX2RSetGeometryUniformBlock),
    OURS(GX2RSetAttributeBuffer), OURS(GX2RDrawIndexed), OURS(GX2RBeginDisplayListEx), OURS(GX2REndDisplayList), OURS(GX2RCallDisplayList), OURS(GX2RDirectCallDisplayList),
    OURS(GX2RSetStreamOutBuffer), OURS(GX2RCreateSurface), OURS(GX2RDestroySurfaceEx), OURS(GX2RSurfaceExists), OURS(GX2RLockSurfaceEx), NAMED("GX2RUnlockSurfaceEx", GX2RInvalidateSurface),
    NAMED("GX2RGetBufferGuardBandSize", zero), NAMED("GX2RSetBufferName", nothing), NAMED("GX2RSetSurfaceName", nothing), NAMED("GX2RGetBufferName", zero), NAMED("GX2RGetSurfaceName", zero),
    NAMED("GX2RSetGeometryShaderInputRingBuffer", nothing), NAMED("GX2RSetGeometryShaderOutputRingBuffer", nothing), OURS(GX2SetEventCallback), OURS(GX2GetEventCallback),
    OURS(GX2QueryGetOcclusionResult), NAMED("GX2QueryBegin", nothing), NAMED("GX2QueryEnd", nothing), NAMED("GX2QueryBeginConditionalRender", nothing), NAMED("GX2QueryEndConditionalRender", nothing),
    OURS(GX2InitCounterInfo), NAMED("GX2SetCounterInfo", nothing), NAMED("GX2ResetCounterInfo", nothing), NAMED("GX2ResetCounters", nothing), NAMED("GX2StartCounters", nothing),
    NAMED("GX2StopCounters", nothing), NAMED("GX2SampleCounters", nothing), NAMED("GX2GetCounterResult", zero), OURS(GX2GetSurfaceMipPitch), OURS(GX2GetSurfaceMipSliceSize), OURS(GX2GetGPUTimeout),
    NAMED("GX2SetGPUTimeout", nothing), NAMED("GX2ResetGPU", nothing), NAMED("GX2GetMainCoreId", number<1>), NAMED("GX2GetSystemDRCMode", number<1>), NAMED("GX2GetSystemDRCScanMode", number<1>),
    NAMED("GX2GetSystemTVStereoDisplayCapability", zero), NAMED("GX2IsVideoOutReady", number<1>), NAMED("GX2SetTVStereoMode", nothing), NAMED("GX2SetDRCConnectCallback", zero),
    NAMED("GX2SetVideoEncodingHint", nothing), NAMED("GX2SetInterruptCountLimit", nothing), NAMED("GX2GetGPUSystemClock", number<549999755>), NAMED("GX2CPUTimeToGPUTime", GX2GPUTimeToCPUTime),
    NAMED("GX2WaitForFreeScanBuffer", nothing), NAMED("GX2MarkScanBufferCopied", nothing), NAMED("GX2ProtectLastFrame", nothing), NAMED("GX2InitSamplerFilterAdjust", nothing),
    NAMED("GX2InitSamplerLODAdjust", nothing), NAMED("GX2InitSamplerRoundingMode", nothing), NAMED("GX2SetSemaphore", nothing), NAMED("GX2NotifyMemAlloc", nothing), NAMED("GX2NotifyMemFree", nothing),
    NAMED("GX2LogSetMisc", nothing), NAMED("GX2SetMiscParam", zero), NAMED("GX2GetMiscParam", zero), NAMED("GX2PrintGPUStatus", nothing), NAMED("GX2SetVerifyLevel", nothing),
    NAMED("GX2SetVerifyCallback", zero), NAMED("GX2PerfInit", nothing), NAMED("GX2PerfFree", nothing), NAMED("GX2PerfFrameStart", nothing), NAMED("GX2PerfFrameEnd", nothing),
    NAMED("GX2PerfPassStart", nothing), NAMED("GX2PerfPassEnd", nothing), NAMED("GX2PerfTagStart", nothing), NAMED("GX2PerfTagEnd", nothing), NAMED("GX2PerfMetricEnable", nothing),
    NAMED("GX2PerfSetCollectionMethod", nothing), NAMED("GX2PerfTagEnable", nothing), NAMED("GX2PerfMetricsClear", nothing), NAMED("GX2PerfGetNumPasses", number<1>),
    NAMED("GX2SetGPUFence", nothing), NAMED("GX2SubmitUserTimeStamp", nothing),
    OURS(GX2ResolveAAColorBuffer), OURS(GX2RCreateSurfaceUserMemory), OURS(GX2RInvalidateSurface), OURS(GX2GetSurfaceSwizzle), OURS(GX2GetSurfaceFormatBits), OURS(GX2SurfaceIsCompressed),
    OURS(GX2GetSystemTVScanMode), OURS(GX2GetSystemTVAspectRatio), NAMED("GX2SetDebugMode", nothing),
    OURS(GX2CalcSurfaceSizeAndAlignment), OURS(GX2SetSurfaceSwizzle), OURS(GX2InitTextureRegs), OURS(GX2SetPixelTexture), OURS(GX2SetVertexTexture), OURS(GX2SetGeometryTexture),
    OURS(GX2InitColorBufferRegs), OURS(GX2InitDepthBufferRegs), OURS(GX2InitDepthBufferHiZEnable), OURS(GX2CalcColorBufferAuxInfo), OURS(GX2CalcDepthBufferHiZInfo), OURS(GX2SetColorBuffer),
    OURS(GX2SetDepthBuffer), OURS(GX2ClearColor), OURS(GX2ClearDepthStencilEx), OURS(GX2ClearBuffersEx), OURS(GX2SetClearDepthStencil), OURS(GX2CopySurface), OURS(GX2CopyColorBufferToScanBuffer),
    OURS(GX2InitSampler), OURS(GX2InitSamplerClamping), OURS(GX2InitSamplerBorderType), OURS(GX2InitSamplerXYFilter), OURS(GX2InitSamplerZMFilter), OURS(GX2InitSamplerDepthCompare),
    OURS(GX2InitSamplerLOD), OURS(GX2SetPixelSampler), OURS(GX2SetVertexSampler), OURS(GX2SetGeometrySampler), OURS(GX2SetPixelSamplerBorderColor), OURS(GX2SetVertexSamplerBorderColor),
    OURS(GX2SetGeometrySamplerBorderColor), OURS(GX2CalcFetchShaderSizeEx), OURS(GX2InitFetchShaderEx), OURS(GX2SetFetchShader), OURS(GX2SetVertexShader), OURS(GX2SetPixelShader),
    OURS(GX2SetGeometryShader), OURS(GX2SetShaderModeEx), OURS(GX2SetVertexUniformBlock), OURS(GX2SetPixelUniformBlock), OURS(GX2SetGeometryUniformBlock), OURS(GX2SetVertexUniformReg),
    OURS(GX2SetPixelUniformReg), OURS(GX2SetAttribBuffer), OURS(GX2GetVertexShaderGPRs), OURS(GX2GetVertexShaderStackEntries), OURS(GX2GetPixelShaderGPRs), OURS(GX2GetPixelShaderStackEntries),
    OURS(GX2GetGeometryShaderGPRs), OURS(GX2GetGeometryShaderStackEntries), OURS(GX2CalcGeometryShaderInputRingBufferSize), OURS(GX2CalcGeometryShaderOutputRingBufferSize), OURS(GX2DrawEx),
    OURS(GX2DrawIndexedEx), OURS(GX2SetViewport), OURS(GX2SetScissor), OURS(GX2SetBlendControl), OURS(GX2SetBlendControlReg), OURS(GX2SetColorControl), OURS(GX2SetColorControlReg),
    OURS(GX2SetAlphaTest), OURS(GX2SetAlphaTestReg), OURS(GX2SetAlphaToMask), OURS(GX2SetBlendConstantColor), OURS(GX2SetBlendConstantColorReg), OURS(GX2SetDepthStencilControl),
    OURS(GX2SetDepthStencilControlReg), OURS(GX2SetStencilMask), OURS(GX2SetPolygonControl), OURS(GX2SetPolygonControlReg), OURS(GX2SetPolygonOffsetReg), OURS(GX2SetLineWidth), OURS(GX2SetPointSize),
    OURS(GX2SetRasterizerClipControl), OURS(GX2SetTargetChannelMasks), OURS(GX2SetContextState), OURS(GX2SetupContextStateEx), OURS(GX2GetContextStateDisplayList), OURS(GX2BeginDisplayListEx),
    NAMED("GX2BeginDisplayList", GX2BeginDisplayListEx), OURS(GX2EndDisplayList), OURS(GX2GetCurrentDisplayList), OURS(GX2CallDisplayList), OURS(GX2DirectCallDisplayList),
    OURS(GX2Init), NAMED("GX2Shutdown", nothing), OURS(GX2Flush), OURS(GX2DrawDone), OURS(GX2GetLastSubmittedTimeStamp), OURS(GX2GetRetiredTimeStamp), OURS(GX2WaitTimeStamp), OURS(GX2SetSwapInterval), OURS(GX2GetSwapInterval), OURS(GX2SwapScanBuffers), OURS(GX2WaitForVsync),
    OURS(GX2WaitForFlip), OURS(GX2GetSwapStatus), OURS(GX2CalcTVSize), NAMED("GX2CalcDRCSize", GX2CalcTVSize), OURS(GX2SetTVBuffer), OURS(GX2SetDRCBuffer),
    NAMED("GX2SetTVScale", nothing), NAMED("GX2SetDRCScale", nothing), OURS(GX2SetTVEnable), NAMED("GX2SetDRCEnable", nothing), NAMED("GX2ExpandAAColorBuffer", nothing),
    NAMED("GX2ExpandDepthBuffer", nothing), NAMED("GX2SetGeometryShaderInputRingBuffer", nothing), NAMED("GX2SetGeometryShaderOutputRingBuffer", nothing), OURS(GX2Invalidate),
    OURS(GX2SampleTopGPUCycle), NAMED("GX2SampleBottomGPUCycle", GX2SampleTopGPUCycle), OURS(GX2GPUTimeToCPUTime), OURS(GX2TempGetGPUVersion),
    OURS(GX2SetCullOnlyControl), OURS(GX2SetDepthOnlyControl), OURS(GX2SetPolygonOffset), OURS(GX2SetPrimitiveRestartIndex), OURS(GX2SetStencilMaskReg), OURS(GX2SetTargetChannelMasksReg),
    OURS(GX2SetClearDepth), OURS(GX2SetClearStencil), OURS(GX2ConvertDepthBufferToTextureSurface), OURS(GX2DrawIndexedEx2), OURS(GX2CopyDisplayList), OURS(GX2PatchDisplayList),
    NAMED("GX2SetDefaultState", usual_state), NAMED("GX2GetLastFrame", zero), NAMED("GX2GetLastFrameGamma", zero), NAMED("GX2DebugTagUserString", nothing), NAMED("GX2DebugTagUserStringVA", nothing),
    NAMED("GX2SetAAMode", nothing), NAMED("GX2SetTVGamma", nothing), NAMED("GX2SetDRCGamma", nothing), NAMED("GX2SetHiStencilInfo", nothing), OURS(GX2SetSpecialState),
    NAMED("GX2SetPointLimits", nothing), NAMED("GX2SetTessellation", nothing), NAMED("GX2SetMaxTessellationLevel", nothing), NAMED("GX2SetMinTessellationLevel", nothing),
    OURS(GX2SetStreamOutEnable), OURS(GX2SetStreamOutBuffer), OURS(GX2SetStreamOutContext), OURS(GX2SaveStreamOutContext),  // (what's counted of a drawing and programs that don't draw aren't done, and say so: "missing")
};
const Joins joins("gx2", k_list);
}  // namespace

u32 fields_a_picture() { return g_interval; }

// The next picture's shown if it's time and it's there. One that wasn't at its field is as soon as it is: if it waited for the next, a millisecond too much would be a whole
// field more, and what's seen has its own fields (the painter's)
static bool g_late_flip;
static void flip(u64 t) {
    if (g_field - g_last_flip_field < g_interval || (g_late_flip = g_flips == g_swaps || !passed(g_swap_in[g_flips % 16]))) return;
    g_flips++, g_last_flip = t, g_last_flip_field = g_field, gpu_field(g_flips), wake(FIELD_KEY + 1, ~0u, 2), wake(EVENTS_KEY);
}
void gx2_field() { g_field++, flip(g_last_field = now()), wake(FIELD_KEY, ~0u, 1), wake(EVENTS_KEY); }
void gx2_passed() {
    static const bool by_field = getenv("FLIPS");  // (a test: as it was)
    if (g_late_flip && !by_field) flip(now());
}
