// The same code for a PC: translate.cpp makes AArch64 words, and here each becomes what does the same in an x86-64 processor (one with AVX2,
// BMI2 and FMA: all since 2013 or so). Only translate.cpp includes it. All that's known about PowerPC stays there, once; and what a PC gets is
// the consoles' to the last bit, so that both can play together.
//
//   rbp  Cpu, 128 bytes further: most of what's used is a byte away    rbx  the guest's memory
//   r8 r9 r10  x16 x17 x30, the temporaries                            rax rcx xmm0 xmm1  this file's own
//   rdx r12 rsi rdi r11 r13 r14 r15  r0 r1 r3-r6 r31 r30               xmm2-xmm7  v26-v31      xmm8-xmm15  f0-f7
//
// The rest of the AArch64 ones are where Cpu has them: x86-64 has half the registers, but reads and writes such a place nearly for free.
#pragma once
#include <vector>

#include "a64.h"
#include "estimates.h"
#include "translate.h"

namespace x64 {

// Words that are no AArch64 instruction, for what has to be done another way here (code_init's and access_code's)
constexpr u32 ENTER = 0x00010000, LEAVE = 0x00010001;           // from C++ and back to it: what it wants kept
constexpr u32 CALL_RARE = 0x00010010, CALL_LAST = 0x00010011, CALL_READ = 0x00010020, CALL_WRITE = 0x00010030;  // (+ the size of what's read or written: 0 to 3)
constexpr u32 FURTHER = 0x00020000;                              // (+ 16 bits, signed) the next access is so many bytes further
constexpr u32 ORIGIN = 1 << 20;  // the word a unit is thought to start at: the fixed parts are before

enum R : int { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
constexpr int BIAS = 128;

// Where the constants are: right after the first instruction, a jump to the first of the fixed parts
enum Pool : u32 {
    P_SCALES = 16, P_ABS_S = P_SCALES + 512, P_NEG_S = P_ABS_S + 16, P_ABS_D = P_NEG_S + 16, P_NEG_D = P_ABS_D + 16, P_ONE_S = P_NEG_D + 16, P_ONE_D = P_ONE_S + 16,
    P_REV32 = P_ONE_D + 16, P_REV64 = P_REV32 + 16, P_REV16 = P_REV64 + 16, P_MAX_D = P_REV16 + 16, P_MAX_S = P_MAX_D + 16,
    P_ZERO = P_MAX_S + 16, P_MODE = P_ZERO + 16, P_ROOTS = P_MODE + 16, P_ONES = P_ROOTS + 128, P_END = P_ONES + 128,
};

struct M {  // a register, or a place in memory
    int r = -1, b = -1, x = -1, s = 0;
    s32 d = 0;
    u32 pool = 0;
};
inline M reg(int r) { M m; m.r = r; return m; }
inline M at(int b, s32 d = 0) { M m; m.b = b, m.d = d; return m; }
inline M at(int b, int x, int s, s32 d) { M m; m.b = b, m.x = x, m.s = s, m.d = d; return m; }
inline M pool(u32 p) { M m; m.pool = p; return m; }
inline M ctx(size_t off) { return at(RBP, (s32)off - BIAS); }

enum Cc : u8 { O, NO, B, AE, E, NE_, BE, A, S, NS, P, NP, L, GE_, LE_, G, NEVER = 16, ALWAYS };

struct Lower {
    u8 *base;            // the code's memory
    u8 *p, *end;         // the next byte of code
    const u32 *w;        // the words
    u32 n;
    u32 origin;          // ORIGIN, or 0 for the fixed parts themselves
    const std::vector<u32> &stub_at;  // where each word of those is
    std::vector<u32> where;           // where each word's code is, from `base` on
    const Code::Site *site; u32 sites; // the words that read or write the guest's memory and may turn out not to, in their order
    std::vector<u32> access;          // where the instruction that does it is, for each of those
    std::vector<u8> live;             // whether the flags are needed after each word
    struct Fix { u32 pos, word; };    // a distance to be put in: its four bytes, and the word it's to
    std::vector<Fix> fixes;
    u32 rough = 0;                    // words done the slow way, for the tests
    u32 bad = 0;                      // and those not known: none

    u32 next = 0;        // of the sites
    u32 i = 0;           // the word
    s32 further = 0;
    enum Kind : u8 { K_NONE, K_SUB, K_ADD, K_LOGIC, K_FLOAT } kind = K_NONE;  // what the flags are of. (K_SUB: the carry is the other way round here)
    struct { u32 a, b; bool dbl, zero; int order; } fc{};  // a comparison of floats: made only when it's asked for, and the way round it's asked for
    bool keep = false, pushed = false;

    // ---- bytes
    void b1(u32 v) { *p++ = (u8)v; }
    void b4(u32 v) { memcpy(p, &v, 4), p += 4; }
    void b8(u64 v) { memcpy(p, &v, 8), p += 8; }
    void modrm(int r, const M &m, u32 after) {
        r = (r & 7) << 3;
        if (m.r >= 0) return b1(0xC0 | r | (m.r & 7));
        if (m.pool) return b1(5 | r), b4((u32)((s64)m.pool - (s64)(p + 4 + after - base)));
        if (m.b < 0) return b1(r | 4), b1(m.s << 6 | (m.x & 7) << 3 | 5), b4(m.d);
        const int size = !m.d && (m.b & 7) != 5 ? 0 : m.d >= -128 && m.d < 128 ? 0x40 : 0x80;
        if (m.x >= 0 || (m.b & 7) == 4) b1(size | r | 4), b1(m.s << 6 | (m.x >= 0 ? m.x & 7 : 4) << 3 | (m.b & 7));
        else b1(size | r | (m.b & 7));
        if (size == 0x40) b1(m.d);
        else if (size) b4(m.d);
    }
    static int hi(int r) { return r >= 0 && r & 8 ? 1 : 0; }
    // an instruction of the plain registers. `map`: 0 one byte, 1 with 0F, 2 with 0F 38
    void op(u32 pp, u32 map, u32 code, bool wide, int r, const M &m, u32 after = 0, bool bytes = false) {
        if (pp) b1(pp == 1 ? 0x66 : pp == 2 ? 0xF3 : 0xF2);
        const u32 rex = 0x40 | wide << 3 | hi(r) << 2 | hi(m.x) << 1 | hi(m.r >= 0 ? m.r : m.b);
        if (rex != 0x40 || (bytes && (r >= 4 || m.r >= 4))) b1(rex);
        if (map) b1(0x0F);
        if (map == 2) b1(0x38);
        b1(code), modrm(r, m, after);
    }
    // one with three operands: d = v op m
    void v3(u32 pp, u32 map, u32 code, bool wide, int d, int v, const M &m, u32 after = 0) {
        const int x = hi(m.x), b = hi(m.r >= 0 ? m.r : m.b);
        if (map == 1 && !wide && !x && !b) b1(0xC5), b1(!hi(d) << 7 | (~v & 15) << 3 | pp);
        else b1(0xC4), b1(!hi(d) << 7 | !x << 6 | !b << 5 | map), b1(wide << 7 | (~v & 15) << 3 | pp);
        b1(code), modrm(d, m, after);
    }

    // ---- where the AArch64 registers are
    static constexpr int gp[32] = {RDX, R12, RSI, RDI, R11, R13, -1, -1, -1, -1, -1, -1, -1, R14, -1, -1, R8, R9, -1, R15, -1, -1, -1, -1, -1, -1, -1, -1, RBX, RBP, R10, -1};
    static bool wide_home(u32 a) { return a == 14 || a == 15 || a == 18 || a == 26 || a == 27; }
    static M home(u32 a) {
        switch (a) {
            case 0: case 1: return ctx(offsetof(Cpu, gpr) + 4 * a);
            case 13: return ctx(offsetof(Cpu, gpr) + 4 * 31);
            case 14: case 15: return ctx(offsetof(Cpu, room) + 8 * (a - 14));
            case 18: return ctx(offsetof(Cpu, ring_at));
            case 24: return ctx(offsetof(Cpu, ctr));
            case 25: return ctx(offsetof(Cpu, cycles));
            case 26: return ctx(offsetof(Cpu, code));
            case 27: return ctx(offsetof(Cpu, pages));
        }
        return ctx(offsetof(Cpu, gpr) + 4 * (a < 13 ? a + 1 : 30 - (a - 19)));
    }
    static M rm(u32 a) { return gp[a] >= 0 ? reg(gp[a]) : home(a); }  // (to be read as 32 bits)
    M rm(u32 a, bool wide, int t) { return wide && gp[a] < 0 && !wide_home(a) ? reg(get(a, t)) : rm(a); }
    static int xm(u32 v) { return v >= 26 ? (int)v - 24 : v < 8 ? (int)v + 8 : -1; }
    static M vhome(u32 v) { return ctx(offsetof(Cpu, fpr) + 16 * (v < 16 ? v : 31 - (v - 16))); }
    static M vm(u32 v) { return xm(v) >= 0 ? reg(xm(v)) : vhome(v); }

    void mov(int d, const M &m, bool wide = false) {
        if (m.r == d && wide) return;
        op(0, 0, 0x8B, wide, d, m);
    }
    void mov_to(const M &m, int r, bool wide) { op(0, 0, 0x89, wide, r, m); }
    void imm(int d, u64 v) {
        if (v == (u32)v) { if (hi(d)) b1(0x41); b1(0xB8 | (d & 7)), b4((u32)v); }  // (not a xor, which would change the flags)
        else if ((s64)v == (s32)v) op(0, 0, 0xC7, true, 0, reg(d), 4), b4((u32)v);
        else b1(0x48 | hi(d)), b1(0xB8 | (d & 7)), b8(v);
    }
    // an AArch64 register to read: where it is, or t with what it has
    int get(u32 a, int t, bool wide = false) {
        if (a == 31) return imm(t, 0), t;
        if (gp[a] >= 0) {
            if (a == 29) return op(0, 0, 0x8D, true, t, at(RBP, -BIAS)), t;
            return gp[a];
        }
        return mov(t, home(a), wide_home(a) && wide), t;
    }
    void load(int t, u32 a, bool wide) {  // to that one
        if (a == 31) return imm(t, 0);
        const int r = get(a, t, wide);
        if (r != t) mov(t, reg(r), wide);
    }
    int dst(u32 a, int t) const { return a != 31 && gp[a] >= 0 ? gp[a] : t; }
    void put(u32 a, int r, bool wide = false) {  // (32 bits, that is, with nothing above)
        if (a == 31) return;
        if (gp[a] < 0) return mov_to(home(a), r, wide_home(a));
        if (gp[a] != r) mov(gp[a], reg(r), wide);
    }
    bool same(u32 a, u32 b_) const { return a == b_ && a != 31; }

    // The processor's flags are about to be changed by something that doesn't set the program's
    void clobber() {
        fc.order = -1;
        if (!keep || kind == K_FLOAT || pushed) return;
        pushed = true, rough++, b1(0x9C);  // pushfq
    }

    // ---- arithmetic. x: the processor's number for it (0 add, 1 or, 2 adc, 3 sbb, 4 and, 5 sub, 6 xor, 7 cmp)
    enum { X_ADD, X_OR, X_ADC, X_SBB, X_AND, X_SUB, X_XOR, X_CMP };
    void alu_imm(int x, const M &m, s32 v, bool wide) {
        if (v >= -128 && v < 128) return op(0, 0, 0x83, wide, x, m, 1), b1(v);
        if (m.r == RAX) { if (wide) b1(0x48); b1(x << 3 | 5), b4(v); return; }
        op(0, 0, 0x81, wide, x, m, 4), b4(v);
    }
    void alu(int x, int d, const M &m, bool wide) { op(0, 0, x << 3 | 3, wide, d, m); }
    void test(const M &m, int r, bool wide) { op(0, 0, 0x85, wide, r, m); }
    void shift(int x, int r, u32 by, bool wide) { if (by) op(0, 0, 0xC1, wide, x, reg(r), 1), b1(by); }  // (4 shl, 5 shr, 7 sar)
    void rorx(int d, const M &m, u32 by, bool wide) { v3(3, 3, 0xF0, wide, d, 0, m, 1), b1(by); }
    void lea(int d, const M &m, bool wide) { op(0, 0, 0x8D, wide, d, m); }

    // d = a op v
    void by_imm(int x, u32 d, u32 a, s32 v, bool wide, bool sets) {
        if (!sets) {
            if (x == X_ADD || x == X_SUB) {
                const s32 k = x == X_ADD ? v : -v;
                if (gp[d] < 0 && d == a && !keep) return clobber(), alu_imm(x, home(d), v, wide || wide_home(d));
                const int s = get(a, RAX, wide), t = dst(d, RAX);
                if (s == t && !keep) return clobber(), alu_imm(x, reg(t), v, wide), put(d, t, wide);
                return lea(t, at(s, k), wide), put(d, t, wide);
            }
            clobber();
        }
        if (d == 31) {
            if (x == X_AND) {
                if (gp[a] < 0) return op(0, 0, 0xF7, wide, 0, home(a), 4), b4(v);
                return op(0, 0, 0xF7, wide, 0, reg(gp[a]), 4), b4(v);
            }
            if (a == 31) return imm(RAX, 0), alu_imm(X_CMP, reg(RAX), v, wide);
            if (!v && gp[a] >= 0) return test(reg(gp[a]), gp[a], wide);
            return alu_imm(X_CMP, rm(a, wide, RAX), v, wide);
        }
        if (gp[d] < 0 && d == a && !wide) return alu_imm(x, home(d), v, false);
        const int t = dst(d, RAX);
        load(t, a, wide), alu_imm(x, reg(t), v, wide), put(d, t, wide);
    }
    // d = a op m, m something other than d or not
    void by_reg(int x, u32 d, u32 a, M m, bool wide, bool sets) {
        if (x == X_ADD && !sets && a != 31 && m.r >= 0) {
            const int s = get(a, RAX, wide), t = dst(d, RAX);
            if (s != t || keep) return lea(t, at(s, m.r, 0, 0), wide), put(d, t, wide);
        }
        if (!sets && !(x == X_OR && a == 31)) clobber();
        if (d == 31) {
            const int s = get(a, RAX, wide);
            return x == X_AND ? test(m, s, wide) : alu(X_CMP, s, m, wide);
        }
        if (gp[d] < 0 && d == a && m.r >= 0 && !wide) return op(0, 0, x << 3 | 1, false, m.r, home(d));
        const bool turns = x != X_SUB && x != X_SBB;
        int t = dst(d, RAX);
        if (m.r == t && turns && a != 31 && !(d == a)) return alu(x, t, rm(a, wide, RAX), wide), put(d, t, wide);
        if (m.r == t && !(gp[a] == t)) t = RAX;
        load(t, a, wide), alu(x, t, m, wide), put(d, t, wide);
    }
    // a register shifted, as an operand: rcx has it if it's shifted
    M operand(u32 m, u32 kind_, u32 by, bool wide) {
        if (!by) {
            if (m == 31) return imm(RCX, 0), reg(RCX);
            if (gp[m] < 0 && wide && !wide_home(m)) return get(m, RCX), reg(RCX);
            return m == 29 ? reg(get(m, RCX)) : rm(m);
        }
        clobber(), load(RCX, m, wide), shift(kind_ == a64::LSL ? 4 : kind_ == a64::LSR ? 5 : 7, RCX, by, wide);
        return reg(RCX);
    }

    static u64 ones(u32 n_) { return n_ >= 64 ? ~0ull : (1ull << n_) - 1; }
    static u64 bits_of(u32 v) {  // a logical constant
        const u32 r = v >> 16 & 63, s = v >> 10 & 63, big = v >> 22 & 1;
        u32 e = 64;
        if (!big) for (e = 32; e > 1 && s & e; e /= 2) {}
        const u32 m = e - 1, len = (s & m) + 1, by = r & m;
        u64 x = ones(len);
        if (by) x = (x >> by | x << (e - by)) & ones(e);
        for (; e < 64; e *= 2) x |= x << e;
        return x;
    }

    // ---- flags as conditions
    static Cc whole_cc(Kind k, u32 c) {
        static const Cc sub[14] = {E, NE_, AE, B, S, NS, O, NO, A, BE, GE_, L, G, LE_}, add[14] = {E, NE_, B, AE, S, NS, O, NO, NEVER, NEVER, GE_, L, G, LE_},
                        logic[14] = {E, NE_, NEVER, ALWAYS, S, NS, NEVER, ALWAYS, NEVER, ALWAYS, GE_, L, G, LE_};
        return (k == K_SUB ? sub : k == K_ADD ? add : logic)[c];
    }
    // Of floats: whether both ccs must be so, or one's enough; and which way round they're compared (2: any)
    struct Fcc { u8 order; Cc one, two; bool both; };
    static Fcc float_cc(u32 c) {
        switch (c) {
            case a64::EQ: return {2, E, NP, true};
            case a64::NE: return {2, NE_, P, false};
            case a64::HS: case a64::PL: return {1, BE, NEVER, false};
            case a64::LO: case a64::MI: return {1, A, NEVER, false};
            case a64::VS: return {2, P, NEVER, false};
            case a64::VC: return {2, NP, NEVER, false};
            case a64::HI: return {1, B, NEVER, false};
            case a64::LS: return {1, AE, NEVER, false};
            case a64::GE: return {0, AE, NEVER, false};
            case a64::LT: return {0, B, NEVER, false};
            case a64::GT: return {0, A, NEVER, false};
        }
        return {0, BE, NEVER, false};
    }
    Fcc asked(u32 c) {
        if (kind != K_FLOAT) return {2, whole_cc(kind, c), NEVER, false};
        const Fcc f = float_cc(c);
        if (fc.order < 0 || (f.order < 2 && fc.order != f.order)) {
            const int order = f.order == 1;
            const u32 a = order ? fc.b : fc.a, b_ = order ? fc.a : fc.b;
            const auto m = [&](u32 v, bool is_b) { return is_b && fc.zero ? pool(P_ZERO) : vm(v); };
            const M x = m(a, order), y = m(b_, !order);
            int r = x.r;
            if (r < 0) r = 0, v3(fc.dbl ? 3 : 2, 1, 0x10, false, 0, 0, x);
            v3(fc.dbl, 1, 0x2E, false, r, 0, y), fc.order = order;
        }
        return f;
    }
    void jcc(Cc c, u32 word) {
        if (c == NEVER) return;
        if (c == ALWAYS) return jump(word);
        if (const u8 *t = known(word)) {
            const s64 d = t - (p + 2);
            if (d >= -128) return b1(0x70 | c), b1((u32)d);
        }
        b1(0x0F), b1(0x80 | c), far(word);
    }
    const u8 *known(u32 word) const { return (s32)word < 0 ? base + stub_at[word + origin] : word <= i ? base + where[word] : nullptr; }
    void far(u32 word) {
        if (const u8 *t = known(word)) return b4((u32)(t - (p + 4)));
        fixes.push_back({(u32)(p - base), word}), b4(0);
    }
    void jump(u32 word) {
        if (const u8 *t = known(word)) if (const s64 d = t - (p + 2); d >= -128) return b1(0xEB), b1((u32)d);
        b1(0xE9), far(word);
    }
    void cmov(Cc c, int d, const M &m) { op(0, 1, 0x40 | c, false, d, m); }

    // ---- floating point
    void vmov(int d, const M &m) { if (m.r != d) v3(0, 1, 0x28, false, d, 0, m); }
    int vget(u32 v, int t) { return xm(v) >= 0 ? xm(v) : (vmov(t, vhome(v)), t); }
    int vdst(u32 v, int t) const { return xm(v) >= 0 ? xm(v) : t; }
    void vput(u32 v, int r) {
        if (kind == K_FLOAT && live[i] && (fc.a == v || (!fc.zero && fc.b == v))) bad++;  // (it's to be compared yet)
        if (xm(v) < 0) v3(0, 1, 0x29, false, r, 0, vhome(v));
        else vmov(xm(v), reg(r));
    }
    // d = a op b, whole registers or what the instruction takes of them
    void vop(u32 pp, u32 map, u32 code, bool wide, u32 d, u32 a, const M &b_) {
        const int t = vdst(d, 0);
        v3(pp, map, code, wide, t, vget(a, 1), b_), vput(d, t);
    }
    void vone(u32 pp, u32 map, u32 code, bool wide, u32 d, const M &m) { const int t = vdst(d, 0); v3(pp, map, code, wide, t, 0, m), vput(d, t); }
    static u32 scalar(bool dbl) { return dbl ? 3 : 2; }

    // ---- the guest's memory, Cpu and the stack
    M place(u32 base_, u32 index, s32 off, u32 by = 0) {  // (rax for what isn't in a register; rcx for a second one)
        const int x = index == 31 ? -1 : get(index, RCX, wide_home(index));
        off += further, further = 0;
        if (base_ == 29) return at(RBP, x, by, off - BIAS);
        return at(get(base_, RAX, true), x, by, off);
    }
    void mark() { access[next++] = (u32)(p - base); }  // (what's to be patched is this instruction, and it needs five bytes)
    void padded(const u8 *from) { while (p < from + 5) b1(0x90); }
    void ls(bool load, u32 size, bool fp, u32 t, u32 base_, const M &m) {  // size: 0 to 3, 4 for 16 bytes
        const bool guest = next < sites && site[next].at == i;
        const u8 *from;
        const auto begins = [&] { from = p; if (guest) mark(); };
        const auto ends = [&] { if (guest) padded(from); };
        if (fp) {
            if (!guest && size == 4 && xm(t) < 0 && m.b == RBP && m.d == vhome(t).d) return;  // (it's there)
            if (load) {
                const int d = vdst(t, 0);
                if (size < 2) return begins(), op(0, 1, size ? 0xB7 : 0xB6, false, RAX, m), ends(), v3(1, 1, 0x6E, false, d, 0, reg(RAX)), vput(t, d);
                begins(), size == 4 ? v3(0, 1, 0x10, false, d, 0, m) : size == 3 ? v3(3, 1, 0x10, false, d, 0, m) : v3(2, 1, 0x10, false, d, 0, m), ends(), vput(t, d);
            } else {
                const int s = vget(t, 0);
                begins();
                if (size < 2) v3(1, 3, size ? 0x15 : 0x14, false, s, 0, m, 1), b1(0);
                else size == 4 ? v3(0, 1, 0x11, false, s, 0, m) : size == 3 ? v3(3, 1, 0x11, false, s, 0, m) : v3(2, 1, 0x11, false, s, 0, m);
                ends();
            }
            return;
        }
        if (!guest && t != 31 && gp[t] < 0 && m.b == RBP && m.x < 0 && m.d == home(t).d) return;  // (it's there)
        if (load) {
            const int d = dst(t, RAX);
            begins(), size == 0 ? op(0, 1, 0xB6, false, d, m) : size == 1 ? op(0, 1, 0xB7, false, d, m) : op(0, 0, 0x8B, size == 3, d, m), ends(), put(t, d, size == 3);
        } else if (t == 31) {
            begins();
            if (size == 1) b1(0x66);
            op(0, 0, size ? 0xC7 : 0xC6, size == 3, 0, m, size == 0 ? 1 : size == 1 ? 2 : 4);
            for (u32 k = 0; k < (size == 0 ? 1u : size == 1 ? 2u : 4u); k++) b1(0);
            ends();
        } else {
            // (what's stored and where are in Cpu both: the place was worked out in rax, or rcx too)
            int s = gp[t];
            if (s < 0) {
                if (m.x == RCX) { lea(RAX, m, true); return mov(RCX, home(t), wide_home(t)), begins(), store(size, RCX, at(RAX)), ends(); }
                s = RCX, mov(s, home(t), wide_home(t) && size == 3);
            } else if (t == 29) s = get(t, RCX);
            begins(), store(size, s, m), ends();
        }
    }
    void store(u32 size, int s, const M &m) {
        size == 0 ? op(0, 0, 0x88, false, s, m, 0, true) : size == 1 ? op(1, 0, 0x89, false, s, m) : op(0, 0, 0x89, size == 3, s, m);
    }

    // ---- one word
    void word();
    void whole(u32 v);
    void memory(u32 v);
    void floats(u32 v);
    void branch(u32 v);
    void special(u32 v);
    void to_int(int d, u32 s, bool dbl, bool nearest);
    void call(size_t field, u32 room = 40);
    void look();
    bool run();
    static bool sets_flags(u32 v), uses_flags(u32 v);
};

inline bool Lower::sets_flags(u32 v) {
    const u32 g = v >> 24 & 0x1F;
    if (g == 0x0B || g == 0x11) return v >> 29 & 1;                                 // adds, subs
    if (g == 0x0A) return (v >> 29 & 3) == 3;                                       // ands, bics
    if ((v & 0x1F800000) == 0x12000000) return (v >> 29 & 3) == 3;
    if ((v & 0x1FE0FC00) == 0x1A000000) return v >> 29 & 1;                         // adcs, sbcs
    return (v & 0xFF20FC07) == 0x1E202000 || (v & 0xFF20FC1F) == 0x1E202008;        // fcmp
}
inline bool Lower::uses_flags(u32 v) {
    return (v & 0xFF000010) == a64::BCOND || (v & 0x1FE00000) == 0x1A800000 || (v & 0x1FE0FC00) == 0x1A000000 || (v & 0xFF200C00) == 0x1E200C00;
}
// Where the flags are still needed
inline void Lower::look() {
    live.assign(n + 1, 0);
    std::vector<u8> in(n + 1);
    for (int times = 0; times < 2; times++) {
        bool again = false;
        for (u32 k = n; k--;) {
            const u32 v = w[k];
            bool out = true;
            u32 to = ~0u;
            if ((v & 0x7C000000) == 0x14000000) out = v >> 31, to = k + ((s32)(v << 6) >> 6);
            else if ((v & 0xFF000010) == a64::BCOND || (v & 0x7E000000) == 0x34000000) to = k + ((s32)(v << 8) >> 13);
            else if ((v & 0x7E000000) == 0x36000000) to = k + ((s32)(v << 13) >> 18);
            else if ((v & 0xFE000000) == 0xD6000000) out = false;
            const bool after = (out && in[k + 1]) || (to < n && in[to]);
            live[k] = after;
            const bool before = uses_flags(v) || (after && !sets_flags(v));
            again |= before != in[k] && to != ~0u, in[k] = before;
        }
        if (!again) break;
    }
}

inline void Lower::word() {
    const u32 v = w[i];
    keep = live[i] && !sets_flags(v), pushed = false;
    if (!(v >> 18)) special(v);
    else switch (v >> 25 & 15) {
        case 8: case 9: case 5: case 13: whole(v); break;
        case 10: case 11: branch(v); break;
        case 4: case 6: case 12: case 14: memory(v); break;
        case 7: case 15: floats(v); break;
        default: bad++;
    }
    if (pushed) b1(0x9D);  // popfq
}

inline void Lower::whole(u32 v) {
    using namespace a64;
    const bool wide = v >> 31, sets = sets_flags(v);
    const u32 d = v & 31, a = v >> 5 & 31, m = v >> 16 & 31, W = wide ? 64 : 32;
    const u32 g = v >> 24 & 0x1F;
    if ((v & 0x9F000000) == ADR) {
        const int t = dst(d, RAX);
        b1(0x48 | hi(t) << 2), b1(0x8D), b1(5 | (t & 7) << 3), far(i + ((s32)(v << 8) >> 13));
        return put(d, t, true);
    }
    if (g == 0x11) {  // add, sub with a constant
        const u32 c = (v >> 10 & 0xFFF) << (v >> 22 & 1 ? 12 : 0);
        bool minus = v >> 30 & 1;
        if (sets && !minus && d == 31 && c) kind = K_SUB, by_imm(X_CMP, 31, a, -(s32)c, wide, true);  // (cmn: the same flags as of a comparison with its opposite)
        else {
            if (sets) kind = minus ? K_SUB : K_ADD;
            by_imm(minus ? X_SUB : X_ADD, d, a, (s32)c, wide, sets);
        }
        return;
    }
    if ((v & 0x1F800000) == 0x12000000) {  // and, orr, eor with a constant
        const u32 o = v >> 29 & 3;
        const u64 c = wide ? bits_of(v) : (u32)bits_of(v);
        if (o == 1 && a == 31) { const int t = dst(d, RAX); return imm(t, c), put(d, t, wide); }
        if (sets) kind = K_LOGIC;
        else if (o == 0 && (c == 0xFF || c == 0xFFFF) && a != 31) {
            const int t = dst(d, RAX);
            return op(0, 1, c == 0xFF ? 0xB6 : 0xB7, false, t, rm(a), 0, c == 0xFF), put(d, t);
        }
        const int x = o == 0 || o == 3 ? X_AND : o == 1 ? X_OR : X_XOR;
        if (!wide || (s64)c == (s32)c) return by_imm(x, d, a, (s32)c, wide, sets);
        return imm(RCX, c), by_reg(x, d, a, reg(RCX), true, sets);
    }
    if ((v & 0x1F800000) == 0x12800000) {  // movn, movz, movk
        const u32 o = v >> 29 & 3, by = (v >> 21 & 3) * 16;
        const u64 c = (u64)(v >> 5 & 0xFFFF) << by;
        const int t = dst(d, RAX);
        if (o == 3) {
            // (after a movz, as a rule; those are put together where they're seen)
            clobber(), load(t, d, wide);
            if (!wide || by < 16) alu_imm(X_AND, reg(t), (s32)~(0xFFFFu << by), wide), alu_imm(X_OR, reg(t), (s32)(u32)c, wide && !(c >> 31));
            else imm(RCX, ~(0xFFFFull << by)), alu(X_AND, t, reg(RCX), true), imm(RCX, c), alu(X_OR, t, reg(RCX), true);
            return put(d, t, wide);
        }
        u64 x = o ? c : ~c;
        if (!wide) x = (u32)x;
        // (and the rest of it, if it comes right after)
        while (i + 1 < n && (w[i + 1] & 0x7F80001F) == (0x72800000 | d) && !(w[i + 1] >> 31 && !wide) && !(!(w[i + 1] >> 31) && wide)) {
            const u32 q = w[i + 1], at_ = (q >> 21 & 3) * 16;
            x = (x & ~(0xFFFFull << at_)) | (u64)(q >> 5 & 0xFFFF) << at_;
            where[++i] = (u32)(p - base);
        }
        return imm(t, x), put(d, t, wide);
    }
    if ((v & 0x1F800000) == 0x13000000) {  // parts of a register
        const u32 r = v >> 16 & 63, s = v >> 10 & 63, o = v >> 29 & 3;
        const bool up = s < r;                          // the field goes up, W - r bits, or comes from bit r
        const u32 size = up ? s + 1 : s - r + 1, to = up ? W - r : 0;
        const int t = dst(d, RAX);
        if (o == 1) {  // into another
            clobber(), load(RCX, a, wide);
            if (!up) shift(5, RCX, r, wide);
            const u64 mask = ones(size) << to;
            if (up && size + to == W) shift(4, RCX, to, wide);
            else {
                if (!wide || size < 32) alu_imm(X_AND, reg(RCX), (s32)ones(size), wide && size < 32);
                if (up) shift(4, RCX, to, wide);
            }
            if (wide) return void(bad++);
            if (d != 31 && gp[d] < 0) return alu_imm(X_AND, home(d), (s32)~mask, false), op(0, 0, 0x09, false, RCX, home(d));
            alu_imm(X_AND, reg(t), (s32)~mask, false), alu(X_OR, t, reg(RCX), false);
            return put(d, t);
        }
        if (o == 0) {  // signed
            if (!r && s == 31 && wide) return op(0, 0, 0x63, true, t, a == 31 ? reg(get(a, RAX)) : rm(a)), put(d, t, true);
            if (!r && (s == 15 || s == 7) && a != 31) return op(0, 1, s == 15 ? 0xBF : 0xBE, wide, t, rm(a), 0, s == 7), put(d, t, wide);
            clobber(), load(t, a, wide);
            if (up) shift(4, t, W - 1 - s, wide), shift(7, t, W - 1 - s - to, wide);
            else shift(4, t, W - 1 - s, wide), shift(7, t, W - size, wide);
            return put(d, t, wide);
        }
        if (!up && !r && (size == 8 || size == 16) && a != 31) return op(0, 1, size == 8 ? 0xB6 : 0xB7, false, t, rm(a), 0, size == 8), put(d, t);
        if (up && size + to == W) {  // to the left
            if (!wide && t != RAX && a != 31 && gp[a] >= 0 && gp[a] != t && to <= 3) return lea(t, [&] { M q; q.x = gp[a], q.s = to, q.b = -1; return q; }(), false), put(d, t);
            return clobber(), load(t, a, wide), shift(4, t, to, wide), put(d, t, wide);
        }
        clobber(), load(t, a, wide);
        if (!up) {
            shift(5, t, r, wide);
            if (r + size < W) {
                if (size < 32) alu_imm(X_AND, reg(t), (s32)ones(size), false);
                else mov(t, reg(t));
            }
        } else {
            if (wide) return void(bad++);
            shift(4, t, to, false), alu_imm(X_AND, reg(t), (s32)(ones(size) << to), false);
        }
        return put(d, t, wide);
    }
    if ((v & 0x1F800000) == 0x13800000) {  // extr: of the same register twice, always
        if (a != m || a == 31) return void(bad++);
        const int t = dst(d, RAX);
        return rorx(t, rm(m), v >> 10 & 63, wide), put(d, t, wide);
    }
    if (g == 0x0B || g == 0x0A) {  // of two registers
        const u32 by = v >> 10 & 63, how = v >> 22 & 3;
        if (g == 0x0B) {
            if (sets) kind = v >> 30 & 1 ? K_SUB : K_ADD;
            // (the opposite of one)
            if (!sets && v >> 30 & 1 && a == 31 && !by) {
                clobber();
                if (d == m && gp[d] < 0) return op(0, 0, 0xF7, wide, 3, home(d));
                const int t = dst(d, RAX);
                return load(t, m, wide), op(0, 0, 0xF7, wide, 3, reg(t)), put(d, t, wide);
            }
            const M q = operand(m, how, by, wide);
            return by_reg(v >> 30 & 1 ? X_SUB : X_ADD, d, a, q, wide, sets);
        }
        const u32 o = v >> 29 & 3;
        const bool inv = v >> 21 & 1;
        if (o == 1 && a == 31 && !by) {  // mov, mvn
            const int t = dst(d, RAX);
            load(t, m, wide);
            if (!inv && m != 31 && t == gp[m] && !wide) mov(t, reg(t));
            if (inv) op(0, 0, 0xF7, wide, 2, reg(t));
            return put(d, t, wide);
        }
        if (sets) kind = K_LOGIC;
        if (inv) {
            if (by) return void(bad++);
            clobber(), load(RCX, m, wide), op(0, 0, 0xF7, wide, 2, reg(RCX));
            return by_reg(o == 1 ? X_OR : o == 2 ? X_XOR : X_AND, d, a, reg(RCX), wide, sets);
        }
        // (one with itself: seen in what makes a register's sign)
        const M q = operand(m, how, by, wide);
        return by_reg(o == 1 ? X_OR : o == 2 ? X_XOR : X_AND, d, a, q, wide, sets);
    }
    if ((v & 0x1FE0FC00) == 0x1A000000) {  // adcs, sbcs
        const bool minus = v >> 30 & 1;
        if (kind == K_SUB ? !minus : minus) b1(0xF5);  // cmc
        const M q = operand(m, 0, 0, wide);
        load(RAX, a, wide), alu(minus ? X_SBB : X_ADC, RAX, q, wide), put(d, RAX, wide);
        kind = minus ? K_SUB : K_ADD, fc.order = -1;
        return;
    }
    if ((v & 0x1FE00000) == 0x1A800000) {  // csel, csinc
        const u32 c = v >> 12 & 15;
        if (v >> 10 & 1) {
            if (a != 31 || m != 31 || wide) return void(bad++);
            const Fcc f = asked(c ^ 1);
            if (f.one == NEVER || f.one == ALWAYS || f.two != NEVER) return void(bad++);
            op(0, 1, 0x90 | f.one, false, 0, reg(RAX), 0, true);
            const int t = dst(d, RAX);
            return op(0, 1, 0xB6, false, t, reg(RAX), 0, true), put(d, t);
        }
        const Fcc f = asked(c);
        if (f.one == NEVER || f.one == ALWAYS || wide) return void(bad++);
        // rax: what it is if not
        const u32 yes = f.both ? m : a, no = f.both ? a : m;
        const auto take = [&](u32 x) { return x == 31 ? (imm(RCX, 0), reg(RCX)) : rm(x); };
        const M y = take(yes);
        load(RAX, no, false);
        cmov((Cc)(f.both ? f.one ^ 1 : f.one), RAX, y);
        if (f.two != NEVER) cmov((Cc)(f.both ? f.two ^ 1 : f.two), RAX, y);
        return put(d, RAX);
    }
    if ((v & 0x7FE00000) == 0x1AC00000) {  // shifts by a register, divisions
        const u32 o = v >> 10 & 63;
        const int t = dst(d, RAX);
        if (o >= 8 && o < 11) {
            const int by = get(m, RCX), s = get(a, RAX, wide);
            return v3(o == 8 ? 1 : o == 9 ? 3 : 2, 2, 0xF7, wide, t, by, reg(s)), put(d, t, wide);
        }
        if (o == 11) return clobber(), load(RCX, m, wide), load(RAX, a, wide), op(0, 0, 0xD3, wide, 1, reg(RAX)), put(d, RAX, wide);
        if (o == 2 || o == 3) {
            clobber(), load(RCX, m, wide), load(RAX, a, wide), b1(0x52);  // push rdx
            // (by zero it's zero there, and nothing is too much for it: here in 64 bits)
            test(reg(RCX), RCX, wide), b1(0x75), b1(4), b1(0x31), b1(0xC0), b1(0xEB);
            u8 *const over = p++;
            if (o == 2 || wide) {
                if (o == 3) return void(bad++);
                b1(0x31), b1(0xD2), op(0, 0, 0xF7, wide, 6, reg(RCX));
            } else op(0, 0, 0x63, true, RAX, reg(RAX)), op(0, 0, 0x63, true, RCX, reg(RCX)), b1(0x48), b1(0x99), op(0, 0, 0xF7, true, 7, reg(RCX));
            *over = (u8)(p - over - 1), b1(0x5A);  // pop rdx
            if (!wide) mov(RAX, reg(RAX));
            return put(d, RAX, wide);
        }
        return void(bad++);
    }
    if ((v & 0x7FFF0000) == 0x5AC00000) {
        const u32 o = v >> 10 & 63;
        const int t = dst(d, RAX);
        if (o == 4) return clobber(), op(2, 1, 0xBD, wide, t, a == 31 ? reg(get(a, RAX)) : rm(a)), put(d, t);  // lzcnt
        load(t, a, wide);
        if (wide) b1(0x48 | hi(t));
        else if (hi(t)) b1(0x41);
        b1(0x0F), b1(0xC8 | (t & 7));  // bswap
        if (o == 1) { if (wide) return void(bad++); rorx(t, reg(t), 16, false); }
        else if (o != (wide ? 3u : 2u)) bad++;
        return put(d, t, wide);
    }
    if ((v & 0x1F000000) == 0x1B000000) {  // products
        const u32 o = v >> 21 & 7, more = v >> 10 & 31;
        if (more != 31 || v >> 15 & 1) return void(bad++);
        clobber();
        const int t = dst(d, RAX);
        if (o == 0) {
            const int s = get(a, RAX, wide);
            return op(0, 1, 0xAF, wide, s == t || s == RAX ? s : (mov(RAX, reg(s), wide), RAX), operand(m, 0, 0, wide)), put(d, s == t || s == RAX ? s : RAX, wide);
        }
        const bool sgn = o == 1;
        if (!wide || (o != 1 && o != 5)) return void(bad++);
        const auto ext = [&](int r, u32 x) { sgn ? op(0, 0, 0x63, true, r, x == 31 ? reg(get(x, r)) : rm(x)) : mov(r, x == 31 ? reg(get(x, r)) : rm(x)); };
        return ext(RAX, a), ext(RCX, m), op(0, 1, 0xAF, true, RAX, reg(RCX)), put(d, RAX, true);
    }
    bad++;
}

inline void Lower::memory(u32 v) {
    const u32 t = v & 31, b_ = v >> 5 & 31;
    const bool fp = v >> 26 & 1;
    if ((v & 0x3A000000) == 0x28000000) {  // pairs
        const u32 how = v >> 23 & 3, t2 = v >> 10 & 31, o = v >> 30;
        const bool load_ = v >> 22 & 1;
        const u32 size = fp ? o + 2 : o ? 3 : 2;
        const s32 off = ((s32)(v << 10) >> 25) * (1 << size), step = 1 << size;
        if (b_ == 31) {  // the stack: as it's one of ours, by its own instructions
            const auto one = [&](u32 r) { const int x = get(r, RAX, true); if (hi(x)) b1(0x41); b1(0x50 | (x & 7)); };
            const auto back = [&](u32 r) { const int x = r == 31 ? (int)RAX : dst(r, RAX); if (hi(x)) b1(0x41); b1(0x58 | (x & 7)); put(r, x, true); };
            if (fp || size != 3 || (load_ ? how != 1 || off != 16 : how != 3 || off != -16)) return void(bad++);
            return load_ ? (back(t), back(t2)) : (one(t2), one(t));
        }
        const s32 first = how == 1 ? 0 : off;
        if (how == 2 && b_ == 29) return ls(load_, size, fp, t, b_, ctx(off)), ls(load_, size, fp, t2, b_, ctx(off + step));
        // (with a base that moves: the ring's, and the blocks that are copied)
        const int s = get(b_, RAX, true);
        if (s != RAX) mov(RAX, reg(s), true);
        if (!load_ && !fp && t != 31 && (gp[t] < 0 || gp[t2] < 0)) return void(bad++);
        const auto part = [&](u32 r, s32 at_) {
            if (load_ && !fp && gp[r] < 0) return void(bad++);
            ls(load_, size, fp, r, b_, at(RAX, at_));
        };
        part(t, first), part(t2, first + step);
        if (how != 2) lea(RAX, at(RAX, off), true), put(b_, RAX, true);
        return;
    }
    const u32 o = v >> 22 & 3;
    u32 size = v >> 30;
    if (fp && !size && o & 2) size = 4;
    if (!fp && size == 3 && o == 2) return;  // (prfm)
    const bool load_ = o & 1;
    if (!fp && o & 2) return void(bad++);
    if ((v & 0x3B000000) == 0x39000000) return ls(load_, size, fp, t, b_, place(b_, 31, (s32)(v >> 10 & 0xFFF) << size));
    if ((v & 0x3B200C00) == 0x38200800) return ls(load_, size, fp, t, b_, place(b_, v >> 16 & 31, 0, v >> 12 & 1 ? size : 0));
    if ((v & 0x3B200000) != 0x38000000) return void(bad++);
    const s32 off = (s32)(v << 11) >> 23;
    if (!(v >> 10 & 3)) return ls(load_, size, fp, t, b_, place(b_, 31, off));
    if ((v >> 10 & 3) != 1 || load_) return void(bad++);  // (one that moves its base after: the graphics FIFO's)
    ls(false, size, fp, t, b_, place(b_, 31, 0));
    if (gp[b_] >= 0) lea(gp[b_], at(gp[b_], off), true);
    else lea(RAX, at(RAX, off), true), mov_to(home(b_), RAX, true);  // (rax still has it)
}

// To a whole number, the nearest or towards zero: too much is the most there is. (What isn't a number is seen to by who asks)
inline void Lower::to_int(int d, u32 s, bool dbl, bool nearest) {
    M m = vm(s);
    if (!dbl) v3(2, 1, 0x5A, false, 0, 0, m), m = reg(0);
    else if (m.r < 0) v3(3, 1, 0x10, false, 0, 0, m), m = reg(0);
    v3(3, 1, 0x5D, false, 0, m.r, pool(P_MAX_D)), v3(3, 1, nearest ? 0x2D : 0x2C, false, d, 0, reg(0));
}

inline void Lower::floats(u32 v) {
    using namespace a64;
    const u32 d = v & 31, a = v >> 5 & 31, m = v >> 16 & 31;
    const bool dbl = v >> 22 & 1;
    if ((v & 0xFF000000) == 0x1F000000) {  // a product with one added
        const bool turned = v >> 21 & 1, minus = v >> 15 & 1;
        const u32 more = v >> 10 & 31;
        // a m + more; more - a m; - more - a m; a m - more
        const u32 how = !turned ? (minus ? 4 : 0) : minus ? 2 : 6;
        const int t = vdst(d, 0);
        if (t && t == xm(more)) return v3(1, 2, 0xB9 + how, dbl, t, vget(a, 1), vm(m)), vput(d, t);
        u32 x = a, y = m;  // (the first is where the result goes)
        if (t && t == xm(y)) std::swap(x, y);
        vmov(t, vm(x)), v3(1, 2, 0xA9 + how, dbl, t, vget(y, 1), vm(more)), vput(d, t);
        return;
    }
    if ((v & 0xFF200C00) == 0x1E200800) {  // of two
        const u32 o = v >> 12 & 15;
        const u32 code = o == 0 ? 0x59 : o == 1 ? 0x5E : o == 2 ? 0x58 : o == 3 ? 0x5C : 0;
        if (!code) return void(bad++);
        return vop(scalar(dbl), 1, code, false, d, a, vm(m));
    }
    if ((v & 0xFF20FC07) == 0x1E202000) {
        kind = K_FLOAT, fc = {a, m, dbl, (v & 8) != 0, -1};
        return;
    }
    if ((v & 0xFF200C00) == 0x1E200C00) {  // fcsel
        const u32 c = v >> 12 & 15;
        if (kind == K_FLOAT) {  // (without a branch: programs choose so between numbers that vary)
            static const u8 of[14] = {0x00, 0x04, 0x15, 0x11, 0x11, 0x15, 0x03, 0x07, 0x16, 0x12, 0x1D, 0x19, 0x1E, 0x1A};  // (as their conditions with what isn't a number)
            const int r = vget(fc.a, 1);
            v3(scalar(fc.dbl), 1, 0xC2, false, 0, r, fc.zero ? pool(P_ZERO) : vm(fc.b), 1), b1(of[c]);
            v3(1, 3, dbl ? 0x4B : 0x4A, false, 0, vget(m, 1), vm(a), 1), b1(0);  // vblendv: xmm0 is the mask
            return vput(d, 0);
        }
        const Fcc f = asked(c);
        vmov(0, vm(a));
        b1(0x70 | f.one);
        u8 *const over = p++;
        vmov(0, vm(m)), *over = (u8)(p - over - 1);
        return vput(d, 0);
    }
    if ((v & 0xFFFFFFE0) == SONE) return vone(0, 1, 0x28, false, d, pool(P_ONE_S));
    if ((v & 0xFFBFFFE0) == 0x1E2E1000) return vone(0, 1, 0x28, false, d, pool(dbl ? P_ONE_D : P_ONE_S));  // (1.0: no other is used)
    if ((v & 0xFF3FFC00) == (FCVTNS & 0xFF3FFC00) || (v & 0xFF3FFC00) == FCVTZS) {
        const int t = dst(d, RAX);
        return to_int(t, a, dbl, (v & 0xFF3FFC00) != FCVTZS), put(d, t);
    }
    if ((v & 0xFFFFFC00) == FMOV_WS || (v & 0xFFFFFC00) == FMOV_XD) return v3(1, 1, 0x7E, v >> 31, vget(a, 0), 0, reg(dst(d, RAX))), put(d, dst(d, RAX), v >> 31);
    if ((v & 0xFFFFFC00) == FMOV_SW || (v & 0xFFFFFC00) == FMOV_DX) {
        const int s = get(a, RAX, v >> 31), t = vdst(d, 0);
        return v3(1, 1, 0x6E, v >> 31, t, 0, reg(s)), vput(d, t);
    }
    if ((v & 0xFF207C00) == 0x1E204000) {  // of one
        const u32 o = v >> 15 & 63;
        const auto rounds = [&](u32 how) { const int t = vdst(d, 0); v3(1, 3, dbl ? 0x0B : 0x0A, false, t, vget(a, 1), vm(a), 1), b1(how), vput(d, t); };
        switch (o) {
            case 0: { const int t = vdst(d, 0); return vmov(t, vm(a)), vput(d, t); }
            case 1: return vop(0, 1, 0x54, false, d, a, pool(dbl ? P_ABS_D : P_ABS_S));
            case 2: return vop(0, 1, 0x57, false, d, a, pool(dbl ? P_NEG_D : P_NEG_S));
            case 3: { const int t = vdst(d, 0); return v3(dbl ? 3 : 2, 1, 0x51, false, t, xm(a) >= 0 ? xm(a) : t, vm(a)), vput(d, t); }
            case 4: case 5: { const int t = vdst(d, 0); return v3(o == 4 ? 3 : 2, 1, 0x5A, false, t, xm(a) >= 0 ? xm(a) : t, vm(a)), vput(d, t); }  // (4: from a double)
            case 9: return rounds(10);
            case 10: return rounds(9);
            case 11: return rounds(11);
        }
        return void(bad++);
    }
    // whole registers, or their lower halves (what's above those isn't looked at by any)
    const auto two = [&](u32 pp, u32 map, u32 code) { vop(pp, map, code, false, d, a, vm(m)); };
    const auto one = [&](u32 pp, u32 map, u32 code) { vone(pp, map, code, false, d, vm(a)); };
    if ((v & 0xFFFFFC00) == (DUP_2S & 0xFFFFFC00)) return one(2, 1, 0x12);
    if ((v & 0xFFE08400) == 0x6E000400) {  // one part of a register to another's
        const u32 k = v >> 16 & 31, j = v >> 11 & 15;
        const int t = vdst(d, 0);
        if (t == 0) vmov(0, vhome(d));
        if (k & 4 && !(k & 3)) v3(1, 3, 0x21, false, t, t, reg(vget(a, 1)), 1), b1((j >> 2) << 6 | (k >> 3) << 4);
        else if ((k & 15) == 8) {
            const u32 to = k >> 4, of = j >> 3;
            if (!to && !of) v3(1, 3, 0x0D, false, t, t, vm(a), 1), b1(1);
            else if (to && of) v3(1, 3, 0x0D, false, t, t, vm(a), 1), b1(2);
            else if (to) v3(1, 1, 0x14, false, t, t, vm(a));
            else v3(1, 1, 0x15, false, t, vget(a, 1), reg(t));
        } else return void(bad++);
        return vput(d, t);
    }
    const auto whole_numbers = [&](int r) {  // xmm0, of floats: to be made 16 bits or 8, so too much is as good as the most there is. What's no number is 0
        v3(0, 1, 0xC2, false, 0, r, reg(r), 1), b1(7), v3(0, 1, 0x54, false, 0, 0, reg(r)), v3(0, 1, 0x5D, false, 0, 0, pool(P_MAX_S)), v3(2, 1, 0x5B, false, 0, 0, reg(0));
        vput(d, 0);
    };
    if ((v & 0xDF80FC00) == 0x0F00E400 || (v & 0xFF80FC00) == 0x0F00FC00) {  // numbers with a point somewhere: by a power of two, which is exact
        const u32 bits = 64 - (v >> 16 & 63);
        if (v & 0x1000) {
            v3(1, 2, 0x18, false, 1, 0, pool(P_SCALES + 4 * bits)), v3(0, 1, 0x59, false, 1, 1, vm(a));
            return whole_numbers(1);
        }
        const int t = vdst(d, 0);
        v3(0, 1, 0x5B, false, t, 0, vm(a)), v3(1, 2, 0x18, false, 1, 0, pool(P_SCALES + 256 + 4 * bits)), v3(0, 1, 0x59, false, t, t, reg(1));
        return vput(d, t);
    }
    switch (v & 0xFFE0FC00) {
        case SFADD: return two(0, 1, 0x58);
        case SFSUB: return two(0, 1, 0x5C);
        case SFMUL: return two(0, 1, 0x59);
        case SFDIV: return two(0, 1, 0x5E);
        case VFMUL: return two(1, 1, 0x59);
        case SFMLA: {
            const int t = vdst(d, 0);
            if (t == 0) vmov(0, vhome(d));
            return v3(1, 2, 0xB8, false, t, vget(a, 1), vm(m)), vput(d, t);
        }
        case VAND: return two(0, 1, 0x54);
        case VORR:
            if (a == m) { const int t = vdst(d, 0); return vmov(t, vm(a)), vput(d, t); }
            return two(0, 1, 0x56);
        case ZIP1_2S: return two(0, 1, 0x14);
        case ZIP2_2S: return v3(0, 1, 0x14, false, 0, vget(a, 1), vm(m)), v3(1, 1, 0x70, false, vdst(d, 0), 0, reg(0), 1), b1(0xEE), vput(d, vdst(d, 0));
        case EXT_4: return v3(0, 1, 0x14, false, 0, vget(a, 1), vm(m)), v3(1, 1, 0x70, false, vdst(d, 0), 0, reg(0), 1), b1(6), vput(d, vdst(d, 0));
        case SBSL: case VBSL: {
            const int mask = vget(d, 0);
            v3(1, 3, (v & 0xFFE0FC00) == VBSL ? 0x4B : 0x4A, false, 0, vget(m, 1), vm(a), 1), b1(mask << 4);
            return vput(d, 0);
        }
    }
    if ((v & 0xFFC0F400) == SFMUL_E || (v & 0xFFC0F400) == SFMLA_E) {  // by one of the two
        const bool adds = (v & 0xF000) == 0x1000;
        v3(2, 1, v >> 21 & 1 ? 0x16 : 0x12, false, 1, 0, vm(m));
        const int t = vdst(d, 0);
        if (adds) {
            if (t == 0) vmov(0, vhome(d));
            v3(1, 2, 0xB8, false, t, 1, vm(a));
        } else v3(0, 1, 0x59, false, t, 1, vm(a));
        return vput(d, t);
    }
    switch (v & 0xFFFFFC00) {
        case SFNEG: return vop(0, 1, 0x57, false, d, a, pool(P_NEG_S));
        case SFABS: return vop(0, 1, 0x54, false, d, a, pool(P_ABS_S));
        case VFNEG: return vop(0, 1, 0x57, false, d, a, pool(P_NEG_D));
        case VFABS: return vop(0, 1, 0x54, false, d, a, pool(P_ABS_D));
        case SFCMGE0: case VFCMGE0: case VFCMEQ0: {
            const bool s = (v & 0xFFFFFC00) == SFCMGE0;
            const int t = vdst(d, 0);
            v3(!s, 1, 0xC2, false, t, vget(a, 1), pool(P_ZERO), 1), b1((v & 0xFFFFFC00) == VFCMEQ0 ? 0 : 0x1D);
            return vput(d, t);
        }
        case FCVTL: return one(0, 1, 0x5A);
        case FCVTN: return one(1, 1, 0x5A);
        case REV32_8B: return vop(1, 2, 0x00, false, d, a, pool(P_REV32));
        case REV64_8B: return vop(1, 2, 0x00, false, d, a, pool(P_REV64));
        case REV16_8B: return vop(1, 2, 0x00, false, d, a, pool(P_REV16));
        case USHLL_8H: return one(1, 2, 0x30);
        case SSHLL_8H: return one(1, 2, 0x20);
        case USHLL_4S: return one(1, 2, 0x33);
        case SSHLL_4S: return one(1, 2, 0x23);
        case UCVTF_2S: case SCVTF_2S: return one(0, 1, 0x5B);  // (of 16 bits or fewer, made longer: never past what's signed)
        case FCVTZS_2S: return whole_numbers(vget(a, 1));
        case SQXTN_4H: return vop(1, 1, 0x6B, false, d, a, vm(a));
        case SQXTUN_4H: return vop(1, 2, 0x2B, false, d, a, vm(a));
        case SQXTN_8B: return vop(1, 1, 0x63, false, d, a, vm(a));
        case SQXTUN_8B: return vop(1, 1, 0x67, false, d, a, vm(a));
        case SHL_9: { const int t = vdst(d, 0); return v3(1, 1, 0x72, false, 6, t, reg(vget(a, 1)), 1), b1(9), vput(d, t); }
        case USHLL_20: { const int t = vdst(d, 0); return v3(1, 2, 0x35, false, t, 0, vm(a)), v3(1, 1, 0x73, false, 6, t, reg(t), 1), b1(20), vput(d, t); }
        case SHRN_29: { const int t = vdst(d, 0); return v3(1, 1, 0x73, false, 2, 0, reg(vget(a, 1)), 1), b1(29), v3(1, 1, 0x70, false, t, 0, reg(0), 1), b1(0xF8), vput(d, t); }
    }
    bad++;
}

inline void Lower::branch(u32 v) {
    using namespace a64;
    if ((v & 0x7C000000) == 0x14000000) {
        const u32 to = i + ((s32)(v << 6) >> 6);
        if (v >> 31 && (s32)to < 0) return b1(0xE8), far(to);  // (a fixed part, that comes back)
        return (s32)to != (s32)i + 1 ? jump(to) : void();
    }
    if ((v & 0xFF000010) == BCOND) {
        const u32 to = i + ((s32)(v << 8) >> 13);
        const Fcc f = asked(v & 15);
        if (f.both) {
            b1(0x70 | (f.two ^ 1));
            u8 *const over = p++;
            jcc(f.one, to), *over = (u8)(p - over - 1);
            return;
        }
        jcc(f.one, to);
        if (f.two != NEVER) jcc(f.two, to);
        return;
    }
    if ((v & 0x7E000000) == 0x34000000) {
        const u32 a = v & 31;
        const bool wide = v >> 31;
        if (keep) bad++;
        fc.order = -1;
        if (gp[a] >= 0) test(reg(gp[a]), gp[a], wide);
        else alu_imm(X_CMP, home(a), 0, wide && wide_home(a));
        return jcc(v >> 24 & 1 ? NE_ : E, i + ((s32)(v << 8) >> 13));
    }
    if ((v & 0x7E000000) == 0x36000000) {
        const u32 a = v & 31, bit = v >> 19 & 31, to = i + ((s32)(v << 13) >> 18);
        const bool set = v >> 24 & 1;
        if (keep || v >> 31) bad++;
        fc.order = -1;
        if (bit == 31) {
            if (gp[a] >= 0) test(reg(gp[a]), gp[a], false);
            else alu_imm(X_CMP, home(a), 0, false);
            return jcc(set ? S : NS, to);
        }
        op(0, 0, 0xF7, false, 0, rm(a), 4), b4(1u << bit);
        return jcc(set ? NE_ : E, to);
    }
    if (v == RET && !origin) return b1(0xC3);
    if ((v & 0xFFDFFC1F) == BR || v == RET || (v & 0xFFFFFC1F) == BLR) {
        const int r = get(v >> 5 & 31, RAX, true);
        if (hi(r)) b1(0x41);
        return b1(0xFF), b1(0xE0 | (r & 7));
    }
    if ((v & 0xFFFFF01F) == 0xD503301F) return;  // (what orders the memory for other processors: theirs is always in order)
    if ((v & 0xFFFFFFE0) == MSR_FPCR) return;    // (ENTER and LEAVE do it)
    bad++;
}

#ifdef _WIN32
constexpr int ARG[4] = {RCX, RDX, R8, R9};
#else
constexpr int ARG[4] = {RDI, RSI, RDX, RCX};
#endif
inline void Lower::call(size_t field, u32 room) {  // of Cpu's, the arguments in their places. The stack is 8 bytes from where it has to be, in what's called itself
    b1(0x48), b1(0x83), b1(0xEC), b1(room);
    op(0, 0, 0xFF, false, 2, ctx(field));
    b1(0x48), b1(0x83), b1(0xC4), b1(room);
}

inline void Lower::special(u32 v) {
    static constexpr int KEPT[] = {RBP, RBX, R12, R13, R14, R15, RSI, RDI};
#ifdef _WIN32
    constexpr int kept = 8, room = 184;
#else
    constexpr int kept = 6, room = 24;
#endif
    if (v >> 16 == FURTHER >> 16) { further = (s16)v; return; }
    if (v == ENTER) {
        for (int k = 0; k < kept; k++) { if (hi(KEPT[k])) b1(0x41); b1(0x50 | (KEPT[k] & 7)); }
        b1(0x48), b1(0x81), b1(0xEC), b4(room);
        for (int k = 0; k < (room - 24) / 16; k++) v3(0, 1, 0x29, false, 6 + k, 0, at(RSP, 16 * k + 16));
        op(0, 1, 0xAE, false, 3, at(RSP, 8)), op(0, 1, 0xAE, false, 2, pool(P_MODE));  // stmxcsr, ldmxcsr
        lea(RBP, at(ARG[0], BIAS), true), mov(RBX, ctx(offsetof(Cpu, mem)), true);
        return;
    }
    if (v == LEAVE) {
        op(0, 1, 0xAE, false, 2, at(RSP, 8));
        for (int k = 0; k < (room - 24) / 16; k++) v3(0, 1, 0x28, false, 6 + k, 0, at(RSP, 16 * k + 16));
        b1(0x48), b1(0x81), b1(0xC4), b4(room);
        for (int k = kept; k--;) { if (hi(KEPT[k])) b1(0x41); b1(0x58 | (KEPT[k] & 7)); }
        return b1(0xC3);
    }
    // (x16's in r8, x17's in r9: those are two of the arguments' registers in Windows)
    const auto self = [&] { lea(ARG[0], at(RBP, -BIAS), true); };
    const u32 size = v & 3;
    if (v == CALL_RARE || v == CALL_LAST) return mov(ARG[1], reg(R9)), mov(ARG[2], reg(R8)), self(), call(offsetof(Cpu, rare), v == CALL_LAST ? 32 : 40);
    if ((v & ~3u) == CALL_READ) {
        if (size < 3) return mov(ARG[1], reg(R8)), imm(ARG[2], 1 << size), self(), call(offsetof(Cpu, read)), mov(R8, reg(RAX));
        // two words, the first of them the higher
        b1(0x41), b1(0x50), b1(0x41), b1(0x50);  // push r8 twice
        mov(ARG[1], reg(R8)), imm(ARG[2], 4), self(), call(offsetof(Cpu, read));
        b1(0x59), b1(0x50);                      // pop rcx; push rax
        lea(ARG[1], at(RCX, 4), false), imm(ARG[2], 4), self(), call(offsetof(Cpu, read));
        b1(0x41), b1(0x58), b1(0x59);            // pop r8; pop rcx
        shift(4, R8, 32, true), mov(RAX, reg(RAX)), alu(X_OR, R8, reg(RAX), true);
        return;
    }
    if ((v & ~3u) == CALL_WRITE) return mov(ARG[1], reg(R8)), mov(ARG[2], reg(R9), true), imm(ARG[3], 1 << size), self(), call(offsetof(Cpu, write));
    bad++;
}

inline bool Lower::run() {
    where.resize(n + 1), access.assign(sites, 0), look();
    for (i = 0; i < n; i++) {
        if (end - p < 256) return false;
        const u32 from = i;
        where[i] = (u32)(p - base);
        const u32 b0 = bad;
        word();
        if (bad != b0) LOG("[x64] %08x at %u isn't known\n", w[from], from);
    }
    where[n] = (u32)(p - base);
    if (next != sites) return LOG("[x64] %u of %u accesses\n", next, sites), false;
    for (const Fix &f : fixes) {
        const u32 to = where[f.word], d = to - (f.pos + 4);
        memcpy(base + f.pos, &d, 4);
    }
    return true;
}

// How long an instruction that reads or writes the memory is, of those made here
inline u32 size_of(const u8 *p) {
    const u8 *const from = p;
    u32 after = 0, map = 0;
    while (*p == 0x66 || *p == 0xF2 || *p == 0xF3) p++;
    if (*p == 0xC5) p += 2;
    else if (*p == 0xC4) after = (p[1] & 31) == 3, p += 3;
    else {
        const bool words = p != from;
        if ((*p & 0xF0) == 0x40) p++;
        if (*p == 0x0F) p++, map = 1;
        if (!map && (*p == 0xC6 || *p == 0xC7)) after = *p == 0xC6 ? 1 : words ? 2 : 4;
    }
    p++;
    const u32 how = *p >> 6, b = *p & 7;
    p++;
    u32 base_ = b;
    if (b == 4 && how != 3) base_ = *p++ & 7;
    if (how == 1) p++;
    else if (how == 2 || (!how && base_ == 5)) p += 4;
    return (u32)(p - from) + after;
}

// The constants, and the jump over them
inline void constants(u8 *base) {
    base[0] = 0xE9;
    const u32 d = P_END - 5;
    memcpy(base + 1, &d, 4);
    memset(base + 5, 0xCC, 11);
    for (u32 load = 0; load < 2; load++) for (u32 j = 0; j < 64; j++) {
        const u32 v = (u32)(127 + (load ? -1 : 1) * ((s32)(j << 26) >> 26)) << 23;
        memcpy(base + P_SCALES + 256 * load + 4 * j, &v, 4);
    }
    const auto four = [&](u32 at_, u32 v) { for (u32 k = 0; k < 4; k++) memcpy(base + at_ + 4 * k, &v, 4); };
    const auto pair = [&](u32 at_, u64 v) { for (u32 k = 0; k < 2; k++) memcpy(base + at_ + 8 * k, &v, 8); };
    const auto number = [&](u32 at_, double v) { for (u32 k = 0; k < 2; k++) memcpy(base + at_ + 8 * k, &v, 8); };
    four(P_ABS_S, 0x7FFFFFFF), four(P_NEG_S, 0x80000000), pair(P_ABS_D, ~0ull >> 1), pair(P_NEG_D, 1ull << 63), four(P_ONE_S, 0x3F800000), number(P_ONE_D, 1);
    for (u32 k = 0; k < 16; k++) base[P_REV32 + k] = k < 8 ? k ^ 3 : 0x80, base[P_REV64 + k] = k < 8 ? k ^ 7 : 0x80, base[P_REV16 + k] = k < 8 ? k ^ 1 : 0x80;
    number(P_MAX_D, 2147483647), four(P_MAX_S, 0x4EFFFFFF), four(P_ZERO, 0), four(P_MODE, 0x9FC0);
    memcpy(base + P_ROOTS, k_estimates.roots, 128), memcpy(base + P_ONES, k_estimates.ones, 128);
}

}  // namespace x64
