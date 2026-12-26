#include "still.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "system.h"

static bool g_asked;
static u32 (*g_read)(Cpu *, u32, u32);
static void (*g_write)(Cpu *, u32, u64, u32);
static u32 read_seen(Cpu *c, u32 a, u32 n) { return g_asked = true, g_read(c, a, n); }
static void write_seen(Cpu *c, u32 a, u64 v, u32 n) { g_asked = true, g_write(c, a, v, n); }

bool Still::keep(const Cpu &c, u32 ea, u32 bytes) {
    const u32 lo = ea & PHYS & ~3u, hi = (ea & PHYS) + bytes;
    if (!is_memory(lo) || !is_memory(hi - 1)) return false;
    for (u32 p = lo; p < hi; p += 4) {
        if (std::any_of(wrote.begin(), wrote.end(), [&](const Word &w) { return w.at == p; })) continue;
        if (wrote.size() >= 128) return false;
        wrote.push_back({p, be32(c.mem + p)});
    }
    return true;
}

bool Still::round(System &s, u32 most) {
    Cpu &c = s.cpu;
    constexpr size_t PART = offsetof(Cpu, irq);  // the registers
    static u8 was[PART];
    u32 from = 0, next = 64;
    const auto start = [&] { memcpy(was, (void *)&c, PART), from = c.pc, wrote.clear(), now.clear(); };
    const auto back = [&] {
        if (c.pc != from) return false;
        const s32 left = c.cycles;
        memcpy(&c.cycles, was + offsetof(Cpu, cycles), 4);
        const bool same = !memcmp(was, (void *)&c, PART);
        c.cycles = left;
        return same && std::all_of(wrote.begin(), wrote.end(), [&](const Word &w) { return be32(c.mem + w.at) == w.was; });
    };
    start();
    g_asked = false, g_read = c.read, g_write = c.write, c.read = read_seen, c.write = write_seen;
    bool found = false;
    for (steps = 0; steps < most && c.cycles > 0 && !found; steps++) {
        // (what it comes from may have left something that no round leaves, though nothing reads it: from further on, then)
        if (steps == next) next *= 2, start();
        const u32 w = be32(s.ram(c.pc)), op = w >> 26, a = w >> 16 & 31, b = w >> 11 & 31, x = w >> 1 & 0x3FF, base = a ? c.gpr[a] : 0;
        if (!(c.msr & MSR_FP) && needs_fp(w)) break;
        if (op == 17 || (op == 19 && x == 50)) break;
        if (op == 36 || op == 37 || op == 38 || op == 39 || op == 44 || op == 45 || (op >= 52 && op < 56)) { if (!keep(c, base + (s16)w, op >= 54 ? 8 : 4)) break; }
        else if (op == 47) { if (!keep(c, base + (s16)w, 4 * (32 - (w >> 21 & 31)))) break; }
        else if (op == 60 || op == 61) { if (!keep(c, base + ((s32)(w << 20) >> 20), 8)) break; }
        else if (op == 4 && ((x & 31) == 7 || x == 1014)) break;
        else if (op == 31) {
            const u32 spr = a | b << 5;
            if (x == 151 || x == 183 || x == 215 || x == 247 || x == 407 || x == 439 || x == 662 || x == 663 || x == 695 || x == 727 || x == 759 || x == 918 || x == 983) {
                if (!keep(c, base + c.gpr[b], x == 727 || x == 759 ? 8 : 4)) break;
            } else if (x == 371 || x == 150 || x == 661 || x == 725 || x == 1014 || x == 470 || x == 982 || x == 306 || x == 210 || x == 242) break;
            else if ((x == 339 || x == 467) && spr != 1 && spr != 8 && spr != 9) break;
        }
        now.push_back(c.pc), c.cycles--;
        ppc_step(c, w);
        if (g_asked || c.irq) break;
        found = back();
    }
    c.read = g_read, c.write = g_write;
    return found;
}

bool Still::waits(System &s) {
    if (holds) return holds--, true;
    Cpu &c = s.cpu;
    const bool known = std::binary_search(places.begin(), places.end(), c.pc);
    if (s.time() < (known ? next_try : next_look)) return false;
    if (!known) next_look = s.time() + s.hz() / 15;
    const u32 most = known ? 4 * longest + 64 : 4000;
    if (round(s, most)) {
        if (!known) {
            rounds++, longest = std::max<u32>(longest, now.size());
            places.insert(places.end(), now.begin(), now.end()), std::sort(places.begin(), places.end());
            places.erase(std::unique(places.begin(), places.end()), places.end());
            LOG("[still] it waits at %08x, going round %zu instructions\n", c.pc, now.size());
        }
        return holds = 8, true;
    }
    if (steps >= most) next_try = s.time() + s.hz() / 500;  // (its routines, called by something else)
    if (!s.reference) for (u32 n = 0; n < 4000 && !code_at(s.code, c.pc); n++) {  // (as far as its translation can take it from)
        const u32 w = be32(s.ram(c.pc));
        if (!(c.msr & MSR_FP) && needs_fp(w)) { s.exception(0x800); break; }
        c.cycles--, ppc_step(c, w);
    }
    return false;
}
