// Between the two halves of the renderer. render.cpp, where the program runs, reads the registers and the memory; paint.cpp tells OpenGL
// (paint_dk.cpp the Switch 1's graphics chip, by deko3d), on a thread of its own on the console. What goes from one to the other is a packet: all that's needed is in it, and nothing goes back but
// the pixels a program asks for.
#pragma once
#include <cmath>
#include <functional>
#include <vector>

#include "render.h"
#include "sizer.h"

// One draw: the registers OpenGL's state is made from, and where its parts are in the packet
struct Draw {
    u32 gen, z, blend, alpha, pixel, scissor[3], range[2];
    u32 mode, mask, size;
    u32 vb, vb_size, ib, ib_count;  // bytes, bytes, indexes, indexes
    s32 key[2], uniforms;           // -1: as the draw before
    bool constant;                  // a constant alpha is written by a second pass, its own is for the blending
    u32 used;                       // the texture units it reads, a bit each
};
struct Upload { u32 id, width, height, format, levels, tlut_format, raw, tlut; };  // raw, tlut: places in Packet::raw
struct Bind { u32 unit, id, mode0, mode1; bool copy, mips; };                      // id: a texture's, 0 for black, or a copy's address
struct Copied {
    u32 to, x, y, w, h, cols, rows, format, mode;  // rows: the texture's
    bool half, depth, clear, clear_color, clear_alpha, clear_depth, shown;
    float color[4], z;
};
struct Shown {
    u32 addr, raw, stride, width, height, w, h, x, y;
    bool copy, bare = false;
    u32 screen_w = 0, screen_h = 0;
    float part[4] = {0, 0, 1, 1};  // what's seen of the copy: x, y from above, w, h. A program may leave out its borders
    bool cut() const { return part[2] < 1 || part[3] < 1; }
    Place all() const {            // where all of it would be
        const float aw = w / part[2], ah = h / part[3];
        return {(int)std::lround(x - part[0] * aw), (int)std::lround(y - (1 - part[1] - part[3]) * ah), (int)std::lround(aw), (int)std::lround(ah)};
    }
};  // y: from below; bare: narrower than its place, dark beside
struct Surround { u32 raw, w, h; int inside[4]; bool solid; };  // w and h the screen's, 0: none any more; inside: in its pixels, from below  // height 0: nothing
struct Peek { u32 x, y; bool depth; u32 *to; };
struct Look { u32 addr; std::vector<u8> *to; u32 *w, *h; };

struct Note { u32 raw, w, h; bool whole; u32 corner; };  // w 0: no more; corner: below at the left, above at the left, above at the right
struct Tiles { u32 n; Place at[4]; };             // the Advances' places, y from below
struct Tile { u32 which, raw; };
struct Op { enum Kind : u32 { UPLOAD, DROP, BIND, DRAW, COPY, DROP_COPY, SHOW, PEEK, REMEMBER, KEEP, NOTE, LOOK, FILTER, AROUND, TILES, TILE } kind; u32 at; };  // at: in its list, or what's dropped or kept
struct Packet {
    std::vector<Op> ops;
    std::vector<Draw> draws;
    std::vector<Upload> uploads;
    std::vector<Bind> binds;
    std::vector<Copied> copies;
    std::vector<Shown> shown;
    std::vector<Peek> peeks;
    std::vector<Look> looks;
    std::vector<Note> notes;
    std::vector<std::string> texts;
    std::vector<Surround> arounds;
    std::vector<Tiles> tiles;
    std::vector<Tile> tile;
    std::vector<ShaderKey> keys;
    std::vector<Uniforms> uniforms;
    std::string path;
    const Copied *next = nullptr;  // the first copy after it, if it has none and that one is waiting to be painted too
    Pile<u8> vb, raw;
    Pile<u16> ib;
    void clear() {
        ops.clear(), draws.clear(), uploads.clear(), binds.clear(), copies.clear(), shown.clear(), peeks.clear(), looks.clear(), notes.clear(), texts.clear(), arounds.clear(), tiles.clear(), tile.clear(), keys.clear(), uniforms.clear();
        vb.clear(), raw.clear(), ib.clear();
    }
};
constexpr u32 TILE_W = 240, TILE_H = 160;
constexpr u32 Sharing_H = 480;
struct Painter {
    virtual ~Painter() = default;
    virtual void paint(const Packet &p) = 0;
    std::atomic<u32> programs = 0, missing = 0;
    std::atomic<u64> gpu_ns = 0;  // that the chip worked, where it says
    std::atomic<u32> showing_ns = 0;  // the last picture shown, from its place in memory to the screen, without what's written over it
    Sizer size;  // of the scene
    std::atomic<u32> slanted = 1;  // samples of a texture seen at a slant, at most: 1, as the program asks
    std::atomic<bool> patient = false;  // pictures wait for programs that are new; otherwise what's drawn with them is left out until they're made
    struct Sharing *sharing = nullptr;  // who else wants the pictures shown (input/link.h)
};
Painter *new_painter(u32 scale, const std::function<void()> &shown);  // shown: called after each picture
// Null if deko3d doesn't start. before, after: called around the wait for the screen
Painter *new_dk_painter(u32 scale, void *window, const std::function<void()> &before, const std::function<void()> &after);

// ---- what both painters use (shaders.cpp)
std::string filter_shader(const std::string &text);  // with `map` and `old` (the picture and the one before), shape (its size and how much larger it's shown), number and uv declared before it
inline constexpr const char *k_filter_head =         // (those of deko3d's painter)
    "layout(binding = 8) uniform sampler2D map;\nlayout(binding = 9) uniform sampler2D old;\n"
    "layout(std140, binding = 1) uniform P { vec4 shape; ivec4 modes; };\n#define number modes.x\n"
    "layout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n";
// Patterns of dots and lines need some of the screen's pixels for each of the picture's: at less than one and a third (528 lines on a screen of 720), there's no filter. quarters: the size it was drawn at
inline bool filtered(const Shown &s, u32 w, u32 h, u32 quarters) { return s.w * quarters * 10 >= 53 * w && s.h * quarters * 10 >= 53 * h; }
// A place of the console's frame buffer in ours, which has the scene in its first part: from, and to
struct Part {
    u32 quarters;
    u32 at(u32 v) const { return v * quarters / 4; }
    u32 to(u32 v) const { return (v * quarters + 3) / 4; }
};
// All of what's drawn next starts from nothing: the size can change
inline bool all_clear(const Copied &c) { return c.shown && c.clear && c.clear_color && c.clear_depth && c.w >= EFB_W * 7 / 8 && c.h >= 200; }
// How much of what's sent to another console a picture fills: it's 4:3, and one of 16:9 leaves bars above and below
inline u32 tall(const Shown &s) { return s.w * 3 > s.h * 4 + s.h / 2 ? Sharing_H * 3 / 4 : Sharing_H; }
// How many samples a texture seen at a slant gets: the program's own number, or the user's if it's more. Only where it's smooth when it's far
inline u32 slant_of(const Bind &b, u32 asked) {
    if (b.copy || !(b.mode0 >> 7 & 1)) return 0;
    return std::max(1u << std::min(b.mode0 >> 19 & 3, 2u), asked);
}
// The parts of the screen that what's around the picture is drawn in: x, y, w, h
template <class F> void beside(const Surround &a, F part) {
    const u32 l = a.inside[0], b = a.inside[1], r = a.inside[2], t = a.inside[3];
    if (r <= l || t <= b) return part(0u, 0u, a.w, a.h);
    if (b) part(0u, 0u, a.w, b);
    if (t < a.h) part(0u, t, a.w, a.h - t);
    if (l) part(0u, b, l, t - b);
    if (r < a.w) part(r, b, a.w - r, t - b);
}
extern const char *const k_copy_text, *const k_show_text, *const k_mean_text, *const k_yuv_text, *const k_over_text, *const k_tile_text;
void keep_picture(const std::string &path, const u8 *rgba, u32 w, u32 h);  // for tests: its sizes and its bytes, as they are
std::vector<ShaderKey> read_keys(const std::string &path, FILE *&to);  // the keys of other times; `to`: the same file, for the new ones
