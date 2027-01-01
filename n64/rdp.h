// The Nintendo 64's drawing chip (RDP): its state, its 4 KB for textures and its triangles and rectangles, told to the renderer with the registers of the GameCube's chip,
// which are enough for all but how a point's color is made (Gx::chip, `chip_shader`). So what the renderer does for those games it does for these.
#pragma once
#include <unordered_map>
#include <vector>

#include "../src/gx/gx.h"
#include "machine.h"

struct System;

namespace n64 {

struct Tile {
    u8 format = 0, size = 0, palette = 0;  // size: 4 bits, 8, 16 or 32
    u8 how[2]{}, mask[2]{}, shift[2]{};    // across and down. how: 1 mirrored, 2 clamped
    u16 line = 0, at = 0;                  // in words of 64 bits
    u16 lo[2]{}, hi[2]{};                  // in quarters of a texel
    bool operator==(const Tile &) const = default;
};

// A vertex as the microcode left it
struct Vertex {
    float at[3]{};
    u8 color[4]{};
    float s = 0, t = 0;      // in texels
    u32 place = 0;           // which matrix: Rdp::place
    float clip[4]{};
    u32 out = 0;             // of which sides of what's seen it is
    u32 batch = 0;           // (the chip's: the vertex is already in this one, there)
    u16 index = 0;
};

struct Rdp {
    Rdp(Machine &m, System &s);
    Machine &m;
    System &s;
    Gx &g;

    // ---- its commands, whole: as many words as each has
    void command(const u32 *w);
    static u32 words(u32 op);  // of 32 bits
    void other_mode(bool high, u32 mask, u32 v) { u32 &o = high ? other_h : other_l; if (v != (o & mask)) o = (o & ~mask) | v, stale = true; }
    u32 other_h = 0, other_l = 0;
    bool sync = false;         // the end of a picture was asked for

    // ---- triangles from the coprocessor's side
    struct Look {              // how it sees: set through `look`
        float proj[6]{1, 0, 1, 0, 1, 0};  // as XF has it, and whether it's flat
        bool flat = false;
        float scale[3]{160, -120, 0.5f}, middle[3]{160, 120, 0.5f};  // the viewport, in its points; the depth from 0 to 1
        u32 cull = 0;          // 1: those that are seen from the front aren't drawn, 2: from behind, 3: none is
        bool depth = false, shade = true, smooth = true, textured = false, clamps = false;  // clamps: what's nearer than the nearest plane is seen
        u8 tile = 0, levels = 0;
    } look;
    bool stale = true;         // something may be another since the last triangle
    u32 place(const float (*rows)[4]);  // a matrix for the vertices that come: three rows
    void triangle(Vertex &a, Vertex &b, Vertex &c);
    // Of the microcodes for sprites: a piece of a texture with its corners where it's told; and a picture in memory, as large as the screen, that may begin anywhere in itself
    void sprite(const float (&x)[4], const float (&y)[4], const float (&s)[4], const float (&t)[4], u32 tile);
    void background(u32 image, u32 w, u32 h, u32 format, u32 size, u32 palette, float x, float y, float wide, float tall, float s, float t, float ds, float dt, bool turned);

    // ---- what the television shows
    void end_of_picture();
    struct Shows { u32 addr = 0, stride = 0, width = 0, height = 0; bool on = false; };
    Shows shown(const Frame &f);
    bool large() const { return now >= 0 && images[now].width > 500 && images[now].lines > 300; }
    void flush();
    u32 drawn = 0, triangles = 0;

private:
    u8 tmem[4096]{};
    u32 loads = 1;             // goes up with each load
    Tile tiles[8];
    struct { u32 addr = 0, width = 0; u8 format = 0, size = 0; } from, color;  // the image textures are loaded from, and the one that's drawn in
    u32 depth_image = 0;
    u32 scissor[4]{0, 0, 1280, 960};  // left, top, right, bottom, in quarters of a point
    u32 combine[2]{};
    u32 fill = 0;
    u8 prim[4]{}, env[4]{}, fog[4]{}, blend[4]{}, prim_lod = 0, prim_least = 0, center[4]{}, width[4]{};
    s16 convert[6]{};
    float prim_depth = 0;

    // ---- textures
    struct Slot { u32 addr, w, h, levels; u64 hash; };
    std::unordered_map<u64, Slot> slots;
    struct Kept { u32 addr, bytes; u64 hash; };
    std::vector<Kept> ring;    // the slots' order in memory: the oldest goes for the next one
    size_t ring_at = 0;
    u32 arena = 0;
    const Slot &slot(u64 hash, u32 w, u32 h, u32 levels, const u32 *px);
    std::vector<u32> px;
    struct Unit {              // one of the two textures, ready
        u32 addr = 0, w = 1, h = 1, levels = 1, mode0 = 0, mode1 = 0;
        float s[2]{}, t[2]{};  // what a texel's place is multiplied by, and what's added, to be a part of the texture
        bool operator==(const Unit &) const = default;
    };
    struct Known { Tile tile; u32 loads = 0, other = 0, levels = 0; Unit unit; } known[2];
    Unit unit_of(u32 n, u32 tile, u32 levels, bool smooth, bool mips);
    struct Texels { const u8 *mem; u32 from, mask, line; u8 format, size, palette; bool chips; };  // where they are: in the chip's memory, or in the console's
    void decode(const Texels &t, const u32 *xs, u32 w, const u32 *ys, u32 h, u32 *to) const;
    Texels in_chip(const Tile &t) const { return {tmem, 8u * t.at, 0xFFF, t.line * 8u, t.format, t.size, t.palette, true}; }
    u64 content(const Tile &t, u32 w, u32 h, u64 hash) const;
    struct Source { u32 image = ~0u; float x = 0, y = 0; };  // what was loaded there is a piece of something that was drawn: of which image, and from where
    Source sources[512];
    void came_from(u32 at, u32 words, u32 addr, u32 stride, u32 dxt = 0);
    void load_block(const u32 *w), load_tile(const u32 *w), load_palette(const u32 *w);

    // ---- what it draws in
    struct Image {
        u32 addr = 0, width = 0, bytes = 2;
        float kx = 2, ky = 2;  // how many of the frame buffer's points each of its own is
        u32 lines = 240;
        u32 times = 0;         // it was on the television
        u32 used = 0;
        bool whole = false, aside = false;  // there's a copy of it: to be shown, or to go on with it
        bool dirty = false;    // what's in the frame buffer is of it and isn't in any copy
        u32 low = 0;           // the last line that may have something
        u64 sum = 0;           // of what's in the console's memory there when it was copied
        u32 top = 0;           // the line the television begins with
        u32 begun = 0;         // (fields: when it was last begun)
    };
    std::vector<Image> images;
    int now = -1;              // the one in the frame buffer
    bool back = false;         // what it had is to be put there first, unless it's painted over
    bool in_parts = false;     // the program makes each picture in several goes: where one ends says nothing. It's told by the last ones
    u32 parts = 0;
    int ended = -1;            // the image that the last list ended with
    int image_at(u32 addr, u32 width, u32 bytes);
    bool to_be_seen(const Image &i) const;
    void onto();
    void leave(bool done);
    void put_back();
    void copy(const Image &i, u32 to, bool shown);
    // As the renderer calls each one's copy: an address. Those to be seen have as much after it as their lines take, for which one is shown is found by where it begins,
    // and all of it past the memory, where nobody writes
    static u32 name(u32 image, bool aside) { return aside ? 0x10000 * image : 0x01800000 + 0xA0000 * image; }
    u32 tv_width = 320, tv_lines = 240, seen_images = 0;
    u64 sum_of(const Image &i) const;
    u32 begin_field = 0;

    // ---- a batch: triangles with all the same
    struct Regs {              // all that's told
        u32 gen, z, blend, pixel, scissor[2], chip[4];
        float proj[6], view[6];
        u32 flat;
        Unit unit[2];
        s16 colors[4][4], others[4][4];
        u32 gens;
    } regs{}, told{};
    u32 batch = 1, rows = 0, in_row[10]{};
    std::vector<float> places;  // the last 256, twelve numbers each
    u32 place_count = 1;
    void settle();             // the state, as registers; if they're others, what's waiting goes first
    void apply();
    u16 add(Vertex &v);
    bool full_cover(float x0, float y0, float x1, float y1) const;
    enum : u32 { ONE, TWO, COPY, FILL };
    u32 cycle() const { return other_h >> 20 & 3; }
    void rectangle(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1, bool turned, u32 tile, bool textured);
    void fill_rectangle(const u32 *w);
    void texture_rectangle(const u32 *w, bool turned);
    void raw_triangle(const u32 *w);
    bool rect = false;         // (what's being settled is a rectangle's)
    u32 rect_tile = 0;
    bool clear_depth = false, as_it_is = false;
    bool quad_used = false, memory_unit = false;
    const Unit *given = nullptr;  // (the first texture, for what isn't in the chip's memory)
    Vertex quad[4];
    void quad_out(const float (&x)[4], const float (&y)[4], float z, const float (&s)[4], const float (&t)[4], const u8 *rgba);
};

}  // namespace n64
