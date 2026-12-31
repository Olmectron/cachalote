// A wider scene (src/gx/wide.h) by whole uniforms and by their changes: what the painter has at each draw must be the same.
// g++ -std=gnu++20 -O1 -I src tests/wide.cpp -o wide && ./wide
#include <cstdio>
#include <cstring>
#include <random>

#include "gx/wide.h"

Layout layout_of(u32) { Layout l{}; l.mask = 0, l.size = 12; return l; }
u32 coordinates_of(const ShaderKey &k, Coordinate (&to)[8]) {  // (one, by a matrix, from the vertex' place: divided as what's on the screen is, or not)
    to[0] = {}, to[0].from = 0, to[0].by_matrix = true, to[0].divided = k.v[0] & 1;
    return 1;
}

static std::mt19937 rnd(1);
static u32 any(u32 n) { return rnd() % n; }

// The program's state goes on from packet to packet; `told` is what the packet's changes have said
static Uniforms now, told;
static void turn(u64 &matrices, u32 &registers) {
    matrices = 0, registers = 0;
    if (any(2)) { const u32 k = any(8); now.mtx[k * 8][any(4)] = any(100) / 10.0f, matrices |= 1ull << k; }
    if (any(3) == 0) {
        const bool flat = any(2);
        for (auto &r : now.proj) for (float &v : r) v = 0;
        now.proj[0][0] = flat ? 2 / 640.0f : 1.2f + any(3) / 10.0f, now.proj[1][1] = flat ? -2 / 480.0f : 1.7f, now.proj[0][3] = flat ? -1 : 0, now.proj[1][3] = flat ? 1 : 0, now.proj[2][2] = -1, now.proj[3][flat ? 3 : 2] = flat ? 1 : -1;
        if (any(3) == 0) registers |= 1 << 1;
        else registers |= Gx::OF_PROJ;
    }
    if (any(4) == 0) {
        const float part = any(3) ? 1 : 0.3f;
        now.view[0] = part, now.view[1] = -part, now.view[2] = any(2) * 0.1f, now.view[3] = 0, registers |= Gx::OF_VIEW;
        if (any(3) == 0) now.view[0] = 1, now.view[1] = -396.0f / 528, now.view[2] = 0, now.view[3] = 396.0f / 528 - 1;  // (someone's figure, aside)
    }
    now.index[0][1] = 30;
    if (any(3) == 0) {  // its place on the screen, by the scene's own matrices
        for (u32 c = 0; c < 4; c++) now.mtx[30][c] = (now.proj[0][0] * now.mtx[0][c] - now.mtx[2][c]) / 2, now.mtx[32][c] = -now.mtx[2][c];
        matrices |= 1ull << 3 | 1ull << 4;
    }
    if (any(4) == 0) now.color[any(4)][any(4)] = any(256), registers |= Gx::OF_TEV;
    registers |= any(8) ? 0 : (u32)Gx::OF_UNIFORMS;
}
static void fill(Packet &p) {
    const u32 n = 1 + any(40);
    for (u32 k = 0; k < n; k++) {
        const u32 what = any(12);
        if (what == 0 && k) {
            const bool shown = any(2);
            Copied c{};
            c.to = 0x100000 * (1 + any(4)), c.w = shown || any(2) ? 640 : 128, c.h = shown ? 480 : any(2) ? 396 : any(2) ? 480 : 128, c.cols = c.w, c.rows = c.h, c.shown = shown, c.clear = any(2);
            p.ops.push_back({Op::COPY, (u32)p.copies.size()}), p.copies.push_back(c);
            continue;
        }
        if (what == 1) { p.ops.push_back({Op::BIND, (u32)p.binds.size()}), p.binds.push_back({any(4), 0x100000 * (1 + any(5)), 0, 0, any(2) == 0, false}); continue; }
        u64 matrices = 0; u32 registers = 0;
        if (any(4)) turn(matrices, registers);
        Draw d{};
        d.uniforms = -1, d.key[0] = d.key[1] = -1;
        if (p.changes.from.empty() || matrices || registers) d.uniforms = p.changes.from.size(), p.changes.add(now, told, matrices, Gx::OF_UNIFORMS);
        if (any(4) == 0) { ShaderKey k{}; k.n = 1, k.v[0] = any(8) != 0, d.key[0] = p.keys.size(), p.keys.push_back(k); }
        d.ib = p.ib.size(), d.ib_count = any(5) ? 6 : 200, d.vb = p.vb.size(), d.used = any(16), d.scissor[0] = 342 << 12 | 342, d.scissor[1] = (342 + 639) << 12 | (342 + 479), d.scissor[2] = 171 << 10 | 171;
        const float x = any(3) ? 0 : any(900), w = any(3) ? 640 : any(200), q[6][3] = {{x, 0, -1}, {x + w, 0, -1}, {x, 480, -1}, {x + w, 480, -1}, {x, 0, -1}, {x + w, 480, -1}};
        memcpy(p.vb.add(sizeof q), q, sizeof q);
        for (u32 i = 0; i < d.ib_count; i++) *p.ib.add(1) = i % 6;
        p.ops.push_back({Op::DRAW, (u32)p.draws.size()}), p.draws.push_back(d);
    }
}
int main() {
    memset(&now, 0, sizeof now), memset(&told, 0, sizeof told);
    for (u32 k = 0; k < 3; k++) now.mtx[k][k] = 1;
    now.mtx[2][3] = -5;
    now.view[0] = 1, now.view[1] = -1;
    Wide a, b;
    Uniforms at_a{}, at_b{};
    u32 wrong = 0, draws = 0, altered = 0, own = 0;
    for (u32 n = 0; n < 40000; n++) {
        Packet p, q;
        const std::mt19937 r = rnd; const Uniforms was = now, said = told;
        fill(p), rnd = r, now = was, told = said, fill(q);
        a.on = b.on = n / 500 % 5 != 4;
        const bool plain = n % 7 == 0;  // (now and then both whole, as with pictures in between)
        p.whole();
        if (plain) q.whole();
        const u32 before = q.changes.from.size();
        a.before(p), b.before(q);
        own += q.changes.from.size() - before;
        for (size_t k = 0; k < p.draws.size(); k++) {
            const Draw &x = p.draws[k], &y = q.draws[k];
            if (x.uniforms >= 0) at_a = p.uniforms[x.uniforms];
            if (y.uniforms >= 0) {
                if (!q.uniforms.empty()) at_b = q.uniforms[y.uniforms];
                else q.changes.each(y.uniforms, [&](u32 at, u32 n, const u8 *v) { memcpy((u8 *)&at_b + at, v, n); });
            }
            draws++;
            if (memcmp(&at_a, &at_b, sizeof at_a) || memcmp(x.scissor, y.scissor, sizeof x.scissor)) wrong++;
        }
    }
    altered = b.widened;
    printf("%u draws, %u of scenes made wider, %u told apart: %u wrong\n", draws, altered, own, wrong);
    return wrong || !altered || !own;
}
