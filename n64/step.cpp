// One instruction of the Nintendo 64's processor, in C++: what the translator is checked against, and where the rare ones it leaves come to.
#include <cfenv>
#include <cmath>

#include "cpu.h"

namespace n64 {
namespace {

u64 sx(u32 v) { return (u64)(s64)(s32)v; }

// An access as the program makes it. False: there was an exception, and it's been raised
bool rd(Cpu &c, u32 a, u32 size, u64 &v, u32 pc) {
    if (a & ((1 << size) - 1)) return c.bad_vaddr = a, raise(c, X_ADEL, pc, c.delay), false;
    u32 p;
    if (!physical(c, a, false, p)) return false;
    if (p < RAM) {
        const u8 *m = c.ram + p;
        v = size == 0 ? *m : size == 1 ? be16(m) : size == 2 ? be32(m) : be64(m);
    } else v = sys_read(c, p, size);
    return true;
}
bool wr(Cpu &c, u32 a, u32 size, u64 v, u32 pc) {
    if (a & ((1 << size) - 1)) return c.bad_vaddr = a, raise(c, X_ADES, pc, c.delay), false;
    u32 p;
    if (!physical(c, a, true, p)) return false;
    if (p < RAM) {
        u8 *m = c.ram + p;
        size == 0 ? void(*m = (u8)v) : size == 1 ? put16(m, (u16)v) : size == 2 ? put32(m, (u32)v) : put64(m, v);
    } else sys_write(c, p, v, size);
    return true;
}

u64 cop0_get(Cpu &c, u32 r) {
    switch (r) {
        case 0: return c.index;
        case 1: return c.wired < 32 ? 31 - (sys_count(c) % (32 - c.wired)) : 31;
        case 2: return c.entry_lo[0];
        case 3: return c.entry_lo[1];
        case 4: return sx(c.context);
        case 5: return c.page_mask;
        case 6: return c.wired;
        case 8: return sx(c.bad_vaddr);
        case 9: return sx(sys_count(c));
        case 10: return c.entry_hi;
        case 11: return sx(c.compare);
        case 12: return sx(c.status);
        case 13: return sx(c.cause);
        case 14: return sx(c.epc);
        case 15: return 0xB22;
        case 16: return sx(c.config);
        case 17: return c.lladdr;
        case 18: return c.watch_lo;
        case 19: return c.watch_hi;
        case 28: return c.tag_lo;
        case 29: return c.tag_hi;
        case 30: return sx(c.error_epc);
    }
    return 0;
}
void cop0_put(Cpu &c, u32 r, u64 v) {
    switch (r) {
        case 0: c.index = v & 0x8000003F; break;
        case 2: c.entry_lo[0] = v & 0x3FFFFFFF; break;
        case 3: c.entry_lo[1] = v & 0x3FFFFFFF; break;
        case 4: c.context = (c.context & 0x7FFFFF) | ((u32)v & 0xFF800000); break;
        case 5: c.page_mask = v & 0x01FFE000; break;
        case 6: c.wired = v & 63; break;
        case 9: sys_set_count(c, (u32)v); break;
        case 10: c.entry_hi = sx((u32)v & 0xFFFFE0FF); break;
        case 11: sys_set_compare(c, (u32)v); break;
        case 12: c.status = (u32)v, sys_check_interrupts(c); break;
        case 13: c.cause = (c.cause & ~0x300) | (v & 0x300), sys_check_interrupts(c); break;
        case 14: c.epc = (u32)v; break;
        case 16: c.config = (c.config & ~0xF00800F) | (v & 0xF00800F); break;
        case 17: c.lladdr = (u32)v; break;
        case 18: c.watch_lo = (u32)v; break;
        case 19: c.watch_hi = (u32)v; break;
        case 28: c.tag_lo = (u32)v; break;
        case 29: c.tag_hi = (u32)v; break;
        case 30: c.error_epc = (u32)v; break;
    }
}

void tlb_read(Cpu &c) {
    const Cpu::Tlb &t = c.tlb[c.index & 31];
    c.page_mask = t.mask, c.entry_hi = sx(t.hi), c.entry_lo[0] = t.lo[0] | t.global, c.entry_lo[1] = t.lo[1] | t.global;
}
void tlb_write(Cpu &c, u32 i) {
    Cpu::Tlb &t = c.tlb[i & 31];
    const Cpu::Tlb was = t;
    t.mask = c.page_mask, t.hi = (u32)c.entry_hi & ~(c.page_mask & 0x01FFE000);
    t.lo[0] = c.entry_lo[0] & ~1u, t.lo[1] = c.entry_lo[1] & ~1u, t.global = c.entry_lo[0] & c.entry_lo[1] & 1;
    memset(c.found, 0, sizeof c.found);
    const bool same = t.mask == was.mask && t.hi == was.hi && t.global == was.global;
    const u32 half = ((was.mask | 0x1FFF) + 1) >> 1;
    for (u32 k = 0; k < 2; k++) if (was.lo[k] & 2 && !(same && !((t.lo[k] ^ was.lo[k]) & ~0x3Cu))) sys_unmapped(c, (was.hi & ~0x1FFFu) + k * half, half);
}
void tlb_probe(Cpu &c) {
    c.index = 0x80000000;
    for (u32 i = 0; i < 32; i++) {
        const Cpu::Tlb &t = c.tlb[i];
        const u32 m = ~(t.mask | 0x1FFF);
        if (((t.hi ^ (u32)c.entry_hi) & m) == 0 && (t.global || ((t.hi ^ (u32)c.entry_hi) & 0xFF) == 0)) { c.index = i; break; }
    }
}

// ---- floating point
double rounded(double v, u32 how) {
    switch (how) {
        case 0: {  // the nearest, and of two the even one
            const double f = std::floor(v), d = v - f;
            return d > 0.5 || (d == 0.5 && std::fmod(f, 2) != 0) ? f + 1 : f;
        }
        case 1: return std::trunc(v);
        case 2: return std::ceil(v);
    }
    return std::floor(v);
}
// (too much is the most there is, and what's no number is zero: as the hosts' processors do. The console's stops, and its system says the program failed)
u32 to_w(Cpu &c, double v) {
    if (v < -2147483648.0 || v >= 2147483648.0) c.fcr31 |= 1 << 16 | 1 << 6;  // (programs ask whether it fitted, to do it another way)
    return v != v ? 0 : v >= 2147483647.0 ? 0x7FFFFFFF : v <= -2147483648.0 ? 0x80000000 : (u32)(s32)v;
}
u64 to_l(double v) { return v != v ? 0 : v >= 9223372036854775807.0 ? 0x7FFFFFFFFFFFFFFF : v <= -9223372036854775808.0 ? 0x8000000000000000 : (u64)(s64)v; }

float fs(const Cpu &c, u32 f) { return std::bit_cast<float>(f32_get(c, f)); }
double fd(const Cpu &c, u32 f) { return std::bit_cast<double>(f64_get(c, f)); }
// (what comes out of a sum and the like leaves nothing in the other half; what's brought from memory or from the other registers does)
void put_w(Cpu &c, u32 f, u32 v) { if (c.status & ST_FR || !(f & 1)) c.fpr[f] = v; else f32_put(c, f, v); }
void put_s(Cpu &c, u32 f, float v) { put_w(c, f, std::bit_cast<u32>(v)); }
void put_d(Cpu &c, u32 f, double v) { f64_put(c, f, std::bit_cast<u64>(v)); }

template <class T> bool compares(u32 cond, T a, T b) {
    const bool un = a != a || b != b;
    return ((cond & 1) && un) || ((cond & 2) && !un && a == b) || ((cond & 4) && !un && a < b);
}

// (the host rounds as the program has asked)
struct Mode {
    int was;
    Mode(const Cpu &c) : was(fegetround()) {
        static const int how[4] = {FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD};
        fesetround(how[c.fcr31 & 3]);
    }
    ~Mode() { fesetround(was); }
};

void cop1(Cpu &c, u32 w) {
    const u32 fmt = w >> 21 & 31, ft = w >> 16 & 31, f_s = w >> 11 & 31, f_d = w >> 6 & 31, op = w & 63;
    const Mode mode(c);
    if (fmt == 16) {  // single
        const float a = fs(c, f_s);
        if (op >= 48) {
            c.fcr31 = (c.fcr31 & ~(1u << 23)) | (u32)compares(op & 15, a, fs(c, ft)) << 23;
            return;
        }
        switch (op) {
            case 0: { volatile float r = a + fs(c, ft); return put_s(c, f_d, r); }
            case 1: { volatile float r = a - fs(c, ft); return put_s(c, f_d, r); }
            case 2: { volatile float r = a * fs(c, ft); return put_s(c, f_d, r); }
            case 3: { volatile float r = a / fs(c, ft); return put_s(c, f_d, r); }
            case 4: { volatile float r = std::sqrt(a); return put_s(c, f_d, r); }
            case 5: return put_w(c, f_d, f32_get(c, f_s) & 0x7FFFFFFF);
            case 6: return f64_put(c, f_d, f64_get(c, f_s));
            case 7: return put_w(c, f_d, f32_get(c, f_s) ^ 0x80000000);
            case 8: case 9: case 10: case 11: return f64_put(c, f_d, to_l(rounded(a, op - 8)));
            case 12: case 13: case 14: case 15: return put_w(c, f_d, to_w(c, rounded(a, op - 12)));
            case 33: return put_d(c, f_d, a);
            case 36: return put_w(c, f_d, to_w(c, rounded(a, c.fcr31 & 3)));
            case 37: return f64_put(c, f_d, to_l(rounded(a, c.fcr31 & 3)));
        }
    } else if (fmt == 17) {  // double
        const double a = fd(c, f_s);
        if (op >= 48) {
            c.fcr31 = (c.fcr31 & ~(1u << 23)) | (u32)compares(op & 15, a, fd(c, ft)) << 23;
            return;
        }
        switch (op) {
            case 0: { volatile double r = a + fd(c, ft); return put_d(c, f_d, r); }
            case 1: { volatile double r = a - fd(c, ft); return put_d(c, f_d, r); }
            case 2: { volatile double r = a * fd(c, ft); return put_d(c, f_d, r); }
            case 3: { volatile double r = a / fd(c, ft); return put_d(c, f_d, r); }
            case 4: { volatile double r = std::sqrt(a); return put_d(c, f_d, r); }
            case 5: return f64_put(c, f_d, f64_get(c, f_s) & ~(1ull << 63));
            case 6: return f64_put(c, f_d, f64_get(c, f_s));
            case 7: return f64_put(c, f_d, f64_get(c, f_s) ^ 1ull << 63);
            case 8: case 9: case 10: case 11: return f64_put(c, f_d, to_l(rounded(a, op - 8)));
            case 12: case 13: case 14: case 15: return put_w(c, f_d, to_w(c, rounded(a, op - 12)));
            case 32: { volatile float r = (float)a; return put_s(c, f_d, r); }
            case 36: return put_w(c, f_d, to_w(c, rounded(a, c.fcr31 & 3)));
            case 37: return f64_put(c, f_d, to_l(rounded(a, c.fcr31 & 3)));
        }
    } else if (fmt == 20) {
        const s32 a = (s32)f32_get(c, f_s);
        if (op == 32) { volatile float r = (float)a; return put_s(c, f_d, r); }
        if (op == 33) return put_d(c, f_d, a);
    } else if (fmt == 21) {
        const s64 a = (s64)f64_get(c, f_s);
        if (op == 32) { volatile float r = (float)a; return put_s(c, f_d, r); }
        if (op == 33) { volatile double r = (double)a; return put_d(c, f_d, r); }
    }
    LOG("[n64] no such floating point instruction: %08X at %08X\n", w, c.pc);
}

// One that doesn't branch. c.pc is its address still. False: an exception was raised, and c.pc is where it goes on
bool plain(Cpu &c, u32 w) {
    const u32 pc = c.pc, op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31, rd_ = w >> 11 & 31, sa = w >> 6 & 31;
    u64 *const g = c.gpr;
    const u64 s = g[rs], t = g[rt];
    const s64 imm = (s16)w;
    const auto put = [&](u32 r, u64 v) { if (r) g[r] = v; return true; };
    const auto fault = [&](u32 x, u32 cop = 0) { return raise(c, x, pc, c.delay, cop), false; };
    const u32 ea = (u32)s + (u32)imm;
    u64 v;
    switch (op) {
        case 0: switch (w & 63) {
            case 0: return put(rd_, sx((u32)t << sa));
            case 2: return put(rd_, sx((u32)t >> sa));
            case 3: return put(rd_, sx((u32)((s64)t >> sa)));
            case 4: return put(rd_, sx((u32)t << (s & 31)));
            case 6: return put(rd_, sx((u32)t >> (s & 31)));
            case 7: return put(rd_, sx((u32)((s64)t >> (s & 31))));
            case 12: return fault(X_SYS);
            case 13: return fault(X_BP);
            case 15: return true;
            case 16: return put(rd_, c.hi);
            case 17: return c.hi = s, true;
            case 18: return put(rd_, c.lo);
            case 19: return c.lo = s, true;
            case 20: return put(rd_, t << (s & 63));
            case 22: return put(rd_, t >> (s & 63));
            case 23: return put(rd_, (u64)((s64)t >> (s & 63)));
            case 24: { const s64 p = (s64)(s32)s * (s32)t; return c.lo = sx((u32)p), c.hi = sx((u32)(p >> 32)), true; }
            case 25: { const u64 p = (u64)(u32)s * (u32)t; return c.lo = sx((u32)p), c.hi = sx((u32)(p >> 32)), true; }
            case 26: {
                const s64 a = (s32)s, b = (s32)t;
                if (!b) return c.lo = a < 0 ? 1 : ~0ull, c.hi = (u64)a, true;
                return c.lo = sx((u32)(a / b)), c.hi = sx((u32)(a % b)), true;
            }
            case 27: {
                const u32 a = (u32)s, b = (u32)t;
                if (!b) return c.lo = ~0ull, c.hi = sx(a), true;
                return c.lo = sx(a / b), c.hi = sx(a % b), true;
            }
            case 28: { const __int128 p = (__int128)(s64)s * (s64)t; return c.lo = (u64)p, c.hi = (u64)(p >> 64), true; }
            case 29: { const unsigned __int128 p = (unsigned __int128)s * t; return c.lo = (u64)p, c.hi = (u64)(p >> 64), true; }
            case 30: {
                const s64 a = (s64)s, b = (s64)t;
                if (!b) return c.lo = a < 0 ? 1 : ~0ull, c.hi = s, true;
                if (b == -1) return c.lo = 0 - s, c.hi = 0, true;
                return c.lo = (u64)(a / b), c.hi = (u64)(a % b), true;
            }
            case 31:
                if (!t) return c.lo = ~0ull, c.hi = s, true;
                return c.lo = s / t, c.hi = s % t, true;
            case 32: {
                const u32 r = (u32)s + (u32)t;
                if (~((u32)s ^ (u32)t) & ((u32)s ^ r) & 0x80000000) return fault(X_OV);
                return put(rd_, sx(r));
            }
            case 33: return put(rd_, sx((u32)s + (u32)t));
            case 34: {
                const u32 r = (u32)s - (u32)t;
                if (((u32)s ^ (u32)t) & ((u32)s ^ r) & 0x80000000) return fault(X_OV);
                return put(rd_, sx(r));
            }
            case 35: return put(rd_, sx((u32)s - (u32)t));
            case 36: return put(rd_, s & t);
            case 37: return put(rd_, s | t);
            case 38: return put(rd_, s ^ t);
            case 39: return put(rd_, ~(s | t));
            case 42: return put(rd_, (s64)s < (s64)t);
            case 43: return put(rd_, s < t);
            case 44: {
                const u64 r = s + t;
                if (~(s ^ t) & (s ^ r) & 1ull << 63) return fault(X_OV);
                return put(rd_, r);
            }
            case 45: return put(rd_, s + t);
            case 46: {
                const u64 r = s - t;
                if ((s ^ t) & (s ^ r) & 1ull << 63) return fault(X_OV);
                return put(rd_, r);
            }
            case 47: return put(rd_, s - t);
            case 48: return (s64)s >= (s64)t ? fault(X_TR) : true;
            case 49: return s >= t ? fault(X_TR) : true;
            case 50: return (s64)s < (s64)t ? fault(X_TR) : true;
            case 51: return s < t ? fault(X_TR) : true;
            case 52: return s == t ? fault(X_TR) : true;
            case 54: return s != t ? fault(X_TR) : true;
            case 56: return put(rd_, t << sa);
            case 58: return put(rd_, t >> sa);
            case 59: return put(rd_, (u64)((s64)t >> sa));
            case 60: return put(rd_, t << (sa + 32));
            case 62: return put(rd_, t >> (sa + 32));
            case 63: return put(rd_, (u64)((s64)t >> (sa + 32)));
        } break;
        case 1: switch (rt) {
            case 8: return (s64)s >= imm ? fault(X_TR) : true;
            case 9: return s >= (u64)imm ? fault(X_TR) : true;
            case 10: return (s64)s < imm ? fault(X_TR) : true;
            case 11: return s < (u64)imm ? fault(X_TR) : true;
            case 12: return s == (u64)imm ? fault(X_TR) : true;
            case 14: return s != (u64)imm ? fault(X_TR) : true;
        } break;
        case 8: {
            const u32 r = (u32)s + (u32)imm;
            if (~((u32)s ^ (u32)imm) & ((u32)s ^ r) & 0x80000000) return fault(X_OV);
            return put(rt, sx(r));
        }
        case 9: return put(rt, sx((u32)s + (u32)imm));
        case 10: return put(rt, (s64)s < imm);
        case 11: return put(rt, s < (u64)imm);
        case 12: return put(rt, s & (u16)w);
        case 13: return put(rt, s | (u16)w);
        case 14: return put(rt, s ^ (u16)w);
        case 15: return put(rt, sx(w << 16));
        case 16:
            if (rs & 16) switch (w & 63) {
                case 1: return tlb_read(c), true;
                case 2: return tlb_write(c, c.index), true;
                case 6: return tlb_write(c, (u32)cop0_get(c, 1)), true;
                case 8: return tlb_probe(c), true;
                default: break;
            }
            else switch (rs) {
                case 0: return put(rt, sx((u32)cop0_get(c, rd_)));
                case 1: return put(rt, cop0_get(c, rd_));
                case 4: return cop0_put(c, rd_, sx((u32)t)), true;
                case 5: return cop0_put(c, rd_, t), true;
            }
            break;
        case 17:
            if (!(c.status & ST_CU1)) return fault(X_CPU, 1);
            switch (rs) {
                case 0: return put(rt, sx(f32_get(c, rd_)));
                case 1: return put(rt, f64_get(c, rd_));
                case 2: return put(rt, sx(rd_ == 31 ? c.fcr31 : rd_ == 0 ? 0xA00 : 0));
                case 4: return f32_put(c, rd_, (u32)t), true;
                case 5: return f64_put(c, rd_, t), true;
                case 6: if (rd_ == 31) c.fcr31 = (u32)t & 0x0183FFFF; return true;
            }
            return cop1(c, w), true;
        case 18: case 19: return fault(X_CPU, op - 16);
        case 24: {
            const u64 r = s + (u64)imm;
            if (~(s ^ (u64)imm) & (s ^ r) & 1ull << 63) return fault(X_OV);
            return put(rt, r);
        }
        case 25: return put(rt, s + (u64)imm);
        case 26: {  // ldl
            if (!rd(c, ea & ~7, 3, v, pc)) return false;
            const u32 k = (ea & 7) * 8;
            return put(rt, v << k | (k ? t & ((1ull << k) - 1) : 0));
        }
        case 27: {  // ldr
            if (!rd(c, ea & ~7, 3, v, pc)) return false;
            const u32 k = (7 - (ea & 7)) * 8;
            return put(rt, v >> k | (k ? t & ~(~0ull >> k) : 0));
        }
        case 32: return rd(c, ea, 0, v, pc) && put(rt, (u64)(s64)(s8)v);
        case 33: return rd(c, ea, 1, v, pc) && put(rt, (u64)(s64)(s16)v);
        case 34: {  // lwl
            if (!rd(c, ea & ~3, 2, v, pc)) return false;
            const u32 k = (ea & 3) * 8;
            return put(rt, sx((u32)v << k | ((u32)t & ((1u << k) - 1))));
        }
        case 35: return rd(c, ea, 2, v, pc) && put(rt, sx((u32)v));
        case 36: return rd(c, ea, 0, v, pc) && put(rt, (u8)v);
        case 37: return rd(c, ea, 1, v, pc) && put(rt, (u16)v);
        case 38: {  // lwr
            if (!rd(c, ea & ~3, 2, v, pc)) return false;
            const u32 k = (3 - (ea & 3)) * 8;
            return put(rt, sx((u32)v >> k | (k ? (u32)t & ~(~0u >> k) : 0)));
        }
        case 39: return rd(c, ea, 2, v, pc) && put(rt, (u32)v);
        case 40: return wr(c, ea, 0, t, pc);
        case 41: return wr(c, ea, 1, t, pc);
        case 42: {  // swl
            if (!rd(c, ea & ~3, 2, v, pc)) return false;
            const u32 k = (ea & 3) * 8;
            return wr(c, ea & ~3, 2, (u32)t >> k | (k ? (u32)v & ~(~0u >> k) : 0), pc);
        }
        case 43: return wr(c, ea, 2, t, pc);
        case 44: {  // sdl
            if (!rd(c, ea & ~7, 3, v, pc)) return false;
            const u32 k = (ea & 7) * 8;
            return wr(c, ea & ~7, 3, t >> k | (k ? v & ~(~0ull >> k) : 0), pc);
        }
        case 45: {  // sdr
            if (!rd(c, ea & ~7, 3, v, pc)) return false;
            const u32 k = (7 - (ea & 7)) * 8;
            return wr(c, ea & ~7, 3, t << k | (k ? v & ((1ull << k) - 1) : 0), pc);
        }
        case 46: {  // swr
            if (!rd(c, ea & ~3, 2, v, pc)) return false;
            const u32 k = (3 - (ea & 3)) * 8;
            return wr(c, ea & ~3, 2, (u32)t << k | ((u32)v & ((1u << k) - 1)), pc);
        }
        case 47: return sys_cache(c, rt, ea), true;
        case 48: if (!rd(c, ea, 2, v, pc)) return false; return c.ll = true, put(rt, sx((u32)v));
        case 52: if (!rd(c, ea, 3, v, pc)) return false; return c.ll = true, put(rt, v);
        case 56: case 60:
            if (c.ll && !wr(c, ea, op == 56 ? 2 : 3, t, pc)) return false;
            put(rt, c.ll);
            return c.ll = false, true;
        case 49: case 53:
            if (!(c.status & ST_CU1)) return fault(X_CPU, 1);
            if (!rd(c, ea, op == 49 ? 2 : 3, v, pc)) return false;
            return op == 49 ? f32_put(c, rt, (u32)v) : f64_put(c, rt, v), true;
        case 57: case 61:
            if (!(c.status & ST_CU1)) return fault(X_CPU, 1);
            return op == 57 ? wr(c, ea, 2, f32_get(c, rt), pc) : wr(c, ea, 3, f64_get(c, rt), pc);
        case 55: return rd(c, ea, 3, v, pc) && put(rt, v);
        case 63: return wr(c, ea, 3, t, pc);
    }
    LOG("[n64] no such instruction: %08X at %08X\n", w, pc);
    return fault(X_RI);
}

}  // namespace

void raise(Cpu &c, u32 code, u32 pc, bool delay, u32 coprocessor) {
    u32 to = 0x80000180;
    if (!(c.status & ST_EXL)) {
        c.epc = delay ? pc - 4 : pc;
        c.cause = (c.cause & 0x7FFFFFFF) | (u32)delay << 31;
        if (code == (X_TLBL | 0x100) || code == (X_TLBS | 0x100)) to = 0x80000000;  // (there's no such page: one that isn't valid goes where the rest do)
    }
    code &= 31;
    c.cause = (c.cause & ~0x3000007Cu) | code << 2 | coprocessor << 28;
    if (code == X_TLBL || code == X_TLBS || code == X_MOD) {
        c.context = (c.context & 0xFF800000) | (c.bad_vaddr >> 13 << 4 & 0x7FFFF0);
        c.entry_hi = sx((c.bad_vaddr & 0xFFFFE000) | ((u32)c.entry_hi & 0xFF));
    }
    c.status |= ST_EXL;
    c.pc = to, c.left = 1;
}

bool physical(Cpu &c, u32 a, bool write, u32 &to, bool quiet) {
    if (a >> 30 == 2) return to = a & 0x1FFFFFFF, true;
    Cpu::Found &f = c.found[a >> 12 & 63];
    const u32 tag = (a & ~0xFFFu) | ((u32)c.entry_hi & 0xFF) << 2 | 1;
    if ((f.tag & ~2u) == tag && (!write || f.tag & 2)) return to = f.at | (a & 0xFFF), true;
    for (const Cpu::Tlb &t : c.tlb) {
        const u32 m = t.mask | 0x1FFF;
        if ((a ^ t.hi) & ~m || !(t.global || ((t.hi ^ (u32)c.entry_hi) & 0xFF) == 0)) continue;
        const u32 half = (m + 1) >> 1, lo = t.lo[(a & half) != 0];
        if (!(lo & 2)) { if (!quiet) c.bad_vaddr = a, raise(c, write ? X_TLBS : X_TLBL, c.pc, c.delay); return false; }
        if (write && !(lo & 4)) { if (!quiet) c.bad_vaddr = a, raise(c, X_MOD, c.pc, c.delay); return false; }
        to = ((lo >> 6 << 12) & ~(half - 1)) | (a & (half - 1));
        return f = {tag | (lo & 4) >> 1, to & ~0xFFFu}, true;
    }
    if (!quiet) c.bad_vaddr = a, raise(c, (write ? X_TLBS : X_TLBL) | 0x100, c.pc, c.delay);
    return false;
}

u32 fetch(Cpu &c, u32 a, bool &ok) {
    u32 p;
    ok = !(a & 3) && physical(c, a, false, p);
    if (!ok) { if (a & 3) c.bad_vaddr = a, raise(c, X_ADEL, a, c.delay); return 0; }
    return p < RAM ? be32(c.ram + p) : (u32)sys_read(c, p, 2);
}

static void come_back(Cpu &c) {  // eret
    if (c.status & ST_ERL) c.pc = c.error_epc, c.status &= ~ST_ERL;
    else c.pc = c.epc, c.status &= ~ST_EXL;
    c.ll = false, sys_check_interrupts(c);
}

void step(Cpu &c) {
    bool ok;
#ifdef WATCH
    static u32 last, was;
    if (const u32 v = be32(c.ram + WATCH); v != last) LOG("[watch] %08x to %08x, by what's before %08x (after %08x)\n", last, v, c.pc, was), last = v;
    was = c.pc;
#endif
    const u32 pc = c.pc, w = fetch(c, pc, ok);
    if (!ok) return;
    const u32 op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31;
    const u64 s = c.gpr[rs], t = c.gpr[rt];
#ifdef REGS
    extern u64 g_regs[64], g_ops[128];
    if (op < 2 || (op >= 4 && op != 17 && op != 16)) g_regs[rs]++;
    if (op != 1 && op != 17 && op != 49 && op != 57 && op != 53 && op != 61) g_regs[rt]++;
    if (!op) g_regs[w >> 11 & 31]++, g_ops[64 + (w & 63)]++; else g_ops[op]++;
#endif
    const u32 near = pc + 4 + ((u32)(s16)w << 2);
    bool branch = true, taken = false, likely = false;
    u32 to = near, link = 0;
    switch (op) {
        case 0:
            if ((w & 63) == 8) taken = true, to = (u32)s;
            else if ((w & 63) == 9) taken = true, to = (u32)s, link = w >> 11 & 31;
            else branch = false;
            break;
        case 1:
            if (rt & 12) { branch = false; break; }
            taken = ((s64)s < 0) != (rt & 1), likely = rt & 2, link = rt & 16 ? 31 : 0;
            break;
        case 2: case 3: taken = true, to = ((pc + 4) & 0xF0000000) | (w & 0x03FFFFFF) << 2, link = op == 3 ? 31 : 0; break;
        case 4: case 20: taken = s == t, likely = op & 16; break;
        case 5: case 21: taken = s != t, likely = op & 16; break;
        case 6: case 22: taken = (s64)s <= 0, likely = op & 16; break;
        case 7: case 23: taken = (s64)s > 0, likely = op & 16; break;
        case 17:
            if (rs != 8 || !(c.status & ST_CU1)) { branch = false; break; }
            taken = (c.fcr31 >> 23 & 1) == (rt & 1), likely = rt & 2;
            break;
        case 16:
            if (rs & 16 && (w & 63) == 24) return c.cycles--, come_back(c);  // (eret has no delay slot)
            [[fallthrough]];
        default: branch = false;
    }
    c.cycles--;
    if (!branch) {
        if (plain(c, w)) c.pc = pc + 4;
        return;
    }
    if (link) c.gpr[link] = sx(pc + 8);
    if (!taken && likely) return void(c.pc = pc + 8);
    c.pc = pc + 4, c.delay = true;
    const u32 in = fetch(c, pc + 4, ok);
    const bool on = ok && plain(c, in);
    c.delay = false, c.cycles--;
    if (on) c.pc = taken ? to : pc + 8;
    if (taken && to == pc && !in) c.idle = 1;  // (it goes to itself: nothing but an interrupt takes it from there)
}

static void come_from(Cpu *c, u32 pc) { c->pc = pc & ~1u, c->delay = pc & 1, c->left = 0; }
void rare(Cpu *c, u32 inst, u32 pc) {
    come_from(c, pc);
    const u32 status = c->status;
    if ((inst & 0xFE00003F) == 0x42000018) come_back(*c), c->left = 1;
    else if (plain(*c, inst) && (c->status ^ status) & ST_FR) c->pc += 4, c->left = 1;  // (the code for it is another)
    c->delay = false;
}
u64 slow_read(Cpu *c, u32 a, u32 how, u32 pc) {
    come_from(c, pc);
    u64 v = 0;
    rd(*c, a, how & 3, v, c->pc), c->delay = false;
    return v;
}
void slow_write(Cpu *c, u32 a, u32 how, u32 pc, u64 v) { come_from(c, pc), wr(*c, a, how & 3, v, c->pc), c->delay = false; }

}  // namespace n64
