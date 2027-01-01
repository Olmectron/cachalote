// PowerPC to AArch64. See docs/design.md; in short:
//
//   x0-x13, x19-x23  r0 r1 r3-r13 r31, r30-r26 (the rest of the 32 stay in Cpu)      x24  CTR
//   x14 x15          the host address two of those registers point at, for the block's loads and stores
//   x16 x17 x30      temporaries                                                      w25  the slice's cycles
//   x18              Cpu::ring_at: calls push there what their return is compared with
//   x26 the code     x27 the table of places     x28 the guest's memory               x29  Cpu
//   v0-v25           f0-f13, f31-f20, both halves as doubles, or as floats inside a block (Tr::form)          v26-v31 temporaries
//
// The guest's stack and link register are data like any other, so its system can switch threads as it likes; the host's stack isn't
// used. A guest's call is a host's `bl` and its return a `ret`, only so that the processor predicts it: where it goes is what the call
// left in a ring for that guest address, or the place the table gives when the program went another way.
#include "translate.h"

#include <atomic>
#include <map>
#include <algorithm>
#include <cstdlib>
#include <utility>

#include "a64.h"
#include "estimates.h"
#ifdef __x86_64__  // (a PC: the same words, made into its own by x64.h)
#include "x64.h"
constexpr bool X64 = true;
#else
constexpr bool X64 = false;
#endif

using namespace a64;

namespace {
constexpr u32 CYC = 25, CODE = 26, PAGES = 27, MEM = 28, CTX = 29, CTR = 24, RING = 18, T0 = 16, T1 = 17, T2 = 30;
constexpr u32 V0 = 26, V1 = 27, V2 = 28;  // temporaries
#define OFF(f) ((u32)offsetof(Cpu, f))

constexpr int host_gpr(u32 g) { return g == 0 ? 0 : g == 1 ? 1 : g >= 3 && g <= 13 ? (int)g - 1 : g == 31 ? 13 : g >= 26 && g <= 30 ? 19 + 30 - (int)g : -1; }
// (compilers take those a callee keeps from f31 down, and what's written by hand goes a little past f13: the ones between are used least)
constexpr int host_fpr(u32 f) { return f < 16 ? (int)f : f >= 22 ? 16 + 31 - (int)f : -1; }

// the fixed parts' places, the same in every Code (code_init writes them first)
struct Stubs {
    u32 leave, enter, rare, rare_leave, lost, locked, direct[2], read[4], write[4], psq_l[2], psq_st[2], psq_out[2], scales[2], floats[2][2], root, one_over[2], roots, ones;
} stubs;
#ifdef __x86_64__
std::vector<u32> stub_at;  // (those are the words', and this is where each is)
#endif
void *direct_of(u32 w, bool &floats) { return HARDWARE || w >> 26 != 1 || !g_code_direct ? nullptr : g_code_direct(w, floats); }

// where a special register that's only kept is, in Cpu (CTR has its own); ~0: C++ has to know
constexpr u32 spr_off(u32 n) {
    switch (n) {
        case SPR_LR: return OFF(lr);
        case SPR_CTR: return OFF(ctr);
        case SPR_SRR0: return OFF(srr0);
        case SPR_SRR1: return OFF(srr1);
        case SPR_SPRG0: case SPR_SPRG0 + 1: case SPR_SPRG0 + 2: case SPR_SPRG0 + 3: case SPR_HID2: case SPR_DMAU: return OFF(spr) + 4 * n;
    }
    if ((n & ~15u) == 528 || (n & ~15u) == 560) return OFF(spr) + 4 * n;  // (the memory's blocks: a program reads one a million times to pass the time)
    return n >= SPR_GQR0 && n < SPR_GQR0 + 8 ? OFF(gqr) + 4 * (n - SPR_GQR0) : ~0u;
}

// ---- decoding what the analysis needs
struct I {
    u32 w;
    u32 op() const { return w >> 26; }
    u32 d() const { return w >> 21 & 31; }
    u32 a() const { return w >> 16 & 31; }
    u32 b() const { return w >> 11 & 31; }
    u32 c() const { return w >> 6 & 31; }
    u32 x() const { return w >> 1 & 0x3FF; }
    s32 simm() const { return (s16)w; }
    u32 uimm() const { return w & 0xFFFF; }
    bool rc() const { return w & 1; }
};

u32 mask_of(u32 mb, u32 me) {
    const u32 a = 0xFFFFFFFFu >> mb, b = 0xFFFFFFFFu << (31 - me);
    return mb <= me ? a & b : a | b;
}

enum Kind : u8 { PLAIN, RARE, BAD, END_RARE };  // RARE: ppc_rare does it; END_RARE: it does it and the control goes back to C++
// What an instruction reads and writes of CR (a bit a field) and CA, for the analysis of what's needed later. BAD: no instruction.
struct Effects {
    Kind kind = PLAIN;
    u8 cr_read = 0, cr_write = 0;
    bool ca_read = false, ca_write = false;
};

Effects effects(I i) {
    Effects e;
    auto rare = [&] { e.kind = RARE; };
    auto rare_all = [&] { e.kind = RARE, e.cr_read = 0xFF, e.ca_read = true; };
    switch (i.op()) {
        case 3: break;
        case 7: case 14: case 15: case 21: case 20: case 23: case 24: case 25: case 26: case 27: break;
        case 8: case 12: e.ca_write = true; break;
        case 13: e.ca_write = true, e.cr_write = 1; break;
        case 10: case 11: e.cr_write = 1 << (i.d() >> 2); break;
        case 28: case 29: e.cr_write = 1; break;
        case 16: if (!(i.d() & 16)) e.cr_read = 1 << (i.a() >> 2); break;
        case 1: if (HARDWARE) { e.kind = BAD; break; }  // (sys_hle)
            if (bool f; direct_of(i.w, f)) { rare_all(); break; }  // (what it's given may come in any register: a program's function may end by jumping to it)
            [[fallthrough]];
        case 17: e.kind = HARDWARE ? PLAIN : END_RARE, e.cr_read = 0xFF, e.ca_read = true; break;
        case 18: break;
        case 19:
            switch (i.x()) {
                case 16: case 528: if (!(i.d() & 16)) e.cr_read = 1 << (i.a() >> 2); break;
                case 50: e.kind = END_RARE, e.cr_read = 0xFF, e.ca_read = true; break;
                case 150: break;
                case 0: e.cr_read = 1 << (i.a() >> 2), e.cr_write = 1 << (i.d() >> 2); break;
                case 257: case 129: case 289: case 225: case 33: case 449: case 417: case 193:
                    e.cr_read = 1 << (i.a() >> 2) | 1 << (i.b() >> 2) | 1 << (i.d() >> 2);  // (one bit of the field written: the rest is read)
                    if (i.a() == i.b() && (i.x() == 193 || i.x() == 289)) e.cr_read = 1 << (i.d() >> 2);
                    break;
                default: e.kind = BAD;
            }
            break;
        case 31: {
            const u32 x = i.x(), y = x & 0x1FF;
            if (i.w & 0x400 && (y == 266 || y == 10 || y == 138 || y == 234 || y == 202 || y == 40 || y == 8 || y == 136 || y == 232 || y == 200 || y == 104 || y == 235 || y == 491 || y == 459)) {
                rare_all();
                break;
            }
            if (i.rc()) switch (x) {
                case 266: case 10: case 138: case 234: case 202: case 40: case 8: case 136: case 232: case 200: case 104: case 235: case 491: case 459:
                case 75: case 11: case 28: case 60: case 444: case 412: case 316: case 284: case 476: case 124: case 954: case 922: case 26: case 24:
                case 536: case 792: case 824: e.cr_write = 1; break;
            }
            switch (x) {
                case 10: case 8: e.ca_write = true; break;
                case 138: case 234: case 202: case 136: case 232: case 200: e.ca_read = e.ca_write = true; break;
                case 792: case 824: e.ca_write = true; break;
                case 0: case 32: e.cr_write = 1 << (i.d() >> 2); break;
                case 266: case 40: case 104: case 235: case 491: case 459: case 75: case 11: case 28: case 60: case 444: case 412: case 316: case 284:
                case 476: case 124: case 954: case 922: case 26: case 24: case 536: break;
                case 23: case 55: case 87: case 119: case 279: case 311: case 343: case 375: case 151: case 183: case 215: case 247: case 407: case 439:
                case 534: case 790: case 662: case 918: case 535: case 567: case 599: case 631: case 663: case 695: case 727: case 759: case 983: break;
                case 1014: case 86: case 54: case 278: case 246: case 470: case 598: case 854: case 566: case 306: case 370: case 4: break;
                case 83: break;
                case 146: break;
                case 339: {
                    const u32 n = i.a() | i.b() << 5;
                    if (n == SPR_XER) e.ca_read = true;
                    else if (spr_off(n) == ~0u) rare();
                    break;
                }
                case 467: {
                    const u32 n = i.a() | i.b() << 5;
                    if (n == SPR_XER) e.cr_read = 0xFF, e.ca_write = true;  // (comparisons not made yet take SO)
                    else if (HARDWARE && n == SPR_GQR0) e.kind = END_RARE, e.cr_read = 0xFF, e.ca_read = true;  // (Code::floats0)
                    else if (spr_off(n) == ~0u && !(HARDWARE && n == SPR_DMAL)) rare();
                    break;
                }
                case 19: e.cr_read = 0xFF; break;
                case 144: for (u32 f = 0; f < 8; f++) if (i.w >> (19 - f) & 1) e.cr_write |= 1 << f; break;
                case 512: rare_all(); break;
                case 150: rare(), e.cr_write = 1; break;
                case 371: break;
                case 20: case 597: case 533: case 725: case 661: case 982: case 595: case 659: case 210: case 242: case 310: case 438: rare(); break;
                default: e.kind = BAD;
            }
            break;
        }
        case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39: case 40: case 41: case 42: case 43: case 44: case 45: case 46: case 47:
        case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55: case 56: case 57: case 60: case 61: break;
        case OP_CLASS: e.cr_write = 1 << (i.d() >> 2); break;  // (word())
        case 5: rare(); break;  // (not the processor's: System::widen_program)
        case 59:
            switch (i.x() & 31) {
                case 18: case 20: case 21: case 24: case 25: case 28: case 29: case 30: case 31: break;
                default: e.kind = BAD;
            }
            if (i.rc() && !e.kind) rare(), e.cr_write = 2;
            break;
        case 63:
            switch (i.x() & 31) {
                case 18: case 20: case 21: case 23: case 25: case 26: case 28: case 29: case 30: case 31: break;
                default:
                    switch (i.x()) {
                        case 0: case 32: e.cr_write = 1 << (i.d() >> 2); return e;
                        case 12: case 14: case 15: case 40: case 72: case 136: case 264: break;
                        case 583: case 711: case 38: case 70: case 134: rare(); break;
                        case 64: rare(), e.cr_write = 1 << (i.d() >> 2); break;
                        default: e.kind = BAD;
                    }
            }
            if (i.rc() && e.kind != BAD) rare(), e.cr_write = 2;
            break;
        case 4:
            switch (i.x() & 31) {
                case 10: case 11: case 12: case 13: case 14: case 15: case 18: case 20: case 21: case 23: case 24: case 25: case 26: case 28: case 29: case 30: case 31: break;
                case 6: case 7: return e;
                default:
                    switch (i.x()) {
                        case 0: case 32: case 64: case 96: e.cr_write = 1 << (i.d() >> 2); return e;
                        case 40: case 72: case 136: case 264: case 528: case 560: case 592: case 624: break;
                        case 1014: return e;
                        default: e.kind = BAD;
                    }
            }
            if (i.rc() && e.kind != BAD) rare(), e.cr_write = 2;
            break;
        default: e.kind = BAD;
    }
    if ((i.op() == 20 || i.op() == 21 || i.op() == 23) && i.rc()) e.cr_write = 1;
    if (e.kind == BAD) e.cr_read = 0xFF, e.ca_read = true;
    return e;
}

// the floating point registers it needs, and those it writes whole (one half written is a need of the other)
void fp_effects(I i, u32 &rd, u32 &wr) {
    const u32 d = 1u << i.d(), abc = 1u << i.a() | 1u << i.b() | 1u << i.c(), op = i.op(), x = i.x();
    rd = wr = 0;
    if (op == 1) rd = ~0u;
    else if (op == 48 || op == 49 || op == 56 || op == 57 || op == 5) wr = d;
    else if ((op >= 50 && op <= 55) || op == 60 || op == 61) rd = d;
    else if (op == 31) {
        if (x == 535 || x == 567) wr = d;
        else if (x == 599 || x == 631 || x == 663 || x == 695 || x == 727 || x == 759 || x == 983) rd = d;
    } else if (op == 59) rd = abc, wr = d;
    else if (op == OP_CLASS) rd = 1u << i.b();
    else if (op == 63) {
        if (x == 0 || x == 32) rd = abc;
        else if (x == 12) rd = 1u << i.b(), wr = d;
        else if (x == 583 || x == 711 || x == 38 || x == 70 || x == 134 || x == 64) rd = ~0u;
        else rd = abc | d;
    } else if (op == 4 && x != 1014) {
        if ((x & 31) == 6) wr = d;
        else if ((x & 31) == 7) rd = d;
        else rd = abc, wr = (x & 31) ? d : 0;
    }
    if (op >= 59 && i.rc() && op != 60 && op != 61) rd = ~0u, wr = 0;
}

// The registers it truly reads (above, all those its word names), and those it writes any half of
void fp_uses(I i, u32 &rd, u32 &wr) {
    const u32 d = 1u << i.d(), a = 1u << i.a(), b = 1u << i.b(), c = 1u << i.c(), op = i.op(), x = i.x(), x5 = x & 31;
    rd = wr = 0;
    if (op == 48 || op == 49 || op == 50 || op == 51 || op == 56 || op == 57 || op == 5 || (op == 4 && x5 == 6)) wr = d;
    else if ((op >= 52 && op <= 55) || op == 60 || op == 61 || (op == 4 && x5 == 7)) rd = d;
    else if (op == 31) (x & ~96u) == 535 ? wr = d : rd = d;  // (535 567 599 631)
    else if (op == OP_CLASS) rd = b;
    else if ((op == 4 && x != 1014) || op == 59 || op == 63) {
        const bool ps = op == 4;
        switch (x5) {
            case 0: rd = a | b; return;
            case 6: return;
            case 7: x == 711 ? rd = b : wr = d; return;
            case 8: case 22: case 24: case 26: rd = b; break;
            case 12: rd = ps ? a | c : b; break;
            case 14: case 15: rd = ps ? a | b | c : b; break;
            case 13: case 25: rd = a | c; break;
            case 16: case 18: case 20: case 21: rd = a | b; break;
            default: rd = a | b | c;
        }
        wr = d;
    }
}

// Registers whose value an instruction stores or moves as it is, whatever it is, `after` being those something after it does that with; and
// what it makes of the one it writes: a value of memory's (or a move of one that may be), or arithmetic's
struct Moves { u32 from; enum : u8 { NOTHING, MADE, LOADED, HALF_LOADED, MOVED } makes; };
Moves moves(I i, u32 after) {
    const u32 op = i.op(), x = i.x(), x5 = x & 31, d = 1u << i.d(), a = 1u << i.a(), b = 1u << i.b(), c = 1u << i.c(), w = after & d ? ~0u : 0;
    if (op == 1) return {~0u, Moves::NOTHING};
    if (op == 48 || op == 49 || op == 56 || op == 57) return {0, Moves::LOADED};
    if (op == 50 || op == 51) return {0, Moves::HALF_LOADED};
    if ((op >= 52 && op <= 55) || op == 60 || op == 61) return {d, Moves::NOTHING};
    if (op == 31) {
        if (x == 535 || x == 567) return {0, Moves::LOADED};
        if (x == 599 || x == 631) return {0, Moves::HALF_LOADED};
        return {x == 663 || x == 695 || x == 727 || x == 759 || x == 983 ? d : 0, Moves::NOTHING};
    }
    if (op == 59 || op == 5) return {0, Moves::MADE};
    if (op == 63) {
        if (x == 12) return {0, Moves::MADE};
        if (x == 72 || x == 40 || x == 264 || x == 136) return {b & w, Moves::MOVED};
        return x5 == 23 ? Moves{(b | c) & w, Moves::MOVED} : Moves{0, Moves::NOTHING};  // (doubles: the other half is what it was)
    }
    if (op != 4 || x == 1014 || !x5) return {0, Moves::NOTHING};
    if (x5 == 6) return {0, Moves::LOADED};
    if (x5 == 7) return {d, Moves::NOTHING};
    if (x5 == 8) return {b & w, Moves::MOVED};
    if (x5 == 16) return {(a | b) & w, Moves::MOVED};
    if (x5 == 23) return {(b | c) & w, Moves::MOVED};
    return x5 == 10 || x5 == 11 ? Moves{c & w, Moves::MOVED} : Moves{0, Moves::MADE};
}

bool is_branch(I i) { return i.op() == 16 || i.op() == 18 || (i.op() == 19 && (i.x() == 16 || i.x() == 528)); }
bool always(I i) { return i.op() == 18 || (i.d() & 20) == 20; }  // a branch taken whatever comes
bool links(I i) { return i.w & 1; }
u32 target_of(I i, u32 pc) { return (i.w & 2 ? 0 : pc) + (i.op() == 16 ? (s32)(s16)(i.w & 0xFFFC) : (s32)(i.w << 6) >> 6 & ~3); }

// ---- the translation of one range
struct Tr {
    Code &k;
    const u8 *mem;
    u32 lo, hi, n;
    u32 *at;           // the next word of code
    u32 *start, *end;
    bool full = false;
    bool ended = true;          // the last block doesn't go on in the next
    std::vector<u32> host;      // by instruction: its place in the code (words from start), 0 for none
    // a block starts here; and the slice is checked; not part of this range's code; the block is only reached from the one before it, whose
    // state goes on in it
    enum : u8 { LEAD = 1, CHECK = 2, SKIP = 4, CONT = 8, HARD = 16 };
    std::vector<u8> flags, live_cr, live_ca, in_cr;  // (live: needed after the instruction)
    std::vector<u8> back_cr, back_ca;                // what a return hands back that no convention says (the floats: back_fp)
    std::vector<u32> back_fp;
    std::vector<u32> live_fp, in_fp;          // (in: needed before it)
    std::vector<u32> moved, in_moved;         // floating point registers that something after it (or from it on) stores or moves as they are
    std::vector<u64> may;                     // before it: those that may hold what memory had. The high half: also as a function's first ones
    struct Fix { u32 at, to; };
    std::vector<Fix> fixes;
    std::vector<u32> entries_;
    bool pieces = false;  // what can be reached from one place, not a whole program
    bool part = false;    // a whole one that's linked to others: who calls its functions isn't all here

    // (one that asks for the class of the last result is an instruction of ours when it's known whose: OP_CLASS, the field it's for, 3 or 4, the register)
    u32 word(u32 pc) const {
        const u32 w = be32(mem + code_place(pc));
        if ((w & 0xFC0007FE) != 0xFC000080 || (w >> 18 & 7) - 3 > 1) return w;
        const u32 f = classed_by(mem, pc);
        return f == ~0u ? w : OP_CLASS << 26 | (w & 0x03800000) | (w >> 18 & 7) << 16 | f << 11;
    }
    u32 idx(u32 pc) const { return (pc - lo) >> 2; }
    bool inside(u32 pc) const { return pc - lo < hi - lo && !(flags[idx(pc)] & SKIP); }

    void e(u32 w) {
        track(w);
        if (at < end) *at++ = w;
        else full = true;
    }
    // A place something may come to from elsewhere (or that's told to it, before it goes): nothing's known of T0, T1 and T2 there
    u32 here() { return forget(), (u32)(at - start); }

    // Which of the guest's registers with no host's one T0, T1 and T2 are the same as: a program that has many in use works on the same one several
    // times in a row, and reading it back from Cpu just after writing it there is the slowest part. (Seen in the code as it's made; what's not known
    // to leave them as they are, doesn't)
    struct Held { u8 g = NONE; bool wide = true; static constexpr u8 NONE = 32; } held[3];  // (wide: maybe with something past its 32 bits)
    u32 unsure = 0;  // up to there it may be skipped
    static int temp(u32 r) { return r == T0 ? 0 : r == T1 ? 1 : r == T2 ? 2 : -1; }
    void forget() { for (Held &h : held) h = {}; }
    void track(u32 w) {
        if (X64 && !(w >> 18)) return;
        const u32 d = w & 31, n = w >> 5 & 31, group = w >> 25 & 15, imm = w >> 10 & 0xFFF, place = (u32)(at - start);
        const auto lost = [&](u32 r, bool wide) { if (const int t = temp(r); t >= 0) held[t].g = Held::NONE, held[t].wide = wide; };
        static_assert(OFF(gpr) == 0);
        if ((w & 0xFF800000) == 0xB9000000 && n == CTX && imm < 32) {  // a register to or from Cpu
            const int t = temp(d);
            if (w >> 22 & 1) lost(d, false);
            else for (Held &h : held) if (h.g == imm) h.g = Held::NONE;
            if (t >= 0 && !held[t].wide) held[t].g = (u8)imm;
        } else if ((group & 5) == 4) {
            const bool by_number = (w >> 24 & 0x3B) == 0x39, load = w >> 22 & 3;
            if (!by_number && ((w >> 24 & 0x3B) != 0x38 || (w >> 10 & 3) != (w >> 20 & 2))) forget();  // (pairs, and what moves its base)
            else if (n == CTX && !load && !(by_number && imm << (w >> 30) >= 128)) forget();
            else if (load && !(w >> 26 & 1)) lost(d, w >> 30 == 3 || (w >> 22 & 3) == 2);
        } else if ((group & 14) == 10) {
            const u32 kind = w >> 24;
            if (kind == 0x54 || (kind & 0x7C) == 0x34) {  // one that may go on
                const s32 far = (kind & 0x7E) == 0x36 ? (s32)(w << 13) >> 18 : (s32)(w << 8) >> 13;
                if (far > 0) unsure = std::max(unsure, place + far);
            } else if ((w & 0xFFFFF01F) != 0xD503301F) forget();
        } else lost(d, (group & 7) == 7 || w >> 31 || (w & 0x1F000000) == 0x10000000);  // (adr has no bit for it)
        if (place < unsure) forget();
    }

    // ---- constants, registers
    void mov32(u32 r, u32 v) {
        const u32 l = v & 0xFFFF, h = v >> 16;
        if (!h) e(movz(r, l));
        else if (!l) e(movz(r, h, 1));
        else if (h == 0xFFFF) e(movn(r, ~l & 0xFFFF));
        else if (l == 0xFFFF) e(movn(r, ~h & 0xFFFF, 1));
        else if (bitmask(v) != ~0u) e(logic_imm(ORR, r, ZR, v));
        else e(movz(r, l)), e(movk(r, h, 1));
    }
    u32 rd(u32 g, u32 t) {  // the register that has a guest's one: its own or t
        const int h = host_gpr(g);
        if (h >= 0) return h;
        const int its = temp(t);
        if (its >= 0) for (int k_ = 0; k_ < 3; k_++) if (held[(its + k_) % 3].g == g) {
            constexpr u32 r[3] = {T0, T1, T2};
            if (k_) e(mov(t, r[(its + k_) % 3])), held[its] = {(u8)g, false};
            return t;
        }
        e(ls(true, 2, t, CTX, OFF(gpr) + 4 * g));
        return t;
    }
    u32 wr(u32 g, u32 t) const { const int h = host_gpr(g); return h >= 0 ? h : t; }
    void done(u32 g, u32 h) {  // a guest's register was written: put it away, forget what depended on it
        if (host_gpr(g) < 0) e(ls(false, 2, h, CTX, OFF(gpr) + 4 * g));
        for (auto &b : bases) if (b.g == g) b.g = ~0u;
        known &= ~(1u << g);
    }
    u32 frd(u32 f, u32 t) {
        const int h = host_fpr(f);
        if (h >= 0) return h;
        fmem(true, f, t, form[f]);
        return t;
    }
    // A guest's floating point register as its host's one has it now, or its place in Cpu if it has none: two doubles (what every place jumped to
    // expects), one float that is both halves, or two floats. Float arithmetic on floats needs no conversions.
    enum : u8 { D2, S1, P2 };
    u8 form[32] = {};
    void fmem(bool load, u32 f, u32 h, u8 fm) { e(ls(load, fm == D2 ? Q : fm == S1 ? F | 2 : F | 3, h, CTX, OFF(fpr) + 16 * f)); }  // one with no host's
    // The consoles' systems turn on the mode where arithmetic gives 0 for what's too small for a normal float, and translated code runs in the
    // host's own (FZ), which also takes such numbers for 0, even when all it does is to convert them. What's only loaded, moved and stored
    // must stay as it is (copies of any data are made with these registers): `loaded` has the registers that may hold such a float, and as a
    // double it's one too small as well, its fraction at the same place. Arithmetic never gives any.
    // Only where that can matter: `moved` and `may` say so.
    u32 loaded = 0;
    // What's known where a block that's jumped to starts, when all the ways to it are: the registers that are floats there, and that MSR_FP is on.
    // Loops keep both from one time round to the next. Who comes from the table of places (the ways that aren't known, a program that was left at the
    // block's start) has nothing of that and comes in by a door of its own, which looks at MSR_FP and makes them floats.
    struct State {
        u32 one = 0, two = 0;  // (one float that is both halves, two)
        bool fp = false;
        enum : u8 { NOT_YET, SEEN, ANY } how = NOT_YET;  // (ANY: nothing's known)
    };
    std::vector<State> first;
    std::vector<u32> first_of;  // by instruction, for a HARD block's: which of them
    struct Door { u32 block, at; };
    bool apart() const { return HARDWARE && (pieces || part); }  // (not all of a program: others may come to any block of it, with anything in the registers)
    std::vector<Door> doors;
    State entry(u32 n) const {  // (only what's needed there)
        State s = first[first_of[n]];
        if (s.how != State::SEEN || (HARDWARE && !s.fp)) return {};
        s.one &= in_fp[n], s.two &= in_fp[n];
        return s;
    }
    u32 maybe_loaded(u32 n) const { return (u32)may[n] | (u32)(may[n] >> 32); }
    // From the state here to another: registers to make doubles (of one float, of two), to make two floats of one, or of doubles; and those that may
    // be too small for normal floats
    struct Change {
        u32 up1 = 0, up2 = 0, dup = 0, down = 0, as_is = 0;
        explicit operator bool() const { return up1 | up2 | dup | down; }
    };
    Change change(const State &s, u32 live, u32 moved_, u32 loaded_there) const {
        Change c;
        for (u32 f = 0; f < 32; f++) if (const u32 b = 1u << f; live & b) {
            if (!((s.one | s.two) & b)) (form[f] == S1 ? c.up1 : c.up2) |= form[f] == D2 ? 0 : b;
            else if (form[f] == D2) c.down |= b;
            else if (s.two & b && form[f] == S1) c.dup |= b;
        }
        c.as_is = (loaded & moved_ & ~c.down) | (loaded_there & c.down);
        return c;
    }
    Change change_to(u32 n) const { return change(entry(n), in_fp[n], in_moved[n], maybe_loaded(n)); }  // (a block of this range)
    void make(const Change &c) {
        for (u32 f = 0; f < 32; f++) if (const u32 b = 1u << f; (c.up1 | c.up2 | c.dup | c.down) & b) {
            const bool own = host_fpr(f) >= 0, up = (c.up1 | c.up2) & b;
            const u32 h = own ? host_fpr(f) : V2;
            if (!own) fmem(true, f, h, (c.up1 | c.dup) & b ? S1 : up ? P2 : D2);
            if (up) raise(h, c.up1 & b ? S1 : P2, c.as_is & b);
            else if (c.dup & b) e(rr(DUP_2S, h, h));
            else if (c.as_is & b) narrow(h, h);
            else e(rr(FCVTN, h, h));
            if (!own) fmem(false, f, h, up ? D2 : P2);
        }
    }
    void arrive(u32 n) {  // at a block's end, the next one being HARD
        make(change_to(n));
        const State s = entry(n);
        for (u32 f = 0; f < 32; f++) form[f] = s.one >> f & 1 ? S1 : s.two >> f & 1 ? P2 : D2;
    }
    bool kept(u32 f, u32 which) const { return loaded & which & 1u << f; }
    u32 moved_here() const { return moved[idx(pc)] | in_moved[idx(pc)]; }
    bool may_be_loaded(u32 f, bool pair) const { return may[idx(pc)] >> (pair ? 32 + f : f) & 1; }
    bool sg(u32 f) const { return form[f] != D2; }
    void raise(u32 h, u32 fm, bool as_is) {  // (uses V1)
        if (fm == S1) e(rr(DUP_2S, h, h));
        if (fm != D2) widen(h, h, as_is);
    }
    void widen(u32 d, u32 s, bool as_is) {
        if (as_is) e(rr(SHL_9, V1, s)), e(rr(USHLL_20, V1, V1));
        e(rr(FCVTL, d, s));
        if (as_is) e(rrr(VORR, d, d, V1));
    }
    void narrow(u32 d, u32 s) {  // as they are, too
        e(rr(VFCMEQ0, V1, s)), e(rrr(VAND, V1, V1, s)), e(rr(SHRN_29, V1, V1)), e(rr(FCVTN, d, s)), e(rrr(VORR, d, d, V1));
    }
    void canon1(u32 f) {
        if (!form[f]) return;
        const bool own = host_fpr(f) >= 0;
        const u32 h = own ? host_fpr(f) : V2, fm = form[f];
        if (!own) frd(f, h);
        form[f] = D2;
        raise(h, fm, kept(f, moved_here()));
        if (!own) return fmem(false, f, h, D2);
        for (Lazy &l : lazy) if (l.kind == Lazy::FLOAT && l.sgl && (l.a == h || l.b == h)) {  // (its comparison is of doubles from now on)
            l.sgl = false;
            for (u32 g = 0; g < 32; g++) if (form[g] && ((u32)host_fpr(g) == l.a || (u32)host_fpr(g) == l.b)) canon1(g);
        }
    }
    void canon(u32 which) { for (u32 f = 0; f < 32; f++) if (which >> f & 1) canon1(f); }
    // (as_is: to move or store it, not for arithmetic)
    u32 fdbl(u32 f, u32 t, bool as_is = false) {  // a register whose first half is the double
        const u32 h = frd(f, t);
        if (!form[f]) return h;
        if (as_is && loaded >> f & 1) widen(t, h, true);
        else e(rr(FCVT_DS, t, h));
        return t;
    }
    u32 fdbl2(u32 f, u32 t, bool as_is = false) {  // both halves as doubles
        const u32 h = frd(f, t);
        if (!form[f]) return h;
        if (form[f] == S1) e(rr(DUP_2S, t, h));
        widen(t, form[f] == S1 ? t : h, as_is && loaded >> f & 1);
        return t;
    }
    u32 fpair(u32 f, u32 t, bool as_is = false) {  // both halves as floats
        const u32 h = frd(f, t);
        if (!form[f]) return as_is && may_be_loaded(f, true) ? narrow(t, h) : e(rr(FCVTN, t, h)), t;
        if (form[f] == S1) { e(rr(DUP_2S, h, h)); if (host_fpr(f) >= 0) form[f] = P2; }
        return h;
    }
    void fset(u32 f, u32 h, u8 fm, bool as_loaded = false) {  // written whole, in h (what fout gave)
        form[f] = fm, loaded = (loaded & ~(1u << f)) | (u32)as_loaded << f;
        if (host_fpr(f) < 0) fmem(false, f, h, fm);
    }
    u32 fwr(u32 f, u32 t) const { const int h = host_fpr(f); return h >= 0 ? h : t; }
    void fdone(u32 f, u32 h) { if (host_fpr(f) < 0) fmem(false, f, h, D2); }  // (as doubles)

    // ---- code out of the way: slow paths, put after a block that never falls through
    struct Cold { u32 from; u32 kind, a, b, c, back; u32 v, f, fifo; bool faults = false; Change change = {}; u8 fm = 0; };  // (faults: `from` is the access itself)
    std::vector<Cold> cold;
    std::vector<Code::Site> sites;
    std::map<u32, u32> rare_back;
    u32 last_flush = 0;
    enum : u32 { C_LEAVE, C_IDLE, C_READ, C_WRITE, C_RARE, C_PSQ, C_FP, C_EDGE, C_LOST, C_CALL };
    static constexpr u32 AGAIN = 8;  // C_PSQ's a
    static constexpr u32 SWAP = 64;  // C_READ's and C_WRITE's a: a byte-reversed access, or a pair, whose first word goes low
    static constexpr u32 TURNED = 32;  // C_WRITE's c: the value is in T1, already in memory's order
    void to_cold(u32 w, u32 kind, u32 a = 0, u32 b = 0, u32 c = 0) {
        cold.push_back({here(), kind, a, b, c, here() + 1, 0, 0, fifo});
        e(w);
        forget();  // (it comes back there)
    }
    void away(u32 at, u32 kind, u32 a, u32 b, u32 c = 0) {  // to the slow path, if this address (in a register) isn't memory's
        to_cold(tb(TBNZ, at, HW_BIT), kind, a, b, c);
        if (k.paged) to_cold(tb(TBNZ, at, PAGED_BIT), kind, a, b, c);
    }
    void may_fault(u32 w, u32 kind, u32 a, u32 b, u32 c = 0) { to_cold(w, kind, a, b, c), cold.back().faults = true; }
    void patch(u32 from, u32 to) {
        if (full) return;
        u32 &w = start[from];
        const s32 d = (s32)(to - from);
        if ((w & 0x7C000000) == 0x14000000) w = (w & 0xFC000000) | (d & 0x03FFFFFF);
        else if ((w & 0x7E000000) == 0x36000000) w = (w & 0xFFF8001F) | (d & 0x3FFF) << 5, full |= d < -8192 || d > 8191;
        else w = (w & 0xFF00001F) | (d & 0x7FFFF) << 5;
    }
#ifdef __x86_64__
    void b_stub(u32 op, u32 stub) { e(op | (((s32)(stub / 4) - (s32)x64::ORIGIN - (s32)(at - start)) & 0x03FFFFFF)); }
    // The words made code, from `at0` on. `where`: each one's place from the code's beginning; `sites`: theirs too, from now on
    std::vector<u32> where;
    u32 end_at = 0;
    bool lower(u32 at0, u32 most, u32 origin = x64::ORIGIN) {
        x64::Lower l{k.rw, k.rw + at0, k.rw + most, start, (u32)(at - start), origin, stub_at};
        l.site = sites.data(), l.sites = sites.size();
        if (!l.run()) return false;
        for (size_t j = 0; j < sites.size(); j++) sites[j] = {l.access[j], l.where[sites[j].away]};
        where = std::move(l.where), end_at = (u32)(l.p - k.rw);
        return true;
    }
    static u32 *words(u32 n) {  // (each thread's own room for them)
        static thread_local std::vector<u32> room;
        if (room.size() < n * 8 + 65536) room.resize(n * 8 + 65536);
        return room.data();
    }
    void begin(u32) { start = at = words(n), end = start + n * 8 + 65536; }
    bool finish(u32 at0, u32 most) { return lower(at0, most); }
    u32 place(u32, u32 word) const { return where[word]; }
#else
    void b_stub(u32 op, u32 stub) { e(op | (((s32)(stub / 4) - (s32)(at - (u32 *)k.rw)) & 0x03FFFFFF)); }
    u32 end_at = 0;
    void begin(u32 at0) { start = at = (u32 *)(k.rw + at0), end = (u32 *)(k.rw + k.cap); }
    bool finish(u32 at0, u32) {
        for (Code::Site &s : sites) s = {s.at + at0 / 4, s.away + at0 / 4};
        return end_at = (u32)((u8 *)at - k.rw), true;
    }
    u32 place(u32 at0, u32 word) const { return at0 + 4 * word; }
#endif
    void flush_cold(bool falls) {
        if (cold.empty()) return;
        const u32 over = here();
        if (falls) e(B_);
        for (const Cold &c : cold) {
            if (c.faults) sites.push_back({c.from, here()});
            else patch(c.from, here());
            switch (c.kind) {
                case C_LEAVE: make(c.change), mov32(T0, c.a), b_stub(B_, stubs.leave); continue;
                case C_FP: e(movz(T1, 1)), e(ls(false, 2, T1, CTX, OFF(trap))), mov32(T0, c.a), b_stub(B_, stubs.leave); continue;
                case C_IDLE: make(c.change), e(movn(CYC, 0)), mov32(T0, c.a), b_stub(B_, stubs.leave); continue;
                case C_EDGE:  // a: where a branch goes
                    make(c.change), fixes.push_back({here(), c.a}), e(B_);
                    continue;
                case C_LOST: b_stub(B_, stubs.lost); continue;
                case C_CALL: mov32(T0, c.a), mov32(T1, c.b), b_stub(B_, stubs.rare_leave); continue;
                case C_READ:  // a: the size, b: its address (eas), c: where the value goes
                    if (c.fifo) e(strx(c.fifo, CTX, OFF(wgp)));
                    ea_again(c.b);
                    b_stub(BL, stubs.read[c.a & 3]);
                    if (c.a & SWAP) e((c.a & 3) == 3 ? 0x93C00000 | T0 << 16 | 32 << 10 | T0 << 5 | T0 : rr((c.a & 3) == 2 ? REV : REV16, T0, T0));
                    if (c.a & F) e(rr((c.a & 3) == 3 ? FMOV_DX : FMOV_SW, c.c, T0));
                    else e(mov(c.c, T0));
                    if (c.fifo) e(ldrx(c.fifo, CTX, OFF(wgp)));
                    break;
                case C_WRITE:
                    if (c.fifo) e(strx(c.fifo, CTX, OFF(wgp)));
                    if (c.a & F) e(rr((c.a & 3) == 3 ? FMOV_XD : FMOV_WS, T1, c.c));
                    if (c.a & F || c.c == TURNED) {
                        if (c.a & 3) e(rr((c.a & 3) == 3 ? REVX : (c.a & 3) == 2 ? REV : REV16, T1, T1));
                    } else if (c.a & SWAP) e(rr((c.a & 3) == 2 ? REV : REV16, T1, c.c));
                    else if (c.c != T1) e(mov(T1, c.c));
                    ea_again(c.b);
                    b_stub(BL, stubs.write[c.a & 3]);
                    if (c.fifo) e(ldrx(c.fifo, CTX, OFF(wgp)));
                    break;
                case C_PSQ: {  // a: 1 one value, 2 a load; b: its address; c: the instruction's; v: the floats to store; f: the guest's register if it has
                               // floats now (one more than it), and fm how (a pair of them, if it has a host's one). The GQR is in T1, or it's to be read AGAIN: a's next three bits
                    ea_again(c.b);
                    const auto gqr_again = [&] { if (c.a & AGAIN) e(ls(true, 2, T1, CTX, OFF(gqr) + (c.a >> 4 & 7) * 4)); };
                    if (!HARDWARE) {
                        gqr_again();
                        if (!(c.a & 2) && c.v != V0) e(vmov(V0, c.v));
                        b_stub(BL, c.a & 2 ? stubs.psq_l[c.a & 1] : stubs.psq_st[c.a & 1]);
                        if (c.a & 2) e(vmov(c.v, V0));
                        break;
                    }
                    if (k.paged) e(tb(TBNZ, T0, HW_BIT) | 2 << 5);
                    e(tb(TBZ, T0, k.paged ? PAGED_BIT : HW_BIT));
                    const u32 h = here() - 1;
                    // (vertices, most often: what's for the graphics FIFO goes there, and the rest is for who does the whole instruction)
                    u32 sent = 0;
                    if (!(c.a & 2)) {
                        gqr_again();
                        if (c.v != V0) e(vmov(V0, c.v));
                        b_stub(BL, stubs.psq_out[c.a & 1]), sent = here(), e(CBZ | T1);
                    }
                    const u32 f = c.f - 1, its = !c.f ? 0 : host_fpr(f) >= 0 ? host_fpr(f) : V2;
                    const bool own = its != V2;
                    if (c.f && !(c.a & 2)) {
                        if (!own) fmem(true, f, its, c.fm);
                        if (!own && c.fm == S1) e(rr(DUP_2S, its, its));
                        widen(its, its, true);
                        if (!own) fmem(false, f, its, D2);
                    }
                    mov32(T0, c.c), mov32(T1, word(c.c)), b_stub(BL, stubs.rare);
                    if (c.f) {
                        if (!own) fmem(true, f, its, D2);
                        narrow(its, its);
                        if (!own) fmem(false, f, its, P2);
                    }
                    const u32 g = here();
                    e(B_), patch(g, rare_back[c.c]), patch(h, here());
                    gqr_again();
                    if (!(c.a & 2) && c.v != V0) e(vmov(V0, c.v));
                    b_stub(BL, c.a & 2 ? stubs.psq_l[c.a & 1] : stubs.psq_st[c.a & 1]);
                    if (c.a & 2) e(vmov(c.v, V0));
                    else patch(sent, here());
                    break;
                }
                case C_RARE: mov32(T0, c.a), mov32(T1, c.b), b_stub(BL, stubs.rare); break;
            }
            const u32 h = here();
            e(B_), patch(h, c.back);
        }
        cold.clear();
        if (falls) patch(over, here());
        last_flush = here();
    }
    // the effective address again, for a slow path: eas holds how it was made
    struct Ea { u32 a, b; s32 off; bool idx; };  // (a: a guest register or ~0 for none)
    std::vector<Ea> eas;
    void ea_again(u32 n) {
        const Ea &x = eas[n];
        const u32 a = x.a == ~0u ? ZR : rd(x.a, T0);
        if (x.idx) return e(dp(ADD, T0, a, rd(x.b, T2)));
        if (x.a == ~0u) return mov32(T0, x.off);
        add_const(T0, a, x.off);
    }
    void add_const(u32 d, u32 n, s32 v) {
        if (!v) { if (d != n) e(mov(d, n)); return; }
        const u32 m = v < 0 ? 0u - (u32)v : v;  // (0x80000000 has no opposite: programs add it to make an address of a physical one)
        const u32 op = v < 0 ? SUB : ADD;
        if (add_imm_ok(m)) return e(add_imm(op, d, n, m));
        if (m < 1u << 24) return e(add_imm(op, d, n, m & 0xFFF000)), e(add_imm(op, d, d, m & 0xFFF));
        const u32 t = d == T0 || n == T0 ? T2 : T0;
        mov32(t, v), e(dp(ADD, d, n, t));
    }

    // ---- the block's state
    struct Base { u32 g = ~0u; } bases[2];
    u32 next_base = 0;
    u32 fifo = 0, block_end = 0;  // x14 or x15 while it has Cpu::wgp, from the first to the last of some writes in a row
    u32 known = 0, value[32];  // registers whose value is known: lis and what follows it
    struct Lazy {  // a comparison not written to Cpu yet
        enum : u8 { NONE, SIGNED, UNSIGNED, FLOAT } kind = NONE;
        u32 a = 0, b = 0;  // host registers; b as a constant with imm
        bool imm = false, sgl = false;  // sgl: of floats
        u8 eq = 0;         // "equal" is "less or equal" (1) or "greater or equal" (2) from now on: what a cror after it is for
        bool last = false; // not "equal" but the fourth bit is that
    } lazy[8];
    u32 pc = 0;
    bool fp_seen = false;  // MSR_FP was looked at already

    // ---- comparisons
    void compare(const Lazy &l) {
        if (l.kind == Lazy::FLOAT) return e(FCMP | (l.sgl ? 0 : D) | l.b << 16 | l.a << 5);
        if (!l.imm) return e(dp(SUBS, ZR, l.a, l.b));
        const u32 m = l.b;
        if (add_imm_ok(m)) e(add_imm(SUBS, ZR, l.a, m));
        else if (add_imm_ok(-m)) e(add_imm(ADDS, ZR, l.a, -m));
        else mov32(T2, m), e(dp(SUBS, ZR, l.a, T2));
    }
    void settle(u32 f) {  // the comparison's four bits to Cpu
        Lazy l = lazy[f];
        lazy[f].kind = Lazy::NONE;
        if (l.kind == Lazy::NONE) return;
        compare(l);
        const bool u = l.kind == Lazy::UNSIGNED;
        const u32 also = l.last ? 1 : 2, equal = l.last ? 3 : 2, greater = 4 | (l.eq & 2 ? also : 0), less = 8 | (l.eq & 1 ? also : 0);
        if (l.kind == Lazy::FLOAT) {
            e(movz(T0, !l.last)), e(movz(T1, equal)), e(csel(T0, T1, T0, EQ)), e(movz(T1, greater)), e(csel(T0, T1, T0, GT)), e(movz(T1, less)), e(csel(T0, T1, T0, MI));
        } else {
            e(movz(T0, equal)), e(movz(T1, greater)), e(csel(T0, T1, T0, u ? HI : GT)), e(movz(T1, less)), e(csel(T0, T1, T0, u ? LO : LT));
            if (!l.last) e(ls(true, 2, T1, CTX, OFF(so))), e(dp(ORR, T0, T0, T1));
        }
        e(ls(false, 0, T0, CTX, OFF(cr) + f));
    }
    void settle_all(u32 which) { for (u32 f = 0; f < 8; f++) if (which >> f & 1) settle(f); else lazy[f].kind = Lazy::NONE; }
    // before a host register is written: comparisons that still need its old value and are needed later
    void writes(u32 h, bool fp = false) {
        for (u32 f = 0; f < 8; f++) {
            Lazy &l = lazy[f];
            if (l.kind == Lazy::NONE || (l.kind == Lazy::FLOAT) != fp || !(l.a == h || (!l.imm && l.b == h))) continue;
            const Effects x = effects(I{word(pc)});
            if (((live_cr[idx(pc)] & ~x.cr_write) | x.cr_read) >> f & 1) settle(f);
            else l.kind = Lazy::NONE;
        }
    }
    // where a guest register's new value goes. Called before the operands are read: what it has to put away first uses the temporaries
    u32 out(u32 g, u32 t) {
        const u32 h = wr(g, t);
        if (h != t) writes(h);
        return h;
    }
    u32 fout(u32 f, u32 t) {
        const u32 h = fwr(f, t);
        if (h != t) writes(h, true);
        return h;
    }
    bool used_by_lazy(u32 h) const { for (const Lazy &l : lazy) if (l.kind == Lazy::FLOAT && (l.a == h || l.b == h)) return true; return false; }
    void set_lazy(u32 f, Lazy l) {
        // temporaries don't live long enough: such a comparison is written at once
        lazy[f] = l;
        auto tmp = [&](u32 r) { return l.kind == Lazy::FLOAT ? r >= V0 : r == T0 || r == T1 || r == T2; };
        if (!(live_cr[idx(pc)] >> f & 1)) lazy[f].kind = Lazy::NONE;
        else if (tmp(l.a) || (!l.imm && tmp(l.b))) settle(f);
    }
    void record(u32 h) { set_lazy(0, {Lazy::SIGNED, h, 0, true}); }

    // the host condition for a CR bit being 1 (after compare()), or ~0
    static u32 cond_of(const Lazy &l, u32 bit) {
        static const u8 s[3] = {LT, GT, EQ}, u[3] = {LO, HI, EQ}, f[4] = {MI, GT, EQ, VS};
        if (l.eq && bit == (l.last ? 3u : 2u)) return l.kind == Lazy::SIGNED ? (l.eq == 1 ? LE : GE) : l.eq == 1 ? LS : l.kind == Lazy::FLOAT ? GE : HS;  // (of floats, neither with what isn't a number)
        if (l.kind == Lazy::FLOAT) return f[bit];
        return bit == 3 ? ~0u : l.kind == Lazy::SIGNED ? s[bit] : u[bit];
    }
    u32 test_bit(u32 bi) {  // the host condition for the CR bit, its flags set
        const u32 f = bi >> 2, bit = bi & 3;
        if (lazy[f].kind != Lazy::NONE) {
            const u32 c = cond_of(lazy[f], bit);
            if (c != ~0u) return compare(lazy[f]), c;
            settle(f);
        }
        e(ls(true, 0, T0, CTX, OFF(cr) + f)), e(logic_imm(ANDS, ZR, T0, 8 >> bit));
        return NE;
    }

    // ---- jumps
    void check_and_count(u32 insts) {
        if (insts) e(add_imm(SUB, CYC, CYC, insts));
    }
    void jump_reg(u32 how) {  // to the guest address in T0; how: BR, BLR or RET
        e(ubfx(T1, T0, 12, 18));
        e(0xF8607800 | T1 << 16 | PAGES << 5 | T1);  // ldr x17, [x27, x17, lsl #3]
        e(ubfx(T2, T0, 2, 10));
        e(0xB8607800 | T2 << 16 | T1 << 5 | T2);     // ldr w30, [x17, x30, lsl #2]
        e(X | dp(ADD, T2, CODE, T2));
        e((X64 ? (u32)BR : how) | T2 << 5);  // (a PC's returns are by its stack, which ours aren't)
    }
    void jump(u32 to, bool link) {  // to a guest address known now
        if (inside(to)) {
            fixes.push_back({here(), to});
            return e(link ? BL : B_);
        }
        mov32(T0, to), jump_reg(link ? BLR : BR);
    }

    bool idle_loop(u32 from, u32 last) const {  // a block that jumps to itself and only waits for memory to change
        if (last - from > 10 * 4) return false;
        u32 read = 0, wrote = 0;
        for (u32 p = from; p < last; p += 4) {
            const I i{word(p)};
            auto r = [&](u32 g) { if (!(wrote >> g & 1)) read |= 1u << g; };
            switch (i.op()) {
                case 32: case 34: case 40: case 42: if (i.a()) r(i.a()); wrote |= 1u << i.d(); break;
                case 33: case 35: case 41: case 43: r(i.a()), wrote |= 1u << i.a() | 1u << i.d(); break;
                case 10: case 11: r(i.a()); break;
                case 14: case 15: if (i.a()) r(i.a()); wrote |= 1u << i.d(); break;
                case 24: case 28: r(i.d()), wrote |= 1u << i.a(); break;
                case 21: r(i.d()), wrote |= 1u << i.a(); break;
                case 31:
                    if (i.x() == 0 || i.x() == 32) { r(i.a()), r(i.b()); break; }
                    if (i.x() == 28 || i.x() == 444) { r(i.d()), r(i.b()), wrote |= 1u << i.a(); break; }
                    if (i.x() == 598 || i.x() == 854 || i.x() == 470) break;
                    return false;
                default: return false;
            }
        }
        return !(read & wrote);
    }
    // The same in several blocks, with ways out, and what it calls if that's as simple: "do now = count(); while (now - old < 1)". Each time round
    // starts as the one before, as nothing that's written in it (the stack's words included) is read before that.
    bool still_loop(u32 to, u32 last) const {
        if (to >= last || last - to > 24 * 4) return false;
        u32 read = 0, wrote = 0, back = 0, left = 48;
        u64 words_read = 0, words_wrote = 0;  // of the stack
        for (u32 p = to; p < last || back; p += 4) {
            if (!left--) return false;
            const I i{word(p)};
            const auto r = [&](u32 g) { if (!(wrote >> g & 1)) read |= 1u << g; };
            const auto w = [&](u32 g) { wrote |= 1u << g; };
            switch (i.op()) {
                case 32: case 34: case 36: case 40: case 42:
                    if (i.a() == 1) {
                        const u32 at = i.w & 0xFFFF;
                        if (at > 255 || (i.op() == 36 && at & 3)) return false;
                        const u64 bit = 1ull << (at >> 2);
                        if (i.op() == 36) { words_wrote |= bit; r(i.d()); break; }
                        if (!(words_wrote & bit)) words_read |= bit;
                    } else if (i.op() == 36) return false;
                    if (i.a()) r(i.a());
                    w(i.d());
                    break;
                case 33: case 35: case 41: case 43: if (i.a() == 1) return false; r(i.a()), w(i.a()), w(i.d()); break;
                case 10: case 11: r(i.a()); break;
                case 14: case 15: if (i.a()) r(i.a()); w(i.d()); break;
                case 21: case 24: case 28: r(i.d()), w(i.a()); break;
                case 16:  // out of it
                    if (back || i.w & 3 || (i.d() & 20) != 4 || (target_of(i, p) >= to && target_of(i, p) <= last)) return false;
                    break;
                case 18:
                    if (back || (i.w & 3) != 1) return false;
                    back = p + 4, p = target_of(i, p) - 4;
                    break;
                case 19:
                    if (!back || i.w != 0x4E800020) return false;
                    p = back - 4, back = 0;
                    break;
                case 31:
                    switch (i.x()) {
                        case 0: case 32: r(i.a()), r(i.b()); break;
                        case 40: case 266: r(i.a()), r(i.b()), w(i.d()); break;
                        case 23: if (i.a()) r(i.a()); r(i.b()), w(i.d()); break;
                        case 28: case 316: case 444: r(i.d()), r(i.b()), w(i.a()); break;
                        case 922: case 954: r(i.d()), w(i.a()); break;
                        case 598: case 854: case 470: break;
                        default: return false;
                    }
                    break;
                default: return false;
            }
        }
        return !(read & wrote) && !(words_read & words_wrote);
    }
    // Or with something to do meanwhile: "old = here; do call(); while (here == old)". Programs call what passes the time (one stirs its
    // random numbers), as often as fits until an interrupt writes there; once between two events is enough, and the time is ours. Only when
    // what's compared came from the same place just before the loop: a loop that works until it's done doesn't look like this.
    bool busy_wait(u32 to, u32 from, u32 last) const {
        if (to + 4 != from || last - from > 8 * 4 || to - lo < 6 * 4 || (word(to) & 0xFC000003) != 0x48000001) return false;
        const auto kept = [](u32 g) { return g == 1 || g == 2 || g >= 13; };  // (calls leave them as they were)
        const auto loads = [](u32 op) { return op == 32 || op == 34 || op == 40 || op == 42; };
        const I now{word(from)}, test{word(last - 4)};
        const bool alike = test.op() == 31 && (test.x() == 0 || test.x() == 32);
        if (!loads(now.op()) || !kept(now.a()) || !alike) return false;
        for (u32 p = from + 4; p < last - 4; p += 4) {  // its value on its way to the comparison, maybe by the stack
            const I i{word(p)};
            const bool stack = (loads(i.op()) || i.op() == 36 || i.op() == 38 || i.op() == 44) && i.a() == 1;
            if (!stack && !(i.op() == 31 && (i.x() == 954 || i.x() == 922 || i.x() == 444))) return false;
        }
        const u32 old = kept(test.b()) ? test.b() : test.a();
        if (!kept(old)) return false;
        for (u32 p = to - 4, n = 0; n < 6; n++, p -= 4) {  // `old` was read from there
            const I i{word(p)};
            if (loads(i.op()) && ((i.w ^ now.w) & 0xFC1FFFFF) == 0) return true;
            if (i.op() == 18 || i.op() == 16 || i.op() == 19) return false;
        }
        return false;
    }

    // ---- memory
    // Loads (into h, or V0's bits) or stores what's `kind` big at a guest address: [a + off], or [a + b]. Values are turned round by the caller.
    void access(bool load, u32 kind, u32 h, Ea x) {
        const size_t c0 = cold.size();
        access_code(load, kind, h, x);
        for (size_t k = c0; k < cold.size(); k++) cold[k].back = here();  // (hardware's path did it: not once more to memory)
    }
    void access_code(bool load, u32 kind, u32 h, Ea x) {
        const bool safe = x.a == 1 || x.a == 13 || x.a == 2;  // the stack and the small data areas are never hardware
        if (x.a != ~0u && !x.idx && known >> x.a & 1) x = {~0u, 0, (s32)(value[x.a] + x.off), false};
        eas.push_back(x);
        const u32 n = (u32)eas.size() - 1;
        if (x.a == ~0u && !x.idx) {
            if (HARDWARE && !load && (x.off & PHYS) == 0x0C008000) {
                if (fifo_more()) fifo_open();
                return fifo_put(kind, h);
            }
            if (HARDWARE && ((u32)x.off >> HW_BIT & 1 || (k.paged && ((u32)x.off & PHYS) >= PAGED))) return to_cold(B_, load ? C_READ : C_WRITE, kind, n, h);
            mov32(T0, x.off & PHYS);
            return e(ls_idx(load, kind, h, MEM, T0));
        }
        if (x.idx) {
            const u32 a = rd(x.a, T0), b = rd(x.b, T2);
            e(dp(ADD, T0, a, b));
            if (k.faults) return may_fault(ls_idx(load, kind, h, MEM, T0), load ? C_READ : C_WRITE, kind, n, h);
            away(T0, load ? C_READ : C_WRITE, kind, n, h);
            e(logic_imm(AND, T0, T0, PHYS));
            return e(ls_idx(load, kind, h, MEM, T0));
        }
        if (HARDWARE && !load && !safe && x.off == -0x8000) {  // the graphics FIFO, most likely: 0xCC010000 came from another block. Seen to be
            if (fifo_more()) fifo_open();
            e(movz(T2, 0xCC01, 1)), e(dp(EOR, T2, rd(x.a, T0), T2));
            to_cold(CBNZ | T2, C_WRITE, kind, n, h);
            return fifo_put(kind, h);
        }
        const auto reach = [&](u32 w) { if (k.faults && !safe) may_fault(w, load ? C_READ : C_WRITE, kind, n, h); else e(w); };
        if (k.faults && !x.off && bases[0].g != x.a && bases[1].g != x.a) return reach(ls_idx(load, kind, h, MEM, rd(x.a, T0)));
#ifdef __x86_64__
        if (k.faults) {  // (it takes a register, the memory and how far, all at once)
            const u32 a = rd(x.a, T0);
            return e(x64::FURTHER | (u16)x.off), reach(ls_idx(load, kind, h, MEM, a));
        }
#endif
        const u32 slot = base_of(x.a);
        if (!safe && !k.faults) {
            away(rd(x.a, T0), load ? C_READ : C_WRITE, kind, n, h);
        }
        if (ls_off_ok(kind, x.off)) return reach(ls(load, kind, h, slot, x.off));
        // (the start of its 4 KB, and the rest in the access: the small data is all as far as this from its register)
        const s32 page = x.off & ~0xFFF, rest = x.off & 0xFFF;
        e(add_imm(X | (page < 0 ? SUB : ADD), T0, slot, page < 0 ? -page : page));
        if (ls_off_ok(kind, rest)) return reach(ls(load, kind, h, T0, rest));
        e(add_imm(X | ADD, T0, T0, rest)), reach(ls(load, kind, h, T0, 0));
    }
    u32 base_of(u32 g) {  // x14 or x15, with the host address a guest register points at
        for (u32 k = 0; k < 2; k++) if (bases[k].g == g) return 14 + k;
        const u32 slot = fifo ? 15 - fifo : next_base, a = rd(g, T0);
        next_base = slot ^ 1;
        bases[slot].g = g;
        if (k.faults) e(X | dp(ADD, 14 + slot, MEM, a));  // (a guest's register is never more than 32 bits in its host's one)
        else e(logic_imm(AND, 14 + slot, a, PHYS)), e(X | dp(ADD, 14 + slot, MEM, 14 + slot));
        return 14 + slot;
    }

    // The graphics FIFO is written to in rows (a vertex, a command): where the next byte goes is read once for each and put back at its end,
    // and by the slow paths between, which may need it in Cpu. Whether this block writes there again, by the same address and offset, with
    // nothing before it that isn't seen to be harmless:
    bool fifo_more() const {
        const auto stores = [](u32 op) { return op == 36 || op == 38 || op == 44 || op == 52 || op == 54; };
        const I now{word(pc)};
        if (!stores(now.op())) return false;
        for (u32 p = pc + 4; p < block_end && p <= pc + 24 * 4; p += 4) {
            const I i{word(p)};
            const u32 op = i.op();
            if (stores(op) && ((i.w ^ now.w) & 0x1FFFFF) == 0) return true;
            if (is_branch(i) || effects(i).kind != PLAIN || op == 46 || op == 47 || (op >= 56 && op <= 61 && op != 59) || (op == 4 && (i.x() & 31) - 6 < 2)) return false;
            if (op == 4 || op == 59 || op == 63) continue;
            if (op == 31 && i.x() == 467 && (i.a() | i.b() << 5) == SPR_DMAL) return false;  // (the DMA's: it uses x14 and x15)
            const bool store = (op >= 36 && op <= 39) || op == 44 || op == 45 || op >= 48;
            if ((!store && i.d() == now.a()) || (i.a() == now.a() && ((op >= 20 && op < 32) || (op >= 32 && op & 1)))) return false;
        }
        return false;
    }
    void fifo_open() {
        if (fifo) return;
        bases[next_base].g = ~0u, fifo = 14 + next_base, next_base ^= 1;
        e(ldrx(fifo, CTX, OFF(wgp)));
    }
    void fifo_close() { if (fifo) e(strx(fifo, CTX, OFF(wgp))), fifo = 0; }
    void fifo_put(u32 kind, u32 h) {
        const u32 r = fifo ? fifo : T0;
        if (!fifo) e(ldrx(T0, CTX, OFF(wgp)));
        e(ls_base(false, kind) | (1u << (kind & 3)) << 12 | 1 << 10 | r << 5 | h);  // str, [r], #size
        if (!fifo) e(strx(T0, CTX, OFF(wgp)));
        else if (!fifo_more()) fifo_close();
    }

    // ---- one instruction
    void inst(u32 w);
    void system_call();
    void back_from();
    void inst31(I i);
    void inst_fp(I i);
    void compare_fp(I i);
    void class_fp(I i);
    void inst_ps(I i);
    void load_int(u32 g, Ea x, u32 size, bool sign, bool swap, bool upd);
    void store_int(u32 g, Ea x, u32 size, bool swap, bool upd);
    void load_fp(u32 f, Ea x, bool dbl, bool upd);
    void store_fp(u32 f, Ea x, u32 how, bool upd);
    void quantized(u32 f, Ea x, u32 gq, bool one, bool load, bool upd);
    u32 gqr_is[8] = {};  // what each one was last given, going up, if that was a constant; if not, Code::usual
    u32 gqr_sure = 0;    // which of them were a constant, in this function
    static constexpr u32 NOT_SEEN = ~0u;
    u32 constant_in(u32 g, u32 p) const {  // what a register is given just before p
        u32 on = 0, plus = 0;
        for (u32 k_ = 0; k_ < 12 && p > lo; k_++) {
            const I i{word(p -= 4)};
            const u32 op = i.op();
            if ((op == 24 || op == 25) && i.a() == g && i.d() == g && !plus) on |= op == 25 ? i.uimm() << 16 : i.uimm();
            else if (op == 14 && i.a() == g && i.d() == g && !on) plus += i.simm();
            else if ((op == 14 || op == 15) && i.d() == g && !i.a()) return ((op == 15 ? i.uimm() << 16 : (u32)i.simm()) + plus) | on;
            else if (is_branch(i) || (i.a() == g && ((op >= 20 && op < 30) || op == 31))) return NOT_SEEN;
            else if (i.d() == g && op != 10 && op != 11 && !(op >= 36 && op < 40) && op != 44 && !(op == 31 && i.x() == 467)) return NOT_SEEN;
        }
        return NOT_SEEN;
    }
    static u32 gqr_written(I i) { const u32 n = i.a() | i.b() << 5; return i.op() == 31 && i.x() == 467 && n > SPR_GQR0 && n < SPR_GQR0 + 8 ? n - SPR_GQR0 : 0; }
    void usual_gqrs() { gqr_sure = 0; for (u32 j = 0; j < 8; j++) gqr_is[j] = k.usual[j].is; }
    // Whether p gives a GQR what the program worked out, and not what an interrupted one had: that's all of them, one after another, with each one's load
    // before it or with all the loads before. (Nearly every program has both lists)
    bool gqr_varies(u32 p) const {
        for (const s32 step : {4, 8}) {
            const auto also = [&](s32 by) { return inside(p + step * by) && gqr_written(I{word(p + step * by)}) == gqr_written(I{word(p)}) + by; };
            if ((also(-1) && also(-2)) || (also(1) && also(2)) || (also(-1) && also(1))) return false;
        }
        return true;
    }
    // What a GQR is given nearest to here, in what's likely the same file: 0, nothing. (A film's decoder is 24 KB, and sets its own at the beginning)
    struct Given { u32 at, gqr, is; };
    std::vector<Given> all_given;
    u32 near(u32 gqr, u32 most) const {
        u32 best = most, is = 0;
        for (const Given &g : all_given) if (const u32 far = g.at < pc ? pc - g.at : g.at - pc; g.gqr == gqr && far < best) best = far, is = g.is;
        return is;
    }
    // How many bytes each number of the pair loaded or stored here has, 0 if it can't be told: how far the one before or after is, by the same base and GQR
    u32 number_size() const {
        const I now{word(pc)};
        const u32 a = now.a(), by = 0x10007000;  // (a load or a store, by which GQR)
        if (now.op() < 56 || !a) return 0;
        const auto off = [](I i) { return (s32)(i.w << 20) >> 20; };
        for (const bool after : {true, false}) {
            s32 base = after && now.op() & 1 ? 0 : -off(now);  // against the address here
            for (u32 n = 1; n <= 16; n++) {
                const u32 p = after ? pc + 4 * n : pc - 4 * n;
                if (!inside(p) || flags[idx(p)] & SKIP) break;
                const I i{word(p)};
                const u32 op = i.op();
                if (is_branch(i)) break;
                if (op == 56 || op == 57 || op == 60 || op == 61) {
                    if (i.a() != a) continue;
                    const s32 at = !after && op & 1 ? base : base + off(i);
                    if (!((i.w ^ now.w) & by)) {
                        const s32 far = after ? at : -at, size = (after ? now.w : i.w) >> 15 & 1 ? far : far / 2;
                        if (size == 1 || size == 2 || size == 4) return size;
                        break;
                    }
                    if (op & 1) base += after ? off(i) : -off(i);
                } else if (op == 14 && i.d() == a && i.a() == a) base += after ? i.simm() : -i.simm();
                else if (op != 4 && op != 59 && op != 63 && (i.d() == a || i.a() == a)) break;
            }
        }
        return 0;
    }
    void update(const Ea &x) {
        const u32 d = out(x.a, T0);
        if (x.idx) { const u32 a = rd(x.a, T0), b = rd(x.b, T2); e(dp(ADD, d, a, b)); }
        else add_const(d, rd(x.a, T0), x.off);
        done(x.a, d);
    }
    void rare(u32 w) {
        fifo_close();
        const Effects x = effects(I{w});
        u32 fr, fw;
        fp_effects(I{w}, fr, fw);
        canon(fr | fw);
        settle_all((live_cr[idx(pc)] & ~x.cr_write) | x.cr_read);
        if (bool f = true; void *const to = direct_of(w, f)) {
            const u64 v = (u64)to;
            e(X | movz(T1, v & 0xFFFF)), e(X | movk(T1, v >> 16 & 0xFFFF, 1)), e(X | movk(T1, v >> 32 & 0xFFFF, 2)), b_stub(BL, stubs.direct[f]);
        } else mov32(T0, pc), mov32(T1, w), b_stub(BL, stubs.rare);
        for (auto &b : bases) b.g = ~0u;  // (it may have written any register, and x14 and x15 weren't kept)
        known = 0;
    }
    // a loop that copies (OP_COPY), at its beginning
    void copies(u32 from) {
        if (!inside(from + 12)) return;
        const I l{word(from)}, s{word(from + 4)}, n{word(from + 8)};
        const u32 lg = l.op() == 35 ? 0 : l.op() == 41 ? 1 : 2, size = 1u << lg, x = l.d(), a = l.a(), b = s.a(), c = n.a();
        if ((l.op() != 35 && l.op() != 41 && l.op() != 33) || s.op() != l.op() + 4 || s.d() != x || (l.w ^ s.w) & 0xFFFF) return;
        if ((u32)l.simm() != size && (u32)l.simm() != 0 - size) return;
        if (!a || !b || a == b || x == a || x == b) return;
        const bool by_ctr = (n.w & ~(1u << 21)) == 0x4200FFF8;  // (bdnz; or addic. and bne)
        if (!by_ctr && (n.op() != 13 || n.d() != c || n.simm() != -1 || c == x || c == a || c == b || (word(from + 12) & ~(1u << 21)) != 0x4082FFF4)) return;
        settle_all(live_cr[idx(from)]);
        e(add_imm(SUBS, ZR, by_ctr ? CTR : rd(c, T0), COPY_LEAST));
        const u32 few = here();
        e(BCOND | LS), mov32(T0, from);
        mov32(T1, OP_COPY << 26 | (by_ctr ? 0 : c) << 21 | a << 16 | b << 11 | COPY_MARK | by_ctr << 3 | lg << 1 | (l.simm() < 0)), b_stub(BL, stubs.rare);
        patch(few, here());
        for (auto &y : bases) y.g = ~0u;
        known = 0;
    }
    void ca_from_flags(u32 busy) {  // (busy: the result's register, a temporary at times)
        if (!live_ca[idx(pc)]) return;
        const u32 t = busy == T0 ? T1 : T0;
        e(cset(t, HS)), e(ls(false, 2, t, CTX, OFF(ca)));
    }
    void ca_to_flags() { e(ls(true, 2, T2, CTX, OFF(ca))), e(add_imm(SUBS, ZR, T2, 1)); }
    void branch(u32 w, u32 block);
    bool goes_on(u32 to) const { return inside(to) && flags[idx(to)] & CONT; }  // the state here is the next block's
    void edge(u32 w, u32 to, const Change &c) {  // a branch to a block of this range, the registers made what it wants only on that way
        if (!c) return fixes.push_back({here(), to}), e(w);
        to_cold(w, C_EDGE, to), cold.back().change = c;
    }
    void analyse(const std::vector<u32> &entries);
    enum : u8 { NOTHING, FLOATS, BRANCH, STOP, MSR };  // what the floating point analysis needs of each instruction (STOP: what follows isn't reached from it)
    std::vector<u8> what;
    void first_states(const std::vector<u32> &unknown);
    void block(u32 from, u32 to);
    bool run(const std::vector<u32> &entries);
};

// Slow paths of the last access come back here, past the turning round
#define BACK_HERE(c0) for (size_t k_ = c0; k_ < cold.size(); k_++) cold[k_].back = here()

void Tr::load_int(u32 g, Ea x, u32 size, bool sign, bool swap, bool upd) {
    if (upd && x.idx && x.b == g) return rare(word(pc));  // (the new address needs the register just loaded)
    const u32 h = out(g, T1);
    const size_t c0 = cold.size();
    access(true, size, h, x);
    if (size && !swap) e(rr(size == 2 ? REV : REV16, h, h));
    for (size_t k_ = c0; swap && k_ < cold.size(); k_++) cold[k_].a |= SWAP;
    BACK_HERE(c0);
    if (sign) e(sxth(h, h));
    done(g, h);  // (first: the update may use the temporaries)
    if (upd && x.a != g) update(x);
}

void Tr::store_int(u32 g, Ea x, u32 size, bool swap, bool upd) {
    u32 s = rd(g, T1);
    if (size && !swap) {
        e(rr(size == 2 ? REV : REV16, T1, s));
        const size_t c0 = cold.size();
        access(false, size, T1, x);
        for (size_t k = c0; k < cold.size(); k++) cold[k].c = s == T1 ? TURNED : s;
    } else {
        const size_t c0 = cold.size();
        access(false, size, s, x);
        for (size_t k = c0; swap && k < cold.size(); k++) cold[k].a |= SWAP;
    }
    if (upd) update(x);
}

void Tr::load_fp(u32 f, Ea x, bool dbl, bool upd) {
    if (dbl) canon1(f);  // (its other half stays)
    const u32 h = fout(f, V2), v = dbl ? V0 : h;
    const size_t c0 = cold.size();
    access(true, dbl ? F | 3 : F | 2, v, x);
    e(rr(dbl ? REV64_8B : REV32_8B, v, v));
    BACK_HERE(c0);
    if (dbl) {
        if (h == V2) frd(f, V2);
        e(ins_d(h, 0, V0, 0));
        fdone(f, h);
    } else fset(f, h, S1, true);
    if (upd) update(x);
}

void Tr::store_fp(u32 f, Ea x, u32 how, bool upd) {  // how: 0 stfs, 1 stfd, 2 stfiwx
    u32 s;
    if (how) s = fdbl(f, V2, true);
    else if (sg(f)) s = frd(f, V2);
    else if (may_be_loaded(f, false)) narrow(V0, frd(f, V2)), s = V0;
    else e(rr(FCVT_SD, V0, frd(f, V2))), s = V0;
    e(rr(how == 1 ? REV64_8B : REV32_8B, V0, s));
    access(false, how == 1 ? F | 3 : F | 2, V0, x);
    if (upd) update(x);
}

void Tr::quantized(u32 f, Ea x, u32 gq, bool one, bool load, bool upd) {
    if (upd && host_gpr(x.a) >= 0) writes(host_gpr(x.a));  // (now: hardware's path does it all at once, and comes back after)
    const u32 h = load ? fout(f, V2) : fpair(f, V0, true);
    if (x.a != ~0u && !x.idx && !(known >> x.a & 1) && !(X64 && k.faults)) base_of(x.a);  // (before the paths part: both must have it)
    const size_t c0 = cold.size();
    u32 kind = load ? gqr_is[gq] >> 16 : gqr_is[gq] & 0xFFFF;
    // Its scale isn't always the same (one for each model, say): only what kind of numbers they are is looked at, and the scale goes by a table
    bool scaled = false;
    if (gq && !(gqr_sure >> gq & 1) && (k.varies >> gq & 1 || !gqr_is[gq])) {
        const u32 size = number_size(), is = kind & 7, here = near(gq, size == 4 ? 32 << 10 : 12 << 10) >> (load ? 16 : 0) & 0xFFFF;
        if (here & 4 && (!size || size == 4 || size == 1 + (here & 1))) kind = here;  // (4: or they're smaller, and rows are written at once)
        else kind = size == 4 ? 0 : is >= 4 && (!size || size == 1 + (is & 1)) ? is : size ? k.kind_of(gq, load, size) : 0;
        scaled = kind && kind != here;
    }
    // (a point that goes to the left isn't in those instructions: by a number that's part of one, if it goes 1 to 3 places, or by the table)
    const u32 back = kind & 4 && !(kind & 0xC0F8) && kind >> 13 & 1 ? 64 - (kind >> 8) : 0;
    if (back > 3 || (X64 && back)) scaled = true, kind &= 7;
    const bool left = back && !scaled;
    const u32 scale = left ? 0 : kind >> 8;
    const bool in_place = (gq || !k.floats0) && kind & 4 && (left || !(kind & 0xE0F8)), big = kind & 1, sign = kind & 2;
    const auto apart = [&](Cold &c, u32 more) {
        c.kind = C_PSQ, c.a = one | load << 1 | more, c.c = pc, c.v = h, c.f = load || form[f] ? f + 1 : 0, c.fm = form[f];
    };
    if (gq || !k.floats0) {
        eas.push_back(x);
        e(::a64::ls(true, in_place ? 1 : 2, T1, CTX, OFF(gqr) + 4 * gq + (in_place && load ? 2 : 0)));
        if (in_place && kind >> 12) e(add_imm(SUB, T1, T1, kind & 0xF000));
        if (in_place) e(add_imm(SUB, T1, T1, kind & 0xFFF));
        if (scaled) e(logic_imm(AND, T0, T1, 0xC0FFC0FF));
        to_cold(in_place ? CBNZ | (scaled ? T0 : T1) : tb(TBNZ, T1, load ? 18 : 2), C_PSQ, 0, (u32)eas.size() - 1);
        apart(cold.back(), in_place ? AGAIN | gq << 4 : 0);
    }
    if (in_place) {  // (as the stubs do; the point's place goes with the instruction that makes a float of a number, or a number of a float)
        const auto at = [&](u32 with, u32 without, u32 d, u32 s) { e(scale ? with | (64 - scale) << 16 | s << 5 | d : rr(without, d, s)); };
        const size_t c1 = cold.size();
        if (scaled) e(X | dp(ADD, T0, CODE, T1, LSR, 6)), e(::a64::ls(true, F | 2, V1, T0, stubs.scales[load]));
        if (left && !load) e(imm_2s(V1, 0x70 - (back << 4)));
        if (!load) {
            if (scaled || left) e(rrr(SFMUL_E, V1, h, V1)), e(rr(FCVTZS_2S, V1, V1));
            else at(0x0F00FC00, FCVTZS_2S, V1, h);
            e(rr(big && !sign ? SQXTUN_4H : SQXTN_4H, V1, V1));
            e(rr(big ? REV16_8B : sign ? SQXTN_8B : SQXTUN_8B, V1, V1));
        }
        access_code(load, F | (big + !one), load ? V0 : V1, x);
        for (size_t k_ = c1; k_ < cold.size(); k_++) apart(cold[k_], AGAIN | gq << 4);
        if (load) {
            e(big ? rr(REV16_8B, V0, V0) : rr(sign ? SSHLL_8H : USHLL_8H, V0, V0)), e(rr(sign ? SSHLL_4S : USHLL_4S, V0, V0));
            at(sign ? 0x0F00E400 : 0x2F00E400, sign ? SCVTF_2S : UCVTF_2S, h, V0);
            if (left) e(imm_2s(V1, (back - 1) << 4));
            if (scaled || left) e(rrr(SFMUL_E, h, h, V1));
        }
    } else {
        if (!load) e(rr(REV32_8B, V0, h));
        access(load, F | (one ? 2 : 3), V0, x);
        if (load && !one) for (size_t k_ = c0; k_ < cold.size(); k_++) if (cold[k_].kind == C_READ) cold[k_].a |= SWAP;
        if (load) e(rr(REV32_8B, h, V0));
    }
    BACK_HERE(c0);  // (the slow paths leave it in h, too)
    for (size_t k_ = c0; load && k_ < cold.size(); k_++) (cold[k_].kind == C_PSQ ? cold[k_].v : cold[k_].c) = h;
    if (load) {
        if (one) e(0x1E2E1000 | V1), e(ins_s(h, 1, V1, 0));  // (the other half is 1.0)
        fset(f, h, P2, true);
    }
    if (upd) update(x);
    rare_back[pc] = here();  // (what does the whole instruction comes back after it)
}

void Tr::inst_fp(I i) {
    const bool s = i.op() == 59;
    const u32 x5 = i.x() & 31;
    auto put = [&](u32 v) {  // the result, a double in v, to the instruction's register: its other half stays
        const u32 h = fout(i.d(), V2);
        if (h == V2) frd(i.d(), V2);
        e(ins_d(h, 0, v, 0));
        fdone(i.d(), h);
    };
    if (!s && x5 != 18 && x5 != 20 && x5 != 21 && x5 != 23 && x5 < 25) {
        switch (i.x()) {
            case 0: case 32: return compare_fp(i);
            case 12: {
                const bool f = sg(i.b()) && !(loaded >> i.b() & 1);
                if (f && i.b() == i.d()) { form[i.d()] = S1; return; }
                const u32 h = fout(i.d(), V2);
                if (f) e(rr(FMOV, h, frd(i.b(), 30)));
                else if (sg(i.b())) e(rr(FCVT_DS, V0, frd(i.b(), 30))), e(rr(FCVT_SD, h, V0));
                else e(rr(FCVT_SD, h, frd(i.b(), 30)));
                return fset(i.d(), h, S1);
            }
            case 14: case 15: {
                canon1(i.d());
                const bool f = sg(i.b());
                u32 b = frd(i.b(), 30), dd = f ? 0 : D;
                if (i.x() == 14) {  // (nearly always the nearest; but some set another way for just this one)
                    e(rr(FMOV | dd, V0, b)), e(ls(true, 2, T1, CTX, OFF(fpscr))), e(logic_imm(ANDS, T1, T1, 3)), e(BCOND | 7 << 5 | EQ);
                    e(rr(FRINTM | dd, V0, b)), e(rr(FRINTP | dd, V1, b)), e(add_imm(SUBS, ZR, T1, 2)), e(fcsel(V0, V0, V1, HI) & ~(f ? D : 0));
                    e(rr(FRINTZ | dd, V1, b)), e(fcsel(V0, V1, V0, LO) & ~(f ? D : 0));
                    b = V0;
                }
                e(FCMP | dd | b << 16 | b << 5);
                e(rr((i.x() == 14 ? FCVTNS : FCVTZS) | dd, T0, b));
                e(movz(T1, 0x8000, 1)), e(csel(T0, T1, T0, VS));
                e(X | 0x72800000 | 3 << 21 | 0xFFF8 << 5 | T0);  // movk x16, #0xFFF8, lsl #48
                e(rr(FMOV_DX, V0, T0));
                return put(V0);
            }
            case 72: case 40: case 264: case 136: {
                if (i.x() == 72 && i.b() == i.d()) return;
                const bool f = sg(i.b()) && sg(i.d());  // (the other half stays, whatever it is)
                if (!f) canon1(i.d());
                const u32 b = f ? frd(i.b(), 30) : fdbl(i.b(), 30, true), dd = f ? 0 : D;
                u32 v = V0;
                if (i.x() == 72) v = b;
                else if (i.x() == 40) e(rr(FNEG | dd, V0, b));
                else e(rr(FABS | dd, V0, b));
                if (i.x() == 136) e(rr(FNEG | dd, V0, V0));
                if (!f) return put(v);
                const u32 h = fout(i.d(), V2);
                if (h == V2) frd(i.d(), h);
                if (form[i.d()] == S1) e(rr(DUP_2S, h, h));
                e(ins_s(h, 0, v, 0));
                return fset(i.d(), h, P2, (loaded >> i.d() | loaded >> i.b()) & 1);
            }
        }
        return;
    }
    const bool ua = x5 != 24 && x5 != 26, ub = x5 != 25, uc = x5 == 23 || x5 == 25 || x5 >= 28;
    const bool f = s && (!ua || sg(i.a())) && (!ub || sg(i.b())) && (!uc || sg(i.c()));  // floats all: one operation, rounded once, is what the consoles do
    if (!s) canon1(i.d());
    const u32 h = s ? fout(i.d(), V2) : 0, r = f ? h : V0, dd = f ? 0 : D;
    auto src = [&](bool used, u32 g, u32 t) { return !used ? 0 : f ? frd(g, t) : fdbl(g, t, x5 == 23); };
    const u32 a = src(ua, i.a(), 29), b = src(ub, i.b(), 30), c = src(uc, i.c(), 31), fused = f ? D : 0;  // (their words have D in)
    switch (x5) {
        case 18: e(rrr(FDIV | dd, r, a, b)); break;
        case 20: e(rrr(FSUB | dd, r, a, b)); break;
        case 21: e(rrr(FADD | dd, r, a, b)); break;
        case 23: e(rr(FCMPZ | D, 0, a)), e(fcsel(V0, c, b, GE)); break;
        case 24: e(rr(FMOV | dd, V0, b)), b_stub(BL, stubs.one_over[f]), e(rr(FMOV, h, V0)); break;
        case 25: e(rrr(FMUL | dd, r, a, c)); break;
        case 26: e(rr(FMOV | D, V0, b)), b_stub(BL, stubs.root); break;
        case 28: e(fmadd(FNMSUB ^ fused, r, a, c, b)); break;
        case 29: e(fmadd(FMADD ^ fused, r, a, c, b)); break;
        case 30: e(fmadd(FNMSUB ^ fused, r, a, c, b)), e(rr(FNEG | dd, r, r)); break;
        case 31: e(fmadd(FMADD ^ fused, r, a, c, b)), e(rr(FNEG | dd, r, r)); break;
    }
    if (!s) return put(V0);
    if (!f && x5 != 24) e(rr(FCVT_SD, h, V0));
    fset(i.d(), h, S1);
}

void Tr::compare_fp(I i) {  // of the first halves
    const u32 a = i.a(), b = i.b();
    if (!sg(a) || !sg(b)) canon1(a), canon1(b);
    Lazy l{Lazy::FLOAT, frd(a, 29), frd(b, 30), false};
    l.sgl = sg(a);
    set_lazy(i.d() >> 2, l);
}

void Tr::class_fp(I i) {  // the class of a result (word()), to a field of CR
    const u32 f = i.d() >> 2, b = frd(i.b(), 30), dd = sg(i.b()) ? 0 : D;
    lazy[f].kind = Lazy::NONE;
    if (!(live_cr[idx(pc)] >> f & 1)) return;
    e(rr(dd ? FMOV_XD : FMOV_WS, T2, b));
    if (i.a() == 3) {  // what isn't a number, and -0: the only one that's its own negative with the sign on
        e((dd ? X : 0) | dp(SUBS, ZR, ZR, T2)), e(cset(T0, VS));
        e(FCMP | dd | b << 16 | b << 5), e(cset(T1, VS)), e(dp(ORR, T0, T0, T1));
    } else {
        e(dd ? bfm(0xD3400000, T2, T2, 52, 62) : ubfx(T2, T2, 23, 8)), e(add_imm(SUBS, ZR, T2, dd ? 2047 : 255)), e(cset(T2, EQ));
        e(rr(FCMPZ | dd, 0, b));
        e(movz(T0, 1)), e(movz(T1, 2)), e(csel(T0, T1, T0, EQ)), e(movz(T1, 4)), e(csel(T0, T1, T0, GT)), e(movz(T1, 8)), e(csel(T0, T1, T0, MI)), e(dp(ORR, T0, T0, T2));
    }
    e(ls(false, 0, T0, CTX, OFF(cr) + f));
}

void Tr::inst_ps(I i) {
    const u32 x5 = i.x() & 31;
    if (x5 == 6 || x5 == 7) {
        const Ea x = i.a() ? Ea{i.a(), i.b(), 0, true} : Ea{i.b(), 0, 0, false};
        return quantized(i.d(), x, i.w >> 7 & 7, i.w >> 10 & 1, x5 == 6, i.w >> 6 & 1);
    }
    if (i.x() == 1014) {  // dcbz_l
        inst31(I{31u << 26 | (i.w & 0x03FFFFFF)});
        return;
    }
    if (x5 == 0) {
        if (!(i.x() & 64)) return compare_fp(i);
        const u32 a = fdbl2(i.a(), 29), b = fdbl2(i.b(), 30);
        e(ins_d(29, 0, a, 1)), e(ins_d(30, 0, b, 1));
        return set_lazy(i.d() >> 2, {Lazy::FLOAT, 29, 30, false});
    }
    const u32 d = i.d();
    if (x5 == 8 || x5 == 16 || x5 == 23) {  // what moves values as they are: doubles stay doubles
        const bool f = sg(i.b()) && (x5 == 8 || sg(i.a())) && (x5 != 23 || sg(i.c()));
        const u32 h = fout(d, V2);
        auto src = [&](u32 g, u32 t) { return f ? fpair(g, t) : fdbl2(g, t, true); };
        const bool as_loaded = f && (loaded >> i.b() | (x5 == 8 ? 0 : loaded >> (x5 == 23 ? i.c() : i.a()))) & 1;
        const u32 b = src(i.b(), 30);
        if (x5 == 8) switch (i.x()) {
            case 72: if (h != b) e(vmov(h, b)); break;
            case 40: e(rr(f ? SFNEG : VFNEG, h, b)); break;
            case 264: e(rr(f ? SFABS : VFABS, h, b)); break;
            case 136: e(rr(f ? SFABS : VFABS, h, b)), e(rr(f ? SFNEG : VFNEG, h, h)); break;
        } else {
            const u32 a = src(i.a(), 29), m = i.x() >> 5 & 3;  // (528 00, 560 01, 592 10, 624 11)
            if (x5 == 23) {
                const u32 c = src(i.c(), 31);
                e(rr(f ? SFCMGE0 : VFCMGE0, V0, a)), e(rrr(f ? SBSL : VBSL, V0, c, b)), e(vmov(h, V0));
            } else if (!f) e(ins_d(V0, 0, a, m >> 1)), e(ins_d(V0, 1, b, m & 1)), e(vmov(h, V0));
            else if (m == 1) e(vmov(V0, a)), e(ins_s(V0, 1, b, 1)), e(vmov(h, V0));
            else e(rrr(m == 0 ? ZIP1_2S : m == 3 ? ZIP2_2S : EXT_4, h, a, b));
        }
        return fset(d, h, f ? P2 : D2, as_loaded);
    }
    if (x5 == 26) {
        const u32 h = fout(d, V2), b = fdbl2(i.b(), 30);
        e(ins_d(V0, 0, b, 1)), b_stub(BL, stubs.root), e(vmov(V2, V0)), e(rr(FMOV | D, V0, b)), b_stub(BL, stubs.root), e(ins_d(V0, 1, V2, 0)), e(rr(FCVTN, h, V0));
        return fset(d, h, P2);
    }
    u32 h = fout(d, V2);
    // (one that's added, from Cpu or made floats, straight to where the result goes)
    const bool added = (x5 == 14 || x5 == 15 || x5 == 29 || x5 == 31) && h != V2 && d != i.a() && d != i.b() && d != i.c();
    const u32 a = x5 == 24 ? 0 : fpair(i.a(), 29), b = x5 == 12 || x5 == 13 || x5 == 25 ? 0 : fpair(i.b(), added ? h : 30);
    const u32 c = x5 == 18 || x5 == 20 || x5 == 21 || x5 == 24 ? 0 : fpair(i.c(), 31, x5 == 10 || x5 == 11);
    const bool as_loaded = (x5 == 10 || x5 == 11) && (!sg(i.c()) || loaded >> i.c() & 1);  // (one half is its)
    auto mla = [&](u32 op, bool neg) {  // a c + b, or - b
        // (the one added, in a temporary or not needed again: made here, as what's a float is, and not something a caller may have left)
        if (!neg && (h == a || h == c) && b != h && b != a && b != c && (b >= V0 || (sg(i.b()) && !(live_fp[idx(pc)] >> i.b() & 1) && !used_by_lazy(b))))
            return e(rrr(op, b, a, c)), e(vmov(h, b));
        if (!neg && h == V2 && b == 30) return e(rrr(op, b, a, c)), void(h = b);
        const u32 r = h == a || h == c ? V0 : h;
        if (neg) e(rr(SFNEG, r, b));
        else if (r != b) e(vmov(r, b));
        e(rrr(op, r, a, c));
        if (r != h) e(vmov(h, r));
    };
    switch (x5) {
        case 10: e(ins_s(V1, 0, b, 1)), e(rrr(FADD, V0, a, V1)), e(ins_s(V0, 1, c, 1)), e(vmov(h, V0)); break;
        case 11: e(ins_s(V1, 0, b, 1)), e(rrr(FADD, V1, a, V1)), e(vmov(V0, c)), e(ins_s(V0, 1, V1, 0)), e(vmov(h, V0)); break;
        case 12: e(rrr(SFMUL_E, h, a, c)); break;
        case 13: e(rrr(SFMUL_E | SELEM1, h, a, c)); break;
        case 14: mla(SFMLA_E, false); break;
        case 15: mla(SFMLA_E | SELEM1, false); break;
        case 18: e(rrr(SFDIV, h, a, b)); break;
        case 20: e(rrr(SFSUB, h, a, b)); break;
        case 21: e(rrr(SFADD, h, a, b)); break;
        case 24: e(ins_s(V0, 0, b, 1)), b_stub(BL, stubs.one_over[1]), e(vmov(V1, V0)), e(rr(FMOV, V0, b)), b_stub(BL, stubs.one_over[1]), e(ins_s(V0, 1, V1, 0)), e(vmov(h, V0)); break;
        case 25: e(rrr(SFMUL, h, a, c)); break;
        case 28: case 30: mla(SFMLA, true); break;
        case 29: case 31: mla(SFMLA, false); break;
    }
    if (x5 >= 30) e(rr(SFNEG, h, h));
    fset(d, h, P2, as_loaded);
}

void Tr::inst31(I i) {
    const u32 x = i.x();
    const Ea ea = i.a() ? Ea{i.a(), i.b(), 0, true} : Ea{i.b(), 0, 0, false};
    auto d3 = [&](u32 op) {  // D = A op B
        const u32 d = out(i.d(), T0), a = rd(i.a(), T0), b = rd(i.b(), T1);
        e(dp(op, d, a, b));
        return d;
    };
    auto end = [&](u32 g, u32 h) {
        done(g, h);
        if (i.rc()) record(h);
    };
    auto logic = [&](u32 op, bool inv) {  // A = S op B
        const u32 d = out(i.a(), T0), s = rd(i.d(), T0), b = i.d() == i.b() ? s : rd(i.b(), T1);
        e(dp(op, d, s, b));
        if (inv) e(dp(ORN, d, ZR, d));
        end(i.a(), d);
    };
    auto un = [&](u32 op) {
        const u32 d = out(i.a(), T0);
        e(rr(op, d, rd(i.d(), T0)));
        end(i.a(), d);
    };
    switch (x) {
        case 266: return end(i.d(), d3(ADD));
        case 10: { const u32 d = d3(ADDS); ca_from_flags(d); return end(i.d(), d); }
        case 40: case 8: {  // B - A
            const u32 d = out(i.d(), T0), a = rd(i.a(), T0), b = rd(i.b(), T1);
            e(dp(x == 8 ? SUBS : SUB, d, b, a));
            if (x == 8) ca_from_flags(d);
            return end(i.d(), d);
        }
        case 138: case 136: {
            const u32 d = out(i.d(), T0), a = rd(i.a(), T0), b = rd(i.b(), T1);
            ca_to_flags();
            e(x == 138 ? rrr(ADCS, d, a, b) : rrr(SBCS, d, b, a));
            ca_from_flags(d);
            return end(i.d(), d);
        }
        case 202: case 234: case 200: case 232: {
            const u32 d = out(i.d(), T0), a = rd(i.a(), T0);
            if (x == 232) e(movn(T1, 0));
            ca_to_flags();
            e(x == 202 ? rrr(ADCS, d, a, ZR) : x == 234 ? rrr(SBCS, d, a, ZR) : x == 200 ? rrr(SBCS, d, ZR, a) : rrr(SBCS, d, T1, a));
            ca_from_flags(d);
            return end(i.d(), d);
        }
        case 104: { const u32 d = out(i.d(), T0); e(dp(SUB, d, ZR, rd(i.a(), T0))); return end(i.d(), d); }
        case 235: { const u32 d = out(i.d(), T0), a = rd(i.a(), T0), b = rd(i.b(), T1); e(madd(d, a, b, ZR)); return end(i.d(), d); }
        case 75: case 11: {
            const u32 d = out(i.d(), T0), a = rd(i.a(), T0), b = rd(i.b(), T1);
            e(mull(x == 75, T0, a, b)), e(lsrx(d, T0, 32));
            return end(i.d(), d);
        }
        case 491: case 459: {
            const u32 d = out(i.d(), T0), a = rd(i.a(), T0), b = rd(i.b(), T1);
            e(rrr(x == 491 ? 0x1AC00C00 : 0x1AC00800, d, a, b));
            return end(i.d(), d);
        }
        case 0: case 32: {
            const u32 a = rd(i.a(), T0), b = rd(i.b(), T1);
            return set_lazy(i.d() >> 2, {x ? Lazy::UNSIGNED : Lazy::SIGNED, a, b, false});
        }
        case 28: return logic(AND, false);
        case 60: return logic(BIC, false);
        case 444:
            if (i.d() == i.b()) { const u32 d = out(i.a(), T0); e(mov(d, rd(i.d(), T0))); return end(i.a(), d); }
            return logic(ORR, false);
        case 412: return logic(ORN, false);
        case 316: return logic(EOR, false);
        case 284: return logic(EOR, true);
        case 476: return logic(AND, true);
        case 124: return logic(ORR, true);
        case 954: return un(sxtb(0, 0));
        case 922: return un(sxth(0, 0));
        case 26: return un(CLZ);
        case 24: case 536: {
            const u32 d = out(i.a(), T0), s = rd(i.d(), T0), b = rd(i.b(), T1);
            e(X | rrr(x == 24 ? LSLV : LSRV, T0, s, b)), e(mov(d, T0));
            return end(i.a(), d);
        }
        case 792: {
            if (live_ca[idx(pc)]) return rare(i.w);
            const u32 d = out(i.a(), T0), s = rd(i.d(), T0), b = rd(i.b(), T1);
            e(sxtw(T0, s)), e(X | rrr(ASRV, T0, T0, b)), e(mov(d, T0));
            return end(i.a(), d);
        }
        case 824: {
            const u32 d = out(i.a(), T0), s = rd(i.d(), T0), n = i.b();
            if (live_ca[idx(pc)]) {
                if (!n) e(ls(false, 2, ZR, CTX, OFF(ca)));
                else {
                    e(dp(AND, T1, s, s, ASR, 31)), e(logic_imm(ANDS, ZR, T1, (1u << n) - 1)), e(cset(T1, NE));
                    e(ls(false, 2, T1, CTX, OFF(ca)));
                }
            }
            e(n ? shift_imm(ASR, d, s, n) : mov(d, s));
            return end(i.a(), d);
        }
        case 23: return load_int(i.d(), ea, 2, false, false, false);
        case 55: return load_int(i.d(), ea, 2, false, false, true);
        case 87: return load_int(i.d(), ea, 0, false, false, false);
        case 119: return load_int(i.d(), ea, 0, false, false, true);
        case 279: return load_int(i.d(), ea, 1, false, false, false);
        case 311: return load_int(i.d(), ea, 1, false, false, true);
        case 343: return load_int(i.d(), ea, 1, true, false, false);
        case 375: return load_int(i.d(), ea, 1, true, false, true);
        case 534: return load_int(i.d(), ea, 2, false, true, false);
        case 790: return load_int(i.d(), ea, 1, false, true, false);
        case 151: return store_int(i.d(), ea, 2, false, false);
        case 183: return store_int(i.d(), ea, 2, false, true);
        case 215: return store_int(i.d(), ea, 0, false, false);
        case 247: return store_int(i.d(), ea, 0, false, true);
        case 407: return store_int(i.d(), ea, 1, false, false);
        case 439: return store_int(i.d(), ea, 1, false, true);
        case 662: return store_int(i.d(), ea, 2, true, false);
        case 918: return store_int(i.d(), ea, 1, true, false);
        case 535: case 567: return load_fp(i.d(), ea, false, x == 567);
        case 599: case 631: return load_fp(i.d(), ea, true, x == 631);
        case 663: case 695: return store_fp(i.d(), ea, 0, x == 695);
        case 727: case 759: return store_fp(i.d(), ea, 1, x == 759);
        case 983: return store_fp(i.d(), ea, 2, false);
        case 1014: {
            const u32 b = rd(i.b(), T2);
            if (i.a()) e(dp(ADD, T0, rd(i.a(), T0), b)), e(logic_imm(AND, T0, T0, PHYS & ~31u));
            else e(logic_imm(AND, T0, b, PHYS & ~31u));
            e(X | dp(ADD, T0, MEM, T0));
            e(pair8(false, false, ZR, ZR, T0, 0)), e(pair8(false, false, ZR, ZR, T0, 16));
            return;
        }
        case 19: {  // the whole CR, from its eight bytes
            settle_all(0xFF);
            const u32 d = out(i.d(), T0);
            static_assert(!(OFF(cr) & 7));
            e(ldrx(T0, CTX, OFF(cr))), e(0xDAC00C00 | T0 << 5 | T0);  // rev x16, x16
            e(X | dp(ORR, T0, T0, T0, LSR, 4)), e(0x92009C00 | T0 << 5 | T0);  // and, #0x00FF00FF00FF00FF
            e(X | dp(ORR, T0, T0, T0, LSR, 8)), e(0x92003C00 | T0 << 5 | T0);  // and, #0x0000FFFF0000FFFF
            e(X | dp(ORR, T0, T0, T0, LSR, 16)), e(mov(d, T0));
            return done(i.d(), d);
        }
        case 144: {
            const u32 s = rd(i.d(), T0);
            for (u32 f = 0; f < 8; f++) if (i.w >> (19 - f) & 1) {
                lazy[f].kind = Lazy::NONE;
                if (live_cr[idx(pc)] >> f & 1) e(ubfx(T1, s, 28 - 4 * f, 4)), e(ls(false, 0, T1, CTX, OFF(cr) + f));
            }
            return;
        }
        case 83: { const u32 d = out(i.d(), T0); e(ls(true, 2, d, CTX, OFF(msr))); return done(i.d(), d); }
        case 371: {  // the time base, from the cycles so far: programs look at it at each interrupt, and in loops that wait
            const u32 d = out(i.d(), T0);
            e(ls(true, 2, T1, CTX, OFF(slice))), e(dp(SUB, T1, T1, CYC)), e(ls(true, 2, T2, CTX, OFF(slower))), e(ldrx(T0, CTX, OFF(now)));
            e(0x1B007C00 | T2 << 16 | T1 << 5 | T2), e(dp(ADD, T1, T1, T2, LSR, 8));  // mul w30, w17, w30
            e(X | dp(ADD, T0, T0, T1));
            e(movz(T1, TB_CYCLES)), e(0x9AC00800 | T1 << 16 | T0 << 5 | T0);  // udiv
            e(ldrx(T1, CTX, OFF(tb_offset))), e(X | dp(ADD, T0, T0, T1));
            if ((i.a() | i.b() << 5) == SPR_TBU) e(0xD360FC00 | T0 << 5 | d);  // lsr, #32
            else e(mov(d, T0));
            return done(i.d(), d);
        }
        case 146: {  // (a block ends here)
            const u32 s = rd(i.d(), T0);
            settle_all(live_cr[idx(pc)]), canon(live_fp[idx(pc)]);
            e(ls(false, 2, s == T0 ? rd(i.d(), T0) : s, CTX, OFF(msr)));
            e(ls(true, 2, T1, CTX, OFF(irq))), e(dp(ANDS, ZR, T1, s));
            return to_cold(BCOND | NE, C_LEAVE, pc + 4);
        }
        case 339: case 467: {
            const u32 n = i.a() | i.b() << 5;
            const u32 off = spr_off(n);
            if (n == SPR_XER && x == 339) {
                const u32 d = out(i.d(), T0);
                e(ls(true, 2, T0, CTX, OFF(ca))), e(ls(true, 2, T1, CTX, OFF(ov))), e(dp(ORR, T0, T0, T1, LSL, 1));
                e(ls(true, 2, T1, CTX, OFF(so))), e(dp(ORR, T0, T0, T1, LSL, 2)), e(ls(true, 2, T1, CTX, OFF(xer_count))), e(dp(ORR, d, T1, T0, LSL, 29));
                return done(i.d(), d);
            }
            if (n == SPR_XER) {
                settle_all(live_cr[idx(pc)]);
                const u32 s = rd(i.d(), T0);
                e(ubfx(T1, s, 31, 1)), e(ls(false, 2, T1, CTX, OFF(so))), e(ubfx(T1, s, 30, 1)), e(ls(false, 2, T1, CTX, OFF(ov)));
                e(ubfx(T1, s, 29, 1)), e(ls(false, 2, T1, CTX, OFF(ca))), e(ubfx(T1, s, 0, 7)), e(ls(false, 2, T1, CTX, OFF(xer_count)));
                return;
            }
            if (x == 339) {
                const u32 d = out(i.d(), T0);
                e(n == SPR_CTR ? mov(d, CTR) : ls(true, 2, d, CTX, off));
                return done(i.d(), d);
            }
            const u32 s = rd(i.d(), T0);
            if (HARDWARE && n == SPR_DMAL) {
                e(mov(T1, s)), b_stub(BL, stubs.locked);
                for (auto &b : bases) b.g = ~0u;
                return;
            }
            if (const u32 q = gqr_written(i)) if (gqr_is[q] = constant_in(i.d(), pc), gqr_sure |= 1u << q; gqr_is[q] == NOT_SEEN) gqr_is[q] = k.usual[q].is, gqr_sure &= ~(1u << q);
            return e(n == SPR_CTR ? mov(CTR, s) : ls(false, 2, s, CTX, off));
        }
        case 598: case 854:  // sync, eieio: other processors look
            if constexpr (!HARDWARE) e(x == 598 ? 0xD5033BBF : 0xD5033ABF);  // dmb ish, dmb ishst
            return;
        default: return;  // cache and order instructions: nothing to do
    }
}

// Programs end each cleaning of the cache with a system call, thousands in a field, and what the consoles' systems have there only waits for the memory with a
// bit of HID0 up meanwhile. When it's that (Cpu::plain_call: `sys_syscall` looks), only what it leaves in the registers is done
void Tr::system_call() {
    fifo_close(), settle_all(0xFF), canon(~0u);
    e(ls(true, 2, T0, CTX, OFF(plain_call)));
    to_cold(CBZ | T0, C_CALL, pc, 0x44000002);
    to_cold(tb(TBNZ, CYC, 31), C_CALL, pc, 0x44000002);  // (the slice ends there, as it did)
    mov32(T0, pc + 4), e(ls(false, 2, T0, CTX, OFF(srr0)));
    e(ls(true, 2, T0, CTX, OFF(msr))), mov32(T1, MSR_KEPT), e(dp(AND, T0, T0, T1)), e(ls(false, 2, T0, CTX, OFF(srr1)));
    const u32 was = out(9, T0);
    e(ls(true, 2, was, CTX, OFF(spr) + 4 * SPR_HID0));
    if (was == T0) e(mov(T1, T0)), done(9, T0), e(logic_imm(ORR, T0, T1, 8)), done(10, T0);
    else { const u32 up = out(10, T0); e(logic_imm(ORR, up, was, 8)), done(9, was), done(10, up); }
    e(add_imm(SUB, CYC, CYC, 7));  // (as long as it takes)
}
// The end of an interrupt, or a change of threads
void Tr::back_from() {
    fifo_close(), settle_all(0xFF), canon(~0u);
    e(ls(true, 2, T0, CTX, OFF(srr1))), mov32(T1, MSR_KEPT), e(dp(AND, T0, T0, T1));
    mov32(T1, ~(MSR_KEPT | 0x40000)), e(ls(true, 2, T2, CTX, OFF(msr))), e(dp(AND, T2, T2, T1)), e(dp(ORR, T2, T2, T0)), e(ls(false, 2, T2, CTX, OFF(msr)));
    e(ls(true, 2, T1, CTX, OFF(irq))), e(ls(true, 2, T0, CTX, OFF(srr0))), e(logic_imm(AND, T0, T0, ~3u)), e(dp(ANDS, ZR, T1, T2));
    const u32 waits = here();
    e(BCOND | NE);
    const u32 over = here();
    e(tb(TBNZ, CYC, 31)), jump_reg(BR), patch(waits, here()), patch(over, here()), b_stub(B_, stubs.leave);
}

void Tr::inst(u32 w) {
    const I i{w};
    const Ea dea{i.a() ? i.a() : ~0u, 0, i.simm(), false};
    auto imm_op = [&](u32 op, u32 v) {  // A = S op v
        const u32 d = out(i.a(), T0), s = rd(i.d(), T0);
        if (!v) { if (d != s) e(mov(d, s)); }
        else if (bitmask(v) != ~0u) e(logic_imm(op, d, s, v));
        else mov32(T1, v), e(dp(op, d, s, T1));
        const bool k = known >> i.d() & 1;
        const u32 was = value[i.d()];
        done(i.a(), d);
        if (k && op == ORR) known |= 1u << i.a(), value[i.a()] = was | v;
        return d;
    };
    switch (i.op()) {
        case OP_CLASS: return class_fp(i);
        case 17: return system_call();
        case 3: return;
        case 4: return inst_ps(i);
        case 7: {
            const u32 d = out(i.d(), T0), a = rd(i.a(), T0);
            mov32(T1, i.simm()), e(madd(d, a, T1, ZR));
            return done(i.d(), d);
        }
        case 8: {
            const u32 d = out(i.d(), T0), a = rd(i.a(), T0);
            if (i.simm()) mov32(T1, i.simm());
            e(dp(SUBS, d, i.simm() ? T1 : ZR, a));
            ca_from_flags(d);
            return done(i.d(), d);
        }
        case 10: return set_lazy(i.d() >> 2, {Lazy::UNSIGNED, rd(i.a(), T0), i.uimm(), true});
        case 11: return set_lazy(i.d() >> 2, {Lazy::SIGNED, rd(i.a(), T0), (u32)i.simm(), true});
        case 12: case 13: {
            const u32 d = out(i.d(), T0), a = rd(i.a(), T0);
            if (live_ca[idx(pc)]) mov32(T1, i.simm()), e(dp(ADDS, d, a, T1)), ca_from_flags(d);
            else add_const(d, a, i.simm());
            done(i.d(), d);
            if (i.op() == 13) record(d);
            return;
        }
        case 14: case 15: {
            const s32 v = i.op() == 14 ? i.simm() : (s32)(i.uimm() << 16);
            const bool k = !i.a() || known >> i.a() & 1;
            const u32 sum = (i.a() ? value[i.a()] : 0) + v;
            const u32 d = out(i.d(), T0);
            if (!i.a() || (k && host_gpr(i.a()) < 0)) mov32(d, sum);
            else add_const(d, rd(i.a(), T0), v);
            done(i.d(), d);
            if (k) known |= 1u << i.d(), value[i.d()] = sum;
            return;
        }
        case 20: {  // rlwimi
            const u32 mb = i.c(), me = i.w >> 1 & 31, sh = i.b(), m = mask_of(mb, me);
            const u32 d = out(i.a(), T0);
            const u32 a = rd(i.a(), T0), s = rd(i.d(), T1);
            if (mb <= me) {
                const u32 l = 31 - me, n = me - mb + 1, r = (l - sh) & 31;  // the field, n bits from bit l, is at bit r of s
                if (n == 32) e(sh ? extr(d, s, s, 32 - sh) : mov(d, s));
                else {
                    u32 from = s;
                    if (l == 0 && r + n <= 32) e(bfxil(d == a ? d : a, s, r, n));
                    else {
                        if (r) e(extr(T1, s, s, r)), from = T1;
                        e(bfi(a, from, l, n));
                    }
                    if (a != d) e(mov(d, a));
                }
            } else if (m == ~0u) e(sh ? extr(d, s, s, 32 - sh) : mov(d, s));
            else {
                if (sh) e(extr(T1, s, s, 32 - sh));
                else if (s != T1) e(mov(T1, s));
                e(logic_imm(AND, T1, T1, m)), e(logic_imm(AND, d, a, ~m)), e(dp(ORR, d, d, T1));
            }
            done(i.a(), d);
            if (i.rc()) record(d);
            return;
        }
        case 21: {  // rlwinm
            const u32 mb = i.c(), me = i.w >> 1 & 31, sh = i.b(), m = mask_of(mb, me);
            const u32 d = out(i.a(), T0), s = rd(i.d(), T0);
            const u32 l = (32 - sh) & 31;
            if (m == ~0u) e(sh ? extr(d, s, s, 32 - sh) : mov(d, s));
            else if (!sh) e(logic_imm(AND, d, s, m));
            else if (mb <= me && me == 31 && l + (32 - mb) <= 32) e(ubfx(d, s, l, 32 - mb));
            else if (mb <= me && me == 31 - sh) e(bfm(0x53000000, d, s, l, me - mb));
            else e(extr(T0, s, s, 32 - sh)), e(logic_imm(AND, d, T0, m));
            done(i.a(), d);
            if (i.rc()) record(d);
            return;
        }
        case 23: {  // rlwnm
            const u32 m = mask_of(i.c(), i.w >> 1 & 31);
            const u32 d = out(i.a(), T0), s = rd(i.d(), T0), b = rd(i.b(), T1);
            e(dp(SUB, T1, ZR, b)), e(rrr(RORV, d, s, T1));
            if (m != ~0u) e(logic_imm(AND, d, d, m));
            done(i.a(), d);
            if (i.rc()) record(d);
            return;
        }
        case 24: imm_op(ORR, i.uimm()); return;
        case 25: imm_op(ORR, i.uimm() << 16); return;
        case 26: imm_op(EOR, i.uimm()); return;
        case 27: imm_op(EOR, i.uimm() << 16); return;
        case 28: case 29: {
            const u32 v = i.op() == 28 ? i.uimm() : i.uimm() << 16;
            const u32 d = out(i.a(), T0);
            if (!v) e(movz(d, 0));
            else {
                const u32 s = rd(i.d(), T0);
                if (bitmask(v) != ~0u) e(logic_imm(AND, d, s, v));
                else mov32(T1, v), e(dp(AND, d, s, T1));
            }
            done(i.a(), d);
            return record(d);
        }
        case 19: {
            if (i.x() == 150) {
                if constexpr (!HARDWARE) e(0xD50339BF);  // dmb ishld
                return;
            }
            const u32 f = i.d() >> 2;
            const Effects x = effects(i);
            if (Lazy &l = lazy[f]; i.x() == 449 && l.kind != Lazy::NONE && i.a() >> 2 == f && i.b() >> 2 == f && i.d() & 2) {
                const u32 what = 1u << (i.a() & 3) | 1u << (i.b() & 3);  // (less or greater, with equal)
                if (what == 5 || what == 6) if (const u8 eq = what & 3; !l.eq || (l.eq == eq && l.last == (i.d() & 1))) return void((l.eq = eq, l.last = i.d() & 1));
            }
            for (u32 k = 0; k < 8; k++) if (x.cr_read >> k & 1) settle(k);
            if (i.x() == 0) {
                lazy[f].kind = Lazy::NONE;
                e(ls(true, 0, T0, CTX, OFF(cr) + (i.a() >> 2)));
                return e(ls(false, 0, T0, CTX, OFF(cr) + f));
            }
            const u32 bit = 3 - (i.d() & 3);
            if (i.a() == i.b() && (i.x() == 193 || i.x() == 289)) {
                e(ls(true, 0, T0, CTX, OFF(cr) + f));
                e(logic_imm(i.x() == 193 ? AND : ORR, T0, T0, i.x() == 193 ? ~(1u << bit) : 1u << bit));
                return e(ls(false, 0, T0, CTX, OFF(cr) + f));
            }
            e(ls(true, 0, T0, CTX, OFF(cr) + (i.a() >> 2))), e(ls(true, 0, T1, CTX, OFF(cr) + (i.b() >> 2)));
            const u32 sa = 3 - (i.a() & 3), sb = 3 - (i.b() & 3);
            if (sa) e(shift_imm(LSR, T0, T0, sa));
            if (sb) e(shift_imm(LSR, T1, T1, sb));
            switch (i.x()) {
                case 257: e(dp(AND, T0, T0, T1)); break;
                case 129: e(dp(BIC, T0, T0, T1)); break;
                case 289: e(dp(EOR, T0, T0, T1)), e(dp(ORN, T0, ZR, T0)); break;
                case 225: e(dp(AND, T0, T0, T1)), e(dp(ORN, T0, ZR, T0)); break;
                case 33: e(dp(ORR, T0, T0, T1)), e(dp(ORN, T0, ZR, T0)); break;
                case 449: e(dp(ORR, T0, T0, T1)); break;
                case 417: e(dp(ORN, T0, T0, T1)); break;
                case 193: e(dp(EOR, T0, T0, T1)); break;
            }
            e(ls(true, 0, T1, CTX, OFF(cr) + f)), e(bfi(T1, T0, bit, 1));
            return e(ls(false, 0, T1, CTX, OFF(cr) + f));
        }
        case 31: return inst31(i);
        case 32: case 33: return load_int(i.d(), dea, 2, false, false, i.op() & 1);
        case 34: case 35: return load_int(i.d(), dea, 0, false, false, i.op() & 1);
        case 40: case 41: return load_int(i.d(), dea, 1, false, false, i.op() & 1);
        case 42: case 43: return load_int(i.d(), dea, 1, true, false, i.op() & 1);
        case 36: case 37: return store_int(i.d(), dea, 2, false, i.op() & 1);
        case 38: case 39: return store_int(i.d(), dea, 0, false, i.op() & 1);
        case 44: case 45: return store_int(i.d(), dea, 1, false, i.op() & 1);
        case 46: case 47: {  // lmw, stmw
            if (dea.a == ~0u || !ls_off_ok(2, dea.off) || !ls_off_ok(2, dea.off + 4 * 31)) return rare(w);
            const bool load = i.op() == 46;
            if (load) for (u32 g = i.d(); g < 32; g++) if (host_gpr(g) >= 0) writes(host_gpr(g));
            const u32 b = base_of(dea.a);
            if (dea.a != 1 && !k.faults) away(rd(dea.a, T0), C_RARE, pc, w);
            const auto reach = [&](u32 g, u32 op) { if (g == i.d() && dea.a != 1 && k.faults) may_fault(op, C_RARE, pc, w); else e(op); };  // (the first)
            for (u32 g = i.d(); g < 32; g++) {
                const s32 off = dea.off + 4 * (g - i.d());
                if (load) {
                    const u32 h = wr(g, T1);
                    reach(g, ls(true, 2, h, b, off)), e(rr(REV, h, h));
                    if (host_gpr(g) < 0) e(ls(false, 2, h, CTX, OFF(gpr) + 4 * g));
                } else e(rr(REV, T1, rd(g, T1))), reach(g, ls(false, 2, T1, b, off));
            }
            if (dea.a != 1) for (size_t j = cold.size(); j-- && cold[j].kind == C_RARE && cold[j].a == pc;) cold[j].back = here();
            if (load) for (u32 g = i.d(); g < 32; g++) {
                for (auto &s : bases) if (s.g == g) s.g = ~0u;
                known &= ~(1u << g);
            }
            return;
        }
        case 48: case 49: return load_fp(i.d(), dea, false, i.op() & 1);
        case 50: case 51: return load_fp(i.d(), dea, true, i.op() & 1);
        case 52: case 53: return store_fp(i.d(), dea, 0, i.op() & 1);
        case 54: case 55: return store_fp(i.d(), dea, 1, i.op() & 1);
        case 56: case 57: case 60: case 61: {
            const Ea x{i.a() ? i.a() : ~0u, 0, (s32)(w << 20) >> 20, false};
            return quantized(i.d(), x, w >> 12 & 7, w >> 15 & 1, i.op() < 60, i.op() & 1);
        }
        case 59: case 63: return inst_fp(i);
    }
}

void Tr::branch(u32 w, u32 from) {
    const I i{w};
    const bool reg = i.op() == 19, link = links(i), all = always(i);
    const u32 to = reg ? 0 : target_of(i, pc), f = i.a() >> 2;
    const bool use_ctr = !all && !(i.d() & 4) && !(reg && i.x() == 528), use_cr = !all && !(i.d() & 16);
    const bool on = goes_on(pc + 4), here_ = !reg && inside(to);  // (what comes after it has the comparisons as they are)
    Lazy keep[8];
    std::copy(std::begin(lazy), std::end(lazy), keep);
    const bool both = use_ctr && use_cr;  // (the count is looked at first, and the condition's then only read on one of the ways)
    settle_all(both ? 0xFF : !on ? live_cr[idx(pc)] : here_ ? in_cr[idx(to)] : reg && i.x() == 16 ? 0x1C | back_cr[idx(pc)] : 0xFF);
    for (u32 k_ = 0; !both && k_ < 8; k_++) if ((use_cr && k_ == f) || (on && in_cr[idx(pc) + 1] >> k_ & 1)) lazy[k_] = keep[k_];
    if (link) canon(live_fp[idx(pc)]);
    if (reg && i.x() == 16 && link) e(ls(true, 2, T2, CTX, OFF(lr))), e(mov(15, T2));  // (bclrl: the old LR; x15 is free at a block's end)
    u32 back = 0;
    if (link) {
        mov32(T0, pc + 4), e(ls(false, 2, T0, CTX, OFF(lr)));
        back = here(), e(ADR | T1), e(stp_post(T0, T1, RING)), e(clear_bit12(RING));
    }
    if (use_ctr) e(add_imm(SUB, CTR, CTR, 1));
    const bool idle = !reg && !link && !use_ctr && ((to == from && idle_loop(from, pc)) || (use_cr && busy_wait(to, from, pc)) || still_loop(to, pc));
    // made what's wanted there only on the way taken
    const Change there = link ? Change() : here_ && !idle ? change_to(idx(to)) : here_ ? change({}, in_fp[idx(to)], in_moved[idx(to)], 0)
                              : change({}, live_fp[idx(pc)] & (reg && i.x() == 16 ? 0xFFFFC01E | back_fp[idx(pc)] : ~0u), moved[idx(pc)], 0);
    std::vector<u32> skips;
    const bool direct = here_ && !link && !idle;  // one conditional branch is enough
    if (use_ctr) {
        const u32 op = i.d() & 2 ? CBZ : CBNZ;  // (taken when)
        if (!use_cr && direct) return edge(op | CTR, to, there);
        skips.push_back(here()), e((op == CBZ ? CBNZ : CBZ) | CTR);
    }
    if (use_cr) {
        u32 c = test_bit(i.a());
        if (!(i.d() & 8)) c ^= 1;
        if (idle) to_cold(BCOND | c, C_IDLE, to), cold.back().change = there;
        else if (direct) edge(BCOND | c, to, there);
        else skips.push_back(here()), e(BCOND | (c ^ 1));
        if (idle || direct) {
            for (u32 s : skips) patch(s, here());
            return;
        }
    }
    make(there);
    if (idle) e(movn(CYC, 0)), mov32(T0, to), b_stub(B_, stubs.leave);
    else if (!reg) jump(to, link);
    else if (!link && i.x() == 16) {
        e(ls(true, 2, T0, CTX, OFF(lr))), e(ldp_pre(T1, T2, RING)), e(dp(SUBS, ZR, T0, T1));
        to_cold(BCOND | NE, C_LOST), e(RET);
    }
    else {
        if (i.x() == 528) e(mov(T0, CTR));
        else e(mov(T0, 15));
        jump_reg(link ? BLR : BR);
    }
    if (link && !full) start[back] |= (here() - back) << 5;
    for (u32 s : skips) patch(s, here());
}

void Tr::block(u32 from, u32 to) {
    const bool cont = flags[idx(from)] & CONT;
    if (!cont) {
        known = 0;
        for (auto &b : bases) b.g = ~0u;
        for (auto &l : lazy) l.kind = Lazy::NONE;
        const State s = entry(idx(from));
        for (u32 f = 0; f < 32; f++) form[f] = s.one >> f & 1 ? S1 : s.two >> f & 1 ? P2 : D2;
        fp_seen = s.fp, loaded = (s.one | s.two) & maybe_loaded(idx(from));
        if (s.fp || s.one | s.two) doors.push_back({idx(from), 0});
    }
    host[idx(from)] = here();
    if (flags[idx(from)] & CHECK) {
        to_cold(tb(TBNZ, CYC, 31), C_LEAVE, from);
        cold.back().change = change({}, in_fp[idx(from)], in_moved[idx(from)], 0);
    }
    check_and_count((to - from) / 4);
    if (!cont) pc = from, copies(from);
    for (u32 p = from; p < to; p += 4) {
        const Effects x = effects(I{word(p)});
        if (x.kind == END_RARE || x.kind == BAD) break;
        if (!needs_fp(word(p)) || fp_seen) continue;
        fp_seen = true;
        // (at the block's start, which is a place to come back to; a system's handler only turns them on)
        e(ls(true, 2, T0, CTX, OFF(msr))), to_cold(tb(TBZ, T0, 13), C_FP, from);
        break;
    }
    bool falls = true;
    block_end = to;
    for (pc = from; pc < to; pc += 4) {
        const u32 w = word(pc);
        const I i{w};
        if (is_branch(i)) {
            branch(w, from);
            falls = !always(i) || links(i);
            if (falls && inside(pc + 4) && !goes_on(pc + 4)) arrive(idx(pc + 4));
            else if (falls && !inside(pc + 4)) canon(live_fp[idx(pc)]);
            break;
        }
        const Effects x = effects(i);
        k.guest_words++;
        if (x.kind == PLAIN) inst(w);
        else if (x.kind == RARE) rare(w), k.rare_words++;
        else {
            if (HARDWARE && i.op() == 19) back_from();
            else settle_all(0xFF), canon(~0u), mov32(T0, pc), mov32(T1, w), b_stub(B_, stubs.rare_leave), k.rare_words++;
            falls = false;
            break;
        }
    }
    if (pc < to) {
        if (!falls || !goes_on(pc + 4)) for (auto &l : lazy) l.kind = Lazy::NONE;  // (settled before the branch)
        pc += 4;
    } else if (!goes_on(to)) {
        pc = to - 4, settle_all(live_cr[idx(pc)]);
        inside(to) ? arrive(idx(to)) : canon(live_fp[idx(pc)]);
        pc = to;
    }
    if (falls && !inside(to)) jump(to, false), falls = false;
    ended = !falls;
    const u32 since = here() - last_flush;
    if (falls ? since > 2500 : since > 1200) {
        // (the word after a call is where its return is predicted to: a branch over the slow paths there would only cost a little)
        flush_cold(falls);
    }
}

void Tr::analyse(const std::vector<u32> &entries) {
    auto lead = [&](u32 p, u8 f) { if (inside(p)) flags[idx(p)] |= LEAD | HARD | f; };
    std::vector<u32> unknown{lo};  // places something else may jump to
    for (u32 p : entries) if (!(p & 3)) lead(p, CHECK), unknown.push_back(p);
    u32 kn = 0, val[32] = {};
    u32 run = 0;
    for (u32 p = lo; p < hi; p += 4) {
        const u32 n = idx(p);
        if (flags[n] & SKIP) { lead(p + 4, 0), run = 0; continue; }
        if (flags[n] & LEAD || !n) run = 0;
        if (!n) flags[n] |= HARD;
        if (!n || ++run > 96) flags[n] |= LEAD, run = 1;
        const I i{word(p)};
        const Effects x = effects(i);
        if (is_branch(i)) {
            if (i.op() != 19) {
                const u32 t = target_of(i, p);
                lead(t, t <= p || links(i) ? CHECK : 0);
            }
            if (always(i) || links(i)) lead(p + 4, 0);
            else if (inside(p + 4)) flags[idx(p + 4)] |= LEAD;
            if (always(i) && !links(i)) kn = 0;
        } else if (x.kind == END_RARE || x.kind == BAD) lead(p + 4, CHECK);
        else if ((i.op() == 31 && i.x() == 146) || i.op() == 17) lead(p + 4, CHECK);
        // addresses of code made by lis and addi or ori
        if (i.op() == 15 && !i.a()) kn |= 1u << i.d(), val[i.d()] = i.uimm() << 16;
        else if (i.op() == 14 && i.a() && kn >> i.a() & 1) lead(val[i.a()] + i.simm(), (val[i.a()] + i.simm()) & 3 ? 0 : CHECK), unknown.push_back(val[i.a()] + i.simm());
        else if (i.op() == 24 && kn >> i.d() & 1) lead(val[i.d()] | i.uimm(), CHECK), unknown.push_back(val[i.d()] | i.uimm());
    }
    // Blocks only reached from the one before go on with its state, unless they are the first to need MSR_FP: that's looked at where the
    // program can be left, with nothing pending.
    bool seen = false;
    for (u32 k_ = 0; k_ < n; k_++) {
        if (!(flags[k_] & LEAD) || flags[k_] & SKIP) continue;
        bool fp = false;
        for (u32 j = k_; j < n && (j == k_ || !(flags[j] & (LEAD | SKIP))) && !fp; j++) {
            const Effects x = effects(I{word(lo + 4 * j)});
            if (x.kind == END_RARE || x.kind == BAD) break;
            fp = needs_fp(word(lo + 4 * j));
        }
        if (flags[k_] & HARD) seen = false;
        else if (fp && !seen) flags[k_] |= HARD;
        else flags[k_] |= CONT;
        seen |= fp;
    }
    // What's needed after each instruction, from the end back until nothing changes. It depends on what follows and where it goes: only the pieces of 32
    // with something after them that changed are gone over again, the near ones at once (a loop's start matters to its last branch).
    constexpr u32 PIECE = 32, NEAR = 4096 / PIECE, CALLS = 1u << 31;
    const u32 many = (n + PIECE - 1) / PIECE;
    what.assign(n, NOTHING);
    struct Does { u8 cr_read, cr_write, ca_read, ca_write; };
    std::vector<Does> does(n);
    std::vector<u32> from_at(n + 2), from;  // (who goes to each, in order; with CALLS, those that come back)
    std::vector<u8> called(n);
    for (u32 k_ = 0; k_ < n; k_++) {
        const u32 p = lo + 4 * k_;
        const I i{word(p)};
        const Effects x = effects(i);
        does[k_] = {x.cr_read, x.cr_write, x.ca_read, x.ca_write};
        if (flags[k_] & SKIP) what[k_] = STOP;
        else if (is_branch(i)) {
            what[k_] = BRANCH;
            if (const u32 to = target_of(i, p); i.op() != 19 && inside(to)) from_at[idx(to) + 2]++, called[idx(to)] |= i.op() == 18 && links(i);
        } else if (x.kind == BAD || x.kind == END_RARE) what[k_] = STOP;
        else if ((i.op() == 31 && i.x() == 146) || i.op() == 17) what[k_] = MSR;
        else if (u32 r, w; fp_effects(i, r, w), r | w) what[k_] = FLOATS;
    }
    for (u32 k_ = 2; k_ < n + 2; k_++) from_at[k_] += from_at[k_ - 1];
    from.resize(from_at[n + 1]);
    for (u32 k_ = 0; k_ < n; k_++) if (what[k_] == BRANCH) if (const I i{word(lo + 4 * k_)}; i.op() != 19 && inside(target_of(i, lo + 4 * k_)))
        from[from_at[idx(target_of(i, lo + 4 * k_)) + 1]++] = k_ | (links(i) ? CALLS : 0);
    enum { SAME, CHANGED, CHANGED_FOR_CALLS };
    const auto from_the_end = [&](std::vector<u8> &dirty, auto &&look) { for (bool again = true; again;) {
        again = false;
        for (u32 c = many; c-- > 0;) {
            if (!std::exchange(dirty[c], 0)) continue;
            u32 back = c;
            for (u32 k_ = std::min(n, (c + 1) * PIECE); k_-- > c * PIECE;) {
                const u32 how = look(k_);
                if (how == SAME) continue;
                if (k_ == c * PIECE && c) dirty[c - 1] = 1;
                for (u32 s = from_at[k_]; s < from_at[k_ + 1]; s++) {
                    const u32 at = from[s] & ~CALLS, its = at / PIECE;
                    if ((from[s] & CALLS && how != CHANGED_FOR_CALLS) || (its == c && at < k_)) continue;
                    dirty[its] = 1;
                    if (its > c + NEAR) again = true; else back = std::max(back, its);
                }
            }
            if (back > c || dirty[c]) c = back + 1;
        }
    } };
    in_cr.assign(n + 1, 0xFF);
    std::vector<u8> in_ca(n + 1, 1);
    std::fill(in_cr.begin(), in_cr.end() - 1, 0), std::fill(in_ca.begin(), in_ca.end() - 1, 0);
    back_cr.assign(n, 0), back_ca.assign(n, 0), back_fp.assign(n, 0);
    std::vector<u8> dirty_cr(many, 1), dirty_fp(many, 1);
    const auto needed_cr = [&] { from_the_end(dirty_cr, [&](u32 k_) -> u32 {
        u32 cr = in_cr[k_ + 1], ca = in_ca[k_ + 1];
        if (flags[k_] & SKIP) cr = 0xFF, ca = 1;
        else if (what[k_] == BRANCH) {
            const u32 p = lo + 4 * k_;
            const I i{word(p)};
            if (always(i) && !links(i)) cr = ca = 0;
            // A call may use CR1 (a variable argument list's floats) and must keep CR2 to CR4; a return hands back only these.
            // Nothing passes its caller or callee the other fields or the carry: the consoles' calling convention. (But for what `hand_back` finds)
            if (links(i)) {
                cr |= 0x1E;
                if (i.op() == 18 && inside(target_of(i, p))) cr |= in_cr[idx(target_of(i, p))], ca |= in_ca[idx(target_of(i, p))];
            } else if (i.op() == 19 && i.x() == 16) cr |= 0x1C | back_cr[k_], ca |= back_ca[k_];
            else if (i.op() == 19) cr |= 0xFF, ca = 1;
            else if (inside(target_of(i, p))) cr |= in_cr[idx(target_of(i, p))], ca |= in_ca[idx(target_of(i, p))];
            else cr |= 0xFF, ca = 1;
        }
        if (!(flags[k_] & SKIP)) live_cr[k_] = cr, live_ca[k_] = ca;
        const Does x = flags[k_] & SKIP ? Does{} : does[k_];
        const u8 ncr = x.cr_read | (cr & ~x.cr_write), nca = x.ca_read || (ca && !x.ca_write);
        if (ncr == in_cr[k_] && nca == in_ca[k_]) return SAME;
        const bool for_calls = ncr & ~in_cr[k_] & ~0x1E || nca != in_ca[k_];
        in_cr[k_] = ncr, in_ca[k_] = nca;
        return for_calls ? CHANGED_FOR_CALLS : CHANGED;
    }); };
    needed_cr();
    // The same for the floating point registers. f0 is never passed, and only f1 to f4 and those a callee keeps are handed back. A function called by its
    // address may want any other; one that's here, those it was seen to need, but it's in turn only known when the ones it calls are. What's needed after a
    // call is needed before it as well: a compiler that sees both may leave something in any register that the callee doesn't touch.
    in_fp.assign(n + 1, 0), in_fp[n] = ~0u;
    const auto needed_fp = [&] { from_the_end(dirty_fp, [&](u32 k_) -> u32 {
        u32 fp = in_fp[k_ + 1], r = 0, w = 0;
        if (what[k_] == STOP) r = ~0u;
        else if (what[k_] == FLOATS) fp_effects(I{word(lo + 4 * k_)}, r, w);
        else if (what[k_] == BRANCH) {
            const u32 p = lo + 4 * k_;
            const I i{word(p)};
            if (always(i) && !links(i)) fp = 0;
            const u32 to = i.op() == 19 ? ~0u : target_of(i, p);
            if (i.op() != 19 && inside(to)) fp |= in_fp[idx(to)];
            else fp |= links(i) ? ~1u : i.op() == 19 && i.x() == 16 ? 0xFFFFC01E | back_fp[k_] : ~0u;
        }
        live_fp[k_] = fp, r |= fp & ~w;
        return std::exchange(in_fp[k_], r) == r ? SAME : CHANGED_FOR_CALLS;
    }); };
    needed_fp();
    // A linker that makes one piece of code of what many functions have alike (the Wii U's do) knows no convention: such a piece may compare something, or
    // load any register, and return for its caller to look. So where something no function hands back is needed after a call, all the returns the callee
    // may end at hand it back. (What only goes past the call is among it: it's as true.) The others' compilers don't, and keeping it costs: after any call by
    // address nearly every register is wanted, so nearly every function would hand its temporaries back.
    struct Wanted { u32 fp = 0; u8 cr = 0, ca = 0; };
    std::vector<u32> seen_by(n), to_see;
    u32 looks = 0;
    const auto hand_back = [&](u32 start, const Wanted &w) {  // by the function there; whether it's news
        bool more = false;
        looks++, to_see.assign(1, start);
        while (!to_see.empty()) {
            u32 q = to_see.back();
            to_see.pop_back();
            for (; q < n && seen_by[q] != looks && what[q] != STOP; q++) {
                seen_by[q] = looks;
                if (what[q] != BRANCH) continue;
                const I x{word(lo + 4 * q)};
                if (links(x)) continue;
                if (x.op() == 19 && x.x() == 16 && ((w.cr & ~back_cr[q]) | (w.ca & ~back_ca[q]) | (w.fp & ~back_fp[q])))
                    back_cr[q] |= w.cr, back_ca[q] |= w.ca, back_fp[q] |= w.fp, dirty_cr[q / PIECE] = dirty_fp[q / PIECE] = 1, more = true;
                if (x.op() != 19 && inside(target_of(x, lo + 4 * q))) to_see.push_back(idx(target_of(x, lo + 4 * q)));
                if (always(x)) break;
            }
        }
        return more;
    };
    constexpr u32 NOT_BACK = 0x3FE1;  // f0 and f5 to f13
    if constexpr (!HARDWARE) {
        std::vector<Wanted> wanted(std::count(called.begin(), called.end(), 1));  // (from each function, by all who call it)
        for (bool more = true; more;) {
            more = false;
            for (u32 k_ = 0, f = 0; k_ < n; k_++) {
                if (!called[k_]) continue;
                Wanted &w = wanted[f++];
                u32 cr = 0, ca = 0, fp = 0;
                for (u32 s = from_at[k_]; s < from_at[k_ + 1]; s++) {
                    const u32 at = from[s] & ~CALLS, after = at + 1;
                    if (!(from[s] & CALLS) || after >= n || flags[after] & SKIP || I{word(lo + 4 * at)}.op() != 18) continue;
                    cr |= in_cr[after] & 0xE3, ca |= in_ca[after], fp |= in_fp[after] & NOT_BACK;
                }
                if (!((cr & ~w.cr) | (ca & ~w.ca) | (fp & ~w.fp))) continue;
                w.cr |= cr, w.ca |= ca, w.fp |= fp, more |= hand_back(k_, w);
            }
            if (more) needed_cr(), needed_fp();
        }
    } else {
        // But a game's own assembler may: one that skins its characters leaves a bone's matrix in f0 to f7, for the functions that then take the points
        // through it. Only of those that work with pairs, which the compilers don't, is it looked for: something of f0 or f5 to f13 that such a function
        // leaves written, and that what comes after a call of it reads. (As far as it can be seen going straight on: one too many only costs its time)
        struct Floats { u32 read = 0, left = 0; bool pairs = false; };
        std::vector<Floats> of(std::count(called.begin(), called.end(), 1));
        std::vector<u32> which(n);
        const auto go = [&](u32 q, u32 most, bool calls) {
            Floats f;
            for (const u32 end_ = std::min(n, q + most); q < end_ && what[q] != STOP; q++) {
                const I i{word(lo + 4 * q)};
                if (what[q] == FLOATS) {
                    u32 r, w;
                    fp_uses(i, r, w), f.read |= r & ~f.left, f.left |= w;
                    f.pairs |= w & NOT_BACK && (i.op() == 4 || i.op() == 56 || i.op() == 57);
                } else if (what[q] == BRANCH && links(i)) {
                    const u32 to = i.op() == 18 && calls ? target_of(i, lo + 4 * q) : ~0u;
                    if (!inside(to)) { f.left |= NOT_BACK; break; }
                    const Floats &g = of[which[idx(to)]];
                    f.read |= g.read & ~f.left, f.left |= g.left;
                } else if (what[q] == BRANCH && always(i)) break;
            }
            return f;
        };
        for (u32 k_ = 0, f = 0; k_ < n; k_++) if (called[k_]) which[k_] = f, of[f++] = go(k_, 256, false);
        bool more = false;
        for (u32 k_ = 0; k_ < n; k_++) {
            if (!called[k_] || !of[which[k_]].pairs) continue;
            Wanted w;
            for (u32 s = from_at[k_]; s < from_at[k_ + 1]; s++)
                if (const u32 after = (from[s] & ~CALLS) + 1; from[s] & CALLS && after < n) w.fp |= go(after, 64, true).read;
            if (w.fp &= of[which[k_]].left & NOT_BACK) more |= hand_back(k_, w);
        }
        if (more) needed_fp();
    }
    std::vector<Does>().swap(does);
    // The same for what's stored or moved as it is. A number too small for a normal float is kept in the registers a callee keeps, and in those that take
    // something to it and back: a function that turns a float's bytes round is given one that isn't a number yet.
    constexpr u32 SAVED = 0xFFFFC000, OVER = HARDWARE ? SAVED : ~0u;  // (OVER: past a call. The Wii U's compilers do that, the others haven't been seen to)
    constexpr u32 PASSED = 0x3FFE, BACK = 2;  // (f1 to f13; f1)
    in_moved.assign(n + 1, 0), in_moved[n] = ~0u, moved.assign(n, 0);
    auto there = [&](const std::vector<u32> &v, u32 to) { return inside(to) ? v[idx(to)] : ~0u; };
    std::vector<u8> dirty(many, 1);
    from_the_end(dirty, [&](u32 k_) -> u32 {
        const u32 p = lo + 4 * k_;
        const I i{word(p)};
        u32 out = in_moved[k_ + 1], in;
        if (what[k_] == STOP) out = in = ~0u;
        else if (what[k_] == BRANCH) {
            if (links(i)) out = (out & OVER) | (PASSED & (i.op() == 19 ? ~0u : there(in_moved, target_of(i, p))));
            else {
                if (always(i)) out = 0;
                out |= i.op() != 19 ? there(in_moved, target_of(i, p)) : i.x() == 16 ? SAVED | BACK | back_fp[k_] : ~0u;
            }
            in = out;
        } else {
            const Moves m = moves(i, out);
            in = m.from | (out & ~(m.makes == Moves::MADE || m.makes == Moves::LOADED || (m.makes == Moves::MOVED && i.op() == 4) ? 1u << i.d() : 0));
        }
        moved[k_] = out;
        const u32 was = std::exchange(in_moved[k_], in);
        return was == in ? SAME : (was ^ in) & PASSED ? CHANGED_FOR_CALLS : CHANGED;
    });
    // and from the start on, which may hold such a number
    constexpr u64 ONE = 1, BOTH = ONE << 32 | 1;
    may.assign(n + 1, 0);
    for (u32 k_ = 0; k_ < n; k_++) if (called[k_]) may[k_] = (u64)~0u << 32 | SAVED;
    const std::vector<u32> sure = apart() ? unknown : std::vector<u32>();
    if (pieces) for (u32 k_ = 0; k_ < n; k_++) if (flags[k_] & HARD) unknown.push_back(lo + 4 * k_);  // (another piece may come in anywhere)
    if (part) for (u32 k_ = 0; k_ < n; k_++) if (flags[k_] & HARD && !called[k_]) unknown.push_back(lo + 4 * k_);
    for (u32 p : unknown) if (inside(p)) may[idx(p)] |= called[idx(p)] ? PASSED * BOTH : ~0ull;
    dirty.assign(many, 1);
    for (bool again = true; again;) {
        again = false;
        for (u32 c = 0; c < many; c++) {
            if (!std::exchange(dirty[c], 0)) continue;
            u32 back = c;
            for (u32 k_ = c * PIECE; k_ < std::min(n, (c + 1) * PIECE); k_++) {
                const u32 p = lo + 4 * k_;
                const I i{word(p)};
                u64 out = may[k_];
                auto to = [&](u32 where, u64 v) {
                    if (!inside(where) || (may[idx(where)] | v) == may[idx(where)]) return;
                    may[idx(where)] |= v;
                    const u32 its = idx(where) / PIECE;
                    if (its == c && where > p) return;
                    dirty[its] = 1;
                    if (its + NEAR < c) again = true; else back = std::min(back, its);
                };
                if (what[k_] == STOP) { to(p + 4, ~0ull); continue; }
                if (what[k_] == BRANCH) {
                    if (links(i)) {
                        if (i.op() != 19) to(target_of(i, p), out & PASSED * BOTH);
                        out = (out & OVER * BOTH) | BACK * BOTH;
                    }
                    else if (i.op() != 19) to(target_of(i, p), out);
                    if (always(i) && !links(i)) continue;
                } else {
                    const Moves m = moves(i, ~0u);
                    const u64 d = BOTH << i.d();
                    u64 from_ = 0;
                    for (u32 f = m.from; f; f &= f - 1) from_ |= out >> __builtin_ctz(f) & BOTH;
                    if (m.makes == Moves::MADE) out &= ~d;
                    else if (m.makes == Moves::LOADED || m.makes == Moves::HALF_LOADED) out |= d;
                    else if (m.makes == Moves::MOVED) out = (i.op() == 4 ? out & ~d : out) | from_ << i.d();
                }
                to(p + 4, out);
            }
            if (back < c || dirty[c]) c = back - 1;  // (its next is `back`)
        }
    }
    first_states(apart() ? sure : unknown);  // (who comes from another piece is looked at, at the door)
}

// What each block jumped to can count on (State): the least that all the ways to it have, worked out going round until nothing changes. An
// instruction changes a register's form here as making its code does; where they'd ever differ a way is only longer, as each makes what's wanted.
void Tr::first_states(const std::vector<u32> &unknown) {
    first.assign(1, {}), first_of.assign(n + 1, 0);
    for (u32 k_ = 0; k_ < n; k_++) if (flags[k_] & HARD && !(flags[k_] & SKIP)) first_of[k_] = (u32)first.size(), first.push_back({});
    if (!HARDWARE && pieces) return;  // (another piece may come in anywhere)
    const auto any = [&](u32 p) { if (inside(p)) first[first_of[idx(p)]].how = State::ANY; };
    for (u32 p : unknown) any(p);
    for (u32 k_ = 0; k_ < n; k_++) {
        const u32 p = lo + 4 * k_;
        if (what[k_] == STOP || what[k_] == MSR) any(p + 4);
        else if (const I i{word(p)}; what[k_] == BRANCH && links(i)) { any(p + 4); if (i.op() != 19) any(target_of(i, p)); }
    }
    constexpr u32 NEAR = 4096;
    for (bool again = true; again;) {
        again = false;
        State s;
        bool on = false;
        for (u32 k_ = 0; k_ < n; k_++) {
            const auto to = [&](State &b) {  // whether it's less than it was
                if (b.how == State::ANY) return false;
                if (b.how == State::NOT_YET) return b = s, b.how = State::SEEN, true;
                const State was = b;
                b.two = (b.one | b.two) & (s.one | s.two), b.one &= s.one, b.two &= ~b.one, b.fp = b.fp && s.fp;
                return b.one != was.one || b.two != was.two || b.fp != was.fp;
            };
            if (first_of[k_]) {
                State &b = first[first_of[k_]];
                if (on) to(b);
                on = b.how != State::NOT_YET, s = b.how == State::ANY ? State() : b;
            }
            if (!on || !what[k_]) continue;
            const u32 p = lo + 4 * k_;
            const I i{word(p)};
            if (what[k_] == STOP || what[k_] == MSR) { on = false; continue; }
            if (what[k_] == BRANCH) {
                on = !always(i) && !links(i);
                if (const u32 t = links(i) || i.op() == 19 ? ~0u : target_of(i, p); t != ~0u && inside(t) && to(first[first_of[idx(t)]]) && t <= p) {
                    if (idx(t) + NEAR > k_) k_ = idx(t) - 1, on = false;
                    else again = true;
                }
                continue;
            }
            s.fp = true;
            const u32 op = i.op(), x = i.x(), x5 = x & 31, d = 1u << i.d(), a = 1u << i.a(), b = 1u << i.b(), c = 1u << i.c();
            const auto doubles = [&](u32 m) { s.one &= ~m, s.two &= ~m; };
            const auto pairs = [&](u32 m) { s.two |= s.one & m, s.one &= ~m; };  // (one float written twice)
            const auto one = [&] { s.two &= ~d, s.one |= d; };
            const auto two = [&] { s.one &= ~d, s.two |= d; };
            const auto floats = [&](u32 m) { return !(m & ~(s.one | s.two)); };
            if (effects(i).kind == RARE) {
                u32 r, w;
                fp_effects(i, r, w), doubles(r | w);
            } else if (op == 48 || op == 49 || op == 59 || (op == 31 && (x == 535 || x == 567)) || (op == 63 && x == 12)) one();
            else if (op == 50 || op == 51 || (op == 31 && (x == 599 || x == 631))) doubles(d);
            else if (op == 56 || op == 57) two();
            else if (op == 60 || op == 61) pairs(d);
            else if ((op == 63 && (x == 0 || x == 32)) || (op == 4 && !x5 && !(x & 64))) { if (!floats(a | b)) doubles(a | b); }
            else if (op == 63) {
                if ((x == 72 || x == 40 || x == 264 || x == 136) && floats(b | d)) x == 72 && b == d ? void() : pairs(d);
                else if (!(x == 72 && b == d)) doubles(d);
            } else if (op == 4 && x != 1014 && x5) {
                if (x5 == 6) two();
                else if (x5 == 7) pairs(d);
                else if (x5 == 8 || x5 == 16 || x5 == 23) {
                    const u32 from = b | (x5 == 8 ? 0 : a) | (x5 == 23 ? c : 0);
                    if (floats(from)) pairs(from), two();
                    else doubles(d);
                } else {
                    if (x5 != 26) pairs((x5 == 24 ? 0 : a) | (x5 == 12 || x5 == 13 || x5 == 25 ? 0 : b) | (x5 == 18 || x5 == 20 || x5 == 21 || x5 == 24 ? 0 : c));
                    two();
                }
            }
        }
    }
}

bool Tr::run(const std::vector<u32> &entries) {
    analyse(entries);
    std::map<std::pair<u32, u32>, u32> given;
    for (u32 p = lo; p < hi; p += 4) if (const I i{word(p)}; gqr_written(i) && !(flags[idx(p)] & SKIP)) {
        const u32 q = gqr_written(i), v = constant_in(i.d(), p);
        if (v == NOT_SEEN) k.varies |= (u32)gqr_varies(p) << q;
        else {
            k.kinds[q][0][v & 7]++, k.kinds[q][1][v >> 16 & 7]++;
            if (gqr_varies(p)) all_given.push_back({p, q, v});
            if (const u32 times = ++given[{q, v}]; times > k.usual[q].times) k.usual[q] = {v, times};
        }
    }
    usual_gqrs();
    for (u32 p = lo; p < hi && !full;) {
        if (flags[idx(p)] & SKIP) { p += 4; continue; }
        // (where nothing goes on from what's before: four instructions are fetched at a time, and what's come to by a jump has all four then)
        if (!X64 && ended) while ((uintptr_t)at & 15 && at < end) *at++ = NOP;
        u32 q = p + 4;
        while (q < hi && !(flags[idx(q)] & (LEAD | SKIP))) q += 4;
        block(p, q);
        if (const I i{word(q - 4)}; i.op() == 19 && i.x() == 16 && always(i) && !links(i)) usual_gqrs();  // (another function)
        p = q;
    }
    flush_cold(false);
    for (Door &d : doors) {
        const u32 p = lo + 4 * d.block;
        d.at = here();
        if (HARDWARE) {
            e(ls(true, 2, T0, CTX, OFF(msr)));
            const u32 is_on = here();
            e(tb(TBNZ, T0, 13)), e(movz(T1, 1)), e(ls(false, 2, T1, CTX, OFF(trap))), mov32(T0, p), b_stub(B_, stubs.leave);
            patch(is_on, here());
        }
        const State s = entry(d.block);
        if (apart() && s.one | s.two) {
            std::vector<u32> no;
            for (u32 f = 0; f < 32; f++) if ((s.one | s.two) >> f & 1) {
                if (host_fpr(f) >= 0) e(vmov(V2, host_fpr(f))); else fmem(true, f, V2, D2);
                b_stub(BL, stubs.floats[s.one >> f & 1][maybe_loaded(d.block) >> f & 1]), no.push_back(here()), e(X | CBNZ | T1);
            }
            const u32 yes = here();
            e(B_);
            for (u32 b : no) patch(b, here());
            e(movz(T1, 2)), e(ls(false, 2, T1, CTX, OFF(trap))), mov32(T0, p), b_stub(B_, stubs.leave);
            patch(yes, here());
        }
        make({0, 0, 0, s.one | s.two, maybe_loaded(d.block)});
        fixes.push_back({here(), p}), e(B_);
    }
    for (const Fix &f : fixes) patch(f.at, host[idx(f.to)]);
    return !full;
}

// ---- the fixed parts
void state(Tr &t, bool load, bool all) {  // the registers x0-x13 (and with all the rest), CTR, the cycles, the floating point ones
    auto &e = t;
    auto kept = [&](u32 g) { const int h = g < 32 ? host_gpr(g) : -1; return all || h < 14 ? h : -1; };
    for (u32 g = 0; g < 32; g++) {
        const int h = kept(g), h2 = kept(g + 1);
        const u32 off = OFF(gpr) + 4 * g;
        if (h >= 0 && h2 >= 0 && off <= 252) e.e(pair((u32)load << 22, h, h2, CTX, off)), g++;
        else if (h >= 0) e.e(ls(load, 2, h, CTX, off));
    }
    for (u32 f = 0; f < 32; f++) {
        const int h = host_fpr(f), h2 = f < 31 ? host_fpr(f + 1) : -1;
        const u32 off = OFF(fpr) + 16 * f;
        if (h >= 0 && h2 >= 0 && off <= 1008) e.e(0xAD000000 | (u32)load << 22 | off / 16 << 15 | (u32)h2 << 10 | CTX << 5 | (u32)h), f++;  // ldp, stp q
        else if (h >= 0) e.e(ls(load, Q, h, CTX, off));
    }
    if (all) e.e(ls(load, 2, CTR, CTX, OFF(ctr)));
    e.e(ls(load, 2, CYC, CTX, OFF(cycles)));
    e.e(load ? ldrx(RING, CTX, OFF(ring_at)) : strx(RING, CTX, OFF(ring_at)));
}
constexpr u32 push2(u32 a, u32 b) { return 0xA9BF0000 | b << 10 | SP << 5 | a; }  // stp xa, xb, [sp, #-16]!
constexpr u32 pop2(u32 a, u32 b) { return 0xA8C10000 | b << 10 | SP << 5 | a; }   // ldp xa, xb, [sp], #16
constexpr u32 movx(u32 d, u32 m) { return X | mov(d, m); }

[[maybe_unused]] void call(Tr &t, u32 field) { t.e(ldrx(T1, CTX, field)), t.e(BLR | T1 << 5); }
}  // namespace

void *(*g_code_direct)(u32 w, bool &floats);
void code_init(Code &k, u8 *rw, u8 *rx, u32 cap) {
    k.rw = rw, k.rx = rx, k.cap = cap, k.size = 0;
    for (auto &u : k.usual) u = {};
    k.varies = 0, memset(k.kinds, 0, sizeof k.kinds);
    if (k.pages) for (u32 p = 0; p < 1u << 18; p++) if (k.pages[p] != k.none) free(k.pages[p]);
    if (!k.pages) {
        k.none = (u32 *)calloc(1024, 4);
        k.pages = (u32 **)malloc(sizeof(u32 *) << 18);
        // 4 KB of calls at an even multiple of them, so that a bit cleared goes round; the place before them is never a call's
        // (not a static one aligned so: that leaves a gap before the program's zeroed memory, whose end an emulator then doesn't map)
        u8 *const room = (u8 *)calloc(1, 3 * 8192);
        k.ring = (u64 *)(((uintptr_t)room + 8191) & ~(uintptr_t)8191) + 1024, k.ring[-2] = ~0ull;
    }
    for (u32 p = 0; p < 1u << 18; p++) k.pages[p] = k.none;
    k.units.clear(), k.in_page.clear(), k.sites.clear(), k.left.clear(), k.rooms.clear(), k.ahead.clear(), k.waiting.clear();
    memset(k.ring, 0xFF, 4096);
    Tr t{k, nullptr, 0, 0, 0, nullptr, nullptr, nullptr};
    t.begin(0);
    auto place = [&] { return t.here() * 4; };
#ifdef __x86_64__
    const auto leaves = [&] { t.e(x64::LEAVE); };
    const auto enters = [&] { t.e(x64::ENTER); };
    const auto rares = [&](bool last) { t.e(last ? x64::CALL_LAST : x64::CALL_RARE); };
#else
    auto host_regs = [&](bool load) {
        for (u32 r = 19; r < 29; r += 2) t.e(pair8(false, load, r, r + 1, SP, 16 + (r - 19) * 8));
        for (u32 r = 8; r < 16; r += 2) t.e(pair8(true, load, r, r + 1, SP, 96 + (r - 8) * 8));
    };
    const auto leaves = [&] {
        host_regs(true);
        t.e(MSR_FPCR | ZR);
        t.e(0xA8CA7BFD);  // ldp x29, x30, [sp], #160
        t.e(RET);
    };
    const auto enters = [&] {
        t.e(0xA9B67BFD);  // stp x29, x30, [sp, #-160]!
        host_regs(false);
        t.e(movz(T0, 0x100, 1)), t.e(MSR_FPCR | T0);  // (FZ: see Tr::loaded)
        t.e(movx(CTX, 0));
        t.e(ldrx(MEM, CTX, OFF(mem))), t.e(ldrx(PAGES, CTX, OFF(pages))), t.e(ldrx(CODE, CTX, OFF(code)));
    };
    const auto rares = [&](bool) { t.e(movx(0, CTX)), t.e(mov(1, T1)), t.e(mov(2, T0)), call(t, OFF(rare)); };
#endif
    // back to C++, the guest's address in w16. It must be first: place 0 in the tables is this
    stubs.leave = place();
    t.e(ls(false, 2, T0, CTX, OFF(pc)));
    state(t, false, true);
    leaves();
    stubs.enter = place();
    enters();
    state(t, true, true);
    t.e(ls(true, 2, T0, CTX, OFF(pc)));
    t.jump_reg(BR);
    // a return, to w16, that isn't the last call's: what the ring has is forgotten
    stubs.lost = place();
    t.e(ldrx(RING, CTX, OFF(ring)));
    t.jump_reg(RET);
    // a rare instruction, w17, at w16: all the registers go through Cpu
    stubs.rare = place();
    t.e(push2(14, 15)), t.e(push2(T2, T2));
    state(t, false, true);
    rares(false);
    state(t, true, true);
    t.e(pop2(T2, 14)), t.e(pop2(14, 15)), t.e(RET);
    // The locked cache's DMA, DMAL's new value in w17: programs that work on it a few hundred bytes at a time do this as often. DMAU has the memory's
    // address and the length, in lines (none is 128), DMAL the cache's, the length's last two bits, the way (16: to the cache) and whether it's to start (2)
    stubs.locked = place();
    if (HARDWARE) {
        t.e(logic_imm(AND, T0, T1, ~2u)), t.e(ls(false, 2, T0, CTX, OFF(spr) + 4 * SPR_DMAL));
        const u32 go = t.here();
        t.e(tb(TBNZ, T1, 1)), t.e(RET), t.patch(go, t.here());
        t.e(ls(true, 2, T0, CTX, OFF(spr) + 4 * SPR_DMAU));
        t.e(ubfx(14, T1, 2, 2)), t.e(bfi(14, T0, 2, 5)), t.e(add_imm(SUB, 14, 14, 1)), t.e(logic_imm(AND, 14, 14, 127));
        t.e(logic_imm(AND, T0, T0, PHYS & ~31u)), t.e(X | dp(ADD, T0, MEM, T0));
        t.e(logic_imm(AND, 15, T1, PHYS & ~31u)), t.e(X | dp(ADD, 15, MEM, 15));
        const u32 way = t.here();
        t.e(tb(TBNZ, T1, 4));
        for (const bool load : {false, true}) {
            // (what's loaded is a piece of something long, as a rule: the next one, as long as this one, is asked for while the program works with this one)
            if (load) t.patch(way, t.here()), t.e(shift_imm(LSL, T1, 14, 5)), t.e(add_imm(ADD, T1, T1, 32));
            const u32 again = t.here(), from = load ? T0 : 15, to = load ? 15 : T0;
            t.e(0xACC10000 | V1 << 10 | from << 5 | V0), t.e(0xAC810000 | V1 << 10 | to << 5 | V0);  // ldp, stp q26, q27, [], #32
            if (load) t.e(0xF8A06800 | T1 << 16 | T0 << 5);  // prfm pldl1keep, [x16, x17]
            t.e(add_imm(SUBS, 14, 14, 1)), t.e(BCOND | PL), t.patch(t.here() - 1, again), t.e(RET);
        }
    }
    // a function of the host's, in x17: the program's registers that are in those it may change go through Cpu, and of the floating point ones that a function
    // may change (f0 to f13) nothing's kept, unless it has to do with them
    for (u32 f = 0; f < 2 && !HARDWARE; f++) {
        stubs.direct[f] = place();
        t.e(push2(T2, RING));
        for (const bool load : {false, true}) {
            for (u32 g = 0; g < 32; g++) if (const int h = host_gpr(g), h2 = g < 31 ? host_gpr(g + 1) : -1; h >= 0 && h < 14) {
                if (h2 >= 0 && h2 < 14) t.e(pair((u32)load << 22, h, h2, CTX, OFF(gpr) + 4 * g)), g++;
                else t.e(ls(load, 2, h, CTX, OFF(gpr) + 4 * g));
            }
            for (u32 r = f ? 0 : 14; r < 32; r++) if (host_fpr(r) >= 0) t.e(0xAD000000 | (u32)load << 22 | (OFF(fpr) + 16 * r) / 16 << 15 | (u32)host_fpr(r + 1) << 10 | CTX << 5 | (u32)host_fpr(r)), r++;  // ldp, stp q
            if (!load) t.e(ls(false, 2, CYC, CTX, OFF(cycles))), t.e(movx(0, CTX)), t.e(BLR | T1 << 5);
        }
        t.e(pop2(T2, RING)), t.e(RET);
    }
    stubs.rare_leave = place();
    state(t, false, true);
    rares(true);
    // (it may have ended the slice, and has set pc: everything is already in Cpu)
    leaves();
    // whether v28, two doubles, is floats and nothing more: two, or one that's both halves. (w17: 0 if it is)
    for (u32 same = 0; same < 2 && HARDWARE; same++) for (const bool as_is : {false, true}) {
        stubs.floats[same][as_is] = place();
        std::vector<u32> no;
        const auto differ = [&](bool last) { t.e(X | dp(EOR, T1, T0, T1)); if (!last) no.push_back(t.here()), t.e(X | CBNZ | T1); };
        const auto halves = [&](u32 v) { t.e(rr(FMOV_XD, T0, V2)), t.e(rr(FMOV_XD, T1, v)); };
        if (same) t.e(ins_d(V1, 0, V2, 1)), halves(V1), differ(false);
        if (as_is) t.narrow(V0, V2); else t.e(rr(FCVTN, V0, V2));
        t.widen(V0, V0, as_is);
        halves(V0), differ(same);
        if (!same) t.e(ins_d(V0, 0, V0, 1)), t.e(ins_d(V1, 0, V2, 1)), t.e(rr(FMOV_XD, T0, V1)), t.e(rr(FMOV_XD, T1, V0)), differ(true);
        for (u32 b : no) t.patch(b, t.here());
        t.e(RET);
    }
    // hardware registers: the address in w16, a value in x17. And memory: an access that found hardware once comes here for good, and it may be a routine that
    // copies anything anywhere
    const auto in_memory = [&](u32 with, auto &&then) {  // (MEM1, and MEM2)
        t.e(ubfx(with, T0, 25, 5));
        const u32 one = t.here();
        t.e(CBZ | with), t.e(logic_imm(AND, with, with, ~1u)), t.e(add_imm(SUBS, ZR, with, 0x10000000 >> 25));
        const u32 no = t.here();
        t.e(BCOND | NE), t.patch(one, t.here());
        t.e(logic_imm(AND, with, T0, PHYS)), then(), t.patch(no, t.here());
    };
    for (u32 s = 0; s < 4; s++) {
        stubs.read[s] = place();
        const auto turned = [&](u32 r) { if (s) t.e(rr(s == 3 ? REVX : s == 2 ? REV : REV16, r, r)); };
        if (HARDWARE) {  // (and a program's window, which is memory: Cpu::window)
            in_memory(T1, [&] { t.e(ls_idx(true, s, T0, MEM, T1)), turned(T0), t.e(RET); });
            t.e(shift_imm(LSR, T1, T0, 25)), t.e(add_imm(SUBS, ZR, T1, WINDOW >> 25));
            const u32 other = t.here();
            t.e(BCOND | NE), t.e(ldrx(T1, CTX, OFF(window)));
            const u32 none = t.here();
            t.e(X | CBZ | T1), t.e(ubfx(T0, T0, 0, 25)), t.e(X | dp(ADD, T1, T1, T0)), t.e(ls(true, s, T0, T1, 0));
            turned(T0), t.e(RET), t.patch(other, t.here()), t.patch(none, t.here());
        }
        t.e(push2(14, 15)), t.e(push2(T2, T2));
        state(t, false, X64);
#ifdef __x86_64__
        t.e(x64::CALL_READ | s);
#else
        if (s == 3) {
            t.e(movx(0, CTX)), t.e(mov(1, T0)), t.e(movz(2, 4)), t.e(push2(T0, T0)), call(t, OFF(read));
            t.e(pop2(1, 2)), t.e(push2(0, 0)), t.e(movx(0, CTX)), t.e(add_imm(ADD, 1, 1, 4)), t.e(movz(2, 4)), call(t, OFF(read));
            t.e(mov(0, 0)), t.e(pop2(1, 2)), t.e(X | dp(ORR, T0, 0, 1, LSL, 32));
        } else t.e(movx(0, CTX)), t.e(mov(1, T0)), t.e(movz(2, 1 << s)), call(t, OFF(read)), t.e(mov(T0, 0));
#endif
        state(t, true, X64);
        t.e(pop2(T2, 14)), t.e(pop2(14, 15)), t.e(RET);
    }
    for (u32 s = 0; s < 4; s++) {
        stubs.write[s] = place();
        const auto turned = [&] { if (s) t.e(rr(s == 3 ? REVX : s == 2 ? REV : REV16, T1, T1)); };
        if (HARDWARE) {  // (memory: a place that found something else once comes here for good, and it may be what writes everywhere)
            t.e(logic_imm(ANDS, ZR, T0, 0x0E000000));
            const u32 other = t.here();
            t.e(BCOND | NE);
            const u32 paged = t.here();
            t.e(tb(TBNZ, T0, PAGED_BIT)), t.e(logic_imm(AND, T0, T0, PHYS)), turned(), t.e(ls_idx(false, s, T1, MEM, T0)), t.e(RET);
            t.patch(other, t.here()), t.patch(paged, t.here());
        }
        // what's written most, the graphics FIFO, needs no call: Cpu::wgp is where it goes, and C++ empties it when the slice ends
        auto turn = [&] { t.e(logic_imm(EOR, T0, T0, 0x0C000000)), t.e(logic_imm(EOR, T0, T0, 0x8000)); };
        turn(), t.e(HARDWARE ? logic_imm(ANDS, ZR, T0, PHYS & ~31u) : dp(SUBS, ZR, T0, T0 + 1));  // (any of its 32 bytes is the same door)
        const u32 no = t.here();
        t.e(HARDWARE ? BCOND | NE : B_);
        t.e(ldrx(T0, CTX, OFF(wgp)));
        turned();
        t.e(ls_base(false, s) | (1u << s) << 12 | 1 << 10 | T0 << 5 | T1);  // str, [x16], #size
        t.e(strx(T0, CTX, OFF(wgp)));
        t.e(RET);
        t.patch(no, t.here());
        turn(), t.e(push2(14, 15));
        if (HARDWARE) {
            in_memory(14, [&] { turned(), t.e(ls_idx(false, s, T1, MEM, 14)), t.e(pop2(14, 15)), t.e(RET); });  // (MEM2 at its higher half, or above 32 MB)
            t.e(shift_imm(LSR, 14, T0, 25)), t.e(add_imm(SUBS, ZR, 14, WINDOW >> 25));
            const u32 other = t.here();
            t.e(BCOND | NE), t.e(ldrx(14, CTX, OFF(window)));
            const u32 none = t.here();
            t.e(X | CBZ | 14), t.e(ubfx(15, T0, 0, 25)), t.e(X | dp(ADD, 14, 14, 15));
            turned(), t.e(ls(false, s, T1, 14, 0)), t.e(pop2(14, 15)), t.e(RET), t.patch(other, t.here()), t.patch(none, t.here());
        }
        t.e(push2(T2, T2));
        state(t, false, X64);
#ifdef __x86_64__
        t.e(x64::CALL_WRITE | s);
#else
        t.e(movx(0, CTX)), t.e(mov(1, T0)), t.e(movx(2, T1)), t.e(movz(3, 1 << s)), call(t, OFF(write));
#endif
        state(t, true, X64);
        t.e(pop2(T2, 14)), t.e(pop2(14, 15)), t.e(RET);
    }
    // quantized pairs: the address in w16, the GQR in w17, the values in v26 as floats
    for (u32 one = 0; one < 2; one++) {
        auto skip = [&](u32 op) { t.e(op); return t.here() - 1; };
        // (straight between the memory and v26: 1, 2 or 4 bytes)
        const auto direct = [&](bool load, u32 lg) { t.e((lg == 2 ? 0xBD000000 : lg ? 0x7D000000 : 0x3D000000) | load << 22 | T0 << 5 | V0); };
        const auto floats = [&](bool load) {  // (they're looked for before coming; but for who thought them numbers)
            const u32 not_so = skip(tb(TBNZ, T1, load ? 18 : 2)), way = 0xBD000000 | !one << 30 | load << 22 | T0 << 5 | V0;
            if (HARDWARE) t.e(logic_imm(AND, T0, T0, PHYS));
            t.e(X | dp(ADD, T0, MEM, T0));
            if (load) t.e(way), t.e(rr(REV32_8B, V0, V0)); else t.e(rr(REV32_8B, V0, V0)), t.e(way);
            t.e(RET), t.patch(not_so, t.here());
        };
        stubs.psq_l[one] = place();
        floats(true);
        t.e(push2(14, 15));
        if (HARDWARE) t.e(logic_imm(AND, T0, T0, PHYS));
        t.e(X | dp(ADD, T0, MEM, T0));
        t.e(sbfx(14, T1, 24, 6)), t.e(movz(15, 127)), t.e(dp(SUB, 15, 15, 14)), t.e(shift_imm(LSL, 15, 15, 23)), t.e(rr(FMOV_SW, V1, 15));
        const u32 half = skip(tb(TBNZ, T1, 16));
        direct(true, one ? 0 : 1);
        const u32 s8_ = skip(tb(TBNZ, T1, 17));
        t.e(rr(USHLL_8H, V0, V0)), t.e(rr(USHLL_4S, V0, V0)), t.e(rr(UCVTF_2S, V0, V0));
        const u32 j1 = skip(B_);
        t.patch(s8_, t.here());
        t.e(rr(SSHLL_8H, V0, V0)), t.e(rr(SSHLL_4S, V0, V0)), t.e(rr(SCVTF_2S, V0, V0));
        const u32 j2 = skip(B_);
        t.patch(half, t.here());
        direct(true, one ? 1 : 2), t.e(rr(REV16_8B, V0, V0));
        const u32 s16_ = skip(tb(TBNZ, T1, 17));
        t.e(rr(USHLL_4S, V0, V0)), t.e(rr(UCVTF_2S, V0, V0));
        const u32 j3 = skip(B_);
        t.patch(s16_, t.here());
        t.e(rr(SSHLL_4S, V0, V0)), t.e(rr(SCVTF_2S, V0, V0));
        for (u32 j : {j1, j2, j3}) t.patch(j, t.here());
        t.e(rrr(FMUL_2S_E, V0, V0, V1)), t.e(pop2(14, 15)), t.e(RET);

        // Bytes without a sign or a scale, as what decodes pictures writes them, go apart. (The kind's two bits are put beside the scale, to look at once)
        // out: where the graphics FIFO goes on, if the address is its: w17 is 0 then
        for (u32 out = 0; out < (HARDWARE ? 2 : 1); out++) {
            (out ? stubs.psq_out : stubs.psq_st)[one] = place();
            const auto put = [&](u32 lg) {
                if (!out) return direct(false, lg);
                t.e(ls_base(false, F | lg) | (1u << lg) << 12 | 1 << 10 | T0 << 5 | V0);  // str, [x16], #size
                t.e(strx(T0, CTX, OFF(wgp))), t.e(movz(T1, 0));
            };
            if (out) {
                t.e(logic_imm(EOR, T0, T0, 0x0C000000)), t.e(logic_imm(EOR, T0, T0, 0x8000)), t.e(logic_imm(AND, T0, T0, PHYS & ~31u));
                const u32 its = skip(CBZ | T0);
                t.e(movz(T1, 1)), t.e(RET), t.patch(its, t.here());
                const u32 not_so = skip(tb(TBNZ, T1, 2));
                t.e(ldrx(T0, CTX, OFF(wgp))), t.e(rr(REV32_8B, V0, V0)), put(one ? 2 : 3), t.e(RET), t.patch(not_so, t.here());
                t.e(ldrx(T0, CTX, OFF(wgp)));
            } else {
                floats(false);
                if (HARDWARE) t.e(logic_imm(AND, T0, T0, PHYS));
                t.e(X | dp(ADD, T0, MEM, T0));
            }
            t.e(rr(FMOV_SW, V1, T1)), t.e(0x331A0400 | T1 << 5 | T1), t.e(0x53063400 | T1 << 5 | T1);  // bfi w17, w17, 6, 2; ubfx w17, w17, 6, 8
            const u32 other = skip(CBNZ | T1);
            t.e(rr(FCVTZS_2S, V0, V0)), t.e(rr(SQXTN_4H, V0, V0)), t.e(rr(SQXTUN_8B, V0, V0)), put(one ? 0 : 1), t.e(RET);
            t.patch(other, t.here()), t.e(rr(FMOV_WS, T1, V1));
            t.e(push2(14, 15));
            t.e(sbfx(14, T1, 8, 6)), t.e(add_imm(ADD, 15, 14, 127)), t.e(shift_imm(LSL, 15, 15, 23)), t.e(rr(FMOV_SW, V1, 15));
            t.e(rrr(FMUL_2S_E, V0, V0, V1)), t.e(rr(FCVTZS_2S, V0, V0));
            const u32 half2 = skip(tb(TBNZ, T1, 0));
            t.e(rr(SQXTN_4H, V0, V0));
            const u32 sg = skip(tb(TBNZ, T1, 1));
            t.e(rr(SQXTUN_8B, V0, V0));
            const u32 k1 = skip(B_);
            t.patch(sg, t.here()), t.e(rr(SQXTN_8B, V0, V0));
            t.patch(k1, t.here());
            put(one ? 0 : 1), t.e(pop2(14, 15)), t.e(RET);
            t.patch(half2, t.here());
            const u32 sg2 = skip(tb(TBNZ, T1, 1));
            t.e(rr(SQXTUN_4H, V0, V0));
            const u32 k2 = skip(B_);
            t.patch(sg2, t.here()), t.e(rr(SQXTN_4H, V0, V0));
            t.patch(k2, t.here());
            t.e(rr(REV16_8B, V0, V0)), put(one ? 1 : 2), t.e(pop2(14, 15)), t.e(RET);
        }
    }
    // The estimates, as step.cpp has them: of v26 in it. Nothing else changes but w16, w17 and v27
    {
        auto skip = [&](u32 op) { t.e(op); return t.here() - 1; };
        const auto ask = [&](u32 least, u32 most) {  // where to go if w17 isn't from `least` to `most`
            t.e(add_imm(SUB, 14, T1, least)), t.e(movz(15, most)), t.e(dp(SUB, 15, 15, T1)), t.e(dp(ORR, 14, 14, 15));
            return skip(tb(TBNZ, 14, 31));
        };
        // w14: where its line has gone down to, by the line's number in x14 and how far along it is, less one, in w15
        std::vector<std::pair<u32, bool>> tables;
        const auto line = [&](bool root) {
            t.e(X | dp(ADD, 14, CODE, 14, LSL, 2)), tables.push_back({t.here(), root}), t.e(NOP);
            t.e(add_imm(ADD, 15, 15, 1)), t.e(logic_imm(AND, T0, 14, root ? 2047 : 1023)), t.e(madd(15, 15, T0, ZR)), t.e(dp(SUB, 14, 14, 15));
        };
        stubs.root = place();
        t.e(push2(14, 15)), t.e(rr(FMOV_XD, T0, V0)), t.e(lsrx(T1, T0, 52));
        const u32 odd = ask(1, 0x7FE);
        t.e(lsrx(T0, T0, 32)), t.e(ubfx(14, T0, 16, 5)), t.e(ubfx(15, T0, 5, 11)), line(true);
        t.e(movz(15, 3068)), t.e(dp(SUB, T1, 15, T1)), t.e(shift_imm(LSR, T1, T1, 1));
        t.e(lslx(14, 14, 26)), t.e(lslx(T1, T1, 52)), t.e(X | dp(ORR, 14, 14, T1)), t.e(rr(FMOV_DX, V0, 14)), t.e(pop2(14, 15)), t.e(RET);
        t.patch(odd, t.here());
        t.e(rr(FSQRT | D, V0, V0)), t.e(0x1E2E1000 | D | V1), t.e(rrr(FDIV | D, V0, V1, V0)), t.e(pop2(14, 15)), t.e(RET);
        for (u32 f = 0; f < 2; f++) {  // one over a double, or over a float: a float
            stubs.one_over[f] = place();
            t.e(push2(14, 15));
            if (f) t.e(rr(FMOV_WS, T0, V0)), t.e(ubfx(T1, T0, 23, 8));
            else t.e(rr(FMOV_XD, T0, V0)), t.e(lsrx(T0, T0, 32)), t.e(ubfx(T1, T0, 20, 11));  // (its first 32 bits say all that's asked)
            const u32 odd = f ? ask(1, 252) : ask(895, 1148);
            t.e(movz(14, f ? 253 : 1149)), t.e(dp(SUB, T1, 14, T1)), t.e(ubfx(14, T0, f ? 18 : 15, 5)), t.e(ubfx(15, T0, f ? 8 : 5, 10));
            t.e(logic_imm(AND, T0, T0, 0x80000000)), t.e(dp(ADD, T1, T0, T1, LSL, 23)), line(false);
            t.e(dp(ADD, 14, T1, 14, LSR, 1)), t.e(rr(FMOV_SW, V0, 14)), t.e(pop2(14, 15)), t.e(RET);
            // nothing: no end; what's too small: the most there is; what has no end, or is too large: nothing
            t.patch(odd, t.here());
            std::vector<u32> over;
            const auto is = [&](u32 v) { t.e(movz(14, v >> 16, 1)), over.push_back(skip(B_)); };
            const u32 some = skip(CBNZ | T1);
            is(0x7F800000), t.patch(some, t.here());
            if (!f) {
                t.e(add_imm(SUB, 15, T1, 895));
                const u32 large = skip(tb(TBZ, 15, 31));
                t.e(movn(14, 0x8080, 1)), over.push_back(skip(B_)), t.patch(large, t.here());
            }
            t.e(movz(15, f ? 255 : 2047)), t.e(dp(SUB, 15, 15, T1));
            const u32 number = skip(CBNZ | 15);
            t.e(shift_imm(LSL, 14, T0, f ? 9 : 12));
            if (!f) t.e(rr(FMOV_WS, 15, V0)), t.e(dp(ORR, 14, 14, 15));  // (its other 32 bits)
            const u32 endless = skip(CBZ | 14);
            is(0x7FC00000), t.patch(number, t.here()), t.patch(endless, t.here()), t.e(movz(14, 0));
            for (u32 j : over) t.patch(j, t.here());
            t.e(logic_imm(AND, T0, T0, 0x80000000)), t.e(dp(ORR, 14, 14, T0)), t.e(rr(FMOV_SW, V0, 14)), t.e(pop2(14, 15)), t.e(RET);
        }
        const auto tell = [&] { for (const auto &[at, root] : tables) if (!t.full) t.start[at] = ls(true, 2, 14, 14, root ? stubs.roots : stubs.ones); };
#ifdef __x86_64__
        stubs.roots = x64::P_ROOTS, stubs.ones = x64::P_ONES, tell();
#else
        stubs.roots = place();
        for (u32 v : k_estimates.roots) t.e(v);
        stubs.ones = place();
        for (u32 v : k_estimates.ones) t.e(v);
        tell();
#endif
    }
    // what a pair is multiplied by, by its scale: to store it, to load it
#ifdef __x86_64__
    x64::constants(rw), stubs.scales[0] = x64::P_SCALES, stubs.scales[1] = x64::P_SCALES + 256;
    if (t.full || !t.lower(x64::P_END, cap, 0)) return;
    stub_at = t.where, stub_at[0] = 0, k.enter = stub_at[stubs.enter / 4], k.size = t.end_at + 15 & ~15u;
#else
    for (u32 load = 0; load < 2; load++) {
        stubs.scales[load] = place();
        for (u32 j = 0; j < 64; j++) t.e((u32)(127 + (load ? -1 : 1) * ((s32)(j << 26) >> 26)) << 23);
    }
    k.enter = stubs.enter;
    k.size = place();
#endif
    code_flush(k, 0, k.size);
}

constexpr u32 SITE = X64 ? 1 : 4;  // (Code::Site is in words, or in bytes where instructions aren't words)
static void sites_lock(Code &k, bool on) {  // (the Wii U: a fault on one processor while another one's code is made)
    if (on) while (__atomic_exchange_n(&k.sites_busy, 1, __ATOMIC_ACQUIRE)) {}
    else __atomic_store_n(&k.sites_busy, 0, __ATOMIC_RELEASE);
}
static void enter(Code &k, u32 pc, u32 host) {
    u32 *&page = k.pages[page_of(pc)];
    if (page == k.none) __atomic_store_n(&page, (u32 *)calloc(1024, 4), __ATOMIC_RELEASE);
    page[pc >> 2 & 1023] = host;
}
static bool put(Code &k, Tr &t, u32 at0, bool guess) {
    if constexpr (!HARDWARE) {  // other processors may find it as soon as it's in the pages: it has to be all there, and so do its faults
        sites_lock(k, true);
        k.sites.insert(k.sites.end(), t.sites.begin(), t.sites.end());
        sites_lock(k, false), t.sites.clear(), code_flush(k, at0, t.end_at - at0);
        std::atomic_thread_fence(std::memory_order_seq_cst);
    }
    std::vector<std::pair<u32, u32>> doors;
    const auto known = [&](u32 pc, u32 host) { if (guess) doors.push_back({pc, host}), k.waiting[pc] = k.units.size(); else enter(k, pc, host); };
    for (const Tr::Door &d : t.doors) t.host[d.block] = d.at;
    for (u32 p = t.lo; p < t.hi; p += 4) {
        const u32 n = t.idx(p);
        if (!(t.flags[n] & Tr::HARD) || t.flags[n] & Tr::SKIP) continue;
        known(p, t.place(at0, t.host[n]));
    }
    const u32 end = t.end_at;
    k.size = std::max(k.size, end);  // (one that was given its room before others came after it)
    for (u32 p = (t.lo & PHYS) >> 12; p <= ((t.hi - 1) & PHYS) >> 12; p++) k.in_page[p].push_back(k.units.size());
    k.units.push_back({t.lo, t.hi, at0, end - at0, {}, std::move(doors)});
    k.units.back().words.resize((t.hi - t.lo) / 4);
    memcpy(k.units.back().words.data(), t.mem + code_place(t.lo), t.hi - t.lo);
    // (they're looked for by halves: in order)
    const auto before = [](const Code::Site &s, u32 a) { return s.at < a; };
    const auto from = std::lower_bound(k.sites.begin(), k.sites.end(), at0 / SITE, before);
    const auto after = k.sites.erase(from, std::lower_bound(from, k.sites.end(), end / SITE, before));  // (those of what was there)
    k.sites.insert(after, t.sites.begin(), t.sites.end());
    if constexpr (HARDWARE) code_flush(k, at0, end - at0);
    return true;
}
static bool finish(Code &k, Tr &t, bool guess = false) {
    if (!t.run(t.entries_) || !t.finish(k.size, k.cap)) return LOG("[code] no room for the code of %08x to %08x\n", t.lo, t.hi), false;
    return put(k, t, k.size, guess);
}

bool translate(Code &k, const u8 *mem, u32 lo, u32 hi, const std::vector<u32> &entries, bool part) {
    const u32 n = (hi - lo) / 4;
    Tr t{k, mem, lo, hi, n, nullptr, nullptr, nullptr};
    t.begin(k.size);
    t.host.resize(n), t.flags.resize(n), t.live_cr.resize(n), t.live_ca.resize(n), t.live_fp.resize(n);
    t.entries_ = entries, t.part = part;
    return finish(k, t);
}

// (22 bytes for each instruction: it's 17 most times, and 21 in the worst that was seen)
static void a_room(Code &k, u32 at, u32 size) {  // (one with its neighbours)
    for (size_t j = 0; j < k.rooms.size();) {
        const Code::Room r = k.rooms[j];
        if (r.size && r.at + r.size != at && at + size != r.at) { j++; continue; }
        if (r.size) at = std::min(at, r.at), size += r.size;
        k.rooms.erase(k.rooms.begin() + j), j = 0;
    }
    if (size) k.rooms.push_back({at, size});
}
void code_settled(Code &k) {
    for (const Code::Room &r : k.left) a_room(k, r.at, r.size);
    k.left.clear();
}
bool whole_begin(Code &k, Whole &w, const u8 *mem, u32 lo, u32 hi) {
    w.lo = lo, w.hi = hi, w.at = k.size, w.room = ((hi - lo) / 4 * (X64 ? 48 : 22) + 4096) & ~15u, w.made = {};
    if (!HARDWARE) return false;
    Code::Room *best = nullptr;  // (the smallest that's enough)
    for (Code::Room &r : k.rooms) if (r.size >= w.room && (!best || r.size < best->size)) best = &r;
    if (!best && (u64)w.at + w.room > k.cap / 4 * 3) return false;
    if (best) w.at = best->at, best->at += w.room, best->size -= w.room;
    else k.size += w.room;
    w.mem = mem, w.from.assign(mem + code_place(lo), mem + code_place(lo) + (hi - lo));  // (it reads the memory itself, for it looks at what's called elsewhere too: this is to know that nothing changed)
    Code &o = w.of;
    o.rw = k.rw, o.rx = k.rx, o.size = w.at, o.cap = w.at + w.room, o.faults = k.faults, o.paged = k.paged, o.floats0 = k.floats0, o.varies = k.varies;
    std::copy(k.usual, k.usual + 8, o.usual), memcpy(o.kinds, k.kinds, sizeof k.kinds);
    return true;
}
void whole_make(Whole &w) {
    const u32 n = (w.hi - w.lo) / 4;
    Code &o = w.of;
    std::shared_ptr<Tr> t(new Tr{o, w.mem, w.lo, w.hi, n, nullptr, nullptr, nullptr});
    t->begin(o.size);
    t->host.resize(n), t->flags.resize(n), t->live_cr.resize(n), t->live_ca.resize(n), t->live_fp.resize(n);
    t->entries_ = w.entries, t->part = true;
    if (t->run(t->entries_) && t->finish(o.size, o.cap)) w.made = t;
}
bool whole_put(Code &k, Whole &w, bool wanted) {
    Tr *const t = (Tr *)w.made.get();
    const u32 used = t ? t->end_at - w.at : 0;
    const bool good = wanted && t && !memcmp(w.from.data(), w.mem + code_place(w.lo), w.hi - w.lo);
    const u32 keeps = good ? used + 15 & ~15u : 0;
    if (k.size == w.at + w.room) k.size = w.at + keeps;  // (nothing came after it: the rest of its room isn't lost)
    else a_room(k, w.at + keeps, w.room - keeps);
    if (!good) return false;
    k.guest_words += w.of.guest_words, k.rare_words += w.of.rare_words, k.varies |= w.of.varies;
    for (u32 q = 0; q < 8; q++) if (w.of.usual[q].times > k.usual[q].times) k.usual[q] = w.of.usual[q];
    for (u32 q = 0; q < 8; q++) for (u32 half = 0; half < 2; half++) for (u32 n = 0; n < 8; n++) k.kinds[q][half][n] = std::max(k.kinds[q][half][n], w.of.kinds[q][half][n]);
    return put(k, *t, w.at, false);
}

// guess: nobody has gone there yet, so what doesn't look like code is left alone
static bool piece_from(Code &k, const u8 *mem, u32 pc, bool guess) {
    constexpr u32 REACH = 0x8000;
    const u32 base = (pc & 0x0FFFFFFF) > REACH ? pc - REACH : pc & ~0x0FFFFFFFu, top = pc + REACH;
    std::vector<u8> seen((top - base) / 4);
    std::vector<u32> todo{pc};
    u32 lo = pc, hi = pc + 4, count = 0;
    // Code made while the program runs, whose calls are changed one by one the first time each is made (to go straight to a routine that didn't exist
    // before): all after each of them would be made again each time. The more it's changed, the less is taken at once
    const auto it = k.patched.find((pc & PHYS) >> 12);
    const u32 most = guess ? 512 : 4096 >> (it == k.patched.end() ? 0 : std::min(it->second, 4u));
    std::vector<u32> calls;
    while (!todo.empty() && count < most) {
        u32 p = todo.back();
        todo.pop_back();
        for (; p >= base && p < top && !seen[(p - base) / 4] && count < most; p += 4) {
            if (p != pc && (code_at(k, p) || (guess && k.waiting.contains(p)))) break;  // (it's translated already: jumped to)
            seen[(p - base) / 4] = 1, count++;
            lo = std::min(lo, p), hi = std::max(hi, p + 4);
            const I i{be32(mem + code_place(p))};
            if (is_branch(i)) {
                if (i.op() != 19) (links(i) ? calls : todo).push_back(target_of(i, p));
                if (always(i) && !links(i)) break;
            } else {
                const Effects x = effects(i);
                if (x.kind == BAD && guess) return true;
                if (x.kind == BAD || (x.kind == END_RARE && i.op() != 17)) break;
            }
        }
    }
    const u32 n = (hi - lo) / 4;
    Tr t{k, mem, lo, hi, n, nullptr, nullptr, nullptr};
    t.begin(k.size);
    t.host.resize(n), t.flags.resize(n), t.live_cr.resize(n), t.live_ca.resize(n), t.live_fp.resize(n);
    for (u32 j = 0; j < n; j++) if (!seen[(lo - base) / 4 + j]) t.flags[j] = Tr::SKIP;
    t.entries_ = {pc}, t.pieces = true;
    if (!finish(k, t, guess)) return false;
    if (k.ahead.size() < 4096) k.ahead.push_back(hi), k.ahead.insert(k.ahead.end(), calls.begin(), calls.end());
    return true;
}
void code_drop(Code &k, Code::Unit &u) {
    if (u.doors.empty()) code_forget(k, u.lo, u.hi);
    for (const auto &[pc, host] : u.doors) if (const auto w = k.waiting.find(pc); w != k.waiting.end() && &k.units[w->second] == &u) k.waiting.erase(w);
    if (HARDWARE && u.module && !u.words.empty()) k.left.push_back({u.host, u.host_size & ~15u});
    u.doors = {}, u.words = {};
}
// A piece that was made before it was needed is, if it was made from what's there now. It may have been from what was there before its part of the program
// was loaded: no console has seen that, as nothing ran it, so programs don't have to say that it changed
bool translate_apart(Code &k, const u8 *mem, u32 pc) {
    static u32 told = 0;
    if (told++ < 20) LOG("[code] %08x: one comes with other numbers than the rest do\n", pc);
    return piece_from(k, mem, pc, false);
}
bool translate_from(Code &k, const u8 *mem, u32 pc) {
    if (const auto w = k.waiting.find(pc); w != k.waiting.end()) {
        Code::Unit &u = k.units[w->second];
        if (!memcmp(u.words.data(), mem + code_place(u.lo), u.hi - u.lo)) {
            const auto doors = std::move(u.doors);
            u.doors = {};
            for (const auto &[at, host] : doors) {
                if (!code_at(k, at)) enter(k, at, host);
                if (const auto o = k.waiting.find(at); o != k.waiting.end() && &k.units[o->second] == &u) k.waiting.erase(o);
            }
            return true;
        }
        static u32 told = 0;
        if (told++ < 5) LOG("[code] %08x to %08x was translated too early: it's something else now\n", u.lo, u.hi);
        code_drop(k, u);
    }
    return piece_from(k, mem, pc, false);
}

// A part of a program that's loaded while it runs is code from its beginning to its end: what follows a piece of it will be needed too, sooner or later, and
// then all of it in the same field
bool translate_ahead(Code &k, const u8 *mem, bool (*there)(const void *, u32, u32), const void *of) {
    if (k.size > k.cap / 8 * 5) return false;  // (the rest is for what's needed)
    for (u32 tries = 0; !k.ahead.empty() && tries < 64; tries++) {
        u32 pc = k.ahead.front();
        k.ahead.pop_front();
        if (pc & 3 || !there(of, pc, 0x9000) || k.patched.contains((pc & PHYS) >> 12) || code_at(k, pc) || k.waiting.contains(pc)) continue;
        // (inside another piece: from its end on, if it isn't a call to its middle)
        const auto here = k.in_page.find((pc & PHYS) >> 12);
        bool inside = false;
        if (here != k.in_page.end()) for (const u32 j : here->second) {
            const Code::Unit &u = k.units[j];
            if (u.words.empty() || pc < u.lo || pc >= u.hi) continue;
            if (u.hi - u.lo <= 1 << 20) k.ahead.push_front(u.hi);
            inside = true;
            break;
        }
        if (inside) continue;
        for (u32 n = 0; n < 8 && !be32(mem + code_place(pc)); n++) pc += 4;  // (the next function may begin at a line's start)
        if (code_at(k, pc) || !be32(mem + code_place(pc))) continue;
        const u32 before = k.size;
        if (!piece_from(k, mem, pc, true)) return false;
        if (k.size != before) return true;
    }
    return !k.ahead.empty();
}

void code_forget(Code &k, u32 lo, u32 hi) {
    memset(k.ring, 0xFF, 4096);
    for (u32 p = lo & ~3u; p < hi; p += 4) {
        u32 *page = k.pages[page_of(p)];
        if (page == k.none) { p = (p | 0xFFF) - 3; continue; }
        page[p >> 2 & 1023] = 0;
    }
}

// (called with the program stopped anywhere in the code: nothing here may use the floating point registers)
#ifdef __aarch64__
__attribute__((target("general-regs-only")))
#endif
u64 code_fault(Code &k, u64 pc) {
    const u64 off = pc - (u64)k.rx;
    if (off >= (HARDWARE ? k.size : k.cap)) return 0;
    const struct Locked { Code &k; ~Locked() { if constexpr (!HARDWARE) sites_lock(k, false); } } locked{k};
    if constexpr (!HARDWARE) sites_lock(k, true);
    const Code::Site *a = k.sites.data(), *const end = a + k.sites.size();
    const u32 at = (u32)(off / SITE);
    for (size_t n = end - a; n > 1;) {  // the last one not after it
        const size_t half = n / 2;
        if (a[half].at <= at) a += half, n -= half;
        else n = half;
    }
#ifdef __x86_64__
    if (a == end || a->at != at) return pc + x64::size_of(k.rw + off);
    const u32 d = a->away - (at + 5);
    k.rw[at] = 0xE9, memcpy(k.rw + at + 1, &d, 4), k.sites_away++;  // jmp
#else
    if (a == end || a->at != at) return pc + 4;  // an address nothing answers, used as programs don't: left undone
    ((u32 *)k.rw)[at] = B_ | ((a->away - at) & 0x03FFFFFF), k.sites_away++;
    code_flush(k, (u32)off, 4);
#endif
    return pc;
}
