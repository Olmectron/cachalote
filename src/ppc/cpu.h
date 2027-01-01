// The PowerPC of the GameCube (Gekko) and the Wii (Broadway) as the translated code and the runtime share it.
#pragma once
#include <cstddef>

#include "../common.h"

struct alignas(16) Cpu {
    // Translated code reaches these with short offsets: they stay first, and translate.cpp takes their places with offsetof.
    u32 gpr[32];
    double fpr[32][2];   // a paired single's two halves; an ordinary double is in [0]
    u8 cr[8];            // each field's four bits: 8 less, 4 greater, 2 equal, 1 summary overflow or unordered
    u32 lr, ctr;
    u32 pc;              // where the program goes on, when translated code gives the control back
    s32 cycles;          // left in this slice; at 0 or below translated code gives the control back at its next check
    u32 ca, so, ov;      // XER's bits, 0 or 1 each
    u32 xer_count;       // XER's byte count for lswx and stswx
    u32 fpscr;
    u32 gqr[8];
    u32 msr, srr0, srr1;
    u32 irq;             // MSR_EE while an interrupt waits, else 0: enabling them gives the control back
    u8 *mem;             // the physical address space from 0: MEM1, MEM2 at 0x10000000, the locked cache at 0x20000000
    u8 *wgp;             // where the next byte written to the graphics FIFO (0xCC008000) goes
    u32 **pages;         // by guest page: the page's 1024 places in the code, 0 for the one that gives the control back
    u8 *code;            // the translated code; its first bytes are that place
    // what translated code calls
    u32 (*read)(Cpu *, u32 addr, u32 size);                // a hardware register
    void (*write)(Cpu *, u32 addr, u64 value, u32 size);
    void (*rare)(Cpu *, u32 inst, u32 pc);                 // an instruction left to C++ (ppc/step.cpp)
    u64 *ring, *ring_at; // calls made, a guest's return address and the host's each: where it starts, where the next one goes
    u8 *window;          // the 32 MB at 0x7E000000, for a program that has them (System::paged): 0 for one that hasn't
    u32 plain_call;      // whether a system call does nothing but wait for the memory (sys_syscall)
    u32 trap;            // set when translated code stopped: 1, before a floating point instruction with MSR_FP off; 2, see translate_apart
    u64 room[2];         // (a PC's code: two of the registers it lacks, x64.h)
    // only C++ uses the rest (and translated code `slice`, `now`, `slower` and `tb_offset`, to tell the time)
    u32 sr[16];
    u32 spr[1024];
    s32 slice;           // what `cycles` started this slice with
    u64 now;             // cycles since the start, up to this slice's start
    u32 slower;          // each instruction takes a cycle, and this many 256ths more
    s64 tb_offset;       // the time base's register against them
    bool reserved;       // lwarx's reservation
    u32 reserved_word;   // the Wii U, where another processor may write there meanwhile: what was read
    u32 idle_skips;
};

constexpr u32 TB_CYCLES = 12;          // for each step of the time base, on both consoles
#ifdef CAFE  // the Wii U's programs (wiiu/): each address is the memory's own, there's no hardware in them, and their system is ours
constexpr bool HARDWARE = false;
constexpr u32 PHYS = 0xFFFFFFFF;
constexpr u32 PAGED = 0xFFFFFFFF;  // (none)
inline bool is_memory(u32) { return true; }
#else
constexpr bool HARDWARE = true;
constexpr u32 PHYS = 0x3FFFFFFF;      // from an effective address to a physical one: the consoles' systems map memory just so
// What a program maps by pages of its own (few do, and just some data): `ea` as the tables have it now, or as it is without them. Such addresses are
// past all memory, so accesses to them come to C++.
u32 ppc_mapped(const Cpu &c, u32 ea);
constexpr u32 PAGED = 0x20004000;  // where the physical addresses end that have anything behind
// The physical addresses with memory (24 MB, or 64 more, and the locked cache; what's asked of others gets 0, not a fault)
inline bool is_memory(u32 p) { return p < 0x02000000 || (p >= 0x10000000 && p < 0x14000000) || (p >= 0x20000000 && p < 0x20004000); }
#endif
constexpr u32 HW_BIT = 27;            // set in a physical address that is hardware (0x0C, 0x0D) or the frame buffer (0x08), never in memory
constexpr u32 WINDOW = 0x7E000000;     // where the GameCube's library for virtual memory puts what it has (System::paged)
// Where in the memory what's executed at an address is (a program may have some of its code there)
inline u32 code_place(u32 a) { return HARDWARE && (a ^ WINDOW) >> 25 == 0 ? 0x10000000 | (a & 0x01FFFFFF) : a & PHYS; }
constexpr u32 PAGED_BIT = 29;         // set in those a program may map by pages of its own, and in the locked cache's

enum : u32 { MSR_EE = 0x8000, MSR_PR = 0x4000, MSR_FP = 0x2000, MSR_IP = 0x40, MSR_IR = 0x20, MSR_DR = 0x10, MSR_RI = 2 };
constexpr u32 MSR_KEPT = 0x87C0FFFF;  // what of it an exception puts in SRR1, and rfi takes back
enum : u32 {
    SPR_XER = 1, SPR_LR = 8, SPR_CTR = 9, SPR_DSISR = 18, SPR_DAR = 19, SPR_DEC = 22, SPR_SDR1 = 25, SPR_SRR0 = 26, SPR_SRR1 = 27, SPR_TBL = 268, SPR_TBU = 269,
    SPR_SPRG0 = 272, SPR_TBL_W = 284, SPR_TBU_W = 285, SPR_PVR = 287, SPR_GQR0 = HARDWARE ? 912 : 896,  // (a user's own names for them)
    SPR_HID2 = 920, SPR_WPAR = 921, SPR_DMAU = 922,
    SPR_DMAL = 923, SPR_HID0 = 1008, SPR_HID1 = 1009, SPR_HID4 = 1011, SPR_L2CR = 1017,
};

inline u32 cr_pack(const Cpu &c) {
    u32 v = 0;
    for (int k = 0; k < 8; k++) v = v << 4 | c.cr[k];
    return v;
}
inline void cr_unpack(Cpu &c, u32 v) {
    for (int k = 7; k >= 0; k--, v >>= 4) c.cr[k] = v & 15;
}

// ppc/step.cpp: one instruction done in C++. Every instruction is there, because it's what the translator is checked against on the PC
// (tests/); on a console only the rare ones the translator leaves (its `rare` list) come here. c.pc must be the instruction's address;
// it's the next one's afterwards.
void ppc_step(Cpu &c, u32 inst);
void ppc_rare(Cpu *c, u32 inst, u32 pc);
// FPSCR's class of the last result (is it below zero, above, zero, not a number) isn't kept: nearly nobody asks. One program's square root does, right
// after the instruction it's of (mcrfs), so it's found going back from there, and worked out from what it left. The register; ~0: it isn't known
u32 classed_by(const u8 *mem, u32 pc);
constexpr u32 OP_CLASS = 6;  // that instruction of ours, one the processors don't have (1 is a call of the host's, in a Wii U program)
// A loop that copies one thing at a time (a byte, as a rule), which is what most compilers' memcpy is: all of them but the last at once. Another of ours:
// the register with how many (or CTR: 8), the two addresses', the size (2 and 4) and whether it goes down (1)
constexpr u32 OP_COPY = 9, COPY_MARK = 0x550, COPY_LEAST = 24;
// Whether an instruction needs MSR_FP: without it, it's an exception. The consoles' systems give the floating point registers to a thread
// that way, at the first one it does.
inline bool needs_fp(u32 w) {
    if (!HARDWARE) return false;
    const u32 op = w >> 26, x = w >> 1 & 0x3FF;
    if (op == 31) return x >= 535 && ((x & 0x33F) == 0x217 || (x & 0x33F) == 0x237) ? true : x == 983;
    return (op >= 48 && op <= 57) || op == 5 || op == OP_CLASS || op >= 59 || (op == 4 && x != 1014);
}

// what an instruction may need of the runtime (hw/system.cpp)
u32 sys_timebase_low(Cpu &c);
u32 sys_timebase_high(Cpu &c);
void sys_set_timebase(Cpu &c, u32 v, bool high);
u32 sys_decrementer(Cpu &c);
void sys_set_decrementer(Cpu &c, u32 v);
void sys_syscall(Cpu &c);
void sys_code_changed(Cpu &c, u32 addr);  // icbi
void sys_code_forgotten(Cpu &c);  // all of it: HID0's ICFI
double sys_shape(Cpu &c, u32 addr);       // System::widen_program's instruction: how much wider than what it reads there
void sys_check_interrupts(Cpu &c);        // after MSR changed: the slice ends now if one is waiting
void sys_locked_dma(Cpu &c);
void sys_page_tables(Cpu &c);   // the program says where its own are
void sys_quantized0(Cpu &c);    // GQR0 written (Code::floats0)
void sys_gather_reset(Cpu &c);             // WPAR written: what was gathered and isn't a whole burst is gone
void sys_illegal(Cpu &c, u32 inst);
void sys_hle(Cpu &c, u32 which);          // the Wii U: one of its system's functions, which are ours. Its instruction isn't a processor's: 1 in the highest six bits
