// What the Wii's shop sold, as a file to install (.wad): a certificate chain, a ticket with the title's key, the list of its contents, and each
// content, encrypted. It's not a disc, but it's read here as one made up: a header with its name, a file table with its banner alone, and each
// content at a place of its own; the program is the content its list says is the first to run. A file whose contents are in clear is taken too:
// the list has a sum of each, so there's no doubt.
#include <array>
#include <utility>

#include "parts.h"

namespace {
std::array<u8, 20> sha1(const u8 *p, size_t size) {
    u32 h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    const auto turn = [](u32 v, u32 n) { return v << n | v >> (32 - n); };
    const auto block = [&](const u8 *b) {
        u32 w[80], a = h[0], c[4] = {h[1], h[2], h[3], h[4]};
        for (u32 k = 0; k < 80; k++) {
            w[k] = k < 16 ? be32(b + 4 * k) : turn(w[k - 3] ^ w[k - 8] ^ w[k - 14] ^ w[k - 16], 1);
            const u32 f = k < 20 ? ((c[0] & c[1]) | (~c[0] & c[2])) + 0x5A827999 : k < 40 ? (c[0] ^ c[1] ^ c[2]) + 0x6ED9EBA1
                        : k < 60 ? ((c[0] & c[1]) | (c[0] & c[2]) | (c[1] & c[2])) + 0x8F1BBCDC : (c[0] ^ c[1] ^ c[2]) + 0xCA62C1D6;
            const u32 t = turn(a, 5) + f + c[3] + w[k];
            c[3] = c[2], c[2] = c[1], c[1] = turn(c[0], 30), c[0] = a, a = t;
        }
        h[0] += a, h[1] += c[0], h[2] += c[1], h[3] += c[2], h[4] += c[3];
    };
    size_t at = 0;
    for (; at + 64 <= size; at += 64) block(p + at);
    u8 end[128]{};
    const size_t left = size - at, n = left < 56 ? 64 : 128;
    memcpy(end, p + at, left), end[left] = 0x80, put32(end + n - 8, (u32)((u64)size >> 29)), put32(end + n - 4, (u32)(size << 3));
    for (size_t k = 0; k < n; k += 64) block(end + k);
    std::array<u8, 20> out;
    for (u32 k = 0; k < 5; k++) put32(&out[4 * k], h[k]);
    return out;
}

struct Wad : Disc {
    static constexpr u64 STEP = 1 << 28;  // content `k` of the list is at (k + 1) * STEP
    static constexpr u32 TABLE = 0x10000;
    Image f;
    u8 key[16]{};
    bool opens = false;  // there's a key
    bool locked = true;  // the contents need it
    struct Content { u32 id = 0, size = 0; u16 index = 0; u64 at = 0; u8 sum[20]{}; std::vector<u8> bytes; bool tried = false; };
    std::vector<Content> all;
    std::vector<u8> head, table;

    void unlock(const Content &c, u8 *b, u32 n) const {
        u8 iv[16]{};
        iv[0] = c.index >> 8, iv[1] = c.index;
        aes_decrypt(key, iv, b, b, n);
    }
    const std::vector<u8> *take(Content &c) {
        if (!std::exchange(c.tried, true)) {
            std::vector<u8> b((c.size + 15) & ~15u);
            const auto right = [&] { return !memcmp(sha1(b.data(), c.size).data(), c.sum, 20); };
            if (f.read(c.at, b.data(), b.size())) {
                locked = !right();
                if (locked && opens) unlock(c, b.data(), b.size());
                if (right()) b.resize(c.size), c.bytes = std::move(b);
            }
        }
        return c.bytes.size() == c.size ? &c.bytes : nullptr;
    }
    const std::vector<u8> *content(u32 index) override {
        for (Content &c : all) if (c.index == index) return take(c);
        return nullptr;
    }
    bool read(u64 at, void *to, u32 n) override {
        memset(to, 0, n);
        const auto put = [&](u64 from, const std::vector<u8> &b) {
            const u64 lo = std::max(at, from), hi = std::min(at + n, from + b.size());
            if (lo < hi) memcpy((u8 *)to + (lo - at), &b[lo - from], hi - lo);
        };
        put(0, head), put(TABLE, table);
        const u64 k = at / STEP;
        if (!k || k > all.size()) return true;
        if (Content &c = all[k - 1]; at == k * STEP && n <= 0x400 && n <= c.size && !c.tried) {  // (what each is, is asked of all of them: their beginnings tell)
            u8 b[0x400];
            if (!f.read(c.at, b, (n + 15) & ~15u)) return false;
            if (locked) unlock(c, b, (n + 15) & ~15u);
            return memcpy(to, b, n), true;
        }
        const auto *b = take(all[k - 1]);
        if (b) put(k * STEP, *b);
        return b;
    }
    bool whole(u64, void *, u32) override { return false; }  // (there's no disc)
};
}  // namespace

std::unique_ptr<Disc> open_wad(const std::string &path, const std::string &common_key, std::string &why) {
    auto d = std::make_unique<Wad>();
    u8 h[32];
    const auto damaged = [&] { return why = "The file is damaged.", nullptr; };
    if (!d->f.open(path) || !d->f.read(0, h, 32)) return why = "The file can't be opened.", nullptr;
    const auto round = [](u64 v) { return (v + 63) & ~63ull; };
    const u32 ticket = be32(h + 16), list = be32(h + 20);
    const u64 ticket_at = round(be32(h)) + round(be32(h + 8)), list_at = ticket_at + round(ticket);
    if (ticket < 0x2A4 || ticket > 1 << 20 || list < 0x1E4 + 36 || list > 1 << 20) return damaged();
    d->installed = std::make_unique<Disc::Title>();
    std::vector<u8> &t = d->installed->list, &k = d->installed->ticket;
    t.resize(list), k.resize(ticket);
    if (!d->f.read(ticket_at, k.data(), ticket) || !d->f.read(list_at, t.data(), list)) return damaged();
    const u32 n = be16(&t[0x1DE]), first = be16(&t[0x1E0]);
    if (!n || 0x1E4 + 36 * n > list) return damaged();
    u64 at = list_at + round(list);
    for (u32 j = 0; j < n; j++) {
        const u8 *e = &t[0x1E4 + 36 * j];
        Wad::Content c;
        c.id = be32(e), c.index = be16(e + 4), c.size = be32(e + 12), c.at = at;
        memcpy(c.sum, e + 16, 20);
        if (be32(e + 8) || c.size > Wad::STEP || at + c.size > d->f.size) return damaged();
        at = round(at + ((c.size + 15) & ~15u)), d->all.push_back(std::move(c));
    }
    const std::vector<Key> keys = wii_keys(common_key, path);
    d->installed->high = be32(&t[0x18C]);
    memcpy(d->id, &t[0x190], 4), memcpy(d->id + 4, &t[0x198], 2);
    for (char &c : d->id) if (&c < d->id + 6 && (c < '0' || c > 'z')) c = '_';  // (it names folders)
    u32 program = n;
    for (u32 j = 0; j < n; j++) if (d->all[j].index == first) program = j;
    if (program == n) return damaged();
    Wad::Content &least = *std::min_element(d->all.begin(), d->all.end(), [](const auto &a, const auto &b) { return a.size < b.size; });  // (the quickest to know by)
    for (const Key &common : keys) {
        u8 iv[16]{};
        memcpy(iv, &k[0x1DC], 8);  // the title's number
        aes_decrypt(common.data(), iv, &k[0x1BF], d->key, 16), d->opens = true;
        if (least.tried = false, d->take(least)) break;
    }
    if (!d->take(d->all[program]))
        return why = d->opens ? "The common key given doesn't open this one." : "What the Wii's shop sold is encrypted: a 16-byte file with your console's common key is needed (" + common_key + ").", nullptr;
    // the made up disc
    std::string names = std::string("opening.bnr") + '\0';
    d->table.assign(12 * (n + 1), 0), d->table[0] = 1, put32(&d->table[8], n + 1);
    for (u32 j = 0; j < n; j++) {
        u8 *e = &d->table[12 * (j + 1)];
        put32(e, names.size()), put32(e + 4, (u32)((j + 1) * Wad::STEP >> 2)), put32(e + 8, d->all[j].size);
        if (!j) { put32(e, 0); continue; }
        char name[16];
        snprintf(name, sizeof name, "%08x.app", d->all[j].id), names += name, names += '\0';
    }
    d->table.insert(d->table.end(), names.begin(), names.end()), d->table.resize((d->table.size() + 3) & ~3u);
    d->head.resize(0x2440);
    memcpy(d->head.data(), d->id, 6), put32(&d->head[0x18], 0x5D1C9EA3);
    put32(&d->head[0x420], (u32)((program + 1) * Wad::STEP >> 2)), put32(&d->head[0x424], Wad::TABLE >> 2);
    put32(&d->head[0x428], d->table.size() >> 2), put32(&d->head[0x42C], d->table.size() >> 2);
    put32(&d->head[0x440 + 0x18], d->id[3] == 'J' ? 0 : d->id[3] == 'E' ? 1 : d->id[3] == 'K' ? 4 : 2);
    return d;
}
