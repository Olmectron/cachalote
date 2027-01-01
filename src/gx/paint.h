// Between the two halves of the renderer. render.cpp, where the program runs, reads the registers and the memory; paint.cpp tells OpenGL
// (paint_dk.cpp the Switch 1's graphics chip, by deko3d), on a thread of its own on the console. What goes from one to the other is a packet: all that's needed is in it, and nothing goes back but
// the pixels a program asks for.
#pragma once
#include <cmath>
#include <functional>
#include <unordered_map>
#include <vector>

#include "../mods/textures.h"
#include "render.h"
#include "sizer.h"

// One draw: the registers OpenGL's state is made from, and where its parts are in the packet
struct Draw {
    u32 gen, z, blend, alpha, pixel, scissor[3], range[2];  // (gen: and one of no register's, the 30th: what's nearer than the nearest plane is seen as if it were at it)
    u32 mode, mask, size;
    u32 vb, vb_size, ib, ib_count;  // bytes, bytes, indexes, indexes: none, and only the state it brings counts
    s32 key[2], uniforms;           // -1: as the draw before; uniforms: which of `changes`
    bool constant;                  // a constant alpha is written by a second pass, its own is for the blending
    bool at_once;                   // or with the color: its alpha is written as it is, whatever the color's blending
    u32 used;                       // the texture units it reads, a bit each
    bool fills;                     // what's drawn goes all over the picture, not a part of it
    u32 thick;                      // of lines and points, in sixths of the console's pixel
    u32 fades;                      // where its vertices have their color, if nothing's seen of it when none has alpha; 0: it is
};
constexpr float LINES_UP = 1 / 12.0f;  // how far to the left and above lines and points go, in its pixels: it looks at 7/12 of each, not at its middle, and theirs end there

struct Upload { u32 id, width, height, format, levels, tlut_format, raw, tlut; bool over; u32 y = 0, rows = 0; };  // raw, tlut: places in Packet::raw; over: it's painted over in part (Inlay); rows: only these of it are given, from y on (0: it all is)
struct Inlay { u32 id, from, x, y, w, h; float across, down; };  // the copy at `from`, that much of its texture, painted at x, y of the texture `id`, w by h of its points
struct Replaced { u32 id; std::shared_ptr<const Textures::Image> image; };  // a texture that's another one from now on (mods/textures.h)
struct Bind { u32 unit, id, mode0, mode1; bool copy, mips; u32 w = 0, h = 0; };    // id: a texture's, 0 for black, or a copy's address; w, h: the size that one's texture has from now on (0: as it was)
struct Copied {
    u32 to, x, y, w, h, cols, rows, format, mode;  // rows: the texture's
    bool half, depth, clear, clear_color, clear_alpha, clear_depth, shown;
    float color[4], z;
    u32 wide, tall;  // the texture's whole size: it may be only a corner of it
    bool kept = false;  // the texture has it already: only what's cleared after it is left
    bool from_itself = false;  // it's what it was and something more, each of its points taken as it is: it has no more of them than the console's, however large the picture
};
struct Shown {
    u32 addr, raw, stride, width, height, w, h, x, y;
    bool copy, bare = false;
    u32 screen_w = 0, screen_h = 0;
    float part[4] = {0, 0, 1, 1};  // what's seen of the copy: x, y from above, w, h. A program may leave out its borders
    u32 number = 0;                // of the pictures shown, and when the field it was made in began, in ticks (0: nobody asks): for who watches (Painter::done)
    u64 began = 0;
    bool brighter = false;         // Renderer::brighter
    u32 items = 0;                 // with pictures in between: how many are given to the screen at once, on their first one; or 0
    bool cut() const { return part[2] < 1 || part[3] < 1; }
    Place all() const {            // where all of it would be
        const float aw = w / part[2], ah = h / part[3];
        return {(int)std::lround(x - part[0] * aw), (int)std::lround(y - (1 - part[1] - part[3]) * ah), (int)std::lround(aw), (int)std::lround(ah)};
    }
};  // y: from below; bare: narrower than its place, dark beside
struct Surround { u32 raw, w, h; int inside[4]; bool solid; };  // w and h the screen's, 0: none any more; inside: in its pixels, from below  // height 0: nothing
// Points of the frame buffer read back, a tile of them at once: w by h from x, y as the console has them, of the depth or of the color. Each goes to its
// place in a picture that the painter keeps, PEEK_ACROSS tiles in a row, and from there to one of two places in memory: `Painter::peeked`
struct Peek { u32 x, y, w, h; bool depth; u32 slot; };
struct Peeks { u32 from, n, to; bool wait; struct Across *across; };  // some of them, to `peeked[to]`. wait: they're there once this is painted; or else once `peeks_done` says so
constexpr u32 PEEK_TILE = 32, PEEK_ACROSS = 32, PEEK_MOST = 256, PEEK_W = PEEK_TILE * PEEK_ACROSS, PEEK_H = PEEK_TILE * (PEEK_MOST / PEEK_ACROSS);
// Copies of the frame buffer for the program itself, without waiting for them: each to its place in a picture that the painter keeps, GLANCE_W by GLANCE_H, as
// large as the console has it, and from there to one of two places in memory. across, down: the part of its texture that it fills; rows: those with something
struct Glance { u32 addr, x, y, cols, rows; float across, down; };
struct Glances { u32 from, n, to, rows; };
constexpr u32 GLANCE_W = 512, GLANCE_H = 512;
struct Moved { u32 from, to; };  // a copy's address is another one from now on, and what was there takes its place
struct Look { u32 addr; std::vector<u8> *to; u32 *w, *h; float across = 1, down = 1; };  // w, h: how large it's wanted (0: as it is), and what it came to be; across, down: the part of its texture that it fills

struct Note { u32 raw, w, h; bool whole; u32 corner; };  // w 0: no more; corner: below at the left, above at the left, above at the right
struct Tiles { u32 n; Place at[4]; };             // the Advances' places, y from below
struct Tile { u32 which, raw; };
struct Op { enum Kind : u32 { UPLOAD, DROP, BIND, DRAW, COPY, DROP_COPY, SHOW, PEEK, REMEMBER, KEEP, NOTE, LOOK, GLANCE, FILTER, AROUND, TILES, TILE, INLAY, REPLACE, MOVE } kind; u32 at; };  // at: in its list, or what's dropped or kept
// The programs' uniforms as they change from draw to draw. They're 4 KB, of which a draw has some hundreds of bytes that are new: the first of a packet is whole, and
// each other only what's new in it. (Written whole by one core and read by another, those of 1500 draws were a third of the painter's time)
struct Changes {
    struct Part { u32 at, n, pad[2]; };  // bytes of the block, that follow it; n: 0 at the end
    Pile<u8> bytes;
    std::vector<u32> from;
    void piece(u32 at, u32 n, const void *what) {
        const Part p = {at, n, {}};
        u8 *const to = bytes.add(sizeof p + n);
        memcpy(to, &p, sizeof p);
        if (n) memcpy(to + sizeof p, what, n);
    }
    void put(const Uniforms &u, u32 at, u32 n) { piece(at, n, (const u8 *)&u + at); }
    static constexpr u32 STEP = 16;
    static_assert(sizeof(Uniforms) % STEP == 0);
    template <class F> static void differ(const Uniforms &u, const Uniforms &last, u32 at, u32 to, F f) {  // f(from, bytes): the pieces of it that do
        const u8 *const a = (const u8 *)&u, *const b = (const u8 *)&last;
        const auto same = [&](u32 k) {
            u64 x[2], y[2];
            memcpy(x, a + k, STEP), memcpy(y, b + k, STEP);
            return !((x[0] ^ y[0]) | (x[1] ^ y[1]));
        };
        while (at < to) {
            if (same(at)) { at += STEP; continue; }
            u32 end = at + STEP, next = end;  // (a piece takes as much as two steps to announce: those with no more than that between them are one)
            for (; next < to && next < end + 3 * STEP; next += STEP) if (!same(next)) end = next + STEP;
            f(at, end - at), at = next;
        }
    }
    // What's in `u` and not in `last`, which will have it. matrices, registers: which may have changed (Gx::xf_new, Gx::fresh)
    void add(const Uniforms &u, Uniforms &last, u64 matrices, u32 registers) {
        const bool first = from.empty();
        from.push_back(bytes.size());
        const auto one = [&](u32 at, u32 n) { put(u, at, n), memcpy((u8 *)&last + at, (const u8 *)&u + at, n); };
        if (first) one(0, sizeof u);
        else {
            for (u64 left = matrices & 0xFFFFFFFFFFFFFull; left; left &= left - 1) { const Reach r = reach_of(std::countr_zero(left)); differ(u, last, r.from, r.to, one); }
            static constexpr u32 places[] = {offsetof(Uniforms, amb), offsetof(Uniforms, proj), offsetof(Uniforms, view), offsetof(Uniforms, tex_scale), offsetof(Uniforms, color), offsetof(Uniforms, ind),
                                             offsetof(Uniforms, alpha_ref), offsetof(Uniforms, index), offsetof(Uniforms, fog), sizeof(Uniforms)};  // (as Gx::OF_LIGHT and on)
            static_assert(1u << (std::size(places) - 1) == Gx::OF_UNIFORMS + 1);
            for (u32 left = registers; left;) {  // (those that are together, at once)
                const u32 k = std::countr_zero(left), n = std::countr_one(left >> k);
                differ(u, last, places[k], places[k + n], one), left &= ~0u << (k + n);
            }
        }
        put(u, 0, 0);
    }
    template <class F> void each(u32 k, F f) const {  // f(at, bytes, data)
        for (const u8 *p = bytes.data() + from[k];;) {
            Part x;
            memcpy(&x, p, sizeof x), p += sizeof x;
            if (!x.n) return;
            f(x.at, x.n, p), p += x.n;
        }
    }
    template <class F> void each(u32 k, F f) { std::as_const(*this).each(k, [&](u32 at, u32 n, const u8 *x) { f(at, n, const_cast<u8 *>(x)); }); }
    u32 size(u32 k) const {  // its pieces', in bytes, without the end
        u32 all = 0;
        each(k, [&](u32, u32 n, const u8 *) { all += sizeof(Part) + n; });
        return all;
    }
    void clear() { bytes.clear(), from.clear(); }
};
struct Packet {
    std::vector<Op> ops;
    std::vector<Draw> draws;
    std::vector<Upload> uploads;
    std::vector<Bind> binds;
    std::vector<Copied> copies;
    std::vector<Inlay> inlays;
    std::vector<Replaced> replaced;
    std::vector<Shown> shown;
    std::vector<Peek> peeks;
    std::vector<Peeks> looked;
    std::vector<Look> looks;
    std::vector<Glance> glances;
    std::vector<Glances> glanced;
    std::vector<Note> notes;
    std::vector<std::string> texts;
    std::vector<Surround> arounds;
    std::vector<Tiles> tiles;
    std::vector<Tile> tile;
    std::vector<Moved> moves;
    std::vector<ShaderKey> keys;
    Changes changes;
    std::vector<Uniforms> uniforms;  // the same, each whole, for who wants them so: after whole()
    void whole() {  // (by the draws: one of them may have had its own put at the end, Wide::before)
        Uniforms now;
        uniforms.clear();
        for (const Draw &d : draws) if (d.uniforms >= 0) {
            changes.each(d.uniforms, [&](u32 at, u32 n, const u8 *p) { memcpy((u8 *)&now + at, p, n); });
            if ((size_t)d.uniforms == uniforms.size()) { uniforms.push_back(now); continue; }
            if ((size_t)d.uniforms > uniforms.size()) uniforms.resize(d.uniforms + 1);
            uniforms[d.uniforms] = now;
        }
    }
    std::string path;
    const Copied *next = nullptr;  // the first copy after it, if it has none and that one is waiting to be painted too
    Pile<u8> vb, raw;
    Pile<u16> ib;
    Pile<u8> others;               // (a picture in between: the vertices that aren't the program's own. A draw has its own here if its `vb` says so)
    static constexpr u32 OTHERS = 1u << 31;
    const Pile<u8> &rows_of(const Draw &d) const { return d.vb & OTHERS ? others : vb; }
    void clear() {
        ops.clear(), draws.clear(), uploads.clear(), binds.clear(), copies.clear(), inlays.clear(), replaced.clear(), shown.clear(), peeks.clear(), looked.clear(), looks.clear(), moves.clear(), glances.clear(), glanced.clear(), notes.clear(), texts.clear(), arounds.clear(), tiles.clear(), tile.clear(), keys.clear(), uniforms.clear();
        vb.clear(), raw.clear(), ib.clear(), others.clear(), changes.clear();
    }
};
constexpr u32 TILE_W = 240, TILE_H = 160;
constexpr u32 Sharing_H = 480;
// A picture's on its way to the screen: when it began, was sent and will be done by the chip, and when it would be had the chip nothing else; how long that
// takes for one; what was waited for the screen in between, in ticks; how many others the screen has yet to take before it; and whether the last ones took
// the chip about the same. own: how long one of its kind takes the chip, where chip is the mean of all: a program that draws thirty a second shows each
// again, and that's next to nothing. items: Shown's
struct Sent { u32 number; u64 began, sent, ready, alone, chip, blocked; u32 before; bool even = true; u64 own = 0; u32 items = 0; };
struct Painter {
    virtual ~Painter() = default;
    virtual void paint(const Packet &p) = 0;
    bool by_changes = false;  // it takes the uniforms so, if they aren't whole
    std::atomic<u32> programs = 0, missing = 0;
    std::atomic<u64> gpu_ns = 0;  // that the chip worked, where it says
    std::atomic<u64> stood = 0;       // ticks waiting for the screen, for who takes them from here
    std::atomic<u32> showing_ns = 0;  // the last picture shown, from its place in memory to the screen, without what's written over it
    Sizer size;  // of the scene
    std::atomic<u32> slanted = 1;  // samples of a texture seen at a slant, at most: 1, as the program asks
    std::atomic<bool> patient = false;  // pictures wait for programs that are new; otherwise what's drawn with them is left out until they're made
    Store *stores[2]{};  // for the vertices and the indexes, if the chip can read them where they're made
    // The tiles read back (`Peek`), PEEK_W by PEEK_H, four bytes each: red, green, blue and alpha, or the depth's three from the highest
    const u8 *peeked[2]{};
    virtual void peeks_done(u32 to) { (void)to; }  // waits for the chip to have them there. By the program's thread, once they're painted
    // Where the `Glances` that went `to` one place are, four bytes a point, once they're painted; null: the chip isn't done with them yet
    virtual const u8 *glances_done(u32 to, u32 rows) { return (void)to, (void)rows, nullptr; }
    struct Sharing *sharing = nullptr;  // who else wants the pictures shown (input/link.h)
    std::function<void(const Sent &)> done;
};
Painter *new_painter(u32 quarters, const std::function<void()> &shown);  // the frame buffer's size, as `Sizer` has it; shown: called after each picture
// Null if deko3d doesn't start. before, after: called around the wait for the screen
Painter *new_dk_painter(u32 quarters, void *window, const std::function<void()> &before, const std::function<void()> &after);

// ---- what both painters use (shaders.cpp)
// Whether what's drawn with a program that isn't made yet can be left out: it would be there again a moment later. Not if a copy of it stays, one to a
// place where there was none lately (a name or a face that's drawn once), or if the next picture is drawn over this one. A packet ends at a copy
// at the latest; when that one isn't in sight yet, what fills the picture is taken for the scene
// (faces are drawn by turns in one place, each once: that a place was copied to before says nothing, only that it is in picture after picture)
struct Passing {
    struct Often { u32 last = 0, run = 0; };  // the last picture, and how many before it
    std::unordered_map<u32, Often> copied;    // by place
    u32 pictures = 1;
    static constexpr u32 OFTEN = 20;
    bool cleared = false;    // the last picture was, once shown
    bool often(u32 to) { const auto o = copied.find(to); return o != copied.end() && o->second.run >= OFTEN && pictures - o->second.last <= 2; }
    bool can_wait(const Packet &p) {
        const Copied *c = p.copies.empty() ? p.next : &p.copies[0];
        bool can = cleared;
        if (c) can = c->shown ? c->clear && c->clear_color : often(c->to);
        else for (const Draw &d : p.draws) {
            const auto from = [&](u32 n) { return d.scissor[n] >> 12 & 0x7FF; };
            can = can && d.fills && from(1) - from(0) > 480;
        }
        for (const Copied &x : p.copies) {
            if (x.shown) {
                cleared = x.clear && x.clear_color;
                if (!(++pictures & 1023)) std::erase_if(copied, [&](const auto &o) { return pictures - o.second.last > 2; });
                continue;
            }
            Often &o = copied[x.to];
            if (o.last != pictures) o.run = pictures - o.last <= 2 ? o.run + 1 : 0, o.last = pictures;
        }
        return can;
    }
};
std::string brighter_shader(std::string text);  // one that shows a picture, for Shown::brighter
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
// A picture ends and its depths are cleared, so the size can change. If its colors aren't cleared too, what was there goes on at the new one: some programs
// only clear the depths, for they paint over all the rest
inline bool all_clear(const Copied &c) { return c.shown && c.clear && c.clear_depth && c.w >= EFB_W * 4 / 5 && c.h >= 200; }
// How much of what's sent to another console a picture fills: it's 4:3, and one of 16:9 leaves bars above and below
inline u32 tall(const Shown &s) { return s.w * 3 > s.h * 4 + s.h / 2 ? Sharing_H * 3 / 4 : Sharing_H; }
// How many samples a texture seen at a slant gets: the program's own number, or the user's if it's more. Only where it's smooth when it's far
inline u32 slant_of(const Bind &b, u32 asked) {
    if (b.copy || !(b.mode0 >> 7 & 1)) return 0;
    // (what's asked for is for what's painted on things, which has smaller sizes of itself for when it's far. One with none may be a table, of light's colors say,
    // that's looked up by an angle: several of its points together are a color that's of none)
    return std::max(1u << std::min(b.mode0 >> 19 & 3, 2u), b.mips ? asked : 1);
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
