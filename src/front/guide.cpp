#include "guide.h"

#include <cmath>

using namespace controls;
using namespace ui;
namespace {
constexpr u32 rgb(u32 hex) { return theme::rgb(hex); }
struct V { float x, y; };
// ---- shapes, as how far a point is from their edge: less than 0 inside
float length(float x, float y) { return std::sqrt(x * x + y * y); }
float disc(V p, float x, float y, float r) { return length(p.x - x, p.y - y) - r; }
float bar(V p, float x0, float y0, float x1, float y1, float r) {  // a thick line with round ends
    const float dx = x1 - x0, dy = y1 - y0, n = dx * dx + dy * dy, t = n > 0 ? std::clamp(((p.x - x0) * dx + (p.y - y0) * dy) / n, 0.0f, 1.0f) : 0;
    return length(p.x - x0 - t * dx, p.y - y0 - t * dy) - r;
}
float box(V p, float x, float y, float w, float h, float r) {  // from its middle, half its sides
    const float dx = std::fabs(p.x - x) - w + r, dy = std::fabs(p.y - y) - h + r;
    return length(std::max(dx, 0.0f), std::max(dy, 0.0f)) + std::min(std::max(dx, dy), 0.0f) - r;
}
float cross(V p, float x, float y, float r) { return std::min(box(p, x, y, r, r * 0.36f, r * 0.12f), box(p, x, y, r * 0.36f, r, r * 0.12f)); }
float limb(V p, float x0, float y0, float r0, float x1, float y1, float r1) {  // the same, as thick as r0 where it begins and r1 where it ends
    const float dx = x1 - x0, dy = y1 - y0, t = std::clamp(((p.x - x0) * dx + (p.y - y0) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
    return length(p.x - x0 - t * dx, p.y - y0 - t * dy) - r0 - t * (r1 - r0);
}
float join(float a, float b, float soft) {  // both as one, with the corner between them filled
    const float h = std::max(soft - std::fabs(a - b), 0.0f) / soft;
    return std::min(a, b) - h * h * soft / 4;
}
struct Turned {  // around a point
    float x, y, c, s;
    Turned(float x, float y, float angle) : x(x), y(y), c(std::cos(angle)), s(std::sin(angle)) {}
    V operator()(V p) const { const float dx = p.x - x, dy = p.y - y; return {x + dx * c + dy * s, y - dx * s + dy * c}; }
};
// Where it's drawn: a place, and a size
struct Art {
    Canvas &c;
    float ox, oy, k = 1;
    float relief = 0, deep = 0.5f, alpha = 1;  // how far in from their edge shapes go down, as if there were light from above; how much; and how much they hide what's under
    // from its top to its bottom, one colour to another; edge: a line of another one inside it, as thick
    template <class F> void fill(float x0, float y0, float x1, float y1, F &&far, u32 top, u32 bottom, u32 edge = 0, float thick = 0) {
        const int l = std::max(0, (int)(ox + x0 * k) - 1), r = std::min(Canvas::W - 1, (int)(ox + x1 * k) + 2), t = std::max(0, (int)(oy + y0 * k) - 1), b = std::min(Canvas::H - 1, (int)(oy + y1 * k) + 2);
        const auto line = [&](int j) { return top == bottom ? top : theme::mix(top, bottom, std::clamp((j - t) / (float)std::max(1, b - t), 0.0f, 1.0f)); };
        blocks(l, t, r, b, far, 0.5f, std::max(relief * k, edge ? thick + 0.5f : 0.5f), [&](int i, int j, int w) {  // (all inside it)
            u32 *const to = c.px + j * Canvas::W + i, colour = line(j);
            if (alpha == 1) std::fill_n(to, w, colour);
            else for (int n = 0; n < w; n++) to[n] = Canvas::over(to[n], colour, alpha * 255);
        }, [&](int i, int j) {
            const V at = here(i, j);
            const float own = far(at), d = own * k, in = std::clamp(0.5f - d, 0.0f, 1.0f);
            if (in <= 0) return;
            u32 &to = c.px[j * Canvas::W + i], colour = line(j);
            if (relief > 0 && own > -relief) {
                const float down = 1 + own / relief, lit = -((far(V{at.x + 1, at.y}) - own) * 0.45f + (far(V{at.x, at.y + 1}) - own) * 0.9f) * down * down * deep;
                colour = Canvas::over(colour, lit > 0 ? 0xFFFFFFFF : 0xFF000000, (u32)(std::min(1.0f, std::fabs(lit)) * 255));
            }
            if (const float on = edge ? std::clamp(d + thick + 0.5f, 0.0f, 1.0f) : 0; on > 0) colour = Canvas::over(colour, edge, on * 255);
            to = Canvas::over(to, colour, in * alpha * 255);
        });
    }
    V here(int i, int j) const { return {(i + 0.5f - ox) / k, (j + 0.5f - oy) / k}; }
    // Eight by eight: where a shape's far from any of its edges, what's there needn't be asked of each point. more: how far out of it there's something; less: how far in it isn't all the same
    template <class F, class A, class P> void blocks(int l, int t, int r, int b, F &&far, float more, float less, A &&all, P &&point) const {
        for (int y = t; y <= b; y += 8) for (int x = l; x <= r; x += 8) {
            const int w = std::min(8, r + 1 - x), h = std::min(8, b + 1 - y);
            const float d = far(V{(x + 4 - ox) / k, (y + 4 - oy) / k}) * k;
            if (d > 7.5f + more) continue;
            if (d < -7.5f - less) for (int j = y; j < y + h; j++) all(x, j, w);
            else for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) point(i, j);
        }
    }
    // what a shape hides of the light, under it
    template <class F> void shade(float x0, float y0, float x1, float y1, F &&far, float soft, float much) {
        const int l = std::max(0, (int)(ox + (x0 - soft) * k)), r = std::min(Canvas::W - 1, (int)(ox + (x1 + soft) * k)), t = std::max(0, (int)(oy + (y0 - soft) * k)), b = std::min(Canvas::H - 1, (int)(oy + (y1 + soft) * k));
        const auto dim = [&](int i, int j, float on) { c.px[j * Canvas::W + i] = Canvas::over(c.px[j * Canvas::W + i], 0xFF000000, (u32)(on * on * (3 - 2 * on) * much * 255)); };
        blocks(l, t, r, b, far, soft * k, soft * k, [&](int i, int j, int w) { for (int n = 0; n < w; n++) dim(i + n, j, 1); }, [&](int i, int j) {
            if (const float on = std::clamp(0.5f - far(here(i, j)) / (2 * soft), 0.0f, 1.0f); on > 0) dim(i, j, on);
        });
    }
    void hole(float x, float y, float r) { shade(x - r, y - r, x + r, y + r, [=](V p) { return ::disc(p, x, y + 1.5f, r); }, 3, 0.3f); }  // around a button
    void disc(float x, float y, float r, u32 top, u32 bottom, u32 edge = 0, float thick = 1.5f) { fill(x - r, y - r, x + r, y + r, [=](V p) { return ::disc(p, x, y, r); }, top, bottom, edge, thick); }
    void box(float x, float y, float w, float h, float r, u32 top, u32 bottom, u32 edge = 0, float thick = 1.5f) { fill(x - w, y - h, x + w, y + h, [=](V p) { return ::box(p, x, y, w, h, r); }, top, bottom, edge, thick); }
    void bar(float x0, float y0, float x1, float y1, float r, u32 top, u32 bottom, u32 edge = 0, float thick = 1.5f) {
        fill(std::min(x0, x1) - r, std::min(y0, y1) - r, std::max(x0, x1) + r, std::max(y0, y1) + r, [=](V p) { return ::bar(p, x0, y0, x1, y1, r); }, top, bottom, edge, thick);
    }
    void ring(float x, float y, float r, float thick, u32 colour) { fill(x - r, y - r, x + r, y + r, [=](V p) { return std::fabs(::disc(p, x, y, r - thick / 2)) - thick / 2; }, colour, colour); }
    // a part of a circle, from one angle to another (from the right, clockwise), and the point of an arrow at its end
    void arc(float x, float y, float r, float from, float to, float thick, u32 colour, bool arrow = true) {
        const float half = std::fabs(to - from) / 2, c = std::cos(half), s = std::sin(half);  // (less than half a circle)
        fill(x - r - 9, y - r - 9, x + r + 9, y + r + 9, [=, turned = Turned(x, y, (from + to) / 2)](V p) {
            const V q = turned(p);
            return std::max(std::fabs(length(q.x - x, q.y - y) - r) - thick / 2, std::fabs(q.y - y) * c - (q.x - x) * s);
        }, colour, colour);
        if (!arrow) return;
        const float way = to > from ? 1.5708f : -1.5708f, ex = x + r * std::cos(to), ey = y + r * std::sin(to);
        point(ex, ey, to + way, thick * 2.4f, colour);
    }
    void point(float x, float y, float angle, float size, u32 colour) {  // an arrow's, going that way
        const float a = std::cos(angle) * size, b = std::sin(angle) * size;
        this->c.tri(ox + (x + a) * k, oy + (y + b) * k, ox + (x - b * 0.8f) * k, oy + (y + a * 0.8f) * k, ox + (x + b * 0.8f) * k, oy + (y - a * 0.8f) * k, colour);
    }
};
// The font's letters at any size, `side` points each, from their left top
void letters(Canvas &c, float x, float y, const std::string &s, float side, u32 colour) {
    if (!g_font) return;
    for (size_t n = 0; n < s.size(); n++) {
        const u16 *const g = g_font + 16 * (u8)s[n];
        const float at = x + n * side;
        constexpr int MOST = 64;
        const int x0 = std::max(0, (int)at), y0 = std::max(0, (int)y), w = std::min({MOST, Canvas::W - x0, (int)(at + side) + 1 - x0}), h = std::min({MOST, Canvas::H - y0, (int)(y + side) + 1 - y0});
        s8 u[MOST * 4], v[MOST * 4];  // (four by four in each point: the letter's own column and row of each)
        const auto own = [&](float to) { const float f = to * 16 / side; return f >= 0 && f < 16 ? (s8)f : (s8)-1; };
        for (int i = 0; i < w * 4; i++) u[i] = own(x0 + (i + 0.5f) / 4 - at);
        for (int j = 0; j < h * 4; j++) v[j] = own(y0 + (j + 0.5f) / 4 - y);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            u32 in = 0;
            for (int q = 0; q < 16; q++) if (const int a = u[i * 4 + q % 4], b = v[j * 4 + q / 4]; a >= 0 && b >= 0) in += g[b] >> (15 - a) & 1;
            if (u32 &to = c.px[(y0 + j) * Canvas::W + x0 + i]; in) to = Canvas::over(to, colour, in * 255 / 16);
        }
    }
}
void middle(Canvas &c, float x, float y, const std::string &s, float side, u32 colour) { letters(c, x - s.size() * side / 2, y - side / 2, s, side, colour); }

// ---- the programs' controllers: where each button is, from their middle, how large, and on which side it's told of
// key: as the settings' file has it; "pad": its cross, "s0" and "s1": its sticks. turn: where its line leaves the level its words are at: NEAR, by itself
constexpr float NEAR = 999, NOWHERE = -999;
struct Spot { const char *key; int side; float x, y, r, turn = NEAR; };
struct Look { float half, top, bottom, tall; std::vector<Spot> spots; float lift = 0; };  // half: from its middle to where the lines turn; tall: its height with what's over it; lift: how much lower the words of its left are, in lines of them
const Look &look(Kind k) {
    static const Look
        gamecube{268, -150, 178, 340, {{"l", 0, -160, -131, 17}, {"l-half", 0, NOWHERE, 0, 0}, {"start", 0, 0, -30, 12, 0}, {"s0", 0, -150, -35, 34}, {"pad", 0, -72, 54, 28}, {"mic", 0, NOWHERE, 0, 0},
            {"r", 1, 160, -131, 17}, {"r-half", 1, NOWHERE, 0, 0}, {"z", 1, 174, -103, 12}, {"y", 1, 144, -80, 13}, {"x", 1, 194, -42, 13}, {"a", 1, 150, -32, 26}, {"b", 1, 108, -4, 16}, {"s1", 1, 72, 54, 26}}, -1},
        nunchuk{205, -180, 180, 366, {{"z", 0, -110, -152, 14}, {"c", 0, -110, -126, 11}, {"s0", 0, -110, -78, 23}, {"minus", 0, 66, -14, 10, 0},
            {"pad", 1, 92, -122, 25}, {"b", 1, 134, -78, 15}, {"a", 1, 92, -62, 17}, {"plus", 1, 118, -14, 10}, {"home", 1, 92, -14, 10, 150}, {"one", 1, 92, 86, 13}, {"two", 1, 92, 121, 13}}},
        remote{120, -180, 180, 366, {{"pad", 0, 0, -122, 25}, {"a", 0, 0, -62, 17}, {"minus", 0, -26, -14, 10}, {"one", 0, 0, 86, 13},
            {"b", 1, 42, -78, 15}, {"plus", 1, 26, -14, 10}, {"home", 1, 0, -14, 10, 60}, {"two", 1, 0, 121, 13}}},
        sideways{205, -78, 78, 200, {{"a", 0, -62, 0, 17, -62}, {"pad", 0, -122, 0, 25}, {"b", 0, -78, 42, 15, -104}, {"minus", 0, -14, 26, 10, -14},
            {"plus", 1, -14, -26, 10, -14}, {"home", 1, -14, 0, 10, 40}, {"two", 1, 121, 0, 13}, {"one", 1, 86, 0, 13, 86}}},
        classic{232, -140, 140, 300, {{"zl", 0, -140, -131, 14}, {"l", 0, -140, -105, 14}, {"pad", 0, -135, -25, 28}, {"s0", 0, -62, 36, 26}, {"minus", 0, -26, -30, 10, -26}, {"home", 0, 0, -30, 10, 0},
            {"zr", 1, 140, -131, 14}, {"r", 1, 140, -105, 14}, {"x", 1, 135, -55, 14}, {"a", 1, 165, -25, 14}, {"y", 1, 105, -25, 14}, {"b", 1, 135, 5, 14}, {"s1", 1, 62, 36, 26}, {"plus", 1, 26, -30, 10, 26}}},
        pro{250, -150, 150, 320, {{"zl", 0, -140, -146, 14}, {"l", 0, -140, -120, 14}, {"s0", 0, -152, -42, 28}, {"pad", 0, -92, 32, 26}, {"minus", 0, -40, -45, 9, -40},
            {"zr", 1, 140, -146, 14}, {"r", 1, 140, -120, 14}, {"s1", 1, 152, -42, 28}, {"x", 1, 95, 4, 14}, {"a", 1, 124, 33, 14}, {"y", 1, 66, 33, 14}, {"b", 1, 95, 62, 14}, {"plus", 1, 40, -45, 9, 40}}},
        gamepad{262, -182, 114, 318, {{"zl", 0, -190, -170, 14}, {"l", 0, -190, -144, 14}, {"s0", 0, -200, -66, 25}, {"pad", 0, -200, 10, 26},
            {"zr", 1, 190, -170, 14}, {"r", 1, 190, -144, 14}, {"s1", 1, 200, -66, 25}, {"x", 1, 200, -14, 13}, {"a", 1, 227, 12, 13}, {"y", 1, 173, 12, 13}, {"b", 1, 200, 38, 13}, {"plus", 1, 168, 68, 9}, {"minus", 1, 168, 92, 9}}},
        n64{252, -130, 196, 346, {{"l", 0, -150, -104, 15}, {"z", 0, 0, 6, 0, -40}, {"start", 0, 0, -42, 12, 0}, {"pad", 0, -152, -34, 29}, {"s0", 0, 0, 52, 27, -60},
            {"r", 1, 150, -104, 15}, {"c-up", 1, 166, -70, 11, 166}, {"c-right", 1, 192, -44, 11}, {"c-left", 1, 140, -44, 11, 150}, {"c-down", 1, 166, -18, 11, 196}, {"b", 1, 92, -14, 16, 104}, {"a", 1, 122, 16, 16, 138}}},
        advance{236, -130, 118, 260, {{"l", 0, -165, -104, 15}, {"pad", 0, -160, -10, 28}, {"select", 0, -160, 50, 9}, {"start", 0, -160, 74, 9},
            {"r", 1, 165, -104, 15}, {"a", 1, 182, -26, 17}, {"b", 1, 144, -4, 17}, {"next", 1, NOWHERE, 0, 0}}}, none{};
    switch (k) {
        case GAMECUBE: return gamecube;
        case NUNCHUK: return nunchuk;
        case REMOTE: return remote;
        case SIDEWAYS: return sideways;
        case CLASSIC: return classic;
        case PRO: return pro;
        case N64: return n64;
        case GAMEPAD: return gamepad;
        case ADVANCE: return advance;
        default: return none;
    }
}
constexpr u32 WHITE = rgb(0xFFFFFF), INK = rgb(0x23262F), PALE = rgb(0xF7F8FB), PALE_LOW = rgb(0xDDE1EA), PALE_EDGE = rgb(0xAEB6C4), COAL = rgb(0x3A3D47), COAL_LOW = rgb(0x24262D), COAL_EDGE = rgb(0x5C606C),
    VIOLET = rgb(0x6C64B8), VIOLET_LOW = rgb(0x4A4391), VIOLET_EDGE = rgb(0x3A3478), STEEL = rgb(0xD3D7E0), STEEL_LOW = rgb(0xAAB0BD), STEEL_EDGE = rgb(0x7C8391);
bool coal(Kind k) { return k == PRO || k == GAMEPAD; }
// One of them, with its shadow, and its sides of another colour: where to hold it
template <class F> void moulded(Art &a, float x0, float y0, float x1, float y1, F &&far, u32 top, u32 low, u32 edge, float round, float sides = 0, u32 side_top = 0, u32 side_low = 0) {
    a.shade(x0, y0, x1, y1, [&](V p) { return far(V{p.x, p.y - 9}); }, 12, 0.32f);
    a.relief = round, a.deep = 0.42f, a.fill(x0, y0, x1, y1, far, top, low, edge, 1.5f);
    if (sides > 0) {
        const auto out = [&](V p) { return std::max(far(p) + 1.5f, sides - length(std::fabs(p.x) - 40, (p.y + 26) * 0.86f)); };
        a.deep = 0.3f, a.fill(x0, y0, x0 + (x1 - x0) * 0.3f, y1, out, side_top, side_low), a.fill(x1 - (x1 - x0) * 0.3f, y0, x1, y1, out, side_top, side_low);
        a.relief = 0;
        for (int j = 0; j < 9; j++) for (int i = 0; i < 4; i++) for (int side : {-1, 1}) {  // (rough, for the fingers)
            const V p{(x1 - 14 - 11 * i - (j & 1) * 5.5f), y0 + (y1 - y0) * 0.36f + 11 * j};
            if (out(p) < -7) a.alpha = 0.28f, a.disc(side * p.x, p.y, 2.3f, 0xFF000000, 0xFF000000), a.alpha = 1;
        }
    }
    a.relief = 0;
}
void body(Art &a, Kind k) {
    const auto screen = [&](float x, float y, float w, float h) { a.box(x, y, w + 9, h + 9, 10, INK, INK), a.box(x, y, w, h, 3, rgb(0x5F7F96), rgb(0x2F465A)); };
    const auto remote = [&](float x) {
        a.box(x + 36, -78, 14, 24, 9, STEEL, STEEL_LOW, STEEL_EDGE);  // (B's, behind)
        moulded(a, x - 40, -180, x + 40, 180, [=](V p) { return box(p, x, 0, 40, 180, 15); }, PALE, PALE_LOW, PALE_EDGE, 11);
        for (int j = 0; j < 3; j++) for (int i = 0; i < 5; i++) a.disc(x - 12 + 6 * i, 28 + 7 * j, 1.8f, PALE_EDGE, PALE_EDGE);
        for (int i = 0; i < 4; i++) a.box(x - 15 + 10 * i, 156, 3, 3, 1, i ? PALE_EDGE : rgb(0x49A8E8), i ? PALE_EDGE : rgb(0x49A8E8));
        a.disc(x - 24, -160, 5, rgb(0xD84848), rgb(0xD84848));
    };
    switch (k) {
        case GAMECUBE:
            moulded(a, -262, -132, 262, 182, [](V p) {
                p.x = std::fabs(p.x);  // (its left is as its right)
                return join(join(disc(p, 150, -30, 92), limb(p, 186, 10, 62, 222, 146, 30), 40), box(p, 0, -5, 175, 107, 42), 34);
            }, rgb(0x7A72C6), rgb(0x514A9C), VIOLET_EDGE, 20, 172, rgb(0x4F4893), rgb(0x332E6B));
            // (what its stick and its large button stand on)
            for (float x : {-150.0f, 150.0f}) a.relief = 9, a.deep = -0.3f, a.disc(x, -34, x < 0 ? 50 : 40, rgb(0x6C64B8), rgb(0x5C54AA)), a.relief = 0;
            break;
        case NUNCHUK: {
            // (their cable, under both)
            V was{-110, 84};
            for (int i = 1; i <= 24; i++) {
                const float t = i / 24.0f, u = 1 - t;
                const V to{u * u * u * -110 + 3 * u * u * t * -112 + 3 * u * t * t * 40 + t * t * t * 92, u * u * u * 84 + 3 * u * u * t * 215 + 3 * u * t * t * 200 + t * t * t * 178};
                a.c.stroke(a.ox + was.x * a.k, a.oy + was.y * a.k, a.ox + to.x * a.k, a.oy + to.y * a.k, 5 * a.k, PALE_EDGE), was = to;
            }
            a.box(-110, -138, 24, 30, 11, STEEL, STEEL_LOW, STEEL_EDGE);  // (C and Z are at its front)
            moulded(a, -160, -124, -60, 92, [](V p) { return join(disc(p, -110, -74, 44), limb(p, -110, -30, 27, -110, 64, 22), 40); }, PALE, PALE_LOW, PALE_EDGE, 14);
            remote(92);
            break;
        }
        case REMOTE: remote(0); break;
        case SIDEWAYS:
            a.box(-78, 36, 24, 14, 9, STEEL, STEEL_LOW, STEEL_EDGE);
            moulded(a, -180, -40, 180, 40, [](V p) { return box(p, 0, 0, 180, 40, 15); }, PALE, PALE_LOW, PALE_EDGE, 11);
            for (int j = 0; j < 5; j++) for (int i = 0; i < 3; i++) a.disc(28 + 7 * i, -12 + 6 * j, 1.8f, PALE_EDGE, PALE_EDGE);
            for (int i = 0; i < 4; i++) a.box(156, 15 - 10 * i, 3, 3, 1, i ? PALE_EDGE : rgb(0x49A8E8), i ? PALE_EDGE : rgb(0x49A8E8));
            a.disc(-160, 24, 5, rgb(0xD84848), rgb(0xD84848));
            break;
        case CLASSIC:
            moulded(a, -222, -92, 222, 142, [](V p) { return p.x = std::fabs(p.x), join(box(p, 0, 0, 205, 86, 66), limb(p, 158, 20, 48, 184, 108, 27), 36); }, PALE, PALE_LOW, PALE_EDGE, 18, 142, rgb(0xE3E7EF), rgb(0xC3C9D6));
            break;
        case PRO:
            moulded(a, -246, -114, 246, 158, [](V p) { return p.x = std::fabs(p.x), join(join(disc(p, 142, -26, 86), limb(p, 172, 14, 58, 208, 124, 28), 40), box(p, 0, -14, 140, 84, 50), 36); }, rgb(0x474B57), rgb(0x2A2C34), rgb(0x17181D), 20, 164, rgb(0x33363F), rgb(0x1B1D22));
            break;
        case N64:
            // (three to hold it by: the stick is on the one in the middle, and what's called Z behind it)
            moulded(a, -232, -94, 232, 196, [](V p) {
                p.x = std::fabs(p.x);
                return join(join(limb(p, 0, -34, 62, 158, -36, 62), limb(p, 166, -10, 56, 196, 142, 27), 30), limb(p, 0, 10, 56, 0, 160, 27), 34);
            }, rgb(0xB9BDC6), rgb(0x8D929D), rgb(0x666B76), 18, 168, rgb(0xA4A9B3), rgb(0x7C818C));
            a.relief = 9, a.deep = -0.3f, a.disc(0, 52, 42, rgb(0xA0A5AF), rgb(0x8F949F)), a.relief = 0;
            break;
        case GAMEPAD:
            moulded(a, -255, -132, 255, 112, [](V p) { return box(p, 0, -10, 255, 122, 52); }, rgb(0x474B57), rgb(0x2A2C34), rgb(0x17181D), 16), screen(0, -18, 122, 70), a.disc(0, 88, 8, COAL_EDGE, COAL_EDGE);
            break;
        case ADVANCE:
            moulded(a, -230, -96, 230, 118, [](V p) { return p.x = std::fabs(p.x), join(box(p, 0, 2, 200, 92, 40), disc(p, 152, 32, 78), 30); }, rgb(0x7A72C6), rgb(0x514A9C), VIOLET_EDGE, 18, 158, rgb(0x5F57A8), rgb(0x443D86)), screen(0, -4, 100, 67);
            break;
        default:;
    }
}
bool is_wide(Kind k, const std::string &key) { return key == "l" || key == "r" || key == "zl" || key == "zr" || (key == "z" && k == GAMECUBE) || key == "select" || (key == "start" && k == ADVANCE); }
bool behind(const std::string &key) { return key == "l" || key == "r" || key == "zl" || key == "zr"; }  // its body
// One of its buttons
void knob(Art &a, Kind k, const std::string &key, float x, float y, float r, bool socket = false) {
    const bool dark = coal(k), cube = k == GAMECUBE, wii = !cube && !dark && k != ADVANCE;
    const u32 top = dark ? rgb(0x50545F) : cube || k == ADVANCE ? STEEL : WHITE, low = dark ? rgb(0x33363F) : cube || k == ADVANCE ? STEEL_LOW : rgb(0xE6E9F0), edge = dark ? rgb(0x8A8F9C) : cube || k == ADVANCE ? STEEL_EDGE : PALE_EDGE;
    const u32 ink = dark ? WHITE : rgb(0x4B5260);
    const auto say = [&](const char *t, float side, u32 colour) { middle(a.c, a.ox + x * a.k, a.oy + y * a.k, t, side * a.k, colour); };
    const auto pill = [&](const char *t, float w, float h, u32 up, u32 down, u32 line, u32 letter) { a.box(x, y, w, h, h * 0.8f, up, down, line), say(t, h * 1.25f, letter); };
    const bool on_it = !behind(key) && key != "mic" && key != "next" && a.k > 0 && socket;
    const bool yellow = k == N64 && key[0] == 'c' && key.size() > 2;
    if (on_it && key != "pad" && !is_wide(k, key) && !(cube && (key == "x" || key == "y"))) a.hole(x, y, r + 1.5f);
    a.relief = r * 0.3f, a.deep = 0.45f;
    if (key == "pad") {
        if (on_it) a.relief = 6, a.deep = -0.3f, a.disc(x, y, r * 1.38f, cube || k == ADVANCE ? rgb(0x615AAE) : dark ? rgb(0x363943) : rgb(0xE9ECF2), cube || k == ADVANCE ? rgb(0x534C9D) : dark ? rgb(0x2B2D35) : rgb(0xDFE3EB)), a.relief = r * 0.14f, a.deep = 0.5f;
        a.fill(x - r, y - r, x + r, y + r, [=](V p) { return cross(p, x, y, r); }, top, low, edge, 1.5f);
    } else if (key == "s0" || key == "s1") {
        const bool c = cube && key == "s1";
        a.disc(x, y, r, c ? rgb(0xD9A81E) : cube ? rgb(0x8F95A3) : dark ? rgb(0x17181D) : rgb(0xB9C0CC), c ? rgb(0xB88A10) : cube ? rgb(0x777D8B) : dark ? rgb(0x17181D) : rgb(0xA3ABB9), c ? rgb(0x9C740A) : edge);
        a.disc(x, y, r * 0.7f, c ? rgb(0xFFDC5E) : top, c ? rgb(0xEDBB2C) : low, c ? rgb(0xB88A10) : edge);
        if (c) say("C", r * 0.75f, rgb(0x6E5204));
    } else if (key == "home") {
        const u32 blue = rgb(0x2F8FD8);
        a.disc(x, y, r, top, low, edge);
        const float h = r * 0.5f;
        a.c.tri(a.ox + (x - h * 1.3f) * a.k, a.oy + y * a.k, a.ox + x * a.k, a.oy + (y - h * 1.3f) * a.k, a.ox + (x + h * 1.3f) * a.k, a.oy + y * a.k, blue), a.box(x, y + h * 0.5f, h * 0.8f, h * 0.6f, 0.5f, blue, blue);
    } else if (yellow) {
        a.disc(x, y, r, rgb(0xFFDC4E), rgb(0xE9B41C), rgb(0x9C740A));
        const float way = key == "c-up" ? -1.5708f : key == "c-down" ? 1.5708f : key == "c-left" ? 3.1416f : 0;
        a.point(x - std::cos(way) * r * 0.2f, y - std::sin(way) * r * 0.2f, way, r * 0.55f, rgb(0x6E5204));
    } else if (k == N64 && key == "a") a.disc(x, y, r, rgb(0x4C86EE), rgb(0x1F55C4), rgb(0x143A88)), say("A", r * 1.05f, WHITE);
    else if (k == N64 && key == "b") a.disc(x, y, r, rgb(0x35C281), rgb(0x12925A), rgb(0x0B6A40)), say("B", r * 1.05f, WHITE);
    else if (k == N64 && key == "start") a.disc(x, y, r, rgb(0xEE5A5A), rgb(0xC22F2F), rgb(0x8E1E1E));
    else if (cube && key == "a") a.disc(x, y, r, rgb(0x2CC795), rgb(0x0F9A6C), rgb(0x0A7350)), say("A", r * 0.95f, WHITE);
    else if (cube && key == "b") a.disc(x, y, r, rgb(0xEE5A5A), rgb(0xC22F2F), rgb(0x8E1E1E)), say("B", r * 1.05f, WHITE);
    else if (cube && key == "x") a.bar(x - 3, y - r * 1.1f, x + 4, y + r * 1.1f, r * 0.85f, top, low, edge), say("X", r * 1.1f, ink);
    else if (cube && key == "y") a.bar(x - r * 1.2f, y + 3, x + r * 1.2f, y - 4, r * 0.85f, top, low, edge), say("Y", r * 1.1f, ink);
    else if (cube && key == "z") pill("Z", r * 2.3f, r * 0.75f, rgb(0x8C79F0), rgb(0x5F4BC8), rgb(0x3D2D95), WHITE);
    else if (key == "start" && cube) a.disc(x, y, r, top, low, edge), a.point(x - r * 0.15f, y, 0, r * 0.5f, ink);
    else if (key == "start" || key == "select") pill(key == "start" ? "START" : "SEL", r * (key == "start" ? 3.3f : 2.3f), r * 0.95f, top, low, edge, ink);
    else if (key == "mic") {
        a.box(x, y - r * 0.25f, r * 0.42f, r * 0.7f, r * 0.42f, top, low, edge), a.arc(x, y - r * 0.05f, r * 0.72f, 0.1f, 3.04f, r * 0.16f, edge, false), a.bar(x, y + r * 0.7f, x, y + r * 0.95f, r * 0.08f, edge, edge);
    } else if (key == "next") a.box(x, y, r, r * 0.7f, r * 0.2f, top, low, edge), a.point(x - r * 0.2f, y, 0, r * 0.5f, ink);
    else if (key == "l" || key == "r" || key == "zl" || key == "zr" || key == "z") {
        std::string t = key;
        for (char &c : t) c -= 32;
        pill(t.c_str(), r * (key.size() > 1 || key != "z" ? 2.4f : 1.3f), r * 0.82f, top, low, edge, ink);
    } else {
        const std::string t = key == "one" ? "1" : key == "two" ? "2" : key == "plus" ? "+" : key == "minus" ? "-" : std::string(1, key[0] - 32);
        const bool gba = k == ADVANCE;
        if (wii && key == "b" && k != CLASSIC) a.box(x, y, r * 0.8f, r, r * 0.4f, top, low, edge);
        else a.disc(x, y, r, gba ? rgb(0x8E86D8) : top, gba ? rgb(0x635AB2) : low, gba ? VIOLET_EDGE : edge);
        say(t.c_str(), r * (key == "one" || key == "two" ? 1.15f : 1.2f), gba ? WHITE : ink);
    }
    a.relief = 0;
}

// ---- the pictures of what's done by moving it. t: seconds
enum { M_SHAKE, M_POINT, M_SWING, M_STAND, M_PUSH, M_TILT, M_SHAKE_NUNCHUK, M_TOUCH, M_BLOW, M_MOVE };
constexpr int PIC_W = 112, PIC_H = 84;
void small_remote(Art &a, float x, float y, float angle, float size = 1) {
    const Turned at(x, y, angle);
    const float r = 36 * size;
    a.fill(x - r, y - r, x + r, y + r, [=](V p) { return box(at(p), x, y, 9 * size, 33 * size, 5 * size); }, PALE, PALE_LOW, STEEL_EDGE, 1.5f);
    a.fill(x - r, y - r, x + r, y + r, [=](V p) { return cross(at(p), x, y - 21 * size, 5.5f * size); }, INK, INK);
    a.fill(x - r, y - r, x + r, y + r, [=](V p) { return disc(at(p), x, y - 8 * size, 3.6f * size); }, rgb(0x49A8E8), rgb(0x49A8E8));
    a.fill(x - r, y - r, x + r, y + r, [=](V p) { return disc(at(p), x, y + 16 * size, 2.4f * size); }, PALE_EDGE, PALE_EDGE);
}
void movement(Canvas &c, int which, int x, int y, float t) {
    Art a{c, (float)x + PIC_W / 2, (float)y + PIC_H / 2};
    const float wave = std::sin(t * 6.2832f), slow = std::sin(t * 2.2f), quick = std::sin(t * 6.2832f * 2.6f);
    const u32 mark = S_HI;
    const auto shaking = [&] {
        for (int side : {-1, 1}) for (int n = 0; n < 2; n++) a.arc(side * (18 + 9 * n), 0, 16 + 4 * n, side < 0 ? 3.1416f - 0.6f : -0.6f, side < 0 ? 3.1416f + 0.6f : 0.6f, 3, mark, false);
    };
    switch (which) {
        case M_SHAKE: shaking(), small_remote(a, quick * 6, 0, quick * 0.12f); break;
        case M_SHAKE_NUNCHUK: {
            shaking();
            const float s = quick * 6;
            a.box(s, -24, 7, 9, 4, STEEL, STEEL_LOW, STEEL_EDGE);
            a.fill(s - 18, -26, s + 18, 32, [=](V p) { return join(disc(p, s, -8, 14), bar(p, s, 4, s, 22, 8), 12); }, PALE, PALE_LOW, STEEL_EDGE, 1.5f), a.disc(s, -9, 6.5f, STEEL, STEEL_LOW, STEEL_EDGE);
            break;
        }
        case M_POINT: {
            const float px = std::cos(t * 1.7f) * 30, py = -22 + std::sin(t * 1.7f) * 9;
            a.box(0, -21, 50, 20, 4, INK, INK), a.box(0, -21, 46, 16, 2, rgb(0x5F7F96), rgb(0x2F465A));
            a.disc(px, py, 5, mark, mark, WHITE, 1.5f);
            small_remote(a, px * 0.25f, 24, std::atan2(px * 0.75f, 46.0f), 0.55f);
            break;
        }
        case M_SWING: a.arc(0, 34, 58, -2.35f, -0.79f, 3.5f, mark), small_remote(a, slow * 26, 6 + slow * slow * 7, slow * 0.75f, 0.85f); break;
        case M_TILT:
            a.arc(0, 4, 40, -2.45f, -1.85f, 3.5f, mark, false), a.point(-31, -21, 2.45f, 8, mark), a.arc(0, 4, 40, -1.3f, -0.7f, 3.5f, mark), small_remote(a, 0, 8, -1.5708f + slow * 0.45f, 1);
            break;
        case M_STAND: {
            const float up = std::clamp(0.5f + slow, 0.0f, 1.0f);
            a.bar(38, 26, 38, -16, 1.8f, mark, mark), a.point(38, -20, -1.5708f, 9, mark), small_remote(a, -6, 2, 1.5708f * (1 - up), 0.95f);
            break;
        }
        case M_PUSH: a.box(0, -36, 34, 4, 2, INK, INK), small_remote(a, 0, 8 + slow * 11, 0, 0.8f), a.bar(32, -10, 32, 24, 1.8f, mark, mark), a.point(32, -14, -1.5708f, 8, mark), a.point(32, 28, 1.5708f, 8, mark); break;
        case M_TOUCH: case M_MOVE: {
            const Turned at(0, 0, which == M_MOVE ? slow * 0.25f : 0);
            a.fill(-54, -40, 54, 40, [=](V p) { return box(at(p), 0, 0, 46, 24, 11); }, COAL, COAL_LOW, COAL_EDGE, 1.5f);
            a.fill(-54, -40, 54, 40, [=](V p) { return box(at(p), 0, -2, 25, 15, 2); }, rgb(0x5F7F96), rgb(0x2F465A));
            if (which == M_TOUCH) a.ring(6, 0, 4 + 9 * (t - std::floor(t)), 2.5f, mark), a.disc(6, 0, 4, WHITE, WHITE);
            else a.arc(0, 0, 50, -0.5f, 0.5f, 3.5f, mark);
            break;
        }
        case M_BLOW:
            knob(a, PRO, "mic", 24, 0, 30);
            for (int n = 0; n < 3; n++) { const float dx = 4 * wave; a.bar(-44 + dx, -14 + 14 * n, -8 + dx, -14 + 14 * n, 2, mark, mark), a.point(-6 + dx, -14 + 14 * n, 0, 7, mark); }
            break;
    }
}
constexpr int WIDE = 292, FIRST_X = 40, SECOND_X = 1280 - FIRST_X - WIDE, TOP = 100, STRIP = 494, STRIP_H = 164, END = 660;
constexpr float SMALL = 14;
constexpr u32 k_ways[2] = {LS_UP | LS_DOWN | LS_LEFT | LS_RIGHT, RS_UP | RS_DOWN | RS_LEFT | RS_RIGHT};
}  // namespace

// ---- the player's own buttons
// What's asked for by its place is another button on a Joy-Con by itself, and the other one's if they've changed hands
u32 Guide::theirs(u32 b) const {
    const u32 mine = b & ~(CLICK | CLICK_2);
    switch (holder.has) {
        case Holder::LEFT_UP: case Holder::RIGHT_UP: return mine & (A | B | X | Y | R | ZR | MINUS | L3 | PLUS | R3 | k_ways[0] | SHAKE);
        case Holder::LEFT_SIDE: case Holder::RIGHT_SIDE: return mine & (A | B | X | Y | L | R | PLUS | L3 | k_ways[0] | SHAKE);
        case Holder::KEYS: return b & ~TOUCH;
        default: return holder.touches ? mine : mine & ~TOUCH;
    }
}
static u32 swapped(u32 b) {
    static constexpr std::pair<u32, u32> is[] = {{A, RIGHT}, {B, DOWN}, {X, UP}, {Y, LEFT}, {L, R}, {ZL, ZR}, {PLUS, MINUS}, {L3, R3}, {LS_UP, RS_UP}, {LS_DOWN, RS_DOWN}, {LS_LEFT, RS_LEFT}, {LS_RIGHT, RS_RIGHT}};
    for (auto [p, q] : is) if (b == p || b == q) return b == p ? q : p;
    return b;
}
static constexpr u32 KEY = rgb(0x3B3F4A), KEY_LOW = rgb(0x262932), KEY_EDGE = rgb(0x9AA1AF);
static constexpr int KEY_H = 32;
static int key_cap(Canvas *c, int x, int y, const std::string &t) {
    const int w = std::max((int)t.size() * 14 + 18, KEY_H);
    if (c) Art{*c, x + w / 2.0f, (float)y}.box(0, 0, w / 2.0f, 13, 5, KEY, KEY_LOW, KEY_EDGE), middle(*c, x + w / 2.0f, y, t.c_str(), 14, WHITE);
    return w;
}
int Guide::stick(Canvas *c, int x, int y, u32 ways) const {
    if (holder.key) return key_cap(c, x, y, holder.key(ways));
    const bool swap = holder.has == Holder::PAIR && s.left_remote && (is == NUNCHUK || is == REMOTE || is == SIDEWAYS), left = (ways & k_ways[0]) != 0;
    const u32 w = left ? ways >> 16 & 15 : ways >> 20 & 15;
    if (!c) return 42;
    Art a{*c, x + 21.0f, (float)y};
    a.disc(0, 0, 12, KEY, KEY_LOW, KEY_EDGE);
    if (holder.has < Holder::LEFT_SIDE) middle(*c, a.ox, a.oy, left != swap ? "L" : "R", 12, WHITE);
    static constexpr float k_angle[4] = {-1.5708f, 1.5708f, 3.1416f, 0};
    for (u32 k = 0; k < 4; k++) if (w >> k & 1) a.point(std::cos(k_angle[k]) * 15, std::sin(k_angle[k]) * 15, k_angle[k], 5, S_HI);
    return 42;
}
int Guide::glyph(Canvas *c, int x, int y, u32 b) const {
    const auto pill = [&](const char *t) {
        const int w = (int)strlen(t) * 14 + 18;
        if (c) Art{*c, x + w / 2.0f, (float)y}.box(0, 0, w / 2.0f, 13, 8, KEY, KEY_LOW, KEY_EDGE), middle(*c, x + w / 2.0f, y, t, 14, WHITE);
        return w;
    };
    const auto round = [&](const char *t) {
        if (c) Art{*c, x + 16.0f, (float)y}.disc(0, 0, 15, KEY, KEY_LOW, KEY_EDGE), middle(*c, x + 16.0f, y, t, 16, WHITE);
        return KEY_H;
    };
    const auto arrow = [&](float angle) {
        if (c) { Art a{*c, x + 16.0f, (float)y}; a.disc(0, 0, 15, KEY, KEY_LOW, KEY_EDGE), a.point(-std::cos(angle) * 3, -std::sin(angle) * 3, angle, 9, WHITE); }
        return KEY_H;
    };
    const auto pressed = [&](const char *t) {
        if (c) { Art a{*c, x + 18.0f, (float)y}; a.disc(0, 3, 13, KEY, KEY_LOW, KEY_EDGE), middle(*c, a.ox, a.oy + 4, t, 12, WHITE), a.point(0, -14, 1.5708f, 6, S_HI); }
        return 36;
    };
    if (holder.key) return key_cap(c, x, y, holder.key(b));
    if (b & (k_ways[0] | k_ways[1])) return stick(c, x, y, b);
    if (b == TOUCH) return pill("touch");
    if (b == SHAKE) return pill("shake");
    const bool side = holder.has == Holder::LEFT_SIDE || holder.has == Holder::RIGHT_SIDE, l = holder.has == Holder::LEFT_SIDE || holder.has == Holder::LEFT_UP;
    if (side) {
        if (b & (A | B | X | Y)) {  // (by its place, of the four)
            static constexpr V at[4] = {{1, 0}, {0, 1}, {0, -1}, {-1, 0}};
            if (c) for (u32 k = 0; k < 4; k++) { const bool on = b >> k & 1; Art{*c, x + 18.0f, (float)y}.disc(at[k].x * 10, at[k].y * 10, on ? 6.5f : 4.5f, on ? S_HI : KEY, on ? S_HI : KEY_LOW, KEY_EDGE, on ? 1.5f : 1); }
            return 36;
        }
        return b == L ? pill("SL") : b == R ? pill("SR") : b == PLUS ? round(l ? "-" : "+") : pressed("");
    }
    if (holder.has == Holder::LEFT_UP || holder.has == Holder::RIGHT_UP) {
        if (b == R) return pill(l ? "L" : "R");
        if (b == ZR) return pill(l ? "ZL" : "ZR");
        if (b == MINUS) return pill("SL");
        if (b == L3) return pill("SR");
        if (b == PLUS) return round(l ? "-" : "+");
        if (b == R3) return pressed("");
        if (l) return arrow(b == A ? 0 : b == B ? 1.5708f : b == X ? -1.5708f : 3.1416f);
    }
    if (holder.has == Holder::PAIR && s.left_remote && (is == NUNCHUK || is == REMOTE || is == SIDEWAYS)) b = swapped(b);
    switch (b) {
        case A: return round("A");
        case B: return round("B");
        case X: return round("X");
        case Y: return round("Y");
        case PLUS: return round("+");
        case MINUS: return round("-");
        case L: return pill("L");
        case R: return pill("R");
        case ZL: return pill("ZL");
        case ZR: return pill("ZR");
        case L3: return pressed("L");
        case R3: return pressed("R");
        case UP: case DOWN: case LEFT: case RIGHT: {
            if (holder.has == Holder::PAIR || holder.has == Holder::OWN) return arrow(b == RIGHT ? 0 : b == DOWN ? 1.5708f : b == UP ? -1.5708f : 3.1416f);
            if (!c) return 34;
            Art a{*c, x + 17.0f, (float)y};
            a.fill(-14, -14, 14, 14, [](V p) { return cross(p, 0, 0, 14); }, KEY, KEY_LOW, KEY_EDGE, 1.5f);
            const float dx = b == RIGHT ? 9.5f : b == LEFT ? -9.5f : 0, dy = b == DOWN ? 9.5f : b == UP ? -9.5f : 0;
            a.box(dx, dy, 4, 4, 1, S_HI, S_HI);
            return 34;
        }
    }
    return 0;
}
// All of a button's, one after another: whatever goes the four ways of a cross or of a stick is drawn once
int Guide::buttons(Canvas *c, int x, int y, const Card &k) const {
    const int from = x;
    const auto next = [&](int w) { x += w + 6; };
    if (k.key != "pad") {
        for (u32 j = 0; j < 2; j++) if ((k.bits & k_ways[j]) == k_ways[j]) next(stick(c, x, y, k_ways[j]));
        for (u32 j = 0; j < BUTTONS; j++) if (const u32 b = 1u << j; k.bits & b && !((b & k_ways[0] && (k.bits & k_ways[0]) == k_ways[0]) || (b & k_ways[1] && (k.bits & k_ways[1]) == k_ways[1]))) next(glyph(c, x, y, b));
        return x > from ? x - from - 6 : 0;
    }
    u32 way[4];
    std::copy_n(k.way, 4, way);
    const auto all = [&](u32 first) { bool a = true; for (u32 j = 0; j < 4; j++) a &= (way[j] & first << j) != 0; if (a) for (u32 j = 0; j < 4; j++) way[j] &= ~(first << j); return a; };
    if (all(UP)) {
        if (holder.key) next(key_cap(c, x, y, holder.key(UP | DOWN | LEFT | RIGHT)));
        else {
            if (c) { Art a{*c, x + 17.0f, (float)y}; a.fill(-15, -15, 15, 15, [](V p) { return cross(p, 0, 0, 15); }, KEY, KEY_LOW, KEY_EDGE, 1.5f); }
            next(34);
        }
    }
    if (all(LS_UP)) next(stick(c, x, y, k_ways[0]));
    if (all(RS_UP)) next(stick(c, x, y, k_ways[1]));
    static constexpr float k_angle[4] = {-1.5708f, 1.5708f, 3.1416f, 0};
    for (u32 j = 0; j < 4; j++) for (u32 n = 0; n < BUTTONS; n++) if (way[j] >> n & 1) {
        if (c) Art{*c, x + 6.0f, (float)y}.point(-std::cos(k_angle[j]) * 2, -std::sin(k_angle[j]) * 2, k_angle[j], 6, S_DIM);
        x += 14, next(glyph(c, x, y, 1u << n));
    }
    return x > from ? x - from - 6 : 0;
}

std::vector<Guide::Token> Guide::pressed(u32 action) const {
    const u32 one = holder.has == Holder::LEFT_SIDE || holder.has == Holder::RIGHT_SIDE, b = theirs(s.map[is][one][action]);
    std::vector<Token> t;
    for (u32 j = 0; j < BUTTONS; j++) if (b >> j & 1) {
        if (!t.empty()) t.push_back({Token::WORD, "or"});
        t.push_back({Token::BUTTON, "", 1u << j});
    }
    return t;
}
// How each of its movements is made
void Guide::ways() {
    const bool one = holder.has >= Holder::LEFT_SIDE && holder.has <= Holder::RIGHT_UP, pair = holder.has == Holder::PAIR;
    const std::string it = one ? "the Joy-Con" : pair ? s.left_remote ? "the left Joy-Con" : "the right Joy-Con" : holder.has == Holder::OWN ? "the console" : holder.has == Holder::LINKED ? "the other console" : holder.key ? "the mouse" : "the controller";
    const auto words = [](std::vector<Token> &t, const std::string &w, bool either = true) {
        if (either && !t.empty()) t.push_back({Token::WORD, "or"});
        for (size_t at = 0; at < w.size();) { const size_t to = std::min(w.find(' ', at), w.size()); t.push_back({Token::WORD, w.substr(at, to - at)}), at = to + 1; }
    };
    // a stick's, with the button that's held for it, if it has one
    const auto by = [&](std::vector<Token> &t, u32 which, int button, u32 of = 15) {
        const u8 use = s.stick[is][which];
        if (use > 1 || (use == RIGHT_STICK && one)) return;
        std::vector<Token> held = button >= 0 ? pressed(button) : std::vector<Token>{};
        if (button >= 0 && held.empty() && s.map[is][holder.has == Holder::LEFT_SIDE || holder.has == Holder::RIGHT_SIDE][button]) return;
        if (!t.empty()) t.push_back({Token::WORD, "or"});
        if (held.size() > 1) held.resize(1);  // (any of them does)
        if (!held.empty()) t.push_back(held[0]), t.push_back({Token::WORD, "+"});
        t.push_back({Token::STICK, "", of << (use == LEFT_STICK ? 16 : 20)});
    };
    const auto add = [&](int picture, const char *name, std::vector<Token> t, const char *without = "Not set: see Buttons") {
        if (t.empty()) words(t, without, false);
        moves.push_back({picture, name, std::move(t)});
    };
    const bool shaken = s.motion >= 1 && holder.moves, moved = s.motion == 2 && holder.moves;
    std::vector<Token> t;
    const auto shake = [&](const std::string &what) {
        if (!holder.key) return shaken ? words(t, "shake " + what) : void();
        if (s.motion < 1) return;
        if (!t.empty()) t.push_back({Token::WORD, "or"});
        t.push_back({Token::BUTTON, "", SHAKE});
    };
    if (is == GAMEPAD) {
        if (holder.touches) words(t, "touch its picture");
        if (std::vector<Token> held = pressed(P_POINT); !held.empty() && !one) {
            if (!t.empty()) t.push_back({Token::WORD, "or"});
            t.push_back(held[0]), t.push_back({Token::WORD, "+"}), t.push_back({Token::STICK, "", k_ways[1]});
            if (held = pressed(P_TOUCH); !held.empty()) words(t, "and", false), t.push_back(held[0]);
        }
        add(M_TOUCH, "Touch its screen", std::exchange(t, {}));
        if (moved) words(t, "move " + it); else words(t, "Off: see Motion", false);
        add(M_MOVE, "Move it", std::exchange(t, {}));
        t = pressed(P_BLOW), words(t, "blow into the console's microphone");
        return add(M_BLOW, "Blow into it", std::move(t));
    }
    if (is != NUNCHUK && is != REMOTE && is != SIDEWAYS) return;
    enum { SHAKES = 11, MIDDLE, SWING, STANDS, PUSH, SHAKES_NUNCHUK = 16 };  // (the lists of controls.cpp)
    t = pressed(SHAKES);
    shake(it);
    add(M_SHAKE, is == NUNCHUK ? "Shake the Remote" : "Shake", std::exchange(t, {}));
    if (is == NUNCHUK) {
        t = pressed(SHAKES_NUNCHUK);
        shake(pair ? s.left_remote ? "the right Joy-Con" : "the left Joy-Con" : it);
        add(M_SHAKE_NUNCHUK, "Shake the Nunchuk", std::exchange(t, {}));
    }
    if (is == SIDEWAYS) {
        by(t, 0, SWING);
        if (moved) words(t, "lean " + it);
        add(M_TILT, "Tilt it, as a wheel", std::exchange(t, {}));
    }
    by(t, is != REMOTE, -1);
    if (holder.touches) words(t, "touch");
    if (holder.points) words(t, "move " + it);
    if (is == SIDEWAYS && !pressed(MIDDLE).empty()) {
        if (!t.empty()) t.push_back({Token::WORD, "or"});
        t.push_back(pressed(MIDDLE)[0]);
    } else if (std::vector<Token> m = pressed(MIDDLE); !t.empty() && !m.empty()) words(t, "- middle:", false), t.push_back(m[0]);
    add(M_POINT, is == SIDEWAYS ? "Point to the screen" : "Point", std::exchange(t, {}), one && holder.moves ? "Turn Moving points on" : "Not set: see Buttons");
    if (is != SIDEWAYS) {
        by(t, is == NUNCHUK ? 2 : 1, SWING);
        if (moved) words(t, "swing " + it);
        add(M_SWING, is == NUNCHUK ? "Swing the Remote" : "Swing", std::exchange(t, {}));
    }
    if (is != NUNCHUK) {
        t = pressed(STANDS);
        if (moved) words(t, "raise its front");
        add(M_STAND, is == REMOTE ? "Upright" : "Hold it upright", std::exchange(t, {}));
    }
    if (is == REMOTE) by(t, 2, PUSH, 3), add(M_PUSH, "Push", std::exchange(t, {}));
}

Guide::Guide(const Options &o, bool wii, bool cafe, const Holder &h, const std::string &game, bool cartridge)
    : s(o.controls), holder(h), is(cartridge ? s.of_64(h.player) : cafe ? s.of_cafe(h.player) : s.of(h.player, wii)), cafe(cafe), game(plain_name(game, 30)), still(1280 * 720), px(1280 * 720) {
    const Look &l = look(is);
    const Actions a = actions(is);
    const u32 one = holder.has == Holder::LEFT_SIDE || holder.has == Holder::RIGHT_SIDE;
    const auto of = [&](const std::string &key) { for (u32 j = 0; j < a.count; j++) if (key == a.list[j].key) return j; return ~0u; };
    for (const Spot &p : l.spots) {
        Card k;
        k.key = p.key, k.side = p.side, k.px = p.x, k.py = p.y, k.r = p.r;
        if (k.key == "s0" || k.key == "s1") {
            k.action = k.key[1] - '0', k.bits = s.stick[is][k.action] > 1 ? 0 : theirs(k_ways[s.stick[is][k.action]]);
            if (const u32 j = of(k.action ? "r3" : "l3"); j != ~0u) k.bits |= theirs(s.map[is][one][j]);
        }
        else {
            static const char *const k_four[4] = {"up", "down", "left", "right"};
            const bool four = k.key == "pad";
            if ((k.action = of(four ? "up" : k.key)) == ~0u) continue;
            for (u32 j = 0; j < (four ? 4 : 1); j++) k.bits |= k.way[j] = theirs(s.map[is][one][four ? of(k_four[j]) : k.action]);
            // (the yellow ones are a stick's ways as well)
            if (is == N64 && s.stick[is][1] < 2) for (u32 j = 0; j < 4; j++) if (k.key == std::string("c-") + k_four[j]) k.bits |= theirs((s.stick[is][1] ? RS_UP : LS_UP) << j);
        }
        // (what few games have, and only if it has something)
        if ((k.key == "mic" || k.key == "next" || k.key == "l-half" || k.key == "r-half") && (!k.bits || (k.key == "next" && o.plan(wii).mask() == 0))) continue;
        cards.push_back(k);
    }
    ways(), lay(), draw();
}
void Guide::lay() {
    const Look &l = look(is);
    const int bottom = moves.empty() ? END : STRIP - 14, room = bottom - TOP;
    scale = std::min({1.2f, (room - 16) / std::max(1.0f, l.tall), 300 / std::max(1.0f, l.half)});
    ox = 640, oy = TOP + room / 2.0f - (l.top + l.bottom) / 2 * scale;
    for (int side = 0; side < 2; side++) {
        const int n = std::count_if(cards.begin(), cards.end(), [&](const Card &k) { return k.side == side; });
        if (!n) continue;
        const int pitch = std::min(60, room / n);
        int y = std::max(TOP, TOP + (room - pitch * n) / 2 + (side ? 0 : (int)(l.lift * pitch)));
        for (Card &k : cards) if (k.side == side) k.x = side ? SECOND_X : FIRST_X, k.y = y, k.w = WIDE, k.h = pitch - 6, y += pitch;
    }
    const int n = moves.size(), w = n ? (1200 - 12 * (n - 1)) / n : 0;
    for (int j = 0; j < n; j++) moves[j].x = FIRST_X + j * (w + 12), moves[j].y = STRIP;
}
void Guide::line(Canvas &c, const Card &k, float turn, u32 colour) const {
    if (k.px == NOWHERE || !k.r) return;
    const float to = k.side ? 1 : -1, y = k.y + k.h / 2.0f, from = k.side ? k.x : k.x + k.w, x = ox + (turn == NEAR ? to * look(is).half : turn) * scale, tx = ox + k.px * scale, ty = oy + k.py * scale;
    const bool wide = is_wide(is, k.key);
    const float far = std::max(1.0f, length(tx - x, ty - y)), less = scale * (wide ? 1 / length((tx - x) / far / (k.r * 2.4f), (ty - y) / far / k.r) : k.r + 1), ex = tx - (tx - x) / far * less, ey = ty - (ty - y) / far * less;
    // (with something light around it: it goes over a dark controller too)
    const u32 around = theme::dark(colour) ? WHITE : INK;
    c.stroke(x, y, ex, ey, 5, around), c.stroke(ex, ey, ex, ey, 10, around), c.stroke(from, y, x, y, 2.5f, colour), c.stroke(x, y, ex, ey, 2.5f, colour), c.stroke(ex, ey, ex, ey, 7, colour);
}
void Guide::flow(Canvas &c, const Move &m, int x, int y, int w) const {  // in lines, from their top
    constexpr int STEP = 29;
    int at = x;
    for (const Token &t : m.how) {
        const int wide = t.what == Token::WORD ? (int)t.word.size() * SMALL : t.what == Token::STICK ? stick(nullptr, 0, 0, t.bits) : glyph(nullptr, 0, 0, t.bits);
        if (at > x && at + wide > x + w) at = x, y += STEP;
        if (t.what == Token::WORD) letters(c, at, y + (STEP - SMALL) / 2, t.word, SMALL, S_ROW_TEXT);
        else if (t.what == Token::STICK) stick(&c, at, y + STEP / 2, t.bits);
        else glyph(&c, at, y + STEP / 2, t.bits);
        at += wide + 9;
    }
}
void Guide::draw() {
    static const char *const k_has[] = {"With a full controller", "With two Joy-Cons", "With the console's own controls", "With Toronja Link's console", "With the left Joy-Con, sideways", "With the right Joy-Con, sideways", "With the left Joy-Con, upright", "With the right Joy-Con, upright", "With the keyboard and the mouse"};
    Canvas c{still.data()};
    c.clear(), c.glass(0, 0, 1280, 720, 0, S_BG, 243);
    const std::string who = "Player " + std::to_string(holder.player + 1);
    c.text(40, 26, who.c_str(), S_TEXT, 2), c.text(40 + text_w(who, 2) + 28, 20, k_kinds[is], S_PICK), letters(c, 40 + text_w(who, 2) + 28, 46, k_has[holder.has], SMALL, S_DIM);
    c.text(1240 - text_w(game), 34, game.c_str(), S_DIM), c.rect(40, 84, 1200, 1, S_LINE);
    Art a{c, ox, oy, scale};
    const Look &l = look(is);
    for (const Card &k : cards) if (k.r && k.px != NOWHERE && behind(k.key)) knob(a, is, k.key, k.px, k.py, k.r);  // (behind its body)
    body(a, is);
    for (const Card &k : cards) if (k.r && k.px != NOWHERE && !behind(k.key)) knob(a, is, k.key, k.px, k.py, k.r, true);
    for (const Card &k : cards) {
        const auto at = std::find_if(l.spots.begin(), l.spots.end(), [&](const Spot &p) { return k.key == p.key; });
        line(c, k, at->turn, S_TEXT);
        c.round_rect(k.x, k.y, k.w, k.h, 12, S_ROW);
        // the program's button on the side of its picture, theirs at the other end
        const int mid = k.y + k.h / 2, inner = k.side ? k.x + 34 : k.x + k.w - 34;
        const float size = std::min(1.0f, k.h / 46.0f);
        Art icon{c, (float)inner, (float)mid, size};
        const std::string its = k.key.substr(0, k.key.find("-half"));
        const bool wide = is_wide(is, its), stick_too = k.key[0] == 's' && k.key.size() == 2;
        knob(icon, is, its, 0, 0, k.key == "start" || k.key == "select" ? is == GAMECUBE || is == N64 ? 13 : 8 : wide ? 12 : k.key == "pad" ? 17 : stick_too ? 18 : is == GAMECUBE && (k.key == "x" || k.key == "y") ? 12 : 16);
        std::string name = k.key == "s0" ? is == GAMECUBE || is == NUNCHUK || is == N64 ? "Stick" : "Left" : k.key == "s1" ? is == GAMECUBE ? "C Stick" : "Right" : k.key == "pad" ? "Pad" : k.key == "start" && (is == GAMECUBE || is == N64) ? "Start"
            : k.key == "home" ? "HOME" : k.key == "mic" ? "Mic" : k.key == "next" ? "Next" : its != k.key ? "Part way" : "";
        const int w = buttons(nullptr, 0, 0, k), words = (int)(name.size() * SMALL), left = k.side ? k.x + 72 + (words ? words + 12 : 0) : k.x + 14, right = k.side ? k.x + k.w - 14 : k.x + k.w - 72 - (words ? words + 12 : 0);
        if (words && w <= right - left) letters(c, k.side ? k.x + 72 : k.x + k.w - 72 - words, mid - SMALL / 2, name, SMALL, S_ROW_DIM);
        const int gx = k.side ? std::max(k.x + 72, k.x + k.w - 14 - w) : k.x + 14;
        if (w) buttons(&c, gx, mid, k);
        else letters(c, k.side ? k.x + k.w - 14 - 4 * SMALL : k.x + 14, mid - SMALL / 2, "none", SMALL, S_ROW_DIM);
    }
    const int w = moves.empty() ? 0 : (1200 - 12 * ((int)moves.size() - 1)) / (int)moves.size();
    for (const Move &m : moves) {
        c.round_rect(m.x, m.y, w, STRIP_H, 14, S_ROW);
        const std::vector<std::string> name = wrap(m.name.c_str(), (int)((w - PIC_W - 16) * 16 / SMALL));
        for (size_t j = 0; j < name.size(); j++) letters(c, m.x + PIC_W + 12, m.y + PIC_H / 2 + 2 - name.size() * 11 + j * 22, name[j], SMALL, S_ROW_PICK);
        flow(c, m, m.x + 14, m.y + PIC_H - 7, w - 20);
    }
    if (l.spots.empty()) {
        const std::string t = is == AWAY ? "Another console's Game Boy Advance is on this controller port." : "The game believes this player has nothing in their hands.";
        c.text(640 - text_w(t) / 2, 320, t.c_str(), S_TEXT), c.text(640 - 15 * 16, 360, "Settings, Controls: what it has", S_DIM);
    }
    c.rect(40, 672, 1200, 1, S_LINE);
    // (at the bottom: how to leave, and to go on. A touch there does it too)
    int x = 40;
    x += (holder.key ? key_cap(&c, x, 696, "Esc") : glyph(&c, x, 696, B)) + 12, c.text(x, 688, "Back to the game", S_TEXT);
    if (!l.spots.empty()) letters(c, 640 - 28 * SMALL / 2 + 14, 689, "Press anything: it lights up", SMALL, S_DIM);
    const char *const on = "Settings";
    const int plus = glyph(nullptr, 0, 0, PLUS) - KEY_H;
    x = 1240 - text_w(on) - 40, c.round_rect(x - 22 - plus, 676, 1240 - x + 34 + plus, 40, 20, S_HI), glyph(&c, x - 12 - plus, 696, PLUS), c.text(x + 36, 688, on, S_INK);
}
const u32 *Guide::picture(u32 held) {
    // (what lights up is drawn anew as it changes, and what moves in its place)
    const bool anew = was_lit != held;
    if (anew) px = still, was_lit = held;
    else for (const Move &m : moves) for (int j = m.y; j < m.y + PIC_H + 4; j++) std::copy_n(still.data() + j * 1280 + m.x, PIC_W + 12, px.data() + j * 1280 + m.x);
    same = !anew && moves.empty();
    Canvas c{px.data()};
    const Look &l = look(is);
    Art a{c, ox, oy, scale};
    for (const Move &m : moves) movement(c, m.picture, m.x + 6, m.y + 2, time / 60.0f);
    if (anew) for (const Card &k : cards) if (k.bits & held) {
        const auto at = std::find_if(l.spots.begin(), l.spots.end(), [&](const Spot &p) { return k.key == p.key; });
        line(c, k, at->turn, S_HI);
        Art here{c, 0, 0, 1};
        here.fill(k.x - 4, k.y - 4, k.x + k.w + 4, k.y + k.h + 4, [&](V p) { return std::fabs(box(p, k.x + k.w / 2.0f, k.y + k.h / 2.0f, k.w / 2.0f + 2, k.h / 2.0f + 2, 14)) - 2; }, S_HI, S_HI);
        if (k.px != NOWHERE && k.r) a.ring(k.px, k.py, (is_wide(is, k.key) ? k.r * 2.2f : k.r) + 6, 4, S_HI);
    }
    return px.data();
}
Guide::Asked Guide::keys(const Input &in) {
    time++;
    if (in.tap_x >= 0 && in.tap_y >= 660) return in.tap_x < 400 ? BACK : in.tap_x > 880 ? SETTINGS : STAY;
    if (in.down & B) return BACK;
    // either of them by itself, as it's let go: both are how this was opened, and close it
    if (in.down & (PLUS | MINUS)) was_held = 0;
    const bool both = (in.held & (PLUS | MINUS)) == (PLUS | MINUS) || (in.held & (L | R | PLUS)) == (L | R | PLUS);
    if (both && in.down & (PLUS | MINUS | L | R)) return BACK;
    if (was_held != ~0u && !(in.held & (PLUS | MINUS))) return was_held = ~0u, SETTINGS;
    return STAY;
}

bool show_guide(const FrontHost &host, const Options &o, bool wii, bool cafe, const std::string &game, const std::function<void(const u32 *)> &show, bool &ends, bool cartridge) {
    Guide g(o, wii, cafe, host.holder, game, cartridge);
    Input in;
    ends = false;
    for (u32 n = 0;; n++) {
        u32 held = 0;
        Touch t;
        if (!host.read(held, t)) return ends = true, false;
        if (!n) in.held = held;
        in.next(held, t);
        const Guide::Asked asked = g.keys(in);
        if (asked != Guide::STAY) return asked == Guide::SETTINGS;
        const u32 *const now = n % 2 ? nullptr : g.picture(host.holding ? host.holding() : held);  // (thirty times a second)
        show(g.same ? nullptr : now);
    }
}
