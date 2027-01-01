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

// Memory the chip reads where it's written, for what's made anew in each picture: a painter may have it (Painter::stores). It comes in blocks, each of which
// comes back when it has no users: those that fill it and, after them, the chip
struct Store {
    struct Block { Store *store; u8 *p; u64 gpu; u32 size; std::atomic<u32> users; };
    virtual ~Store() = default;
    virtual Block *take(size_t least, u32 &at) = 0;  // one that's free from `at` to its end, with so many bytes at least; null: there's none
    virtual void filled(Block *b, size_t to) = 0;    // no more than up to there: the rest is for the next one that asks
    virtual void leave(Block *b) = 0;
};

// Something that's filled and emptied over and over: a vector that doesn't clear what's about to be written
template <class T> struct Pile {
    T *p = nullptr;
    size_t n = 0, room = 0;
    Store *store = nullptr;         // where its memory comes from, if not from the heap
    Store::Block *block = nullptr;  // and what it has of it, from `at`
    u32 at = 0;
    Pile() = default;
    Pile(const Pile &) = delete;
    ~Pile() { let_go(); }
    T *add(size_t more) {  // (a few more than asked for: whole registers are written at the end)
        if (n + more + 16 > room) grow(n + more);
        return n += more, p + n - more;
    }
    void grow(size_t least) {
        if (!store && !block) { room = 2 * least + 4096, p = (T *)realloc(p, room * sizeof(T)); return; }
        const size_t want = (n ? 2 * least : least + 4096) * sizeof(T);
        u32 from = 0;
        Store::Block *const b = store ? store->take(want, from) : nullptr;
        T *const to = b ? (T *)(b->p + from) : (T *)malloc(want);
        if (n) memcpy(to, p, n * sizeof(T));
        const size_t had = n;
        let_go(), p = to, n = had, block = b, at = from, room = (b ? b->size - from : want) / sizeof(T);
    }
    void let_go() {
        if (block) block->store->leave(block);
        else free(p);
        p = nullptr, block = nullptr, n = room = 0;
    }
    void full() { if (block) block->store->filled(block, at + n * sizeof(T)); }  // (nothing more is added)
    void clear() { if (block || store) let_go(); n = 0; }
    void swap(Pile &o) { std::swap(p, o.p), std::swap(n, o.n), std::swap(room, o.room), std::swap(block, o.block), std::swap(at, o.at); }  // (each its own store)
    bool empty() const { return !n; }
    size_t size() const { return n; }
    T *data() { return p; }
    const T *data() const { return p; }
    const T &operator[](size_t k) const { return p[k]; }
};

// All of these bytes are about to be written: the caches needn't read what was there
inline void will_write(u8 *p, size_t n) {
#if defined(__SWITCH__) && defined(__aarch64__)
    for (u8 *q = (u8 *)(((uintptr_t)p + 63) & ~(uintptr_t)63); q + 64 <= p + n; q += 64) asm volatile("dc zva, %0" :: "r"(q) : "memory");
#else
    (void)p, (void)n;
#endif
}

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
    // The rectangle of what was drawn since the program said where to start (0x55, 0x56), which it may ask for: to copy a figure it has just drawn, say. It's
    // found out only for programs that ask, for the vertices have to be followed to the screen here: after a few starts that nobody asked about, or too much drawn
    // since one, no more. The sides are left, right, top, bottom
    struct Box { u32 side[4]{1023, 0, 1023, 0}; u32 unasked = 0, left = 0; } box;
    u32 box_side(u32 k) { box.unasked = 0; return box.side[k]; }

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
    u32 texture_time = 0, palettes = 0;  // goes up when the program says textures changed; when it brings a palette
    // It may say so before each thing it draws, hundreds of times a picture. What it had changed by then was there when that piece of its commands was handed over,
    // so a texture that was looked at later than that is as it says: `handed` then, against `said_in`
    u64 piece = 0, said_in = 0;         // of its commands, by number: the one that's read, and the one where it said so last
    u64 handed() const;                 // the last one that has come
    bool dirty_xf = true;    // the matrices and lights
    // The registers, by what comes of them: parts of the programs' uniforms, in their order there, and what program it is
    enum : u32 { OF_LIGHT = 1, OF_PROJ = 2, OF_VIEW = 4, OF_TEX = 8, OF_TEV = 16, OF_IND = 32, OF_ALPHA = 64, OF_INDEX = 128, OF_FOG = 256, OF_UNIFORMS = 511, OF_KEY = 512, OF_ALL = 1023 };
    u32 fresh = OF_ALL;
    u64 xf_new = ~0ull;  // which matrices and lights: 32 words a bit
    // Another console's chip drawing with this one's registers (n64/rdp.cpp): how it makes a point's color in place of the combiners' (`chip_shader`). The first
    // is 0 if there's none
    u32 chip[4]{};
    u32 draws = 0, vertices = 0, tellings = 0;  // tellings: the commands to tell the program something, which the Feeder counts too
    // A recording: the registers and the memory at one moment, then the commands from there on, and before each piece of them what changed in the memory
    // since the one before (NOW_THERE: where, how much, and it), for the lists and the vertices are made anew. What the translated code draws under an
    // emulated ARM64 processor, which has no OpenGL here, is seen by playing it on the PC's own.
    static constexpr u8 NOW_THERE = 2;  // (no command of the console's)
    FILE *recording = nullptr;
    std::vector<u8> recorded;  // the memory as the recording has it
    bool playing = false;
    void record_changes();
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
    void into_box();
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
