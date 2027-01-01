// The Nintendo 64's processor (a VR4300, MIPS III) as the translated code and the runtime share it.
#pragma once
#include <cstddef>

#include "../src/common.h"

namespace n64 {

struct alignas(16) Cpu {
    // Translated code reaches these with short offsets: they stay first
    u64 gpr[32];        // those of 32 bits are kept as the console has them: their sign above
    u64 fpr[32];        // with Status' FR off, an odd one is the high half of the even one before it (`f32`, `put32`)
    u64 hi, lo;
    u32 pc;             // where the program goes on, when translated code gives the control back
    s32 cycles;         // left in this slice, in steps of Count (one for each instruction); at 0 or below the control is given back at the next check
    u32 status;         // coprocessor 0's, the one that's looked at all the time
    u32 fcr31;
    u8 *ram;            // RDRAM, as the console has it in memory: the highest byte first
    u8 *code;           // the translated code; its first bytes give the control back
    u32 **pages;        // by page of the address: the page's 1024 places in the code, 0 for the one that gives the control back
    // what translated code calls
    u64 (*read)(Cpu *, u32 addr, u32 how, u32 pc);          // anything that isn't RDRAM seen directly; how: its size in the lowest two bits, 0 to 3, powers
    void (*write)(Cpu *, u32 addr, u32 how, u32 pc, u64 value);  // of two. pc: the instruction's address, odd if it's in a delay slot
    void (*rare)(Cpu *, u32 inst, u32 pc);                  // an instruction left to C++ (step.cpp)
    u32 idle;           // it's waiting in a loop that does nothing
    u32 left;           // why translated code was left, besides the time: an exception was taken at `rare`, `read` or `write` (pc is where it goes on)
    u32 mode;           // the processor's own, for how FCR31 says to round
    u64 room[8];
    // only C++ uses the rest
    u64 now;            // steps of Count since the start, up to this slice's start
    s32 slice;          // what `cycles` started this slice with
    u64 count_offset;   // Count against them
    u32 index, entry_lo[2], page_mask, wired, compare, cause, epc, error_epc, bad_vaddr, context, config, tag_lo, tag_hi, lladdr, watch_lo, watch_hi;
    u64 entry_hi;
    bool ll;
    bool delay;         // (the interpreter) the instruction is in a branch's delay slot
    struct Tlb { u32 mask, hi, lo[2]; bool global; } tlb[32];
    // the pages found last, by the lowest bits of their number. tag: the page, and below it 1, 2 if it can be written, and the program's number (ASID) over them
    struct Found { u32 tag, at; } found[64];
};
enum : u32 { ST_IE = 1, ST_EXL = 2, ST_ERL = 4, ST_IM = 0xFF00, ST_FR = 1 << 26, ST_CU1 = 1 << 29 };
enum : u32 { CAUSE_IP2 = 1 << 10, CAUSE_IP4 = 1 << 12, CAUSE_IP7 = 1 << 15 };
enum Exc : u32 { X_INT = 0, X_MOD = 1, X_TLBL = 2, X_TLBS = 3, X_ADEL = 4, X_ADES = 5, X_SYS = 8, X_BP = 9, X_RI = 10, X_CPU = 11, X_OV = 12, X_TR = 13, X_FPE = 15 };
constexpr u32 RAM = 8 << 20;

// Whether it's RDRAM seen directly (kseg0 and kseg1), and its place there
inline bool direct(u32 a) { return ((a & 0xDFFFFFFF) ^ 0x80000000) < RAM; }
inline u32 place(u32 a) { return a & 0x1FFFFFFF; }

inline u32 f32_get(const Cpu &c, u32 f) { return c.status & ST_FR || !(f & 1) ? (u32)c.fpr[f] : (u32)(c.fpr[f & ~1] >> 32); }
inline void f32_put(Cpu &c, u32 f, u32 v) {
    if (c.status & ST_FR) c.fpr[f] = v;
    else if (!(f & 1)) c.fpr[f] = (c.fpr[f] & 0xFFFFFFFF00000000) | v;
    else c.fpr[f & ~1] = (u32)c.fpr[f & ~1] | (u64)v << 32;
}
inline u64 f64_get(const Cpu &c, u32 f) { return c.fpr[c.status & ST_FR ? f : f & ~1]; }
inline void f64_put(Cpu &c, u32 f, u64 v) { c.fpr[c.status & ST_FR ? f : f & ~1] = v; }

// step.cpp. One instruction done in C++: c.pc is its address, and the next one's afterwards. Every one is there: it's what the translator is checked against
void step(Cpu &c);
void rare(Cpu *c, u32 inst, u32 pc);           // one that isn't a branch, left by the translator (pc odd: in a delay slot)
u64 slow_read(Cpu *c, u32 a, u32 how, u32 pc);  // Cpu::read and write
void slow_write(Cpu *c, u32 a, u32 how, u32 pc, u64 v);
void raise(Cpu &c, u32 code, u32 pc, bool delay, u32 coprocessor = 0);  // an exception at that instruction
// Where an address of the program's is in the physical space; false: an exception was raised (not with `quiet`)
bool physical(Cpu &c, u32 a, bool write, u32 &to, bool quiet = false);
u32 fetch(Cpu &c, u32 a, bool &ok);

// what an instruction may need of the runtime (machine.cpp)
u32 sys_count(Cpu &c);
void sys_set_count(Cpu &c, u32 v);
void sys_set_compare(Cpu &c, u32 v);
void sys_check_interrupts(Cpu &c);             // Status or Cause changed: the slice ends now if one is waiting
void sys_cache(Cpu &c, u32 op, u32 a);
void sys_unmapped(Cpu &c, u32 a, u32 n);       // what the program had at those addresses isn't there now
u64 sys_read(Cpu &c, u32 physical, u32 size);  // what isn't memory
void sys_write(Cpu &c, u32 physical, u64 v, u32 size);

}  // namespace n64
