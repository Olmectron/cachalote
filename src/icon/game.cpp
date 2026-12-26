#include "game.h"

#include "../gx/render.h"
#include "../hw/ios.h"
#include "../input/jpeg_enc.h"

namespace icon {
static constexpr const char *k_kinds[] = {".arc", ".szs", ".bti", ".bmd", ".bdl", ".tpl", ".brres", ".pac", ".dat", ".bin"};
static u32 sized(u32 format, u32 w, u32 h) { return w && h && w <= 1024 && h <= 1024 && (format <= 6 || (format >= 8 && format <= 10) || format == 14) ? texture_bytes(format, w, h) : 0; }

Shot shot(const char *what, Shot::Place place, int w, int h, const u8 *data, u32 format, const u8 *colors, u32 color_format) {
    Shot s{what, w, h, std::vector<u32>((size_t)w * h), true, place};
    decode_texture((u8 *)s.px.data(), data, w, h, format, colors, color_format);
    return s;
}
// Without the clear rows and columns around it
static void trim(Shot &s) {
    int x0 = s.w, y0 = s.h, x1 = 0, y1 = 0;
    for (int y = 0; y < s.h; y++) for (int x = 0; x < s.w; x++) if (s.px[(size_t)y * s.w + x] >> 24 > 16) x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
    if (x0 >= x1 || (x1 - x0 == s.w && y1 - y0 == s.h)) return;
    std::vector<u32> px;
    for (int y = y0; y < y1; y++) px.insert(px.end(), &s.px[(size_t)y * s.w + x0], &s.px[(size_t)y * s.w + x0] + (x1 - x0));
    s.w = x1 - x0, s.h = y1 - y0, s.px.swap(px);
}
// How much there is to see in it: its colors' changes from one point to the next, where it isn't clear, and only if it has some color
static u64 worth(const Shot &s) {
    u64 changes = 0, color = 0, seen = 0;
    for (int y = 0; y < s.h; y++) for (int x = 1; x < s.w; x++) {
        const u32 p = s.px[(size_t)y * s.w + x], q = s.px[(size_t)y * s.w + x - 1];
        if (p >> 24 < 128 || q >> 24 < 128) continue;
        const int r = p & 255, g = p >> 8 & 255, b = p >> 16 & 255;
        seen++, color += std::max({r, g, b}) - std::min({r, g, b});
        changes += std::min(48, std::abs(r - (int)(q & 255)) + std::abs(g - (int)(q >> 8 & 255)) + std::abs(b - (int)(q >> 16 & 255)));
    }
    return seen * 4 < (u64)s.w * s.h || color < 8 * seen ? 0 : changes;
}
// Pictures and how much there is to see in each; the best of them
struct Found {
    std::vector<std::pair<u64, Shot>> all;
    void add(const char *what, u32 format, u32 w, u32 h, const u8 *p, size_t n, const u8 *colors, size_t colors_n, u32 color_format) {
        const u32 bytes = sized(format, w, h);
        const bool palette = format >= 8 && format <= 10;
        if (!bytes || bytes > n || w < 48 || h < 48 || (palette && (!colors || color_format > 2))) return;
        std::vector<u8> c(32768);
        if (palette) memcpy(c.data(), colors, std::min(colors_n, c.size()));
        Shot s = shot(what, Shot::PART, w, h, p, format, c.data(), color_format);
        s.pixels = false, trim(s);
        if (const u64 v = s.w >= 48 && s.h >= 48 && s.w < 5 * s.h && s.h < 3 * s.w ? worth(s) : 0) all.push_back({v, std::move(s)});
        if (all.size() == 24) sort(), all.resize(12);  // (a file may have hundreds, and the menus little memory)
    }
    void sort() { std::stable_sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first > b.first; }); }
    void tpl(const char *what, const u8 *p, size_t n) {
        const auto w = [&](size_t at) { return at + 4 <= n ? be32(p + at) : 0; };
        if (w(0) != 0x0020AF30 || !w(4) || w(4) > 1024) return;
        const size_t at = w(w(8)), colors = w(w(8) + 4), from = w(at + 8), c = colors ? w(colors + 8) : n;
        if (at && from < n) add(what, w(at + 4), w(at) & 0xFFFF, w(at) >> 16, p + from, n - from, c < n ? p + c : nullptr, std::min<size_t>(2 * (w(colors) >> 16), n - std::min(c, n)), w(colors + 4));
    }
    std::vector<Shot> best(size_t most) {
        sort();
        std::vector<Shot> v;
        for (auto &a : all) {
            if (v.size() == most || a.first * 4 < all[0].first) break;
            if (std::none_of(v.begin(), v.end(), [&](const Shot &o) { return o.px == a.second.px; })) v.push_back(std::move(a.second));
        }
        return v;
    }
};
std::vector<Shot> of_archive(const std::vector<u8> &archive, const char *what, size_t most) {
    Found f;
    for (const Archived &a : archive_files(archive.data(), archive.size())) f.tpl(what, archive.data() + a.at, a.size);
    return f.best(most);
}
static std::vector<u8> unpacked(std::vector<u8> v) {  // (Yaz0: bytes, and copies of 3 to 273 of those written up to 4096 before)
    if (v.size() < 16 || memcmp(v.data(), "Yaz0", 4)) return v;
    const u32 size = be32(&v[4]);
    std::vector<u8> to;
    if (size > 16 << 20) return to;
    to.reserve(size);
    for (size_t at = 16; to.size() < size && at < v.size();) for (u32 bits = v[at++], k = 0; k < 8 && to.size() < size && at < v.size(); k++, bits <<= 1) {
        if (bits & 0x80) { to.push_back(v[at++]); continue; }
        if (at + 3 > v.size() && (at + 2 > v.size() || v[at] < 0x10)) return to;
        const u32 c = be16(&v[at]), back = (c & 0xFFF) + 1;
        u32 n = c >> 12;
        at += 2, n = n ? n + 2 : v[at++] + 18;
        if (back > to.size()) return to;
        for (; n-- && to.size() < size;) to.push_back(to[to.size() - back]);
    }
    return to;
}
std::vector<Shot> of_disc(Disc &d, size_t most, const std::atomic<bool> &stop) {
    // (in English, if there are several)
    std::vector<std::pair<int, Disc::File>> files;
    for (const Disc::File &f : d.files()) {
        std::string s = f.path;
        for (char &c : s) c = c >= 'A' && c <= 'Z' ? c + 32 : c;
        const size_t name = s.rfind('/') + 1, dot = s.rfind('.');
        if (f.size < 0x1000 || f.size > 5 << 20 || dot == s.npos || (s.find("title", name) == s.npos && s.find("logo", name) == s.npos) || s.find("sub", name) != s.npos) continue;
        if (const std::string end = s.substr(dot); std::none_of(std::begin(k_kinds), std::end(k_kinds), [&](const char *k) { return end == k; })) continue;
        files.push_back({s.find("eng") != s.npos || s.find("_en.") != s.npos || s.find("us") != s.npos ? 0 : 1, f});
    }
    std::stable_sort(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    if (files.size() > 6) files.resize(6);
    Found all;
    for (const auto &[order, file] : files) {
        std::vector<u8> v(file.size);
        if (stop || !d.read(file.at, v.data(), file.size)) break;
        v = unpacked(std::move(v));
        const u8 *const p = v.data();
        const size_t n = v.size();
        // Wherever they are in it: textures of a game's models and menus have the same few headers in many games
        const auto image = [&](size_t at) {  // (its colors' and its own place are from it on)
            if (at + 0x20 > n) return;
            const size_t from = at + be32(p + at + 0x1C), c = at + be32(p + at + 0xC);
            if (from < n) all.add("A picture of its title", p[at], be16(p + at + 2), be16(p + at + 4), p + from, n - from, c < n ? p + c : nullptr, std::min<size_t>(2 * be16(p + at + 0xA), n - std::min(c, n)), p[at + 9]);
        };
        if (n > 0x40 && !memcmp(p, "RARC", 4)) {
            const size_t entries = 0x20 + be32(p + 0x2C), names = 0x20 + be32(p + 0x34), data = 0x20 + be32(p + 0xC);
            for (u32 k = 0, count = be32(p + 0x28); k < count && entries + 20 * k + 20 <= n; k++) {
                const u8 *const e = p + entries + 20 * k;
                const size_t name = names + (be32(e + 4) & 0xFFFFFF);
                if (e[4] & 1 && name < n && std::string((const char *)p + name, strnlen((const char *)p + name, n - name)).ends_with(".bti")) image(data + be32(e + 8));
            }
        }
        for (size_t at = 0; at + 0x24 <= n && !stop; at += 4) {
            if (p[at] == 'T' && !memcmp(p + at, "TEX1", 4)) for (u32 k = 0; k < std::min<u32>(be16(p + at + 8), 256); k++) image(at + be32(p + at + 0xC) + 0x20 * k);
            else if (p[at] == 'T' && !memcmp(p + at, "TEX0", 4)) {
                if (const size_t from = at + be32(p + at + 0x10); from < n) all.add("A picture of its title", be32(p + at + 0x20), be16(p + at + 0x1C), be16(p + at + 0x1E), p + from, n - from, nullptr, 0, 0);
            } else if (!p[at] && p[at + 1] == 0x20) all.tpl("A picture of its title", p + at, n - at);
        }
    }
    return all.best(most);
}

std::vector<Shot> of_saves(const std::string &folder, const Disc &d) {
    std::vector<Shot> v;
    if (d.wii) {
        std::map<std::string, System::Ipc::Node> nodes;
        u64 good = 0;
        char name[64];
        snprintf(name, sizeof name, "/title/00010000/%08x/data/banner.bin", be32(d.id));
        if (!System::Ipc::read_nand(folder + "/wii.nand", nodes, good)) return v;
        const auto it = nodes.find(name);
        if (it == nodes.end() || it->second.data.size() < 0xA0 + 0x6000) return v;
        std::vector<u8> b(std::min(it->second.data.size(), 0xA0u + 0x6000 + 0x1200));
        it->second.data.read(0, b.data(), b.size());
        if (memcmp(b.data(), "WIBN", 4)) return v;
        v.push_back(shot("Its save's picture", Shot::ICON, 192, 64, &b[0xA0], 5, nullptr, 0));
        if (b.size() >= 0xA0 + 0x6000 + 0x1200) v.insert(v.begin(), shot("Its save's icon", Shot::ICON, 48, 48, &b[0x60A0], 5, nullptr, 0));
        return v;
    }
    for (const char *const card : {"/card-a.raw", "/card-b.raw"}) {
        std::vector<u8> c(16 << 20);
        FILE *f = fopen((folder + card).c_str(), "rb");
        if (!f) continue;
        c.resize(fread(c.data(), 1, c.size(), f)), fclose(f);
        if (c.size() < 0xA000) continue;
        // (of the two copies of the directory and of the blocks' chains, the newer ones)
        const u8 *const dir = &c[(s16)be16(&c[0x3FFA]) >= (s16)be16(&c[0x5FFA]) ? 0x2000 : 0x4000], *const map = &c[be16(&c[0x6004]) >= be16(&c[0x8004]) ? 0x6000 : 0x8000];
        for (u32 k = 0; k < 127; k++) {
            const u8 *const e = dir + 64 * k;
            if (memcmp(e, d.id, 6)) continue;
            std::vector<u8> data;
            for (u32 block = be16(e + 0x36), n = be16(e + 0x38); n-- && block >= 5 && block * 0x2000 + 0x2000 <= c.size() && data.size() < 0x20000; block = be16(map + 0x0A + 2 * (block - 5)))
                data.insert(data.end(), &c[block * 0x2000], &c[block * 0x2000] + 0x2000);
            const u32 at = be32(e + 0x2C), banner = e[7] & 3, first = be16(e + 0x30) & 3;
            if (at > data.size()) continue;
            const u32 b = banner == 1 ? 0xE00 : banner == 2 ? 0x1800 : 0, i = first == 2 ? 0x800 : first ? 0x400 : 0;
            if (i && at + b + i <= data.size()) {
                // an icon's colors are after it, or after all of them when they share them
                u32 colors = b + i;
                if (first == 1) for (u32 n = 1; n < 8; n++) if (const u32 f = be16(e + 0x30) >> 2 * n & 3; be16(e + 0x32) >> 2 * n & 3) colors += f == 2 ? 0x800 : f == 1 ? 0x400 : f == 3 ? 0x600 : 0; else break;
                if (first == 2 || at + colors + 0x200 <= data.size()) v.push_back(shot("Its save's icon", Shot::ICON, 32, 32, &data[at + b], first == 2 ? 5 : 9, &data[first == 2 ? 0 : at + colors], 2));
            }
            if (b && at + b <= data.size()) v.push_back(shot("Its save's picture", Shot::ICON, 96, 32, &data[at], banner == 1 ? 9 : 5, &data[banner == 1 ? at + 0xC00 : 0], 2));
            return v;
        }
    }
    return v;
}

std::string seen_file(const std::string &home, const std::string &game) {
    u64 h = 14695981039346656037ull;
    for (char c : game) h = (h ^ (u8)(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 1099511628211ull;
    char name[40];
    snprintf(name, sizeof name, "/cache/%016llx.jpg", (unsigned long long)h);
    return home + name;
}
void keep_seen(const std::string &file, const u8 *rgba, u32 w, u32 h, bool wide) {
    if (!w || !h) return;
    // (one with nearly nothing in it says nothing of the game: the one before is better)
    u32 seen = 0;
    for (size_t k = 0, n = (size_t)w * h; k < n; k += 61) seen += std::max({rgba[4 * k], rgba[4 * k + 1], rgba[4 * k + 2]}) > 40;
    if (seen < (size_t)w * h / 61 / 10) return;
    Shot s{"", (int)w, (int)h, std::vector<u32>((size_t)w * h)};
    memcpy(s.px.data(), rgba, 4 * s.px.size());
    for (u32 &p : s.px) p |= 0xFF000000;
    // (as it was seen: its points aren't square)
    const int th = 360, tw = wide ? 640 : 480;
    const float kx = (float)w / tw, ky = (float)h / th;
    std::vector<u32> to((size_t)tw * th);
    for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
        const icon_detail::Rgba c = icon_detail::under(s, x * kx, y * ky, (x + 1) * kx, (y + 1) * ky);
        u32 &p = to[(size_t)y * tw + x];
        p = 0xFF000000;
        for (int k = 0; k < 3; k++) p |= (u32)std::clamp(c.c[k] + 0.5f, 0.0f, 255.0f) << 8 * k;
    }
    std::vector<u8> jpeg;
    jpeg_enc::encode((const u8 *)to.data(), tw, th, false, 88, jpeg);
    if (FILE *f = fopen(file.c_str(), "wb")) fwrite(jpeg.data(), 1, jpeg.size(), f), fclose(f);
}
}  // namespace icon
