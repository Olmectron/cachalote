#include "textures.h"

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../front/picture.h"
#include "../gx/render.h"
#include "../hw/platform.h"

// ---- the sum in the files' names: XXH64, as its author describes it
static constexpr u64 P1 = 0x9E3779B185EBCA87, P2 = 0xC2B2AE3D27D4EB4F, P3 = 0x165667B19E3779F9, P4 = 0x85EBCA77C2B2AE63, P5 = 0x27D4EB2F165667C5;
static u64 turned(u64 v, u32 n) { return v << n | v >> (64 - n); }
static u64 step(u64 a, u64 v) { return turned(a + v * P2, 31) * P1; }
template <class T> static T word(const u8 *p) { T v; return memcpy(&v, p, sizeof v), v; }
u64 xxh64(const u8 *p, size_t n, u64 seed) {
    const u8 *const end = p + n;
    u64 h = seed + P5;
    if (n >= 32) {
        u64 a[4] = {seed + P1 + P2, seed + P2, seed, seed - P1};
        for (; p + 32 <= end; p += 32) for (u32 k = 0; k < 4; k++) a[k] = step(a[k], word<u64>(p + 8 * k));
        h = turned(a[0], 1) + turned(a[1], 7) + turned(a[2], 12) + turned(a[3], 18);
        for (const u64 v : a) h = (h ^ step(0, v)) * P1 + P4;
    }
    h += n;
    for (; p + 8 <= end; p += 8) h = turned(h ^ step(0, word<u64>(p)), 27) * P1 + P4;
    if (p + 4 <= end) h = turned(h ^ word<u32>(p) * P1, 23) * P2 + P3, p += 4;
    for (; p < end; p++) h = turned(h ^ *p * P5, 11) * P1;
    h = (h ^ h >> 33) * P2, h = (h ^ h >> 29) * P3;
    return h ^ h >> 32;
}

// ---- names
std::string Textures::Name::text() const {
    char t[112];
    int n = snprintf(t, sizeof t, "tex1_%ux%u%s_%016llx", w, h, mips ? "_m" : "", (unsigned long long)hash);
    if (format >= 8 && format <= 10) n += snprintf(t + n, sizeof t - n, "_%016llx", (unsigned long long)colors);
    snprintf(t + n, sizeof t - n, "_%u", format);
    return t;
}
bool Textures::read_name(const std::string &file, Name &n, u32 &mip) {
    const size_t dot = file.rfind('.');
    if (file.compare(0, 5, "tex1_") || dot == std::string::npos || (strcasecmp(&file[dot], ".png") && strcasecmp(&file[dot], ".dds"))) return false;
    std::vector<std::string> part;
    for (size_t at = 5; at <= dot;) { const size_t to = std::min(file.find('_', at), dot); part.push_back(file.substr(at, to - at)), at = to + 1; }
    n = {}, mip = 0;
    unsigned w = 0, h = 0;
    if (part.size() < 3 || sscanf(part[0].c_str(), "%ux%u", &w, &h) != 2 || !w || !h || w > 1024 || h > 1024) return false;
    n.w = w, n.h = h;
    if (part.back().compare(0, 3, "mip") == 0) mip = atoi(part.back().c_str() + 3), part.pop_back();
    if (part.back() == "arb") part.pop_back();
    size_t k = 1;
    if (part.size() > k && part[k] == "m") n.mips = true, k++;
    if (part.size() != k + 2 && part.size() != k + 3) return false;
    char *end;
    const auto sum = [&](const std::string &s, u64 &v, bool &whatever) { return s == "$" ? (whatever = true) : (v = strtoull(s.c_str(), &end, 16), s.size() == 16 && !*end); };
    if (!sum(part[k++], n.hash, n.any)) return false;
    if (part.size() > k + 1 && !sum(part[k++], n.colors, n.any_colors)) return false;
    return n.format = strtoul(part[k].c_str(), &end, 10), !part[k].empty() && !*end;
}
Textures::Name Textures::name_of(const u8 *p, u32 bytes, u32 w, u32 h, u32 format, bool mips, const u8 *tlut) {
    Name n;
    n.w = w, n.h = h, n.format = format, n.mips = mips, n.hash = xxh64(p, bytes);
    if (!tlut) return n;
    u32 least = 0xFFFF, most = 0;  // (only the colors it uses count)
    const auto uses = [&](u32 v) { least = std::min(least, v), most = std::max(most, v); };
    if (format == 8) for (u32 k = 0; k < bytes; k++) uses(p[k] & 15), uses(p[k] >> 4);
    else if (format == 9) for (u32 k = 0; k < bytes; k++) uses(p[k]);
    else for (u32 k = 0; k + 2 <= bytes; k += 2) uses(be16(p + k) & 0x3FFF);
    return n.colors = xxh64(tlut + 2 * least, 2 * (most + 1 - least)), n;
}

// ---- files
std::vector<std::string> Textures::folders(const std::string &home, const std::string &id) {
    std::vector<std::string> v;
    const std::string all = home + "/Load/Textures/";
    struct stat st;
    const auto there = [&](const std::string &p) { return !stat(p.c_str(), &st); };
    for (const std::string &n : {id, id.substr(0, 3)}) if (!n.empty() && there(all + n) && (v.empty() || v[0] != all + n)) v.push_back(all + n);
    // (or a folder with any name, that says inside which games it's for)
    if (DIR *d = opendir(all.c_str())) {
        while (const dirent *e = readdir(d)) if (e->d_name[0] != '.' && id != e->d_name && id.compare(0, 3, e->d_name))
            if (const std::string to = all + e->d_name; there(to + "/gameids/" + id + ".txt") || there(to + "/gameids/" + id.substr(0, 3) + ".txt")) v.push_back(to);
        closedir(d);
    }
    return v;
}
static u32 le(const u8 *p) { return word<u32>(p); }
static bool read_dds(const std::vector<u8> &f, Textures::Image &to, std::string &why) {
    using Image = Textures::Image;
    if (f.size() < 128 || le(&f[4]) != 124) return why = "it isn't a whole file", false;
    to.h = le(&f[12]), to.w = le(&f[16]);
    const u32 levels = std::max(1u, le(&f[8]) & 0x20000 ? le(&f[28]) : 1), flags = le(&f[80]), code = le(&f[84]);
    size_t at = 128;
    bool blue_first = false;
    if (flags & 4) {
        if (code == 0x31545844) to.kind = Image::BC1;
        else if (code == 0x33545844) to.kind = Image::BC2;
        else if (code == 0x35545844) to.kind = Image::BC3;
        else if (code == 0x30315844 && f.size() >= 148) {
            const u32 x = le(&f[128]);
            at = 148;
            if (x == 28 || x == 29 || x == 87 || x == 91) to.kind = Image::RGBA, blue_first = x >= 87;
            else if (x == 71 || x == 72) to.kind = Image::BC1;
            else if (x == 74 || x == 75) to.kind = Image::BC2;
            else if (x == 77 || x == 78) to.kind = Image::BC3;
            else if (x == 98 || x == 99) to.kind = Image::BC7;
            else return why = "its format isn't one of those that can be read", false;
        } else return why = "its format isn't one of those that can be read", false;
    } else if (le(&f[88]) == 32 && (le(&f[92]) == 0xFF0000 || le(&f[92]) == 0xFF)) blue_first = le(&f[92]) == 0xFF0000;
    else return why = "its format isn't one of those that can be read", false;
    if (!to.w || !to.h || to.w > 8192 || to.h > 8192 || (to.kind != Image::RGBA && ((to.w | to.h) & 3))) return why = "its size can't be", false;
    size_t all = 0;
    for (u32 l = 0; l < std::min(levels, 14u) && (l == 0 || to.w >> l || to.h >> l); l++) {
        const u32 n = Image::size_of(to.kind, std::max(1u, to.w >> l), std::max(1u, to.h >> l));
        if (at + all + n > f.size()) break;
        to.at.push_back(all), all += n;
    }
    if (to.at.empty()) return why = "it isn't a whole file", false;
    to.bytes.assign(f.begin() + at, f.begin() + at + all);
    if (blue_first) for (size_t k = 0; k + 4 <= all; k += 4) std::swap(to.bytes[k], to.bytes[k + 2]);
    if (to.kind == Image::RGBA && flags && !(flags & 5)) for (size_t k = 3; k < all; k += 4) to.bytes[k] = 255;  // (no alpha in it)
    return true;
}
bool Textures::read_image(const std::vector<u8> &f, Image &to, std::string &why) {
    to = {};
    if (f.size() > 4 && !memcmp(f.data(), "DDS ", 4)) return read_dds(f, to, why);
    int w = 0, h = 0;
    std::vector<u32> px;
    if (!picture::read(f.data(), f.size(), w, h, px, why, 1)) return false;
    to.w = w, to.h = h, to.at = {0}, to.bytes.resize(4 * px.size());
    return memcpy(to.bytes.data(), px.data(), to.bytes.size()), true;
}
static bool read_file(const std::string &path, std::vector<u8> &to) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    to.resize(n > 0 && n < 256 << 20 ? n : 0);
    setvbuf(f, nullptr, _IONBF, 0);
    const bool fine = !to.empty() && fread(to.data(), 1, to.size(), f) == to.size();
    return fclose(f), fine;
}

// ---- the thread's
Textures::Textures(const std::string &home, const std::string &id, bool use, bool keep) : use(use), keeps(keep), home(home), id(id) {
    thread = std::thread([this] { plat_slow_starts(), run(); });
}
Textures::~Textures() {
    over = true;
    { std::unique_lock l(mutex); }
    comes.notify_all(), thread.join();
}
void Textures::look(const std::string &folder, u32 deep) {
    std::vector<std::string> in;
    std::vector<std::tuple<Name, u32, std::string>> smaller;
    if (DIR *d = opendir(folder.c_str())) {
        while (const dirent *e = readdir(d)) {
            if (over) break;
            const std::string name = e->d_name;
            Name n;
            u32 mip;
            if (name[0] == '.') continue;
            if (!read_name(name, n, mip)) { if (name.find('.') == std::string::npos || name.compare(0, 5, "tex1_")) in.push_back(name); continue; }
            wild |= n.any || n.any_colors;
            if (mip) { smaller.push_back({n, mip, folder + "/" + name}); continue; }
            File &f = index[n];
            if (f.path.empty() || !strcasecmp(&name[name.size() - 4], ".dds")) f.path = folder + "/" + name, files++;
        }
        closedir(d);
    }
    for (auto &[n, mip, path] : smaller) if (const auto it = index.find(n); it != index.end()) it->second.smaller.push_back({mip, path});
    if (deep) for (const std::string &n : in) if (const size_t dot = n.rfind('.'); dot == std::string::npos || n.size() - dot > 5) look(folder + "/" + n, deep - 1);
}
const Textures::File *Textures::find(const Name &n) const {
    if (const auto it = index.find(n); it != index.end()) return &it->second;
    if (wild) for (u32 k = 0; k < 2; k++) {
        Name o = n;
        if (k) o.colors = 0, o.any_colors = true; else o.hash = 0, o.any = true;
        if (const auto it = index.find(o); it != index.end()) return &it->second;
    }
    return nullptr;
}
void Textures::run() {
    if (use) {
        const u64 t0 = ticks_now();
        for (const std::string &f : folders(home, id)) look(f, 6);
        for (auto &[n, f] : index) std::sort(f.smaller.begin(), f.smaller.end());
        if (!index.empty()) LOG("[textures] %u of a pack, their names in %.2f s\n", files.load(), (ticks_now() - t0) / (double)ticks_second());
        std::unique_lock l(mutex);
        ready = true;
        for (Job &j : early) if (find(j.n)) jobs.push_back(std::move(j));
        early = {};
    }
    for (;;) {
        Job j;
        {
            std::unique_lock l(mutex);
            comes.wait(l, [&] { return over || !jobs.empty(); });
            if (over) return;
            j = std::move(jobs.front()), jobs.pop_front();
        }
        if (j.raw.empty()) load(j); else save(j);
    }
}
// Half as large, each point the mean of four
static void halve(const u8 *from, u32 w, u32 h, u8 *to) {
    const u32 tw = std::max(1u, w / 2), th = std::max(1u, h / 2);
    for (u32 y = 0; y < th; y++) {
        const u8 *const a = from + 4 * w * std::min(2 * y, h - 1), *const b = from + 4 * w * std::min(2 * y + 1, h - 1);
        for (u32 x = 0; x < tw; x++, to += 4) {
            const u32 l = 4 * std::min(2 * x, w - 1), r = 4 * std::min(2 * x + 1, w - 1);
            // (a color nothing's seen of doesn't count: it'd be an edge of another color)
            const u32 al = a[l + 3], ar = a[r + 3], bl = b[l + 3], br = b[r + 3], all = al + ar + bl + br;
            for (u32 c = 0; c < 3; c++) to[c] = all ? (a[l + c] * al + a[r + c] * ar + b[l + c] * bl + b[r + c] * br + all / 2) / all : (a[l + c] + a[r + c] + b[l + c] + b[r + c]) / 4;
            to[3] = (all + 2) / 4;
        }
    }
}
void Textures::load(const Job &j) {
    {
        std::unique_lock l(mutex);
        if (const auto it = has.find(j.n); it != has.end()) return void(done.push_back({j.who, it->second->image}));
    }
    const File *const f = find(j.n);
    if (!f) return;
    auto image = std::make_shared<Image>();
    std::vector<u8> file;
    std::string why = "it can't be read";
    if (!read_file(f->path, file) || !read_image(file, *image, why)) {
        LOG("[textures] %s: %s\n", f->path.c_str(), why.c_str());
        std::unique_lock l(mutex);
        return void(without.insert(j.n));
    }
    Image &i = *image;
    // Points nobody can see: more than eight for each of the game's, or than the chip takes
    while (i.kind != Image::RGBA && i.at.size() > 1 && (i.w > 4096 || i.h > 4096 || i.w > 8u * j.n.w) && !(i.w >> 1 & 3) && !(i.h >> 1 & 3)) {
        i.bytes.erase(i.bytes.begin(), i.bytes.begin() + i.at[1]), i.at.erase(i.at.begin()), i.w /= 2, i.h /= 2;
        for (const u32 first = i.at[0]; u32 &a : i.at) a -= first;
    }
    if (i.kind == Image::RGBA) {
        i.at.resize(1);
        while (i.w > 4096 || i.h > 4096 || i.w > 8u * j.n.w) {
            std::vector<u8> half(4 * std::max(1u, i.w / 2) * std::max(1u, i.h / 2));
            halve(i.bytes.data(), i.w, i.h, half.data()), i.bytes = std::move(half), i.w = std::max(1u, i.w / 2), i.h = std::max(1u, i.h / 2);
        }
        i.bytes.resize(4 * i.w * i.h);
        // Its smaller ones: the pack's own, or made here if the game's has them. As many as to be as small as its smallest
        u32 more = 0;
        while ((u32)j.n.w << more < i.w) more++;
        for (u32 l = 1; j.levels > 1 && l < j.levels + more && (i.w >> l || i.h >> l); l++) {
            const u32 w = std::max(1u, i.w >> l), h = std::max(1u, i.h >> l), at = i.bytes.size();
            i.bytes.resize(at + 4 * w * h);
            Image own;
            const auto it = std::find_if(f->smaller.begin(), f->smaller.end(), [&](const auto &s) { return s.first == l; });
            if (it != f->smaller.end() && read_file(it->second, file) && read_image(file, own, why) && own.kind == Image::RGBA && own.w == w && own.h == h) memcpy(&i.bytes[at], own.bytes.data(), 4 * w * h);
            else halve(&i.bytes[i.at.back()], std::max(1u, i.w >> (l - 1)), std::max(1u, i.h >> (l - 1)), &i.bytes[at]);
            i.at.push_back(at);
        }
    }
    read++;
    std::unique_lock l(mutex);
    done.push_back({j.who, image});
    recent.push_front({j.n, image}), has[j.n] = recent.begin(), holds += i.bytes.size();
    while (holds > cached && recent.size() > 1) holds -= recent.back().image->bytes.size(), has.erase(recent.back().n), recent.pop_back();
}
// (as they are, not packed: it's quick, and who works on them writes them again)
void Textures::save(const Job &j) {
    const std::string to = home + "/Dump/Textures/" + id;
    for (size_t k = home.size() + 1; k != std::string::npos; k = to.find('/', k + 1)) mkdir(to.substr(0, k).c_str(), 0777);
    mkdir(to.c_str(), 0777);
    const std::string path = to + "/" + j.n.text() + ".png";
    struct stat st;
    if (!stat(path.c_str(), &st)) return;
    const u32 w = j.n.w, h = j.n.h;
    std::vector<u8> px(4 * w * h), z = {0x78, 1}, out;
    decode_texture(px.data(), j.raw.data(), w, h, j.n.format, j.tlut.data(), j.levels);
    std::vector<u8> rows;
    for (u32 y = 0; y < h; y++) rows.push_back(0), rows.insert(rows.end(), &px[4 * w * y], &px[4 * w * y] + 4 * w);
    u32 a = 1, b = 0;
    for (const u8 v : rows) a = (a + v) % 65521, b = (b + a) % 65521;
    for (size_t k = 0; k < rows.size(); k += 65535) {
        const u32 n = std::min<size_t>(65535, rows.size() - k);
        z.insert(z.end(), {(u8)(k + n == rows.size()), (u8)n, (u8)(n >> 8), (u8)~n, (u8)(~n >> 8)}), z.insert(z.end(), &rows[k], &rows[k] + n);
    }
    z.insert(z.end(), {(u8)(b >> 8), (u8)b, (u8)(a >> 8), (u8)a});
    static const auto table = [] { std::array<u32, 256> t; for (u32 k = 0; k < 256; k++) { u32 c = k; for (u32 n = 0; n < 8; n++) c = c & 1 ? 0xEDB88320 ^ c >> 1 : c >> 1; t[k] = c; } return t; }();
    const auto be = [&](u32 v) { out.insert(out.end(), {(u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v}); };
    const auto chunk = [&](const char *kind, const std::vector<u8> &d) {
        be(d.size());
        const size_t from = out.size();
        out.insert(out.end(), kind, kind + 4), out.insert(out.end(), d.begin(), d.end());
        u32 c = ~0u;
        for (size_t k = from; k < out.size(); k++) c = table[(c ^ out[k]) & 255] ^ c >> 8;
        be(~c);
    };
    out = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    chunk("IHDR", {(u8)(w >> 24), (u8)(w >> 16), (u8)(w >> 8), (u8)w, (u8)(h >> 24), (u8)(h >> 16), (u8)(h >> 8), (u8)h, 8, 6, 0, 0, 0}), chunk("IDAT", z), chunk("IEND", {});
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return LOG("[textures] %s can't be written\n", path.c_str());
    kept += fwrite(out.data(), 1, out.size(), f) == out.size(), fclose(f);
}

// ---- the program's
Textures::Got Textures::get(const Name &n, Asked who, u32 levels) {
    if (!use || (ready && index.empty())) return nullptr;
    std::unique_lock l(mutex);
    if (!ready) return early.push_back({n, who, levels, {}, {}}), nullptr;
    if (const auto it = has.find(n); it != has.end()) return recent.splice(recent.begin(), recent, it->second), it->second->image;
    if (without.contains(n) || !find(n)) return nullptr;
    jobs.push_back({n, who, levels, {}, {}});
    return l.unlock(), comes.notify_all(), nullptr;
}
bool Textures::next(Asked &who, Got &image) {
    if (!use) return false;
    std::unique_lock l(mutex);
    if (done.empty()) return false;
    return who = done.front().first, image = std::move(done.front().second), done.pop_front(), true;
}
void Textures::keep(const Name &n, const u8 *p, u32 bytes, const u8 *tlut, u32 tlut_format) {
    if (!keeps || !written.insert(n).second) return;
    static constexpr u32 colors[3] = {32, 512, 32768};
    Job j{n, {}, tlut_format, {p, p + bytes}, {}};
    if (tlut) j.tlut.assign(tlut, tlut + colors[n.format - 8]);
    std::unique_lock l(mutex);
    if (jobs.size() < 4096) jobs.push_back(std::move(j)); else written.erase(n);
    l.unlock(), comes.notify_all();
}
