// The chip's programs (R700's), to GLSL. A program is lists of instructions by clauses: arithmetic by groups of up to five at once, textures, and the
// flow between them, which keeps who goes on in a stack; here that becomes ifs and loops.
#pragma once
#include <string>
#include <vector>

#include "latte.h"

struct Shader {
    std::string glsl;                     // without its first lines, which the painter puts: what a block, a texture and a multiplication are
    u32 stage = 0;
    u32 blocks[16]{};                     // how many numbers of 4 each block may be read, 0: it isn't
    u32 constants = 0;                    // the same of the registers
    struct Tex { u8 unit, sampler, dim, kind; bool shadow, points = false; };  // kind: 0 float, 1 signed, 2 unsigned; points: its size or its points are asked for, one by one
    std::vector<Tex> textures;
    static constexpr u32 PLACE = 0x200;
    u32 outputs = 0;                      // of a pixel's: colours by bits, bit 8: depth; and PLACE: it asks where on the picture it is
    bool discards = false;
    std::string wrong;                    // what it has that isn't known
};
struct Attribute { u32 location, buffer, offset, format, sel, swap; bool instance; };
bool read_fetch(u32 program, std::vector<Attribute> &to);  // GX2InitFetchShaderEx's list
bool attribute_is_int(u32 format);

// What a program's text depends on besides its code
struct PartKey {
    u32 stage = 0, code = 0, size = 0;    // where it is, bytes
    u8 dims[16]{}, kinds[16]{};           // of the textures it may read
    u32 alpha = 0;                        // pixels: the alpha test's function, 7: always
    u32 window = 0;                       // vertices: their places are the target's own pixels, and no viewport's
    // With a geometry program between, the vertices' gives to a ring instead, that one reads there and gives to a second, and a third, the copy's, makes the
    // pixels' corners of that. Here the first ring is what goes from a stage to the next, and the copy's is told at each corner within the geometry's
    u32 ring = 0, copy = 0, copy_size = 0, shape = 0;  // shape: 1 points, 2 lines, 3 triangles, 4 lines with what's next, 5 triangles with it
};
void shader_textures(const Chip &c, PartKey &k);  // dims and kinds
Shader translate_shader(const Chip &c, const PartKey &k);
const char *shader_texts();  // which way of writing them this is
