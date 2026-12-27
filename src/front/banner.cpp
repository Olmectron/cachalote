#include "banner.h"

#include <algorithm>

#include "../gx/render.h"

namespace {
// Reading that never goes past the end: what isn't there is zero
struct View {
    const u8 *p;
    size_t n;
    u32 b(size_t at) const { return at < n ? p[at] : 0; }
    u32 h(size_t at) const { return b(at) << 8 | b(at + 1); }
    u32 w(size_t at) const { return h(at) << 16 | h(at + 2); }
    bool is(size_t at, const char *magic) const { return at + 4 <= n && !memcmp(p + at, magic, 4); }
    u32 lh(size_t at) const { return b(at) | b(at + 1) << 8; }
    u32 lw(size_t at) const { return lh(at) | lh(at + 2) << 16; }
};
void utf8(std::string &to, u32 c) {
    if (c < 0x80) to += (char)c;
    else if (c < 0x800) to += (char)(0xC0 | c >> 6), to += (char)(0x80 | (c & 63));
    else to += (char)(0xE0 | c >> 12), to += (char)(0x80 | (c >> 6 & 63)), to += (char)(0x80 | (c & 63));
}
// A GameCube's text: Latin letters, or Shift-JIS on Japanese discs, of which only what's ASCII is kept
std::string old_text(const View &v, size_t at, u32 most, bool japanese) {
    std::string t;
    for (u32 k = 0; k < most && v.b(at + k); k++) {
        const u32 c = v.b(at + k);
        if (c == '\n' || c == '\r') t += ' ';
        else if (c < 0x80) t += (char)c;
        else if (!japanese) utf8(t, c);
        else if (c < 0xA0 || c >= 0xE0) k++;
    }
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t;
}
std::string wide_text(const View &v, size_t at, u32 most) {
    std::string t;
    for (u32 k = 0; k < most && v.h(at + 2 * k); k++) utf8(t, v.h(at + 2 * k));
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t;
}
// The Wii's packing: bytes, and copies of 3 to 18 of those written up to 4096 before
bool unpack(const View &v, size_t at, std::vector<u8> &to) {
    if (v.b(at) != 0x10) return false;
    const u32 size = v.b(at + 1) | v.b(at + 2) << 8 | v.b(at + 3) << 16;
    if (size > 32 << 20) return false;
    to.clear(), to.reserve(size), at += 4;
    while (to.size() < size && at < v.n) {
        for (u32 bits = v.b(at++), k = 0; k < 8 && to.size() < size; k++, bits <<= 1) {
            if (!(bits & 0x80)) { to.push_back(v.b(at++)); continue; }
            const u32 c = v.h(at), back = (c & 0xFFF) + 1;
            if (back > to.size()) return false;
            for (u32 n = std::min<u32>((c >> 12) + 3, size - to.size()); n--;) to.push_back(to[to.size() - back]);
            at += 2;
        }
    }
    return to.size() == size;
}
// One of the three files: behind a checksum, perhaps packed
std::vector<u8> inner(const View &v) {
    size_t at = v.is(0, "IMD5") ? 0x20 : 0;
    std::vector<u8> out;
    if (v.is(at, "LZ77")) { if (!unpack(v, at + 4, out)) out.clear(); }
    else if (at < v.n) out.assign(v.p + at, v.p + v.n);
    return out;
}
}  // namespace

std::vector<Archived> archive_files(const u8 *p, size_t size) {
    const View v{p, size};
    std::vector<Archived> out;
    if (v.w(0) != 0x55AA382D) return out;
    const size_t root = v.w(4), n = v.w(root + 8), names = root + 12 * n;
    if (names > size) return out;
    std::vector<std::pair<u32, std::string>> dirs{{(u32)n, ""}};  // each open folder's end
    for (u32 k = 1; k < n; k++) {
        while (dirs.size() > 1 && k >= dirs.back().first) dirs.pop_back();
        const size_t e = root + 12 * k;
        std::string path = dirs.back().second;
        for (size_t c = names + (v.w(e) & 0xFFFFFF); v.b(c); c++) path += (char)v.b(c);
        if (v.b(e)) dirs.push_back({v.w(e + 8), path + "/"});
        else if ((u64)v.w(e + 4) + v.w(e + 8) <= size) out.push_back({path, v.w(e + 4), v.w(e + 8)});
    }
    return out;
}

bool read_banner(const std::vector<u8> &file, bool wii, bool japanese, Banner &to) {
    const View v{file.data(), file.size()};
    to = {};
    if (!wii) {
        if ((!v.is(0, "BNR1") && !v.is(0, "BNR2")) || v.n < 0x1820 + 0x140) return false;
        std::vector<u8> rgba(4 * 96 * 32);
        decode_texture(rgba.data(), v.p + 0x20, 96, 32, 5, nullptr, 0);
        to.picture.resize(96 * 32), memcpy(to.picture.data(), rgba.data(), rgba.size());
        const auto text = [&](u32 a, u32 na, u32 b, u32 nb) { const std::string t = old_text(v, 0x1820 + a, na, japanese); return t.empty() ? old_text(v, 0x1820 + b, nb, japanese) : t; };
        to.name = text(0x40, 0x40, 0, 0x20), to.maker = text(0x80, 0x40, 0x20, 0x20), to.about = text(0xC0, 0x80, 0xC0, 0);
        return true;
    }
    if (v.is(0x80, "IMET")) return read_banner(std::vector<u8>(file.begin() + 0x40, file.end()), wii, japanese, to);  // (the shop's have 64 bytes about who made them before)
    if (!v.is(0x40, "IMET")) return false;
    for (u32 language : {1, 0, 2, 3, 4, 5, 6, 9}) {  // (English first; each has two lines)
        to.name = wide_text(v, 0x5C + 84 * language, 21);
        const std::string more = wide_text(v, 0x5C + 84 * language + 42, 21);
        if (!to.name.empty() && !more.empty()) to.name += ' ';
        if (to.name += more; !to.name.empty()) break;
    }
    if (v.n < 0x600) return false;
    for (const Archived &a : archive_files(v.p + 0x600, v.n - 0x600)) {
        const View f{v.p + 0x600 + a.at, a.size};
        if (a.path.ends_with("banner.bin")) to.channel = inner(f);
        else if (a.path.ends_with("icon.bin")) to.icon = inner(f);
        else if (a.path.ends_with("sound.bin")) to.tune = inner(f);
    }
    return !to.channel.empty();
}
bool read_banner(Disc &d, Banner &to) {
    for (const Disc::File &f : d.files()) {
        if (strcasecmp(f.path.c_str(), "opening.bnr") || f.size > 16 << 20) continue;
        std::vector<u8> b(f.size);
        return d.read(f.at, b.data(), f.size) && read_banner(b, d.wii, d.id[3] == 'J', to);
    }
    return false;
}

// ---- the sound: the Wii's own kind, or a plain WAV or AIFF
bool read_tune(const std::vector<u8> &file, Tune &to) {
    const View v{file.data(), file.size()};
    to = {};
    const auto pcm = [&](size_t at, size_t bytes, u32 channels, bool big) {
        if (at >= v.n || !channels || channels > 2) return false;
        bytes = std::min(bytes, v.n - at);
        for (size_t k = 0; k + 2 * channels <= bytes; k += 2 * channels)
            for (u32 c = 0; c < 2; c++) { const size_t a = at + k + 2 * (c % channels); to.stereo.push_back((s16)(big ? v.h(a) : v.lh(a))); }
        return !to.stereo.empty() && to.rate;
    };
    if (v.is(0, "BNS ")) {
        const size_t info = v.w(0x10) + 8, data = v.w(0x18) + 8;
        const u32 channels = v.b(info + 2), n = v.w(info + 0xC);
        if (v.b(info) || !channels || channels > 2 || n > 48000 * 600) return false;
        to.rate = v.h(info + 4), to.stereo.resize(2 * n);
        if (v.b(info + 1)) to.again = std::min(v.w(info + 8), n);
        for (u32 c = 0; c < channels; c++) {  // eight bytes for fourteen samples: how the next is guessed from the last two, and what's wrong with that
            const size_t channel = info + v.w(info + v.w(info + 0x10) + 4 * c), guess = info + v.w(channel + 4);
            size_t from = data + v.w(channel);
            s32 a = 0, b = 0;
            for (u32 k = 0; k < n; k += 14, from += 8) {
                const u32 head = v.b(from), which = head >> 4 & 7;
                const s32 x = (s16)v.h(guess + 4 * which), y = (s16)v.h(guess + 4 * which + 2);
                for (u32 j = 0; j < 14 && k + j < n; j++) {
                    const s32 d = (s32)(v.b(from + 1 + j / 2) << (j & 1 ? 28 : 24)) >> 28;
                    const s32 s = std::clamp(((d * (1 << (head & 15))) * 2048 + 1024 + x * a + y * b) >> 11, -32768, 32767);
                    b = a, a = s, to.stereo[2 * (k + j) + c] = s;
                    if (channels == 1) to.stereo[2 * (k + j) + 1] = s;
                }
            }
        }
        return n && to.rate;
    }
    if (v.is(0, "RIFF")) {
        u32 channels = 0;
        for (size_t at = 12; at + 8 <= v.n; at += 8 + (v.lw(at + 4) + 1 & ~1u)) {
            if (v.is(at, "fmt ")) { if (v.lh(at + 8) != 1 || v.lh(at + 22) != 16) return false; channels = v.lh(at + 10), to.rate = v.lw(at + 12); }
            if (v.is(at, "smpl") && v.lw(at + 36)) to.again = v.lw(at + 8 + 36 + 8);
            if (v.is(at, "data") && !pcm(at + 8, v.lw(at + 4), channels, false)) return false;
        }
        return !to.stereo.empty();
    }
    if (v.is(0, "FORM") && v.is(8, "AIFF")) {
        u32 channels = 0;
        size_t data = 0, bytes = 0;
        for (size_t at = 12; at + 8 <= v.n; at += 8 + (v.w(at + 4) + 1 & ~1u)) {
            if (v.is(at, "COMM")) { if (v.h(at + 14) != 16) return false; channels = v.h(at + 8), to.rate = v.w(at + 18) >> (0x401E - (v.h(at + 16) & 0x7FFF)); }  // (an 80-bit number)
            if (v.is(at, "SSND")) data = at + 16 + v.w(at + 8), bytes = v.w(at + 4) - 8;
        }
        return data && pcm(data, bytes, channels, true);
    }
    return false;
}
