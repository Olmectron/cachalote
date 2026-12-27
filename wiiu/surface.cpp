#include "surface.h"

#include <algorithm>
#include <bit>

namespace {
constexpr u32 PIPES = 2, BANKS = 4, GROUP = 256, ROW = 2048, SPLIT = 2048, SWAP = 256;
u32 up(u32 v, u32 a) { return (v + a - 1) / a * a; }
u32 aspect(u32 mode) { return mode == TILE_2D_THIN2 || mode == TILE_2B_THIN2 ? 2 : mode == TILE_2D_THIN4 || mode == TILE_2B_THIN4 ? 4 : 1; }
bool swapped(u32 mode) { return (mode >= TILE_2B && mode <= TILE_2B_THICK) || mode == TILE_3B || mode == TILE_3B_THICK; }
u32 thinner(u32 mode) {
    switch (mode) { case TILE_1D_THICK: return TILE_1D; case TILE_2D_THICK: return TILE_2D; case TILE_2B_THICK: return TILE_2B; case TILE_3D_THICK: return TILE_3D; case TILE_3B_THICK: return TILE_3B; }
    return mode;
}
u32 unswapped(u32 mode) { return mode >= TILE_2B && mode <= TILE_2B_THICK ? mode - 4 : mode == TILE_3B || mode == TILE_3B_THICK ? mode - 2 : mode; }
// What a level is laid out as: small ones have no tiles of tiles, and those of few slices aren't thick
u32 mode_of_level(u32 mode, u32 bpp, u32 level, u32 w, u32 h, u32 slices, u32 samples) {
    if (slices < 4) mode = thinner(mode);
    if (!level || !mode_macro(mode)) return mode;
    w = std::bit_ceil(w), h = std::bit_ceil(h);
    mode = unswapped(mode);
    const u32 bytes = samples * bpp * mode_thickness(mode) * 8, wide = bytes >= GROUP ? 1 : GROUP / bytes, a = aspect(mode);
    if (w < wide * (8 * BANKS / a) || h < 8 * PIPES * a) return mode_thickness(mode) > 1 ? TILE_1D_THICK : TILE_1D;
    return mode;
}
u32 swap_width(u32 mode, u32 bpp, u32 samples, u32 pitch) {
    if (!swapped(mode)) return 0;
    const u32 bytes = 8 * bpp, per_tile = SPLIT / bytes, slices = per_tile ? std::max(1u, samples / per_tile) : 1;
    if (mode_thickness(mode) > 1) samples = 4;
    const u32 tile_slice = samples * bytes / slices, width = std::max(1u, (SWAP >> 1) / bpp) * 8 * BANKS;
    const u32 most = PIPES * BANKS * ROW / std::max(1u, samples * aspect(mode) * PIPES * bpp / slices), least = GROUP * 8 * BANKS / tile_slice;
    u32 v = std::min(most, std::max(least, width));
    while (v >= 2 * pitch) v >>= 1;
    return v;
}
u32 pixel_index(u32 x, u32 y, u32 z, u32 bpp, u32 mode, bool depth) {
    const u32 x0 = x & 1, x1 = x >> 1 & 1, x2 = x >> 2 & 1, y0 = y & 1, y1 = y >> 1 & 1, y2 = y >> 2 & 1;
    const auto bits = [](u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { return a | b << 1 | c << 2 | d << 3 | e << 4 | f << 5; };
    if (mode_thickness(mode) > 1) return bits(x0, y0, z & 1, x1, y1, z >> 1 & 1) | x2 << 6 | y2 << 7;
    if (depth) return bits(x0, y0, x1, y1, x2, y2);
    switch (bpp) {
        case 8: return bits(x0, x1, x2, y1, y0, y2);
        case 16: return bits(x0, x1, x2, y0, y1, y2);
        case 64: return bits(x0, y0, x1, x2, y1, y2);
        case 128: return bits(y0, x0, x1, x2, y1, y2);
        default: return bits(x0, x1, y0, x2, y1, y2);
    }
}
u32 rotation(u32 mode) { return mode >= TILE_3D ? 1 : 2; }
}  // namespace

u32 mode_thickness(u32 mode) { return mode == TILE_1D_THICK || mode == TILE_2D_THICK || mode == TILE_2B_THICK || mode == TILE_3D_THICK || mode == TILE_3B_THICK ? 4 : 1; }
bool format_blocks(u32 f) { return (f &= 63) >= 0x31 && f <= 0x35; }
u32 format_bits(u32 f) {
    static const u8 k[64] = {0, 8, 8, 8, 0, 16, 16, 16, 16, 16, 16, 16, 16, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 64, 64, 64, 64, 64, 0, 128, 128,
                             0, 0, 0, 16, 16, 32, 32, 32, 24, 48, 48, 96, 96, 64, 128, 128, 64, 128};
    return k[f & 63] ? k[f & 63] : 32;
}

Level level_of(const Surf &s, u32 n) {
    Level l{};
    const u32 bpp = format_bits(s.format), samples = 1 << s.aa;
    l.width = std::max(1u, s.width >> n), l.height = s.dim == DIM_1D || s.dim == DIM_1D_ARRAY ? 1 : std::max(1u, s.height >> n);
    l.depth = s.dim == DIM_3D ? std::max(1u, s.depth >> n) : std::max(1u, s.depth);
    if (format_blocks(s.format)) l.width = (l.width + 3) / 4, l.height = (l.height + 3) / 4;
    l.pitch = l.width, l.rows = l.height, l.slices = l.depth;
    if (n) l.pitch = std::bit_ceil(l.pitch), l.rows = std::bit_ceil(l.rows), l.slices = s.dim == DIM_CUBE ? l.slices : std::bit_ceil(l.slices);
    const u32 asked = s.mode == TILE_DEFAULT ? (s.dim == DIM_1D ? TILE_LINEAR : s.dim == DIM_3D ? TILE_2D_THICK : TILE_2D) : s.mode;
    l.mode = mode_of_level(asked, bpp, n, l.width, l.height, l.depth, samples);
    const u32 thick = mode_thickness(l.mode);
    u32 pitch_align, row_align;
    if (l.mode == TILE_SPECIAL) pitch_align = row_align = 1, l.align = 1;
    else if (l.mode == TILE_LINEAR) pitch_align = std::max(64u, 8 * GROUP / bpp), row_align = 1, l.align = GROUP;
    else if (l.mode <= TILE_1D_THICK) pitch_align = std::max(8u, GROUP / bpp / samples / thick), row_align = 8, l.align = GROUP;
    else {
        const u32 a = aspect(l.mode), w = 8 * BANKS / a, h = 8 * PIPES * a, bytes = (samples * bpp * h * w + 7) / 8;
        pitch_align = std::max(w, w * (GROUP / bpp / (8 * thick * samples))), row_align = h;
        l.align = thick == 1 ? std::max(bytes, (samples * h * bpp * pitch_align + 7) / 8) : std::max(GROUP, (4 * h * bpp * pitch_align + 7) / 8);
        const u32 micro = thick * samples * bpp * 8;
        if (micro >= SPLIT) l.align /= micro / SPLIT;
        pitch_align = std::max(pitch_align, swap_width(l.mode, bpp, samples, up(l.pitch, pitch_align)));
    }
    l.pitch = up(l.pitch, pitch_align), l.rows = up(l.rows, row_align), l.slices = up(l.slices, thick);
    if (!n && s.pitch) l.pitch = s.pitch;
    l.size = (u32)(((u64)l.pitch * l.rows * l.slices * bpp * samples + 7) / 8);
    return l;
}
u32 levels_of(const Surf &s, Level *to) {
    u32 at = 0;
    for (u32 k = 0; k < std::max(1u, s.mips); k++) {
        to[k] = level_of(s, k);
        if (!k) { to[0].at = 0; continue; }
        // (a level that's no longer of tiles of tiles leaves room for what the swizzle adds to an address)
        if (k > 1 && mode_macro(to[k - 1].mode) && !mode_macro(to[k].mode)) at += s.swizzle << 8;
        at = up(at, to[k].align), to[k].at = at, at += to[k].size;
    }
    return at;
}

u32 address_in(const Surf &s, const Level &l, u32 x, u32 y, u32 slice, u32 sample) {
    const u32 bpp = format_bits(s.format), samples = 1 << s.aa, thick = mode_thickness(l.mode);
    if (l.mode == TILE_LINEAR || l.mode == TILE_SPECIAL) return (slice * l.rows + y) * l.pitch * bpp / 8 + x * bpp / 8;
    const u32 index = pixel_index(x, y, slice, bpp, l.mode, s.is_depth);
    if (!mode_macro(l.mode)) {
        const u32 bytes = 8 * thick * bpp;
        return l.pitch * l.rows * thick * bpp / 8 * (slice / thick) + bytes * (x / 8 + y / 8 * (l.pitch / 8)) + index * bpp / 8;
    }
    const u32 micro = samples * bpp * thick * 8, per_sample = micro / samples;
    u32 element = s.is_depth ? (bpp * sample + samples * bpp * index) / 8 : sample * per_sample + bpp * index / 8, sample_slice = 0, splits = 1;
    if (samples > 1 && micro > SPLIT) {
        const u32 per_slice = std::max(1u, SPLIT / per_sample);
        splits = samples / per_slice, sample_slice = element / (micro / splits), element %= micro / splits;
    }
    u32 pipe = (y >> 3 ^ x >> 3) & 1, bank = ((y >> 5 ^ x >> 3) & 1) | ((y >> 4 ^ x >> 4) & 1) << 1;
    u32 both = pipe + PIPES * bank;
    both ^= PIPES * sample_slice * ((BANKS >> 1) + 1) ^ (s.swizzle + (thick > 1 ? slice >> 2 : slice) * rotation(l.mode));
    both %= PIPES * BANKS, pipe = both % PIPES, bank = both / PIPES;
    const u32 a = aspect(l.mode), w = 8 * BANKS / a, h = 8 * PIPES * a;
    const u64 slice_bytes = ((u64)l.rows * l.pitch * thick * bpp * samples + 7) / 8 / splits, slice_at = slice_bytes * (sample_slice + splits * (slice / thick));
    const u64 tile_bytes = (u64)samples * thick * bpp * h * w / 8 / splits, tile_at = tile_bytes * (x / w + (u64)(l.pitch / w) * (y / h));
    if (swapped(l.mode)) { static const u8 k_order[4] = {0, 1, 3, 2}; bank ^= k_order[w * (x / w) / swap_width(l.mode, bpp, samples, l.pitch) & 3]; }
    const u64 total = element + ((tile_at + slice_at) >> 3);
    return (u32)(bank << 9 | pipe << 8 | (total & 255) | (total & ~255ull) << 3);
}

template <bool OUT> static void go(const Surf &s, const Level &l, u32 slice, u8 *tiled, u8 *rows, u32 stride) {
    const u32 bytes = format_bits(s.format) / 8;
    const auto move = [&](u8 *a, u8 *b, u32 n) { if (OUT) memcpy(b, a, n); else memcpy(a, b, n); };
    if (l.mode == TILE_LINEAR || l.mode == TILE_SPECIAL) { for (u32 y = 0; y < l.height; y++) move(tiled + address_in(s, l, 0, y, slice), rows + y * stride, l.width * bytes); return; }
    // an element's place in its 8x8 is the same in all of them: only where each 8x8 is has to be found out
    u32 inside[64];
    for (u32 k = 0; k < 64; k++) inside[k] = pixel_index(k & 7, k >> 3, slice, format_bits(s.format), l.mode, s.is_depth) * bytes;
    // what goes on in a row may go at once, when the order says so
    u32 run = 1;
    while (run < 8 && [&] { for (u32 k = 0; k < 64; k++) if (inside[k] != inside[k / (2 * run) * (2 * run)] + k % (2 * run) * bytes) return false; return true; }()) run *= 2;
    const u32 base = inside[0];
    const bool split = mode_macro(l.mode) && 64 * bytes * mode_thickness(l.mode) > 256;  // (an 8x8 of more than a group's bytes isn't in one piece)
    for (u32 y = 0; y < l.height; y += 8) for (u32 x = 0; x < l.width; x += 8) {
        const u32 h = std::min(8u, l.height - y), w = std::min(8u, l.width - x);
        u8 *const to = rows + y * stride + x * bytes;
        u32 group[16];  // where each 256 bytes of it are
        const u32 at = address_in(s, l, x, y, slice) - (split ? base % 256 : base);
        if (split) for (u32 k = 0; k < 64 * bytes * mode_thickness(l.mode) / 256; k++) {
            // (total & ~255) << 3: the next group is 2048 bytes further; `at` is that of the element 0's
            group[k] = at + ((k - base / 256) << 11);
        }
        for (u32 j = 0; j < h; j++) for (u32 i = 0; i < w; i += run) {
            const u32 o = inside[j * 8 + i];
            move(tiled + (split ? group[o / 256] + o % 256 : at + o), to + j * stride + i * bytes, std::min(run, w - i) * bytes);
        }
    }
}
void untile(const Surf &s, const Level &l, u32 slice, const u8 *from, u8 *to, u32 stride) { go<true>(s, l, slice, (u8 *)from, to, stride); }
void tile(const Surf &s, const Level &l, u32 slice, const u8 *from, u32 stride, u8 *to) { go<false>(s, l, slice, to, (u8 *)from, stride); }
