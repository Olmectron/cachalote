// The graphics chip: its command stream read, its state kept, its vertices made ready. What's drawn with OpenGL is in render.cpp, the
// programs that stand for its texture and lighting units in shaders.cpp.
#pragma once
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "../common.h"
#include "share.h"

struct System;

constexpr u32 EFB_W = 640, EFB_H = 528;

// The parts of a vertex the renderer gets, in this order; `Layout` says which are there
enum : u32 { V_POS = 1, V_MTX = 2, V_NRM = 4, V_NBT = 8, V_COL0 = 16, V_COL1 = 32, V_TEX0 = 64 };  // V_TEX0 << n for the others
struct Layout {
    u32 mask = 0, size = 0;
    u32 at[14]{};  // each part's place: by bit number
};
Layout layout_of(u32 mask);

struct TextureKey {
    u32 addr, width, height, format, levels, tlut_format;
    u64 tlut;
    bool operator==(const TextureKey &) const = default;
};

struct Renderer;

// Something that's filled and emptied over and over: a vector that doesn't clear what's about to be written
template <class T> struct Pile {
    T *p = nullptr;
    size_t n = 0, room = 0;
    Pile() = default;
    Pile(const Pile &) = delete;
    ~Pile() { free(p); }
    T *add(size_t more) {  // (a few more than asked for: whole registers are written at the end)
        if (n + more + 16 > room) room = 2 * (n + more) + 4096, p = (T *)realloc(p, room * sizeof(T));
        return n += more, p + n - more;
    }
    void clear() { n = 0; }
    void swap(Pile &o) { std::swap(p, o.p), std::swap(n, o.n), std::swap(room, o.room); }
    bool empty() const { return !n; }
    size_t size() const { return n; }
    T *data() { return p; }
    const T *data() const { return p; }
    const T &operator[](size_t k) const { return p[k]; }
};

// How one vertex format is read, part by part: made once for each, until the program changes its description
struct Column;
using ColumnReader = void (*)(const Column &c, const u8 *in, u32 in_step, const u8 *array, u8 *out, u32 out_step, u32 count);
struct Column {
    ColumnReader read;
    u32 from, to;     // its place in the console's vertex and in ours
    u32 kind, array;  // 1 direct, 2 and 3 with an index of one or two bytes in that array
    u32 inside, bytes, stride;  // the place in the array's element, how much is read there, the array's stride
    float scale;
};
struct Plan {
    u32 mask = 0, size = 0, n = 0;
    u32 out = 0, mtx_at = 0, mtx = 0;  // ours: its size, where the matrices are; which of them each vertex names
    Column columns[24];
};

struct Gx {
    explicit Gx(System &s);
    ~Gx();
    System &sys;
    Renderer *render = nullptr;  // none: nothing is drawn, the stream is only followed
    std::vector<u8> carry;
    void feed(const u8 *p, u32 n);
    void feed_own(u8 *p, u32 n);  // the same with what came from malloc, which is freed when it isn't needed
    Share share;  // the vertices' reading: `vb` and `ib` have them all after share.all()
    u32 peek(u32 at);
    void poke(u32 at, u32 v);

    // (from here to `dirty_xf`, what a recording starts with)
    u32 bp[256]{};
    u32 bp_mask = 0xFFFFFF;
    u32 vcd_lo = 0, vcd_hi = 0, vat[3][8]{}, array_base[16]{}, array_stride[16]{};
    u32 mtx_a = 0, mtx_b = 0;           // the matrices of vertices that don't choose them
    float xf[0x700]{};                  // XF memory: matrices, normal matrices, the second texture matrices, lights
    u32 xf_reg[0x60]{};                 // 0x1000 and on
    u32 light_color[8]{};
    s16 tev_color[4][4]{}, tev_const[4][4]{};  // RGBA
    u8 tmem[1 << 20]{};                 // only palettes live here: textures are read where they are
    u32 texture_time = 0;               // goes up when the program says textures changed
    bool dirty_xf = true, dirty_bp = true, dirty_reg = true;  // the matrices and lights, the BP registers, the XF registers
    u64 xf_new = ~0ull;  // which matrices and lights: 32 words a bit
    u32 draws = 0, vertices = 0, tellings = 0;  // tellings: the commands to tell the program something, which the Feeder counts too
    // A recording: the registers and the memory at one moment, then the commands from there on. What the translated code draws under an
    // emulated ARM64 processor, which has no OpenGL here, is seen by playing it on the PC's own.
    FILE *recording = nullptr;
    void record(const char *path);
    bool play(const char *path);  // all of it; the memory too
    bool play(const std::vector<u8> &all);

    // the primitives waiting to be drawn, all with the same state
    Pile<u8> vb;
    Pile<u16> ib;
    size_t vb_from = 0, ib_from = 0;  // where they start: what's before is on its way
    Layout layout;
    u32 waiting = 0;  // how many vertices
    u32 mode = 0;  // 0 triangles, 1 lines, 2 points
    void flush();

private:
    u32 parse(const u8 *p, u32 n, u32 depth);
    void load_cp(u32 r, u32 v);
    void load_xf(u32 r, u32 n, const u8 *p);
    void load_bp(u32 v);
    const Plan &plan(u32 fmt);
    void primitive(u32 cmd, const u8 *p, u32 count);
    void read_vertices(const Vertices &v);
    template <class T> T *room(Pile<T> &to, size_t n);
    void keep(u8 *p);
    // What the vertices that wait to be read point to: a few places each, used in turn
    static constexpr u32 PLANS = 128, BASES = 1024;
    const Plan *plans[8]{};       // null: not known since the program changed it
    Plan plan_store[PLANS];
    u32 plans_made = 0, bases_made = 0;
    u32 bases[BASES][16];
    bool bases_known = false;
    std::vector<u8 *> kept;       // commands that wait
};
