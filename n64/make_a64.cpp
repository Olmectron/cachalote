// The half of the translator that writes AArch64's instructions (on a PC, x64.h then makes them its own).
//
// Where things are while translated code runs: x19 Cpu, x20 RDRAM, w21 the steps left in the slice. Twenty of the program's registers have one of ours each
// (k_home), always with their 64 bits as the console has them; the rest stay in Cpu. So do its floating point ones: with Status' FR off, the sixteen pairs;
// with it on, the first 28. x0 to x3, x30 and v0 to v3 are for what's being done, and x16 and x17 have, inside a block, where two of the program's
// registers point to in our memory: 0 if that isn't RDRAM seen directly.
#include <cstdlib>
#include <functional>

#include "../src/ppc/a64.h"
#include "machine.h"
#include "translate.h"
#ifdef __x86_64__
#include "x64.h"
#endif

namespace n64 {
using namespace a64;
namespace {

constexpr u32 CPU = 19, MEM = 20, LEFT = 21, LINK = 30, SLOTS = 16;
//                            0  at v0 v1 a0 a1 a2 a3  t0  t1  t2  t3  t4  t5  t6  t7  s0  s1  s2  s3  s4  s5  s6  s7  t8  t9  k0  k1  gp  sp  fp  ra
constexpr int k_home[32] = {-1, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, -1, 22, 15, 23, 24, 25, -1, -1, -1, -1, -1, -1, 26, 27, -1, -1, -1, 28, -1, 29};
inline int fp_home(u32 f, bool fr) { return fr ? (f < 28 ? 4 + (int)f : -1) : f & 1 ? -1 : 8 + (int)f / 2; }
constexpr bool kept_by_callee(int r) { return r >= 19; }
constexpr bool kept_by_callee_v(int v) { return v >= 8 && v < 16; }

#define OFF(f) ((u32)offsetof(Cpu, f))
constexpr u32 g_at(u32 r) { return 8 * r; }
constexpr u32 f_at(u32 f) { return 256 + 8 * f; }
static_assert(offsetof(Cpu, gpr) == 0 && offsetof(Cpu, fpr) == 256);

constexpr u32 FMOV_WV = 0x1E260000, FMOV_VW = 0x1E270000, FMOV_XV = 0x9E660000, FMOV_VX = 0x9E670000;
constexpr u32 SMOV_S0 = 0x4E042C00, SMOV_S1 = 0x4E0C2C00, INS_S0 = 0x4E041C00, INS_S1 = 0x4E0C1C00, RBIT = 0x5AC00000;
constexpr u32 SDIV = 0x1AC00C00, UDIV = 0x1AC00800, MSUB = 0x1B008000, SMULH = 0x9B407C00, UMULH = 0x9BC07C00, CSINC = 0x1A800400;
constexpr u32 LDR_X3 = 0xF8607800, LDR_W2 = 0xB8607800;  // [xn, xm, lsl #3], [xn, xm, lsl #2]
constexpr u32 SCVTF_SS = 0x5E21D800, SCVTF_DD = 0x5E61D800, SCVTF_DW = 0x1E620000, SCVTF_SX = 0x9E220000;

struct Writer {
    std::vector<u32> o;
    u32 host = 0;
    struct Fix { u32 at, label; };
    std::vector<Fix> fixes;
    std::vector<s32> labels;

    u32 here() const { return host + 4 * (u32)o.size(); }
    void e(u32 w) { o.push_back(w); }
    u32 label() { return labels.push_back(-1), (u32)labels.size() - 1; }
    void bind(u32 l) { labels[l] = (s32)o.size(); }
    void branch(u32 op, u32 l) { fixes.push_back({(u32)o.size(), l}), e(op); }
    void fix() {
        for (const Fix &f : fixes) {
            const s32 d = labels[f.label] - (s32)f.at;
            u32 &w = o[f.at];
            w |= (w & 0x7C000000) == 0x14000000 ? (u32)d & 0x3FFFFFF : ((u32)d & 0x7FFFF) << 5;
        }
        fixes.clear();
    }
    void far(u32 op, u32 to) { e(op | (u32)((s32)(to - here()) / 4 & 0x3FFFFFF)); }
    void imm(u32 d, u64 v) {
        const u32 lo = v & 0xFFFF, hi = v >> 16 & 0xFFFF;
        if (v >> 32 == 0) {
            if (!hi) return e(movz(d, lo));
            e(movz(d, hi, 1));
            if (lo) e(movk(d, lo));
            return;
        }
        if (v >> 32 == 0xFFFFFFFF) {
            if (hi == 0xFFFF) return e(movn(d, lo ^ 0xFFFF) | X);
            e(movn(d, hi ^ 0xFFFF, 1) | X);
            if (lo != 0xFFFF) e(movk(d, lo) | X);
            return;
        }
        e(movz(d, lo) | X);
        for (u32 k = 1; k < 4; k++) if (const u32 h = v >> 16 * k & 0xFFFF) e(movk(d, h, k) | X);
    }
    // the processor's own way of rounding, for the program's (w0: FCR31); uses w1 and w2, and leaves it in w1
    void mode() {
        e(dp(SUB, 1, ZR, 0)), e(rr(RBIT, 1, 1)), e(shift_imm(LSR, 1, 1, 30)), e(shift_imm(LSL, 1, 1, 22));
        e(logic_imm(AND, 2, 0, 1 << 24)), e(dp(ORR, 1, 1, 2));
    }
    // the program's registers to Cpu and back. some: only what what's called may use
    void all(bool load, bool fr, bool some = false) {
        for (u32 r = 1; r < 32; r++) {
            if (k_home[r] < 0 || (some && kept_by_callee(k_home[r]))) continue;
            if (r < 31 && k_home[r + 1] >= 0 && !(some && kept_by_callee(k_home[r + 1]))) e(pair8(false, load, k_home[r], k_home[r + 1], CPU, g_at(r))), r++;
            else e(ls(load, 3, k_home[r], CPU, g_at(r)));
        }
        for (u32 f = 0; f < 32; f++) {
            const int v = fp_home(f, fr), v2 = f < 31 ? fp_home(f + 1, fr) : -1;
            if (v < 0 || (some && kept_by_callee_v(v))) continue;
            if (v2 >= 0 && !(some && kept_by_callee_v(v2))) e(pair8(true, load, v, v2, CPU, f_at(f))), f++;
            else e(ls(load, F | 3, v, CPU, f_at(f)));
        }
    }
    // to the code of the address in w0
    void dispatch() {
        e(ldrx(1, CPU, OFF(pages))), e(shift_imm(LSR, 2, 0, 12)), e(rrr(LDR_X3, 1, 1, 2)), e(ubfx(2, 0, 2, 10)), e(rrr(LDR_W2, 1, 1, 2));
        const s32 pages = -(s32)(here() >> 12);
        e(ADRP | ((u32)pages & 3) << 29 | ((u32)(pages >> 2) & 0x7FFFF) << 5 | 2), e(dp(ADD, 1, 1, 2) | X), e(BR | 1 << 5);
    }
};

// ---- of an instruction
inline bool is_memory(u32 w) { const u32 op = w >> 26; return (op >= 32 && op <= 46) || op == 49 || op == 53 || op == 55 || op == 57 || op == 61 || op == 63; }
// one that's done with no call, among those
inline bool is_simple_memory(u32 w) { const u32 op = w >> 26; return is_memory(w) && op != 34 && op != 38 && op != 42 && op != 44 && op != 45 && op != 46; }
// the register it writes, if it does; 0: none
u32 writes(u32 w) {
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

    // ---- what's known of the registers inside a block
    struct Known { bool is = false, owed = false; u64 v = 0; } known[32];  // owed: nobody has written it in its place yet
    s8 low2[32];            // its two lowest bits, when that's all that's known: for who sets how to round; -1: it isn't
    int slot[2];            // whose place x16 and x17 have
    u32 slot_used[2], clock = 0;
    bool floats = false;    // it's been seen that it may use them
    int rounds = -1;        // how FCR31 says to, if it's known
    u32 pc0 = 0, n = 0, at = 0;  // the block, and the instruction's number in it
    bool in_slot = false;
    u32 pc() const { return pc0 + 4 * at; }
    u32 rest() const { return n - 1 - at; }
    u32 word(u32 i) const { return words.at(pc0 + 4 * i); }

    void forget() {
        for (u32 r = 1; r < 32; r++) known[r] = {}, low2[r] = -1;
        known[0] = {true, false, 0}, low2[0] = 0, slot[0] = slot[1] = -1;
    }
    void write_known(u32 r, u64 v) {
        if (k_home[r] >= 0) return imm(k_home[r], v);
        if (v) imm(3, v);
        e(strx(v ? 3 : ZR, CPU, g_at(r)));
    }
    void settle(u32 r) { if (known[r].owed) known[r].owed = false, write_known(r, known[r].v); }
    void settle() { for (u32 r = 1; r < 32; r++) settle(r); }
    std::vector<std::pair<u32, u64>> owed() const {
        std::vector<std::pair<u32, u64>> o;
        for (u32 r = 1; r < 32; r++) if (known[r].owed) o.push_back({r, known[r].v});
        return o;
    }
    u32 get(u32 r, u32 tmp) {
        if (!r) return ZR;
        settle(r);
        if (k_home[r] >= 0) return k_home[r];
        return e(ldrx(tmp, CPU, g_at(r))), tmp;
    }
    static u32 to(u32 r, u32 tmp) { return k_home[r] >= 0 ? k_home[r] : tmp; }
    void written(u32 r) {
        known[r] = {}, low2[r] = -1;
        for (int &s : slot) if (s == (int)r) s = -1;
    }
    void set(u32 r, u32 from) {  // (from: where `to` said)
        written(r);
        if (k_home[r] < 0) e(strx(from, CPU, g_at(r)));
    }
    void set_known(u32 r, u64 v) { if (r) written(r), known[r] = {true, true, v}, low2[r] = v & 3; }
    void sx32(u32 d, u32 s) { e(a64::sxtw(d, s)); }

    // ---- calls
    void rare(u32 w) {  // it's always done by C++
        settle();
        imm(1, w), imm(2, pc() | in_slot), imm(3, rest());
        far(BL, k.rare[fr]);
        forget(), floats = false, rounds = -1;
    }
    // The same out of the way, when `op` branches there; what's after it goes on at `back`
    void rare_late(u32 op, u32 w, u32 back) {
        const u32 l = label();
        branch(op, l);
        late.push_back([this, l, w, back, all = owed(), where = pc() | in_slot, left = rest()] {
            bind(l);
            for (const auto &[r, v] : all) write_known(r, v);
            imm(1, w), imm(2, where), imm(3, left);
            far(BL, k.rare[fr]);
            branch(B_, back);
        });
    }

    // ---- memory
    u32 uses(u32 base) const {  // how many more times it's gone by, this one among them, before it's another or x16 and x17 are lost
        u32 c = 0;
        for (u32 i = at; i < n; i++) {
            const u32 w = word(i), op = w >> 26;
            if (is_simple_memory(w)) c += (w >> 21 & 31) == base;
            else if (op >= 32 && op != 47) break;
            if (writes(w) == base) break;
        }
        return c;
    }
    struct Access { u32 w, size; bool load, fp; };
    void reach(u32 d, u32 base, s32 im) {  // d = base + im, 32 bits
        if (!im) return void(d != base ? e(mov(d, base)) : void());
        if (add_imm_ok(im < 0 ? -im : im)) return e(add_imm(im < 0 ? SUB : ADD, d, base, im < 0 ? -im : im));
        imm(LINK, (u32)im), e(dp(ADD, d, base, LINK));
    }
    // `move` does it, given the register with the place and how far from it, or with -1 the register that has how much more. `slow` is told the same is
    // to be done by C++: with the address in w1, size and so on in w2 and w3, it calls and goes back
    void access(u32 w, u32 size, bool load, const std::function<void(u32 n, s32 off, u32 index)> &move, const std::function<void()> &before, const std::function<void()> &after) {
        const u32 base = w >> 21 & 31, kind = size;
        const s32 im = (s16)w;
        const u32 how = size | rest() << 8, where = pc() | in_slot;
        const auto call = [this, base, im, how, where, load, before, after](bool known_address, u32 a) {
            if (known_address) imm(1, a);
            else { const u32 b = k_home[base] >= 0 ? k_home[base] : (e(ldrx(1, CPU, g_at(base))), 1); reach(1, b, im); }
            before();
            imm(2, how), imm(3, where), far(BL, load ? k.read[fr] : k.write[fr]);
            after();
        };
        if (known[base].is) {
            const u32 a = (u32)known[base].v + (u32)im, p = place(a);
            if (!direct(a) || a & ((1 << size) - 1)) return settle(), call(true, a);
            if (p < 4096) return move(MEM, p, 0);
            return e(add_imm(ADD, 2, MEM, p & ~4095u) | X), move(2, p & 4095, 0);
        }
        const u32 l = label(), back = label();
        late.push_back([this, l, back, call, all = owed()] {
            bind(l);
            for (const auto &[r, v] : all) write_known(r, v);
            call(false, 0), branch(B_, back);
        });
        int s = slot[0] == (int)base ? 0 : slot[1] == (int)base ? 1 : -1;
        if (s < 0 && uses(base) > 1) {
            s = slot[0] < 0 ? 0 : slot[1] < 0 ? 1 : slot_used[1] < slot_used[0];
            const u32 b = get(base, 1);
            e(logic_imm(EOR, 1, b, 0x80000000)), e(shift_imm(LSR, 2, 1, 23)), e(dp(ADD, SLOTS + s, MEM, 1) | X);
            e(add_imm(SUBS, ZR, 2, 0)), e(csel(SLOTS + s, SLOTS + s, ZR, EQ) | X);
            slot[s] = base;
        }
        if (s >= 0) {
            slot_used[s] = ++clock;
            branch(CBZ | X | (SLOTS + s), l);
            if (ls_off_ok(kind, im)) move(SLOTS + s, im, 0);
            else imm(2, (u64)(s64)im), e(dp(ADD, 2, SLOTS + s, 2) | X), move(2, 0, 0);
        } else {
            const u32 b = get(base, 1);
            reach(1, b, im), e(logic_imm(EOR, 1, 1, 0x80000000)), e(shift_imm(LSR, 2, 1, 23)), branch(CBNZ | 2, l);
            move(MEM, -1, 1);
        }
        bind(back);
    }
    void put_at(bool load, u32 kind, u32 t, u32 n_, s32 off, u32 index) { e(index ? ls_idx(load, kind, t, n_, index) : ls(load, kind, t, n_, off)); }
    void load(u32 w, u32 size, bool sign) {
        const u32 rt = w >> 16 & 31, d = rt ? to(rt, 0) : 0;
        const auto extend = [this, d, size, sign](u32 from) {
            if (sign) e(bfm(0x93400000, d, from, 0, (8u << size) - 1));
            else if (from != d) e(mov(d, from) | X);
        };
        access(w, size, true, [&](u32 b, s32 off, u32 index) {
            put_at(true, size, d, b, off, index);
            if (size == 1) e(rr(REV16, d, d));
            else if (size == 2) e(rr(REV, d, d));
            else if (size == 3) e(rr(REVX, d, d));
            if (sign) extend(d);
        }, [] {}, [extend] { extend(0); });
        if (rt) set(rt, d);
    }
    void store(u32 w, u32 size) {
        const u32 rt = w >> 16 & 31;
        settle(rt);
        const auto value = [this, rt] { return !rt ? ZR : k_home[rt] >= 0 ? (u32)k_home[rt] : (e(ldrx(0, CPU, g_at(rt))), 0u); };
        access(w, size, false, [&](u32 b, s32 off, u32 index) {
            u32 v = value();
            if (size && rt) e(rr(size == 1 ? REV16 : size == 2 ? REV : REVX, 0, v)), v = 0;
            put_at(false, size, v, b, off, index);
        }, [this, value] { if (const u32 v = value()) e(mov(0, v) | X); }, [] {});
    }

    // ---- floating point. A register's place: one of ours, or v0 to v3 with it
    int sf(u32 f, u32 tmp) {  // -1: it's half of another
        if (!fr && f & 1) return -1;
        return df(f, tmp);
    }
    u32 df(u32 f, u32 tmp) {
        if (!fr) f &= ~1u;
        if (const int v = fp_home(f, fr); v >= 0) return v;
        return e(ls(true, F | 3, tmp, CPU, f_at(f))), tmp;
    }
    u32 df_to(u32 f, u32 tmp) const { const int v = fp_home(fr ? f : f & ~1u, fr); return v >= 0 ? v : tmp; }
    void df_set(u32 f, u32 v) { if (fp_home(fr ? f : f & ~1u, fr) < 0) e(ls(false, F | 3, v, CPU, f_at(f))); }
    void may_use_floats(u32 w) {
        if (floats) return;
        floats = true;
        e(mem_at(LDR, 0, CPU, OFF(status))), e(logic_imm(ANDS, ZR, 0, 1 << 29));
        const u32 back = label();
        rare_late(BCOND | EQ, w, back), bind(back);  // (it doesn't come back from there)
    }
    void load_float(u32 w, bool dbl) {
        const u32 ft = w >> 16 & 31;
        may_use_floats(w);
        access(w, dbl ? 3 : 2, true, [&](u32 b, s32 off, u32 index) {
            put_at(true, F | (dbl ? 3 : 2), 0, b, off, index), e(rr(dbl ? REV64_8B : REV32_8B, 0, 0));
        }, [] {}, [this, dbl] { e(rr(dbl ? FMOV_VX : FMOV_VW, 0, 0)); });
        if (dbl || fr) { const u32 d = df_to(ft, 0); if (d) e(rr(FMOV | D, d, 0)); df_set(ft, d); }
        else e(ins_s(fp_home(ft & ~1u, false), ft & 1, 0, 0));
    }
    void store_float(u32 w, bool dbl) {
        const u32 ft = w >> 16 & 31;
        may_use_floats(w);
        const bool half = !dbl && !fr && ft & 1;
        const auto value = [this, ft, half] {
            if (!half) return df(ft, 0);
            return e(dup_s1(0, fp_home(ft & ~1u, false))), 0u;
        };
        access(w, dbl ? 3 : 2, false, [&](u32 b, s32 off, u32 index) {
            e(rr(dbl ? REV64_8B : REV32_8B, 0, value())), put_at(false, F | (dbl ? 3 : 2), 0, b, off, index);
        }, [this, value, dbl] { e(rr(dbl ? FMOV_XV : FMOV_WV, 0, value())); }, [] {});
    }
    // Whether how it rounds is going to matter before it's told again
    bool rounds_matters() const {
        for (u32 i = at + 1; i < n; i++) {
            const u32 w = word(i), fmt = w >> 21 & 31, op = w & 63;
            if (w >> 26 != 17) continue;
            if (fmt == 6) return false;
            if (fmt >= 16 && (op < 5 || op == 32 || op == 33)) return true;
        }
        return true;
    }
    void cop1(u32 w) {
        const u32 fmt = w >> 21 & 31, rt = w >> 16 & 31, f_s = w >> 11 & 31, f_d = w >> 6 & 31, op = w & 63;
        may_use_floats(w);
        switch (fmt) {
            case 0:
                if (!rt) return;
                e(rr(!fr && f_s & 1 ? SMOV_S1 : SMOV_S0, to(rt, 0), df(f_s, 0)));
                return set(rt, to(rt, 0));
            case 1: if (rt) e(rr(FMOV_XV, to(rt, 0), df(f_s, 0))), set(rt, to(rt, 0)); return;
            case 2:
                if (!rt) return;
                if (f_s != 31) return set_known(rt, f_s ? 0 : 0xA00);
                return e(mem_at(LDR, to(rt, 0), CPU, OFF(fcr31))), sx32(to(rt, 0), to(rt, 0)), set(rt, to(rt, 0));
            case 4: {
                const u32 v = known[rt].is && !(u32)known[rt].v ? ZR : known[rt].owed ? (imm(0, (u32)known[rt].v), 0) : get(rt, 0);
                if (fr) return e(rr(FMOV_VW, df_to(f_s, 0), v)), df_set(f_s, 0);
                return e(rr(f_s & 1 ? INS_S1 : INS_S0, fp_home(f_s & ~1u, false), v));
            }
            case 5: return e(rr(FMOV_VX, df_to(f_s, 0), get(rt, 0))), df_set(f_s, 0);
            case 6: {
                if (f_s != 31) return;
                const u32 v = get(rt, 0);
                rounds = low2[rt];
                imm(1, 0x0183FFFF), e(dp(AND, 0, v, 1)), e(mem_at(STR, 0, CPU, OFF(fcr31)));
                if (!rounds_matters()) return;
                const u32 l = label(), back = label();
                mode(), e(mem_at(LDR, 2, CPU, OFF(mode))), e(dp(SUBS, ZR, 1, 2)), branch(BCOND | NE, l), bind(back);
                late.push_back([this, l, back] { bind(l), e(mem_at(STR, 1, CPU, OFF(mode))), e(MSR_FPCR | 1), branch(B_, back); });
                return;
            }
        }
        const bool dbl = fmt == 17 || fmt == 21, whole = fmt >= 20;
        const u32 D_ = dbl ? D : 0;
        // (an odd one, with them in pairs: programs don't)
        if (!fr && ((!dbl && f_s & 1) || (fmt == 16 && (op < 4 || op >= 48) && rt & 1) || (f_d & 1 && op < 48))) return rare(w);
        if (fmt != 16 && fmt != 17 && fmt != 20 && fmt != 21) return rare(w);
        if (op >= 48) {
            if (whole) return rare(w);
            const u32 a = df(f_s, 0), b = df(rt, 1);
            e(rrr(FCMP | D_, 0, a, b));
            static constexpr u32 how[8] = {0, VS, EQ, EQ, MI, LT, LS, LE};
            if (op & 7) e(cset(0, how[op & 7]));
            if ((op & 7) == 3) e(rrr(CSINC, 0, 0, ZR) | VC << 12);
            e(mem_at(LDR, 1, CPU, OFF(fcr31))), e(bfi(1, op & 7 ? 0 : ZR, 23, 1)), e(mem_at(STR, 1, CPU, OFF(fcr31)));
            return;
        }
        const u32 d = df_to(f_d, 0);
        if (whole) {
            if (op != 32 && op != 33) return rare(w);
            const u32 a = df(f_s, 0);
            if (fmt == 20 && op == 32) e(rr(SCVTF_SS, d, a));
            else if (fmt == 20) e(rr(FMOV_WV, 0, a)), e(rr(SCVTF_DW, d, 0));
            else if (op == 32) e(rr(FMOV_XV, 0, a)), e(rr(SCVTF_SX, d, 0));
            else e(rr(SCVTF_DD, d, a));
            return df_set(f_d, d);
        }
        const auto to_whole = [&](u32 how) {  // 0: the nearest, 1: to zero, 2: up, 3: down
            static constexpr u32 ops[4] = {FCVTNS, FCVTZS, FCVTPS, FCVTMS};
            e(rr(ops[how] | D_ | (op < 12 || op == 37 ? X : 0), 0, df(f_s, 0)));
        };
        switch (op) {
            case 0: case 1: case 2: case 3: {
                static constexpr u32 ops[4] = {FADD, FSUB, FMUL, FDIV};
                const u32 a = df(f_s, 0), b = df(rt, 1);
                e(rrr(ops[op] | D_, d, a, b));
                return df_set(f_d, d);
            }
            case 4: case 5: case 7: e(rr((op == 4 ? FSQRT : op == 5 ? FABS : FNEG) | D_, d, df(f_s, 0))); return df_set(f_d, d);
            case 6: e(rr(FMOV | D, d, df(f_s, 0))); return df_set(f_d, d);
            case 32: if (!dbl) return rare(w); e(rr(FCVT_SD, d, df(f_s, 0))); return df_set(f_d, d);
            case 33: if (dbl) return rare(w); e(rr(FCVT_DS, d, df(f_s, 0))); return df_set(f_d, d);
            case 8: case 9: case 10: case 11: to_whole(op - 8), e(rr(FMOV_VX, d, 0)); return df_set(f_d, d);
            case 12: case 13: case 14: case 15: to_whole(op - 12); break;
            case 36:
                if (rounds >= 0) { to_whole(rounds); break; }
                [[fallthrough]];
            default: return rare(w);
        }
        // (one that doesn't fit is the most there is, or the least: then it's to be told too)
        const u32 back = label();
        e(dp(EOR, 1, 0, 0, ASR, 31)), e(add_imm(ADDS, ZR, 1, 1)), rare_late(BCOND | VS, w, back);
        e(rr(FMOV_VW, d, 0)), df_set(f_d, d), bind(back);
    }

    // ---- an instruction that doesn't branch
    void compare(u32 a, s64 im) {  // (64 bits)
        if (im >= 0 && im < 4096) return e(add_imm(SUBS, ZR, a, im) | X);
        if (im < 0 && im > -4096) return e(add_imm(ADDS, ZR, a, -im) | X);
        imm(1, im), e(dp(SUBS, ZR, a, 1) | X);
    }
    void checked(u32 w, u32 d, u32 r, u32 from, bool dbl) {  // what was added or taken away, if it fitted (the flags)
        const u32 back = label();
        rare_late(BCOND | VS, w, back);
        dbl ? e(mov(d, from) | X) : sx32(d, from);
        set(r, d), bind(back);
    }
    void plain(u32 w) {
        const u32 op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31;
        const s32 im = (s16)w;
        if (!w) return;
        switch (op) {
            case 0: return special(w);
            case 8: {
                if (!rt) return rare(w);
                const u32 a = get(rs, 0);
                if (!im) return sx32(to(rt, 0), a), set(rt, to(rt, 0));
                if (!rs) return set_known(rt, (u64)(s64)im);
                if (add_imm_ok(im < 0 ? -im : im)) e(add_imm(im < 0 ? SUBS : ADDS, 0, a, im < 0 ? -im : im));
                else imm(1, (u32)im), e(dp(ADDS, 0, a, 1));
                return checked(w, to(rt, 0), rt, 0, false);
            }
            case 9: {
                if (!rt) return;
                if (known[rs].is) return set_known(rt, (u64)(s64)(s32)((u32)known[rs].v + (u32)im));
                const u32 a = get(rs, 0), d = to(rt, 0);
                if (!im) sx32(d, a);
                else reach(d, a, im), sx32(d, d);
                return set(rt, d);
            }
            case 10: case 11: {
                if (!rt) return;
                if (known[rs].is) return set_known(rt, op == 10 ? (s64)known[rs].v < im : known[rs].v < (u64)(s64)im);
                compare(get(rs, 0), im), e(cset(to(rt, 0), op == 10 ? LT : LO));
                return set(rt, to(rt, 0));
            }
            case 12: case 13: case 14: {
                if (!rt) return;
                const u32 v = (u16)w;
                if (known[rs].is) return set_known(rt, op == 12 ? known[rs].v & v : op == 13 ? known[rs].v | v : known[rs].v ^ v);
                s8 low = op == 12 && !(v & 3) ? 0 : op == 13 && (v & 3) == 3 ? 3 : low2[rs];
                if (low >= 0) low = op == 12 ? low & v : op == 13 ? (low | v) & 3 : (low ^ v) & 3;
                const u32 a = get(rs, 0), d = to(rt, 0);
                if (op == 12) {
                    if (!v) return set_known(rt, 0);
                    if (bitmask(v) != ~0u) e(logic_imm(AND, d, a, v));
                    else imm(1, v), e(dp(AND, d, a, 1));
                } else if (!v) e(mov(d, a) | X);
                else if (!(v & (v - 1))) {  // (one bit)
                    const u32 b = __builtin_ctz(v);
                    e((op == 13 ? 0xB2400000 : 0xD2400000) | ((64 - b) & 63) << 16 | a << 5 | d);
                } else imm(1, v), e(dp(op == 13 ? ORR : EOR, d, a, 1) | X);
                set(rt, d), low2[rt] = low;
                return;
            }
            case 15: return set_known(rt, (u64)(s64)(s32)(w << 16));
            case 17: return cop1(w);
            case 24: {
                if (!rt) return rare(w);
                const u32 a = get(rs, 0);
                imm(1, (u64)(s64)im), e(dp(ADDS, 0, a, 1) | X);
                return checked(w, to(rt, 0), rt, 0, true);
            }
            case 25: {
                if (!rt) return;
                const u32 a = get(rs, 0), d = to(rt, 0);
                if (!rs) return set_known(rt, (u64)(s64)im);
                if (!im) e(mov(d, a) | X);
                else if (add_imm_ok(im < 0 ? -im : im)) e(add_imm(im < 0 ? SUB : ADD, d, a, im < 0 ? -im : im) | X);
                else imm(1, (u64)(s64)im), e(dp(ADD, d, a, 1) | X);
                return set(rt, d);
            }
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
            case 47: if (rt & 3) return; return rare(w);  // (of the cache of data: everybody sees the same memory here)
            case 49: case 53: return load_float(w, op == 53);
            case 57: case 61: return store_float(w, op == 61);
        }
        rare(w);
    }
    void special(u32 w) {
        const u32 rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31, op = w & 63;
        const u32 d = to(rd, 0);
        const auto shift = [&](u32 word_) { e(word_), set(rd, d); };
        switch (op) {
            case 15: return;
            case 16: case 18: if (rd) e(ldrx(d, CPU, op == 16 ? OFF(hi) : OFF(lo))), set(rd, d); return;
            case 17: case 19: e(strx(get(rs, 0), CPU, op == 17 ? OFF(hi) : OFF(lo))); return;
            case 24: case 25: {
                const u32 a = get(rs, 0), b = get(rt, 1);
                e(mull(op == 24, 0, a, b)), sx32(1, 0), e(asrx(0, 0, 32)), e(strx(1, CPU, OFF(lo))), e(strx(0, CPU, OFF(hi)));
                return;
            }
            case 26: case 27: {
                const u32 a = get(rs, 0), b = get(rt, 1), back = label();
                rare_late(CBZ | b, w, back);
                e(rrr(op == 26 ? SDIV : UDIV, 2, a, b)), e(MSUB | b << 16 | a << 10 | 2 << 5 | 0), sx32(2, 2), sx32(0, 0), e(strx(2, CPU, OFF(lo))), e(strx(0, CPU, OFF(hi)));
                bind(back);
                return;
            }
            case 28: case 29: {
                const u32 a = get(rs, 0), b = get(rt, 1);
                e(madd(2, a, b, ZR) | X), e(rrr(op == 28 ? SMULH : UMULH, 0, a, b)), e(strx(2, CPU, OFF(lo))), e(strx(0, CPU, OFF(hi)));
                return;
            }
            case 30: case 31: {
                const u32 a = get(rs, 0), b = get(rt, 1), back = label();
                rare_late(CBZ | X | b, w, back);
                e(rrr(op == 30 ? SDIV : UDIV, 2, a, b) | X), e(MSUB | X | b << 16 | a << 10 | 2 << 5 | 0), e(strx(2, CPU, OFF(lo))), e(strx(0, CPU, OFF(hi)));
                bind(back);
                return;
            }
            case 12: case 13: case 48: case 49: case 50: case 51: case 52: case 54: return rare(w);
        }
        if (!rd) return op == 32 || op == 34 || op == 44 || op == 46 ? rare(w) : void();
        switch (op) {
            case 0: return shift(bfm(0x93400000, d, get(rt, 0), (64 - sa) & 63, 31 - sa));
            case 2: return shift(sa ? shift_imm(LSR, d, get(rt, 0), sa) : a64::sxtw(d, get(rt, 0)));
            case 3: return shift(bfm(0x93400000, d, get(rt, 0), sa, sa + 31));
            case 4: case 6: { const u32 a = get(rt, 0), b = get(rs, 1); e(rrr(op == 4 ? LSLV : LSRV, d, a, b)); return shift(a64::sxtw(d, d)); }
            case 7: { const u32 a = get(rt, 0), b = get(rs, 1); e(logic_imm(AND, 1, b, 31)), e(rrr(ASRV, d, a, 1) | X); return shift(a64::sxtw(d, d)); }
            case 20: case 22: case 23: { const u32 a = get(rt, 0), b = get(rs, 1); return shift(rrr(op == 20 ? LSLV : op == 22 ? LSRV : ASRV, d, a, b) | X); }
            case 32: case 34: {
                const u32 a = get(rs, 0), b = get(rt, 1);
                e(dp(op == 32 ? ADDS : SUBS, 0, a, b));
                return checked(w, d, rd, 0, false);
            }
            case 44: case 46: {
                const u32 a = get(rs, 0), b = get(rt, 1);
                e(dp(op == 44 ? ADDS : SUBS, 0, a, b) | X);
                return checked(w, d, rd, 0, true);
            }
            case 33: case 35: {
                if (known[rs].is && known[rt].is) return set_known(rd, (u64)(s64)(s32)(op == 33 ? (u32)known[rs].v + (u32)known[rt].v : (u32)known[rs].v - (u32)known[rt].v));
                const u32 a = get(rs, 0), b = get(rt, 1);
                if (!rt || (!rs && op == 33)) return shift(a64::sxtw(d, rt ? b : a));
                e(dp(op == 33 ? ADD : SUB, d, a, b));
                return shift(a64::sxtw(d, d));
            }
            case 36: case 37: case 38: {
                if (op != 36 && (!rt || !rs)) return shift(mov(d, get(rt ? rt : rs, 0)) | X);
                const u32 a = get(rs, 0), b = get(rt, 1);
                return shift(dp(op == 36 ? AND : op == 37 ? ORR : EOR, d, a, b) | X);
            }
            case 39: {
                if (!rt || !rs) return shift(dp(ORN, d, ZR, get(rt ? rt : rs, 0)) | X);
                const u32 a = get(rs, 0), b = get(rt, 1);
                e(dp(ORR, d, a, b) | X);
                return shift(dp(ORN, d, ZR, d) | X);
            }
            case 42: case 43: {
                const u32 a = get(rs, 0), b = get(rt, 1);
                e(dp(SUBS, ZR, a, b) | X);
                return shift(cset(d, op == 42 ? LT : LO));
            }
            case 45: case 47: {
                const u32 a = get(rs, 0), b = get(rt, 1);
                return shift(dp(op == 45 ? ADD : SUB, d, a, b) | X);
            }
            case 56: return shift(sa ? lslx(d, get(rt, 0), sa) : mov(d, get(rt, 0)) | X);
            case 58: return shift(lsrx(d, get(rt, 0), sa));
            case 59: return shift(asrx(d, get(rt, 0), sa));
            case 60: return shift(lslx(d, get(rt, 0), sa + 32));
            case 62: return shift(lsrx(d, get(rt, 0), sa + 32));
            case 63: return shift(asrx(d, get(rt, 0), sa + 32));
        }
        rare(w);
    }

    // ---- where it goes on
    void leave_at(u32 to_) { imm(0, to_), far(B_, k.leave[fr]); }
    void link(u32 to_) {  // the branch that's patched, and what it does until then
        if (!is_fixed(to_)) return imm(0, to_), dispatch();  // (its page comes and goes: it's looked up each time)
        const u32 site = here(), l = label();
        branch(B_, l);
        late.push_back([this, site, l, to_] { bind(l), u.links.push_back({site, here(), to_}), leave_at(to_); });
    }
    void go(u32 to_, u32 next) {
        if (const auto h = heads.find(to_); h == heads.end()) return link(to_);
        else if (to_ != next) branch(B_, to_ > pc0 ? h->second.inner : h->second.door);
    }
    // where `op`, a branch with a condition, takes it
    void go_if(u32 op, u32 to_, bool idle) {
        if (const auto h = heads.find(to_); h != heads.end() && !idle) return branch(op, to_ > pc0 ? h->second.inner : h->second.door);
        const u32 l = label();
        branch(op, l);
        late.push_back([this, l, to_, idle] {
            bind(l);
            if (!idle) return link(to_);
            e(movz(0, 1)), e(mem_at(STR, 0, CPU, OFF(idle))), leave_at(to_);
        });
    }
    // The comparison a branch makes: the word that goes if it's so
    u32 test(u32 w, bool flags) {
        const u32 op = w >> 26 & ~16u, rs = w >> 21 & 31, rt = w >> 16 & 31;
        if (w >> 26 == 17) return e(mem_at(LDR, 0, CPU, OFF(fcr31))), e(logic_imm(ANDS, ZR, 0, 1 << 23)), BCOND | (rt & 1 ? NE : EQ);
        if (w >> 26 == 1) return e(add_imm(SUBS, ZR, get(rs, 0), 0) | X), BCOND | (rt & 1 ? GE : LT);
        if (op == 4 || op == 5) {
            if (!rt && !flags && rs) return (op == 4 ? CBZ : CBNZ) | X | get(rs, 0);
            if (!rs && !flags && rt) return (op == 4 ? CBZ : CBNZ) | X | get(rt, 0);
            const u32 a = get(rs, 0), b = get(rt, 1);
            return e(dp(SUBS, ZR, a, b) | X), BCOND | (op == 4 ? EQ : NE);
        }
        // (cmp of the register that's always zero: as an immediate, 31 would be the stack's)
        if (!rs) e(dp(SUBS, ZR, ZR, ZR) | X);
        else e(add_imm(SUBS, ZR, get(rs, 0), 0) | X);
        return BCOND | (op == 6 ? LE : GT);
    }
    static u32 opposite(u32 op) { return (op & 0xFF000000) == BCOND ? op ^ 1 : op ^ (CBZ ^ CBNZ); }
    void delay_slot() { in_slot = true, at++, plain(word(at)), at--, in_slot = false; }
    void terminator(u32 w, u32 next) {
        const u32 op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31, here_ = pc(), slot_word = word(at + 1);
        const u32 near = here_ + 4 + ((u32)(s16)w << 2), after = here_ + 8;
        if (op == 2 || op == 3 || op == 0) {
            u32 to_ = ((here_ + 4) & 0xF0000000) | (w & 0x03FFFFFF) << 2;
            bool is = op != 0;
            const u32 link_to = op == 3 ? 31 : op == 0 && (w & 63) == 9 ? w >> 11 & 31 : 0;
            if (!is && known[rs].is) is = true, to_ = (u32)known[rs].v;
            const bool put_by = !is && (writes(slot_word) == rs || link_to == rs);
            if (put_by) e(mem_at(STR, get(rs, 0), CPU, OFF(room) + 16));
            else if (!is) settle(rs);
            if (link_to) set_known(link_to, (u64)(s64)(s32)after);
            if (op == 2 && to_ == here_ && !slot_word) return settle(), e(movz(0, 1)), e(mem_at(STR, 0, CPU, OFF(idle))), leave_at(here_);
            delay_slot(), settle();
            if (is) return go(to_, next);
            if (put_by) e(mem_at(LDR, 0, CPU, OFF(room) + 16));
            else if (const u32 r = get(rs, 0); r) e(mov(0, r));
            return dispatch();
        }
        const bool likely = op == 1 || op == 17 ? rt & 2 : op & 16, links = op == 1 && rt & 16;
        const bool always = ((op & ~16u) == 4 && op != 17 && op != 1 && rs == rt) || (op == 1 && !rs && rt & 1) || ((op & ~16u) == 6 && op != 17 && !rs);
        if (op == 17) may_use_floats(w);
        if (always) {
            if (links) set_known(31, (u64)(s64)(s32)after);
            if (near == here_ && !slot_word) return settle(), e(movz(0, 1)), e(mem_at(STR, 0, CPU, OFF(idle))), leave_at(here_);
            return delay_slot(), settle(), go(near, next);
        }
        const bool idle = near == here_ && !slot_word;
        if (likely) {
            settle();
            const u32 t = opposite(test(w, links));
            if (links) write_known(31, (u64)(s64)(s32)after), written(31);
            go_if(t, after, false);
            delay_slot(), settle();
            if (idle) return e(movz(0, 1)), e(mem_at(STR, 0, CPU, OFF(idle))), leave_at(here_);
            return go(near, next);
        }
        const u32 wr = writes(slot_word), so = slot_word >> 26;
        const bool changes = (wr && (wr == rs || ((op & ~16u) < 6 && op != 1 && op != 17 && wr == rt))) || (op == 17 && so == 17) || links;
        if (changes) {
            settle();
            e(cset(0, test(w, true) & 15)), e(mem_at(STR, 0, CPU, OFF(room) + 16));
            if (links) set_known(31, (u64)(s64)(s32)after);
            delay_slot(), settle();
            e(mem_at(LDR, 0, CPU, OFF(room) + 16)), go_if(CBNZ | 0, near, idle);
        } else delay_slot(), settle(), go_if(test(w, false), near, idle);
        go(after, next);
    }

    bool make(const std::vector<Code::Block> &blocks) {
        for (const auto &b : blocks) heads[b.pc] = {label(), label()};
        for (size_t q = 0; q < blocks.size(); q++) {
            const auto &b = blocks[q];
            const u32 next = q + 1 < blocks.size() ? blocks[q + 1].pc : 0;
            const Head h = heads[b.pc];
            forget(), floats = false, rounds = -1, pc0 = b.pc, n = b.n, at = 0;
            bind(h.door), u.doors.push_back({b.pc, here()});
            const u32 l = label();
            e(add_imm(SUBS, ZR, LEFT, 0)), branch(BCOND | LE, l);
            late.push_back([this, l, to_ = b.pc] { bind(l), leave_at(to_); });
            bind(h.inner), e(add_imm(SUB, LEFT, LEFT, b.n));
            bool ended = false;
            for (; at < n; at++) {
                const u32 w = word(at);
                if (is_branch(w) && at + 1 < n) { terminator(w, next), ended = true; break; }
                plain(w);
                if (is_eret(w) || stops(w)) { leave_at(pc()), ended = true; break; }  // (it never comes back from there)
            }
            if (!ended) settle(), go(b.pc + 4 * b.n, next);
        }
        for (size_t q = 0; q < late.size(); q++) { const auto f = std::move(late[q]); f(); }
        fix();
        return true;
    }
};

}  // namespace

void Code::fixed() {
    Writer w;
    const auto save = [&](bool load) {
        for (u32 r = 19; r < 29; r += 2) w.e(pair8(false, load, r, r + 1, SP, 16 + 8 * (r - 19)));
        for (u32 v = 8; v < 16; v += 2) w.e(pair8(true, load, v, v + 1, SP, 96 + 8 * (v - 8)));
    };
    const u32 first = w.label();
    w.branch(B_, first);
    w.e(NOP);
    for (const bool fr : {false, true}) {
        // w0: where the program goes on
        leave[fr] = w.here();
        w.e(mem_at(STR, 0, CPU, OFF(pc)));
        const u32 out = w.here();
        w.all(false, fr), w.e(mem_at(STR, LEFT, CPU, OFF(cycles)));
        const u32 done = w.here();
        w.e(MSR_FPCR | ZR), save(true), w.e(0xA8C00000 | 20 << 15 | 30 << 10 | SP << 5 | 29), w.e(RET);
        // w1: the instruction, w2: its address (odd: in a delay slot), w3: the steps after it in its block
        rare[fr] = w.here();
        const u32 l1 = w.label(), l2 = w.label();
        w.e(strx(LINK, CPU, OFF(room))), w.e(mem_at(STR, 3, CPU, OFF(room) + 8)), w.e(dp(ADD, LEFT, LEFT, 3)), w.e(mem_at(STR, LEFT, CPU, OFF(cycles)));
        w.all(false, fr), w.e(strx(16, CPU, OFF(room) + 24)), w.e(strx(17, CPU, OFF(room) + 32)), w.e(MSR_FPCR | ZR), w.e(mov(0, CPU) | X), w.e(ldrx(16, CPU, OFF(rare))), w.e(BLR | 16 << 5);
        w.e(mem_at(LDR, 0, CPU, OFF(left))), w.branch(CBNZ | 0, l1);
        w.e(mem_at(LDR, 0, CPU, OFF(mode))), w.e(MSR_FPCR | 0), w.all(true, fr), w.e(ldrx(16, CPU, OFF(room) + 24)), w.e(ldrx(17, CPU, OFF(room) + 32));
        w.bind(l2);
        w.e(mem_at(LDR, LEFT, CPU, OFF(cycles))), w.e(mem_at(LDR, 3, CPU, OFF(room) + 8)), w.e(ldrx(LINK, CPU, OFF(room))), w.e(dp(SUB, LEFT, LEFT, 3)), w.e(RET);
        w.bind(l1), w.far(B_, done);
        // w1: the address, w2: the size and the steps after it, w3: where it is, x0: what's written
        for (const bool writes_ : {false, true}) {
            (writes_ ? write : read)[fr] = w.here();
            w.e(strx(LINK, CPU, OFF(room))), w.e(shift_imm(LSR, LINK, 2, 8)), w.e(mem_at(STR, LINK, CPU, OFF(room) + 8));
            w.e(dp(ADD, LEFT, LEFT, LINK)), w.e(mem_at(STR, LEFT, CPU, OFF(cycles)));
            w.all(false, fr, true), w.e(strx(16, CPU, OFF(room) + 24)), w.e(strx(17, CPU, OFF(room) + 32));
            if (writes_) w.e(mov(4, 0) | X);
            w.e(MSR_FPCR | ZR), w.e(mov(0, CPU) | X), w.e(ldrx(16, CPU, writes_ ? OFF(write) : OFF(read))), w.e(BLR | 16 << 5);
            w.e(mem_at(LDR, 1, CPU, OFF(mode))), w.e(MSR_FPCR | 1), w.all(true, fr, true), w.e(ldrx(16, CPU, OFF(room) + 24)), w.e(ldrx(17, CPU, OFF(room) + 32));
            w.e(mem_at(LDR, 1, CPU, OFF(left))), w.branch(CBZ | 1, l2);
            w.e(mem_at(LDR, LEFT, CPU, OFF(cycles))), w.far(B_, out);
        }
    }
    w.bind(first);
    const u32 other = w.label();
    w.e(mem_at(LDR, 1, CPU, OFF(status))), w.e(logic_imm(ANDS, ZR, 1, ST_FR)), w.branch(BCOND | NE, other), w.far(B_, leave[0]), w.bind(other), w.far(B_, leave[1]);
    enter = w.here();
    w.e(0xA9800000 | (0x80 - 20) << 15 | 30 << 10 | SP << 5 | 29), save(false);
    w.e(mov(CPU, 0) | X), w.e(ldrx(MEM, CPU, OFF(ram))), w.e(mem_at(LDR, 0, CPU, OFF(fcr31))), w.mode(), w.e(mem_at(STR, 1, CPU, OFF(mode))), w.e(MSR_FPCR | 1);
    w.e(mem_at(LDR, LEFT, CPU, OFF(cycles))), w.e(mem_at(LDR, 1, CPU, OFF(status))), w.e(logic_imm(ANDS, ZR, 1, ST_FR));
    const u32 second = w.label();
    w.branch(BCOND | NE, second);
    w.all(true, false), w.e(mem_at(LDR, 0, CPU, OFF(pc))), w.dispatch();
    w.bind(second);
    w.all(true, true), w.e(mem_at(LDR, 0, CPU, OFF(pc))), w.dispatch();
    w.fix();
    memcpy(rw, w.o.data(), 4 * w.o.size()), size = (4 * (u32)w.o.size() + 63) & ~63u;
    code_flush(rw, rx, size);
}

bool Code::make(Unit &u, const std::vector<Block> &blocks, const std::unordered_map<u32, u32> &words) {
    Maker m(*this, u, words);
    u.host = m.host = (size + 15) & ~15u;
    if (!m.make(blocks)) return false;
    u.bytes = 4 * (u32)m.o.size();
    if (u.host + u.bytes > cap) return false;
    memcpy(rw + u.host, m.o.data(), u.bytes), code_flush(rw + u.host, rx + u.host, u.bytes);
    return size = u.host + u.bytes, true;
}
void Code::patch(u32 site, u32 to) {
    const u32 w = B_ | ((u32)((s32)(to - site) / 4) & 0x3FFFFFF);
    memcpy(rw + site, &w, 4), code_flush(rw + site, rx + site, 4);
}

}  // namespace n64
