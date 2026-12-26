#include "layout.h"

#include <algorithm>
#include <cmath>

#include "../gx/gx.h"
#include "../gx/render.h"
#include "../hw/system.h"
#include "banner.h"

namespace {
struct View {
    const u8 *p;
    size_t n;
    u32 b(size_t at) const { return at < n ? p[at] : 0; }
    u32 h(size_t at) const { return b(at) << 8 | b(at + 1); }
    u32 w(size_t at) const { return h(at) << 16 | h(at + 2); }
    float f(size_t at) const { return std::bit_cast<float>(w(at)); }
    std::string text(size_t at, u32 most = 256) const { std::string t; for (u32 k = 0; k < most && b(at + k); k++) t += (char)b(at + k); return t; }
    View from(size_t at) const { return at < n ? View{p + at, n - at} : View{p, 0}; }
};
constexpr u32 tag(const char (&t)[5]) { return (u32)t[0] << 24 | t[1] << 16 | t[2] << 8 | t[3]; }
std::string base_name(const std::string &p) { return p.substr(p.rfind('/') + 1); }  // (npos + 1: all)

constexpr u32 OURS = 1u << 31;  // a texture made here, until its number is known

// What a program would write to the chip
struct Commands {
    std::vector<u8> b;
    void u1(u32 v) { b.push_back(v); }
    void u2(u32 v) { u1(v >> 8), u1(v); }
    void u4(u32 v) { u2(v >> 16), u2(v); }
    void f4(float v) { u4(std::bit_cast<u32>(v)); }
    void bp(u32 r, u32 v) { u1(0x61), u4(r << 24 | (v & 0xFFFFFF)); }
    void cp(u32 r, u32 v) { u1(8), u1(r), u4(v); }
    void xf(u32 r, u32 v) { u1(0x10), u2(0), u2(r), u4(v); }
    void xf(u32 r, float v) { xf(r, std::bit_cast<u32>(v)); }
};
}  // namespace

void WiiLayout::read_texture(const u8 *p, size_t n, Texture &t) {
    const View v{p, n};
    if (v.w(0) != 0x0020AF30 || !v.w(4)) return;
    const size_t at = v.w(v.w(8)), colors = v.w(v.w(8) + 4);
    t.h = v.h(at), t.w = v.h(at + 2), t.format = v.w(at + 4), t.wrap_s = v.w(at + 12), t.wrap_t = v.w(at + 16);
    const u32 bytes = t.w && t.h && t.w <= 1024 && t.h <= 1024 ? texture_bytes(t.format, t.w, t.h) : 0;
    const size_t from = v.w(at + 8);
    if (!bytes || from + bytes > n) { t = {}; return; }
    t.bytes.assign(p + from, p + from + bytes);
    if (colors && t.format >= 8 && t.format <= 10) {
        const size_t c = v.w(colors + 8);
        t.color_format = v.w(colors + 4), t.palette.assign(t.format == 8 ? 32 : t.format == 9 ? 512 : 32768, 0);
        if (c < n) memcpy(t.palette.data(), p + c, std::min<size_t>({2 * v.h(colors), t.palette.size(), n - c}));
    }
}

// A text, whose letters are the console's own: made into a texture with those there are
void WiiLayout::words(const u8 *text, u32 n, float w, float h, u32 align, const u16 *font, Pane &p) {
    std::vector<std::string> lines(1);
    const View v{text, n};
    for (u32 k = 0; k + 1 < n && v.h(k); k += 2) {
        const u32 c = v.h(k);
        if (c == '\n') lines.emplace_back();
        else if (c >= 32) lines.back() += c < 127 ? (char)c : c == 0xA9 ? 'c' : c == 0xAE || c == 0x2122 ? ' ' : c >= 0x2018 && c <= 0x2019 ? '\'' : '?';
    }
    size_t most = 0;
    for (const auto &l : lines) most = std::max(most, l.size());
    Material &m = materials[p.material];
    m.maps.clear();
    if (!most || !font || w <= 0 || h <= 0) { p.material = -1; return; }
    // (as wide as it says, less what letters of different widths leave out; and never wider than its place)
    const float letter = std::min(w * 0.6f, p.v[8] > 0 ? p.v[8] / most : w), whole = letter * most, tall = h * lines.size();
    Texture t;
    t.w = std::min<u32>(1024, (16 * most + 7) & ~7), t.h = std::min<u32>(1024, 16 * lines.size()), t.format = 1;  // (I8: blocks of 8 by 4)
    t.bytes.resize(t.w * t.h);
    for (u32 y = 0; y < t.h; y++) {
        const std::string &l = lines[y / 16];
        const u32 across = 16 * l.size(), off = align % 3 == 0 ? 0 : align % 3 == 1 ? (t.w - across) / 2 : t.w - across;
        for (u32 x = 0; x < across && off + x < t.w; x++)
            if (font[16 * (u8)l[x / 16] + y % 16] >> (15 - x % 16) & 1) { const u32 a = off + x; t.bytes[(y / 4 * (t.w / 8) + a / 8) * 32 + (y & 3) * 8 + (a & 7)] = 255; }
    }
    m.maps = {{OURS | (u32)textures.size(), 0, 0}}, textures.push_back(std::move(t));
    // the letters' place inside the pane's
    const float left = -(p.origin % 3) * 0.5f * p.v[8], top = (p.origin / 3) * 0.5f * p.v[9];
    const float x = left + (align % 3) * 0.5f * (p.v[8] - whole), y = top - (align / 3) * 0.5f * (p.v[9] - tall);
    p.v[0] += x * p.v[6], p.v[1] += y * p.v[7], p.origin = 0, p.v[8] = whole, p.v[9] = tall;
    static const float all[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    p.sets = 1, memcpy(p.coords[0], all, sizeof all);
}

bool WiiLayout::read_layout(const u8 *file, size_t size, const u16 *font) {
    const View v{file, size};
    if (v.w(0) != tag("RLYT")) return false;
    int parent = -1, last = -1;
    std::vector<int> open;
    static const char *const k_languages[] = {"JPN", "ENG", "GER", "FRA", "SPA", "ITA", "NED", "CHN", "KOR"};
    std::vector<std::pair<std::string, std::vector<std::string>>> groups;
    for (size_t at = v.h(12); at + 8 <= size;) {
        const u32 kind = v.w(at), bytes = v.w(at + 4);
        if (bytes < 8 || at + bytes > size) break;
        const View s{file + at, bytes};
        at += bytes;
        if (kind == tag("lyt1")) width = s.f(12), height = s.f(16);
        else if (kind == tag("txl1")) for (u32 k = 0; k < s.h(8); k++) texture_names.push_back(s.text(12 + s.w(12 + 8 * k)));
        else if (kind == tag("pas1") || kind == tag("grs1")) { if (kind == tag("pas1")) open.push_back(parent), parent = last; }
        else if (kind == tag("pae1")) { if (!open.empty()) last = parent, parent = open.back(), open.pop_back(); }
        else if (kind == tag("grp1")) {
            groups.push_back({s.text(8, 16), {}});
            for (u32 k = 0; k < s.h(24); k++) groups.back().second.push_back(s.text(28 + 16 * k, 16));
        } else if (kind == tag("mat1")) for (u32 k = 0; k < s.h(8); k++) {
            const View m = s.from(s.w(12 + 4 * k));
            Material x;
            x.name = m.text(0, 20);
            const u32 has = m.w(0x3C);
            for (u32 c = 0; c < 4; c++) x.colors[c] = 255;
            for (u32 c = 0; c < 12; c++) x.colors[4 + c] = (s16)m.h(0x14 + 2 * c);
            for (u32 c = 0; c < 16; c++) x.colors[16 + c] = m.b(0x2C + c);
            size_t e = 0x40;
            const auto take = [&](u32 n, u32 each) { const size_t from = e; e += n * each; return from; };
            const u32 maps = has & 15, turns = has >> 4 & 15, gens = has >> 8 & 15, stages = has >> 18 & 31;
            for (size_t a = take(maps, 4), j = 0; j < maps; j++) x.maps.push_back({m.h(a + 4 * j), (u8)(m.b(a + 4 * j + 2) & 3), (u8)(m.b(a + 4 * j + 3) & 3)});
            for (size_t a = take(turns, 20), j = 0; j < 5 * turns; j++) x.turns.push_back(m.f(a + 4 * j));
            for (size_t a = take(gens, 4), j = 0; j < 4 * gens; j++) x.gens.push_back(m.b(a + j));
            if (has >> 25 & 1) { const size_t a = take(1, 4); x.channel[0] = m.b(a), x.channel[1] = m.b(a + 1); }
            if (has >> 27 & 1) for (size_t a = take(1, 4), j = 0; j < 4; j++) x.colors[j] = m.b(a + j);
            if (has >> 12 & 1) for (size_t a = take(1, 4), j = 0; j < 4; j++) x.swap[j] = m.b(a + j);
            take(has >> 13 & 3, 20), take(has >> 15 & 7, 4);  // (textures that bend others: not done)
            for (size_t a = take(stages, 16), j = 0; j < 16 * stages; j++) x.stages.push_back(m.b(a + j));
            if (has >> 23 & 1) for (size_t a = take(1, 4), j = 0; j < 4; j++) x.compare[j] = m.b(a + j);
            if (has >> 24 & 1) for (size_t a = take(1, 4), j = 0; j < 4; j++) x.blend[j] = m.b(a + j);
            materials.push_back(std::move(x));
        } else if (kind == tag("pan1") || kind == tag("pic1") || kind == tag("txt1") || kind == tag("wnd1") || kind == tag("bnd1")) {
            Pane p;
            p.name = s.text(12, 16), p.parent = parent, p.origin = std::min(s.b(9), 8u);
            p.visible = s.b(8) & 1, p.passes = s.b(8) & 2, p.narrow = s.b(8) & 4;
            for (u32 k = 0; k < 10; k++) p.v[k] = s.f(0x24 + 4 * k);
            for (u32 k = 0; k < 16; k++) p.colors[k] = 255;
            p.colors[16] = s.b(10);
            size_t c = 0x4C;
            if (kind == tag("wnd1")) c = s.w(0x60);  // (what's inside its frame, which isn't drawn)
            if (kind == tag("pic1") || kind == tag("wnd1")) {
                for (u32 k = 0; k < 16; k++) p.colors[k] = s.b(c + k);
                p.material = s.h(c + 16), p.sets = std::min(s.b(c + 18), 8u);
                for (u32 k = 0; k < p.sets; k++) for (u32 j = 0; j < 8; j++) p.coords[k][j] = s.f(c + 20 + 32 * k + 4 * j);
            } else if (kind == tag("txt1")) {
                p.material = s.h(0x50);
                for (u32 k = 0; k < 4; k++) p.colors[k] = p.colors[4 + k] = s.b(0x5C + k), p.colors[8 + k] = p.colors[12 + k] = s.b(0x60 + k);
                const u32 from = s.w(0x58);
                if (p.material < (int)materials.size() && from < bytes) words(file + at - bytes + from, std::min<u32>(s.h(0x4E), bytes - from), s.f(0x64), s.f(0x68), std::min(s.b(0x54), 8u), font, p);
                else p.material = -1;
            }
            if (p.material >= (int)materials.size()) p.material = -1;
            last = panes.size(), panes.push_back(std::move(p));
        }
    }
    // What's for one language is in a group of its name: English, or the first there is
    const auto language = [&](const std::string &n) { return std::find(std::begin(k_languages), std::end(k_languages), n) != std::end(k_languages); };
    std::string ours;
    for (const auto &g : groups) if (language(g.first) && (ours.empty() || g.first == "ENG")) ours = g.first;
    for (const auto &g : groups) if (language(g.first) && g.first != ours) for (const std::string &n : g.second) {
        bool also = false;
        for (const auto &o : groups) if (o.first == ours) also = std::find(o.second.begin(), o.second.end(), n) != o.second.end();
        if (!also) for (Pane &p : panes) if (p.name == n) p.visible = false;
    }
    return !panes.empty();
}

void WiiLayout::read_motion(const u8 *file, size_t size, Motion &to) {
    const View v{file, size};
    if (v.w(0) != tag("RLAN")) return;
    for (size_t at = v.h(12); at + 8 <= size;) {
        const u32 bytes = v.w(at + 4);
        if (bytes < 8 || at + bytes > size) break;
        const View s{file + at, bytes};
        at += bytes;
        if (s.w(0) != tag("pai1")) continue;
        to.frames = s.h(8), to.again = s.b(10);
        for (u32 k = 0; k < s.h(12); k++) {
            const std::string n = s.text(20 + s.w(20 + 4 * k));
            const auto it = std::find(texture_names.begin(), texture_names.end(), n);
            to.patterns.push_back(it - texture_names.begin());  // (perhaps one only the animation names)
            if (it == texture_names.end()) texture_names.push_back(n);
        }
        for (u32 k = 0; k < s.h(14); k++) {
            const size_t a = s.w(s.w(16) + 4 * k);
            const std::string name = s.text(a, 20);
            const bool material = s.b(a + 21);
            for (u32 j = 0; j < s.b(a + 20); j++) {
                const size_t c = a + s.w(a + 24 + 4 * j);
                for (u32 e = 0; e < s.b(c + 4); e++) {
                    const size_t q = c + s.w(c + 8 + 4 * e), keys = q + s.w(q + 8);
                    Track t{material, 0, s.w(c), s.b(q), s.b(q + 1), s.b(q + 2) != 2, {}};
                    for (u32 i = 0; i < s.h(q + 4); i++) {
                        if (t.steps) t.keys.push_back({s.f(keys + 8 * i), (float)s.h(keys + 8 * i + 4), 0});
                        else t.keys.push_back({s.f(keys + 12 * i), s.f(keys + 12 * i + 4), s.f(keys + 12 * i + 8)});
                    }
                    if (t.keys.empty()) continue;
                    // (whose it is, now that names are here: every pane and material of that name)
                    const u32 n = material ? materials.size() : panes.size();
                    for (u32 i = 0; i < n; i++) if ((material ? materials[i].name : panes[i].name) == name) t.which = i, to.tracks.push_back(t);
                }
            }
        }
    }
}

bool WiiLayout::load(const std::vector<u8> &archive, const u16 *font) {
    *this = {};
    const std::vector<Archived> files = archive_files(archive.data(), archive.size());
    for (const Archived &f : files) if (f.path.ends_with(".brlyt") && panes.empty()) read_layout(archive.data() + f.at, f.size, font);
    if (panes.empty()) return false;
    for (const Archived &f : files) if (f.path.ends_with(".brlan")) {
        const std::string n = base_name(f.path);
        read_motion(archive.data() + f.at, f.size, n.find("Start") != std::string::npos || n.find("_In") != std::string::npos ? start : loop);
    }
    std::vector<Texture> all(texture_names.size());
    for (u32 k = 0; k < all.size(); k++) for (const Archived &f : files)
        if (base_name(f.path) == texture_names[k]) read_texture(archive.data() + f.at, f.size, all[k]);
    // (the textures made of texts go after the files')
    for (Material &m : materials) for (Map &x : m.maps) if (x.texture & OURS) x.texture = texture_names.size() + (x.texture & ~OURS);
    for (Texture &x : textures) all.push_back(std::move(x));
    textures = std::move(all);
    panes_first = panes, materials_first = materials;
    begin();
    return true;
}

u32 WiiLayout::place(System &s, u32 at) {
    for (Texture &t : textures) {
        for (auto [from, to] : {std::pair{&t.bytes, &t.at}, {&t.palette, &t.colors}}) {
            if (from->empty()) continue;
            at = (at + 31) & ~31u, memcpy(s.ram(at), from->data(), from->size()), *to = at, at += from->size();
            t.color_count = t.palette.size() / 2, from->clear(), from->shrink_to_fit();
        }
    }
    placed = true;
    return at;
}

// ---- time
void WiiLayout::begin() { panes = panes_first, materials = materials_first, starting = start.frames, now = 0, apply(starting ? start : loop, 0); }
void WiiLayout::step() {
    Motion &m = starting ? start : loop;
    if (!m.frames) return;
    if (++now >= m.frames) {
        if (!starting && !m.again) now = m.frames - 1;
        else if (starting = false, now = 0; !loop.frames) return;
    }
    apply(starting ? start : loop, now);
}
void WiiLayout::apply(const Motion &m, float at) {
    for (const Track &t : m.tracks) {
        // between two of its keys: a curve that leaves and arrives with their slopes. Of two at the same moment, the second from there on
        u32 k = 0;
        while (k + 1 < t.keys.size() && t.keys[k + 1].at <= at) k++;
        const Key &a = t.keys[k];
        float v = a.value;
        if (!t.steps && k + 1 < t.keys.size() && at > a.at) {
            const Key &b = t.keys[k + 1];
            const float d = b.at - a.at, p = (at - a.at) / d, p2 = p * p, p3 = p2 * p;
            v = a.value * (2 * p3 - 3 * p2 + 1) + b.value * (3 * p2 - 2 * p3) + d * (a.slope * (p3 - 2 * p2 + p) + b.slope * (p3 - p2));
        }
        if (t.material) {
            Material &x = materials[t.which];
            if (t.kind == tag("RLMC") && t.target < 32) x.colors[t.target] = t.target >= 4 && t.target < 16 ? v : std::clamp(v, 0.0f, 255.0f);
            else if (t.kind == tag("RLTS") && t.target < 5 && 5 * t.index + t.target < x.turns.size()) x.turns[5 * t.index + t.target] = v;
            else if (t.kind == tag("RLTP") && t.index < x.maps.size() && (u32)v < m.patterns.size()) x.maps[t.index].texture = m.patterns[(u32)v];
        } else {
            Pane &x = panes[t.which];
            if (t.kind == tag("RLPA") && t.target < 10) x.v[t.target] = v;
            else if (t.kind == tag("RLVC") && t.target < 17) x.colors[t.target] = std::clamp(v, 0.0f, 255.0f);
            else if (t.kind == tag("RLVI")) x.visible = v != 0;
        }
    }
}

// ---- drawing
void WiiLayout::draw(System &s, const Area &a, bool wide, float seen_w, float seen_h) {
    Commands c;
    // what's the same for all of it
    c.bp(0x20, (342 + a.y) | (342 + a.x) << 12), c.bp(0x21, (342 + a.y + a.h - 1) | (342 + a.x + a.w - 1) << 12), c.bp(0x59, 171 | 171 << 10);
    c.bp(0x40, 0), c.bp(0x42, 0), c.bp(0x43, 0), c.bp(0xF1, 0), c.bp(0xF2, 0), c.bp(0xF5, 0), c.bp(0x66, 0);
    const float place[6] = {a.w / 2.0f, a.h / -2.0f, 16777215, 342 + a.x + a.w / 2.0f, 342 + a.y + a.h / 2.0f, 16777215};
    for (u32 k = 0; k < 6; k++) c.xf(0x101A + k, place[k]);
    const float flat[6] = {2 / seen_w, 0, 2 / seen_h, 0, -0.5f, -0.5f};
    for (u32 k = 0; k < 6; k++) c.xf(0x1020 + k, flat[k]);
    c.xf(0x1026, 1u), c.xf(0x1009, 1u), c.xf(0x1012, 0u), c.xf(0x1005, 0u);
    for (u32 k = 0; k < 12; k++) c.xf(k, k % 5 ? 0.0f : 1.0f), c.xf(240 + k, k % 5 ? 0.0f : 1.0f);  // the places as they are, the textures' too
    const u32 same = 60 << 6 | 60 << 12 | 60 << 18 | 60 << 24, more = 60 | 60 << 6 | 60 << 12 | 60 << 18;
    c.cp(0x30, same), c.cp(0x40, more), c.xf(0x1018, same), c.xf(0x1019, more);
    for (u32 k = 0; k < 8; k++) c.xf(0x1040 + k, (5 + k) << 7);  // each coordinate, of a vertex's own

    struct Whole { float m[3][4]; float alpha; bool on; };
    std::vector<Whole> all(panes.size());
    for (u32 n = 0; n < panes.size(); n++) {
        const Pane &p = panes[n];
        static const Whole none{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}, 1, true};
        const Whole &o = p.parent < 0 ? none : all[p.parent];
        // its size, then turned about x, y and z, then moved, all inside the one that has it
        float r[3][4];
        const float d = 0.01745329252f, cx = std::cos(p.v[3] * d), sx = std::sin(p.v[3] * d), cy = std::cos(p.v[4] * d), sy = std::sin(p.v[4] * d), cz = std::cos(p.v[5] * d), sz = std::sin(p.v[5] * d);
        const float w = p.v[6] * (wide && p.narrow ? 608.0f / 832.0f : 1), h = p.v[7];
        r[0][0] = w * cy * cz, r[0][1] = h * (sx * sy * cz - cx * sz), r[0][2] = cx * sy * cz + sx * sz, r[0][3] = p.v[0];
        r[1][0] = w * cy * sz, r[1][1] = h * (sx * sy * sz + cx * cz), r[1][2] = cx * sy * sz - sx * cz, r[1][3] = p.v[1];
        r[2][0] = w * -sy, r[2][1] = h * sx * cy, r[2][2] = cx * cy, r[2][3] = p.v[2];
        Whole &x = all[n];
        for (u32 i = 0; i < 3; i++) for (u32 j = 0; j < 4; j++) x.m[i][j] = o.m[i][0] * r[0][j] + o.m[i][1] * r[1][j] + o.m[i][2] * r[2][j] + (j == 3 ? o.m[i][3] : 0);
        x.on = o.on && p.visible, x.alpha = o.alpha * (p.passes ? p.colors[16] / 255 : 1);
        const float seen = o.alpha * p.colors[16] / 255;
        if (!x.on || p.material < 0 || seen <= 0) continue;
        const Material &m = materials[p.material];
        // its textures
        const u32 maps = std::min<u32>(m.maps.size(), 8);
        bool lacks = false;
        for (u32 k = 0; k < maps; k++) {
            if (m.maps[k].texture >= textures.size() || !textures[m.maps[k].texture].at) { lacks = true; break; }
            const Texture &t = textures[m.maps[k].texture];
            const u32 at = (k & 4 ? 0xA0 : 0x80) + (k & 3);
            c.bp(at, (m.maps[k].wrap_s | m.maps[k].wrap_t << 2) | 1 << 4 | 4 << 5), c.bp(at + 4, 0), c.bp(at + 8, (t.w - 1) | (t.h - 1) << 10 | t.format << 20), c.bp(at + 0x14, t.at >> 5);
            if (t.color_count) c.bp(0x64, t.colors >> 5), c.bp(0x65, 64 * k | (2 * t.color_count / 32) << 10), c.bp(at + 0x18, 64 * k | t.color_format << 10);
        }
        if (lacks) continue;
        // where in them each corner is
        const u32 gens = m.gens.empty() ? maps : m.gens.size() / 4;
        static const u32 k_corner[4] = {0, 1, 3, 2};  // (they come by rows; a four-sided figure goes round)
        const float left = -(p.origin % 3) * 0.5f * p.v[8], top = (p.origin / 3) * 0.5f * p.v[9];
        float coords[8][4][2];
        for (u32 g = 0; g < std::min(gens, 8u); g++) {
            const u32 from = m.gens.empty() ? 4 + g : m.gens[4 * g + 1], matrix = m.gens.empty() ? 30 + 3 * g : m.gens[4 * g + 2], turn = (matrix - 30) / 3;
            for (u32 k = 0; k < 4; k++) {
                float u = 0, v = 0;
                if (from >= 4 && from < 4 + p.sets) u = p.coords[from - 4][2 * k], v = p.coords[from - 4][2 * k + 1];
                else if (!from) u = left + (k & 1) * p.v[8], v = top - (k >> 1) * p.v[9];
                if (matrix >= 30 && matrix < 60 && 5 * turn + 5 <= m.turns.size()) {  // turned and made larger about their middle
                    const float *t = &m.turns[5 * turn], co = std::cos(t[2] * d), si = std::sin(t[2] * d), x = (u - 0.5f) * t[3], y = (v - 0.5f) * t[4];
                    u = co * x - si * y + 0.5f + t[0], v = si * x + co * y + 0.5f + t[1];
                }
                coords[g][k][0] = u, coords[g][k][1] = v;
            }
        }
        // the combiner: the material's own stages, or what those without get: between two colours by the textures, and the corners' colours over that
        std::vector<u8> stages = m.stages;
        if (stages.empty()) {
            const auto stage = [&](std::initializer_list<u8> b) { stages.insert(stages.end(), b), stages.insert(stages.end(), 16 - b.size(), 0); };
            if (!maps) stage({0xFF, 4, 0xFF, 0, 0x4F, 0xFA, 0, 1, 0x27, 0x75, 0, 1});
            else {
                stage({0, 0xFF, 0, 0, 0xFF, 0x8F, 0, 1, 0x77, 0x47, 0, 1});
                for (u8 k = 1; k < maps; k++) stage({k, 0xFF, k, 0, 0x08, 0xFE, 0, 0xF9, 0x04, 0x76, 0, 0xF9});
                stage({0xFF, 0xFF, 0xFF, 0, 0x42, 0xF0, 0, 1, 0x21, 0x70, 0, 1});
                stage({0xFF, 4, 0xFF, 0, 0x0F, 0xFA, 0, 1, 0x07, 0x75, 0, 1});
            }
        }
        const u32 n_stages = std::min<u32>(stages.size() / 16, 16);
        c.bp(0, std::min(gens, 8u) | 1 << 4 | (n_stages - 1) << 10), c.xf(0x103F, std::min(gens, 8u));
        u32 order[8]{}, select[8]{}, scale_of[8]{};
        for (u32 n = 0; n < n_stages; n++) {
            const u8 *t = &stages[16 * n];
            const u32 coord = t[0], ras = t[1], map = t[2], half = n & 1 ? 12 : 0;
            const u32 lit = ras == 4 ? 0 : ras == 5 ? 1 : ras == 7 ? 5 : ras == 8 ? 6 : 7;
            order[n / 2] |= ((map < 8 ? map | 1 << 6 : 0) | (coord < 8 ? coord << 3 : 0) | lit << 7) << half;
            if (map < maps && coord < 8) scale_of[coord] = map + 1;
            select[n / 2] |= (t[7] >> 3 | (t[11] >> 3) << 5) << (n & 1 ? 14 : 4);
            const auto how = [](u32 op, u32 end) {  // adding or subtracting, or comparing
                const u32 kind = op & 15, rest = (end & 1) << 19 | (end >> 1 & 3) << 22;
                return rest | (kind < 8 ? (op >> 4 & 3) << 16 | (kind & 1) << 18 | (op >> 6 & 3) << 20 : 3 << 16 | (kind & 1) << 18 | (kind >> 1 & 3) << 20);
            };
            c.bp(0xC0 + 2 * n, (t[5] >> 4 & 15) | (t[5] & 15) << 4 | (t[4] >> 4 & 15) << 8 | (t[4] & 15) << 12 | how(t[6], t[7]));
            c.bp(0xC1 + 2 * n, (t[3] >> 1 & 3) | (t[3] >> 3 & 3) << 2 | (t[9] >> 4 & 7) << 4 | (t[9] & 7) << 7 | (t[8] >> 4 & 7) << 10 | (t[8] & 7) << 13 | how(t[10], t[11]));
            c.bp(0x10 + n, 0);
        }
        for (u32 k = 0; k < 8; k++) {
            const u32 table = m.swap[k / 2] >> (k & 1 ? 4 : 0) & 15;
            c.bp(0xF6 + k, select[k] | table);
            if (2 * k < n_stages) c.bp(0x28 + k, order[k]);
            if (scale_of[k]) { const Texture &t = textures[m.maps[scale_of[k] - 1].texture]; c.bp(0x30 + 2 * k, t.w - 1), c.bp(0x31 + 2 * k, t.h - 1); }
        }
        const auto whole = [](float v) { return (u32)(s32)std::lround(v); };
        for (u32 k = 0; k < 3; k++) { const float *x = m.colors + 4 + 4 * k; c.bp(0xE2 + 2 * k, (whole(x[0]) & 0x7FF) | (whole(x[3]) & 0x7FF) << 12), c.bp(0xE3 + 2 * k, (whole(x[2]) & 0x7FF) | (whole(x[1]) & 0x7FF) << 12); }
        for (u32 k = 0; k < 4; k++) { const float *x = m.colors + 16 + 4 * k; c.bp(0xE0 + 2 * k, whole(x[0]) | whole(x[3]) << 12 | 1 << 23), c.bp(0xE1 + 2 * k, whole(x[2]) | whole(x[1]) << 12 | 1 << 23); }
        c.bp(0xF3, m.compare[2] | m.compare[3] << 8 | (m.compare[0] & 7) << 16 | (m.compare[0] >> 4 & 7) << 19 | (m.compare[1] & 3) << 22);
        c.bp(0x41, (m.blend[0] == 1 || m.blend[0] == 3) | (m.blend[0] == 2) << 1 | 3 << 3 | (m.blend[2] & 7) << 5 | (m.blend[1] & 7) << 8 | (m.blend[0] == 3) << 11 | (m.blend[3] & 15) << 12);
        c.xf(0x100C, whole(m.colors[0]) << 24 | whole(m.colors[1]) << 16 | whole(m.colors[2]) << 8 | whole(m.colors[3]));
        c.xf(0x100E, (u32)(m.channel[0] & 1)), c.xf(0x1010, (u32)(m.channel[1] & 1));
        // the four corners
        const u32 sets = std::min(gens, 8u);
        c.cp(0x50, 1 << 9 | 1 << 13), c.cp(0x60, (1u << 2 * sets) / 3), c.xf(0x1008, 1 | sets << 4);
        const auto kind = [&](u32 k, u32 shift) { return k < sets ? 9u << shift : 0u; };  // (two numbers each)
        c.cp(0x70, 1 | 4 << 1 | 1 << 13 | 5 << 14 | kind(0, 21) | 1u << 30), c.cp(0x80, kind(1, 0) | kind(2, 9) | kind(3, 18) | kind(4, 27)), c.cp(0x90, kind(5, 5) | kind(6, 14) | kind(7, 23));
        c.u1(0x80), c.u2(4);
        for (u32 k : k_corner) {
            const float px = left + (k & 1) * p.v[8], py = top - (k >> 1) * p.v[9];
            c.f4(x.m[0][0] * px + x.m[0][1] * py + x.m[0][3]), c.f4(x.m[1][0] * px + x.m[1][1] * py + x.m[1][3]), c.f4(0);
            for (u32 j = 0; j < 4; j++) c.u1(whole(p.colors[4 * k + j] * (j == 3 ? seen : 1)));
            for (u32 g = 0; g < sets; g++) c.f4(coords[g][k][0]), c.f4(coords[g][k][1]);
        }
    }
    s.gx->feed(c.b.data(), c.b.size()), s.gx->flush();
}
