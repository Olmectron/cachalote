#include "rom.h"

#include <algorithm>
#include <strings.h>

#include "../wiiu/inflate.h"

namespace n64 {
namespace {

u16 le16(const u8 *p) { return p[0] | p[1] << 8; }
u32 le32(const u8 *p) { return le16(p) | (u32)le16(p + 2) << 16; }

u32 crc(const u8 *p, size_t n) {
    static u32 table[256];
    if (!table[1]) for (u32 k = 0; k < 256; k++) {
        u32 c = k;
        for (int j = 0; j < 8; j++) c = c & 1 ? 0xEDB88320 ^ c >> 1 : c >> 1;
        table[k] = c;
    }
    u32 c = ~0u;
    while (n--) c = table[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}

bool has_end(const std::string &s, const char *e) { const size_t n = strlen(e); return s.size() > n && !strcasecmp(s.c_str() + s.size() - n, e); }
bool looks_right(const u8 *p) {
    const u32 v = be32(p);
    return v == 0x80371240 || v == 0x37804012 || v == 0x40123780;
}

// The largest file in a .zip whose name is one that's `wanted`
bool from_zip(FILE *f, u64 size, std::vector<u8> &out, std::string &why, u32 most, bool (*wanted)(const std::string &)) {
    std::vector<u8> tail(std::min<u64>(size, 66000));
    fseeko(f, size - tail.size(), SEEK_SET);
    if (tail.size() < 22 || fread(tail.data(), 1, tail.size(), f) != tail.size()) return why = "The file can't be read.", false;
    size_t end = tail.size() - 22;
    while (end && le32(&tail[end]) != 0x06054B50) end--;
    if (le32(&tail[end]) != 0x06054B50) return why = "It isn't a whole .zip file.", false;
    const u32 n = le16(&tail[end + 10]), bytes = le32(&tail[end + 12]), at = le32(&tail[end + 16]);
    std::vector<u8> list(bytes);
    fseeko(f, at, SEEK_SET);
    if (fread(list.data(), 1, bytes, f) != bytes) return why = "The file can't be read.", false;
    struct { u32 at = 0, packed = 0, whole = 0, how = 0; } best;
    for (size_t p = 0, k = 0; k < n && p + 46 <= bytes && le32(&list[p]) == 0x02014B50; k++) {
        const u32 name = le16(&list[p + 28]), more = le16(&list[p + 30]), note = le16(&list[p + 32]);
        if (p + 46 + name > bytes) break;
        const std::string is((const char *)&list[p + 46], name);
        if (!has_end(is, ".zip") && wanted(is) && le32(&list[p + 24]) > best.whole) best = {le32(&list[p + 42]), le32(&list[p + 20]), le32(&list[p + 24]), le16(&list[p + 10])};
        p += 46 + name + more + note;
    }
    if (!best.whole) return why = "There's no game of that kind in it.", false;
    u8 head[30];
    fseeko(f, best.at, SEEK_SET);
    if (fread(head, 1, 30, f) != 30) return why = "The file can't be read.", false;
    fseeko(f, best.at + 30 + le16(head + 26) + le16(head + 28), SEEK_SET);
    const u32 want = std::min(best.whole, most), take = most < best.whole ? std::min<u32>(best.packed, most + most / 2 + 1024) : best.packed;
    std::vector<u8> in(take);
    if (fread(in.data(), 1, take, f) != take) return why = "The file can't be read.", false;
    if (best.how == 0) { in.resize(std::min(want, take)), out = std::move(in); return true; }
    if (best.how != 8) return why = "It's packed in a way that isn't known.", false;
    out.assign(want, 0);
    Inflate z{in.data(), in.data() + in.size(), out.data(), out.data(), out.data() + want};
    const bool all = z.run();
    if (!all && want == best.whole) return why = "The .zip file is damaged.", false;
    return true;
}

}  // namespace

bool named_as_rom(const std::string &p) { return has_end(p, ".z64") || has_end(p, ".v64") || has_end(p, ".n64") || has_end(p, ".zip"); }

bool named_as_gb(const std::string &p) { return has_end(p, ".gb") || has_end(p, ".gbc") || has_end(p, ".sgb") || has_end(p, ".zip"); }
bool open_gb(const std::string &path, std::vector<u8> &to, std::string &why) {
    FILE *f = open_file(path.c_str(), "rb");
    if (!f) return why = "The file can't be opened.", false;
    fseeko(f, 0, SEEK_END);
    const u64 size = ftello(f);
    u8 first[4]{};
    fseeko(f, 0, SEEK_SET);
    bool ok = size >= 1024 && fread(first, 1, 4, f) == 4;
    if (ok && le32(first) == 0x04034B50) ok = from_zip(f, size, to, why, 8 << 20, named_as_gb);
    else if (ok) to.resize(std::min<u64>(size, 8 << 20)), fseeko(f, 0, SEEK_SET), ok = fread(to.data(), 1, to.size(), f) == to.size();
    return fclose(f), ok || (why = why.empty() ? "The file can't be read." : why, false);
}

bool open_rom(const std::string &path, Rom &r, std::string &why, bool head) {
    FILE *f = open_file(path.c_str(), "rb");
    if (!f) return why = "The file can't be opened.", false;
    fseeko(f, 0, SEEK_END);
    const u64 size = ftello(f);
    const u32 most = head ? 0x1000 : 0x10000000;
    u8 first[4]{};
    fseeko(f, 0, SEEK_SET);
    bool ok = size >= 0x1000 && fread(first, 1, 4, f) == 4;
    if (!ok) why = "The file is too small.";
    else if (le32(first) == 0x04034B50) ok = from_zip(f, size, r.data, why, most, named_as_rom);
    else {
        r.data.resize(std::min<u64>(size, most));
        fseeko(f, 0, SEEK_SET);
        ok = fread(r.data.data(), 1, r.data.size(), f) == r.data.size();
        if (!ok) why = "The file can't be read.";
    }
    fclose(f);
    if (!ok) return false;
    std::vector<u8> &d = r.data;
    if (d.size() < 0x1000 || !looks_right(d.data())) return why = "It isn't a Nintendo 64 game.", false;
    d.resize((d.size() + 3) & ~(size_t)3);
    const u32 mark = be32(d.data());
    if (mark == 0x37804012) for (size_t k = 0; k < d.size(); k += 4) { u32 v; memcpy(&v, &d[k], 4), v = (v & 0x00FF00FF) << 8 | (v >> 8 & 0x00FF00FF), memcpy(&d[k], &v, 4); }
    else if (mark == 0x40123780) for (size_t k = 0; k < d.size(); k += 4) { u32 v; memcpy(&v, &d[k], 4), v = __builtin_bswap32(v), memcpy(&d[k], &v, 4); }
    r.title.assign((const char *)&d[0x20], 20);
    while (!r.title.empty() && (r.title.back() == ' ' || !r.title.back())) r.title.pop_back();
    memcpy(r.id, &d[0x3B], 4), r.version = d[0x3F];
    for (char &c : r.id) if (&c != r.id + 4 && (c < '0' || c > 'z')) c = '_';
    // Those with the larger of the two chips for saves that are asked about by the same words: which one a cartridge has is said nowhere in it, and its program
    // wants to hear the one it knows. They're told by its name's two letters, mixed
    static constexpr u16 large[] = {0x0AEA, 0x1BA5, 0x1C65, 0x1CCB, 0x2C64, 0x2F0E, 0x388F, 0x3AD7, 0x3B3A, 0x3D1F, 0x3E9F, 0x4336, 0x77B0, 0x87AB, 0x96E2, 0xA370, 0xBBCA, 0xCD45, 0xD78A, 0xE781, 0xF967, 0xF96B, 0xFDA1};
    const u16 mixed = (d[0x3C] * 0x9E37u + d[0x3D] * 0x79B9u) >> 4;
    if (std::count(std::begin(large), std::end(large), mixed)) r.save = Rom::EEPROM_16;
    // This one's story goes on with its music while the scenes count pictures: with sixty a second they're over before the music says what comes next, and that's the end of it
    if (mixed == 0xF96B) r.pace = 2;
    r.fifty = memchr("DFIPSUXYHLW", r.id[3], 11) != nullptr;
    switch (crc(&d[0x40], 0xFC0)) {
        case 0x6170A4A1: r.chip = 6101; break;
        case 0x009E9EA3: r.chip = 7102; break;
        case 0x0B050EE0: r.chip = 6103; break;
        case 0x98BC2C86: r.chip = 6105; break;
        case 0xACC8580A: r.chip = 6106; break;
        default: r.chip = 6102;
    }
    if (!head) {
        u64 h = 14695981039346656037ull;
        for (size_t k = 0; k + 8 <= d.size(); k += 8) { u64 v; memcpy(&v, &d[k], 8), h = (h ^ v) * 1099511628211ull, h ^= h >> 29; }
        r.sum = h;
    }
    return true;
}

}  // namespace n64
