// The coprocessor's translator: a program of its is translated by what can be reached from where it's gone into, block by block, to AArch64.
//
// x19 RspCpu, x20 its data, w21 the instructions left before coming back, x22 where each instruction's code is, x23 the code's memory. As many of its
// registers as fit have one of ours each, the ones its program uses the most. The vector unit's (and the accumulators and the flags, a register for each
// kind) are in ours only inside a block, and what nobody reads after isn't written, or even made: most of what an instruction leaves there is for nobody.
// The eight numbers of an accumulator's 32 highest bits are in two registers, in order; the 16 lowest are in another.
#ifdef __aarch64__
#include <algorithm>
#include <functional>
#include <map>
#include <set>

#include "../src/ppc/a64.h"
#include "machine.h"
#include "rsp.h"
#include "translate.h"

namespace n64 {
using namespace a64;
namespace {

constexpr u32 CPU = 19, DATA = 20, LEFT = 21, TABLE = 22, CODE = 23, LINK = 30, TAKEN = 16, TARGET = 17;
constexpr u8 k_homes[] = {24, 25, 26, 27, 28, 29, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
#define OFF(f) ((u32)offsetof(RspCpu, f))

// of eight numbers of 16 bits, or four of 32
constexpr u32 ADD_H = 0x4E608400, SUB_H = 0x6E608400, CMEQ_H = 0x6E608C00, CMGT_H = 0x4E603400, CMGE_H = 0x4E603C00, CMHI_H = 0x6E603400, CMHS_H = 0x6E603C00;
constexpr u32 SMAX_H = 0x4E606400, SMIN_H = 0x4E606C00, SQADD_H = 0x4E600C00, SQSUB_H = 0x4E602C00, SQRDMULH_H = 0x6E60B400, MUL_H = 0x4E609C00;
constexpr u32 V_AND = 0x4E201C00, V_BIC = 0x4E601C00, V_ORR = 0x4EA01C00, V_ORN = 0x4EE01C00, V_EOR = 0x6E201C00, V_BSL = 0x6E601C00, V_BIT = 0x6EA01C00, V_NOT = 0x6E205800;
constexpr u32 SMULL_S = 0x0E60C000, UMULL_S = 0x2E60C000, SMLAL_S = 0x0E608000, SADDW_S = 0x0E601000, SSUBW_S = 0x0E603000, HALF2 = 1u << 30;
constexpr u32 CMLT0_H = 0x4E60A800, CMEQ0_H = 0x4E609800, CMGE0_H = 0x6E608800, CMLE0_H = 0x6E609800, REV16_B = 0x4E201800, SQXTN_H = 0x0E614800;
constexpr u32 UZP1_H = 0x4E401800, UZP2_H = 0x4E405800, TRN1_H = 0x4E402800, TRN2_H = 0x4E406800, TRN1_S = 0x4E802800, TRN2_S = 0x4E806800;
constexpr u32 SSHR_H15 = 0x4F110400, SHL_H1 = 0x4F115400, SSRA_S15 = 0x4F311400, SRSHR_S15 = 0x4F312400, SSHLL_S0 = 0x0F10A400;
constexpr u32 V_ZERO = 0x6F00E400, TOP_BIT_H = 0x4F04A400;
constexpr u32 dup_h(u32 d, u32 n, u32 i) { return 0x4E000400 | (i << 2 | 2) << 16 | n << 5 | d; }
constexpr u32 ins_h(u32 d, u32 i, u32 n, u32 j) { return 0x6E000400 | (i << 2 | 2) << 16 | j << 1 << 11 | n << 5 | d; }
constexpr u32 ins_hw(u32 d, u32 i, u32 n) { return 0x4E001C00 | (i << 2 | 2) << 16 | n << 5 | d; }
constexpr u32 ins_bw(u32 d, u32 i, u32 n) { return 0x4E001C00 | (i << 1 | 1) << 16 | n << 5 | d; }
constexpr u32 smov_h(u32 d, u32 n, u32 i) { return 0x0E002C00 | (i << 2 | 2) << 16 | n << 5 | d; }
constexpr u32 umov_b(u32 d, u32 n, u32 i) { return 0x0E003C00 | (i << 1 | 1) << 16 | n << 5 | d; }
constexpr u32 dup_d(u32 d, u32 n, u32 i) { return 0x4E000400 | (i << 4 | 8) << 16 | n << 5 | d; }
constexpr u32 dup_s(u32 d, u32 n, u32 i) { return 0x4E000400 | (i << 3 | 4) << 16 | n << 5 | d; }

// What there is besides the 32 registers, by number
enum : u32 { T0 = 32, T1, ACC_LOW, CARRY, NE_, LT_, GE_, VCE, NAMES };
constexpr u64 bit(u32 n) { return 1ull << n; }
constexpr u64 TOP = bit(T0) | bit(T1), FLAGS = bit(CARRY) | bit(NE_) | bit(LT_) | bit(GE_) | bit(VCE), ALL = (1ull << NAMES) - 1;
constexpr u32 place(u32 n) { return n < 32 ? 128 + 16 * n : n < CARRY ? 640 + 16 * (n - 32) : 688 + 16 * (n - CARRY); }
static_assert(offsetof(RspCpu, vr) == 128 && offsetof(RspCpu, acc) == 640 && offsetof(RspCpu, vco_carry) == 688 && offsetof(RspCpu, vco_ne) == 704 && offsetof(RspCpu, vcc_lt) == 720 && offsetof(RspCpu, vcc_ge) == 736 && offsetof(RspCpu, vce) == 752);

// ---- of an instruction
inline bool is_jump(u32 w) { const u32 op = w >> 26; return (op >= 1 && op <= 7) || (op == 0 && ((w & 63) == 8 || (w & 63) == 9)); }
inline bool is_break(u32 w) { return w >> 26 == 0 && (w & 63) == 13; }
inline bool is_compute(u32 w) { return w >> 26 == 18 && w >> 25 & 1; }
bool is_rare(u32 w) {  // a vector unit's that C++ does
    const u32 op = w >> 26, e = w >> 7 & 15;
    if (is_compute(w)) {
        const u32 f = w & 63;
        return f == 2 || f == 3 || f == 0xA || f == 0xB || f == 0x12 || (f >= 0x16 && f <= 0x1C) || f == 0x1E || f == 0x1F || f == 0x2E || f == 0x2F || f == 0x30 || f == 0x31 || f == 0x32 || (f >= 0x34 && f <= 0x36) || (f > 0x37 && f != 0x3F) || (f == 0x1D && (w >> 21 & 15) - 8 > 2);
    }
    if (op == 18) { const u32 k = w >> 21 & 15; return k == 2 || k == 6 || ((k == 0 || k == 4) && e & 1); }
    if (op == 50 || op == 58) switch (w >> 11 & 31) {
        case 0: return false;
        case 1: return e & 1;
        case 2: return e & 3;
        case 3: return e & 7;
        case 4: case 5: return e;
        default: return true;
    }
    return false;
}
// which of the program's own registers it writes; 0: none
u32 writes(u32 w) {
    const u32 op = w >> 26;
    if (op == 0) return (w & 63) == 8 || (w & 63) == 13 ? 0 : w >> 11 & 31;
    if (op == 3 || (op == 1 && w >> 20 & 1)) return 31;
    if ((op >= 8 && op <= 15) || (op >= 32 && op <= 39)) return w >> 16 & 31;
    if (op == 16 && !(w >> 21 & 31)) return w >> 16 & 31;
    if (op == 18 && (w >> 21 & 31) <= 2) return w >> 16 & 31;
    return 0;
}
struct Does { u64 reads = 0, writes = 0; };
Does does(u32 w) {
    const u32 op = w >> 26, vt = w >> 16 & 31, vs = w >> 11 & 31, vd = w >> 6 & 31;
    if (op != 18 && op != 50 && op != 58) return {};
    if (is_rare(w)) return {ALL, 0};
    if (op == 50) return {bit(vt), 0};
    if (op == 58) return {bit(vt), 0};
    if (!is_compute(w)) return {bit(vs), 0};
    const u64 st = bit(vt) | bit(vs), d = bit(vd) | bit(ACC_LOW), co = bit(CARRY) | bit(NE_);
    switch (const u32 f = w & 63) {
        case 0: case 1: case 4: case 5: case 6: case 7: return {st, d | TOP};
        case 8: case 9: case 12: case 13: case 14: return {st | TOP | bit(ACC_LOW), d | TOP};
        case 15: return {st | TOP, bit(vd) | TOP};
        case 16: case 17: return {st | bit(CARRY), d | co};
        case 19: return {st, d};
        case 20: case 21: return {st, d | co};
        case 29: return {(w >> 21 & 15) == 10 ? bit(ACC_LOW) : TOP, bit(vd)};
        case 32: case 33: case 34: case 35: return {st | co, d | FLAGS};
        case 36: return {st | FLAGS, d | FLAGS};
        case 37: case 38: return {st, d | FLAGS};
        case 39: return {st | bit(LT_), d | co};
        case 51: return {bit(vt) | bit(vd), bit(ACC_LOW)};
        case 55: case 63: return {};
        default: return f >= 40 && f <= 45 ? Does{st, d} : Does{ALL, 0};
    }
}

struct Block { u32 pc, n; bool steps; u64 in = ALL, out = ALL; };  // steps: its last ones are done one by one, in C++

struct Maker {
    Code &k;
    Rsp &r;
    Rsp::Made &p;
    const u8 *const program;
    std::vector<u32> o;
    u32 host = 0;
    struct Fix { u32 at, label; };
    std::vector<Fix> fixes;
    std::vector<s32> labels;
    std::vector<std::function<void()>> late;
    Maker(Code &k_, Rsp &r_, Rsp::Made &p_) : k(k_), r(r_), p(p_), program(r_.m.sp_mem + 0x1000), host((k_.size + 15) & ~15u) {}

    u32 word(u32 pc) const { return be32(program + (pc & 0xFFC)); }
    u32 here() const { return host + 4 * (u32)o.size(); }
    void e(u32 w) { o.push_back(w); }
    u32 label() { return labels.push_back(-1), (u32)labels.size() - 1; }
    void bind(u32 l) { labels[l] = (s32)o.size(); }
    void branch(u32 op, u32 l) { fixes.push_back({(u32)o.size(), l}), e(op); }
    void far(u32 op, u32 to) { e(op | ((u32)((s32)(to - here()) / 4) & 0x3FFFFFF)); }
    void fix() {
        for (const Fix &f : fixes) {
            const s32 d = labels[f.label] - (s32)f.at;
            u32 &w = o[f.at];
            w |= (w & 0x7C000000) == 0x14000000 ? (u32)d & 0x3FFFFFF : ((u32)d & 0x7FFFF) << 5;
        }
        fixes.clear();
    }
    bool done() {
        fix();
        if (host + 4 * o.size() + 65536 > k.cap) return k.full = true, false;
        return memcpy(k.rw + host, o.data(), 4 * o.size()), code_flush(k.rw + host, k.rx + host, 4 * (u32)o.size()), k.size = host + 4 * (u32)o.size(), true;
    }
    void imm(u32 d, u32 v) {
        if (v >> 16 == 0xFFFF) return e(movn(d, ~v & 0xFFFF));
        if (!(v & 0xFFFF) && v) return e(movz(d, v >> 16, 1));
        e(movz(d, v & 0xFFFF));
        if (v >> 16) e(movk(d, v >> 16, 1));
    }

    // ---- its own registers
    bool is[32]; u32 value[32];  // (what's known of them inside a block)
    u32 get(u32 x, u32 tmp) {
        if (!x) return ZR;
        if (p.home[x] >= 0) return (u32)p.home[x];
        return e(mem_at(LDR, tmp, CPU, 4 * x)), tmp;
    }
    u32 to(u32 x, u32 tmp) const { return p.home[x] >= 0 ? (u32)p.home[x] : tmp; }
    void set(u32 x, u32 from) { is[x] = false; if (p.home[x] < 0) e(mem_at(STR, from, CPU, 4 * x)); }
    void set_known(u32 x, u32 v) { if (!x) return; const u32 d = to(x, 0); imm(d, v), set(x, d), is[x] = true, value[x] = v; }

    // ---- the vector unit's
    struct Held { s8 in = -1; bool dirty = false, zero = false; } held[NAMES];
    s16 who[32];       // what each of ours has: -1 nothing, -2 something for a while
    u32 used[32], clock = 0;
    u64 need = ALL;    // what somebody reads after the instruction that's being done
    bool wanted(u32 n) const { return need >> n & 1; }
    void forget() {
        for (Held &h : held) h = {};
        for (u32 v = 0; v < 32; v++) who[v] = -1, used[v] = 0;
    }
    void store(u32 n) {
        Held &h = held[n];
        if (!h.dirty) return;
        if (h.zero) e(V_ZERO | 0), e(ls(false, Q, 0, CPU, place(n)));
        else e(ls(false, Q, (u32)h.in, CPU, place(n)));
        h.dirty = false;
    }
    u32 room() {
        u32 best = 0;
        for (u32 v = 4; v < 32; v++) {
            if (who[v] == -1) return used[v] = clock, v;
            if (used[v] < clock && (!best || used[v] < used[best])) best = v;
        }
        if (who[best] >= 0) store((u32)who[best]), held[who[best]] = {};
        return used[best] = clock, who[best] = -1, best;
    }
    u32 use(u32 n) {
        Held &h = held[n];
        if (h.zero) { const u32 v = room(); e(V_ZERO | v), h.in = (s8)v, h.zero = false, who[v] = (s16)n; }
        else if (h.in < 0) { const u32 v = room(); e(ls(true, Q, v, CPU, place(n))), h.in = (s8)v, who[v] = (s16)n; }
        return used[h.in] = clock, (u32)h.in;
    }
    u32 def(u32 n) {
        Held &h = held[n];
        h.zero = false;
        if (h.in < 0) { const u32 v = room(); h.in = (s8)v, who[v] = (s16)n; }
        return h.dirty = true, used[h.in] = clock, (u32)h.in;
    }
    u32 change(u32 n) { const u32 v = use(n); return held[n].dirty = true, v; }
    u32 spare() { const u32 v = room(); return who[v] = -2, v; }
    void zero(u32 n) {
        Held &h = held[n];
        if (h.in >= 0) who[h.in] = -1;
        h = {-1, true, true};
    }
    bool is_zero(u32 n) const { return held[n].zero; }
    void flush(u64 only) {
        for (u32 n = 0; n < NAMES; n++) if (held[n].dirty) { if (only >> n & 1) store(n); else held[n].dirty = false; }
    }
    void vmov_(u32 d, u32 n) { if (d != n) e(rrr(V_ORR, d, n, n)); }

    // the second operand's elements as it asks for them
    u32 spread(u32 v, u32 x) {
        if (x < 2) return v;
        if (x >= 8) return e(dup_h(3, v, x & 7)), 3;
        if (x < 4) return e(rrr(x & 1 ? TRN2_H : TRN1_H, 3, v, v)), 3;
        return e(rrr(x & 1 ? TRN2_H : TRN1_H, 3, v, v)), e(rrr(x & 2 ? TRN2_S : TRN1_S, 3, 3, 3)), 3;
    }
    void clamp_signed(u32 d, u32 a, u32 b) { e(rr(SQXTN_H, d, a)), e(rr(SQXTN_H | HALF2, d, b)); }
    void clamp_unsigned(u32 d) {  // (of what's at the top)
        const u32 a = use(T0), b = use(T1);
        e(rrr(UZP2_H, 0, a, b)), e(rrr(UZP1_H, 1, a, b)), e(rr(SSHR_H15, 2, 1)), e(rrr(CMEQ_H, 2, 2, 0)), e(rrr(V_ORN, 1, 1, 2)), e(rr(SSHR_H15, 0, 0)), e(rrr(V_BIC, d, 1, 0));
    }
    void clamp_low(u32 d) {
        const u32 a = use(T0), b = use(T1), lo = use(ACC_LOW);
        e(rrr(UZP2_H, 0, a, b)), e(rrr(UZP1_H, 1, a, b)), e(rr(SSHR_H15, 1, 1)), e(rrr(CMEQ_H, 1, 1, 0)), e(rr(SSHR_H15, 0, 0)), e(rr(V_NOT, d, 0)), e(rrr(V_BIT, d, lo, 1));
    }
    void carry_on(u32 more) {  // `more` is added to the lowest part, and what it carries to the top; it's lost
        const u32 lo = change(ACC_LOW), a = change(T0), b = change(T1);
        e(rrr(ADD_H, lo, lo, more)), e(rrr(CMHI_H, more, more, lo)), e(rrr(SSUBW_S, a, a, more)), e(rrr(SSUBW_S | HALF2, b, b, more));
    }
    void select(u32 vd, u32 m, u32 s, u32 t) {  // the element of s where the mask is, t's elsewhere
        vmov_(0, m), e(rrr(V_BSL, 0, s, t));
        result(vd, 0);
    }
    void result(u32 vd, u32 from) {
        if (wanted(ACC_LOW)) vmov_(def(ACC_LOW), from);
        if (wanted(vd)) vmov_(def(vd), from);
    }
    void no_carry() { zero(CARRY), zero(NE_); }

    void compute(u32 w) {
        const u32 x = w >> 21 & 15, f = w & 63, vd = w >> 6 & 31, vs = w >> 11 & 31, vt = w >> 16 & 31;
        if (f == 55 || f == 63) return;
        const bool top = wanted(T0) || wanted(T1), low = wanted(ACC_LOW), res = wanted(vd);
        if (f == 29) {
            if (!res) return;
            if (x == 10) { const u32 a = use(ACC_LOW); return vmov_(def(vd), a); }
            const u32 a = use(T0), b = use(T1);
            return e(rrr(x == 8 ? UZP2_H : UZP1_H, def(vd), a, b));
        }
        if (f == 51) {
            const u32 t = spread(use(vt), x);
            if (res) { vmov_(0, t); const u32 d = change(vd); e(ins_h(d, vs & 7, 0, vs & 7)); if (low) vmov_(def(ACC_LOW), 0); }
            else if (low) vmov_(def(ACC_LOW), t);
            return;
        }
        const u32 s = use(vs), t = spread(use(vt), x);
        switch (f) {
            case 0: case 1:
                if (top || low || f) {
                    e(rrr(SMULL_S, 0, s, t)), e(rrr(SMULL_S | HALF2, 1, s, t));
                    if (low) { const u32 lo = def(ACC_LOW); e(rrr(UZP1_H, 2, 0, 1)), e(rr(SHL_H1, 2, 2)), e(TOP_BIT_H | lo), e(rrr(V_EOR, lo, lo, 2)); }
                    if (top || f) e(rr(SRSHR_S15, def(T0), 0)), e(rr(SRSHR_S15, def(T1), 1));
                }
                if (res) { if (f) clamp_unsigned(def(vd)); else e(rrr(SQRDMULH_H, def(vd), s, t)); }
                break;
            case 4:
                e(rrr(UMULL_S, 0, s, t)), e(rrr(UMULL_S | HALF2, 1, s, t)), e(rrr(UZP2_H, 0, 0, 1)), result(vd, 0);
                zero(T0), zero(T1);
                break;
            case 5:
                e(rrr(SMULL_S, 0, s, t)), e(rrr(SMULL_S | HALF2, 1, s, t));
                e(rrr(UZP2_H, 2, 0, 1));
                if (low) e(rrr(UZP1_H, def(ACC_LOW), 0, 1));
                e(rr(SSHR_H15, 0, t)), e(rrr(V_AND, 0, 0, s)), e(rrr(ADD_H, 2, 2, 0));
                if (top) e(rr(SSHLL_S0, def(T0), 2)), e(rr(SSHLL_S0 | HALF2, def(T1), 2));
                if (res) vmov_(def(vd), 2);
                break;
            case 6:
                if (top) {
                    e(rrr(SMULL_S, 0, s, t)), e(rrr(SMULL_S | HALF2, 1, s, t)), e(rrr(UZP2_H, 2, 0, 1)), e(rr(SSHR_H15, 1, s)), e(rrr(V_AND, 1, 1, t)), e(rrr(ADD_H, 2, 2, 1));
                    e(rr(SSHLL_S0, def(T0), 2)), e(rr(SSHLL_S0 | HALF2, def(T1), 2));
                }
                e(rrr(MUL_H, 0, s, t)), result(vd, 0);
                break;
            case 7: {
                const u32 a = top ? def(T0) : 0, b = top ? def(T1) : 1;
                e(rrr(SMULL_S, a, s, t)), e(rrr(SMULL_S | HALF2, b, s, t)), zero(ACC_LOW);
                if (res) clamp_signed(0, a, b), vmov_(def(vd), 0);
                break;
            }
            case 8: case 9: {
                e(rrr(SMULL_S, 0, s, t)), e(rrr(SMULL_S | HALF2, 1, s, t)), e(rrr(UZP1_H, 2, 0, 1)), e(rr(SHL_H1, 2, 2));
                const u32 a = change(T0), b = change(T1);
                e(rr(SSRA_S15, a, 0)), e(rr(SSRA_S15, b, 1)), carry_on(2);
                if (res) { if (f & 1) clamp_unsigned(def(vd)); else clamp_signed(def(vd), a, b); }
                break;
            }
            case 12:
                e(rrr(UMULL_S, 0, s, t)), e(rrr(UMULL_S | HALF2, 1, s, t)), e(rrr(UZP2_H, 2, 0, 1)), carry_on(2);
                if (res) clamp_low(def(vd));
                break;
            case 13: case 14: {
                const u32 a = change(T0), b = change(T1), with = f == 13 ? t : s, other = f == 13 ? s : t;  // (with: the one without a sign)
                e(rrr(SMULL_S, 0, s, t)), e(rrr(SMULL_S | HALF2, 1, s, t)), e(rrr(UZP1_H, 2, 0, 1)), e(rrr(UZP2_H, 0, 0, 1));
                e(rr(SSHR_H15, 1, with)), e(rrr(V_AND, 1, 1, other)), e(rrr(ADD_H, 0, 0, 1)), e(rrr(SADDW_S, a, a, 0)), e(rrr(SADDW_S | HALF2, b, b, 0)), carry_on(2);
                if (res) { if (f == 13) clamp_signed(def(vd), a, b); else clamp_low(def(vd)); }
                break;
            }
            case 15: {
                const u32 a = change(T0), b = change(T1);
                e(rrr(SMLAL_S, a, s, t)), e(rrr(SMLAL_S | HALF2, b, s, t));
                if (res) clamp_signed(def(vd), a, b);
                break;
            }
            case 16:
                if (is_zero(CARRY)) {
                    if (low) e(rrr(ADD_H, def(ACC_LOW), s, t));
                    if (res) e(rrr(SQADD_H, def(vd), s, t));
                } else {
                    const u32 c = use(CARRY);
                    if (low) e(rrr(ADD_H, 0, s, t)), e(rrr(SUB_H, def(ACC_LOW), 0, c));
                    if (res) e(rrr(SMIN_H, 0, s, t)), e(rrr(SMAX_H, 1, s, t)), e(rrr(SQSUB_H, 0, 0, c)), e(rrr(SQADD_H, def(vd), 0, 1));
                }
                no_carry();
                break;
            case 17:
                if (is_zero(CARRY)) {
                    if (low) e(rrr(SUB_H, def(ACC_LOW), s, t));
                    if (res) e(rrr(SQSUB_H, def(vd), s, t));
                } else {
                    const u32 c = use(CARRY);
                    e(rrr(SUB_H, 0, t, c));
                    if (low) e(rrr(SUB_H, def(ACC_LOW), s, 0));
                    if (res) e(rrr(SQSUB_H, 1, t, c)), e(rrr(CMGT_H, 2, 1, 0)), e(rrr(SQSUB_H, 1, s, 1)), e(rrr(SQADD_H, def(vd), 1, 2));
                }
                no_carry();
                break;
            case 19:
                e(rr(SSHR_H15, 0, s)), e(rrr(V_EOR, 1, t, 0)), e(rr(CMEQ0_H, 2, s)), e(rrr(V_BIC, 1, 1, 2));
                if (low) e(rrr(SUB_H, def(ACC_LOW), 1, 0));
                if (res) e(rrr(SQSUB_H, def(vd), 1, 0));
                break;
            case 20:
                e(rrr(ADD_H, 0, s, t));
                if (wanted(CARRY)) e(rrr(CMHI_H, def(CARRY), s, 0));
                zero(NE_), result(vd, 0);
                break;
            case 21:
                if (wanted(CARRY)) e(rrr(CMHI_H, def(CARRY), t, s));
                if (wanted(NE_)) { const u32 n = def(NE_); e(rrr(CMEQ_H, n, s, t)), e(rr(V_NOT, n, n)); }
                e(rrr(SUB_H, 0, s, t)), result(vd, 0);
                break;
            case 32: case 33: case 34: case 35: {
                const bool no_ne = is_zero(NE_), none = no_ne || is_zero(CARRY);
                u32 m = spare();
                if (f == 33 || f == 34) {
                    e(rrr(CMEQ_H, m, s, t));
                    if (f == 34) e(rr(V_NOT, m, m));
                    if (!no_ne) e(rrr(f == 33 ? V_BIC : V_ORR, m, m, use(NE_)));
                } else if (none) e(f == 32 ? rrr(CMGT_H, m, t, s) : rrr(CMGE_H, m, s, t));
                else {
                    e(rrr(V_AND, 1, use(CARRY), use(NE_))), e(rrr(CMEQ_H, 2, s, t)), e(rrr(f == 32 ? V_AND : V_BIC, 1, 2, 1));
                    e(f == 32 ? rrr(CMGT_H, m, t, s) : rrr(CMGT_H, m, s, t)), e(rrr(V_ORR, m, m, 1));
                }
                if (low || res) select(vd, m, s, t);
                if (wanted(LT_)) vmov_(def(LT_), m);
                else zero(LT_);
                zero(GE_), no_carry(), zero(VCE);
                break;
            }
            case 36: {  // vcl
                const u32 c = use(CARRY), ne = use(NE_), ce = use(VCE), lt = change(LT_), ge = change(GE_), neg = spare(), m = spare();
                e(rrr(ADD_H, 0, s, t)), e(rrr(CMHI_H, 1, s, 0)), e(rr(CMEQ0_H, 2, 0));              // (sum, over, none)
                e(rrr(V_BIC, 0, 2, 1)), e(rrr(V_ORN, 2, 2, 1)), vmov_(m, ce), e(rrr(V_BSL, m, 2, 0));  // none & ~over, none | ~over: le
                e(rrr(V_BIC, 0, c, ne)), e(rrr(V_BIT, lt, m, 0));
                e(rrr(V_ORR, 0, c, ne)), e(rrr(CMHS_H, 1, s, t)), e(rrr(V_BIT, 1, ge, 0)), vmov_(ge, 1);
                if (low || res) {
                    e(rr(0x6E60B800, neg, t));
                    vmov_(0, lt), e(rrr(V_BSL, 0, neg, s)), vmov_(1, ge), e(rrr(V_BSL, 1, t, s));
                    e(rrr(V_BIT, 1, 0, c)), result(vd, 1);
                }
                no_carry(), zero(VCE);
                break;
            }
            case 37: case 38: {  // vch, vcr
                const u32 other = spare(), le = spare(), ge = spare(), neg = spare(), away = spare();
                e(rrr(V_EOR, other, s, t)), e(rr(CMLT0_H, other, other)), e(rr(CMLT0_H, neg, t));
                if (f == 37) e(rrr(ADD_H, 0, s, t)), e(rr(CMLE0_H, le, 0)), e(rr(0x6E60B800, away, t));
                else e(rr(V_NOT, away, t)), e(rrr(SUB_H, 0, s, away)), e(rr(CMLE0_H, le, 0));  // (s + t + 1: s - ~t)
                e(rrr(SUB_H, 1, s, t)), e(rr(CMGE0_H, ge, 1));
                if (f == 37) {
                    if (wanted(VCE)) { const u32 v = def(VCE); e(0x6F07E7E0 | v), e(rrr(CMEQ_H, v, 0, v)), e(rrr(V_AND, v, v, other)); }
                    if (wanted(NE_)) {  // (the one of the two that says it isn't 0, and s isn't ~t)
                        vmov_(2, other), e(rrr(V_BSL, 2, 0, 1)), e(rr(CMEQ0_H, 2, 2));
                        const u32 v = def(NE_);
                        e(rr(V_NOT, 0, t)), e(rrr(CMEQ_H, 0, 0, s)), e(rrr(V_ORR, 2, 2, 0)), e(rr(V_NOT, v, 2));
                    }
                }
                if (low || res) {
                    vmov_(0, le), e(rrr(V_BSL, 0, away, s)), vmov_(1, ge), e(rrr(V_BSL, 1, t, s)), e(rrr(V_BIT, 1, 0, other));
                    vmov_(away, 1);
                }
                if (wanted(LT_)) { vmov_(0, other), e(rrr(V_BSL, 0, le, neg)), vmov_(def(LT_), 0); }
                if (wanted(GE_)) { vmov_(0, other), e(rrr(V_BSL, 0, neg, ge)), vmov_(def(GE_), 0); }
                if (f == 38) no_carry(), zero(VCE);
                else if (wanted(CARRY)) vmov_(def(CARRY), other);
                if (low || res) result(vd, away);
                break;
            }
            case 39: { const u32 m = use(LT_); if (low || res) select(vd, m, s, t); no_carry(); break; }
            case 40: case 41: case 42: case 43: case 44: case 45: {
                static constexpr u32 op[] = {V_AND, V_ORR, V_EOR};
                const u32 d = res ? def(vd) : 0;
                e(rrr(op[(f - 40) >> 1], d, s, t));
                if (f & 1) e(rr(V_NOT, d, d));
                if (low) vmov_(def(ACC_LOW), d);
                break;
            }
        }
        for (u32 v = 4; v < 32; v++) if (who[v] == -2) who[v] = -1;
    }

    // ---- calls: what's in the vector unit's registers is lost (`only`: what of it has to be in its place before)
    void rare(u32 w, u64 only) {
        r.rares++;
        flush(only), forget();
        imm(1, w), far(BL, p.rare);
        if (const u32 d = writes(w)) is[d] = false;
    }
    // An access that isn't as they nearly always are: it's done out of the way, and everything's as it was after
    void rare_late(u32 op, u32 w) {
        const u32 l = label(), back = label();
        branch(op, l), bind(back);
        std::vector<std::pair<u32, u32>> keep, again;
        for (u32 n = 0; n < NAMES; n++) if (held[n].in >= 0) { again.push_back({n, (u32)held[n].in}); if (held[n].dirty) keep.push_back({n, (u32)held[n].in}); }
        // (something of what's stored may be for nobody, and then it's where nobody looks)
        late.push_back([this, l, back, w, keep, again] {
            bind(l);
            for (const auto &[n, v] : keep) e(ls(false, Q, v, CPU, place(n)));
            imm(1, w), far(BL, p.rare);
            for (const auto &[n, v] : again) e(ls(true, Q, v, CPU, place(n)));
            branch(B_, back);
        });
    }

    // ---- memory. w0: where it is, or a place that's known, and then it's -1
    s32 address(u32 base, s32 off) {
        if (!base || is[base]) return (s32)(((base ? value[base] : 0) + (u32)off) & 0xFFF);
        u32 b = get(base, 0);
        if (off) {
            const u32 by = (u32)(off < 0 ? -off : off);
            if (add_imm_ok(by)) e(add_imm(off < 0 ? SUB : ADD, 0, b, by));
            else imm(1, (u32)off), e(dp(ADD, 0, b, 1));
            b = 0;
        }
        return e(logic_imm(AND, 0, b, 0xFFF)), -1;
    }
    void access(bool load, u32 size, u32 t, s32 a) {
        if (a >= 0 && ls_off_ok(size, a)) return e(ls(load, size, t, DATA, a));
        if (a >= 0) imm(0, (u32)a);
        e(ls_idx(load, size, t, DATA, 0));
    }
    void vector_access(u32 w) {
        const bool load = w >> 26 == 50;
        const u32 k_ = w >> 11 & 31, x = w >> 7 & 15, vt = w >> 16 & 31, base = w >> 21 & 31;
        const s32 off = (s32)(w << 25) >> 25, a = address(base, off << std::min(k_, 4u));
        if (load && !wanted(vt)) return;
        if (k_ >= 4) {
            if (a >= 0 && !(a & 15)) { if (k_ == 5) return; }
            else if (a >= 0) return rare(w, load ? ALL : ALL);
        }
        if (k_ == 5) { const u32 v = use(vt); if (load) held[vt].dirty = true; (void)v; e(logic_imm(ANDS, ZR, 0, 15)); return rare_late(BCOND | NE, w); }
        if (load) {
            if (k_ == 4) {
                if (a >= 0) { const u32 v = def(vt); access(true, Q, v, a); return e(rr(REV16_B, v, v)); }
                const u32 v = use(vt), back = label(), slow = label();
                held[vt].dirty = true;
                e(logic_imm(ANDS, ZR, 0, 15)), branch(BCOND | NE, slow);
                e(ls_idx(true, Q, v, DATA, 0)), e(rr(REV16_B, v, v)), bind(back);
                return slow_way(w, slow, back);
            }
            const u32 v = change(vt);
            if (k_ == 0) return access(true, 0, 1, a), e(ins_bw(v, x ^ 1, 1));
            access(true, F | k_, 0, a), e(rr(REV16_8B, 0, 0));
            return e(k_ == 1 ? ins_h(v, x >> 1, 0, 0) : k_ == 2 ? ins_s(v, x >> 2, 0, 0) : ins_d(v, x >> 3, 0, 0));
        }
        const u32 v = use(vt);
        if (k_ == 0) return e(umov_b(1, v, x ^ 1)), access(false, 0, 1, a);
        if (k_ == 4) {
            if (a >= 0) return e(rr(REV16_B, 0, v)), access(false, Q, 0, a);
            const u32 back = label(), slow = label();
            e(logic_imm(ANDS, ZR, 0, 15)), branch(BCOND | NE, slow);
            e(rr(REV16_B, 0, v)), e(ls_idx(false, Q, 0, DATA, 0)), bind(back);
            return slow_way(w, slow, back);
        }
        u32 from = v;
        if (x) e(k_ == 1 ? dup_h(0, v, x >> 1) : k_ == 2 ? dup_s(0, v, x >> 2) : dup_d(0, v, x >> 3)), from = 0;
        e(rr(REV16_8B, 0, from)), access(false, F | k_, 0, a);
    }
    void slow_way(u32 w, u32 slow, u32 back) {
        std::vector<std::pair<u32, u32>> keep, again;
        for (u32 n = 0; n < NAMES; n++) if (held[n].in >= 0) { again.push_back({n, (u32)held[n].in}); if (held[n].dirty) keep.push_back({n, (u32)held[n].in}); }
        late.push_back([this, slow, back, w, keep, again] {
            bind(slow);
            for (const auto &[n, v] : keep) e(ls(false, Q, v, CPU, place(n)));
            imm(1, w), far(BL, p.rare);
            for (const auto &[n, v] : again) e(ls(true, Q, v, CPU, place(n)));
            branch(B_, back);
        });
    }

    void scalar(u32 w, u32 pc) {
        const u32 op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31;
        const s32 im = (s16)w;
        const auto known = [&](u32 x) { return !x || is[x]; };
        const auto val = [&](u32 x) { return x ? value[x] : 0; };
        const auto three = [&](u32 i) { const u32 a = get(rs, 0), b = get(rt, 1), d = to(rd, 0); e(rrr(i, d, a, b)), set(rd, d); };
        switch (op) {
            case 0: {
                if (!rd) return;
                const u32 f = w & 63;
                if (f == 0 || f == 2 || f == 3) {
                    if (known(rt)) return set_known(rd, f == 0 ? val(rt) << sa : f == 2 ? val(rt) >> sa : (u32)((s32)val(rt) >> sa));
                    const u32 a = get(rt, 0), d = to(rd, 0);
                    return e(sa ? shift_imm(f == 0 ? LSL : f == 2 ? LSR : ASR, d, a, sa) : mov(d, a)), set(rd, d);
                }
                if (f == 4 || f == 6 || f == 7) { const u32 a = get(rs, 0), b = get(rt, 1), d = to(rd, 0); return e(rrr(f == 4 ? LSLV : f == 6 ? LSRV : ASRV, d, b, a)), set(rd, d); }
                if (f >= 32 && f <= 39) {
                    if (known(rs) && known(rt)) {
                        const u32 a = val(rs), b = val(rt);
                        return set_known(rd, f < 34 ? a + b : f < 36 ? a - b : f == 36 ? a & b : f == 37 ? a | b : f == 38 ? a ^ b : ~(a | b));
                    }
                    if (f == 39) { const u32 a = get(rs, 0), b = get(rt, 1), d = to(rd, 0); return e(rrr(ORR, d, a, b)), e(rrr(ORN, d, ZR, d)), set(rd, d); }
                    return three(f < 34 ? ADD : f < 36 ? SUB : f == 36 ? AND : f == 37 ? ORR : EOR);
                }
                if (f == 42 || f == 43) { const u32 a = get(rs, 0), b = get(rt, 1), d = to(rd, 0); return e(dp(SUBS, ZR, a, b)), e(cset(d, f == 42 ? LT : a64::LO)), set(rd, d); }
                return set_known(rd, 0), is[rd] = false, void();  // (never)
            }
            case 8: case 9: {
                if (!rt) return;
                if (known(rs)) return set_known(rt, val(rs) + (u32)im);
                const u32 a = get(rs, 0), d = to(rt, 0), by = (u32)(im < 0 ? -im : im);
                if (add_imm_ok(by)) e(im ? add_imm(im < 0 ? SUB : ADD, d, a, by) : mov(d, a));
                else imm(1, (u32)im), e(dp(ADD, d, a, 1));
                return set(rt, d);
            }
            case 10: case 11: {
                if (!rt) return;
                if (known(rs)) return set_known(rt, op == 10 ? (s32)val(rs) < im : val(rs) < (u32)im);
                const u32 a = get(rs, 0), d = to(rt, 0);
                if (im >= 0 && im < 4096) e(add_imm(SUBS, ZR, a, (u32)im));
                else imm(1, (u32)im), e(dp(SUBS, ZR, a, 1));
                return e(cset(d, op == 10 ? LT : a64::LO)), set(rt, d);
            }
            case 12: case 13: case 14: {
                if (!rt) return;
                const u32 v = (u16)w, i = op == 12 ? AND : op == 13 ? ORR : EOR;
                if (known(rs)) return set_known(rt, op == 12 ? val(rs) & v : op == 13 ? val(rs) | v : val(rs) ^ v);
                const u32 a = get(rs, 0), d = to(rt, 0);
                if (bitmask(v) != ~0u) e(logic_imm(i, d, a, v));
                else imm(1, v), e(dp(i, d, a, 1));
                return set(rt, d);
            }
            case 15: return set_known(rt, w << 16);
            case 32: case 33: case 35: case 36: case 37: case 39: {
                const s32 a = address(rs, im);
                if (!rt) return;
                const u32 d = to(rt, 1), size = op & 3 ? (op & 3) == 1 ? 1 : 2 : 0;
                access(true, size, d, a);
                if (op == 32) e(sxtb(d, d));
                else if (op == 33) e(rr(REV16, d, d)), e(sxth(d, d));
                else if (op == 37) e(rr(REV16, d, d));
                else if (size == 2) e(rr(REV, d, d));
                return set(rt, d);
            }
            case 40: case 41: case 43: {
                const s32 a = address(rs, im);
                u32 v = get(rt, 1);
                if (op != 40 && v != ZR) e(rr(op == 41 ? REV16 : REV, 1, v)), v = 1;
                return access(false, std::min(op & 3, 2u), v, a);
            }
            case 16: {
                if (rs && rs != 4) return;
                flush(need), forget();
                if (rs) imm(1, rd & 15), e(mov(2, get(rt, 2))), far(BL, p.put);
                else {
                    imm(1, rd & 15), far(BL, p.get);
                    if (rt) { const u32 d = to(rt, 0); if (d) e(mov(d, 0)); set(rt, d); }
                }
                if (!rs || (rd & 15) == 4 || (rd & 15) == 2 || (rd & 15) == 3) {  // (to stop, or another program may be there)
                    const u32 l = label();
                    e(mem_at(LDR, 1, CPU, OFF(stop))), branch(CBNZ | 1, l);
                    late.push_back([this, l, to = (pc + 4) & 0xFFC] { bind(l), imm(0, to), far(B_, p.leave); });
                }
                return;
            }
        }
    }
    void one(u32 w, u32 pc) {
        const u32 op = w >> 26;
        clock++;
        if (op != 18 && op != 50 && op != 58) return scalar(w, pc);
        if (is_rare(w)) return rare(w, ALL);
        if (op != 18) return vector_access(w);
        if (is_compute(w)) return compute(w);
        const u32 rt = w >> 16 & 31, x = w >> 8 & 7, vs = w >> 11 & 31;
        if (w >> 23 & 1) { const u32 v = change(vs), a = get(rt, 0); e(ins_hw(v, x, a)); }
        else if (rt) { const u32 v = use(vs), d = to(rt, 0); e(smov_h(d, v, x)), set(rt, d); }
    }

    std::map<u32, u32> doors;  // the blocks' labels
    void go(u32 pc) {          // everything's in its place: on at that one
        pc &= 0xFFC;
        if (const auto d = doors.find(pc); d != doors.end()) return branch(B_, d->second);
        if (p.table[pc >> 2]) return far(B_, p.table[pc >> 2]);
        imm(0, pc), e(mem_at(LDR, 1, TABLE, pc));
        const u32 l = label();
        branch(CBZ | 1, l), e(dp(ADD, 1, CODE, 1) | X), e(BR | 1 << 5), bind(l), far(B_, p.leave);
    }
    void block(const Block &b, u32 next) {
        const u32 out = label(), last = word(b.pc + 4 * (b.n - 1)), turn = b.n > 1 ? word(b.pc + 4 * (b.n - 2)) : 0;
        const u32 ours = b.steps ? b.n - (is_jump(turn) ? 2 : 1) : b.n;
        bind(doors[b.pc]);
        if (ours) e(add_imm(SUBS, LEFT, LEFT, ours)), branch(BCOND | LE, out);
        late.push_back([this, out, b] { bind(out), imm(0, b.pc), far(B_, p.leave); });
        forget();
        for (u32 x = 1; x < 32; x++) is[x] = false;
        std::vector<u64> after(b.n + 1);
        const bool jumps = b.n > 1 && is_jump(turn) && !b.steps;
        after[b.n] = b.steps ? ALL : b.out;
        for (u32 i = b.n; i--;) { const Does d = does(word(b.pc + 4 * i)); after[i] = (after[i + 1] & ~d.writes) | d.reads; }
        const u32 plain = jumps ? b.n - 2 : ours;
        for (u32 i = 0; i < plain; i++) need = after[i + 1], one(word(b.pc + 4 * i), b.pc + 4 * i);
        const u32 pc = b.pc + 4 * plain;
        if (b.steps) {
            flush(ALL), imm(1, 5), e(mem_at(STR, 1, CPU, OFF(stop))), imm(0, pc), far(B_, p.leave);
            return;
        }
        if (!jumps) {
            flush(b.out);
            if (is_break(last)) return;  // (never: those are steps)
            if (((pc) & 0xFFC) != next) go(pc);
            return;
        }
        const u32 w = turn, op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31, lost = writes(last), near = pc + 4 + ((u32)(s16)w << 2);
        const u32 link = op == 3 || (op == 1 && rt & 16) ? 31 : op == 0 && (w & 63) == 9 ? w >> 11 & 31 : 0;
        u32 a = 0, c = 0;
        bool always = op == 2 || op == 3 || (op == 4 && rs == rt) || (op == 1 && !rs && rt & 1), held_ = false;
        const bool two = (op == 4 || op == 5) && rt, calls = last >> 26 == 16 || is_rare(last) || last >> 26 == 50 || last >> 26 == 58;
        if (op == 0) { e(logic_imm(AND, TARGET, get(rs, 0), 0xFFC)); }
        else if (!always && ((rs && (lost == rs || link == rs)) || (two && lost == rt) || (p.home[rs] < 0) || (two && p.home[rt] < 0))) {
            held_ = true, e(mov(TAKEN, get(rs, 0)));
            if (two) e(mov(TARGET, get(rt, 0)));
        }
        (void)calls;
        if (link) set_known(link, (pc + 8) & 0xFFC);
        need = b.out, one(last, pc + 4);
        flush(b.out);
        if (op == 0) { e(mov(0, TARGET)), e(ls_idx(true, 2, 1, TABLE, 0)); const u32 l = label(); branch(CBZ | 1, l), e(dp(ADD, 1, CODE, 1) | X), e(BR | 1 << 5), late.push_back([this, l] { bind(l), far(B_, p.leave); }); return; }
        if (op == 2 || op == 3) return go(w << 2);
        if (always) return go(near);
        a = held_ ? TAKEN : rs ? (u32)p.home[rs] : ZR, c = held_ ? TARGET : rt ? (u32)p.home[rt] : ZR;
        const u32 yes = label();
        if (op == 1) e(dp(SUBS, ZR, a, ZR)), branch(BCOND | (rt & 1 ? GE : LT), yes);
        else if (op == 6 || op == 7) e(dp(SUBS, ZR, a, ZR)), branch(BCOND | (op == 6 ? LE : GT), yes);
        else if (two && a != ZR) e(dp(SUBS, ZR, a, c)), branch(BCOND | (op == 4 ? EQ : NE), yes);
        else branch((op == 4 ? CBZ : CBNZ) | (two ? c : a), yes);
        late.push_back([this, yes, near] { bind(yes), go(near); });
        if (((pc + 8) & 0xFFC) != next) go(pc + 8);
    }

    // The fixed parts: they have to know which of our registers its are in
    void fixed() {
        const auto save = [&](bool load) {
            for (u32 x = 19; x < 29; x += 2) e(pair8(false, load, x, x + 1, SP, 16 + 8 * (x - 19)));
            for (u32 v = 8; v < 16; v += 2) e(pair8(true, load, v, v + 1, SP, 96 + 8 * (v - 8)));
        };
        const auto all = [&](bool load, bool some) {
            for (u32 x = 1; x < 32; x++) if (p.home[x] >= 0) e(mem_at(load ? LDR : STR, (u32)p.home[x], CPU, 4 * x));
            (void)some;
        };
        p.enter = here();  // (x0: RspCpu, x1: where to)
        e(0xA9800000 | (0x80 - 20) << 15 | 30 << 10 | SP << 5 | 29), save(false);
        e(mov(CPU, 0) | X), e(ldrx(DATA, CPU, OFF(dmem))), e(ldrx(TABLE, CPU, OFF(table))), e(ldrx(CODE, CPU, OFF(code))), e(mem_at(LDR, LEFT, CPU, OFF(budget)));
        e(mov(TARGET, 1) | X), all(true, false), e(BR | TARGET << 5);
        p.leave = here();  // (w0: where it goes on)
        e(mem_at(STR, 0, CPU, OFF(pc))), e(mem_at(STR, LEFT, CPU, OFF(budget))), all(false, false), save(true), e(0xA8C00000 | 20 << 15 | 30 << 10 | SP << 5 | 29), e(RET);
        for (const u32 which : {0u, 1u, 2u}) {  // (w1, w2: what it's given; x16 and x17 are kept)
            (which == 0 ? p.rare : which == 1 ? p.put : p.get) = here();
            e(strx(LINK, CPU, OFF(room))), e(strx(TAKEN, CPU, OFF(room) + 16)), e(strx(TARGET, CPU, OFF(room) + 24)), all(false, true);
            e(mov(0, CPU) | X), e(ldrx(TAKEN, CPU, which == 0 ? OFF(vector) : which == 1 ? OFF(put0) : OFF(get0))), e(BLR | TAKEN << 5);
            all(true, true), e(ldrx(TAKEN, CPU, OFF(room) + 16)), e(ldrx(TARGET, CPU, OFF(room) + 24)), e(ldrx(LINK, CPU, OFF(room))), e(RET);
        }
    }
};

}  // namespace

bool Rsp::is(const Made &o) const {
    const u8 *const now = m.sp_mem + 0x1000;
    for (u32 x = 0; x < 0x1000; x += 64) {
        V16 d{};
        for (u32 y = x; y < x + 64; y += 16) d |= (*(const V16 *)(now + y) ^ *(const V16 *)(o.from + y)) & *(const V16 *)(o.used + y);
        u64 q[2];
        memcpy(q, &d, 16);
        if (q[0] | q[1]) return false;
    }
    return true;
}
bool Rsp::make(u32 entry) {
    Code &k = *m.code;
    if (k.full) return false;  // (the processor's may be waiting for this one to end: it can't go yet)
    if (era != k.era) era = k.era, made.clear(), now = nullptr, changed = true;
    if (changed || !now) {
        changed = false;
        u32 at = 0;
        while (at < made.size() && !(made[at]->table[entry >> 2] && is(*made[at]))) at++;
        if (at == made.size()) for (at = 0; at < made.size() && !is(*made[at]); ) at++;  // (one that hasn't been there, but begins as this one)
        if (at < made.size()) std::rotate(made.begin(), made.begin() + at, made.begin() + at + 1);
        else {
            auto was = std::make_unique<Made>();
            u32 times[32]{};
            for (u32 x = 0; x < 0x1000; x += 4) {
                const u32 w = be32(m.sp_mem + 0x1000 + x), op = w >> 26;
                if (!w || (op != 0 && op < 4)) continue;
                times[w >> 21 & 31] += op != 18, times[w >> 16 & 31] += op != 18 && op < 50, times[w >> 11 & 31] += op == 0;
            }
            std::vector<u32> by;
            for (u32 x = 1; x < 32; x++) by.push_back(x);
            std::stable_sort(by.begin(), by.end(), [&](u32 a, u32 b) { return times[a] > times[b]; });
            std::fill(std::begin(was->home), std::end(was->home), -1);
            for (u32 x = 0; x < sizeof k_homes; x++) was->home[by[x]] = (s8)k_homes[x];
            Maker f(k, *this, *was);
            f.fixed();
            if (!f.done()) return false;
            made.insert(made.begin(), std::move(was));
        }
        now = made[0].get(), cpu.table = now->table, cpu.code = k.rx;
    }
    if (now->table[entry >> 2]) return true;
    // what can be reached from there
    Maker f(k, *this, *now);
    std::set<u32> heads{entry}, seen;
    std::vector<u32> todo{entry};
    std::map<u32, Block> blocks;
    while (!todo.empty()) {
        u32 pc = todo.back();
        todo.pop_back();
        const auto add = [&](u32 to) { to &= 0xFFC; if (!now->table[to >> 2] && heads.insert(to).second) todo.push_back(to); };
        for (; pc < 0x1000 && seen.insert(pc).second; pc += 4) {
            const u32 w = f.word(pc), op = w >> 26;
            if (is_break(w)) break;
            if (!is_jump(w)) continue;
            const u32 near = pc + 4 + ((u32)(s16)w << 2), rs = w >> 21 & 31, rt = w >> 16 & 31;
            if (op == 2 || op == 3) add(w << 2);
            else if (op) add(near);
            if (op == 3 || (op == 0 && (w & 63) == 9) || !(op == 0 || op == 2 || (op == 4 && rs == rt) || (op == 1 && !rs && rt & 1))) add(pc + 8);
            break;
        }
    }
    for (const u32 h : heads) {
        Block b{h, 0, false};
        for (u32 pc = h; pc < 0x1000 && b.n < 250; pc += 4) {
            if (pc != h && heads.count(pc)) break;
            const u32 w = f.word(pc);
            b.n++;
            if (is_break(w)) { b.steps = true; break; }
            if (is_jump(w)) {
                const u32 s = f.word(pc + 4);
                b.n++, b.steps = is_jump(s) || is_break(s) || s >> 26 == 16;
                break;
            }
        }
        blocks.emplace(h, b);
    }
    // what each reads that was there before, until nothing changes
    for (auto &[pc, b] : blocks) b.in = 0;
    for (bool again = true; again;) {
        again = false;
        for (auto it = blocks.rbegin(); it != blocks.rend(); ++it) {
            Block &b = it->second;
            const auto in = [&](u32 pc) { const auto x = blocks.find(pc & 0xFFC); return x == blocks.end() ? ALL : x->second.in; };
            const u32 end = b.pc + 4 * b.n, w = b.n > 1 ? f.word(end - 8) : 0, op = w >> 26;
            if (b.steps) b.out = ALL;
            else if (b.n > 1 && is_jump(w)) b.out = op == 0 ? ALL : op == 2 || op == 3 ? in(w << 2) : in(end - 4 + ((u32)(s16)w << 2)) | in(end);
            else b.out = in(end);
            u64 live = b.out;
            for (u32 x = b.n; x--;) { const Does d = does(f.word(b.pc + 4 * x)); live = (live & ~d.writes) | d.reads; }
            if (live != b.in) b.in = live, again = true;
        }
    }
    f.host = (k.size + 15) & ~15u;
    for (const auto &[pc, b] : blocks) f.doors[pc] = f.label();
    for (auto it = blocks.begin(); it != blocks.end();) {
        const Block &b = it->second;
        ++it;
        f.block(b, it == blocks.end() ? ~0u : it->first), words_made += b.n;
    }
    for (u32 x = 0; x < f.late.size(); x++) { const auto l = f.late[x]; l(); }
    const auto doors = f.doors;
    if (!f.done()) return false;
    for (const auto &[pc, l] : doors) now->table[pc >> 2] = f.host + 4 * (u32)f.labels[l];
    for (const auto &[pc, b] : blocks) for (u32 k = 0; k < b.n; k++) { const u32 x = (pc + 4 * k) & 0xFFC; memcpy(now->from + x, m.sp_mem + 0x1000 + x, 4), memset(now->used + x, 255, 4); }
    return true;
}

}  // namespace n64
#endif
