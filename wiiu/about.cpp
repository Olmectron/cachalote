#include "about.h"

#include <strings.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstring>

#include "xml.h"
#include "zar.h"

bool is_cafe_file(const std::string &f) { const size_t n = f.size(); return n > 4 && (!strcasecmp(&f[n - 4], ".wua") || !strcasecmp(&f[n - 4], ".wux") || !strcasecmp(&f[n - 4], ".wud")); }
bool is_cafe_folder(const std::string &path) {
    struct stat s;
    return !stat((path + "/code/cos.xml").c_str(), &s) && !stat((path + "/content").c_str(), &s);
}

// A .tga without packing, of 24 or 32 bits, made as large as it's wanted: each point the mean of what it covers, or between its four when it grows.
// One that's narrower (an icon is square) goes whole in the middle, and at its sides itself, larger and with nothing sharp in it
static bool picture_of(const std::vector<u8> &t, std::vector<u32> &to, u32 w, u32 h) {
    if (t.size() < 18 || t[2] != 2 || (t[16] != 24 && t[16] != 32)) return false;
    const u32 tw = t[12] | t[13] << 8, th = t[14] | t[15] << 8, each = t[16] / 8, from = 18 + t[0];
    if (!tw || !th || from + (u64)tw * th * each > t.size()) return false;
    const bool down = t[17] & 0x20;
    const u32 pw = std::min(w, h * tw / th), left = (w - pw) / 2;
    struct Colour { float c[3]; };
    const auto at = [&](u32 x, u32 y) { return &t[from + ((down ? y : th - 1 - y) * tw + x) * each]; };
    const auto mean = [&](u32 x0, u32 y0, u32 x1, u32 y1) {
        u32 sum[3]{}, n = 0;
        for (u32 j = y0; j < y1; j++) for (u32 i = x0; i < x1; i++, n++) for (u32 b = 0; b < 3; b++) sum[b] += at(i, j)[2 - b];
        return Colour{{(float)sum[0] / n, (float)sum[1] / n, (float)sum[2] / n}};
    };
    const auto between = [](auto point, u32 pw, u32 ph, float x, float y) {
        const float u = std::clamp(x, 0.f, pw - 1.f), v = std::clamp(y, 0.f, ph - 1.f);
        const u32 i = u, j = v, i1 = std::min(i + 1, pw - 1), j1 = std::min(j + 1, ph - 1);
        const Colour a = point(i, j), b = point(i1, j), c = point(i, j1), d = point(i1, j1);
        Colour o;
        for (u32 k = 0; k < 3; k++) o.c[k] = (a.c[k] * (1 - (u - i)) + b.c[k] * (u - i)) * (1 - (v - j)) + (c.c[k] * (1 - (u - i)) + d.c[k] * (u - i)) * (v - j);
        return o;
    };
    const auto packed = [](const Colour &c, float light) { return 0xFF000000 | (u32)(c.c[0] * light + .5f) | (u32)(c.c[1] * light + .5f) << 8 | (u32)(c.c[2] * light + .5f) << 16; };
    to.resize(w * h);
    if (left && tw >= 32 && th >= 32) {
        constexpr u32 ACROSS = 10, DOWN = 6;
        Colour few[DOWN][ACROSS];
        const float seen = std::min(1.f, (float)h * tw / w / th);  // (how much of its height is as wide as this)
        for (u32 j = 0; j < DOWN; j++) for (u32 i = 0; i < ACROSS; i++) {
            const u32 y0 = th * ((1 - seen) / 2 + seen * j / DOWN), y1 = th * ((1 - seen) / 2 + seen * (j + 1) / DOWN);
            few[j][i] = mean(tw * i / ACROSS, y0, tw * (i + 1) / ACROSS, std::max(y1, y0 + 1));
        }
        for (u32 y = 0; y < h; y++) for (u32 x = 0; x < w; x++) {
            if (x >= left && x < left + pw) continue;
            const float away = (x < left ? left - x : x - (left + pw) + 1) * 12.f / w;  // (the one in the middle has a shadow on it)
            to[y * w + x] = packed(between([&](u32 i, u32 j) { return few[j][i]; }, ACROSS, DOWN, (x + .5f) * ACROSS / w - .5f, (y + .5f) * DOWN / h - .5f), .8f - .35f * std::max(0.f, 1 - away));
        }
    } else std::fill(to.begin(), to.end(), 0xFF000000);
    for (u32 y = 0; y < h; y++) for (u32 x = 0; x < pw; x++) {
        const u32 x0 = x * tw / pw, x1 = std::max(x0 + 1, (x + 1) * tw / pw), y0 = y * th / h, y1 = std::max(y0 + 1, (y + 1) * th / h);
        const auto point = [&](u32 i, u32 j) { const u8 *p = at(i, j); return Colour{{(float)p[2], (float)p[1], (float)p[0]}}; };
        to[y * w + left + x] = packed(pw <= tw ? mean(x0, y0, x1, y1) : between(point, tw, th, (x + .5f) * tw / pw - .5f, (y + .5f) * th / h - .5f), 1);
    }
    return true;
}
bool about_cafe(const std::string &path, const std::string &home, AboutCafe &a, std::vector<u32> *picture, u32 w, u32 h, CafePicture which) {
    const auto t = open_tree(path, home, a.why);
    if (!t) return false;
    std::vector<u8> d;
    if (t->read_all("meta/meta.xml", d)) {
        a.name = xml::value(d, "longname_en"), a.maker = xml::value(d, "publisher_en"), a.id = xml::value(d, "product_code");
        if (a.name.empty()) a.name = xml::value(d, "longname_ja");
        std::replace(a.name.begin(), a.name.end(), '\n', ' ');
        a.id = a.id.substr(a.id.rfind('-') + 1);
        if (const std::string who = xml::value(d, "company_code"); a.id.size() == 4 && who.size() >= 2) a.id += who.substr(who.size() - 2);  // (as a disc's six letters)
    }
    if (picture) for (u32 k = 0; k < 2; k++) if (t->read_all((which == CAFE_ICON) == !k ? "meta/iconTex.tga" : "meta/bootTvTex.tga", d) && picture_of(d, *picture, w, h)) break;
    return true;
}
std::vector<CafeImage> cafe_images(const std::string &path, const std::string &home) {
    std::vector<CafeImage> v;
    std::string why;
    std::vector<u8> d;
    const auto t = open_tree(path, home, why);
    if (!t) return v;
    static const struct { const char *file, *what; } k_all[] = {{"iconTex", "Its icon"}, {"bootTvTex", "What the television shows while it starts"}, {"bootDrcTex", "What the GamePad shows while it starts"}};
    for (const auto &f : k_all) {
        if (!t->read_all(std::string("meta/") + f.file + ".tga", d) || d.size() < 18) continue;
        CafeImage i{f.what, (u32)(d[12] | d[13] << 8), (u32)(d[14] | d[15] << 8), {}};
        if (!i.w || !i.h || i.w > 4096 || i.h > 4096) continue;
        if (i.w > 512) i.h = std::max(1u, (i.h * 512 + i.w / 2) / i.w), i.w = 512;
        if (!picture_of(d, i.px, i.w, i.h)) continue;
        // (many have the same on both screens)
        const auto apart = [&](const CafeImage &o) {
            u64 far = 0;
            for (size_t k = 0; k < i.px.size(); k++) for (u32 b = 0; b < 24; b += 8) far += std::abs((int)(i.px[k] >> b & 255) - (int)(o.px[k] >> b & 255));
            return far > i.px.size() * 3 * 8;
        };
        if (std::all_of(v.begin(), v.end(), [&](const CafeImage &o) { return o.w != i.w || o.h != i.h || apart(o); })) v.push_back(std::move(i));
    }
    return v;
}
bool cafe_tune(const std::string &path, const std::string &home, std::vector<s16> &stereo, u32 &again) {
    std::string why;
    std::vector<u8> d;
    const auto t = open_tree(path, home, why);
    if (!t || !t->read_all("meta/bootSound.btsnd", d) || d.size() < 12) return false;
    again = be32(&d[4]), stereo.resize((d.size() - 8) / 4 * 2);
    for (size_t k = 0; k < stereo.size(); k++) stereo[k] = (s16)be16(&d[8 + 2 * k]);
    return true;
}
