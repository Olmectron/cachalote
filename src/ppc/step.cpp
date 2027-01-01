// One PowerPC instruction at a time, written to be read against the manual: the reference the translator is checked against on the PC,
// and what the translated code calls for the few instructions it leaves (translate.cpp's rare ones).
#include <cmath>

#include "cpu.h"
#include "estimates.h"

namespace {
u32 bits(u32 v, u32 from, u32 n) { return v >> (32 - from - n) & ((1u << n) - 1); }  // (the manual counts bits from the top)
u32 rotl(u32 v, u32 n) { return n ? v << n | v >> (32 - n) : v; }
u32 mask(u32 mb, u32 me) {
    const u32 a = 0xFFFFFFFFu >> mb, b = 0xFFFFFFFFu << (31 - me);
    return mb <= me ? a & b : a | b;
}

bool is_hw(const Cpu &c, u32 ea) { return HARDWARE && (ea >> HW_BIT & 1 || ((ea & PHYS) >= PAGED && c.spr[SPR_SDR1])); }
template <class T> T load(Cpu &c, u32 ea) {
    if (is_hw(c, ea)) {
        if constexpr (sizeof(T) == 8) return (u64)c.read(&c, ea, 4) << 32 | c.read(&c, ea + 4, 4);
        else return (T)c.read(&c, ea, sizeof(T));
    }
    const u8 *p = c.mem + (ea & PHYS);
    if constexpr (sizeof(T) == 1) return *p;
    if constexpr (sizeof(T) == 2) return be16(p);
    if constexpr (sizeof(T) == 4) return be32(p);
    if constexpr (sizeof(T) == 8) return be64(p);
}
template <class T> void store(Cpu &c, u32 ea, T v) {
    if (is_hw(c, ea)) return c.write(&c, ea, v, sizeof(T));
    u8 *p = c.mem + (ea & PHYS);
    if constexpr (sizeof(T) == 1) *p = v;
    if constexpr (sizeof(T) == 2) put16(p, v);
    if constexpr (sizeof(T) == 4) put32(p, v);
    if constexpr (sizeof(T) == 8) put64(p, v);
}

u32 xer_get(const Cpu &c) { return c.so << 31 | c.ov << 30 | c.ca << 29 | c.xer_count; }
void xer_set(Cpu &c, u32 v) { c.so = v >> 31, c.ov = v >> 30 & 1, c.ca = v >> 29 & 1, c.xer_count = v & 0x7F; }

void cr_signed(Cpu &c, u32 f, s32 a, s32 b) { c.cr[f] = (a < b ? 8 : a > b ? 4 : 2) | c.so; }
void cr_unsigned(Cpu &c, u32 f, u32 a, u32 b) { c.cr[f] = (a < b ? 8 : a > b ? 4 : 2) | c.so; }
u64 raw(double d) { return std::bit_cast<u64>(d); }
double dbl(u64 v) { return std::bit_cast<double>(v); }

// One over a number and one over its square root, estimates: programs work the rest out from there, and some count on how far the consoles' own are. One step from it never
// goes over what's right, so a direction that's made so isn't longer than one: a program that asks for the angle of it stops if it is.
double rsqrte(double v) {
    const u64 b = raw(v);
    if ((b >> 52) - 1 >= 0x7FE) return 1.0 / std::sqrt(v);  // (nothing, less than nothing, and what has no end)
    const u32 line = k_estimates.roots[b >> 48 & 31], along = b >> 37 & 2047;
    return dbl((3068 - (b >> 52)) / 2 << 52 | (u64)(line - (line & 2047) * (along + 1)) << 26);
}
double recip(double v) {
    const u64 b = raw(v), sign = b & 1ull << 63;
    const u32 e = b >> 52 & 2047, line = k_estimates.ones[b >> 47 & 31], along = b >> 37 & 1023;
    if (e - 895 < 254) return dbl(sign | (u64)(2045 - e) << 52 | (u64)((line - (line & 1023) * (along + 1)) >> 1) << 29);
    return v != v ? v : !(b << 1) ? 1.0 / v : dbl(sign | (e < 895 ? 0x47EFFFFFE0000000ull : 0));  // (too small: the most a float has)
}

// The consoles' systems turn on the mode where arithmetic gives 0 for a result too small for a normal number (FPSCR's NI): a program that
// asks whether a length is 0 before it divides by it counts on that. It's always so here. What's only loaded, moved and stored stays as it
// is, whatever it was: a float that small is, as a double, one too small as well, its fraction at the same place, and arithmetic takes it for 0.
bool tiny(double d) { return !(raw(d) << 1 >> 53); }
double flat(double d) { return tiny(d) ? dbl(raw(d) & 1ull << 63) : d; }
double single(double d) { return std::fabs(d) < 0x1p-126 ? dbl(raw(d) & 1ull << 63) : (double)(float)d; }
double widen(u32 v) { return v & 0x7F800000 ? (double)std::bit_cast<float>(v) : dbl((u64)(v >> 31) << 63 | (u64)(v & 0x7FFFFF) << 29); }
u32 narrow(double d) { return tiny(d) ? (u32)(raw(d) >> 63) << 31 | (u32)(raw(d) >> 29 & 0x7FFFFF) : std::bit_cast<u32>((float)single(d)); }
void cr_float(Cpu &c, u32 f, double a, double b) {
    a = flat(a), b = flat(b);
    c.cr[f] = a < b ? 8 : a > b ? 4 : a == b ? 2 : 1;
}
u32 cr_bit(const Cpu &c, u32 b) { return c.cr[b >> 2] >> (3 - (b & 3)) & 1; }
void cr_bit_set(Cpu &c, u32 b, u32 v) {
    const u32 m = 8 >> (b & 3);
    c.cr[b >> 2] = v ? c.cr[b >> 2] | m : c.cr[b >> 2] & ~m;
}

s32 to_int(double d, u32 way) {  // (FPSCR's: the nearest, towards zero, up, down)
    if (d != d) return INT32_MIN;
    d = way == 0 ? std::nearbyint(d) : way == 1 ? std::trunc(d) : way == 2 ? std::ceil(d) : std::floor(d);
    return d >= 2147483647.0 ? INT32_MAX : d <= -2147483648.0 ? INT32_MIN : (s32)d;
}

// ---- quantized loads and stores: a GQR's half says the kind (0 float, 4 u8, 5 u16, 6 s8, 7 s16) and the power of two
double scale_of(u32 half) { return std::ldexp(1.0, -((s32)(half << 18) >> 26)); }  // (6 bits, signed)
u32 quant_size(u32 type) { return type == 4 || type == 6 ? 1 : type == 5 || type == 7 ? 2 : 4; }
double dequant(Cpu &c, u32 ea, u32 half) {
    const double s = scale_of(half);
    switch (half & 7) {
        case 4: return load<u8>(c, ea) * s;
        case 5: return load<u16>(c, ea) * s;
        case 6: return (s8)load<u8>(c, ea) * s;
        case 7: return (s16)load<u16>(c, ea) * s;
        default: return widen(load<u32>(c, ea));
    }
}
void quant(Cpu &c, u32 ea, double v, u32 half) {
    const u32 type = half & 7;
    if (type < 4) return store<u32>(c, ea, narrow(v));
    const float f = (float)single(single(v) / scale_of(half));
    const float lo = type == 6 ? -128.f : type == 7 ? -32768.f : 0.f, hi = type == 4 ? 255.f : type == 5 ? 65535.f : type == 6 ? 127.f : 32767.f;
    const s32 i = f != f ? 0 : (s32)(f < lo ? lo : f > hi ? hi : f);
    quant_size(type) == 1 ? store<u8>(c, ea, i) : store<u16>(c, ea, i);
}

u32 spr_get(Cpu &c, u32 n) {
    switch (n) {
        case SPR_XER: return xer_get(c);
        case SPR_LR: return c.lr;
        case SPR_CTR: return c.ctr;
        case SPR_DEC: return sys_decrementer(c);
        case SPR_SRR0: return c.srr0;
        case SPR_SRR1: return c.srr1;
        case SPR_TBL: return sys_timebase_low(c);
        case SPR_TBU: return sys_timebase_high(c);
    }
    if (n >= SPR_GQR0 && n < SPR_GQR0 + 8) return c.gqr[n - SPR_GQR0];
    return c.spr[n];
}
void spr_set(Cpu &c, u32 n, u32 v) {
    switch (n) {
        case SPR_XER: return xer_set(c, v);
        case SPR_LR: c.lr = v; return;
        case SPR_CTR: c.ctr = v; return;
        case SPR_DEC: return sys_set_decrementer(c, v);
        case SPR_SRR0: c.srr0 = v; return;
        case SPR_SRR1: c.srr1 = v; return;
        case SPR_TBL_W: return sys_set_timebase(c, v, false);
        case SPR_TBU_W: return sys_set_timebase(c, v, true);
        case SPR_PVR: return;
        case SPR_HID0:
            c.spr[n] = v & ~0xC00u;  // (the caches' invalidation is over at once)
            if (v & 0x800) sys_code_forgotten(c);
            return;
        case SPR_DMAL:
            c.spr[n] = v;
            if (v & 2) sys_locked_dma(c), c.spr[n] &= ~2u;
            return;
        case SPR_SDR1:
            c.spr[n] = v;
            if (v) sys_page_tables(c);
            return;
        case SPR_WPAR: c.spr[n] = v & ~31u; return sys_gather_reset(c);
    }
    if (n >= SPR_GQR0 && n < SPR_GQR0 + 8) {
        c.gqr[n - SPR_GQR0] = v;
        if constexpr (HARDWARE) if (n == SPR_GQR0) sys_quantized0(c);
    } else c.spr[n] = n == SPR_L2CR ? v & ~1u : v;  // (the L2's invalidation is over at once)
}

u32 class_of(double v) {  // (as FPSCR has it, from its bit 19 up: a number too small isn't left by arithmetic)
    if (v != v) return 0x11;
    if (v == 0) return raw(v) >> 63 ? 0x12 : 2;
    return (v < 0 ? 8 : 4) | (std::isinf(v) ? 1 : 0);
}

struct Op {
    Cpu &c;
    u32 i;
    u32 d() const { return i >> 21 & 31; }
    u32 a() const { return i >> 16 & 31; }
    u32 b() const { return i >> 11 & 31; }
    u32 cc() const { return i >> 6 & 31; }
    s32 simm() const { return (s16)i; }
    u32 uimm() const { return i & 0xFFFF; }
    bool rc() const { return i & 1; }
    u32 &D() { return c.gpr[d()]; }
    u32 &A() { return c.gpr[a()]; }
    u32 &B() { return c.gpr[b()]; }
    u32 A0() const { return a() ? c.gpr[a()] : 0; }
    void flags(u32 v) { if (rc()) cr_signed(c, 0, (s32)v, 0); }
};

void add(Op &o, u32 x, u32 y, u32 cin, bool ca) {  // D = x + y + cin, with the carry and the overflow asked for
    const u64 s = (u64)x + y + cin;
    const u32 r = (u32)s;
    if (ca) o.c.ca = s >> 32 & 1;
    if (o.i & 0x400) {
        o.c.ov = (~(x ^ y) & (x ^ r)) >> 31;
        o.c.so |= o.c.ov;
    }
    o.D() = r;
    o.flags(r);
}

void branch_to(Cpu &c, bool taken, u32 target, bool link) {
    if (link) c.lr = c.pc + 4;
    if (taken) c.pc = target & ~3u;
    else c.pc += 4;
}
bool branch_cond(Cpu &c, u32 bo, u32 bi, bool ctr) {
    if (!(bo & 4) && ctr) c.ctr--;
    const bool ctr_ok = !ctr || (bo & 4) || ((c.ctr != 0) != ((bo & 2) != 0));
    const bool cond_ok = (bo & 16) || cr_bit(c, bi) == (bo >> 3 & 1);
    return ctr_ok && cond_ok;
}

bool op19(Cpu &c, Op &o) {
    switch (o.i >> 1 & 0x3FF) {
        case 16: return branch_to(c, branch_cond(c, o.d(), o.a(), true), c.lr, false), true;
        case 528: return branch_to(c, branch_cond(c, o.d(), o.a(), false), c.ctr, o.i & 1), true;
        case 50:  // rfi
            c.msr = (c.msr & ~MSR_KEPT) | (c.srr1 & MSR_KEPT);
            c.msr &= ~0x40000u;
            c.pc = c.srr0 & ~3u;
            return sys_check_interrupts(c), true;
        case 150: break;  // isync
        case 0: c.cr[o.d() >> 2] = c.cr[o.a() >> 2]; break;
        default: {
            const u32 x = cr_bit(c, o.a()), y = cr_bit(c, o.b());
            u32 r;
            switch (o.i >> 1 & 0x3FF) {
                case 257: r = x & y; break;
                case 129: r = x & !y; break;
                case 289: r = x == y; break;
                case 225: r = !(x & y); break;
                case 33: r = !(x | y); break;
                case 449: r = x | y; break;
                case 417: r = x | !y; break;
                case 193: r = x ^ y; break;
                default: return false;
            }
            cr_bit_set(c, o.d(), r);
        }
    }
    c.pc += 4;
    return true;
}

bool op31(Cpu &c, Op &o) {
    const u32 x = o.i >> 1 & 0x3FF;
    switch (x & 0x1FF) {  // those with an overflow bit
        case 266: add(o, o.A(), o.B(), 0, false); return true;
        case 10: add(o, o.A(), o.B(), 0, true); return true;
        case 138: add(o, o.A(), o.B(), c.ca, true); return true;
        case 234: add(o, o.A(), ~0u, c.ca, true); return true;
        case 202: add(o, o.A(), 0, c.ca, true); return true;
        case 40: add(o, ~o.A(), o.B(), 1, false); return true;
        case 8: add(o, ~o.A(), o.B(), 1, true); return true;
        case 136: add(o, ~o.A(), o.B(), c.ca, true); return true;
        case 232: add(o, ~o.A(), ~0u, c.ca, true); return true;
        case 200: add(o, ~o.A(), 0, c.ca, true); return true;
        case 104: add(o, ~o.A(), 0, 1, false); return true;
        case 235: {
            const s64 p = (s64)(s32)o.A() * (s32)o.B();
            if (o.i & 0x400) c.ov = p != (s32)p, c.so |= c.ov;
            o.D() = (u32)p, o.flags(o.D());
            return true;
        }
        case 491: {
            const s32 n = o.A(), m = o.B();
            const bool bad = !m || (n == INT32_MIN && m == -1);
            if (o.i & 0x400) c.ov = bad, c.so |= bad;
            o.D() = bad ? (n < 0 ? ~0u : 0) : (u32)(n / m), o.flags(o.D());
            return true;
        }
        case 459: {
            const u32 n = o.A(), m = o.B();
            if (o.i & 0x400) c.ov = !m, c.so |= c.ov;
            o.D() = m ? n / m : 0, o.flags(o.D());
            return true;
        }
    }
    const u32 ea = o.A0() + o.B();
    auto logic = [&](u32 v) { o.A() = v, o.flags(v); return true; };
    auto update = [&] { o.A() = ea; return true; };
    switch (x) {
        case 75: o.D() = (u64)((s64)(s32)o.A() * (s32)o.B()) >> 32, o.flags(o.D()); return true;
        case 11: o.D() = ((u64)o.A() * o.B()) >> 32, o.flags(o.D()); return true;
        case 0: cr_signed(c, o.d() >> 2, o.A(), o.B()); return true;
        case 32: cr_unsigned(c, o.d() >> 2, o.A(), o.B()); return true;
        case 28: return logic(o.D() & o.B());
        case 60: return logic(o.D() & ~o.B());
        case 444: return logic(o.D() | o.B());
        case 412: return logic(o.D() | ~o.B());
        case 316: return logic(o.D() ^ o.B());
        case 284: return logic(~(o.D() ^ o.B()));
        case 476: return logic(~(o.D() & o.B()));
        case 124: return logic(~(o.D() | o.B()));
        case 954: return logic((s32)(s8)o.D());
        case 922: return logic((s32)(s16)o.D());
        case 26: return logic(o.D() ? __builtin_clz(o.D()) : 32);
        case 24: { const u32 n = o.B() & 63; return logic(n > 31 ? 0 : o.D() << n); }
        case 536: { const u32 n = o.B() & 63; return logic(n > 31 ? 0 : o.D() >> n); }
        case 792: {
            const u32 n = o.B() & 63, s = o.D();
            c.ca = (s >> 31) && (n > 31 || (s & ((1u << n) - 1)));
            return logic((s32)s >> (n > 31 ? 31 : n));
        }
        case 824: {
            const u32 n = o.b(), s = o.D();
            c.ca = (s >> 31) && (s & ((1u << n) - 1));
            return logic((s32)s >> n);
        }
        // memory
        case 23: o.D() = load<u32>(c, ea); return true;
        case 55: o.D() = load<u32>(c, ea); return update();
        case 87: o.D() = load<u8>(c, ea); return true;
        case 119: o.D() = load<u8>(c, ea); return update();
        case 279: o.D() = load<u16>(c, ea); return true;
        case 311: o.D() = load<u16>(c, ea); return update();
        case 343: o.D() = (s32)(s16)load<u16>(c, ea); return true;
        case 375: o.D() = (s32)(s16)load<u16>(c, ea); return update();
        case 151: store<u32>(c, ea, o.D()); return true;
        case 183: store<u32>(c, ea, o.D()); return update();
        case 215: store<u8>(c, ea, o.D()); return true;
        case 247: store<u8>(c, ea, o.D()); return update();
        case 407: store<u16>(c, ea, o.D()); return true;
        case 439: store<u16>(c, ea, o.D()); return update();
        case 534: o.D() = __builtin_bswap32(load<u32>(c, ea)); return true;
        case 790: o.D() = __builtin_bswap16(load<u16>(c, ea)); return true;
        case 662: store<u32>(c, ea, __builtin_bswap32(o.D())); return true;
        case 918: store<u16>(c, ea, __builtin_bswap16((u16)o.D())); return true;
        case 535: case 567: c.fpr[o.d()][0] = c.fpr[o.d()][1] = widen(load<u32>(c, ea)); return x == 567 ? update() : true;
        case 599: case 631: c.fpr[o.d()][0] = dbl(load<u64>(c, ea)); return x == 631 ? update() : true;
        case 663: case 695: store<u32>(c, ea, narrow(c.fpr[o.d()][0])); return x == 695 ? update() : true;
        case 727: case 759: store<u64>(c, ea, raw(c.fpr[o.d()][0])); return x == 759 ? update() : true;
        case 983: store<u32>(c, ea, (u32)raw(c.fpr[o.d()][0])); return true;
        case 20:
            if constexpr (!HARDWARE) o.D() = __builtin_bswap32(c.reserved_word = __atomic_load_n((u32 *)(c.mem + ea), __ATOMIC_ACQUIRE)), c.reserved = true;
            else o.D() = load<u32>(c, ea), c.reserved = true;
            return true;
        case 150:
            if constexpr (!HARDWARE) {
                c.cr[0] = (c.reserved && __atomic_compare_exchange_n((u32 *)(c.mem + ea), &c.reserved_word, __builtin_bswap32(o.D()), false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED) ? 2 : 0) | c.so;
                return c.reserved = false, true;
            }
            if (c.reserved) store<u32>(c, ea, o.D());
            c.cr[0] = (c.reserved ? 2 : 0) | c.so;
            c.reserved = false;
            return true;
        case 597: case 533: case 725: case 661: {  // lswi lswx stswi stswx
            const bool imm = x & 64, st = x & 128;
            u32 at = imm ? o.A0() : ea, r = o.d(), n = imm ? (o.b() ? o.b() : 32) : c.xer_count, sh = 24;
            for (; n; n--, at++) {
                if (st) store<u8>(c, at, c.gpr[r] >> sh);
                else {
                    if (sh == 24) c.gpr[r] = 0;
                    c.gpr[r] |= (u32)load<u8>(c, at) << sh;
                }
                sh = (sh - 8) & 31;
                if (sh == 24) r = (r + 1) & 31;
            }
            return true;
        }
        case 1014:  // dcbz
            memset(c.window && ea >> 25 == WINDOW >> 25 ? c.window + (ea & 0x1FFFFE0) : c.mem + (ea & PHYS & ~31u), 0, 32);
            return true;
        case 86: case 54: case 278: case 246: case 470: case 598: case 854: case 566: return true;  // the data cache, order: nothing to do
        case 982: sys_code_changed(c, ea); return true;
        // system
        case 19: o.D() = cr_pack(c); return true;
        case 144: {
            const u32 m = o.i >> 12 & 0xFF, v = o.D();
            for (int k = 0; k < 8; k++)
                if (m >> (7 - k) & 1) c.cr[k] = v >> (28 - 4 * k) & 15;
            return true;
        }
        case 512: c.cr[o.d() >> 2] = xer_get(c) >> 28, xer_set(c, xer_get(c) & 0x0FFFFFFF); return true;
        case 339: o.D() = spr_get(c, o.a() | o.b() << 5); return true;
        case 371: o.D() = (o.a() | o.b() << 5) == SPR_TBU ? sys_timebase_high(c) : sys_timebase_low(c); return true;
        case 467: spr_set(c, o.a() | o.b() << 5, o.D()); return true;
        case 83: o.D() = c.msr; return true;
        case 146: c.msr = o.D(); sys_check_interrupts(c); return true;
        case 595: o.D() = c.sr[o.a() & 15]; return true;
        case 659: o.D() = c.sr[o.B() >> 28]; return true;
        case 210: c.sr[o.a() & 15] = o.D(); return true;
        case 242: c.sr[o.B() >> 28] = o.D(); return true;
        case 306: case 370: return true;  // tlbie, tlbsync
        case 4: return true;  // tw: a trap nobody's program relies on here
        case 310: o.D() = load<u32>(c, ea); return true;   // eciwx, ecowx: never seen, as plain ones
        case 438: store<u32>(c, ea, o.D()); return true;
    }
    return false;
}

double negated(double v) { return dbl(raw(v) ^ 1ull << 63); }  // (the compiler would turn a plain - and the fma into one whose zeros differ)

void set_both(Cpu &c, u32 r, double v) { c.fpr[r][0] = c.fpr[r][1] = v; }

// a c + b as the consoles do it, rounded once to a float: a float's own when all three are floats, else the double rounded again
double fused(double a, double c, double b) {
    const double d = std::fma(a, c, b);
    if (std::fabs(d) >= 0x1p-126 && single(a) == a && single(b) == b && single(c) == c) return std::fma((float)a, (float)c, (float)b);
    return single(d);
}

bool op59(Cpu &c, Op &o) {
    const double A = flat(c.fpr[o.a()][0]), B = flat(c.fpr[o.b()][0]), C = flat(c.fpr[o.cc()][0]);
    double r;
    switch (o.i >> 1 & 31) {
        case 18: r = A / B; break;
        case 20: r = A - B; break;
        case 21: r = A + B; break;
        case 24: r = recip(B); break;
        case 25: r = A * C; break;
        case 28: r = fused(A, C, -B); break;
        case 29: r = fused(A, C, B); break;
        case 30: r = negated(fused(A, C, -B)); break;
        case 31: r = negated(fused(A, C, B)); break;
        default: return false;
    }
    set_both(c, o.d(), single(r));
    if (o.rc()) c.cr[1] = c.fpscr >> 28;
    return true;
}

bool op63(Cpu &c, Op &o) {
    const double as_is = c.fpr[o.b()][0], chosen = c.fpr[o.cc()][0], A = flat(c.fpr[o.a()][0]), B = flat(as_is), C = flat(chosen);
    double &D = c.fpr[o.d()][0];
    switch (o.i >> 1 & 31) {
        case 18: D = flat(A / B); goto done;
        case 20: D = flat(A - B); goto done;
        case 21: D = flat(A + B); goto done;
        case 23: D = A >= -0.0 ? chosen : as_is; goto done;
        case 25: D = flat(A * C); goto done;
        case 26: D = rsqrte(B); goto done;
        case 28: D = flat(std::fma(A, C, -B)); goto done;
        case 29: D = flat(std::fma(A, C, B)); goto done;
        case 30: D = negated(flat(std::fma(A, C, -B))); goto done;
        case 31: D = negated(flat(std::fma(A, C, B))); goto done;
    }
    switch (o.i >> 1 & 0x3FF) {
        case 0: case 32: cr_float(c, o.d() >> 2, A, B); return true;
        case 12: set_both(c, o.d(), single(B)); break;
        case 14: D = dbl(0xFFF8000000000000ull | (u32)to_int(B, c.fpscr & 3)); break;
        case 15: D = dbl(0xFFF8000000000000ull | (u32)to_int(B, 1)); break;
        case 40: D = dbl(raw(as_is) ^ 1ull << 63); break;
        case 72: D = as_is; break;
        case 136: D = dbl(raw(as_is) | 1ull << 63); break;
        case 264: D = dbl(raw(as_is) & ~(1ull << 63)); break;
        case 583: D = dbl(0xFFF8000000000000ull | c.fpscr); break;
        case 711: {
            u32 m = 0;
            for (int k = 0; k < 8; k++)
                if (o.i >> (17 + k) & 1) m |= 15u << (4 * k);
            c.fpscr = (c.fpscr & ~m) | ((u32)raw(as_is) & m);
            break;
        }
        case 38: c.fpscr |= 0x80000000u >> o.d(); break;
        case 70: c.fpscr &= ~(0x80000000u >> o.d()); break;
        case 134: {
            const u32 sh = 28 - 4 * (o.d() >> 2);
            c.fpscr = (c.fpscr & ~(15u << sh)) | (o.i >> 12 & 15) << sh;
            break;
        }
        case 64: {
            const u32 sh = 28 - 4 * (o.a() >> 2), f = sh == 12 || sh == 16 ? classed_by(c.mem, c.pc) : ~0u;
            c.cr[o.d() >> 2] = (f != ~0u ? class_of(flat(c.fpr[f][0])) << 12 : c.fpscr) >> sh & 15;
            return true;
        }
        default: return false;
    }
done:
    if (o.rc()) c.cr[1] = c.fpscr >> 28;
    return true;
}

bool op4(Cpu &c, Op &o) {
    double *A = c.fpr[o.a()], *B = c.fpr[o.b()], *C = c.fpr[o.cc()], *D = c.fpr[o.d()];
    double x, y;
    const u32 x5 = o.i >> 1 & 31;
    double fa[2], fb[2], fc[2];
    if (x5 >= 10 && x5 != 16 && x5 != 23 && x5 != 26) {  // (arithmetic takes its operands as floats)
        for (u32 k = 0; k < 2; k++) fa[k] = single(A[k]), fb[k] = single(B[k]), fc[k] = x5 < 12 ? widen(narrow(C[k])) : single(C[k]);
        A = fa, B = fb, C = fc;
    }
    switch (x5) {
        case 10: x = single(A[0] + B[1]), y = C[1]; goto put;
        case 11: x = C[0], y = single(A[0] + B[1]); goto put;
        case 12: x = single(A[0] * C[0]), y = single(A[1] * C[0]); goto put;
        case 13: x = single(A[0] * C[1]), y = single(A[1] * C[1]); goto put;
        case 14: x = fused(A[0], C[0], B[0]), y = fused(A[1], C[0], B[1]); goto put;
        case 15: x = fused(A[0], C[1], B[0]), y = fused(A[1], C[1], B[1]); goto put;
        case 18: x = single(A[0] / B[0]), y = single(A[1] / B[1]); goto put;
        case 20: x = single(A[0] - B[0]), y = single(A[1] - B[1]); goto put;
        case 21: x = single(A[0] + B[0]), y = single(A[1] + B[1]); goto put;
        case 23: x = flat(A[0]) >= -0.0 ? C[0] : B[0], y = flat(A[1]) >= -0.0 ? C[1] : B[1]; goto put;
        case 24: x = recip(B[0]), y = recip(B[1]); goto put;
        case 25: x = single(A[0] * C[0]), y = single(A[1] * C[1]); goto put;
        case 26: x = single(rsqrte(flat(B[0]))), y = single(rsqrte(flat(B[1]))); goto put;
        case 28: x = fused(A[0], C[0], -B[0]), y = fused(A[1], C[1], -B[1]); goto put;
        case 29: x = fused(A[0], C[0], B[0]), y = fused(A[1], C[1], B[1]); goto put;
        case 30: x = negated(fused(A[0], C[0], -B[0])), y = negated(fused(A[1], C[1], -B[1])); goto put;
        case 31: x = negated(fused(A[0], C[0], B[0])), y = negated(fused(A[1], C[1], B[1])); goto put;
        case 6: case 7: {  // psq_lx, psq_stx and their updating forms
            const u32 ea = (o.a() ? c.gpr[o.a()] : 0) + c.gpr[o.b()], q = c.gqr[o.i >> 7 & 7];
            const bool w = o.i >> 10 & 1;
            if (o.i & 2) {
                quant(c, ea, D[0], q);
                if (!w) quant(c, ea + quant_size(q & 7), D[1], q);
            } else {
                x = dequant(c, ea, q >> 16), y = w ? 1.0 : dequant(c, ea + quant_size(q >> 16 & 7), q >> 16);
                D[0] = x, D[1] = y;
            }
            if (o.i & 0x40) c.gpr[o.a()] = ea;
            return true;
        }
    }
    switch (o.i >> 1 & 0x3FF) {
        case 0: case 32: cr_float(c, o.d() >> 2, A[0], B[0]); return true;
        case 64: case 96: cr_float(c, o.d() >> 2, A[1], B[1]); return true;
        case 40: x = dbl(raw(B[0]) ^ 1ull << 63), y = dbl(raw(B[1]) ^ 1ull << 63); goto put;
        case 72: x = B[0], y = B[1]; goto put;
        case 136: x = dbl(raw(B[0]) | 1ull << 63), y = dbl(raw(B[1]) | 1ull << 63); goto put;
        case 264: x = dbl(raw(B[0]) & ~(1ull << 63)), y = dbl(raw(B[1]) & ~(1ull << 63)); goto put;
        case 528: x = A[0], y = B[0]; goto put;
        case 560: x = A[0], y = B[1]; goto put;
        case 592: x = A[1], y = B[0]; goto put;
        case 624: x = A[1], y = B[1]; goto put;
        case 1014: memset(c.mem + ((o.A0() + o.B()) & PHYS & ~31u), 0, 32); return true;  // dcbz_l
    }
    return false;
put:
    D[0] = x, D[1] = y;
    if (o.rc()) c.cr[1] = c.fpscr >> 28;
    return true;
}
}  // namespace

void ppc_step(Cpu &c, u32 inst) {
    Op o{c, inst};
    const u32 op = inst >> 26;
    bool ok = true;
    const u32 ea = o.A0() + o.simm();
    switch (op) {
        case 16: {
            const u32 to = (inst & 2 ? 0 : c.pc) + (s32)(s16)(inst & 0xFFFC);
            return branch_to(c, branch_cond(c, o.d(), o.a(), true), to, inst & 1);
        }
        case 18: return branch_to(c, true, (inst & 2 ? 0 : c.pc) + ((s32)(inst << 6) >> 6 & ~3), inst & 1);
        case 17: return sys_syscall(c);
#ifdef CAFE
        case 1: return sys_hle(c, inst & 0x3FFFFFF);
#endif
        case 19:
            if ((inst >> 1 & 0x3FF) == 16 && (inst & 1)) {  // bclrl: to the old LR
                const u32 to = c.lr;
                return branch_to(c, branch_cond(c, o.d(), o.a(), true), to, true);
            }
            if (op19(c, o)) return;
            ok = false;
            break;
        case 4: ok = op4(c, o); break;
        case 31: ok = op31(c, o); break;
        case 59: ok = op59(c, o); break;
        case 63: ok = op63(c, o); break;
        case 3: break;  // twi
        case 7: o.D() = o.A() * (u32)o.simm(); break;
        case 8: { const u32 n = ~o.A(), s = o.simm(); c.ca = ((u64)n + s + 1) >> 32 & 1; o.D() = n + s + 1; break; }
        case 10: cr_unsigned(c, o.d() >> 2, o.A(), o.uimm()); break;
        case 11: cr_signed(c, o.d() >> 2, o.A(), o.simm()); break;
        case 12: case 13: {
            const u64 s = (u64)o.A() + (u32)o.simm();
            c.ca = s >> 32 & 1, o.D() = (u32)s;
            if (op == 13) cr_signed(c, 0, (s32)s, 0);
            break;
        }
        case 14: o.D() = ea; break;
        case 15: o.D() = o.A0() + (o.uimm() << 16); break;
        case 20: { const u32 m = mask(bits(inst, 21, 5), bits(inst, 26, 5)); o.A() = (rotl(o.D(), o.b()) & m) | (o.A() & ~m), o.flags(o.A()); break; }
        case 21: o.A() = rotl(o.D(), o.b()) & mask(bits(inst, 21, 5), bits(inst, 26, 5)), o.flags(o.A()); break;
        case 23: o.A() = rotl(o.D(), o.B() & 31) & mask(bits(inst, 21, 5), bits(inst, 26, 5)), o.flags(o.A()); break;
        case 24: o.A() = o.D() | o.uimm(); break;
        case 25: o.A() = o.D() | o.uimm() << 16; break;
        case 26: o.A() = o.D() ^ o.uimm(); break;
        case 27: o.A() = o.D() ^ o.uimm() << 16; break;
        case 28: o.A() = o.D() & o.uimm(), cr_signed(c, 0, o.A(), 0); break;
        case 29: o.A() = o.D() & o.uimm() << 16, cr_signed(c, 0, o.A(), 0); break;
        case 32: o.D() = load<u32>(c, ea); break;
        case 33: o.D() = load<u32>(c, ea), o.A() = ea; break;
        case 34: o.D() = load<u8>(c, ea); break;
        case 35: o.D() = load<u8>(c, ea), o.A() = ea; break;
        case 36: store<u32>(c, ea, o.D()); break;
        case 37: store<u32>(c, ea, o.D()), o.A() = ea; break;
        case 38: store<u8>(c, ea, o.D()); break;
        case 39: store<u8>(c, ea, o.D()), o.A() = ea; break;
        case 40: o.D() = load<u16>(c, ea); break;
        case 41: o.D() = load<u16>(c, ea), o.A() = ea; break;
        case 42: o.D() = (s32)(s16)load<u16>(c, ea); break;
        case 43: o.D() = (s32)(s16)load<u16>(c, ea), o.A() = ea; break;
        case 44: store<u16>(c, ea, o.D()); break;
        case 45: store<u16>(c, ea, o.D()), o.A() = ea; break;
        case 46: for (u32 r = o.d(), at = ea; r < 32; r++, at += 4) c.gpr[r] = load<u32>(c, at); break;
        case 47: for (u32 r = o.d(), at = ea; r < 32; r++, at += 4) store<u32>(c, at, c.gpr[r]); break;
        case 48: case 49: set_both(c, o.d(), widen(load<u32>(c, ea))); if (op == 49) o.A() = ea; break;
        case 5: set_both(c, o.d(), single(widen(load<u32>(c, ea)) * sys_shape(c, ea))); break;  // (System::widen_program's)
        case 50: case 51: c.fpr[o.d()][0] = dbl(load<u64>(c, ea)); if (op == 51) o.A() = ea; break;
        case 52: case 53: store<u32>(c, ea, narrow(c.fpr[o.d()][0])); if (op == 53) o.A() = ea; break;
        case 54: case 55: store<u64>(c, ea, raw(c.fpr[o.d()][0])); if (op == 55) o.A() = ea; break;
        case 56: case 57: case 60: case 61: {  // psq_l psq_lu psq_st psq_stu
            const u32 at = o.A0() + ((s32)(inst << 20) >> 20), q = c.gqr[inst >> 12 & 7];
            const bool w = inst >> 15 & 1;
            double *D = c.fpr[o.d()];
            if (op >= 60) {
                quant(c, at, D[0], q);
                if (!w) quant(c, at + quant_size(q & 7), D[1], q);
            } else {
                const double x = dequant(c, at, q >> 16), y = w ? 1.0 : dequant(c, at + quant_size(q >> 16 & 7), q >> 16);
                D[0] = x, D[1] = y;
            }
            if (op & 1) o.A() = at;
            break;
        }
        default: ok = false;
    }
    if (!ok) return sys_illegal(c, inst);
    c.pc += 4;
}

u32 classed_by(const u8 *mem, u32 pc) {
    u32 written = 0;
    for (u32 k = 1; k <= 8; k++) {
        const u32 w = be32(mem + code_place(pc - 4 * k)), op = w >> 26, x = w >> 1 & 0x3FF, x5 = x & 31, d = w >> 21 & 31;
        if ((op == 16 && w & 1) || (op >= 17 && op <= 19)) break;  // (it's gone on after one that depends on something)
        const bool sum = x5 >= 18 && x5 != 23;
        if (op == 59 || (op == 63 && (sum || x == 12)) || (op == 4 && (sum || (x5 >= 10 && x5 < 16)))) return written >> d & 1 ? ~0u : d;
        if ((op == 63 && !(x & ~32)) || (op == 4 && !(x & ~96))) break;  // (a comparison)
        if ((op >= 48 && op <= 51) || op == 56 || op == 57 || op == 63 || op == 4 || (op == 31 && (x == 535 || x == 567 || x == 599 || x == 631))) written |= 1u << d;
    }
    return ~0u;
}
u32 ppc_mapped(const Cpu &c, u32 ea) {
    const u32 where = c.spr[SPR_SDR1], s = c.sr[ea >> 28];
    if (!where || s >> 31) return ea;
    const u32 id = s & 0xFFFFFF, index = ea >> 12 & 0xFFFF, hash = (id & 0x7FFFF) ^ index;
    for (u32 second = 0; second < 2; second++) {
        const u32 h = second ? ~hash : hash, group = (where & 0xFE000000) | ((where >> 16 & 0x1FF) | (h >> 10 & where & 0x1FF)) << 16 | (h & 0x3FF) << 6;
        if (!is_memory(group & PHYS)) return ea;
        for (u32 j = 0; j < 8; j++) {
            const u8 *e = c.mem + (group & PHYS) + 8 * j;
            if (be32(e) == (1u << 31 | id << 7 | second << 6 | index >> 10)) return (be32(e + 4) & ~4095u) | (ea & 4095);
        }
    }
    return ea;
}

static u8 *plain(const Cpu &c, u32 ea, u32 size) {  // where some memory is, all of it in one piece; 0: it isn't so, or isn't memory
    const u32 last = ea + size - 1, from = ea & PHYS;
    if (HARDWARE && c.window && (ea ^ WINDOW) >> 25 == 0) return (ea ^ last) >> 25 ? nullptr : c.window + (ea & 0x1FFFFFF);
    if (!HARDWARE) return (ea ^ last) >> 30 ? nullptr : c.mem + from;
    return (ea ^ last) >> 25 || (from >> 25 && from >> 26 != 0x10000000 >> 26) ? nullptr : c.mem + from;
}
template <class T> static void copy_by(Cpu &c, u32 &from, u32 &to, u32 &count, u32 by, u32 each) {
    for (; count > 1 && c.cycles > 0; count--, c.cycles -= each) from += by, to += by, store<T>(c, to, load<T>(c, from));
}
static void copy(Cpu &c, u32 inst) {
    const u32 lg = inst >> 1 & 3, by = inst & 1 ? -(1u << lg) : 1u << lg, each = inst & 8 ? 3 : 4;
    u32 &from = c.gpr[inst >> 16 & 31], &to = c.gpr[inst >> 11 & 31], &count = inst & 8 ? c.ctr : c.gpr[inst >> 21 & 31];
    const u32 times = std::min(count - 1, (u32)std::max<s32>(c.cycles, 0) / each), size = times << lg;
    if (!count || !times) return;
    const u32 up = inst & 1 ? 0 - size : by;  // (the lowest one's place)
    const u8 *const s = plain(c, from + up, size);
    u8 *const d = plain(c, to + up, size);
    // (what it has just written may be what it reads next: a piece repeated)
    if (s && d && (size_t)(inst & 1 ? s - d : d - s) - 1 >= size - 1) return memmove(d, s, size), from += by * times, to += by * times, count -= times, c.cycles -= times * each, void();
    lg == 0 ? copy_by<u8>(c, from, to, count, by, each) : lg == 1 ? copy_by<u16>(c, from, to, count, by, each) : copy_by<u32>(c, from, to, count, by, each);
}
void ppc_rare(Cpu *c, u32 inst, u32 pc) {
    if (inst >> 26 == OP_COPY && (inst & 0x7F0) == COPY_MARK) return copy(*c, inst);
    c->pc = pc;
    ppc_step(*c, inst);
}
