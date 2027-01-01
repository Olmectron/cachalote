// What Gx asks of the renderer, and what the renderer's parts share.
#pragma once
#include <atomic>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "gx.h"

// A picture around the program's (front/around.h), which moves to the place it leaves. All in its own pixels, from the top
struct Around {
    static constexpr int W = 1280, H = 720;  // it fills the screen
    std::vector<u32> px;                     // multiplied by their alpha; what isn't solid is drawn over the program's picture
    int x = 160, y = 0, w = 960, h = 720;    // where the program's picture goes
    int inside[4]{};                         // left, top, right, bottom: nothing of it is seen there
    bool solid = false;                      // nothing is seen through it anywhere
};
// The pictures of Game Boy Advances played on this same screen (front/screens.h), 240x160 each, and where all go: of the screen's pixels, from the top
struct Place { int x = 0, y = 0, w = 0, h = 0; };
struct Beside { u32 n = 0; Place game, advance[4]; };
// For the pictures in between: where among the screen's times a field's picture is going to be, counted from some moment; how many of them there are for each
// field, 0: it isn't known; and whether it's always as many
struct Wish { double at = 0; float each = 0; bool steady = true; };
struct Renderer {
    virtual ~Renderer() = default;
    virtual void draw(Gx &g) = 0;   // the primitives in vb and ib
    virtual void copy(Gx &g) = 0;   // BP 0x52: the frame buffer to a texture or to what's shown, and its clearing
    virtual void all_drawn(Gx &) {} // the program is about to be told that all until here is drawn
    virtual u32 peek(Gx &g, u32 x, u32 y, bool depth) = 0;
    // What the video interface shows, drawn in the window's frame buffer (0) over w by h, x from its left
    virtual void present(System &s, u32 addr, u32 stride, u32 width, u32 height, u32 w, u32 h, u32 x = 0) = 0;
    // The programs this disc needed other times, made before it starts: a file of their keys, which grows as new ones appear
    virtual void remember(const std::string &) {}
    // Something to read over the picture's lower left corner, at the window's own pixels, from now on. w 0: no more. whole: over all the window,
    // its colors already multiplied by their alpha, which says how much of what's under it is hidden
    virtual void note(const u8 *, u32, u32, bool whole = false) { (void)whole; }
    // The same at its upper left corner, seen as it is: what's measured (front/readings.h)
    virtual void readings(const u8 *, u32, u32) {}
    virtual void name(const u8 *, u32, u32) {}  // the same, at the upper right corner
    // Other pictures shown with the program's, from now on; null: none. h: the screen's height. Each one's points, R lowest, as they come
    virtual void beside(const Beside *, u32 h) { (void)h; }
    virtual void advance(u32 which, const u32 *) { (void)which; }
    // How the picture shown is drawn from now on: a filter's text (front/filters.h), or "": as it is
    virtual void filter(const std::string &) {}
    // What's around it from now on, on a screen of w by h pixels; null: nothing, and `present` says where it goes
    virtual void around(const Around *, u32 w, u32 h) { (void)w, (void)h; }
    // Who else wants the pictures shown (input/link.h): said before painting goes to another thread
    virtual void share(struct Sharing *) {}
    // For tests: the picture last shown, at its own size, to a file
    virtual void keep(const std::string &) {}
    // A copy of the frame buffer, by its address: its points, first row first, and its size. It waits for the chip
    virtual bool look(u32, std::vector<u8> &, u32 &, u32 &) { return false; }
    // The game's textures are changed for a pack's from now on, or kept as files; null: no more. most: bytes of the pack's that the chip has at once
    virtual void pack(struct Textures *, u64 most) { (void)most; }
    // Painting on another thread: once it's set, that thread, with the context, stays in `paint_apart` until it's not
    virtual void set_apart(bool) {}
    virtual void paint_apart() {}
    virtual void finish() {}         // until all that was asked is painted
    // Two of a game's options. between: others are made between the program's pictures (between.h), and `wants` says how many; set before painting goes
    // to another thread. hurry: we're late: what's drawn next can be left out, and what's already on the screen isn't shown again; as_is: whatever's asked for is shown
    bool between = false, hurry = false, as_is = false;
    float margin = 4;                // for a picture with more at its sides: Wide::margin. (Programs of a Nintendo 64 leave ten points black at each side)
    bool brighter = false;           // what's shown from now on is for a television whose dark tones are too dark: each color's square root (a Nintendo 64's video interface does it)
    bool unseen = false;             // what's asked to be shown isn't: the program is catching up with others'
    std::atomic<bool> late = false;  // (for those in between: there are none for a while)
    std::atomic<u32> field_ns = 16666667;  // (and how long a field of the program's takes)
    // The scene is drawn smaller when the chip can't keep up: down to these quarters of a pixel for each of the console's, 0: it isn't. For tests,
    // always that size. slanted: samples of a texture seen at a slant, at most; 1: as the program asks. From any thread
    virtual void sized(u32 least, u32 fixed = 0) { (void)least, (void)fixed; }
    virtual void largest(u32 quarters) { (void)quarters; }  // the frame buffer's size, in quarters of a pixel for each of the console's, from the next picture that starts from nothing
    virtual void slanted(u32) {}
    virtual void patient(bool) {}    // pictures wait for programs that are new (paint.h); from any thread
    virtual u32 size(u32 *changes = nullptr) { (void)changes; return 0; }  // what it is now
    bool widen = false;              // a scene is drawn wider, for a screen of 16:9 (wide.h): `present` is given that place then
    u32 skipped = 0;                 // pictures
    u32 drawn = 0;                   // that were shown and weren't the one before again
    bool timeless = false;  // nobody is waiting: how long things take has no say in what's made in between (the PC's program, where a run is to be like another)
    std::function<Wish(u32 fields)> wants;  // (from the last one shown; 0: one is shown now)
    std::atomic<u32> made_between = 0, refused_between = 0, filled_between = 0, room_between = 0, seen_between = 0;  // room_between: how many times there's time to paint a picture; seen_between: with them, how many were on the screen
    std::atomic<u64> thinking_between = 0;  // ticks
    u32 textures = 0;                // made so far
    std::atomic<u32> programs = 0, missing = 0;  // missing: draws left out as their programs weren't made yet
    std::atomic<u64> painting = 0;   // ticks
    std::atomic<u64> chip = 0;       // ns the graphics chip worked, where it says
    std::atomic<u32> chip_showing = 0;  // and of the last one, to put it on the screen: its filter, above all
    u64 waited = 0;                  // ticks for the other thread, by the one that asks
    // For the pace (switch/pace.h): when this field began, said before anything's drawn in it; how many pictures were shown; and who's told of each when it's
    // painted (Painter::done), said before painting goes to another thread
    u64 began = 0;
    u32 shows = 0;
    virtual void watch(const std::function<void(const struct Sent &)> &) {}
};
// Needs a current OpenGL 3.3 context. quarters: the frame buffer's size, four times its pixels for each of the console's; shown: called after each picture is drawn
Renderer *new_gl_renderer(u32 quarters, const std::function<void()> &shown = {});
struct Painter;
Renderer *new_renderer(Painter *p);  // with another painter (paint.h)

// ---- shaders.cpp: the registers a program depends on, and only those, as its key
constexpr u32 SHADER_KEYS = 2;  // goes up when what a key says changes
struct ShaderKey {
    u32 n = 0;
    u32 v[96];
    void add(u32 x) { v[n++] = x; }
    bool operator==(const ShaderKey &o) const { return n == o.n && !memcmp(v, o.v, 4 * n); }
};
struct ShaderKeyHash {
    size_t operator()(const ShaderKey &k) const {
        u64 h = 14695981039346656037ull;
        for (u32 j = 0; j < k.n; j++) h = (h ^ k.v[j]) * 1099511628211ull;
        return h ^ h >> 32;
    }
};
ShaderKey shader_key(const Gx &g, bool alpha_pass);
// How a program makes one of its coordinates, for who changes what comes out of it (wide.h)
struct Coordinate { bool by_matrix, flat, divided, unit, after, after_divides; u32 from, after_row; };  // from: 0 the place, 5 and on the vertex's own; flat: of those, two numbers and not three
u32 coordinates_of(const ShaderKey &k, Coordinate (&to)[8]);  // how many
u64 divisors(const Gx &g);  // which coordinates' matrices divide by 1, and which by the same as another
float fog_by_place(const Gx &g);  // 0: it's to be reckoned for each point
bool fades(const Gx &g);  // nothing is seen of a drawing none of whose vertices has alpha in its first color
// Colors aren't rounded to whole numbers at each of the combiners' stages, only where it could be seen: half the work, and a point in 255 away at times
inline bool g_quick_colors = false;
std::string vertex_shader(const ShaderKey &k);
std::string fragment_shader(const ShaderKey &k);

// Tests, on the scenes that were recorded: what's left out, to see what the chip's time goes to. 2: all but the vertices, 4: all that's drawn, 8: what's written,
// 16: what a point's color is made of, 32: exact colors; and 256: what it counts: fragments, those that passed, vertices read and by the program
inline u32 g_try = 0;
inline u64 g_counted[4];

// The programs' uniforms: one block, as std140 lays it out
struct Uniforms {
    float mtx[64][4], nrm[32][4], post[64][4], lights[8][5][4];  // a light: color, angle, distance, place, direction
    float amb[2][4], mat[2][4];
    float proj[4][4];
    float view[4];       // scale and offset from clip space to the frame buffer's
    float tex_scale[8][4];  // 1 / size of each texture map, and its size
    float coord_size[8][4]; // each coordinate's scale, in texels
    float color[4][4], konst[4][4];  // (whole numbers)
    float color8[4][4], konst8[4][4];  // their lowest eight bits
    float unit_color[4][4], unit_konst[4][4], unit_color8[4][4], unit_konst8[4][4];  // the same four where 255 is 1: the quick programs'
    s32 ind[6][4];       // the indirect matrices' rows; w: the exponent
    float warp[6][4];    // the same rows for a texture where 255 is 1, in texels; w: what they give for all three less 128
    float alpha_ref[4];  // the two references, the constant alpha, what's added to a depth texture
    float alpha_unit[4];  // each of the two references so: what lies between is it when it's rounded
    s32 index[3][4];     // the matrices of vertices that don't name theirs: the place's, then each coordinate's
    float fog[4], fog_color[4], fog_unit[4], fog_by[4];  // (the last: fog_by_place)
};
void fill_uniforms(const Gx &g, Uniforms &u, u64 matrices, u32 registers);  // Gx::xf_new, Gx::fresh
// Where each bit of it goes, in bytes of the block: from, to
struct Reach { u32 from, to; };
inline Reach reach_of(u32 bit) {
    if (bit < 8) return {(u32)offsetof(Uniforms, mtx) + 128 * bit, (u32)offsetof(Uniforms, mtx) + 128 * bit + 128};
    if (bit >= 32 && bit < 35) return {(u32)offsetof(Uniforms, nrm) + 16 * (32 * (bit - 32) / 3), (u32)offsetof(Uniforms, nrm) + 16 * ((32 * (bit - 32) + 31) / 3 + 1)};
    if (bit >= 40 && bit < 48) return {(u32)offsetof(Uniforms, post) + 128 * (bit - 40), (u32)offsetof(Uniforms, post) + 128 * (bit - 40) + 128};
    if (bit >= 48 && bit < 52) return {(u32)offsetof(Uniforms, lights) + 160 * (bit - 48), (u32)offsetof(Uniforms, lights) + 160 * (bit - 48) + 160};
    return {0, 0};
}

// ---- texture.cpp
constexpr u32 PLAIN = 15;  // none of the console's formats: what comes out already, for who makes it somewhere else
u32 texture_bytes(u32 format, u32 w, u32 h);  // one level's
u32 texture_block_rows(u32 format);            // 4 or 8
// One level to RGBA bytes, R first. `tlut`: the palette's entries, big endian
void decode_texture(u8 *out, const u8 *in, u32 w, u32 h, u32 format, const u8 *tlut, u32 tlut_format);
