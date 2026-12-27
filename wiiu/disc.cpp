// A Wii U's disc: an image of it, whole (.wud) or with each different sector once (.wux). Everything in it is encrypted: with the disc's own key what says
// what's there, and with its title's key the game, which its ticket gives encrypted with the consoles' common key. Both are the user's to supply.
//
// The disc: at 0x18000 the list of its partitions; "SI" has the tickets, and the one whose name begins with "GM" the game. A partition: a sector in clear that says
// how large its table of files is, the table, and its clusters of data, whose places the table says.
#include <strings.h>

#include <cstdio>
#include <cstring>

#include "../src/disc/disc.h"
#include "cafe.h"
#include "zar.h"

namespace {
constexpr u32 SECTOR = 0x8000, HASHED = 0x10000, HASHES = 0x400;
struct Key { u8 b[16]; };

struct Image {
    FILE *f = nullptr;
    std::vector<u32> where;  // of a .wux: each sector's place among those it has
    u64 data = 0;
    ~Image() { if (f) fclose(f); }
    bool open(const std::string &path) {
        u8 h[32];
        if (!(f = fopen(path.c_str(), "rb")) || fread(h, 1, 32, f) != 32) return false;
        if (memcmp(h, "WUX0\x2e\xd0\x99\x10", 8)) return true;
        u32 sector;
        u64 size;
        memcpy(&sector, h + 8, 4), memcpy(&size, h + 16, 8);
        if (sector != SECTOR || size > 64ull << 30) return false;
        where.resize((size + SECTOR - 1) / SECTOR), data = (32 + 4 * (u64)where.size() + SECTOR - 1) / SECTOR * SECTOR;
        return fread(where.data(), 4, where.size(), f) == where.size();
    }
    bool read(u64 at0, void *to, u32 n) {
        for (u8 *p = (u8 *)to; n;) {
            const u32 in = at0 % SECTOR, now0 = where.empty() ? n : std::min(n, SECTOR - in);
            if (!where.empty() && at0 / SECTOR >= where.size()) return false;
            if (fseeko(f, where.empty() ? at0 : data + (u64)where[at0 / SECTOR] * SECTOR + in, SEEK_SET) || fread(p, 1, now0, f) != now0) return false;
            p += now0, at0 += now0, n -= now0;
        }
        return true;
    }
};

struct Table {  // a partition's files
    struct Node { std::string name; bool folder; u32 a, b, cluster; u64 at; };  // a, b: a folder's are after it, until b. A file's size is b
    struct Cluster { u64 at; u32 size, how; };
    std::vector<Node> nodes;
    std::vector<Cluster> clusters;
    bool parse(const std::vector<u8> &d) {
        const auto word = [&](size_t p) { return p + 4 <= d.size() ? be32(&d[p]) : 0; };
        if (d.size() < 32 || memcmp(d.data(), "FST", 4)) return false;
        const u32 unit = word(4), n = word(8);
        if (n > 4096) return false;
        for (u32 k = 0; k < n; k++) clusters.push_back({(u64)word(32 + 32 * k) * SECTOR, word(36 + 32 * k), 32 + 32 * k + 20 < d.size() ? d[32 + 32 * k + 20] : 0u});
        const size_t from = 32 + 32 * n;
        const u32 count = word(from + 8);
        if (from + 16ull * count > d.size()) return false;
        const char *names = (const char *)&d[0] + from + 16 * count, *const end = (const char *)d.data() + d.size();
        for (u32 k = 0; k < count; k++) {
            const size_t p = from + 16 * k;
            const u32 w = word(p), name = w & 0xFFFFFF, flags = d[p + 12] << 8 | d[p + 13];
            const char *s = names + name;
            nodes.push_back({s < end ? std::string(s, strnlen(s, end - s)) : "", (bool)(w >> 24 & 1), k + 1, word(p + 8), (u32)(d[p + 14] << 8 | d[p + 15]), (u64)word(p + 4) * (flags & 4 ? 1 : unit)});
            if (w >> 24 & 0x80) nodes.back().name = "/";  // (one that isn't there)
        }
        return !nodes.empty();
    }
    int find(const std::string &path) const {
        u32 now0 = 0;
        for (size_t i = 0; i < path.size();) {
            const size_t j = std::min(path.find('/', i), path.size());
            if (j == i) { i++; continue; }
            if (!nodes[now0].folder) return -1;
            u32 k = now0 + 1;
            for (const u32 e = std::min<u32>(nodes[now0].b, nodes.size()); k < e; k = nodes[k].folder ? std::max(k + 1, nodes[k].b) : k + 1)
                if (nodes[k].name.size() == j - i && !strncasecmp(nodes[k].name.c_str(), &path[i], j - i)) break;
            if (k >= nodes[now0].b || k >= nodes.size()) return -1;
            now0 = k, i = j;
        }
        return now0;
    }
};

struct Part {  // a partition, decrypted
    std::shared_ptr<Image> image;
    Table table;
    u64 base = 0;
    Key key{};
    bool of_title = false;       // its key is a title's: its clusters are one chain each, and otherwise each 64 KB are
    std::vector<u8> block = std::vector<u8>(HASHED);  // the last one read
    u64 have = ~0ull;

    bool raw(u32 cluster, u64 at0, u8 *to, u32 n) {
        const u64 from = base + table.clusters[cluster].at;
        while (n) {
            const u64 which = (u64)cluster << 40 | at0 / HASHED;
            const u32 in = at0 % HASHED, now0 = std::min(n, HASHED - in);
            if (have != which) {
                const u64 p = from + at0 / HASHED * HASHED;
                std::vector<u8> c(HASHED + 16);
                have = ~0ull;
                const bool more = p > from && of_title;
                if (!image->read(p - (more ? 16 : 0), c.data() + (more ? 0 : 16), HASHED + (more ? 16 : 0))) {  // (the last one may not be whole)
                    std::fill(c.begin(), c.end(), 0);
                    for (u32 k = 0; k < HASHED / 2048 && image->read(p + k * 2048, &c[16 + k * 2048], 2048); k++);
                    if (more && !image->read(p - 16, c.data(), 16)) return false;
                }
                u8 iv[16]{};
                if (more) memcpy(iv, c.data(), 16);
                else if (of_title) iv[0] = cluster >> 8, iv[1] = cluster;
                else for (u32 k = 0; k < 8; k++) iv[8 + k] = at0 / HASHED >> (56 - 8 * k);
                aes_decrypt(key.b, iv, &c[16], block.data(), HASHED), have = which;
            }
            memcpy(to, &block[in], now0), to += now0, at0 += now0, n -= now0;
        }
        return true;
    }
    bool hashed(u32 cluster, u64 at0, u8 *to, u32 n) {  // each 64 KB: 1 KB of sums, whose first ones begin the chains of the other 63
        constexpr u32 DATA = HASHED - HASHES;
        while (n) {
            const u64 b = at0 / DATA, which = (u64)cluster << 40 | b;
            const u32 in = at0 % DATA, now0 = std::min(n, DATA - in);
            if (have != which) {
                std::vector<u8> c(HASHED);
                have = ~0ull;
                if (!image->read(base + table.clusters[cluster].at + b * HASHED, c.data(), HASHED)) return false;
                u8 iv[16]{};
                aes_decrypt(key.b, iv, c.data(), block.data(), HASHES);
                memcpy(iv, &block[b % 16 * 20], 16), aes_decrypt(key.b, iv, &c[HASHES], &block[HASHES], DATA), have = which;
            }
            memcpy(to, &block[HASHES + in], now0), to += now0, at0 += now0, n -= now0;
        }
        return true;
    }
    u32 read(const Table::Node &f, u64 at0, void *to, u32 n) {
        if (at0 >= f.b || f.cluster >= table.clusters.size()) return 0;
        n = (u32)std::min<u64>(n, f.b - at0);
        return (table.clusters[f.cluster].how == 2 ? hashed(f.cluster, f.at + at0, (u8 *)to, n) : raw(f.cluster, f.at + at0, (u8 *)to, n)) ? n : 0;
    }
    std::vector<u8> all(const std::string &path) {
        const int k = table.find(path);
        if (k < 0 || table.nodes[k].folder) return {};
        std::vector<u8> d(table.nodes[k].b);
        return read(table.nodes[k], 0, d.data(), d.size()) == d.size() ? d : std::vector<u8>{};
    }
    // Its table, with this key: whether that's the one
    bool open(u64 at0, const Key &k) {
        u8 h[64];
        if (!image->read(at0, h, 64) || be32(h) != 0xCC93A4F5) return false;
        const u32 size = be32(h + 0x14);
        if (!size || size > 32 << 20) return false;
        std::vector<u8> d((size + 15) & ~15u), out(d.size());
        u8 iv[16]{};
        if (!image->read(at0 + SECTOR, d.data(), d.size())) return false;
        return aes_decrypt(k.b, iv, d.data(), out.data(), d.size()), table = {}, base = at0, key = k, table.parse(out);
    }
};

struct DiscTree : Tree {
    std::shared_ptr<Part> p = std::make_shared<Part>();
    struct In : File {
        std::shared_ptr<Part> p;
        u32 n;
        u32 read(u64 at0, void *to, u32 size) override { return p->read(p->table.nodes[n], at0, to, size); }
    };
    std::unique_ptr<File> open(const std::string &path) override {
        const int k = p->table.find(path);
        if (k < 0 || p->table.nodes[k].folder) return nullptr;
        auto f = std::make_unique<In>();
        return f->p = p, f->n = k, f->size = p->table.nodes[k].b, std::move(f);
    }
    bool look(const std::string &path, Entry &e) override {
        const int k = p->table.find(path);
        if (k < 0) return false;
        const auto &x = p->table.nodes[k];
        return e = {x.name, x.folder, x.folder ? 0 : x.b}, true;
    }
    bool list(const std::string &path, std::vector<Entry> &to) override {
        const int n = p->table.find(path);
        if (n < 0 || !p->table.nodes[n].folder) return false;
        const auto &v = p->table.nodes;
        for (u32 k = n + 1; k < v[n].b && k < v.size(); k = v[k].folder ? std::max(k + 1, v[k].b) : k + 1) if (v[k].name != "/") to.push_back({v[k].name, v[k].folder, v[k].folder ? 0 : v[k].b});
        return true;
    }
};

// Keys: a file of 16 bytes, or a text with one in each line, 32 digits, whatever comes after them
void keys_of(const std::string &path, std::vector<Key> &to) {
    std::string s;
    if (FILE *const f = fopen(path.c_str(), "rb")) {  // (not a stream of C++'s: their library is 0.4 MB, and the main program would have it in memory)
        char some[4096];
        for (size_t n; (n = fread(some, 1, sizeof some, f)) && s.size() < 1 << 22;) s.append(some, n);
        fclose(f);
    }
    if (Key k; s.size() == 16) return memcpy(k.b, s.data(), 16), to.push_back(k);
    for (size_t i = 0; i < s.size();) {
        const size_t e = std::min(s.find('\n', i), s.size());
        size_t n = 0;
        while (i + n < e && isxdigit((u8)s[i + n])) n++;
        if (n == 32) {
            Key k;
            for (u32 j = 0; j < 16; j++) k.b[j] = (u8)strtoul(s.substr(i + 2 * j, 2).c_str(), nullptr, 16);
            to.push_back(k);
        }
        i = e + 1;
    }
}
}  // namespace

std::unique_ptr<Tree> open_wiiu_disc(const std::string &path, const std::string &home, std::string &why) {
    auto image = std::make_shared<Image>();
    if (!image->open(path)) return why = "This image can't be read.", nullptr;
    std::vector<Key> keys;
    // (beside it as wudump leaves them, game.wud with game.key and common.key; and all together, with the name they have here or the one they have for Cemu)
    const std::string mine = path.substr(0, path.find_last_of('.')) + ".key", beside = path.substr(0, path.find_last_of('/') + 1) + "common.key";
    for (const std::string &file : {mine, beside, home + "/wiiu-keys.txt", home + "/keys.txt"}) keys_of(file, keys);
    std::vector<u8> d(SECTOR), list(SECTOR);
    if (!image->read(0x18000, d.data(), SECTOR)) return why = "This image isn't whole.", nullptr;
    const Key *disc = nullptr;
    // (there may be a thousand: only their first bytes, until one is right)
    for (const Key &k : keys) if (u8 iv[16]{}; !disc) if (aes_decrypt(k.b, iv, d.data(), list.data(), 16), be32(list.data()) == 0xCCA6E67B) disc = &k;
    if (!disc) return why = "Wii U discs are encrypted: this one's own key is needed, beside it (the same name with .key), or in " + home + "/wiiu-keys.txt, a line for each key.", nullptr;
    { u8 iv[16]{}; aes_decrypt(disc->b, iv, d.data(), list.data(), SECTOR); }
    const u32 n = std::min(be32(&list[0x1C]), 64u);
    Part tickets;
    tickets.image = image;
    auto game = std::make_unique<DiscTree>();
    for (u32 k = 0; k < n; k++) if (const u8 *e = &list[0x800 + 0x80 * k]; !memcmp(e, "SI", 2)) if (!tickets.open((u64)be32(e + 0x20) * SECTOR, *disc)) return why = "The list of what's in this disc can't be read.", nullptr;
    for (u32 k = 0; k < n; k++) {
        const u8 *e = &list[0x800 + 0x80 * k];
        if (memcmp(e, "GM", 2)) continue;
        for (const auto &x : tickets.table.nodes) {
            if (x.folder || strcasecmp(x.name.c_str(), "title.tik") || x.b < 0x1E4) continue;
            std::vector<u8> t(x.b);
            if (tickets.read(x, 0, t.data(), t.size()) != t.size()) continue;
            char id[20];
            snprintf(id, sizeof id, "%08X%08X", be32(&t[0x1DC]), be32(&t[0x1E0]));
            if (strncasecmp((const char *)e + 2, id, 16)) continue;
            u8 first[16];
            if (!image->read(((u64)be32(e + 0x20) + 1) * SECTOR, first, 16)) continue;
            for (const Key &common : keys) {
                u8 iv[16]{}, none[16]{}, clear[16];
                Key title;
                memcpy(iv, &t[0x1DC], 8), aes_decrypt(common.b, iv, &t[0x1BF], title.b, 16);
                if (aes_decrypt(title.b, none, first, clear, 16), memcmp(clear, "FST", 4)) continue;
                game->p->image = image, game->p->of_title = true;
                if (game->p->open((u64)be32(e + 0x20) * SECTOR, title)) return game;
            }
        }
    }
    return why = "The Wii U's common key is needed too: in " + home + "/wiiu-keys.txt, a line for each key.", nullptr;
}
