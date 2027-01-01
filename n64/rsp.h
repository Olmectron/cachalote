// The Nintendo 64's coprocessor (RSP): a small MIPS with 4 KB for its program and 4 KB for its data, and a unit that works on eight numbers of 16 bits at once.
// The programs that draw are done at a high level (gfx.cpp); the rest of them, the sound's above all, are translated as the main processor's are.
#pragma once
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include "../src/common.h"

namespace n64 {

struct Machine;

typedef u16 V16 __attribute__((vector_size(16)));
typedef s16 S16 __attribute__((vector_size(16)));
typedef s32 S32 __attribute__((vector_size(32)));
typedef u32 U32 __attribute__((vector_size(32)));

struct alignas(16) RspCpu {
    u32 gpr[32];
    V16 vr[32];              // element 0 first, each as the host has it
    V16 acc[3];              // the accumulators: the 32 bits at the top of each, eight of them in a row, and then the lowest 16
    V16 vco_carry, vco_ne;   // flags: all ones or nothing, an element each
    V16 vcc_lt, vcc_ge;
    V16 vce;
    u32 pc;                  // in bytes, 0 to 0xFFC
    u32 stop;                // it's been told to halt, or to wait
    s32 left;                // instructions until somebody looks at whether it ends
    u32 div_in, div_out, div_double;
    u8 *dmem;
    void (*put0)(RspCpu *, u32 r, u32 v);  // a register of the chips' that it writes, and one it reads
    u32 (*get0)(RspCpu *, u32 r);
    void (*vector)(RspCpu *, u32 w);       // an instruction of the vector unit's, or an access of its, done in C++
    u32 jump;                // (the steps) where the instruction after the next one is
    void *of;
    // the translated code's own
    s32 budget;              // how many more instructions, before it comes back
    u32 *table;              // where each instruction's code is, 0: nowhere yet
    u8 *code;
    V16 room[4];
};

struct Rsp {
    explicit Rsp(Machine &m);
    ~Rsp();
    RspCpu cpu{};
    Machine &m;
    u32 &pc;
    bool changed = true;     // its program's memory was written
#ifdef __aarch64__
    bool translates = true;  // (false, for tests: instruction by instruction)
#else
    bool translates = false;
#endif
    u32 run();               // from where it is to a break. How long it took, in steps of Count
    void step();
    u32 steps = 0;

    // The translation of one of its programs (rsp_a64.cpp), and what it was made from: the rest of its memory has whatever came after the program in the
    // cartridge's or the console's, which may be another thing each time
    struct Made {
        alignas(16) u8 from[0x1000]{}, used[0x1000]{};  // used: all ones in the words that were looked at
        u32 table[1024]{};
        s8 home[32];             // which of our registers each of its has; -1: none
        u32 enter = 0, leave = 0, rare = 0, put = 0, get = 0;
    };
    std::vector<std::unique_ptr<Made>> made;  // the last ones first
    Made *now = nullptr;
    u32 era = 0;                 // the code's memory was made anew since
    u32 words_made = 0, rares = 0;
    bool is(const Made &o) const;  // that it's what's there now
    bool make(u32 pc);           // what can be reached from there. False: it's to be done instruction by instruction
};

// One instruction of the vector unit, or an access of its: what the translated ones are checked against, and the rare ones
void rsp_vector(RspCpu *c, u32 w);

}  // namespace n64
