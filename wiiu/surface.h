// How the console's pictures are laid out in memory: tiles of 8x8 (micro) and tiles of those over its 2 pipes and 4 banks (macro), and where each of
// their levels is. docs/wiiu.md says it in words.
#pragma once
#include "../src/common.h"

enum : u32 { DIM_1D, DIM_2D, DIM_3D, DIM_CUBE, DIM_1D_ARRAY, DIM_2D_ARRAY, DIM_2D_MS, DIM_2D_MS_ARRAY };
enum : u32 { TILE_DEFAULT, TILE_LINEAR, TILE_1D, TILE_1D_THICK, TILE_2D, TILE_2D_THIN2, TILE_2D_THIN4, TILE_2D_THICK, TILE_2B, TILE_2B_THIN2, TILE_2B_THIN4, TILE_2B_THICK, TILE_3D, TILE_3D_THICK, TILE_3B, TILE_3B_THICK, TILE_SPECIAL };

struct Surf {
    u32 dim = DIM_2D, width = 1, height = 1, depth = 1, mips = 1, format = 0x1A, aa = 0, mode = TILE_2D;
    bool is_depth = false;
    u32 swizzle = 0;                 // pipe: bit 0; bank: bits 1 and 2
    u32 pitch = 0;                   // of its first level when it's known (in elements), 0: what comes out
    u32 image = 0, mipmaps = 0;      // where they are
    bool operator==(const Surf &) const = default;
};
struct Level {
    u32 width, height, depth;        // in elements: pixels, or blocks of 4x4
    u32 pitch, rows, slices;         // as laid out
    u32 mode, size, align;           // size: bytes, of all its slices
    u32 at;                          // the first: from `image`; the others: from `mipmaps`
};
u32 format_bits(u32 format);         // of an element
bool format_blocks(u32 format);      // its elements are 4x4
u32 mode_thickness(u32 mode);
inline bool mode_macro(u32 mode) { return mode >= TILE_2D && mode < TILE_SPECIAL; }
Level level_of(const Surf &s, u32 level);
u32 levels_of(const Surf &s, Level *to);                   // all of them, with where they are; the size of those after the first
u32 address_in(const Surf &s, const Level &l, u32 x, u32 y, u32 slice, u32 sample = 0);  // of one element, from the level's beginning
// One slice of a level, to rows of `stride` bytes; and back
void untile(const Surf &s, const Level &l, u32 slice, const u8 *from, u8 *to, u32 stride);
void tile(const Surf &s, const Level &l, u32 slice, const u8 *from, u32 stride, u8 *to);
