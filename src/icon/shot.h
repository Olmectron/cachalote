// A picture a game's icon can have, and the icon made of it, 256x256. Taken from Toronja Loader.
#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "../common.h"

namespace icon {
struct Shot {
    std::string what;          // where it comes from, for the player
    int w = 0, h = 0;
    std::vector<u32> px;  // w x h, 0xAABBGGRR
    bool pixels = true;        // drawn one by one: they stay sharp when it is made larger
    // which goes before which when there are several to choose from: the player's own, named as the game; its covers; what its disc and its saves have; ...
    enum Place { CHOSEN, COVER, CHANNEL, ICON, PART, SEEN, NAME, OWN } place = ICON;
    bool icon() const { return w == h && w <= 64; }
};
constexpr int SIDE = 256;

namespace icon_detail {
struct Rgba {
    float c[4] = {};  // the colours by their opacity
    void add(u32 p, float w) {
        const float a = (float)(p >> 24) / 255 * w;
        for (int i = 0; i < 3; i++) c[i] += (float)(p >> 8 * i & 255) * a;
        c[3] += a;
    }
};
// the part of the picture that a pixel of the icon covers: x0..x1 by y0..y1 of it, in its own pixels
inline Rgba under(const Shot &s, float x0, float y0, float x1, float y1) {
    Rgba r;
    const float area = (x1 - x0) * (y1 - y0);
    for (int y = (int)std::floor(y0); y < y1; y++)
        for (int x = (int)std::floor(x0); x < x1; x++) {
            const float w = (std::min(x1, (float)x + 1) - std::max(x0, (float)x)) * (std::min(y1, (float)y + 1) - std::max(y0, (float)y));
            if (w > 0) r.add(s.px[(size_t)std::clamp(y, 0, s.h - 1) * s.w + std::clamp(x, 0, s.w - 1)], w / area);
        }
    return r;
}
// w x h of the picture from (x, y) in the rectangle of an icon, over what is there
inline void draw(std::vector<u32> &to, const Shot &s, float x, float y, float w, float h, int tx, int ty, int tw, int th, int stride = SIDE) {
    const float kx = w / (float)tw, ky = h / (float)th;
    for (int j = 0; j < th; j++)
        for (int i = 0; i < tw; i++) {
            float x0 = x + (float)i * kx, x1 = x0 + kx, y0 = y + (float)j * ky, y1 = y0 + ky;
            if (!s.pixels && kx < 1) x0 -= (1 - kx) / 2, x1 += (1 - kx) / 2;  // (a photograph made larger: smooth)
            if (!s.pixels && ky < 1) y0 -= (1 - ky) / 2, y1 += (1 - ky) / 2;
            const Rgba r = under(s, x0, y0, x1, y1);
            u32 &d = to[(size_t)(ty + j) * stride + tx + i], out = 0xff000000u;
            for (int k = 0; k < 3; k++) out |= (u32)std::clamp(r.c[k] + (float)(d >> 8 * k & 255) * (1 - r.c[3]) + 0.5f, 0.0f, 255.0f) << 8 * k;
            d = out;
        }
}
inline void blur(std::vector<u32> &p, int radius) {  // a box, one way and then the other
    std::vector<u32> q(p.size());
    for (int way = 0; way < 2; way++) {
        const int step = way ? SIDE : 1, line = way ? 1 : SIDE;
        for (int l = 0; l < SIDE; l++) {
            u32 sum[3] = {};
            const auto at = [&](int i) { return p[(size_t)l * line + (size_t)std::clamp(i, 0, SIDE - 1) * step]; };
            for (int i = -radius; i <= radius; i++)
                for (int k = 0; k < 3; k++) sum[k] += at(i) >> 8 * k & 255;
            for (int i = 0; i < SIDE; i++) {
                u32 out = 0xff000000u;
                for (int k = 0; k < 3; k++) out |= sum[k] / (2 * radius + 1) << 8 * k, sum[k] += (at(i + radius + 1) >> 8 * k & 255) - (at(i - radius) >> 8 * k & 255);
                q[(size_t)l * line + (size_t)i * step] = out;
            }
        }
        p.swap(q);
    }
}
}  // namespace icon_detail

// the whole picture as large as it goes in w x h, for a list of them (what is clear in it stays clear)
inline Shot small_of(const Shot &s, int w, int h) {
    Shot r;
    r.what = s.what, r.pixels = s.pixels, r.place = s.place;
    if (s.w < 1 || s.h < 1 || s.px.size() != (size_t)s.w * s.h) return r;
    double k = std::min((double)w / s.w, (double)h / s.h);
    if (s.pixels && k >= 1) k = s.icon() ? std::max(1.0, std::floor(k * 0.95)) : k;
    r.w = std::clamp((int)std::lround(s.w * k), 1, w), r.h = std::clamp((int)std::lround(s.h * k), 1, h);
    r.px.resize((size_t)r.w * r.h);
    const float kx = (float)s.w / (float)r.w, ky = (float)s.h / (float)r.h;
    for (int j = 0; j < r.h; j++)
        for (int i = 0; i < r.w; i++) {
            const icon_detail::Rgba c = icon_detail::under(s, (float)i * kx, (float)j * ky, (float)(i + 1) * kx, (float)(j + 1) * ky);
            u32 out = (u32)std::clamp(c.c[3] * 255 + 0.5f, 0.0f, 255.0f) << 24;
            for (int b = 0; b < 3; b++) out |= (u32)std::clamp(c.c[3] > 0 ? c.c[b] / c.c[3] + 0.5f : 0.0f, 0.0f, 255.0f) << 8 * b;
            r.px[(size_t)j * r.w + i] = out;
        }
    return r;
}

// fill: a picture that isn't square fills the icon, its sides cut; otherwise it is whole, over itself out of focus
inline std::vector<u32> icon_of(const Shot &s, bool fill) {
    using namespace icon_detail;
    constexpr int N = SIDE;
    std::vector<u32> to((size_t)N * N, 0xff303030u);
    if (s.w < 1 || s.h < 1 || s.px.size() != (size_t)s.w * s.h) return to;
    if (s.icon()) {
        // each of its pixels as so many of the icon's, whole; around it, the colour there is most of at its edge (white where it is clear,
        // as a DS shows them)
        std::map<u32, int> edge;
        for (int i = 0; i < s.w; i++)
            for (const u32 p : {s.px[(size_t)i], s.px[(size_t)(s.h - 1) * s.w + i], s.px[(size_t)i * s.w], s.px[(size_t)i * s.w + s.w - 1]}) edge[p >> 24 ? p | 0xff000000u : 0]++;
        const auto most = std::max_element(edge.begin(), edge.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
        const bool clear = !most->first;
        // (one with nothing clear at its edge fills the icon, if its pixels can)
        const int k = !edge.count(0) && N % s.w == 0 ? N / s.w : (N - 8) / s.w, side = k * s.w, at = (N - side) / 2;
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                const u32 v = 250 - (u32)(y * 26 / N);  // (white, a little darker towards the bottom)
                to[(size_t)y * N + x] = clear ? 0xff000000u | v | v << 8 | v << 16 : most->first;
            }
        draw(to, s, 0, 0, (float)s.w, (float)s.h, at, at, side, side);
        return to;
    }
    const int least = std::min(s.w, s.h);
    draw(to, s, (float)(s.w - least) / 2, (float)(s.h - least) / 2, (float)least, (float)least, 0, 0, N, N);
    if (fill || std::max(s.w, s.h) * 100 <= least * 103) return to;
    for (int i = 0; i < 2; i++) blur(to, 10);
    for (u32 &p : to) p = 0xff000000u | (p >> 1 & 0x7f7f7f);
    const bool wide = s.w > s.h;
    const int other = std::clamp((int)std::lround((double)N * least / std::max(s.w, s.h)), 1, N), at = (N - other) / 2;
    draw(to, s, 0, 0, (float)s.w, (float)s.h, wide ? 0 : at, wide ? at : 0, wide ? N : other, wide ? other : N);
    return to;
}

}  // namespace icon
