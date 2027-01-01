// The translator against the reference: random runs of instructions done by ppc_step and by the code translate.cpp makes of them, from the
// same registers and memory; all of both must be the same afterwards. Built for ARM64, run by qemu-aarch64 (tests/run.sh); and for
// a PC, whose code is made of the same words (src/ppc/x64.h).
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

#include <cmath>
#include <cstdarg>
#include <cstdlib>
#include <map>

#include "../src/ppc/estimates.h"
#include "../src/ppc/translate.h"

void log_line(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); }
void code_flush(Code &k, u32 from, u32 size) { __builtin___clear_cache((char *)k.rx + from, (char *)k.rx + from + size); }
static Code k;

static bool stopped;
static u64 hw_log;
static bool show;
static u8 fifo[2][4096];  // (how much is in it is part of what the hardware sees: slow paths must find it up to date)
static u32 in_fifo(Cpu *c) { return (u32)(c->wgp - fifo[c->wgp >= fifo[1]]); }
static void moved(Cpu *c, u32 a) { if (a >> 6 & 1) *c->wgp++ = (u8)a; }  // (the runtime empties it at times, and the code must see that)
static bool paged;  // PAGED=1: a program with page tables of its own, and accesses that look where they go (what the tables know is "hardware" here)
static bool of_memory(u32 a) { return !(a >> HW_BIT & 1) && !(paged && (a & PHYS) >= PAGED); }
static u32 hw_read(Cpu *c, u32 a, u32 n) {
    if (paged && of_memory(a)) { u32 v = 0; for (u32 k = 0; k < n; k++) v = v << 8 | c->mem[(a + k) & PHYS]; return v; }
    if (show) printf("  read %u at %08x\n", n, a); hw_log = hw_log * 31 + a + n + in_fifo(c) * 7, moved(c, a); const u32 v = a * 2654435761u ^ a >> 7; return n == 4 ? v : v & ((1u << 8 * n) - 1); }
static void hw_write(Cpu *c, u32 a, u64 v, u32 n) {
    if (of_memory(a)) { for (u32 k = 0; k < n; k++) c->mem[(a + k) & PHYS] = (u8)(v >> 8 * (n - 1 - k)); return; }  // (as the runtime's does)
    if ((a & PHYS & ~31u) == 0x0C008000) { for (u32 k = n; k--;) *c->wgp++ = (u8)(v >> 8 * k); return; }
    if (n == 8) return hw_write(c, a, v >> 32, 4), hw_write(c, a + 4, (u32)v, 4);  // (a double or a pair: the bus sees the same bytes)
    if (show) printf("  write %u at %08x: %llx\n", n, a, (unsigned long long)v);
    hw_log = hw_log * 37 + a * 3 + n + (n == 8 ? v : v & ((1ull << 8 * n) - 1)) * 1000003 + in_fifo(c) * 11, moved(c, a); }
u32 sys_timebase_low(Cpu &) { return 0; }
u32 sys_timebase_high(Cpu &) { return 0; }
void sys_set_timebase(Cpu &, u32, bool) {}
u32 sys_decrementer(Cpu &) { return 0; }
void sys_set_decrementer(Cpu &, u32) {}
void sys_syscall(Cpu &c) { c.srr0 = c.pc + 4, c.srr1 = c.msr & MSR_KEPT, c.gpr[9] = c.spr[SPR_HID0], c.gpr[10] = c.gpr[9] | 8, c.pc += 4; }  // (what the consoles' systems have there, all at once)
void sys_code_changed(Cpu &, u32) {}
void sys_code_forgotten(Cpu &) {}
double sys_shape(Cpu &, u32) { return 1; }
void sys_check_interrupts(Cpu &) {}
void sys_locked_dma(Cpu &c) {  // (as the system's)
    const u32 u = c.spr[SPR_DMAU], l = c.spr[SPR_DMAL], n = (u & 31) << 2 | (l >> 2 & 3);
    u8 *m = c.mem + (u & PHYS & ~31u), *k = c.mem + (l & PHYS & ~31u);
    l & 16 ? memmove(k, m, 32 * (n ? n : 128)) : memmove(m, k, 32 * (n ? n : 128));
}
void sys_quantized0(Cpu &) {}
void sys_page_tables(Cpu &) {}
void sys_gather_reset(Cpu &) {}
constexpr u32 THE_END = 0;  // no instruction
void sys_illegal(Cpu &c, u32 i);
static bool reference, broken;  // the reference is running; and it wrote over the program

static u32 seed = 1, seed0;
static u32 rnd() { seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; return seed; }
static u32 rnd(u32 n) { return rnd() % n; }

struct Form { const char *name; u32 base, fields; };  // fields: which bits are random
constexpr u32 D = 31 << 21, A = 31 << 16, B = 31 << 11, C = 31 << 6, S16 = 0xFFFF, RC = 1, CRF = 7 << 23;
constexpr u32 X(u32 op, u32 x) { return op << 26 | x << 1; }
static const Form forms[] = {
    {"addi", 14u << 26, D | A | S16}, {"addis", 15u << 26, D | A | S16}, {"addic", 12u << 26, D | A | S16}, {"addic.", 13u << 26, D | A | S16},
    {"subfic", 8u << 26, D | A | S16}, {"mulli", 7u << 26, D | A | S16}, {"cmpi", 11u << 26, CRF | A | S16}, {"cmpli", 10u << 26, CRF | A | S16},
    {"ori", 24u << 26, D | A | S16}, {"oris", 25u << 26, D | A | S16}, {"xori", 26u << 26, D | A | S16}, {"xoris", 27u << 26, D | A | S16},
    {"andi.", 28u << 26, D | A | S16}, {"andis.", 29u << 26, D | A | S16}, {"rlwinm", 21u << 26, D | A | S16}, {"rlwimi", 20u << 26, D | A | S16},
    {"rlwnm", 23u << 26, D | A | S16}, {"add", X(31, 266), D | A | B | RC}, {"addc", X(31, 10), D | A | B | RC}, {"adde", X(31, 138), D | A | B | RC},
    {"addme", X(31, 234), D | A | RC}, {"addze", X(31, 202), D | A | RC}, {"subf", X(31, 40), D | A | B | RC}, {"subfc", X(31, 8), D | A | B | RC},
    {"subfe", X(31, 136), D | A | B | RC}, {"subfme", X(31, 232), D | A | RC}, {"subfze", X(31, 200), D | A | RC}, {"neg", X(31, 104), D | A | RC},
    {"mullw", X(31, 235), D | A | B | RC}, {"mulhw", X(31, 75), D | A | B | RC}, {"mulhwu", X(31, 11), D | A | B | RC}, {"addo", X(31, 266) | 0x400, D | A | B | RC},
    {"cmp", X(31, 0), CRF | A | B}, {"cmpl", X(31, 32), CRF | A | B}, {"and", X(31, 28), D | A | B | RC}, {"andc", X(31, 60), D | A | B | RC},
    {"or", X(31, 444), D | A | B | RC}, {"orc", X(31, 412), D | A | B | RC}, {"xor", X(31, 316), D | A | B | RC}, {"eqv", X(31, 284), D | A | B | RC},
    {"nand", X(31, 476), D | A | B | RC}, {"nor", X(31, 124), D | A | B | RC}, {"extsb", X(31, 954), D | A | RC}, {"extsh", X(31, 922), D | A | RC},
    {"cntlzw", X(31, 26), D | A | RC}, {"slw", X(31, 24), D | A | B | RC}, {"srw", X(31, 536), D | A | B | RC}, {"sraw", X(31, 792), D | A | B | RC},
    {"srawi", X(31, 824), D | A | B | RC}, {"mfcr", X(31, 19), D}, {"mtcrf", X(31, 144), D | 0xFF << 12}, {"crand", X(19, 257), D | A | B},
    {"crandc", X(19, 129), D | A | B}, {"creqv", X(19, 289), D | A | B}, {"crnand", X(19, 225), D | A | B}, {"crnor", X(19, 33), D | A | B},
    {"cror", X(19, 449), D | A | B}, {"crorc", X(19, 417), D | A | B}, {"crxor", X(19, 193), D | A | B}, {"mcrf", X(19, 0), CRF | 7 << 18},
    {"mfctr", X(31, 339) | SPR_CTR << 16, D}, {"mtctr", X(31, 467) | SPR_CTR << 16, D}, {"mflr", X(31, 339) | SPR_LR << 16, D}, {"mtlr", X(31, 467) | SPR_LR << 16, D},
    {"mfxer", X(31, 339) | SPR_XER << 16, D}, {"mtxer", X(31, 467) | SPR_XER << 16, D}, {"mcrxr", X(31, 512), CRF},
    {"sc", 0x44000002, 0}, {"rfi", 0x4C000064, 0}, {"mfhid2", X(31, 339) | 24 << 16 | 28 << 11, D}, {"mthid2", X(31, 467) | 24 << 16 | 28 << 11, D},
    {"lwz", 32u << 26, D | A | S16}, {"lwzu", 33u << 26, D | A | S16}, {"lbz", 34u << 26, D | A | S16}, {"lbzu", 35u << 26, D | A | S16},
    {"lhz", 40u << 26, D | A | S16}, {"lhzu", 41u << 26, D | A | S16}, {"lha", 42u << 26, D | A | S16}, {"lhau", 43u << 26, D | A | S16},
    {"stw", 36u << 26, D | A | S16}, {"stwu", 37u << 26, D | A | S16}, {"stb", 38u << 26, D | A | S16}, {"stbu", 39u << 26, D | A | S16},
    {"sth", 44u << 26, D | A | S16}, {"sthu", 45u << 26, D | A | S16}, {"lfs", 48u << 26, D | A | S16}, {"lfsu", 49u << 26, D | A | S16},
    {"lfd", 50u << 26, D | A | S16}, {"lfdu", 51u << 26, D | A | S16}, {"stfs", 52u << 26, D | A | S16}, {"stfsu", 53u << 26, D | A | S16},
    {"stfd", 54u << 26, D | A | S16}, {"stfdu", 55u << 26, D | A | S16}, {"lwzx", X(31, 23), D | A | B}, {"lwzux", X(31, 55), D | A | B},
    {"lbzx", X(31, 87), D | A | B}, {"lhzx", X(31, 279), D | A | B}, {"lhax", X(31, 343), D | A | B}, {"lhaux", X(31, 375), D | A | B}, {"stwx", X(31, 151), D | A | B},
    {"stwux", X(31, 183), D | A | B}, {"stbx", X(31, 215), D | A | B}, {"sthx", X(31, 407), D | A | B}, {"lwbrx", X(31, 534), D | A | B}, {"lhbrx", X(31, 790), D | A | B},
    {"stwbrx", X(31, 662), D | A | B}, {"sthbrx", X(31, 918), D | A | B}, {"lfsx", X(31, 535), D | A | B}, {"lfdx", X(31, 599), D | A | B}, {"stfsx", X(31, 663), D | A | B},
    {"stfdx", X(31, 727), D | A | B}, {"stfiwx", X(31, 983), D | A | B}, {"dcbz", X(31, 1014), A | B}, {"lmw", 46u << 26, D | A | 0xFFC}, {"stmw", 47u << 26, D | A | 0xFFC},
    {"lswi", X(31, 597), D | A | B}, {"stswi", X(31, 725), D | A | B}, {"lwarx", X(31, 20), D | A | B}, {"stwcx.", X(31, 150) | 1, D | A | B},
    {"fadd", X(63, 21), D | A | B}, {"fsub", X(63, 20), D | A | B}, {"fmul", X(63, 25), D | A | C}, {"fdiv", X(63, 18), D | A | B}, {"fmadd", X(63, 29), D | A | B | C},
    {"fmsub", X(63, 28), D | A | B | C}, {"fnmadd", X(63, 31), D | A | B | C}, {"fnmsub", X(63, 30), D | A | B | C}, {"fsel", X(63, 23), D | A | B | C},
    {"frsqrte", X(63, 26), D | B}, {"frsp", X(63, 12), D | B}, {"fctiw", X(63, 14), D | B}, {"fctiwz", X(63, 15), D | B}, {"fmr", X(63, 72), D | B}, {"fneg", X(63, 40), D | B},
    {"fabs", X(63, 264), D | B}, {"fnabs", X(63, 136), D | B}, {"fcmpu", X(63, 0), CRF | A | B}, {"fcmpo", X(63, 32), CRF | A | B},
    {"fadds", X(59, 21), D | A | B}, {"fsubs", X(59, 20), D | A | B}, {"fmuls", X(59, 25), D | A | C}, {"fdivs", X(59, 18), D | A | B}, {"fres", X(59, 24), D | B},
    {"fmadds", X(59, 29), D | A | B | C}, {"fmsubs", X(59, 28), D | A | B | C}, {"fnmadds", X(59, 31), D | A | B | C}, {"fnmsubs", X(59, 30), D | A | B | C},
    {"ps_add", X(4, 21), D | A | B}, {"ps_sub", X(4, 20), D | A | B}, {"ps_mul", X(4, 25), D | A | C}, {"ps_div", X(4, 18), D | A | B}, {"ps_sum0", X(4, 10), D | A | B | C},
    {"ps_sum1", X(4, 11), D | A | B | C}, {"ps_muls0", X(4, 12), D | A | C}, {"ps_muls1", X(4, 13), D | A | C}, {"ps_madds0", X(4, 14), D | A | B | C},
    {"ps_madds1", X(4, 15), D | A | B | C}, {"ps_madd", X(4, 29), D | A | B | C}, {"ps_msub", X(4, 28), D | A | B | C}, {"ps_nmadd", X(4, 31), D | A | B | C},
    {"ps_nmsub", X(4, 30), D | A | B | C}, {"ps_sel", X(4, 23), D | A | B | C}, {"ps_res", X(4, 24), D | B}, {"ps_rsqrte", X(4, 26), D | B}, {"ps_neg", X(4, 40), D | B},
    {"ps_mr", X(4, 72), D | B}, {"ps_abs", X(4, 264), D | B}, {"ps_nabs", X(4, 136), D | B}, {"ps_merge00", X(4, 528), D | A | B}, {"ps_merge01", X(4, 560), D | A | B},
    {"ps_merge10", X(4, 592), D | A | B}, {"ps_merge11", X(4, 624), D | A | B}, {"ps_cmpu0", X(4, 0), CRF | A | B}, {"ps_cmpo0", X(4, 32), CRF | A | B},
    {"ps_cmpu1", X(4, 64), CRF | A | B}, {"ps_cmpo1", X(4, 96), CRF | A | B}, {"mtfsb1.30", X(63, 38) | 30 << 21, 0}, {"mtfsb1.31", X(63, 38) | 31 << 21, 0}, {"mcrfs3", X(63, 64) | 3 << 18, CRF}, {"mcrfs4", X(63, 64) | 4 << 18, CRF}, {"psq_l", 56u << 26, D | A | S16}, {"psq_lu", 57u << 26, D | A | S16},
    {"psq_st", 60u << 26, D | A | S16}, {"psq_stu", 61u << 26, D | A | S16}, {"psq_lx", X(4, 6), D | A | B | 15 << 7}, {"psq_stx", X(4, 7), D | A | B | 15 << 7},
    {"bc", 16u << 26, 0},  // forward, over some of the next instructions
};
constexpr u32 N_FORMS = sizeof forms / sizeof *forms;

constexpr u32 TEXT = 0x80003000, LEN = 14;
static u8 *mem;
static u32 text[LEN + 2];  // (the end of the run, and a function that does nothing)
void sys_illegal(Cpu &c, u32 i) {
    if (broken = i != THE_END && reference; i == THE_END || broken) { stopped = true, c.cycles = -1; return; }
    printf("illegal %08x at %08x, seed %u\n", i, c.pc, seed0); for (u32 w : text) printf(" %08x", w); puts(""), fflush(stdout), _exit(1);
}
static bool calls;         // this run calls it: whatever is in a register is there afterwards, but for the numbers below

static bool few;  // FEW=1: a few registers, those with no host's one: what's kept of them from one instruction to the next
static u32 make(const Form &f, u32 at) {
    u32 w = f.base | (rnd() & f.fields);
    for (const u32 field : {D, A, B}) if (few && (f.fields & field) == field && rnd(8)) w = (w & ~field) | (14 + rnd(4)) * (field & -field);
    const u32 op = w >> 26, d = w >> 21 & 31, a = w >> 16 & 31, x = w >> 1 & 0x3FF;
    if (op == 16) {
        const u32 bo[] = {4, 12, 0, 2, 8, 10, 16, 18, 20}, again[] = {16, 16, 0, 8};
        if (at && !rnd(3)) return f.base | again[rnd(4)] << 21 | rnd(32) << 16 | (-(1 + rnd(at)) << 2 & 0xFFFC);  // (a loop)
        return f.base | bo[rnd(9)] << 21 | rnd(32) << 16 | (1 + rnd(LEN - at)) << 2;
    }
    const bool mem_op = (op >= 32 && op < 58) || (op >= 60 && op < 62), psq = op == 56 || op == 57 || op == 60 || op == 61;
    const bool string = !strncmp(f.name, "lsw", 3);
    const bool upd = (mem_op && op != 46 && op != 47 && (op & 1)) || (op == 31 && (x == 55 || x == 183 || x == 375));
    if (upd && (!a || (a == d && op < 48))) return make(f, at);  // (not allowed forms)
    if (op == 46 || string) {  // (the address register mustn't be loaded)
        w = (w & ~(D | A)) | (20 + rnd(5)) << 21 | (1 + rnd(12)) << 16;
        if (string) w = (w & ~B) | (1 + rnd(16)) << 11;
    }
    if (mem_op && rnd(3)) w = (w & ~(psq ? 0xFFFu : 0xFFFFu)) | rnd(64) * 4;
    return w;
}

static bool numbers;  // NUMBERS=1: nothing that isn't one, nor infinity (a PC gives what isn't a number another sign than the reference, by which way it's come to)
static double value() {
    u32 kind = rnd(16);
    if (numbers && (kind == 3 || kind == 4)) kind = 15;
    switch (calls && kind > 11 && kind < 15 ? 15 : kind) {
        case 12: return std::bit_cast<double>((u64)rnd(2) << 63 | (u64)rnd(0x800000) << 29);  // a float too small for a normal one, loaded
        case 13: return (double)(float)((s32)rnd() * 1e-28);  // (these make such results)
        case 14: return (double)(float)((s32)rnd() * 1e-47);
        case 0: return 0;
        case 1: return -0.0;
        case 2: return 1;
        case 3: return INFINITY;
        case 4: return NAN;
        case 5: return (s32)rnd();
        case 6: return (double)(float)((s32)rnd() * 1e-12);
        default: return (double)(float)((s32)rnd(20000) - 10000) / 64;
    }
}
static u32 ints() {
    switch (rnd(8)) {
        case 0: return rnd(4);
        case 1: return ~0u - rnd(4);
        case 2: return 0x80000000 + rnd(2);
        case 3: return rnd(40);
        case 4: return rnd();
        default: return 0x80100000 + rnd(0x4000) * 4;  // an address, mostly
    }
}

static u32 digits;  // (a c + b of doubles that are floats is rounded twice by the translation: once in some 10000 rounds the last digit differs)
static bool same(double a, double b) {
    if ((a != a && b != b) || std::bit_cast<u64>(a) == std::bit_cast<u64>(b)) return true;
    const float fa = (float)a, fb = (float)b;
    return fa == a && fb == b && std::fabs(a) >= 0x1p-126 && std::abs((s32)(std::bit_cast<u32>(fa) - std::bit_cast<u32>(fb))) == 1 && ++digits;
}

// The translator tells hardware from memory by the address register alone when a constant is added to it, and never expects hardware
// behind r1, r2 and r13 (the stack and the small data areas). Programs keep to that; random addresses don't: such runs are left out, and
// counted.
static std::vector<u32> touched;  // the pages a run may have written, emptied before the next one
static void touch(u32 ea) { for (u32 p = 0; p < 2; p++) touched.push_back((ea + p * 4096) & PHYS & ~4095u); }
constexpr u32 MTDMAU = 0x7C7AE3A6, MTDMAL = 0x7C9BE3A6;  // (from r3 and r4)
static bool odd_address(const Cpu &c, u32 w) {
    const u32 op = w >> 26, a = w >> 16 & 31;
    const bool psq = op == 56 || op == 57 || op == 60 || op == 61, x = (op == 31 && ((w >> 1 & 15) == 7 || (w >> 1 & 0x21F) == 0x216)) || (op == 31 && (w >> 1 & 7) == 5) || (op == 4 && (w >> 1 & 31) - 6 < 2);
    const u32 base = a ? c.gpr[a] : 0;
    if (w == MTDMAL) {  // (the locked cache at one end, and memory that isn't the program's at the other)
        const u32 u = c.spr[SPR_DMAU], l = c.gpr[4], to = (l & 16 ? l : u) & ~31u;
        for (u32 p = 0; p < 2; p++) touch(to + p * 4096);
        return l & 2 && ((l & PHYS) >> 14 != 0x8000 || (u & PHYS) >> 20 != 1);
    }
    if (op == 31 || op == 4) touch(base), touch(base + c.gpr[w >> 11 & 31]);
    if (x) {  // (only accesses with one end on each side)
        const u32 ea = base + c.gpr[w >> 11 & 31];
        const u32 b = w >> 11 & 31;
        if (paged && (((ea & PHYS) - PAGED + 256 < 512) || (!a && (b == 1 || b == 2 || b == 13) && (ea & PHYS) >= PAGED))) return true;
        return (ea ^ (ea + 31)) >> HW_BIT & 1 || (!a && (b == 1 || b == 2 || b == 13) && ea >> HW_BIT & 1);
    }
    if (!((op >= 32 && op < 56) || psq)) return false;
    const u32 ea = base + (psq ? (s32)(w << 20) >> 20 : (s32)(s16)w);
    touch(ea);
    if (!a) return false;
    if (paged && ((ea & PHYS) >= PAGED - 256 || (c.gpr[a] & PHYS) >= PAGED - 0x8000) && (a == 1 || a == 2 || a == 13 || (ea & PHYS) - PAGED + 256 < 512 || (ea ^ c.gpr[a]) >> 29 & 1)) return true;  // (a stack is never there)
    const u32 last = ea + (op == 46 || op == 47 ? 4 * (32 - (w >> 21 & 31)) - 1 : 7);
    const u32 hw = ea >> HW_BIT & 1;
    return hw != (base >> HW_BIT & 1) || hw != (last >> HW_BIT & 1) || (hw && (a == 1 || a == 2 || a == 13));
}

// A float with its bytes turned round is one too small for a normal one, and it goes to the function that turns them back, and from it: it must come as it is
static bool passed(u8 *m) {
    constexpr u32 f[] = {0xC0230000, 0x4800000D, 0xD0230004, THE_END,  // lfs f1, 0(r3); bl to the fifth; stfs f1, 4(r3)
                         0xD0230008, 0x80030008, 0x9003000C, 0xC023000C, 0x4E800020};  // stfs f1, 8(r3); lwz r0, 8(r3); stw r0, 12(r3); lfs f1, 12(r3); blr
    static Cpu c;
    mem = m;
    for (u32 j = 0; j < std::size(f); j++) put32(mem + (TEXT & PHYS) + 4 * j, f[j]);
    put32(mem + 0x100000, 0x3F);
    if (!translate(k, mem, TEXT, TEXT + sizeof f, {TEXT})) return false;
    c.gpr[3] = 0x80100000, c.pc = TEXT, c.cycles = 1000, c.mem = mem, c.pages = k.pages, c.code = k.rx, c.ring = c.ring_at = k.ring, c.msr = 0x3000, c.wgp = fifo[1], c.read = hw_read, c.write = hw_write, c.rare = ppc_rare;
    for (stopped = false; !stopped;) code_run(k, c);
    return be32(mem + 0x100004) == 0x3F && be32(mem + 0x100008) == 0x3F;
}

int main(int argc, char **argv) {
    const u32 rounds = argc > 1 ? atoi(argv[1]) : 2000, first = argc > 2 ? atoi(argv[2]) : 1;
    const char *only = argc > 3 ? argv[3] : nullptr;
    few = getenv("FEW"), numbers = getenv("NUMBERS");
    // the estimates' lines, all of them, are those of the consoles' chip
    u32 lines = 2166136261u;
    for (const auto &t : {k_estimates.ones, k_estimates.roots}) for (u32 k = 0; k < 32; k++) lines = (lines ^ t[k]) * 16777619;
    if (lines != 0x6702BE16) return printf("the estimates aren't the chip's: %08x\n", lines), 1;
    // each side's physical memory, its two ends joined: the translated code adds an offset after the mask, which only a random address can
    // tell
    constexpr u64 GB = 1u << 30, EDGE = 1 << 20;
    int files[2];
    u8 *mems[2];
    for (int j = 0; j < 2; j++) {
        const int fd = files[j] = memfd_create("memory", 0);
        if (fd < 0 || ftruncate(fd, GB)) return 2;
        u8 *m = mems[j] = (u8 *)mmap(nullptr, GB + 2 * EDGE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0) + EDGE;
        mmap(m, GB, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
        mmap(m - EDGE, EDGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, GB - EDGE);
        mmap(m + GB, EDGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    }
    // FAULTS=1: the translation's as code with Code::faults expects it, at each of its addresses, with nothing where the hardware is
    u8 *its = mems[1];
    if (getenv("FAULTS")) {
        k.faults = true;
        u8 *m = its = (u8 *)mmap(nullptr, 4 * GB + 2 * EDGE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0) + EDGE;
        for (u64 a = 0; a < 4 * GB; a += 2ull << HW_BIT) mmap(m + a, 1ull << HW_BIT, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, files[1], a % GB);
        struct sigaction act {};
        act.sa_flags = SA_SIGINFO, act.sa_sigaction = [](int, siginfo_t *, void *c) {
#ifdef __x86_64__
            auto &pc = ((ucontext_t *)c)->uc_mcontext.gregs[REG_RIP];
#else
            auto &pc = ((ucontext_t *)c)->uc_mcontext.pc;
#endif
            if (const u64 to = code_fault(k, pc)) { pc = to; return; }
            printf("a fault at %llx, seed %u:\n", (unsigned long long)pc, seed0);
            for (u32 w : text) printf(" %08x", w);
            puts(""), fflush(stdout), _exit(3);
        };
        sigaction(SIGSEGV, &act, nullptr);
    }
    for (int sig : {SIGSEGV, SIGILL, SIGBUS}) if (sig != SIGSEGV || !k.faults) signal(sig, [](int n) {
        printf("stopped by signal %d, seed %u:\n", n, seed0);
        for (u32 w : text) printf(" %08x", w);
        puts(""), fflush(stdout), _exit(3);
    });
    show = getenv("DUMP");  // (one run looked at: first the reference's accesses to the hardware, then the translation's)
    constexpr u32 CAP = 4 << 20;
    u8 *code = (u8 *)mmap(nullptr, CAP, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    code_init(k, code, code, CAP);
    const u32 fixed = k.size;
    k.paged = paged = getenv("PAGED");
    const bool by_pieces = getenv("PIECES");  // (and begun anywhere, by who has anything in the registers)
    u32 doors = 0;
    static u8 area[0x14000], after[0x14000];
    std::map<std::string, u32> bad;
    static Cpu init, x, y;
    u32 failures = 0, left_out = 0;
    if (!k.faults && !passed(mems[1])) printf("a number too small for a float is lost on its way to a function or back\n"), failures++;
    for (u32 r = 0; r < rounds; r++) {
        seed0 = first + r;
        seed = seed0 * 2654435761u | 1;
        for (u32 j = 0; j < LEN; j++) {
            const Form *f;
            do f = &forms[rnd(N_FORMS)]; while (only && rnd(3) && strcmp(f->name, only));
            text[j] = make(*f, j);
        }
        // rows of writes to the graphics FIFO, as programs do them: from a register that has it or gets it on the way, or that doesn't after all
        const u32 to = 14 + rnd(18), rows = rnd(3) ? 0 : 1 + rnd(3);
        for (u32 j = 0; rows && j < LEN; j++) {
            const u32 ops[] = {36, 38, 44, 52, 54};
            if (rnd(4) < rows) text[j] = ops[rnd(5)] << 26 | rnd(32) << 21 | to << 16 | 0x8000;
            else if (!rnd(12)) text[j] = 15u << 26 | to << 21 | 0xCC01;
        }
        // pairs written there too, as numbers of any kind: by the very address, or by two registers
        const u32 door = seed0 % 7 == 3 ? 14 + rnd(18) : 0;
        for (u32 j = 0; door && j < LEN; j++) if (rnd(2))
            text[j] = rnd(3) ? 60u << 26 | rnd(32) << 21 | door << 16 | rnd(16) << 12 | (rnd(4) ? 0 : 4 * rnd(4)) : 4u << 26 | rnd(32) << 21 | door << 11 | rnd(16) << 7 | 7 << 1;
        // a comparison, "equal" joined to one of its other two results as compilers do it, and a jump by that with something in between
        if (seed0 % 3 == 1) {
            const u32 at = rnd(LEN - 5), field = rnd(8), ops[] = {10u << 26, 11u << 26, 31u << 26, 31u << 26 | 32 << 1, 63u << 26, 63u << 26 | 32 << 1};
            const u32 to = 2 + rnd(2), other = rnd(2), into = field << 2;
            text[at] = ops[rnd(6)] | field << 23 | rnd(32) << 16 | rnd(32) << 11;
            text[at + 1] = 19u << 26 | (into | to) << 21 | (into | (other ? 2 : rnd(2))) << 16 | (into | (other ? rnd(2) : 2)) << 11 | 449 << 1;
            text[at + 3] = 16u << 26 | (rnd(2) ? 12 : 4) << 21 | (into | (rnd(3) ? to : rnd(4))) << 16 | (1 + rnd(LEN - at - 4)) << 2;
        }
        // a loop that copies, one by one, which is done at once
        const u32 loop = seed0 % 6 == 5 ? rnd(4) : ~0u, unit = rnd(3), ctr = rnd(2), down = rnd(2), R = 14 + rnd(12);
        if (loop != ~0u) {
            const u32 by = (down ? 0 - (1u << unit) : 1u << unit) & 0xFFFF, op = unit == 0 ? 35 : unit == 1 ? 41 : 33, regs[] = {R, R + 1, R + 2, rnd(8) ? 0 : 3 + rnd(8)};
            text[loop] = op << 26 | regs[3] << 21 | regs[0] << 16 | by, text[loop + 1] = (op + 4) << 26 | regs[3] << 21 | regs[1] << 16 | by;
            if (ctr) text[loop + 2] = 0x4200FFF8; else text[loop + 2] = 13u << 26 | regs[2] << 21 | regs[2] << 16 | 0xFFFF, text[loop + 3] = 0x4082FFF4;
        }
        // rows of pairs one after another: how far they are tells what kind of numbers they hold, if nothing else does
        if (seed0 % 4 == 2) for (u32 j = 0, by = 2u << rnd(3), at = rnd(64) * 4, gq = rnd(8), base = rnd(32), op = rnd(2) ? 56 : 60; j < LEN; j++)
            if (!rnd(3)) text[j] = op << 26 | rnd(32) << 21 | base << 16 | gq << 12 | ((at += by) & 0xFFF);
        const u32 dma = rnd(6) ? ~0u : rnd(LEN - 1);
        if (dma != ~0u) text[dma] = MTDMAU, text[dma + 1] = MTDMAL;
        const u32 back = rnd(7) ? ~0u : rnd(LEN), back_to = rnd(2) ? back + 1 : LEN;  // (to where it was left, as a rule: the translation knows of that)
        for (u32 j = 0; j < LEN; j++) if (text[j] == 0x4C000064) text[j] = 0x60000000;  // (one at most: it goes to one place)
        // (never to where a jump goes: what the translation knows there of a register, that its halves are the same, is so by the program's own ways)
        bool jumped = false;
        for (u32 j = 0; j < LEN; j++) jumped |= text[j] >> 26 == 16 && j + (s16)(text[j] & 0xFFFC) / 4 == back_to;
        if (back != ~0u && !jumped) text[back] = 0x4C000064;
        text[LEN] = THE_END, text[LEN + 1] = 0x4E800020;
        if ((calls = seed0 % 5 == 4)) { const u32 j = 1 + rnd(LEN - 2); text[j] = 0x48000001 | (LEN + 1 - j) << 2; }
        for (u32 p : touched) for (u8 *m : mems) memset(m + p, 0, 4096);
        touched.clear();
        mem = mems[0];
        for (u32 j = 0; j < std::size(text); j++) put32(mem + (TEXT & PHYS) + 4 * j, text[j]);
        memset((void *)&init, 0, sizeof init);
        for (u32 j = 0; j < 32; j++) init.gpr[j] = ints(), init.fpr[j][0] = value(), init.fpr[j][1] = value();
        for (u32 j = 0; j < 8; j++) init.cr[j] = 1 << rnd(4);
        if (rows && rnd(8)) init.gpr[to] = 0xCC010000;
        if (door) init.gpr[door] = 0xCC008000;
        if (loop != ~0u) {
            const u32 near = rnd(3) ? 0x2000 : 1 + rnd(40);
            init.gpr[R] = (rnd(2) ? 0x80100000 : 0xC0100000) + 0x3000 + (rnd(0x1000) & (rnd(4) ? ~3u : ~0u)), init.gpr[R + 1] = init.gpr[R] + (rnd(2) ? near : 0 - near) * (rnd(2) ? 4 : 1), init.gpr[R + 2] = 1 + rnd(200);
        }
        if (dma != ~0u) init.gpr[3] = 0x80100000 + rnd(0x4000) * 4, init.gpr[4] = 0xE0000000 | rnd(0x4000);
        const u32 types[] = {0, 4, 5, 6, 7};
        const auto scale = [&] { return rnd(3) ? rnd(3) ? rnd(64) : 60 + rnd(4) : 0; };  // (those that go to the left a few places have their own way)
        for (u32 j = 1; j < 8; j++) init.gqr[j] = (types[rnd(5)] | scale() << 8) << 16 | types[rnd(5)] | scale() << 8;
        init.plain_call = rnd(2), init.spr[SPR_HID0] = rnd(), init.srr0 = TEXT + 4 * back_to, init.srr1 = 0x3000 | rnd(4);
        init.ca = rnd(2), init.so = !rnd(4), init.ctr = 1 + rnd(loop != ~0u && ctr ? 200 : 3), init.lr = rnd(), init.pc = TEXT, init.cycles = 1000, init.mem = mem, init.pages = k.pages, init.code = code, init.ring = init.ring_at = k.ring;
        if (by_pieces && rnd(2)) init.pc = TEXT + 4 * rnd(LEN);
        init.read = hw_read, init.write = hw_write, init.rare = ppc_rare, init.xer_count = rnd(9), init.msr = 0x3000, init.spr[25] = paged;
        for (u32 j = 0; j < sizeof area; j += 4) { const u32 v = rnd() | (calls ? 0x8000 : 0); memcpy(area + j, &v, 4); }
        if (show) for (u32 j = 0; j < 32; j++) printf("%sr%u %08x%s", j % 8 ? "  " : "", j, init.gpr[j], j % 8 == 7 ? "\n" : "");
        // the reference
        memcpy(mem + 0x100000 - 0x2000, area, sizeof area);
        x = init, stopped = false, hw_log = 0, x.wgp = fifo[0];
        bool odd = false;
        reference = true;
        for (u32 steps = 0; !stopped && !odd; steps++) {
            odd = steps > 2000;
            const u32 w = be32(mem + (x.pc & PHYS));
            odd |= odd_address(x, w);
            if (!odd) ppc_step(x, w), odd = broken;
        }
        reference = broken = false;
        for (u32 j = 0; j < std::size(text); j++) odd |= be32(mem + (TEXT & PHYS) + 4 * j) != text[j];  // (it wrote over itself)
        if (odd) { left_out++; continue; }
        const u64 log1 = hw_log;
        memcpy(after, mem + 0x100000 - 0x2000, sizeof area);
        // the translation
        mem = mems[1];
        memcpy(mem + 0x100000 - 0x2000, area, sizeof area);
        for (u32 j = 0; j < std::size(text); j++) put32(mem + (TEXT & PHYS) + 4 * j, text[j]);
        k.size = fixed, k.floats0 = seed0 & 1, k.units.clear(), k.in_page.clear(), k.sites.clear();
        for (u32 j = 1; j < 8; j++) k.usual[j] = {rnd(4) ? init.gqr[j] : rnd(2) ? 0 : init.gqr[rnd(8)], ~0u};  // (nearly always so)
        for (u32 j = 1; j < 8; j++) for (const bool load : {false, true}) k.kinds[j][load][init.gqr[j] >> (load ? 16 : 0) & 7] = rnd(3);
        k.varies = rnd() & rnd();
        if (u32 *const p = k.pages[page_of(TEXT)]; p != k.none) for (u32 j = 0; j < std::size(text); j++) p[(TEXT >> 2 & 1023) + j] = 0;  // (the last run's places)
        k.waiting.clear(), k.ahead.clear();
        if (by_pieces ? !translate_from(k, mem, TEXT) : !translate(k, mem, TEXT, TEXT + sizeof text, {TEXT})) return 1;
        y = init, y.mem = its, stopped = false, hw_log = 0, y.wgp = fifo[1];
        if (getenv("DUMP")) { FILE *o = fopen(getenv("DUMP"), "wb"); fwrite(code, 1, k.size, o), fclose(o), printf("enter at %x, the run at %x, %x bytes; back to %u; parts %u\n", k.enter, fixed, k.size, back_to, seed0 >> 1 & 1); for (u32 w : text) printf(" %08x", w); puts(""), fflush(stdout); }
        // left at times, as a slice's end does, and gone on with where it was; MSR_FP off meanwhile, at times
        const bool parts = seed0 & 2;
        for (u32 n = 0; !stopped && n < 20000; n++) {
            if (parts) y.cycles = rnd(24);
            else if (y.cycles < 0) y.cycles = 1000;
            if (!code_at(k, y.pc) && !translate_from(k, mem, y.pc)) return printf("nothing at %08x, seed %u\n", y.pc, seed0), 1;
            code_run(k, y);
            if (y.trap == 2) { if (y.trap = 0; !translate_apart(k, mem, y.pc)) return 1; doors++; }
            else if (y.trap) y.trap = 0, y.msr |= MSR_FP;
            else if (parts && !stopped && rnd(2)) y.msr &= ~MSR_FP;
        }
        bool same_mem = !memcmp(after, mem + 0x100000 - 0x2000, sizeof area);
        for (u32 p : touched) if (memcmp(mems[0] + p, mems[1] + p, 4096)) {
            same_mem = false;
            if (failures < 3) for (u32 n = 0, b = 0; b < 4096 && n < 4; b += 4)
                if (memcmp(mems[0] + p + b, mems[1] + p + b, 4)) printf("%08x: %08x, translated %08x\n", p + b, be32(mems[0] + p + b), be32(mems[1] + p + b)), n++;
        }
        const u32 filled = in_fifo(&x);
        bool ok = stopped && log1 == hw_log && same_mem && filled == in_fifo(&y) && !memcmp(fifo[0], fifo[1], filled) && x.lr == y.lr && x.ctr == y.ctr && x.ca == y.ca && x.so == y.so && x.ov == y.ov && x.xer_count == y.xer_count && x.pc == y.pc && x.srr0 == y.srr0 && ((x.srr1 ^ y.srr1) & ~MSR_FP) == 0;
        for (u32 j = 0; j < 32; j++) ok = ok && x.gpr[j] == y.gpr[j] && same(x.fpr[j][0], y.fpr[j][0]) && same(x.fpr[j][1], y.fpr[j][1]);
        for (u32 j = 0; j < 8; j++) ok = ok && x.cr[j] == y.cr[j];
        if (ok) continue;
        failures++;
        for (int f : files) fallocate(f, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, 0, GB);  // (it may have written anywhere)
        for (u32 j = 0; j < LEN; j++) for (const Form &f : forms) if ((text[j] & ~f.fields) == f.base) { bad[f.name]++; break; }
        if (failures > 3) continue;
        printf("seed %u: stopped %d, hardware %s, memory %s\n", seed0, stopped, log1 == hw_log ? "same" : "differs", same_mem ? "same" : "differs");
        for (u32 j = 0; j < LEN; j++) for (const Form &f : forms) if ((text[j] & ~f.fields) == f.base) { printf("  %08x %s d%u a%u b%u c%u\n", text[j], f.name, text[j] >> 21 & 31, text[j] >> 16 & 31, text[j] >> 11 & 31, text[j] >> 6 & 31); break; }
        for (u32 j = 0; j < 32; j++) {
            if (x.gpr[j] != y.gpr[j]) printf("  r%u: %08x, translated %08x (was %08x)\n", j, x.gpr[j], y.gpr[j], init.gpr[j]);
            for (u32 h = 0; h < 2; h++) if (!same(x.fpr[j][h], y.fpr[j][h])) printf("  f%u.%u: %.17g, translated %.17g (was %.17g)\n", j, h, x.fpr[j][h], y.fpr[j][h], init.fpr[j][h]);
        }
        for (u32 j = 0; j < 8; j++) if (x.cr[j] != y.cr[j]) printf("  cr%u: %x, translated %x\n", j, x.cr[j], y.cr[j]);
        if (filled != in_fifo(&y)) printf("  %u bytes in the list, translated %u\n", filled, in_fifo(&y));
        for (u32 j = 0; j < filled; j += 4) if (memcmp(fifo[0] + j, fifo[1] + j, 4)) printf("  the list's %u: %08x, translated %08x\n", j, be32(fifo[0] + j), be32(fifo[1] + j));
        if (x.ca != y.ca || x.so != y.so || x.ctr != y.ctr || x.lr != y.lr || x.pc != y.pc) printf("  ca %u %u so %u %u ctr %x %x lr %x %x pc %x %x\n", x.ca, y.ca, x.so, y.so, x.ctr, y.ctr, x.lr, y.lr, x.pc, y.pc);
    }
    printf("%u rounds of %u instructions, %u wrong, %u left out, %u last digits\n", rounds, LEN, failures, left_out, digits);
    if (by_pieces) printf("%u came with other numbers\n", doors);
    std::multimap<u32, std::string, std::greater<u32>> top;
    for (auto &b : bad) top.insert({b.second, b.first});
    u32 n = 0;
    for (auto &t : top) if (n++ < 14) printf("  %s %u", t.second.c_str(), t.first);
    if (failures) puts("");
    return failures != 0;
}
