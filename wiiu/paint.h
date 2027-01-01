// Who really draws: OpenGL (paint_gl.cpp, the PC's and the newer console's) or deko3d (paint_dk.cpp). gpu.cpp tells it what, with everything already as
// this host's chip wants it: numbers in its order, pictures in rows, programs in GLSL.
#pragma once
#include "latte.h"
#include "shader.h"

struct Spot { u32 buffer = 0, at = 0; u8 *data = nullptr; };  // memory the chip reads
struct PictureKind { u32 dim = DIM_2D, width = 1, height = 1, depth = 1, levels = 1, format = 0x1A; bool target = false, depth_target = false; };
struct ViewKind {
    u32 dim, format, sel, first_level, levels, first_slice, slices;
    auto operator<=>(const ViewKind &) const = default;
};
struct Drawing {
    const Chip *chip;
    u32 programs[3];                                     // of the vertices, of the pixels, of what's between them (0: none)
    struct To { u32 picture, level, slice, format; } color[8], depth;  // picture 0: none
    u32 width, height;                                   // of what's drawn on
    struct Input { u32 location, format, buffer, offset; bool instance; };
    const Input *inputs = nullptr;
    u32 input_count = 0, instance_mask = 0;              // the buffers with something for each instance
    u64 layout = 0;                                      // the same inputs have the same number
    struct Vertices { Spot at; u32 size, stride; } buffers[16];
    u32 buffer_mask = 0;
    struct Block { Spot at; u32 size; } blocks[3][16];  // by stage as in `programs`; the 15th: the registers
    u32 block_mask[3]{};
    struct Tex { u32 view; const u32 *sampler; const float *border; bool shadow, points; } textures[3][16];
    u32 texture_count[3]{};
    u32 mode, count, first, instances;                   // mode: GX2's, of those a host has
    bool rects;                                          // each three of them are a rectangle's corners, not a triangle's
    Spot indices;
    u32 index_size = 0;                                  // 0: there are none
    float alpha = 0;
    bool uses_alpha = false;                             // its pixels' program asks for it, or for how many of the console's points each one is (1, unless a painter draws smaller)
};
struct Painter {
    virtual ~Painter() = default;
    virtual Spot room(u32 bytes) = 0;                   // to be read by what's drawn until the next picture
    virtual Spot keep(u32 bytes) = 0;                   // until it's let go
    virtual void let_go(const Spot &p, u32 bytes) = 0;
    virtual u32 picture(const PictureKind &k) = 0;
    virtual void fill(u32 picture, u32 level, u32 slice, u32 width, u32 height, const u8 *rows, u32 stride) = 0;  // elements
    virtual void let_go_picture(u32 picture) = 0;        // and its views
    virtual u32 view(u32 picture, const ViewKind &v) = 0;
    virtual u32 program(const Shader &s, u64 key) = 0;   // 0: it can't be. key: all that its text depends on
    virtual u32 program_known(u64 key, Shader &s) { return 0; }  // what a key's text once was, everything of it but the text; 0: it has to be written
    virtual bool ready(u32 program) = 0;
    virtual void draw(const Drawing &d) = 0;
    virtual void clear(const Drawing::To &color, const Drawing::To &depth, u32 what, const float *rgba, float z, u32 stencil) = 0;  // what: 1 depth, 2 stencil, 4 colour
    virtual void copy(const Drawing::To &from, const Drawing::To &to, u32 from_w, u32 from_h, u32 to_w, u32 to_h) = 0;
    virtual void scan(u32 which, const Drawing::To &from, u32 w, u32 h, bool light) = 0;  // 0: the television's picture, 1: the GamePad's; light: it's kept as sRGB
    virtual void swap() = 0;                             // everything of one picture has been said
    // For who chooses what isn't drawn (gpu.cpp): which screens somebody sees, 1 the television's and 2 the GamePad's, and 4 when that one's the bigger; and the ms
    // that whole pictures have taken lately, and those without a screen's
    virtual u32 seen() { return 3; }
    float took[2]{};
    u32 less = 0;                                        // 1: the picture being told is one of these
};
extern FILE *g_tell;                                     // each drawing's told there (the PC's tests)
struct Drawn { u32 host, image, width, height, depth, format; bool z; };
std::vector<Drawn> drawn_now();                          // the pictures drawn on lately
extern Painter *g_painter;                               // null: nothing's drawn
Painter *new_gl_painter();
