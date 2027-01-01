// between.cpp: pictures in between (src/gx/between.h), with packets made here: what's painted, and what's shown in which field.
// g++ -std=c++20 tests/between.cpp and all of the PC build's objects but its main (tests/run.sh's folder has them)
#include "../src/gx/between.h"
void log_line(const char *, ...) {}
void code_flush(Code &, u32, u32) {}
void plat_window() {}
u8 *plat_memory() { return nullptr; }
void plat_worker_starts() {}
void plat_reader_starts() {}
void plat_joy_starts() {}
void plat_share_starts() {}
void plat_link_starts(bool) {}
void plat_pause() {}
void plat_code_memory(Code &) {}

static int right, wrong;
static void is(bool ok, const char *what) { ok ? right++ : (wrong++, printf("WRONG: %s\n", what)); }
static Uniforms at(float x, float turn = 0) {
    Uniforms u{};
    u.proj[3][2] = -1;
    float (*m)[4] = u.mtx;
    m[0][0] = m[1][1] = std::cos(turn), m[0][1] = -std::sin(turn), m[1][0] = std::sin(turn), m[2][2] = 1, m[0][3] = x, m[2][3] = -100;
    return u;
}
static bool by_changes;  // the packets have what changes of the uniforms from one draw to the next, as they come from the program's own, or each whole
struct Thing { float x, turn; u32 texture; bool flat = false; };
static std::unique_ptr<Packet> picture(u32 to, const std::vector<Thing> &things, bool cleared = true) {
    auto p = std::make_unique<Packet>();
    p->keys.push_back({1, {7}});
    Uniforms told;
    for (const Thing &t : things) {
        p->ops.push_back({Op::BIND, (u32)p->binds.size()}), p->binds.push_back({0, t.texture, 0, 0, false, false});
        Draw d{};
        d.mask = V_POS, d.vb = p->vb.size(), d.ib = p->ib.size(), d.vb_size = 36, d.ib_count = 3, d.key[0] = p->draws.empty() ? 0 : -1, d.key[1] = -1, d.uniforms = p->draws.size();
        memset(p->vb.add(36), 0, 36), memset(p->ib.add(3), 0, 6);
        Uniforms u = at(t.x, t.turn);
        u.proj[3][3] = t.flat, by_changes ? p->changes.add(u, told, ~0ull, Gx::OF_UNIFORMS) : p->uniforms.push_back(u);
        p->ops.push_back({Op::DRAW, (u32)p->draws.size()}), p->draws.push_back(d);
    }
    Copied c{};
    c.to = to, c.clear = c.clear_depth = cleared, c.shown = true;
    p->ops.push_back({Op::COPY, 0}), p->copies.push_back(c);
    return p;
}
static std::unique_ptr<Packet> show(u32 addr) {
    auto p = std::make_unique<Packet>();
    p->ops.push_back({Op::SHOW, 0}), p->shown.push_back({.addr = addr, .copy = true});
    return p;
}
struct Run {
    Between b;
    std::vector<float> painted;  // where the things of the last picture in between were
    std::vector<Uniforms> sets;
    void draw(std::unique_ptr<Packet> p) {
        b.before(*p), painted.clear(), sets.clear();
        b.after(std::move(p), [&](const Packet &q) {
            for (const Draw &d : q.draws) {
                if (d.uniforms >= 0) {
                    sets.push_back(sets.empty() ? Uniforms{} : sets.back());
                    if (!by_changes) sets.back() = q.uniforms[d.uniforms];
                    else q.changes.each(d.uniforms, [&](u32 at, u32 n, const u8 *x) { memcpy((u8 *)&sets.back() + at, x, n); });
                }
                painted.push_back(sets.back().mtx[0][3]);
            }
        });
    }
    u32 field(u32 addr) { auto p = show(addr); b.before(*p); const u32 a = p->shown[0].addr; b.after(std::move(p), [](const Packet &) {}); return a; }
};
constexpr u32 A = 0x1000, B = 0x2000;
static void all() {
    {   // at thirty a second: once the pace is known, the one in between and then the picture
        Run r;
        u32 twins = 0;
        for (u32 n = 0; n < 20; n++) {
            const u32 to = n & 1 ? B : A;
            r.draw(picture(to, {{10.0f * n, 0, 1}, {5, 0, 2}}));
            const u32 first = r.field(to), second = r.field(to);
            is(second == to, "the second field is the picture itself");
            if (first != to) twins++, is(first >= Between::TWIN && r.painted.size() == 2 && std::fabs(r.painted[0] - (10.0f * n - 5)) < 1e-3f && r.painted[1] == 5, "halfway, and what's still stays");
            if (n > 9) is(first != to, "there's one for each");
        }
        is(twins >= 10, "they began");
    }
    {   // at sixty there's none
        Run r;
        for (u32 n = 0; n < 20; n++) { const u32 to = n & 1 ? B : A; r.draw(picture(to, {{10.0f * n, 0, 1}})); is(r.field(to) == to, "none at sixty"); }
    }
    {   // a program that's a picture ahead of what's shown
        Run r;
        u32 twins = 0;
        r.draw(picture(A, {{0, 0, 1}}));
        for (u32 n = 1; n < 20; n++) {
            r.draw(picture(n & 1 ? B : A, {{10.0f * n, 0, 1}}));
            const u32 is_shown = n & 1 ? A : B;
            twins += r.field(is_shown) != is_shown, is(r.field(is_shown) == is_shown, "ahead: the second field is the picture itself");
        }
        is(twins >= 10, "ahead: they're kept until they're shown");
    }
    {   // turns, another order, what goes too far, and pictures that aren't cleared
        Run r;
        r.b.always = true;
        r.draw(picture(A, {{0, 0, 1}, {20, 0, 3}, {30, 0, 3}, {40, 0, 3}}));
        r.draw(picture(B, {{0, 0.8f, 1}, {40, 0, 3}, {20, 0, 3}, {30, 0, 3}}));
        is(r.painted.size() == 4 && r.painted[1] == 40 && r.painted[2] == 20 && r.painted[3] == 30, "drawn in another order, nothing moves");
        is(!r.sets.empty() && std::fabs(r.sets[0].mtx[0][0] - std::cos(0.4f)) < 1e-3f && std::fabs(r.sets[0].mtx[1][0] - std::sin(0.4f)) < 1e-3f, "half of a turn, as long as it was");
        r.draw(picture(A, {{0, 0.8f, 1}, {900, 0, 3}, {20, 0, 3}, {30, 0, 3}}));
        is(r.painted.size() == 4 && r.painted[1] == 900, "what went too far is where it is now");
        r.draw(picture(B, {{0, 2.8f, 1}, {900, 0, 3}}));
        is(r.painted.size() != 2 || std::fabs(r.sets[0].mtx[0][0] - std::cos(2.8f)) < 1e-5f, "so does what turned too far");
        r.draw(picture(A, {{0, 0, 1}}, false));
        is(r.painted.empty(), "none for one that isn't cleared");
        r.draw(picture(B, {{0, 0, 1}}));
        is(r.painted.empty(), "nor after it");
        r.draw(picture(A, {{0, 0, 9}, {0, 0, 8}}));
        is(r.painted.empty(), "none when all is new");
    }
    {   // a clock: its digits take each other's places, and don't go there; what does move over the picture is halfway
        Run r;
        r.b.always = true;
        r.draw(picture(A, {{0, 0, 1}, {100, 0, 7, true}, {120, 0, 8, true}, {140, 0, 4, true}, {300, 0, 5, true}}));
        r.draw(picture(B, {{0, 0.4f, 1}, {100, 0, 8, true}, {120, 0, 9, true}, {140, 0, 9, true}, {310, 0, 5, true}}));
        is(r.painted.size() == 5 && r.painted[1] == 100 && r.painted[2] == 120 && r.painted[3] == 140, "a clock's digits stay in their places");
        is(r.painted.size() == 5 && r.painted[4] == 305, "and what's flat and moves is halfway");
    }
}
int main() {
    all(), by_changes = true, all();
    printf("%d of %d right\n", right, right + wrong);
    return wrong != 0;
}
