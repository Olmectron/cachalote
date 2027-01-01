#include "rsp.h"

#include <algorithm>

#include "machine.h"
#include "translate.h"

namespace n64 {
namespace {

// A vector's byte, counted as the console does: the first is the highest of element 0
u8 byte_of(const V16 &v, u32 k) { return ((const u8 *)&v)[k ^ 1]; }
void put_byte(V16 &v, u32 k, u8 b) { ((u8 *)&v)[k ^ 1] = b; }

struct Tables {
    u16 inverse[512], root[512];
    Tables() {
        inverse[0] = 0xFFFF;
        for (u32 k = 1; k < 512; k++) inverse[k] = (u16)(((1ull << 34) / (k + 512) + 1) >> 8);
        for (u32 k = 0; k < 512; k++) {
            const u64 a = (k + 512) >> (k & 1);
            u64 lo = 1 << 17, hi = 1 << 18;  // the largest whose square, times a, isn't 2^44 yet
            while (hi - lo > 1) { const u64 b = (lo + hi) / 2; (a * b * b < 1ull << 44 ? lo : hi) = b; }
            root[k] = (u16)(lo >> 1);
        }
    }
};
const Tables k_tables;

// The second operand's elements as the instruction asks for them
V16 spread(const V16 &v, u32 e) {
    switch (e) {
        case 0: case 1: return v;
        case 2: return __builtin_shufflevector(v, v, 0, 0, 2, 2, 4, 4, 6, 6);
        case 3: return __builtin_shufflevector(v, v, 1, 1, 3, 3, 5, 5, 7, 7);
        case 4: return __builtin_shufflevector(v, v, 0, 0, 0, 0, 4, 4, 4, 4);
        case 5: return __builtin_shufflevector(v, v, 1, 1, 1, 1, 5, 5, 5, 5);
        case 6: return __builtin_shufflevector(v, v, 2, 2, 2, 2, 6, 6, 6, 6);
        case 7: return __builtin_shufflevector(v, v, 3, 3, 3, 3, 7, 7, 7, 7);
    }
    const u16 x = v[e & 7];
    return V16{x, x, x, x, x, x, x, x};
}

S32 sx(const V16 &v) { return __builtin_convertvector((S16)v, S32); }
U32 zx(const V16 &v) { return __builtin_convertvector(v, U32); }
V16 low(const S32 &v) { return __builtin_convertvector((U32)v, V16); }
V16 high(const S32 &v) { return __builtin_convertvector((U32)v >> 16, V16); }

// The accumulators' two highest parts as one number, as they're kept, and back
S32 top(const RspCpu &c) { S32 v; return memcpy(&v, c.acc, 32), v; }
void put_top(RspCpu &c, const S32 &v) { memcpy((void *)c.acc, &v, 32); }
V16 clamp_s(const S32 &v) {
    S32 x = v > 32767 ? (S32{} + 32767) : v;
    x = x < -32768 ? (S32{} - 32768) : x;
    return low(x);
}
V16 clamp_u(const S32 &v) { return low(v < 0 ? S32{} : v > 32767 ? (S32{} + 65535) : v); }
V16 clamp_l(const S32 &t, const V16 &lo) { return low(t < -32768 ? S32{} : t > 32767 ? (S32{} + 65535) : (S32)zx(lo)); }
// p, 32 bits with a sign or without one, is added to the accumulators
void add(RspCpu &c, const U32 &p, const S32 &above) {
    const U32 lo = zx(c.acc[2]) + (p & 0xFFFF);
    c.acc[2] = low((S32)lo);
    put_top(c, top(c) + above + (S32)(lo >> 16));
}

u32 mask(const V16 &v) { u32 m = 0; for (u32 k = 0; k < 8; k++) m |= (v[k] & 1) << k; return m; }
V16 unmask(u32 m) { V16 v; for (u32 k = 0; k < 8; k++) v[k] = m >> k & 1 ? 0xFFFF : 0; return v; }
V16 pick(const V16 &m, const V16 &yes, const V16 &no) { return (yes & m) | (no & ~m); }

void computes(RspCpu &c, u32 w) {
    const u32 e = w >> 21 & 15, op = w & 63, de = w >> 11 & 31;
    const V16 s = c.vr[w >> 11 & 31], whole = c.vr[w >> 16 & 31], t = spread(whole, e);
    V16 &d = c.vr[w >> 6 & 31];
    const S16 ss = (S16)s, ts = (S16)t;
    V16 &lo = c.acc[2];
    const auto flags = [&](const V16 &m) { c.vcc_lt = m, c.vcc_ge = c.vco_carry = c.vco_ne = c.vce = V16{}; d = lo = pick(m, s, t); };
    switch (op) {
        case 0x00: case 0x01: {  // vmulf, vmulu
            const S32 p = sx(s) * sx(t);
            const U32 l = (U32)p * 2 + 0x8000;
            // (the double of it is a number of 33 bits only when both are the lowest there is)
            const S32 t_ = (p >> 15) + (S32)(((U32)p << 1 & 0xFFFF) >= 0x8000 ? (U32{} + 1) : U32{});
            lo = low((S32)l), put_top(c, t_), d = op ? clamp_u(t_) : clamp_s(t_);
            break;
        }
        case 0x02: case 0x0A: {  // vrndp, vrndn
            S32 h = top(c);
            for (u32 k = 0; k < 8; k++) {
                s64 a = (s64)h[k] * 65536 + lo[k];
                if (op == 2 ? a >= 0 : a < 0) a += (s64)(s16)t[k] * (de & 1 ? 65536 : 1);
                h[k] = (s32)(a >> 16), lo[k] = (u16)a;
            }
            put_top(c, h), d = clamp_s(h);
            break;
        }
        case 0x03: {  // vmulq
            S32 p = sx(s) * sx(t);
            p = p < 0 ? p + 31 : p;
            put_top(c, p), lo = V16{}, d = clamp_s(p >> 1) & 0xFFF0;
            break;
        }
        case 0x0B: {  // vmacq
            S32 p = top(c);
            for (u32 k = 0; k < 8; k++) if (!(p[k] & 32)) p[k] += p[k] < 0 ? 32 : p[k] >= 32 ? -32 : 0;
            put_top(c, p), d = clamp_s(p >> 1) & 0xFFF0;
            break;
        }
        case 0x04: lo = high((S32)(zx(s) * zx(t))), put_top(c, S32{}), d = lo; break;
        case 0x05: { const S32 p = sx(s) * (S32)zx(t); lo = low(p), put_top(c, p >> 16), d = high(p); break; }
        case 0x06: { const S32 p = (S32)zx(s) * sx(t); lo = low(p), put_top(c, p >> 16), d = lo; break; }
        case 0x07: { const S32 p = sx(s) * sx(t); lo = V16{}, put_top(c, p), d = clamp_s(p); break; }
        case 0x08: case 0x09: {  // vmacf, vmacu
            const S32 p = sx(s) * sx(t);
            add(c, (U32)p << 1, p >> 15), d = op & 1 ? clamp_u(top(c)) : clamp_s(top(c));
            break;
        }
        case 0x0C: add(c, zx(s) * zx(t) >> 16, S32{}), d = clamp_l(top(c), lo); break;
        case 0x0D: { const S32 p = sx(s) * (S32)zx(t); add(c, (U32)p, p >> 16), d = clamp_s(top(c)); break; }
        case 0x0E: { const S32 p = (S32)zx(s) * sx(t); add(c, (U32)p, p >> 16), d = clamp_l(top(c), lo); break; }
        case 0x0F: put_top(c, top(c) + sx(s) * sx(t)), d = clamp_s(top(c)); break;
        case 0x10: { const S32 r = sx(s) + sx(t) - sx(c.vco_carry); lo = low(r), d = clamp_s(r), c.vco_carry = c.vco_ne = V16{}; break; }
        case 0x11: { const S32 r = sx(s) - sx(t) + sx(c.vco_carry); lo = low(r), d = clamp_s(r), c.vco_carry = c.vco_ne = V16{}; break; }
        case 0x13: {
            const V16 neg = (V16)(ss < 0), zero = (V16)(ss == 0);
            lo = pick(neg, V16{} - t, t) & ~zero;
            d = pick(neg & (V16)(t == 0x8000), V16{} + 0x7FFF, lo);
            break;
        }
        case 0x14: { const V16 r = s + t; c.vco_carry = (V16)(r < s), c.vco_ne = V16{}, d = lo = r; break; }
        case 0x15: { const V16 r = s - t; c.vco_carry = (V16)(s < t), c.vco_ne = (V16)(r != 0), d = lo = r; break; }
        case 0x1D: d = e == 8 ? high(top(c)) : e == 9 ? low(top(c)) : e == 10 ? lo : V16{}; break;
        case 0x20: flags((V16)(ss < ts) | ((V16)(s == t) & c.vco_carry & c.vco_ne)); break;
        case 0x21: flags((V16)(s == t) & ~c.vco_ne); break;
        case 0x22: flags((V16)(s != t) | c.vco_ne); break;
        case 0x23: flags((V16)(ss > ts) | ((V16)(s == t) & ~(c.vco_carry & c.vco_ne))); break;
        case 0x24: {  // vcl
            const V16 sum = s + t, over = (V16)(sum < s), none = (V16)(sum == 0);
            const V16 le = pick(c.vce, none | ~over, none & ~over), ge = (V16)(s >= t);
            c.vcc_lt = pick(c.vco_carry & ~c.vco_ne, le, c.vcc_lt);
            c.vcc_ge = pick(~c.vco_carry & ~c.vco_ne, ge, c.vcc_ge);
            lo = pick(c.vco_carry, pick(c.vcc_lt, V16{} - t, s), pick(c.vcc_ge, t, s));
            c.vco_carry = c.vco_ne = c.vce = V16{}, d = lo;
            break;
        }
        case 0x25: {  // vch
            const V16 other = (V16)((S16)(s ^ t) < 0), sum = s + t, less = s - t, neg = (V16)(ts < 0);
            const V16 le = (V16)((S16)sum <= 0), ge = (V16)((S16)less >= 0);
            lo = pick(other, pick(le, V16{} - t, s), pick(ge, t, s));
            c.vcc_lt = pick(other, le, neg), c.vcc_ge = pick(other, neg, ge);
            c.vco_ne = (V16)(pick(other, sum, less) != 0) & (V16)(s != ~t);
            c.vce = other & (V16)(sum == 0xFFFF), c.vco_carry = other, d = lo;
            break;
        }
        case 0x26: {  // vcr
            const V16 other = (V16)((S16)(s ^ t) < 0), neg = (V16)(ts < 0);
            const V16 le = (V16)((S16)(s + t + 1) <= 0), ge = (V16)((S16)(s - t) >= 0);
            lo = pick(other, pick(le, ~t, s), pick(ge, t, s));
            c.vcc_lt = pick(other, le, neg), c.vcc_ge = pick(other, neg, ge);
            c.vco_carry = c.vco_ne = c.vce = V16{}, d = lo;
            break;
        }
        case 0x27: d = lo = pick(c.vcc_lt, s, t), c.vco_carry = c.vco_ne = V16{}; break;
        case 0x28: d = lo = s & t; break;
        case 0x29: d = lo = ~(s & t); break;
        case 0x2A: d = lo = s | t; break;
        case 0x2B: d = lo = ~(s | t); break;
        case 0x2C: d = lo = s ^ t; break;
        case 0x2D: d = lo = ~(s ^ t); break;
        case 0x30: case 0x31: case 0x34: case 0x35: {  // vrcp, vrcpl, vrsq, vrsql
            const s32 in = op & 1 && c.div_double ? (s32)(c.div_in << 16 | whole[e & 7]) : (s16)whole[e & 7];
            const s32 m = in >> 31;
            u32 data = (u32)(in ^ m), r;
            if (in > -32768) data -= m;
            if (!data) r = 0x7FFFFFFF;
            else if (in == -32768) r = 0xFFFF0000;
            else {
                const u32 by = __builtin_clz(data), k = (data << by & 0x7FC00000) >> 22;
                if (op & 4) r = ((0x10000 | k_tables.root[(k & 0x1FE) | (by & 1)]) << 14) >> ((31 - by) >> 1) ^ m;
                else r = ((0x10000 | k_tables.inverse[k]) << 14) >> (31 - by) ^ m;
            }
            c.div_double = 0, c.div_out = r >> 16, lo = t, d[de & 7] = (u16)r;
            break;
        }
        case 0x32: case 0x36: lo = t, c.div_double = 1, c.div_in = whole[e & 7], d[de & 7] = c.div_out; break;
        case 0x33: lo = t, d[de & 7] = t[de & 7]; break;
        case 0x37: case 0x3F: break;
        default: lo = s + t, d = V16{};
    }
}

void loads(RspCpu &c, u32 w) {
    const u32 k = w >> 11 & 31, e = w >> 7 & 15, t = w >> 16 & 31;
    const s32 off = (s32)(w << 25) >> 25;
    u32 a = c.gpr[w >> 21 & 31];
    V16 &v = c.vr[t];
    const auto at = [&](u32 x) -> u8 { return c.dmem[x & 0xFFF]; };
    switch (k) {
        case 0: case 1: case 2: case 3: {
            a += off << k;
            for (u32 n = 0; n < 1u << k && e + n < 16; n++) put_byte(v, e + n, at(a + n));
            break;
        }
        case 4: {
            a += off * 16;
            for (u32 n = e, end = std::min(16 + e - (a & 15), 16u); n < end; n++) put_byte(v, n, at(a++));
            break;
        }
        case 5: {
            a += off * 16;
            u32 n = 16 - ((a & 15) - e);
            for (a &= ~15u; n < 16; n++) put_byte(v, n & 15, at(a++));
            break;
        }
        case 6: case 7: {
            a += off * 8;
            const u32 from = (a & 7) - e;
            a &= ~7u;
            for (u32 n = 0; n < 8; n++) v[n] = at(a + ((from + n) & 15)) << (k == 6 ? 8 : 7);
            break;
        }
        case 8: {
            a += off * 16;
            const u32 from = (a & 7) - e;
            a &= ~7u;
            for (u32 n = 0; n < 8; n++) v[n] = at(a + ((from + n * 2) & 15)) << 7;
            break;
        }
        case 9: {
            a += off * 16;
            const u32 from = (a & 7) - e;
            a &= ~7u;
            V16 x;
            for (u32 n = 0; n < 4; n++) x[n] = at(a + ((from + n * 4) & 15)) << 7, x[n + 4] = at(a + ((from + n * 4 + 8) & 15)) << 7;
            for (u32 n = e; n < std::min(e + 8, 16u); n++) put_byte(v, n, byte_of(x, n));
            break;
        }
        case 11: {
            a += off * 16;
            const u32 begin = a & ~7u;
            a = begin + ((e + (a & 8)) & 15);
            for (u32 n = 0, r = e >> 1; n < 8; n++, r = (r + 1) & 7) {
                V16 &x = c.vr[(t & ~7u) + r];
                put_byte(x, n * 2, at(a++));
                if (a == begin + 16) a = begin;
                put_byte(x, n * 2 + 1, at(a++));
                if (a == begin + 16) a = begin;
            }
            break;
        }
    }
}

void stores(RspCpu &c, u32 w) {
    const u32 k = w >> 11 & 31, e = w >> 7 & 15, t = w >> 16 & 31;
    const s32 off = (s32)(w << 25) >> 25;
    u32 a = c.gpr[w >> 21 & 31];
    const V16 &v = c.vr[t];
    const auto put = [&](u32 x, u32 b) { c.dmem[x & 0xFFF] = (u8)b; };
    switch (k) {
        case 0: case 1: case 2: case 3:
            a += off << k;
            for (u32 n = 0; n < 1u << k; n++) put(a + n, byte_of(v, (e + n) & 15));
            break;
        case 4:
            a += off * 16;
            for (u32 n = e, end = e + (16 - (a & 15)); n < end; n++) put(a++, byte_of(v, n & 15));
            break;
        case 5: {
            a += off * 16;
            const u32 end = e + (a & 15), from = 16 - (a & 15);
            a &= ~15u;
            for (u32 n = e; n < end; n++) put(a++, byte_of(v, (n + from) & 15));
            break;
        }
        case 6: case 7:
            a += off * 8;
            for (u32 n = e; n < e + 8; n++) put(a++, ((n & 15) < 8) == (k == 6) ? byte_of(v, (n & 7) << 1) : v[n & 7] >> 7);
            break;
        case 8: {
            a += off * 16;
            const u32 from = a & 7;
            a &= ~7u;
            for (u32 n = 0; n < 8; n++) put(a + ((from + n * 2) & 15), byte_of(v, (e + n * 2) & 15) << 1 | byte_of(v, (e + n * 2 + 1) & 15) >> 7);
            break;
        }
        case 9: {
            a += off * 16;
            const u32 from = a & 7;
            a &= ~7u;
            static const s8 order[16][4] = {{0, 1, 2, 3}, {6, 7, 4, 5}, {-1}, {-1}, {1, 2, 3, 0}, {7, 4, 5, 6}, {-1}, {-1}, {4, 5, 6, 7}, {-1}, {-1}, {3, 0, 1, 2}, {5, 6, 7, 4}, {-1}, {-1}, {0, 1, 2, 3}};
            for (u32 n = 0; n < 4; n++) put(a + ((from + n * 4) & 15), order[e][0] < 0 ? 0 : v[order[e][n]] >> 7);
            break;
        }
        case 10: {
            a += off * 16;
            u32 from = a & 7;
            a &= ~7u;
            for (u32 n = e; n < e + 16; n++) put(a + (from++ & 15), byte_of(v, n & 15));
            break;
        }
        case 11: {
            a += off * 16;
            u32 x = 16 - (e & ~1u), from = (a & 7) - (e & ~1u);
            a &= ~7u;
            for (u32 n = t & ~7u; n < (t & ~7u) + 8; n++) for (u32 j = 0; j < 2; j++) put(a + (from++ & 15), byte_of(c.vr[n], x++ & 15));
            break;
        }
    }
}

}  // namespace

void rsp_vector(RspCpu *c, u32 w) {
    const u32 op = w >> 26;
    if (op == 50) return loads(*c, w);
    if (op == 58) return stores(*c, w);
    if (w >> 25 & 1) return computes(*c, w);
    const u32 rt = w >> 16 & 31, rd = w >> 11 & 31, e = w >> 7 & 15;
    switch (w >> 21 & 15) {
        case 0: if (rt) c->gpr[rt] = (u32)(s32)(s16)(byte_of(c->vr[rd], e) << 8 | byte_of(c->vr[rd], (e + 1) & 15)); break;
        case 2: {
            const V16 &lo = (rd & 3) == 0 ? c->vco_carry : (rd & 3) == 1 ? c->vcc_lt : c->vce, hi = (rd & 3) == 0 ? c->vco_ne : (rd & 3) == 1 ? c->vcc_ge : V16{};
            if (rt) c->gpr[rt] = (u32)(s32)(s16)(mask(hi) << 8 | mask(lo));
            break;
        }
        case 4:
            put_byte(c->vr[rd], e, c->gpr[rt] >> 8);
            if (e != 15) put_byte(c->vr[rd], e + 1, c->gpr[rt]);
            break;
        case 6: {
            const V16 lo = unmask(c->gpr[rt]), hi = unmask(c->gpr[rt] >> 8);
            if ((rd & 3) == 0) c->vco_carry = lo, c->vco_ne = hi;
            else if ((rd & 3) == 1) c->vcc_lt = lo, c->vcc_ge = hi;
            else c->vce = lo;
            break;
        }
    }
}

// ---- the chips' registers, as it has them
static Machine &of(RspCpu *c) { return *(Machine *)c->of; }
static void put0(RspCpu *c, u32 r, u32 v) {
    Machine &m = of(c);
    if (r < 8) {
        if (r == 4) {  // (it stops itself so)
            const u32 was = m.sp_status;
            m.sp_runs = true, m.sp_set_status(v);
            if (m.sp_status & 1) c->stop = 1, m.sp_status = (m.sp_status & ~1u) | (was & 1);
        } else m.write(0x04040000 + 4 * r, v, 2);
    } else m.write(0x04100000 + 4 * (r - 8), v, 2);
    if (m.rsp->changed && m.rsp->translates && !c->stop) c->stop = 4;  // (its program is another one now)
}
static u32 get0(RspCpu *c, u32 r) {
    Machine &m = of(c);
    if (r == 4) { if (--c->left < 0) c->stop = 2; return m.sp_status; }  // (one that waits for somebody to tell it something has to let them)
    return r < 8 ? m.read(0x04040000 + 4 * r, 2) : m.read(0x04100000 + 4 * (r - 8), 2);
}

Rsp::Rsp(Machine &m_) : m(m_), pc(m_.sp_pc) { memset((void *)&cpu, 0, sizeof cpu), cpu.dmem = m.sp_mem, cpu.of = &m, cpu.put0 = put0, cpu.get0 = get0, cpu.vector = rsp_vector; }

void Rsp::step() {
    RspCpu &c = cpu;
    const u32 w = be32(m.sp_mem + 0x1000 + (c.pc & 0xFFC)), rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31;
    c.pc = c.jump, c.jump = (c.pc + 4) & 0xFFC;  // (c.pc is the next one's now, the one in a branch's delay slot)
    const u32 after = c.pc;
    const u32 s = c.gpr[rs], t = c.gpr[rt], a = s + (u32)(s32)(s16)w;
    const s32 imm = (s16)w;
    const auto go = [&](bool yes) { if (yes) c.jump = (after + (imm << 2)) & 0xFFC; };
    const auto at = [&](u32 x) -> u32 { return c.dmem[x & 0xFFF]; };
    const auto put = [&](u32 x, u32 v) { c.dmem[x & 0xFFF] = (u8)v; };
    switch (w >> 26) {
        case 0: switch (w & 63) {
            case 0: c.gpr[rd] = t << sa; break;
            case 2: c.gpr[rd] = t >> sa; break;
            case 3: c.gpr[rd] = (u32)((s32)t >> sa); break;
            case 4: c.gpr[rd] = t << (s & 31); break;
            case 6: c.gpr[rd] = t >> (s & 31); break;
            case 7: c.gpr[rd] = (u32)((s32)t >> (s & 31)); break;
            case 8: c.jump = s & 0xFFC; break;
            case 9: c.jump = s & 0xFFC, c.gpr[rd] = (after + 4) & 0xFFC; break;
            case 13: c.stop = 3; break;
            case 32: case 33: c.gpr[rd] = s + t; break;
            case 34: case 35: c.gpr[rd] = s - t; break;
            case 36: c.gpr[rd] = s & t; break;
            case 37: c.gpr[rd] = s | t; break;
            case 38: c.gpr[rd] = s ^ t; break;
            case 39: c.gpr[rd] = ~(s | t); break;
            case 42: c.gpr[rd] = (s32)s < (s32)t; break;
            case 43: c.gpr[rd] = s < t; break;
        } break;
        case 1:
            go(((s32)s < 0) != (rt & 1));
            if (rt & 16) c.gpr[31] = (after + 4) & 0xFFC;
            break;
        case 3: c.gpr[31] = (after + 4) & 0xFFC; [[fallthrough]];
        case 2: c.jump = w << 2 & 0xFFC; break;
        case 4: go(s == t); break;
        case 5: go(s != t); break;
        case 6: go((s32)s <= 0); break;
        case 7: go((s32)s > 0); break;
        case 8: case 9: c.gpr[rt] = s + imm; break;
        case 10: c.gpr[rt] = (s32)s < imm; break;
        case 11: c.gpr[rt] = s < (u32)imm; break;
        case 12: c.gpr[rt] = s & (u16)w; break;
        case 13: c.gpr[rt] = s | (u16)w; break;
        case 14: c.gpr[rt] = s ^ (u16)w; break;
        case 15: c.gpr[rt] = w << 16; break;
        case 16:
            if (rs == 0) c.gpr[rt] = get0(&c, rd & 15);
            else if (rs == 4) put0(&c, rd & 15, t);
            break;
        case 18: case 50: case 58: rsp_vector(&c, w); break;
        case 32: c.gpr[rt] = (u32)(s32)(s8)at(a); break;
        case 33: c.gpr[rt] = (u32)(s32)(s16)(at(a) << 8 | at(a + 1)); break;
        case 35: case 39: c.gpr[rt] = at(a) << 24 | at(a + 1) << 16 | at(a + 2) << 8 | at(a + 3); break;
        case 36: c.gpr[rt] = at(a); break;
        case 37: c.gpr[rt] = at(a) << 8 | at(a + 1); break;
        case 40: put(a, t); break;
        case 41: put(a, t >> 8), put(a + 1, t); break;
        case 43: put(a, t >> 24), put(a + 1, t >> 16), put(a + 2, t >> 8), put(a + 3, t); break;
    }
    c.gpr[0] = 0, steps++;
}

Rsp::~Rsp() = default;

u32 Rsp::run() {
    RspCpu &c = cpu;
    constexpr s32 MOST = 20000000;
    c.pc = pc & 0xFFC, c.jump = (c.pc + 4) & 0xFFC, c.stop = 0, c.left = 100, steps = 0;
#ifdef __aarch64__
    c.budget = MOST;
    while (translates && !c.stop && c.budget > 0) {
        if (make(c.pc)) {
            ((void (*)(RspCpu *, const u8 *))(m.code->rx + now->enter))(&c, m.code->rx + now->table[c.pc >> 2]);
            if (c.stop == 4) c.stop = 0;
            if (c.stop != 5) continue;
            c.stop = 0;
        }
        // (an instruction, or a jump and the one in its delay slot)
        c.jump = (c.pc + 4) & 0xFFC;
        do step(), c.budget--; while ((!c.stop || c.stop == 4) && c.jump != ((c.pc + 4) & 0xFFC));
        if (c.stop == 4) c.stop = 0;
    }
    if (translates) steps = (u32)(MOST - c.budget);
#endif
    while (!c.stop && steps < (u32)MOST) step();
    pc = c.pc;
    const u32 why = c.stop;
    c.stop = 0;
    // (by a break it's over; or it only stopped itself; or it waits for the processor to tell it something, and goes on then)
    m.sp_after = why == 3 ? 3 : why == 1 ? 1 : 0, m.sp_waits = why == 2;
    return steps * 3 / 4;  // (its clock is 62.5 MHz)
}

}  // namespace n64
