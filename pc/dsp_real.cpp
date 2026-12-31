// A test of the PC's runner (DSPREAL=1): the sound processor's own program is run too, word by word, beside what's made of its lists in
// src/hw/ax_sound.cpp, and what each leaves in memory is compared. Nothing of this is in the consoles' programs.
// The console's table of curves isn't here: one of our own is in its place.
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../src/hw/dsp.h"

namespace {
struct Processor {
    System &s;
    u16 ar[4]{}, ix[4]{}, wr[4]{0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF}, axl[2]{}, axh[2]{}, cr = 0xFF, sr = 0x2200;
    s64 ac[2]{};
    u16 pl = 0, pm = 0, ph = 0, pm2 = 0;
    std::vector<u16> st[4];
    std::vector<u16> code = std::vector<u16>(0x10000), data = std::vector<u16>(0x2000);
    u16 io[256]{};
    u16 pc = 0x10;
    bool over = false, waits = false, lost = false;
    bool stopped = false;  // the end was reached: there's nothing but silence until the last sample but one is written
    u32 in = 0;
    bool in_there = false;
    std::vector<u32> says;
    u16 said = 0;
    // memory: what's written stays here
    std::map<u32, std::array<u8, 4096>> pages;
    struct Range { u32 at, size; };
    std::vector<Range> wrote;
    u16 last[32]{};

    explicit Processor(System &s) : s(s) {
        for (u32 set = 0; set < 4; set++) for (u32 k = 0; k < 128; k++) {
            const double t = k / 128.0, h[4] = {0.5 * t * (-1 + t * (2 - t)), 1 + 0.5 * t * t * (-5 + 3 * t), 0.5 * t * (1 + t * (4 - 3 * t)), 0.5 * t * t * (t - 1)};
            for (u32 j = 0; j < 4; j++) data[0x1000 + set * 0x200 + 4 * k + j] = (u16)(s16)std::lrint(std::min(32767.0, h[j] * 32768));
        }
    }
    u8 load(u32 a) {
        if (auto p = pages.find(a >> 12); p != pages.end()) return p->second[a & 4095];
        return s.is_ram(a, 1) ? *s.ram(a) : 0;
    }
    void store(u32 a, u8 v) {
        auto p = pages.find(a >> 12);
        if (p == pages.end()) {
            p = pages.emplace(a >> 12, std::array<u8, 4096>{}).first;
            for (u32 k = 0; k < 4096; k++) if (const u32 b = (a & ~4095u) + k; s.is_ram(b, 1)) p->second[k] = *s.ram(b);
        }
        p->second[a & 4095] = v;
    }

    // ---- the accelerator
    u32 pair(u32 k) const { return (u32)io[k] << 16 | io[k + 1]; }
    void pair(u32 k, u32 v) { io[k] = v >> 16, io[k + 1] = v; }
    u8 sound(u32 a) { return s.aram[a & 0xFFFFFF]; }
    u16 accelerated() {
        if (stopped) return 0;
        const u32 f = io[0xD1], end = pair(0xD6);
        u32 now = pair(0xD8);
        s32 v;
        if ((f & 3) == 0) {
            if (!(now & 15)) io[0xDA] = sound(now >> 1), now += 2;
            const s32 set = io[0xDA] >> 4 & 7, b = sound(now >> 1), n = (s32)((now & 1 ? b & 15 : b >> 4) << 28) >> 28;
            v = (n << (io[0xDA] & 15)) + ((0x400 + (s16)io[0xA0 + 2 * set] * (s16)io[0xDB] + (s16)io[0xA1 + 2 * set] * (s16)io[0xDC]) >> 11);
        } else {
            v = (f & 3) == 1 ? (s8)sound(now) : (s16)(sound(2 * now) << 8 | sound(2 * now + 1));
            static constexpr u8 shift[4] = {11, 0, 16, 11};
            v = (s32)((s64)v * (s16)io[0xDE] >> shift[f >> 4 & 3]);
        }
        v = std::clamp(v, -32768, 32767);
        io[0xDC] = io[0xDB], io[0xDB] = v;
        if (now++ >= end) now = pair(0xD4), over = stopped = true;
        return pair(0xD8, now), v;
    }

    // ---- memory
    u16 dread(u16 a) {
        if (a >= 0xFF00) switch (const u32 k = a & 255) {
            case 0xC9: return io[k] & 3;
            case 0xDD: return accelerated();
            case 0xFC: return 0;  // (mail is always taken at once)
            case 0xFE: if (!in_there) waits = true; return in_there ? (in >> 16 | 0x8000) : in >> 16 & 0x7FFF;
            case 0xFF: in_there = false; return in;
            default: return io[k];
        }
        return a < 0x2000 ? data[a] : (lost = true, 0);
    }
    void dwrite(u16 a, u16 v) {
        if (a < 0x1000) { data[a] = v; return; }
        if (a < 0xFF00) { lost = true; return; }
        const u32 k = a & 255;
        io[k] = v;
        if (k == 0xDC) stopped = false;
        if (k == 0xFD) says.push_back((u32)said << 16 | v);
        if (k == 0xFC) said = v;
        if (k == 0xCB) {
            const u32 at = pair(0xCE) & 0x3FFFFFFF, how = io[0xC9], words = v / 2;
            std::vector<u16> &m = how & 2 ? code : data;
            const u32 most = how & 2 ? 0x1000 : 0x1000;
            for (u32 j = 0; j < words; j++) {
                const u32 d = (io[0xCD] + j) & 0xFFFF, a = at + 2 * j;
                if (d >= most) { lost = true; break; }
                if (how & 1) store(a, m[d] >> 8), store(a + 1, m[d]);
                else m[d] = load(a) << 8 | load(a + 1);
            }
            if (how & 1) wrote.push_back({at, 2 * words});
        }
    }

    // ---- registers
    static s64 s40(s64 v) { return (s64)((u64)v << 24) >> 24; }
    s64 prod() const { return s40(((s64)(s8)ph << 32) + ((s64)pm << 16) + pl + ((s64)pm2 << 16)); }
    void prod(s64 v) { pl = v, pm = v >> 16, ph = v >> 32 & 255, pm2 = 0; }
    s32 ax(u32 k) const { return (s32)((u32)axh[k] << 16 | axl[k]); }
    u16 pop(u32 k) { if (st[k].empty()) { lost = true; return 0; } const u16 v = st[k].back(); return st[k].pop_back(), v; }
    u16 get(u32 r) {
        switch (r) {
            case 0: case 1: case 2: case 3: return ar[r];
            case 4: case 5: case 6: case 7: return ix[r - 4];
            case 8: case 9: case 10: case 11: return wr[r - 8];
            case 12: case 13: case 14: case 15: return pop(r - 12);
            case 16: case 17: return (u16)(s16)(s8)(ac[r - 16] >> 32);
            case 18: return cr;
            case 19: return sr;
            case 20: return pl;
            case 21: return pm;
            case 22: return ph;
            case 23: return pm2;
            case 24: case 25: return axl[r - 24];
            case 26: case 27: return axh[r - 26];
            case 28: case 29: return ac[r - 28];
            default: {
                const s64 v = ac[r - 30];
                if (sr & 0x4000 && v != (s32)v) return v > 0 ? 0x7FFF : 0x8000;
                return v >> 16;
            }
        }
    }
    u16 plain(u32 r) const { return ac[r] >> 16; }
    void set(u32 r, u16 v) {
        switch (r) {
            case 0: case 1: case 2: case 3: ar[r] = v; break;
            case 4: case 5: case 6: case 7: ix[r - 4] = v; break;
            case 8: case 9: case 10: case 11: wr[r - 8] = v; break;
            case 12: case 13: case 14: case 15: st[r - 12].push_back(v); break;
            case 16: case 17: ac[r - 16] = s40((ac[r - 16] & 0xFFFFFFFF) | (s64)(s8)v * ((s64)1 << 32)); break;
            case 18: cr = v & 255; break;
            case 19: sr = v; break;
            case 20: pl = v; break;
            case 21: pm = v; break;
            case 22: ph = v & 255; break;
            case 23: pm2 = v; break;
            case 24: case 25: axl[r - 24] = v; break;
            case 26: case 27: axh[r - 26] = v; break;
            case 28: case 29: ac[r - 28] = (ac[r - 28] & ~(s64)0xFFFF) | v; break;
            default:
                if (sr & 0x4000) ac[r - 30] = (s64)(s16)v * 65536;
                else ac[r - 30] = s40((ac[r - 30] & ~(s64)0xFFFF0000) | (s64)v << 16);
        }
    }
    void middle(u32 d, u16 v) { ac[d] = s40((ac[d] & ~(s64)0xFFFF0000) | (s64)v << 16); }
    void up(u32 k) { u32 a = ar[k], w = wr[k], n = a + 1; if ((n ^ a) > ((w | 1) << 1)) n -= w + 1; ar[k] = n; }
    void down(u32 k) { u32 a = ar[k], w = wr[k], n = a + w; if (((n ^ a) & ((w | 1) << 1)) > w) n -= w + 1; ar[k] = n; }
    void by(u32 k, s32 i) {
        const u32 a = ar[k], w = wr[k], m = (w | 1) << 1;
        u32 n = a + i;
        const u32 d = (n ^ a ^ (u32)i) & m;
        if (i >= 0) { if (d > w) n -= w + 1; }
        else if ((((n + w + 1) ^ n) & d) <= w) n += w + 1;
        ar[k] = n;
    }
    void less(u32 k, s32 i) {
        const u32 a = ar[k], w = wr[k], m = (w | 1) << 1;
        u32 n = a - i;
        const u32 d = (n ^ a ^ ~(u32)i) & m;
        if (i < 0 && i != -32768) { if (d > w) n -= w + 1; }
        else if ((((n + w + 1) ^ n) & d) <= w) n += w + 1;
        ar[k] = n;
    }

    // ---- flags
    void flags(s64 v, bool carry = false, bool overflow = false) {
        sr &= ~0x3F;
        if (carry) sr |= 1;
        if (overflow) sr |= 0x82;
        if (!v) sr |= 4;
        if (v < 0) sr |= 8;
        if (v != (s32)v) sr |= 0x10;
        if (const u32 t = (u32)v >> 30; t == 0 || t == 3) sr |= 0x20;
    }
    void flags16(s16 v, bool past = false) {
        sr &= ~0x3F;
        if (!v) sr |= 4;
        if (v < 0) sr |= 8;
        if (past) sr |= 0x10;
        if (const u32 t = (u16)v >> 14; t == 0 || t == 3) sr |= 0x20;
    }
    bool is(u32 c) const {
        const bool z = sr & 4, l = !(sr & 2) != !(sr & 8), x = sr & 0x30 && !z;
        switch (c) {
            case 0: return !l;
            case 1: return l;
            case 2: return !l && !z;
            case 3: return l || z;
            case 4: return !z;
            case 5: return z;
            case 6: return !(sr & 1);
            case 7: return sr & 1;
            case 8: return !(sr & 0x10);
            case 9: return sr & 0x10;
            case 10: return x;
            case 11: return !x;
            case 12: return !(sr & 0x40);
            case 13: return sr & 0x40;
            case 14: return sr & 2;
            default: return true;
        }
    }
    void add(u32 d, s64 v) { const s64 a = ac[d], r = s40(a + v); ac[d] = r, flags(r, (u64)a > (u64)r, ((a ^ r) & (v ^ r)) < 0); }
    void sub(u32 d, s64 v) { const s64 a = ac[d], r = s40(a - v); ac[d] = r, flags(r, (u64)a >= (u64)r, ((a ^ r) & (-v ^ r)) < 0); }
    void compare(s64 a, s64 v) { const s64 r = s40(a - v); flags(r, (u64)a >= (u64)r, ((a ^ r) & (-v ^ r)) < 0); }
    static s64 rounded(s64 v) { return v & 0x10000 ? (v + 0x8000) & ~(s64)0xFFFF : (v + 0x7FFF) & ~(s64)0xFFFF; }
    void to(u32 d, s64 v) { ac[d] = s40(v), flags(ac[d]); }
    s64 times(u16 a, u16 b, u32 kind = 0) const {
        s64 v = kind == 1 && sr & 0x8000 ? (s64)((u32)a * b) : kind == 2 && sr & 0x8000 ? (s64)a * (s16)b : (s64)(s16)a * (s16)b;
        return sr & 0x2000 ? v : v * 2;
    }
    s64 crossed(u32 h0, u32 h1) const {
        const u16 a = h0 ? axh[0] : axl[0], b = h1 ? axh[1] : axl[1];
        return !h0 && !h1 ? times(a, b, 1) : !h0 ? times(a, b, 2) : !h1 ? times(b, a, 2) : times(a, b);
    }
    void after(u32 how, u32 d, s64 p) {  // what a multiplication does with the last one's
        const s64 was = prod();
        if (how >= 4 && how < 6) { const s64 r = s40(ac[d] + was); ac[d] = r, flags(r); }
        else if (how >= 6) to(d, was);
        else if (how >= 2) to(d, rounded(was));
        prod(p);
    }
    void shift(u32 d, s32 n, bool sign) {  // to the left if it's more than 0
        s64 v = ac[d];
        if (!sign) v &= 0xFFFFFFFFFF;
        to(d, n >= 0 ? (s64)((u64)v << n) : v >> -n);
    }
    static s32 seven(u16 v) { return !(v & 0x3F) ? 0 : v & 0x40 ? (s32)(v & 0x3F) - 0x40 : v & 0x3F; }

    static bool two(u16 o) {
        return (o & 0xFFE0) == 0x60 || (o & 0xFFE0) == 0x80 || (o & 0xFFE0) == 0xC0 || (o & 0xFFE0) == 0xE0 || ((o & 0xFE00) == 0x200 && (o & 0xFEF0) != 0x210 && o != 0x2CA && o != 0x2CB && (o & 0xF0) != 0x70 && (o & 0xF0) != 0xD0 && (o & 0xF0) != 0xF0) ||
               (o & 0xFF00) == 0x1100 || (o & 0xFF00) == 0x1600;
    }
    void skip() { pc += two(code[pc]) ? 2 : 1; }

    // what's done beside an instruction: what's read, to be put after it
    struct Later { u32 n = 0, r[2]{}; u16 v[2]{}; void add(u32 a, u16 b) { r[n] = a, v[n++] = b; } };
    Later beside(u32 e) {
        Later b;
        const u32 r = e & 3;
        if (!e) return b;
        if ((e & 0xFC) == 4) down(r);
        else if ((e & 0xFC) == 8) up(r);
        else if ((e & 0xFC) == 12) by(r, (s16)ix[r]);
        else if ((e & 0xF0) == 0x10) b.add(0x18 + (e >> 2 & 3), get(0x1C + (e & 3)));
        else if ((e & 0xE0) == 0x20) dwrite(ar[r], get(0x1C + (e >> 3 & 3))), e & 4 ? by(r, (s16)ix[r]) : up(r);
        else if ((e & 0xC0) == 0x40) b.add(0x18 + (e >> 3 & 7), dread(ar[r])), e & 4 ? by(r, (s16)ix[r]) : up(r);
        else if ((e & 0xC0) == 0x80) {
            const u32 from = e & 2 ? 3 : 0, to = 3 - from;
            const u16 v = get(0x1E + (e & 1));
            b.add(0x18 + (e >> 4 & 3), dread(ar[from])), dwrite(ar[to], v);
            e & 4 ? by(0, (s16)ix[0]) : up(0), e & 8 ? by(3, (s16)ix[3]) : up(3);
        } else if ((e & 0xC0) == 0xC0) {
            const u32 a = r == 3 ? e >> 5 & 1 : r;
            const bool same = ar[a] >> 10 == ar[3] >> 10;
            const u16 x = dread(ar[a]), y = same ? x : dread(ar[3]);
            if (r == 3) b.add(0x1A + (e >> 4 & 1), x), b.add(0x18 + (e >> 4 & 1), y);
            else b.add(0x18 + 2 * (e >> 5 & 1), x), b.add(0x19 + 2 * (e >> 4 & 1), y);
            e & 4 ? by(a, (s16)ix[a]) : up(a), e & 8 ? by(3, (s16)ix[3]) : up(3);
        }
        return b;
    }

    void step() {
        const u16 o = code[pc++];
        const u32 d1 = o >> 8 & 1;
        Later b;
        if (o < 0x3000) control(o);
        else {
            b = beside(o >> 12 == 3 ? o & 127 : o & 255);
            compute(o, d1);
            for (u32 k = 0; k < b.n; k++) set(b.r[k], b.v[k]);
        }
        if (!st[2].empty() && !st[3].empty() && (u16)(pc - 1) == st[2].back()) {
            if (--st[3].back()) pc = st[0].back(); else pop(0), pop(2), pop(3);
        }
        if (over && sr & 0x200) over = false, st[0].push_back(pc), st[1].push_back(sr), sr &= ~0x200, pc = 10;
    }
    void control(u16 o) {
        const u32 d = o >> 8 & 1, c = o & 15;
        auto next = [&] { return code[pc++]; };
        if (!o) return;
        if ((o & 0xFFFC) == 4) return down(o & 3);
        if ((o & 0xFFFC) == 8) return up(o & 3);
        if ((o & 0xFFFC) == 12) return less(o & 3, (s16)ix[o & 3]);
        if ((o & 0xFFF0) == 0x10) return by(o & 3, (s16)ix[o >> 2 & 3]);
        if ((o & 0xFFE0) == 0x40 || (o & 0xFF00) == 0x1000) {
            const u16 n = o & 0x1000 ? o & 255 : get(o & 31);
            if (n) st[0].push_back(pc), st[2].push_back(pc + (two(code[pc]) ? 1 : 0)), st[3].push_back(n); else skip();
            return;
        }
        if ((o & 0xFFE0) == 0x60 || (o & 0xFF00) == 0x1100) {
            const u16 n = o & 0x1000 ? o & 255 : get(o & 31), end = next();
            if (n) st[0].push_back(pc), st[2].push_back(end), st[3].push_back(n); else pc = end + 1;
            return;
        }
        if ((o & 0xFFE0) == 0x80) { const u16 v = next(); return set(o & 31, v); }
        if ((o & 0xFFE0) == 0xC0) { const u16 a = next(); return set(o & 31, dread(a)); }
        if ((o & 0xFFE0) == 0xE0) { const u16 a = next(); return dwrite(a, get(o & 31)); }
        if ((o & 0xFE00) == 0x200) {
            if ((o & 0xF0) == 0x10) {
                const u32 r = o & 3;
                set(0x1E + d, code[ar[r]]);
                if ((o & 12) == 4) down(r);
                if ((o & 12) == 8) up(r);
                if ((o & 12) == 12) by(r, (s16)ix[r]);
                return;
            }
            if (o == 0x2CA) return shift(0, -seven(plain(1)), false);
            if (o == 0x2CB) return shift(0, -seven(plain(1)), true);
            if ((o & 0xF0) == 0x70) { if (!is(c)) skip(); return; }
            if ((o & 0xF0) == 0xD0) { if (is(c)) pc = pop(0); return; }
            if ((o & 0xF0) == 0xF0) { if (is(c)) sr = pop(1), pc = pop(0); return; }
            const u16 v = next();
            switch (o >> 4 & 15) {
                case 0: return add(d, (s64)(s16)v * 65536);
                case 2: middle(d, plain(d) ^ v); return flags16(plain(d), ac[d] != (s32)ac[d]);
                case 4: middle(d, plain(d) & v); return flags16(plain(d), ac[d] != (s32)ac[d]);
                case 6: middle(d, plain(d) | v); return flags16(plain(d), ac[d] != (s32)ac[d]);
                case 8: return compare(ac[d], (s64)(s16)v * 65536);
                case 0xA: sr = plain(d) & v ? sr & ~0x40 : sr | 0x40; return;
                case 0xC: sr = (plain(d) & v) == v ? sr | 0x40 : sr & ~0x40; return;
                case 9: if (is(c)) pc = v; return;
                case 0xB: if (is(c)) st[0].push_back(pc), pc = v; return;
            }
            lost = true;
            return;
        }
        if ((o & 0xFE00) == 0x400) return add(d, (s64)(s8)o * 65536);
        if ((o & 0xFE00) == 0x600) return compare(ac[d], (s64)(s8)o * 65536);
        if ((o & 0xF800) == 0x800) return set(0x18 + (o >> 8 & 7), (u16)(s16)(s8)o);
        if ((o & 0xFF00) == 0x1200) { sr &= ~(1 << (6 + (o & 7))); return; }
        if ((o & 0xFF00) == 0x1300) { sr |= 1 << (6 + (o & 7)); return; }
        if ((o & 0xFE00) == 0x1400) { const u32 v = o & 63; return shift(d, o & 0x40 ? (v ? -(s32)(64 - v) : 0) : v, o & 0x80); }
        if ((o & 0xFF00) == 0x1600) return dwrite(0xFF00 | (o & 255), next());
        if ((o & 0xFF00) == 0x1700) { if (is(c)) { const u16 a = get(o >> 5 & 7); if (o & 16) st[0].push_back(pc); pc = a; } return; }
        if ((o & 0xFC00) == 0x1800) {
            const u32 a = o >> 5 & 3, r = o & 31;
            if (o & 0x200) dwrite(ar[a], get(r)); else set(r, dread(ar[a]));
            if ((o >> 7 & 3) == 1) down(a);
            if ((o >> 7 & 3) == 2) up(a);
            if ((o >> 7 & 3) == 3) by(a, (s16)ix[a]);
            return;
        }
        if ((o & 0xFC00) == 0x1C00) return set(o >> 5 & 31, get(o & 31));
        const u16 a = cr << 8 | (o & 255);
        if ((o & 0xF800) == 0x2000) return set(0x18 + (o >> 8 & 7), dread(a));
        if ((o & 0xFE00) == 0x2800) return dwrite(a, get(0x10 + d));
        if ((o & 0xFC00) == 0x2C00) return dwrite(a, get(0x1C + (o >> 8 & 3)));
        lost = true;
    }
    void compute(u16 o, u32 d) {
        const u32 b3 = o >> 11 & 1, r = o >> 9 & 1;
        const u16 four[4] = {axl[0], axl[1], axh[0], axh[1]};
        const s64 wide = (s64)(s16)four[o >> 9 & 3] * 65536;
        if (o >> 12 == 3) {
            u16 m = plain(d);
            const u32 k = o & 0xFE80, x = o & 0xFC80;
            if (x == 0x3000) m ^= axh[r];
            else if (x == 0x3400) m &= axh[r];
            else if (x == 0x3800) m |= axh[r];
            else if (k == 0x3C00) m &= plain(1 - d);
            else if (k == 0x3E00) m |= plain(1 - d);
            else if (k == 0x3080) m ^= plain(1 - d);
            else if (k == 0x3280) m = ~m;
            else if (x == 0x3480) return shift(d, seven(axh[r]), false);
            else if (x == 0x3880) return shift(d, seven(axh[r]), true);
            else if (k == 0x3C80) return shift(d, seven(plain(1 - d)), false);
            else if (k == 0x3E80) return shift(d, seven(plain(1 - d)), true);
            else { lost = true; return; }
            middle(d, m);
            return flags16(m, ac[d] != (s32)ac[d]);
        }
        switch (o >> 9) {
            case 0x20: case 0x21: case 0x22: case 0x23: return add(d, wide);
            case 0x24: case 0x25: return add(d, ax(r));
            case 0x26: return add(d, ac[1 - d]);
            case 0x27: return add(d, prod());
            case 0x28: case 0x29: case 0x2A: case 0x2B: return sub(d, wide);
            case 0x2C: case 0x2D: return sub(d, ax(r));
            case 0x2E: return sub(d, ac[1 - d]);
            case 0x2F: return sub(d, prod());
            case 0x30: case 0x31: case 0x32: case 0x33: return to(d, wide);
            case 0x34: case 0x35: return to(d, ax(r));
            case 0x36: return to(d, ac[1 - d]);
            case 0x37: return to(d, prod());
            case 0x38: case 0x39: return add(d, axl[r]);
            case 0x3A: return add(d, 65536);
            case 0x3B: return add(d, 1);
            case 0x3C: return sub(d, 65536);
            case 0x3D: return sub(d, 1);
            case 0x3E: { const s64 a = ac[d]; return to(d, -a); }
            case 0x3F: return to(d, -prod());
        }
        switch (o >> 8) {
            case 0x80: case 0x88: return;
            case 0x81: case 0x89: return to(b3, 0);
            case 0x82: return compare(ac[0], ac[1]);
            case 0x83: return prod(times(axh[0], axh[0]));
            case 0x84: pl = 0, pm = 0xFFF0, ph = 0xFF, pm2 = 0x10; return;
            case 0x85: return flags(prod());
            case 0x86: case 0x87: return flags16(axh[d]);
            case 0x8A: sr &= ~0x2000; return;
            case 0x8B: sr |= 0x2000; return;
            case 0x8C: sr &= ~0x8000; return;
            case 0x8D: sr |= 0x8000; return;
            case 0x8E: sr &= ~0x4000; return;
            case 0x8F: sr |= 0x4000; return;
            case 0xF0: case 0xF1: return shift(d, 16, false);
            case 0xF4: case 0xF5: return shift(d, -16, false);
            case 0xF2: case 0xF3: return prod(prod() + times(axl[d], axh[d]));
            case 0xF6: case 0xF7: return prod(prod() - times(axl[d], axh[d]));
            case 0xF8: case 0xF9: case 0xFA: case 0xFB: return to(d, rounded(prod()) + (s64)(s16)axh[r] * 65536);
            case 0xFC: case 0xFD: return to(d, rounded(ac[d]));
            case 0xFE: case 0xFF: return to(d, rounded(prod()));
        }
        const u32 how = o >> 8 & 7;
        if (o >> 12 == 9) return how == 1 ? shift(b3, -16, true) : after(how, d, times(axl[b3], axh[b3]));
        if (o >> 13 == 5) {
            if (how == 1) return o >> 12 & 1 ? flags(ac[b3]) : to(b3, ac[b3] < 0 ? -ac[b3] : ac[b3]);
            return after(how, d, crossed(o >> 12 & 1, b3));
        }
        if (o >> 13 == 6) {
            if (how == 1) return compare(ac[b3], (s64)(s16)axh[o >> 12 & 1] * 65536);
            return after(how, d, times(plain(o >> 12 & 1), axh[b3]));
        }
        if (o >> 12 == 14) {
            const s64 p = o & 0x800 ? times(plain(r), axh[d]) : crossed(r, d);
            return prod(o & 0x400 ? prod() - p : prod() + p);
        }
        lost = true;
    }
    // The chip's own routines that it calls, by what's asked of them: a voice's 32 samples into a bus, or into two at once, each by its volume; with a change
    // of it at each sample or without. They say the last sample each bus got
    bool chip() {
        const auto mix = [&](u16 from, u16 to, u16 volume, bool moves) {
            s32 v = data[volume & 0xFFF], y = 0;
            for (u32 k = 0; k < 32; k++) {
                y = (s16)data[(from + k) & 0xFFF] * v >> 15;
                u16 &hi = data[(to + 2 * k) & 0xFFF], &lo = data[(to + 2 * k + 1) & 0xFFF];
                const s32 all = (s32)((u32)hi << 16 | lo) + y;
                hi = all >> 16, lo = all;
                if (moves) v = std::clamp(v + (s16)data[(volume + 1) & 0xFFF], 0, 65535);
            }
            if (moves) data[volume & 0xFFF] = v;
            return (u16)y;
        };
        const bool moves = pc == 0x8282 || pc == 0x845D, two = pc == 0x80E7 || pc == 0x8282;
        if (!moves && !two && pc != 0x81F9) return false;
        const u16 left = mix(ar[0], ar[2], ar[1], moves), right = two ? mix(ix[0], ix[1], ar[1] + 2, moves) : 0;
        axl[0] = left, pc = pop(0);
        if (two) axh[1] = right;
        return true;
    }
    // until it asks for mail there isn't, or says it's done
    bool run(u32 done) {
        waits = false, says.clear();
        for (u32 n = 0; n < 4000000; n++) {
            const u16 at = last[n & 31] = pc;
            step();
            if (pc >= 0x1000 && !chip()) lost = true;
            if (lost) {
                LOG("[real] lost at %04x (%04x), after", at, code[at]);
                for (u32 k = 1; k <= 32; k++) LOG(" %x", last[(n + k) & 31]);
                LOG("\n");
                return false;
            }
            if (done && !says.empty() && says.back() == done) return true;
            if (waits && !done) return true;
            waits = false;
        }
        LOG("[real] it doesn't end, at %04x\n", pc);
        return false;
    }
};

struct Real : System::Dsp::Beside {
    std::unique_ptr<Processor> p;
    u32 lists = 0;
    bool ended = false;
    std::map<std::string, std::array<double, 4>> found;  // of each kind of place: how many times, how many wrong, the greatest difference, the greatest there
    void begins(System &s, u32 from, u32 size, u32 at) override {
        p = std::make_unique<Processor>(s);
        for (u32 k = 0; k < size / 2; k++) p->code[k] = be16(s.ram(from) + 2 * k);
        p->pc = at ? at : 0x10, ended = false;
        if (!p->run(0)) p.reset();
        else LOG("[real] the program's own runs: it says %08x\n", p->says.empty() ? 0 : p->says[0]);
    }
    void list(System &s, u32 at, u32 size) override {
        if (!p) return;
        p->pages.clear(), p->wrote.clear();
        bool ok = true;
        if (std::exchange(ended, true)) p->in = 0xCDD10003, p->in_there = true, ok = p->run(0);  // (it's told to go on)
        p->in = 0xBABE0000 | size, p->in_there = true;
        ok = ok && p->run(0);
        p->in = at, p->in_there = true;
        ok = ok && p->run(0xDCD10002);
        if (!ok) p.reset();
    }
    void done(System &s, u32 at, u32 size, const std::vector<u32> &voices, u32 voice_size) override {
        if (!p) return;
        lists++;
        std::map<u32, u32> seen;
        for (const Processor::Range &r : p->wrote) seen[r.at] = std::max(seen[r.at], r.size);
        static const u32 told = getenv("DSPREAL") ? atoi(getenv("DSPREAL")) : 0;
        const u32 both = output(s, at, size);
        for (auto [a, n] : seen) {
            const u32 *v = nullptr;
            for (const u32 &x : voices) if (const u32 b = x & 0x3FFFFFFF; a >= b && a < b + voice_size) v = &x;
            if (v) {
                for (u32 k = 0; k < n; k += 2) {
                    const s32 x = (s16)(p->load(a + k) << 8 | p->load(a + k + 1)), y = (s16)be16(s.ram(a + k));
                    char name[32];
                    snprintf(name, sizeof name, "voice word %3u", (a - (*v & 0x3FFFFFFF) + k) / 2);
                    auto &f = found[name];
                    f[0]++, f[3] = std::max(f[3], (double)std::abs(x));
                    if (x != y) f[1]++, f[2] = std::max(f[2], (double)std::abs(x - y));
                    if (x != y && told > 1 && f[1] < told) LOG("[real] %u: %s of %08x: %d, and here %d\n", lists, name, *v, x, y);
                    if (std::abs(x - y) > 5 && told > 1 && ((a - (*v & 0x3FFFFFFF) + k) / 2 == 41 || (a - (*v & 0x3FFFFFFF) + k) / 2 == 81)) {  // (what kind of voice it is)
                        static u32 n;
                        if (n++ < 40) {
                            LOG("[real] %u: %08x is:", lists, *v);
                            for (u32 j = 0; j < voice_size / 2; j++) LOG("%s%04x", j % 16 ? " " : "\n    ", be16(s.ram(*v) + 2 * j));
                            LOG("\n");
                        }
                    }
                }
            } else if (s.is_ram(a, n)) {
                const bool wide = a != both, out = !wide;  // (what's heard is of 16 bits, the rest of 32)
                double worst = 0, most = 0;
                for (u32 k = 0; k + 4 <= n; k += wide && !out ? 4 : 2) {
                    const s32 x = wide && !out ? (s32)((u32)p->load(a + k) << 24 | p->load(a + k + 1) << 16 | p->load(a + k + 2) << 8 | p->load(a + k + 3)) : (s16)(p->load(a + k) << 8 | p->load(a + k + 1));
                    const s32 y = wide && !out ? (s32)be32(s.ram(a + k)) : (s16)be16(s.ram(a + k));
                    worst = std::max(worst, std::abs((double)x - y)), most = std::max(most, std::abs((double)x));
                }
                char name[32];
                snprintf(name, sizeof name, "%08x, %u bytes", a, n);
                auto &f = found[name];
                f[0]++, f[3] = std::max(f[3], most), f[2] = std::max(f[2], worst);
                if (worst > 64 + most / 50) f[1]++;
                if (worst > 64 + most / 50 && told > 1 && f[1] < told) LOG("[real] %u: %s: %.0f of %.0f\n", lists, name, worst, most);
            }
        }
        if (lists % 2000 == 0) report();
    }
    // where the list says what's heard goes (the GameCube's command E)
    static u32 output(System &s, u32 at, u32 size) {
        static constexpr u8 words[20] = {2, 5, 2, 0, 4, 4, 2, 2, 4, 2, 2, 0, 0, 3, 4, 0, 4, 2, 4, 12};
        for (u32 left = size / 2; left && s.is_ram(at, 2);) {
            const u32 c = be16(s.ram(at));
            if (c >= 20 || c == 15) break;
            if (c == 14) return be32(s.ram(at) + 6) & 0x3FFFFFFF;
            if (c == 13) { const u8 *p = s.ram(at); at = be32(p + 2), left = be16(p + 6); continue; }  // (it goes on there)
            at += 2 * (words[c] + 1), left -= std::min(left, words[c] + 1u);
        }
        return 0;
    }
    void report() {
        LOG("[real] after %u lists:\n", lists);
        for (auto &[name, f] : found) LOG("[real]   %-28s %8.0f times, %8.0f wrong, by %8.0f at most, of %8.0f\n", name.c_str(), f[0], f[1], f[2], f[3]);
    }
};
}  // namespace

static const bool g_begun = [] {
    static Real real;
    if (getenv("DSPREAL")) System::Dsp::beside = &real;
    return true;
}();
