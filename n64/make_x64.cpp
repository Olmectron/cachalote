// The half of the translator that writes x86-64's instructions, for a PC (one with SSE4.1). It's plainer than the consoles' (make_a64.cpp): the program's
// registers stay in Cpu, where such a processor reads and writes them nearly for free, and nothing is kept from one instruction to the next but what's known
// of an address.
//
// Where things are while translated code runs: rbp Cpu, 128 bytes further (most of what's used is then a byte away); rbx RDRAM; r12d the steps left in the
// slice. rax, rcx, rdx, r8 to r11, xmm0 and xmm1 are for what's being done.
#if defined __x86_64__ || defined _M_X64
#include <cstdlib>
#include <functional>

#include "machine.h"
#include "translate.h"
#ifdef _WIN32
#include <windows.h>
#undef min
#undef max
#undef near
#undef far
#else
#include <sys/mman.h>
#endif

namespace n64 {

#ifndef DESKTOP  // (the program for a PC has its own: switch/main.cpp)
void code_memory(u8 *&rw, u8 *&rx, u32 &cap) {
    cap = 64 << 20;
#ifdef _WIN32
    rw = rx = (u8 *)VirtualAlloc(nullptr, cap, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#else
    rw = rx = (u8 *)mmap(nullptr, cap, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
#endif
}
void code_flush(u8 *, u8 *, u32) {}
#endif

namespace {

enum R : int { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
enum Cc : u32 { O_, NO, B_, AE, E_, NE_, BE, A_, S_, NS, P_, NP, L_, GE_, LE_, G_ };
constexpr int BIAS = 128;
struct M { int b = -1; s32 d = 0; int x = -1, s = 0, r = -1; };  // a place in memory, or a register
inline M reg(int r) { M m; return m.r = r, m; }
inline M at(int b, s32 d = 0) { return {b, d}; }
constexpr auto inmem = [](int b, s32 d) { return M{b, d}; };  // (where Code::at hides the other)
inline M at(int b, int x, int s, s32 d = 0) { return {b, d, x, s}; }
inline M ctx(size_t off) { return {RBP, (s32)off - BIAS}; }
#define C(f) ctx(offsetof(Cpu, f))
inline M room(u32 k) { return ctx(offsetof(Cpu, room) + 8 * k); }  // 0: what a branch's comparison gave, 1: where a jump goes, 2: how the PC rounds outside
inline M G(u32 r) { return ctx(8 * r); }
enum { ADD, OR, ADC, SBB, AND, SUB, XOR, CMP };

struct Writer {
    std::vector<u8> o;
    u32 host = 0;
    struct Fix { u32 at, label; };
    std::vector<Fix> fixes;
    std::vector<s32> labels;

    u32 here() const { return host + (u32)o.size(); }
    void b1(u32 v) { o.push_back((u8)v); }
    void b4(u32 v) { for (u32 k = 0; k < 4; k++) b1(v >> 8 * k); }
    u32 label() { return labels.push_back(-1), (u32)labels.size() - 1; }
    void bind(u32 l) { labels[l] = (s32)o.size(); }
    void to(u32 l) { fixes.push_back({(u32)o.size(), l}), b4(0); }
    void jmp(u32 l) { b1(0xE9), to(l); }
    void jcc(u32 cc, u32 l) { b1(0x0F), b1(0x80 | cc), to(l); }
    void far_jmp(u32 a) { b1(0xE9), b4(a - (here() + 4)); }
    void far_call(u32 a) { b1(0xE8), b4(a - (here() + 4)); }
    void fix() {
        for (const Fix &f : fixes) put_u32(&o[f.at], labels[f.label] - (s32)(f.at + 4));
        fixes.clear();
    }
    static void put_u32(u8 *p, u32 v) { memcpy(p, &v, 4); }

    // one instruction. code: with its 0F, 0F38 or 0F3A before it; r: the register, or what's in its place; after: bytes that come behind (`at` rip isn't used: no need)
    void op(bool wide, u32 code, int r, const M &m, u32 prefix = 0, bool bytes = false) {
        if (prefix) b1(prefix);
        const int base = m.r >= 0 ? m.r : m.b;
        const u32 rex = 0x40 | wide << 3 | (r >> 3 & 1) << 2 | (m.x >= 0 ? m.x >> 3 & 1 : 0) << 1 | (base >> 3 & 1);
        if (rex != 0x40 || (bytes && (r >= 4 || m.r >= 4))) b1(rex);
        if (code > 0xFFFF) b1(code >> 16);
        if (code > 0xFF) b1(code >> 8);
        b1(code);
        const int q = (r & 7) << 3;
        if (m.r >= 0) return b1(0xC0 | q | (m.r & 7));
        const int size = !m.d && (m.b & 7) != 5 ? 0 : m.d >= -128 && m.d < 128 ? 0x40 : 0x80;
        if (m.x >= 0 || (m.b & 7) == 4) b1(size | q | 4), b1(m.s << 6 | (m.x >= 0 ? m.x & 7 : 4) << 3 | (m.b & 7));
        else b1(size | q | (m.b & 7));
        if (size == 0x40) b1(m.d);
        else if (size) b4(m.d);
    }
    void ld(int r, const M &m, bool wide = false) { op(wide, 0x8B, r, m); }
    void st(const M &m, int r, bool wide = false) { op(wide, 0x89, r, m); }
    void ldsx(int r, const M &m) { op(true, 0x63, r, m); }        // 32 bits, and their sign above
    void alu(int x, int r, const M &m, bool wide = false) { op(wide, x << 3 | 3, r, m); }
    void alui(int x, const M &m, s32 v, bool wide = false) {
        if (v >= -128 && v < 128) op(wide, 0x83, x, m), b1(v);
        else op(wide, 0x81, x, m), b4(v);
    }
    void zero(int r) { op(false, 0x31, r, reg(r)); }
    void imm(int r, u64 v) {
        if (!v) return zero(r);
        if (v == (u32)v) { if (r & 8) b1(0x41); return b1(0xB8 | (r & 7)), b4(v); }
        if ((s64)v == (s32)v) return op(true, 0xC7, 0, reg(r)), b4(v);
        b1(0x48 | r >> 3), b1(0xB8 | (r & 7)), b4(v), b4(v >> 32);
    }
    void sti(const M &m, s32 v, bool wide = false) { op(wide, 0xC7, 0, m), b4(v); }
    void shift(int x, int r, u32 by, bool wide) { if (by) op(wide, 0xC1, x, reg(r)), b1(by); }  // (4 shl, 5 shr, 7 sar)
    void shift_cl(int x, int r, bool wide) { op(wide, 0xD3, x, reg(r)); }
    void test(int a, int b, bool wide = false) { op(wide, 0x85, a, reg(b)); }
    void testi(const M &m, u32 v) { op(false, 0xF7, 0, m), b4(v); }
    void setcc(u32 cc, int r) { op(false, 0x0F90 | cc, 0, reg(r), 0, true), op(false, 0x0FB6, r, reg(r), 0, true); }
    void mxcsr(const M &m) { op(false, 0x0FAE, 2, m); }
    // the processor's own way of rounding, for the program's (eax: FCR31): left in ecx
    void mode() {
        ld(RCX, reg(RAX)), op(false, 0xF7, 3, reg(RCX)), alui(AND, reg(RCX), 3), shift(4, RCX, 13, false);
        shift(5, RAX, 24, false), alui(AND, reg(RAX), 1), op(false, 0x69, RAX, reg(RAX)), b4(0x8040);
        alu(OR, RCX, reg(RAX)), alui(OR, reg(RCX), 0x1F80);
    }
    // to the code of the address in eax
    void dispatch() {
        ld(RCX, C(pages), true), ld(RDX, reg(RAX)), shift(5, RDX, 12, false), ld(RCX, at(RCX, RDX, 3), true);
        ld(RDX, reg(RAX)), shift(5, RDX, 2, false), alui(AND, reg(RDX), 1023), ld(RDX, at(RCX, RDX, 2)), alu(ADD, RDX, C(code), true), op(false, 0xFF, 4, reg(RDX));
    }
};

inline bool is_memory(u32 w) { const u32 op = w >> 26; return (op >= 32 && op <= 46) || op == 49 || op == 53 || op == 55 || op == 57 || op == 61 || op == 63; }
u32 writes(u32 w) {  // the register it writes, if it does; 0: none
    const u32 op = w >> 26, rt = w >> 16 & 31, rs = w >> 21 & 31;
    if (op == 0) return w >> 11 & 31;
    if (op == 3 || (op == 1 && rt & 16)) return 31;
    if ((op >= 8 && op <= 15) || (op >= 24 && op <= 27) || (op >= 32 && op <= 39) || op == 48 || op == 52 || op == 55 || op == 56 || op == 60) return rt;
    if ((op == 16 || op == 17) && rs < 4) return rt;
    return 0;
}

struct Maker : Writer {
    Code &k;
    Code::Unit &u;
    const std::unordered_map<u32, u32> &words;
    const bool fr;
    std::vector<std::function<void()>> late;
    struct Head { u32 door, inner; };
    std::unordered_map<u32, Head> heads;
    Maker(Code &k_, Code::Unit &u_, const std::unordered_map<u32, u32> &w) : k(k_), u(u_), words(w), fr(u_.fr) {}

    struct Known { bool is = false; u64 v = 0; } known[32];
    bool floats = false;    // it's been seen that it may use them
    u32 pc0 = 0, n = 0, at_ = 0;  // the block, and the instruction's number in it
    bool in_slot = false;
    u32 pc() const { return pc0 + 4 * at_; }
    u32 rest() const { return n - 1 - at_; }
    u32 word(u32 i) const { return words.at(pc0 + 4 * i); }

    void forget() { for (Known &q : known) q = {}; known[0] = {true, 0}; }
    void get(int d, u32 r, bool wide = true) { if (r) ld(d, G(r), wide); else zero(d); }
    void set(u32 r, int from) { if (r) known[r] = {}, st(G(r), from, true); }
    void set32(u32 r, int from) { if (r) ldsx(from, reg(from)), set(r, from); }  // (32 bits, and their sign above)
    void set_known(u32 r, u64 v) {
        if (!r) return;
        if ((s64)v == (s32)v) sti(G(r), (s32)v, true); else imm(RAX, v), st(G(r), RAX, true);
        known[r] = {true, v};
    }

    // ---- calls
    void rare_call(u32 w, u32 where, u32 left) { imm(RCX, w), imm(RDX, where), imm(R8, left), far_call(k.rare[0]); }
    void rare(u32 w) { rare_call(w, pc() | in_slot, rest()), forget(), floats = false; }
    // The same out of the way, when that condition is so; what's after it goes on at `back`
    void rare_late(u32 cc, u32 w, u32 back) {
        const u32 l = label();
        jcc(cc, l);
        late.push_back([this, l, w, back, where = pc() | in_slot, left = rest()] { bind(l), rare_call(w, where, left), jmp(back); });
    }

    // ---- memory. `move` does it, at the place it's given; `slow` is done where it isn't RDRAM seen directly, with the address in eax
    void access(u32 w, u32 size, const std::function<void(const M &)> &move, bool load, const std::function<void()> &before, const std::function<void()> &after) {
        const u32 base = w >> 21 & 31, how = size | rest() << 8, where = pc() | in_slot;
        const s32 im = (s16)w;
        const auto call = [this, how, where, load, before, after] { before(), imm(RDX, how), imm(R8, where), far_call(load ? k.read[0] : k.write[0]), after(); };
        if (known[base].is) {
            const u32 a = (u32)known[base].v + (u32)im;
            if (direct(a) && !(a & ((1 << size) - 1))) return move(at(RBX, place(a)));
            return imm(RAX, a), call();
        }
        get(RAX, base, false);
        if (im) alui(ADD, reg(RAX), im);
        ld(RCX, reg(RAX)), alui(XOR, reg(RCX), (s32)0x80000000), alui(CMP, reg(RCX), RAM);
        const u32 l = label(), back = label();
        jcc(AE, l), move(at(RBX, RCX, 0)), bind(back);
        late.push_back([this, l, back, call] { bind(l), call(), jmp(back); });
    }
    void load(u32 w, u32 size, bool sign) {
        const u32 rt = w >> 16 & 31;
        access(w, size, [&](const M &m) {
            if (size == 0) op(true, sign ? 0x0FBE : 0x0FB6, RAX, m);
            else if (size == 1) op(false, 0x0FB7, RAX, m), b1(0x66), op(false, 0xC1, 0, reg(RAX)), b1(8), op(true, sign ? 0x0FBF : 0x0FB7, RAX, reg(RAX));
            else {
                ld(RAX, m, size == 3);
                if (size == 3) b1(0x48);
                b1(0x0F), b1(0xC8);
                if (sign) ldsx(RAX, reg(RAX));
            }
        }, true, [] {}, [this, size, sign] {
            if (!sign) return;
            if (size == 2) ldsx(RAX, reg(RAX)); else op(true, size ? 0x0FBF : 0x0FBE, RAX, reg(RAX));
        });
        if (rt) set(rt, RAX);
    }
    void store(u32 w, u32 size) {
        const u32 rt = w >> 16 & 31;
        access(w, size, [&](const M &m) { get(RDX, rt), put_at(m, size, RDX); }, false, [this, rt] { get(R10, rt); }, [] {});
    }
    void put_at(const M &m, u32 size, int r) {  // (r is turned)
        if (size == 0) return op(false, 0x88, r, m, 0, true);
        if (size == 1) return b1(0x66), op(false, 0xC1, 0, reg(r)), b1(8), b1(0x66), op(false, 0x89, r, m);
        b1(0x40 | (size == 3) << 3 | r >> 3), b1(0x0F), b1(0xC8 | (r & 7)), st(m, r, size == 3);
    }

    // ---- floating point
    M D(u32 f) const { return ctx(256 + 8 * (fr ? f : f & ~1u)); }
    M F(u32 f) const { return fr ? ctx(256 + 8 * f) : ctx(256 + 8 * (f & ~1u) + 4 * (f & 1)); }
    bool whole(u32 f) const { return fr || !(f & 1); }  // what's written of 32 bits leaves nothing above
    void may_use_floats(u32 w) {
        if (floats) return;
        floats = true, testi(C(status), ST_CU1);
        const u32 back = label();
        rare_late(E_, w, back), bind(back);  // (it doesn't come back from there)
    }
    void sse(u32 prefix, u32 code, int r, const M &m, bool wide = false) { op(wide, 0x0F00 | code, r, m, prefix); }
    void put_w(u32 f, int r) { if (whole(f)) ld(r, reg(r)), st(D(f), r, true); else st(F(f), r); }  // (a write of 32 bits to a register leaves nothing above)
    void put_s(u32 f, int x) { if (whole(f)) sse(0x66, 0xD6, x, D(f)); else sse(0xF3, 0x11, x, F(f)); }
    void put_d(u32 f, int x) { sse(0xF2, 0x11, x, D(f)); }
    void load_float(u32 w, bool dbl) {
        const u32 ft = w >> 16 & 31;
        may_use_floats(w);
        access(w, dbl ? 3 : 2, [&](const M &m) { ld(RAX, m, dbl); if (dbl) b1(0x48); b1(0x0F), b1(0xC8); }, true, [] {}, [] {});
        if (dbl) st(D(ft), RAX, true);
        else if (fr) ld(RAX, reg(RAX)), st(D(ft), RAX, true);
        else st(F(ft), RAX);
    }
    void store_float(u32 w, bool dbl) {
        const u32 ft = w >> 16 & 31;
        may_use_floats(w);
        const M from = dbl ? D(ft) : F(ft);
        access(w, dbl ? 3 : 2, [&](const M &m) { ld(RDX, from, dbl), put_at(m, dbl ? 3 : 2, RDX); }, false, [this, from, dbl] { ld(R10, from, dbl); }, [] {});
    }
    void cop1(u32 w) {
        const u32 fmt = w >> 21 & 31, rt = w >> 16 & 31, f_s = w >> 11 & 31, f_d = w >> 6 & 31, op_ = w & 63;
        may_use_floats(w);
        switch (fmt) {
            case 0: if (rt) ldsx(RAX, F(f_s)), set(rt, RAX); return;
            case 1: if (rt) ld(RAX, D(f_s), true), set(rt, RAX); return;
            case 2:
                if (!rt) return;
                if (f_s != 31) return set_known(rt, f_s ? 0 : 0xA00);
                return ldsx(RAX, C(fcr31)), set(rt, RAX);
            case 4: get(RAX, rt, false); if (fr) st(D(f_s), RAX, true); else st(F(f_s), RAX); return;
            case 5: return get(RAX, rt), st(D(f_s), RAX, true);
            case 6: {
                if (f_s != 31) return;
                get(RAX, rt, false), alui(AND, reg(RAX), 0x0183FFFF), st(C(fcr31), RAX), mode(), st(C(mode), RCX), mxcsr(C(mode));
                return;
            }
        }
        if (fmt != 16 && fmt != 17 && fmt != 20 && fmt != 21) return rare(w);
        const bool dbl = fmt == 17 || fmt == 21, of_whole = fmt >= 20;
        const u32 pre = dbl ? 0xF2 : 0xF3;
        const auto src = [&](u32 f) { return dbl ? D(f) : F(f); };
        const auto put = [&](u32 f, int x) { dbl ? put_d(f, x) : put_s(f, x); };
        if (op_ >= 48) {
            if (of_whole) return rare(w);
            const u32 how = op_ & 7;
            const auto compared = [&](u32 a, u32 b) { sse(pre, 0x10, 0, src(a)), sse(dbl ? 0x66 : 0, 0x2E, 0, src(b)); };
            // (of one that isn't a number all three flags are set: which way round they're compared says what it gives then)
            switch (how) {
                case 0: zero(RAX); break;
                case 1: compared(f_s, rt), setcc(P_, RAX); break;
                case 2: compared(f_s, rt), setcc(NP, RAX), setcc(E_, RCX), alu(AND, RAX, reg(RCX)); break;
                case 3: compared(f_s, rt), setcc(E_, RAX); break;
                case 4: compared(rt, f_s), setcc(A_, RAX); break;
                case 5: compared(f_s, rt), setcc(B_, RAX); break;
                case 6: compared(rt, f_s), setcc(AE, RAX); break;
                case 7: compared(f_s, rt), setcc(BE, RAX); break;
            }
            shift(4, RAX, 23, false), ld(RCX, C(fcr31)), alui(AND, reg(RCX), ~(1 << 23)), alu(OR, RCX, reg(RAX)), st(C(fcr31), RCX);
            return;
        }
        if (of_whole) {
            if (op_ != 32 && op_ != 33) return rare(w);
            sse(0, 0x57, 0, reg(0)), op(dbl, 0x0F2A, 0, dbl ? D(f_s) : F(f_s), op_ == 33 ? 0xF2 : 0xF3);
            return op_ == 33 ? put_d(f_d, 0) : put_s(f_d, 0);
        }
        switch (op_) {
            case 0: case 1: case 2: case 3: {
                static constexpr u32 codes[4] = {0x58, 0x5C, 0x59, 0x5E};
                return sse(pre, 0x10, 0, src(f_s)), sse(pre, codes[op_], 0, src(rt)), put(f_d, 0);
            }
            case 4: return sse(0, 0x57, 0, reg(0)), sse(pre, 0x51, 0, src(f_s)), put(f_d, 0);
            case 5: case 7:
                if (!dbl) return ld(RAX, F(f_s)), op_ == 5 ? alui(AND, reg(RAX), 0x7FFFFFFF) : alui(XOR, reg(RAX), (s32)0x80000000), put_w(f_d, RAX);
                ld(RAX, D(f_s), true), op(true, 0x0FBA, op_ == 5 ? 6 : 7, reg(RAX)), b1(63);  // (btr, btc)
                return st(D(f_d), RAX, true);
            case 6: return ld(RAX, D(f_s), true), st(D(f_d), RAX, true);
            case 32: if (!dbl) return rare(w); return sse(0, 0x57, 0, reg(0)), sse(0xF2, 0x5A, 0, D(f_s)), put_s(f_d, 0);
            case 33: if (dbl) return rare(w); return sse(0, 0x57, 0, reg(0)), sse(0xF3, 0x5A, 0, F(f_s)), put_d(f_d, 0);
            case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 36: case 37: {
                const bool large = op_ < 12 || op_ == 37;
                const u32 how = op_ >= 36 ? 4 : op_ & 3;  // 0: the nearest, 1: to zero, 2: up, 3: down, 4: as it's told to
                static constexpr u32 sides[4] = {0, 3, 2, 1};
                M from = src(f_s);
                if (how != 4 && how != 1) op(false, dbl ? 0x0F3A0B : 0x0F3A0A, 0, from, 0x66), b1(8 | sides[how]), from = reg(0);
                op(large, how == 4 ? 0x0F2D : 0x0F2C, RAX, from, pre);
                // (one that doesn't fit is the most there is, or the least: then it's to be told too)
                const u32 back = label();
                if (large) ld(RCX, reg(RAX), true), op(true, 0xF7, 3, reg(RCX)); else alui(CMP, reg(RAX), 1);
                rare_late(O_, w, back), large ? st(D(f_d), RAX, true) : put_w(f_d, RAX), bind(back);
                return;
            }
        }
        rare(w);
    }

    // ---- an instruction that doesn't branch
    void plain(u32 w) {
        const u32 op_ = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31;
        const s32 im = (s16)w;
        if (!w) return;
        switch (op_) {
            case 0: return special(w);
            case 8: case 24: {
                if (!rt) return rare(w);
                const u32 back = label();
                get(RAX, rs), alui(ADD, reg(RAX), im, op_ == 24), rare_late(O_, w, back), op_ == 24 ? set(rt, RAX) : set32(rt, RAX), bind(back);
                return;
            }
            case 9:
                if (!rt) return;
                if (known[rs].is) return set_known(rt, (u64)(s64)(s32)((u32)known[rs].v + (u32)im));
                get(RAX, rs, false);
                if (im) alui(ADD, reg(RAX), im);
                return set32(rt, RAX);
            case 25:
                if (!rt) return;
                if (known[rs].is) return set_known(rt, known[rs].v + (u64)(s64)im);
                get(RAX, rs);
                if (im) alui(ADD, reg(RAX), im, true);
                return set(rt, RAX);
            case 10: case 11: if (rt) get(RAX, rs), alui(CMP, reg(RAX), im, true), setcc(op_ == 10 ? L_ : B_, RAX), set(rt, RAX); return;
            case 12: case 13: case 14: {
                if (!rt) return;
                const u32 v = (u16)w;
                if (known[rs].is) return set_known(rt, op_ == 12 ? known[rs].v & v : op_ == 13 ? known[rs].v | v : known[rs].v ^ v);
                get(RAX, rs), alui(op_ == 12 ? AND : op_ == 13 ? OR : XOR, reg(RAX), v, true);
                return set(rt, RAX);
            }
            case 15: return set_known(rt, (u64)(s64)(s32)(w << 16));
            case 17: return cop1(w);
            case 32: return load(w, 0, true);
            case 33: return load(w, 1, true);
            case 35: return load(w, 2, true);
            case 36: return load(w, 0, false);
            case 37: return load(w, 1, false);
            case 39: return load(w, 2, false);
            case 55: return load(w, 3, false);
            case 40: return store(w, 0);
            case 41: return store(w, 1);
            case 43: return store(w, 2);
            case 63: return store(w, 3);
            case 47: if (rt & 3) return; return rare(w);
            case 49: case 53: return load_float(w, op_ == 53);
            case 57: case 61: return store_float(w, op_ == 61);
        }
        rare(w);
    }
    void special(u32 w) {
        const u32 rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31, op_ = w & 63;
        switch (op_) {
            case 15: return;
            case 16: case 18: if (rd) ld(RAX, op_ == 16 ? C(hi) : C(lo), true), set(rd, RAX); return;
            case 17: case 19: return get(RAX, rs), st(op_ == 17 ? C(hi) : C(lo), RAX, true);
            case 24: case 25:
                if (op_ == 24) {
                    if (rs) ldsx(RAX, G(rs)); else zero(RAX);
                    if (rt) ldsx(RCX, G(rt)); else zero(RCX);
                } else get(RAX, rs, false), get(RCX, rt, false);
                op(true, 0x0FAF, RAX, reg(RCX)), ldsx(RCX, reg(RAX)), shift(7, RAX, 32, true), st(C(lo), RCX, true), st(C(hi), RAX, true);
                return;
            case 26: case 27: {
                const u32 back = label();
                if (op_ == 26 && rt) ldsx(RCX, G(rt)); else get(RCX, rt, false);
                test(RCX, RCX, true), rare_late(E_, w, back);
                if (op_ == 26 && rs) ldsx(RAX, G(rs)); else get(RAX, rs, false);
                if (op_ == 26) b1(0x48), b1(0x99), op(true, 0xF7, 7, reg(RCX));  // (cqo, idiv)
                else zero(RDX), op(false, 0xF7, 6, reg(RCX));
                ldsx(RAX, reg(RAX)), ldsx(RDX, reg(RDX)), st(C(lo), RAX, true), st(C(hi), RDX, true), bind(back);
                return;
            }
            case 28: case 29: return get(RAX, rs), get(RCX, rt), op(true, 0xF7, op_ == 28 ? 5 : 4, reg(RCX)), st(C(lo), RAX, true), st(C(hi), RDX, true);
            case 30: case 31: {
                const u32 back = label();
                get(RCX, rt);
                // (0, and for those with sign -1, whose quotient may not fit)
                if (op_ == 30) op(true, 0x8D, RAX, at(RCX, 1)), alui(CMP, reg(RAX), 1, true), rare_late(BE, w, back);
                else test(RCX, RCX, true), rare_late(E_, w, back);
                get(RAX, rs);
                if (op_ == 30) b1(0x48), b1(0x99), op(true, 0xF7, 7, reg(RCX));
                else zero(RDX), op(true, 0xF7, 6, reg(RCX));
                st(C(lo), RAX, true), st(C(hi), RDX, true), bind(back);
                return;
            }
            case 12: case 13: case 48: case 49: case 50: case 51: case 52: case 54: return rare(w);
        }
        if (!rd) return op_ == 32 || op_ == 34 || op_ == 44 || op_ == 46 ? rare(w) : void();
        switch (op_) {
            case 0: return get(RAX, rt, false), shift(4, RAX, sa, false), set32(rd, RAX);
            case 2: return get(RAX, rt, false), shift(5, RAX, sa, false), set32(rd, RAX);
            case 3: return get(RAX, rt), shift(7, RAX, sa, true), set32(rd, RAX);
            case 4: case 6: return get(RAX, rt, false), get(RCX, rs, false), shift_cl(op_ == 4 ? 4 : 5, RAX, false), set32(rd, RAX);
            case 7: return get(RAX, rt), get(RCX, rs, false), alui(AND, reg(RCX), 31), shift_cl(7, RAX, true), set32(rd, RAX);
            case 20: case 22: case 23: return get(RAX, rt), get(RCX, rs, false), shift_cl(op_ == 20 ? 4 : op_ == 22 ? 5 : 7, RAX, true), set(rd, RAX);
            case 32: case 34: case 44: case 46: {
                const u32 back = label();
                const bool wide = op_ >= 44;
                get(RAX, rs), get(RCX, rt), alu(op_ & 2 ? SUB : ADD, RAX, reg(RCX), wide), rare_late(O_, w, back), wide ? set(rd, RAX) : set32(rd, RAX), bind(back);
                return;
            }
            case 33: case 35:
                if (known[rs].is && known[rt].is) return set_known(rd, (u64)(s64)(s32)(op_ == 33 ? (u32)known[rs].v + (u32)known[rt].v : (u32)known[rs].v - (u32)known[rt].v));
                get(RAX, rs, false);
                if (rt) alu(op_ == 33 ? ADD : SUB, RAX, G(rt));
                return set32(rd, RAX);
            case 45: case 47:
                get(RAX, rs);
                if (rt) alu(op_ == 45 ? ADD : SUB, RAX, G(rt), true);
                return set(rd, RAX);
            case 36: case 37: case 38: case 39:
                get(RAX, rs);
                if (rt) alu(op_ == 36 ? AND : op_ == 38 ? XOR : OR, RAX, G(rt), true); else if (op_ == 36) zero(RAX);
                if (op_ == 39) op(true, 0xF7, 2, reg(RAX));
                return set(rd, RAX);
            case 42: case 43: return get(RAX, rs), get(RCX, rt), alu(CMP, RAX, reg(RCX), true), setcc(op_ == 42 ? L_ : B_, RAX), set(rd, RAX);
            case 56: case 58: case 59: case 60: case 62: case 63:
                get(RAX, rt), shift((op_ & 3) == 0 ? 4 : (op_ & 3) == 2 ? 5 : 7, RAX, sa + (op_ >= 60 ? 32 : 0), true);
                return set(rd, RAX);
        }
        rare(w);
    }

    // ---- where it goes on
    void leave_at(u32 to_) { imm(RAX, to_), far_jmp(k.leave[0]); }
    void idles(u32 to_) { sti(C(idle), 1), leave_at(to_); }
    void link(u32 to_) {  // the branch that's patched, and what it does until then
        if (!is_fixed(to_)) return imm(RAX, to_), dispatch();
        const u32 site = here(), l = label();
        jmp(l);
        late.push_back([this, site, l, to_] { bind(l), u.links.push_back({site, here(), to_}), leave_at(to_); });
    }
    void go(u32 to_, u32 next) {
        if (const auto h = heads.find(to_); h == heads.end()) return link(to_);
        else if (to_ != next) jmp(to_ > pc0 ? h->second.inner : h->second.door);
    }
    void go_if(u32 cc, u32 to_, bool idle) {
        if (const auto h = heads.find(to_); h != heads.end() && !idle) return jcc(cc, to_ > pc0 ? h->second.inner : h->second.door);
        const u32 l = label();
        jcc(cc, l);
        late.push_back([this, l, to_, idle] { bind(l), idle ? idles(to_) : link(to_); });
    }
    // The comparison a branch makes: the condition that's so if it goes
    u32 compared(u32 w) {
        const u32 op_ = w >> 26 & ~16u, rs = w >> 21 & 31, rt = w >> 16 & 31;
        if (w >> 26 == 17) return testi(C(fcr31), 1 << 23), rt & 1 ? NE_ : E_;
        const bool both = w >> 26 != 1 && (op_ == 4 || op_ == 5);
        if (both) { get(RAX, rs); if (rt) alu(CMP, RAX, G(rt), true); else test(RAX, RAX, true); return op_ == 4 ? E_ : NE_; }
        if (rs) alui(CMP, G(rs), 0, true); else zero(RAX), test(RAX, RAX, true);
        if (w >> 26 == 1) return rt & 1 ? GE_ : L_;
        return op_ == 6 ? LE_ : G_;
    }
    void delay_slot() { in_slot = true, at_++, plain(word(at_)), at_--, in_slot = false; }
    void terminator(u32 w, u32 next) {
        const u32 op_ = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31, here_ = pc(), slot_word = word(at_ + 1);
        const u32 near = here_ + 4 + ((u32)(s16)w << 2), after = here_ + 8;
        if (op_ == 2 || op_ == 3 || op_ == 0) {
            u32 to_ = ((here_ + 4) & 0xF0000000) | (w & 0x03FFFFFF) << 2;
            bool is = op_ != 0;
            const u32 link_to = op_ == 3 ? 31 : op_ == 0 && (w & 63) == 9 ? w >> 11 & 31 : 0;
            if (!is && known[rs].is) is = true, to_ = (u32)known[rs].v;
            const bool put_by = !is && (writes(slot_word) == rs || link_to == rs);
            if (put_by) get(RAX, rs, false), st(room(1), RAX);
            if (link_to) set_known(link_to, (u64)(s64)(s32)after);
            if (op_ == 2 && to_ == here_ && !slot_word) return idles(here_);
            delay_slot();
            if (is) return go(to_, next);
            if (put_by) ld(RAX, room(1)); else get(RAX, rs, false);
            return dispatch();
        }
        const bool likely = op_ == 1 || op_ == 17 ? rt & 2 : op_ & 16, links = op_ == 1 && rt & 16;
        const bool always = ((op_ & ~16u) == 4 && op_ != 17 && op_ != 1 && rs == rt) || (op_ == 1 && !rs && rt & 1) || ((op_ & ~16u) == 6 && op_ != 17 && !rs);
        const bool idle = near == here_ && !slot_word;
        if (op_ == 17) may_use_floats(w);
        if (always) {
            if (links) set_known(31, (u64)(s64)(s32)after);
            if (idle) return idles(here_);
            return delay_slot(), go(near, next);
        }
        if (likely) {
            const u32 cc = compared(w) ^ 1;
            if (links) setcc(cc, RCX), set_known(31, (u64)(s64)(s32)after), test(RCX, RCX), go_if(NE_, after, false);
            else go_if(cc, after, false);
            delay_slot();
            if (idle) return idles(here_);
            return go(near, next);
        }
        const u32 wr = writes(slot_word), so = slot_word >> 26;
        const bool changes = (wr && (wr == rs || ((op_ & ~16u) < 6 && op_ != 1 && op_ != 17 && wr == rt))) || (op_ == 17 && so == 17) || links;
        if (changes) {
            setcc(compared(w), RAX), st(room(0), RAX);
            if (links) set_known(31, (u64)(s64)(s32)after);
            delay_slot(), alui(CMP, room(0), 0), go_if(NE_, near, idle);
        } else delay_slot(), go_if(compared(w), near, idle);
        go(after, next);
    }

    void make(const std::vector<Code::Block> &blocks) {
        for (const auto &b : blocks) heads[b.pc] = {label(), label()};
        for (size_t q = 0; q < blocks.size(); q++) {
            const auto &b = blocks[q];
            const u32 next = q + 1 < blocks.size() ? blocks[q + 1].pc : 0;
            const Head h = heads[b.pc];
            forget(), floats = false, pc0 = b.pc, n = b.n, at_ = 0;
            bind(h.door), u.doors.push_back({b.pc, here()});
            const u32 l = label();
            test(R12, R12), jcc(LE_, l);
            late.push_back([this, l, to_ = b.pc] { bind(l), leave_at(to_); });
            bind(h.inner), alui(SUB, reg(R12), b.n);
            bool ended = false;
            for (; at_ < n; at_++) {
                const u32 w = word(at_);
                if (is_branch(w) && at_ + 1 < n) { terminator(w, next), ended = true; break; }
                plain(w);
                if (is_eret(w) || stops(w)) { leave_at(pc()), ended = true; break; }  // (it never comes back from there)
            }
            if (!ended) go(b.pc + 4 * b.n, next);
        }
        for (size_t q = 0; q < late.size(); q++) { const auto f = std::move(late[q]); f(); }
        fix();
    }
};

}  // namespace

void Code::fixed() {
    Writer w;
#ifdef _WIN32
    constexpr int a0 = RCX, a1 = RDX, a2 = R8, a3 = R9;
#else
    constexpr int a0 = RDI, a1 = RSI, a2 = RDX, a3 = RCX;
#endif
    const u32 first = w.label();
    w.jmp(first);
    // eax: where the program goes on
    leave[0] = leave[1] = w.here();
    w.st(C(pc), RAX), w.st(C(cycles), R12);
    const u32 done = w.here();
    w.mxcsr(room(2)), w.b1(0x41), w.b1(0x5C), w.b1(0x5B), w.b1(0x5D), w.b1(0xC3);  // pop r12, rbx, rbp; ret
    // What's called finds the steps as they are at that instruction, those after it in its block given back (r9d: how many)
    constexpr int ROOM = 56;
    const auto begins = [&] { w.alui(SUB, reg(RSP), ROOM, true), w.st(inmem(RSP, 40), R9), w.alu(ADD, R12, reg(R9)), w.st(C(cycles), R12), w.mxcsr(room(2)); };
    const auto ends = [&] {
        const u32 l = w.label();
        w.ld(R12, C(cycles)), w.alui(CMP, C(left), 0), w.jcc(NE_, l);
        w.alu(SUB, R12, inmem(RSP, 40)), w.mxcsr(C(mode)), w.alui(ADD, reg(RSP), ROOM, true), w.b1(0xC3);
        w.bind(l), w.alui(ADD, reg(RSP), ROOM + 8, true), w.far_jmp(done);  // (an exception: it goes on somewhere else)
    };
    const auto self = [&] { w.op(true, 0x8D, a0, inmem(RBP, -BIAS)); };
    // ecx: the instruction, edx: its address (odd: in a delay slot), r8d: the steps after it in its block
    rare[0] = rare[1] = w.here();
    w.ld(R9, reg(R8)), begins();
    w.ld(R10, reg(RCX)), w.ld(R11, reg(RDX)), w.ld(a1, reg(R10)), w.ld(a2, reg(R11)), self(), w.op(false, 0xFF, 2, C(rare)), ends();
    // eax: the address, edx: the size and the steps after it, r8d: where it is, r10: what's written
    for (const bool writes_ : {false, true}) {
        (writes_ ? write : read)[0] = (writes_ ? write : read)[1] = w.here();
        w.ld(R9, reg(RDX)), w.shift(5, R9, 8, false), begins();
        w.ld(R11, reg(R8));
#ifdef _WIN32
        if (writes_) w.st(inmem(RSP, 32), R10, true);
        w.ld(a2, reg(RDX)), w.ld(a1, reg(RAX)), w.ld(a3, reg(R11));
#else
        if (writes_) w.ld(R8, reg(R10), true);
        w.ld(a1, reg(RAX)), w.ld(a3, reg(R11));  // (the size is there)
#endif
        self(), w.op(false, 0xFF, 2, writes_ ? C(write) : C(read)), ends();
    }
    w.bind(first), w.far_jmp(leave[0]);
    enter = w.here();
    w.b1(0x55), w.b1(0x53), w.b1(0x41), w.b1(0x54);  // push rbp, rbx, r12: the stack is a multiple of 16 then
    w.op(true, 0x8D, RBP, inmem(a0, BIAS)), w.ld(RBX, C(ram), true), w.op(false, 0x0FAE, 3, room(2));
    w.ld(RAX, C(fcr31)), w.mode(), w.st(C(mode), RCX), w.mxcsr(C(mode)), w.ld(R12, C(cycles)), w.ld(RAX, C(pc)), w.dispatch();
    w.fix();
    memcpy(rw, w.o.data(), w.o.size()), size = ((u32)w.o.size() + 63) & ~63u;
}

bool Code::make(Unit &u, const std::vector<Block> &blocks, const std::unordered_map<u32, u32> &words) {
    Maker m(*this, u, words);
    u.host = m.host = (size + 15) & ~15u;
    m.make(blocks);
    u.bytes = (u32)m.o.size();
    if (u.host + u.bytes > cap) return false;
    memcpy(rw + u.host, m.o.data(), u.bytes);
    return size = u.host + u.bytes, true;
}
void Code::patch(u32 site, u32 to) { Writer::put_u32(rw + site + 1, to - (site + 5)); }

}  // namespace n64
#endif
