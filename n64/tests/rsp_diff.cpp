// rsp_diff.cpp [ROUNDS] [FIRST SEED] [MOST] [SHORT]: programs of the coprocessor's made by chance, run translated and instruction by instruction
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
static std::vector<u32> g_code;
static u32 dst() { u32 r; do r = below(32); while ((r >= 1 && r <= 5) || r == 31); return r; }  // (1 to 4 point to data, 5 counts)
static u32 i2(u32 op, u32 s, u32 t, u32 im) { return op << 26 | s << 21 | t << 16 | (im & 0xFFFF); }
static u32 v() { return below(8) ? below(8) : below(32); }  // (few of them, so that they meet)
static u32 one() {
    static constexpr u8 ops[] = {0, 0, 1, 4, 5, 6, 7, 8, 8, 9, 12, 13, 14, 15, 16, 17, 19, 20, 21, 29, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 51, 55, 2, 3, 10, 11, 48, 49, 50, 52, 53, 54, 18, 60};
    switch (below(10)) {
        case 0: case 1: case 2: case 3: case 4: {
            const u32 f = ops[below(below(4) ? 36 : sizeof ops)];
            return 18u << 26 | 1 << 25 | (f == 29 ? 8 + below(3) : below(2) ? 0 : below(16)) << 21 | v() << 16 | (f == 51 || f >= 48 ? below(8) : v()) << 11 | v() << 6 | f;
        }
        case 5: {  // accesses of the vector unit's
            static constexpr u8 kinds[] = {4, 4, 4, 4, 3, 3, 2, 1, 1, 0, 5, 6, 7, 8, 9, 11, 10};
            const bool load = below(2);
            u32 k = kinds[below(sizeof kinds)];
            if (k == 10 && load) k = 4;
            const u32 e = below(3) ? 0 : k == 3 ? below(2) * 8 : k == 2 ? below(4) * 4 : k == 1 ? below(8) * 2 : below(16);
            return (load ? 50u : 58u) << 26 | (1 + below(4)) << 21 | v() << 16 | k << 11 | e << 7 | ((below(32) - 16) & 0x7F);
        }
        case 6: {
            const u32 k = below(6), e = below(4) ? below(8) * 2 : below(16);
            if (k < 2) return 18u << 26 | (k ? 4 : 0) << 21 | dst() << 16 | v() << 11 | e << 7;
            if (k < 4) return 18u << 26 | (k == 2 ? 2 : 6) << 21 | dst() << 16 | below(3) << 11;
            return 18u << 26 | 4 << 21 | dst() << 16 | v() << 11 | e << 7;
        }
        case 7: {
            static constexpr u8 k[] = {32, 33, 35, 36, 37, 39, 40, 41, 43, 43};
            const u32 o = k[below(sizeof k)];
            return i2(o, 1 + below(4), o >= 40 ? below(32) : dst(), below(512) - 256);
        }
        case 8: {
            static constexpr u8 k[] = {33, 32, 35, 34, 36, 37, 38, 39, 42, 43, 4, 6, 7};
            if (below(3) == 0) return below(32) << 16 | dst() << 11 | below(32) << 6 | (u32)"\0\2\3"[below(3)];
            return below(32) << 21 | below(32) << 16 | dst() << 11 | k[below(sizeof k)];
        }
        default: {
            static constexpr u8 k[] = {8, 9, 10, 11, 12, 13, 14, 15};
            const u32 o = k[below(8)];
            if (!below(3)) { const u32 p = 1 + below(4); return i2(9, p, p, (below(5) - 2) * 8); }
            return i2(o, o == 15 ? 0 : below(3) ? below(32) : 0, dst(), below(2) ? rnd() : below(64));
        }
    }
}
static u32 g_short;
static void program() {
    g_code.clear();
    if (g_short) {
        for (u32 n = 1 + below(g_short); n--;) g_code.push_back(one());
        return g_code.push_back(13);
    }
    for (u32 parts = 1 + below(5); parts--;) {
        const bool loop = !below(3);
        if (loop) g_code.push_back(i2(8, 0, 5, 1 + below(4)));
        const u32 top = g_code.size();
        for (u32 n = 1 + below(25); n--;) {
            if (below(10)) { g_code.push_back(one()); continue; }
            // over some, if it's so
            const u32 over = 1 + below(5), k = below(8);
            const u32 b = k < 2 ? i2(4, below(32), below(32), over) : k < 4 ? i2(5, below(32), below(2) * below(32), over) : k == 4 ? i2(6, below(32), 0, over) : k == 5 ? i2(7, below(32), 0, over)
                        : k == 6 ? i2(1, below(32), below(2), over) : i2(1, below(32), 16 + below(2), over);
            g_code.push_back(b);
            for (u32 x = 0; x < over; x++) g_code.push_back(one());
        }
        if (loop) g_code.push_back(i2(8, 5, 5, -1)), g_code.push_back(i2(7, 5, 0, (u32)((s32)top - (s32)g_code.size() - 1))), g_code.push_back(one());
        if (!below(4)) {  // a call and back
            const u32 at = g_code.size();
            g_code.push_back(3u << 26 | (at + 4)), g_code.push_back(one()), g_code.push_back(2u << 26 | (at + 8)), g_code.push_back(one());
            g_code.push_back(one()), g_code.push_back(one()), g_code.push_back(31u << 21 | 8), g_code.push_back(one());
        }
    }
    g_code.push_back(13);
}
int main(int n, char **a) {
    const u32 rounds = n > 1 ? atoi(a[1]) : 2000, first = n > 2 ? atoi(a[2]) : 1, most = n > 3 ? atoi(a[3]) : 3;
    g_short = n > 4 ? atoi(a[4]) : 0;  // (that many instructions at most, one after the other)
    static Machine x, y;
    for (Machine *m : {&x, &y}) m->code = std::make_unique<Code>(*m), m->rsp = std::make_unique<Rsp>(*m);
    x.rsp->translates = false;
    u32 bad = 0;
    for (u32 seed = first; seed < first + rounds && bad < most; seed++) {
        g_seed = seed * 0x9E3779B97F4A7C15ull, rnd(), rnd();
        program();
        if (g_code.size() > 1000) continue;
        RspCpu &c = x.rsp->cpu, &d = y.rsp->cpu;
        for (u32 k = 0; k < 0x1000; k += 4) put32(x.sp_mem + k, below(4) ? rnd() * 2 + below(2) : 0), put32(x.sp_mem + 0x1000 + k, k / 4 < g_code.size() ? g_code[k / 4] : 0);
        memcpy(y.sp_mem, x.sp_mem, 0x2000);
        static const u16 odd[] = {0, 1, 0xFFFF, 0x8000, 0x7FFF, 0x8001};
        const auto some = [&](V16 &to) { for (u32 k = 0; k < 8; k++) to[k] = below(3) ? rnd() : odd[below(6)]; };
        const auto flag = [&](V16 &to) { const u32 k = below(4); for (u32 j = 0; j < 8; j++) to[j] = k && below(2) ? 0xFFFF : 0; };
        for (u32 k = 1; k < 32; k++) c.gpr[k] = k <= 4 ? 0x500 + below(0x50) * 16 + (below(3) ? 0 : below(3) ? below(2) * 8 : below(16)) : below(3) ? rnd() * 2 + below(2) : below(4);
        for (V16 &k : c.vr) some(k);
        for (V16 &k : c.acc) some(k);
        flag(c.vco_carry), flag(c.vco_ne), flag(c.vcc_lt), flag(c.vcc_ge), flag(c.vce), c.div_in = rnd() & 0xFFFF, c.div_out = rnd() & 0xFFFF, c.div_double = below(2);
        memcpy((void *)&d, &c, offsetof(RspCpu, pc)), d.div_in = c.div_in, d.div_out = c.div_out, d.div_double = c.div_double;
        for (Machine *m : {&x, &y}) m->rsp->changed = true, m->sp_pc = 0, m->sp_status = 0;
        x.rsp->run(), y.rsp->run();
        std::string why;
        char t[200];
        for (u32 r = 0; r < 32; r++) if (c.gpr[r] != d.gpr[r]) snprintf(t, sizeof t, " r%u %x not %x;", r, d.gpr[r], c.gpr[r]), why += t;
        const auto same = [&](const char *name, int k, const V16 &p, const V16 &q) {
            for (u32 j = 0; j < 8; j++) if (p[j] != q[j]) { snprintf(t, sizeof t, " %s%d.%u %04x not %04x;", name, k, j, q[j], p[j]), why += t; break; }
        };
        for (u32 k = 0; k < 32; k++) same("v", k, c.vr[k], d.vr[k]);
        for (u32 k = 0; k < 3; k++) same("acc", k, c.acc[k], d.acc[k]);
        same("carry", 0, c.vco_carry, d.vco_carry), same("ne", 0, c.vco_ne, d.vco_ne), same("lt", 0, c.vcc_lt, d.vcc_lt), same("ge", 0, c.vcc_ge, d.vcc_ge), same("vce", 0, c.vce, d.vce);
        if (x.sp_pc != y.sp_pc || x.sp_after != y.sp_after || x.rsp->steps != y.rsp->steps) snprintf(t, sizeof t, " pc %x not %x, %u steps not %u;", y.sp_pc, x.sp_pc, y.rsp->steps, x.rsp->steps), why += t;
        for (u32 k = 0; k < 0x1000; k++) if (x.sp_mem[k] != y.sp_mem[k]) { snprintf(t, sizeof t, " at %x: %x not %x;", k, y.sp_mem[k], x.sp_mem[k]), why += t; break; }
        if (why.empty()) continue;
        bad++, printf("seed %u, %zu words:%s\n", seed, g_code.size(), why.substr(0, 700).c_str());
        if (g_code.size() < 400 && most == 1) for (u32 k = 0; k < g_code.size(); k++) printf("CODE %08x %08x\n", 4 * k, g_code[k]);
    }
    printf("%u programs, %u wrong; %u words, %u rare ones, %u bytes\n", rounds, bad, y.rsp->words_made, y.rsp->rares, y.code->size);
    return bad != 0;
}
