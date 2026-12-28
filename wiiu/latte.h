// The console's graphics chip, as its programs see it: registers and the packets that fill them (PM4), in the program's memory.
// Pictures to draw on, copies and what's shown have packets of our own, with all that's known of them.
#pragma once
#include <atomic>
#include "cafe.h"
#include "surface.h"

enum : u32 {  // packets
    PK_SET_CONTEXT = 0x69, PK_SET_CONST = 0x6A, PK_SET_LOOP = 0x6C, PK_SET_RESOURCE = 0x6D, PK_SET_SAMPLER = 0x6E, PK_CALL = 0x32,
    PK_NOTHING = 0x10, PK_STATE = 0x80, PK_COLOR, PK_DEPTH, PK_CLEAR, PK_COPY, PK_SCAN, PK_SWAP, PK_DRAW, PK_BORDER, PK_TIME, PK_CHANGED, PK_MARK, PK_STREAM, PK_STREAM_AT, PK_STREAM_KEEP,
};
constexpr u32 packet(u32 op, u32 words) { return 3u << 30 | (words - 1) << 16 | op << 8; }

enum : u32 {  // context registers, by their place from 0x28000 in words
    R_SCREEN_TL = 0x30 / 4, R_ALU_SIZE_PS = 0x140 / 4, R_ALU_SIZE_VS = 0x180 / 4, R_ALU_SIZE_GS = 0x1C0 / 4, R_TARGET_MASK = 0x238 / 4, R_SHADER_MASK, R_SCISSOR_TL = 0x240 / 4,
    R_SCISSOR_BR, R_ZMIN = 0x2D0 / 4, R_ZMAX, R_SEMANTIC = 0x380 / 4, R_RESTART_INDEX = 0x40C / 4, R_ALPHA_TEST = 0x410 / 4, R_BLEND_COLOR = 0x414 / 4, R_STENCIL = 0x430 / 4,
    R_STENCIL_BACK, R_ALPHA_REF = 0x438 / 4, R_VIEW = 0x43C / 4, R_VS_OUT_ID = 0x614 / 4, R_PS_INPUT = 0x644 / 4, R_VS_OUT_CONFIG = 0x6C4 / 4, R_PS_IN_CONTROL_0 = 0x6CC / 4,
    R_PS_IN_CONTROL_1, R_INPUT_Z = 0x6D8 / 4, R_BLEND = 0x780 / 4, R_DEPTH_CONTROL = 0x800 / 4, R_COLOR_CONTROL = 0x808 / 4, R_DB_SHADER, R_CLIP, R_SC_MODE, R_VTE,
    R_VS_OUT_CNTL, R_PGM_PS = 0x840 / 4, R_PGM_SIZE_PS, R_RESOURCES_PS = 0x850 / 4, R_EXPORTS_PS, R_PGM_VS = 0x858 / 4, R_PGM_SIZE_VS, R_RESOURCES_VS = 0x868 / 4,
    R_PGM_GS = 0x86C / 4, R_PGM_SIZE_GS, R_RESOURCES_GS = 0x87C / 4, R_PGM_ES = 0x880 / 4, R_PGM_SIZE_ES, R_RESOURCES_ES = 0x890 / 4, R_PGM_FS = 0x894 / 4, R_RESOURCES_FS = 0x8A4 / 4,
    R_GS_VERT_ITEMSIZE = 0x8C8 / 4, R_SEMANTIC_CLEAR = 0x8E0 / 4, R_ALU_PS = 0x940 / 4, R_ALU_VS = 0x980 / 4, R_ALU_GS = 0x9C0 / 4, R_POINT_SIZE = 0xA00 / 4, R_LINE = 0xA08 / 4,
    R_GS_MODE = 0xA40 / 4, R_GS_OUT = 0xA6C / 4, R_PRIMITIVE_ID = 0xA84 / 4, R_RESTART_ON = 0xA94 / 4, R_ALPHA_TO_MASK = 0xD44 / 4, R_OFFSET_CLAMP = 0xDFC / 4, R_OFFSET_FRONT = 0xE00 / 4,
    R_CB_SHADER = 0x7A0 / 4,
    // ours, where there's nothing
    R_MODE = 0xF00 / 4,              // GX2SetShaderMode's: 0 registers, 1 blocks, 2 with a geometry shader (what it draws is given to the pixels by the vertices' program)
    R_STREAMS = 0xF04 / 4,           // GX2SetStreamOutEnable's
};
enum : u32 { STAGE_PS, STAGE_VS, STAGE_GS };
constexpr u32 RES_BASE[3] = {0, 0xA0, 0x150}, RES_FETCH = 0x140;  // where each one's textures begin, and the vertices' buffers

struct Chip {  // the registers a context has
    u32 context[0x400]{}, constant[0x800]{}, resource[0x200 * 7]{}, sampler[3 * 18 * 3]{}, loop[96]{};
    float border[3][18][4]{};
    // pictures to draw on
    struct Target { Surf s; u32 mip = 0, slice = 0, slices = 1; bool on = false; } color[8], depth;
};

struct Surface;  // GX2's
void gpu_run(u32 list, u32 words);            // gpu.cpp
void gpu_changed(u32 at, u32 size);           // the program wrote there: what's kept of it isn't good any more
extern void (*g_gpu_elsewhere)(u32 what, u32 a, u32 b);  // another does it: 0 run, 1 changed. The console's painter, a thread of its own; another program, in the PC's tests
void gpu_here(u32 what, u32 a, u32 b);       // it, then
extern std::atomic<u32> g_chip_done;         // how many lists have been read, of those run: what they read may be written again
constexpr u32 CHIP_KEY = 0xF1E1D100;         // (threads that wait for that)
void plat_chip_wait(u32 done);               // the host's thread waits until so many have been
u32 fields_a_picture();                                   // as the program has said (gx2.cpp)
extern u64 (*g_gpu_time)();
void gpu_field(u32 which);
void gpu_state(FILE *f, bool save);  // its registers, for another program to go on (the PC's tests)                    // a picture is due on the screens
