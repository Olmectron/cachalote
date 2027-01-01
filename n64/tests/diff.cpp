// diff.cpp [ROUNDS] [FIRST SEED]: programs made by chance, run by the translator and instruction by instruction: everything has to be the same after
#include <cmath>
#include <cstdarg>
#include <cstdlib>

#include "../gfx.h"
#include "../machine.h"
#include "../rsp.h"
#include "../translate.h"

void log_line(const char *f, ...) { va_list a; va_start(a, f), vprintf(f, a), va_end(a); }
using namespace n64;
namespace n64 {
Gfx::Gfx(Machine &m_) : m(m_) {}
Gfx::~Gfx() {}
bool Gfx::is_list(const u8 *) { return true; }
u32 Gfx::run_task(const u8 *) { return 0; }
void Gfx::raw_list(const u8 *, u32) {}
Gfx::Shown Gfx::shown(const Frame &) { return {}; }
struct Gfx::Lists {};
void Gfx::memory_changed(u32, u32) {}
}
static u64 g_seed;
static u32 rnd() { return g_seed = g_seed * 6364136223846793005ull + 1442695040888963407ull, (u32)(g_seed >> 33); }
static u32 below(u32 n) { return rnd() % n; }

static constexpr u32 DATA = 0x80300000, BYTES = 0x4000;
static constexpr u8 k_point[4] = {29, 4, 12, 18};  // they point to what's read and written
static std::vector<u32> g_code;
static bool g_fr;
static bool points(u32 r) { for (const u8 p : k_point) if (p == r) return true; return false; }
static u32 dst() { u32 r; do r = below(32); while (points(r) || r == 27); return r; }  // (27 counts a loop's times)
static u32 src() { return below(4) ? 1 + below(31) : below(32); }
static u32 fp() { return g_fr ? below(32) : below(16) * 2; }
static u32 r3(u32 op, u32 s, u32 t, u32 d, u32 sa = 0) { return s << 21 | t << 16 | d << 11 | sa << 6 | op; }
static u32 i2(u32 op, u32 s, u32 t, u32 im) { return op << 26 | s << 21 | t << 16 | (im & 0xFFFF); }
static u32 one(bool slot) {
    static constexpr u8 alu[] = {33, 33, 33, 35, 35, 36, 37, 37, 38, 39, 42, 43, 45, 47, 32, 34, 44, 46, 20, 22, 23, 4, 6, 7}, sh[] = {0, 0, 2, 3, 56, 58, 59, 60, 62, 63}, im[] = {9, 9, 9, 9, 10, 11, 12, 12, 13, 14, 15, 15, 25, 8, 24};
    static constexpr u8 mem[] = {32, 33, 35, 35, 35, 36, 37, 39, 40, 41, 43, 43, 55, 63, 34, 38, 42, 46, 26, 27, 44, 45, 49, 49, 57, 53, 61}, size[] = {1, 2, 4, 4, 4, 1, 2, 4, 1, 2, 4, 4, 8, 8, 1, 1, 1, 1, 1, 1, 1, 1, 4, 4, 4, 8, 8};
    switch (below(12)) {
        case 0: case 1: case 2: {
            const u32 o = alu[below(sizeof alu)];
            return r3(o, src(), src(), dst());
        }
        case 3: { const u32 o = sh[below(sizeof sh)]; return r3(o, 0, src(), dst(), below(32)); }
        case 4: case 5: { const u32 o = im[below(sizeof im)]; return i2(o, o == 15 ? 0 : src(), dst(), below(3) ? rnd() : below(2) ? 1u << below(16) : (1u << below(16)) - 1); }
        case 6: {
            static constexpr u8 o[] = {24, 25, 26, 27, 28, 29, 30, 31};
            return below(2) ? r3(o[below(8)], src(), src(), 0) : below(4) ? r3(below(2) ? 16 : 18, 0, 0, dst()) : r3(below(2) ? 17 : 19, src(), 0, 0);
        }
        case 7: case 8: case 9: {
            const u32 k = below(sizeof mem), o = mem[k], t = o == 49 || o == 57 ? below(32) : o == 53 || o == 61 ? fp() : o >= 40 && o != 55 ? src() : dst();
            return i2(o, k_point[below(4)], t, (below(0x4000) - 0x2000) & ~(u32)(size[k] - 1));
        }
        default: {
            if (slot && below(2)) return 0;
            static constexpr u8 ops[] = {0, 1, 2, 3, 4, 5, 6, 7, 12, 13, 14, 15, 36, 0, 1, 2};
            const u32 f = below(10), D = below(2);
            if (f < 5) return 17u << 26 | (16 + D) << 21 | fp() << 16 | fp() << 11 | fp() << 6 | ops[below(16)];
            if (f == 5) return 17u << 26 | (16 + D) << 21 | 0 << 16 | fp() << 11 | fp() << 6 | (D ? 32 : 33);
            if (f == 6) return 17u << 26 | (20 + below(2)) << 21 | 0 << 16 | fp() << 11 | fp() << 6 | (32 + below(2));
            if (f == 7) return 17u << 26 | (16 + D) << 21 | fp() << 16 | fp() << 11 | 0 << 6 | (48 + below(16));
            if (f == 8) return 17u << 26 | (below(2) ? 4 : 0) << 21 | dst() << 16 | below(32) << 11;
            return 17u << 26 | (below(2) ? 1 : 2) << 21 | dst() << 16 | (below(2) ? 31 : fp()) << 11;
        }
    }
}
static u32 branch(s32 to) {  // (that many words past its delay slot)
    switch (below(6)) {
        case 0: return i2(4 | (below(3) ? 0 : 16), src(), src(), to);
        case 1: case 2: return i2(5 | (below(3) ? 0 : 16), src(), below(2) ? 0 : src(), to);
        case 3: return i2(6 + below(2) + (below(3) ? 0 : 16), src(), 0, to);
        case 4: return i2(1, src(), below(2) + (below(3) ? 0 : 2) + (below(4) ? 0 : 16), to);
        default: return i2(17, 8, below(4), to);
    }
}
static void program() {
    g_code.clear();
    for (const u32 parts = 1 + below(4), from = 0; g_code.size() < parts * 12 + from;) {
        const u32 k = below(8);
        if (k == 0) {  // rounding
            const u32 r = dst();
            if (!r) continue;
            g_code.push_back(i2(9, 0, r, below(4))), g_code.push_back(17u << 26 | 6 << 21 | r << 16 | 31 << 11), g_code.push_back(17u << 26 | (16 + below(2)) << 21 | fp() << 11 | fp() << 6 | 36);
            if (below(2)) g_code.push_back(one(false));
            g_code.push_back(17u << 26 | 6 << 21 | 0 << 16 | 31 << 11);
        } else if (k == 1) {  // an address that's known
            const u32 r = dst(), p = DATA + 0x2000 + below(0x400) * 4;
            if (!r) continue;
            g_code.push_back(i2(15, 0, r, (p + 0x8000) >> 16)), g_code.push_back(i2(below(2) ? 35 : 43, r, below(2) ? r : 1 + below(25), p));
            if (points(g_code.back() >> 16 & 31) || (g_code.back() >> 16 & 31) == 27) g_code.pop_back();
        } else if (k == 2) {
            const u32 far = below(6);
            g_code.push_back(branch(far + 1)), g_code.push_back(one(true));
            for (u32 q = 0; q < far; q++) g_code.push_back(one(false));
        } else if (k == 3) {  // a few times round
            const u32 inside = 1 + below(5);
            g_code.push_back(i2(9, 0, 27, 1 + below(6)));
            for (u32 q = 0; q < inside; q++) g_code.push_back(one(false));
            g_code.push_back(i2(9, 27, 27, ~0u)), g_code.push_back(i2(5, 27, 0, -(s32)(inside + 2))), g_code.push_back(one(true));
        } else if (k == 4) {  // a pointer that moves
            g_code.push_back(i2(9, k_point[below(4)], 0, 0)), g_code.back() |= (g_code.back() >> 21 & 31) << 16 | (below(2) ? 8 : 0xFFF8);
        } else for (u32 q = 0; q < 4; q++) g_code.push_back(one(false));
    }
    g_code.push_back(0), g_code.push_back(0x1000FFFF), g_code.push_back(0);
}
static float number() {
    static constexpr float k[] = {0, 1, -1, 0.5f, 1.5f, 2.5f, -2.5f, 3.75f, 100, -1000.25f, 1e9f, 3e9f, -3e9f, 1e-3f, 65536, 1e20f};
    return below(2) ? k[below(16)] : (float)(s32)rnd() / (float)(1 << below(30));
}
static void state(Machine &m) {
    Cpu &c = m.cpu;
    static const u32 flags[] = {0, 1, 0xFFFFFFFF, 0x80000000, 0x7FFFFFFF};
    for (u32 r = 1; r < 32; r++) c.gpr[r] = below(8) ? (u64)(s64)(s32)(below(3) ? rnd() * 2 + below(2) : flags[below(5)]) : (u64)rnd() << 33 ^ (u64)rnd() << 11 ^ rnd();
    for (const u8 p : k_point) c.gpr[p] = (u64)(s64)(s32)(DATA + 0x2000 + below(64) * 8);
    for (u64 &f : c.fpr) {
        const float a = number(), b = number();
        const double d = (double)a * (below(2) ? 1 : 1e3);
        u32 x[2];
        memcpy(&x[0], &a, 4), memcpy(&x[1], &b, 4);
        if (below(2)) memcpy(&f, &d, 8);
        else f = x[0] | (u64)x[1] << 32;
    }
    c.hi = rnd(), c.lo = rnd(), c.status = ST_CU1 | (g_fr ? ST_FR : 0), c.fcr31 = 0;
}
int main(int n, char **a) {
    const u32 rounds = n > 1 ? atoi(a[1]) : 2000, first = n > 2 ? atoi(a[2]) : 1, most = n > 3 ? atoi(a[3]) : 3;
    static Machine x, y;
    x.code = std::make_unique<Code>(x), y.code = std::make_unique<Code>(y);
    u32 bad = 0;
    for (u32 seed = first; seed < first + rounds && bad < most; seed++) {
        g_seed = seed * 0x9E3779B97F4A7C15ull, rnd(), rnd();
        g_fr = below(2);
        program(), state(x);
        for (u32 k = 0; k < BYTES + 0x4000; k += 4) put32(x.ram + place(DATA) + k, below(3) ? rnd() * 2 : 0);
        memcpy(y.ram + place(DATA), x.ram + place(DATA), BYTES + 0x4000);
        const u32 at = 0x80100000 + seed % 512 * 0x800;
        for (u32 k = 0; k < g_code.size(); k++) put32(x.ram + place(at) + 4 * k, g_code[k]), put32(y.ram + place(at) + 4 * k, g_code[k]);
        y.code->memory_changed(place(at), 0x800);
        Cpu &c = x.cpu, &d = y.cpu;
        memcpy(d.gpr, c.gpr, sizeof c.gpr), memcpy(d.fpr, c.fpr, sizeof c.fpr), d.hi = c.hi, d.lo = c.lo, d.status = c.status, d.fcr31 = c.fcr31;
        for (Machine *m : {&x, &y}) m->cpu.pc = at, m->cpu.cause = m->cpu.epc = 0, m->cpu.slice = m->cpu.cycles = 3000, m->cpu.idle = 0, m->cpu.now = 0;
        const Cpu was = c;
        // (an exception ends it: there's nothing at 80000180 but the same)
        for (Machine *m : {&x, &y}) put32(m->ram + 0x180, 0x1000FFFF), put32(m->ram + 0x184, 0);
        while (c.cycles > 0 && !c.idle) step(c);
        run(y);
        const auto same_float = [&](u32 f) {
            if (c.fpr[f] == d.fpr[f]) return true;
            const u32 a0 = c.fpr[f], b0 = d.fpr[f], a1 = c.fpr[f] >> 32, b1 = d.fpr[f] >> 32;
            const auto nan = [](u32 v) { return (v & 0x7FFFFFFF) > 0x7F800000; };
            return ((a0 == b0 || (nan(a0) && nan(b0))) && (a1 == b1 || (nan(a1) && nan(b1)))) || ((a1 & 0x7FF80000) == 0x7FF80000 && (b1 & 0x7FF80000) == 0x7FF80000);
        };
        std::string why;
        char t[160];
        for (u32 r = 0; r < 32; r++) if (c.gpr[r] != d.gpr[r]) snprintf(t, sizeof t, " r%u %llx not %llx (was %llx);", r, (unsigned long long)d.gpr[r], (unsigned long long)c.gpr[r], (unsigned long long)was.gpr[r]), why += t;
        for (u32 r = 0; r < 32; r++) if (!same_float(r)) snprintf(t, sizeof t, " f%u %llx not %llx (was %llx);", r, (unsigned long long)d.fpr[r], (unsigned long long)c.fpr[r], (unsigned long long)was.fpr[r]), why += t;
        if (c.hi != d.hi || c.lo != d.lo) why += " hi, lo;";
        if (c.pc != d.pc || c.idle != d.idle || c.epc != d.epc || c.cause != d.cause) snprintf(t, sizeof t, " pc %x not %x, idle %u not %u, epc %x not %x;", d.pc, c.pc, d.idle, c.idle, d.epc, c.epc), why += t;
        if (c.fcr31 != d.fcr31) snprintf(t, sizeof t, " fcr31 %x not %x;", d.fcr31, c.fcr31), why += t;
        for (u32 k = 0; k < BYTES + 0x4000; k += 4) if (const u32 p = be32(x.ram + place(DATA) + k), q = be32(y.ram + place(DATA) + k); p != q) { snprintf(t, sizeof t, " at %x: %x not %x;", DATA + k, q, p), why += t; break; }
        if (why.empty()) continue;
        bad++, printf("seed %u (%s):%s\n", seed, g_fr ? "32 floats" : "16 pairs", why.c_str());
        for (u32 k = 0; k < g_code.size(); k++) printf("CODE %08x %08x\n", at + 4 * k, g_code[k]);
    }
    printf("%u programs, %u wrong; %u units, %u words, %u bytes\n", rounds, bad, y.code->made, y.code->words_made, y.code->size);
    return bad != 0;
}
