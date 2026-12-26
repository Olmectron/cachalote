// RVZ images (and WIA ones that aren't compressed, or are with Zstandard): chunks of the disc, compressed, with the padding the discs were
// filled with kept as its generator's seed. A Wii partition's data is in them as the program sees it, not encrypted.
#include <algorithm>
#include <list>
#include <unordered_map>

#include "parts.h"
#include "zstd.h"

namespace {
u64 be64_(const u8 *p) { return (u64)be32(p) << 32 | be32(p + 4); }

// The padding's generator, from its 68 bytes of seed; `skip` bytes in
void padding(const u8 *seed, u32 skip, u8 *to, u32 n) {
    constexpr u32 K = 521, J = 32;
    u32 b[K];
    for (u32 k = 0; k < 17; k++) b[k] = be32(seed + 4 * k);
    for (u32 k = 17; k < K; k++) b[k] = b[k - 17] << 23 ^ b[k - 16] >> 9 ^ b[k - 1];
    for (u32 &x : b) x = __builtin_bswap32((x & 0xFF00FFFF) | (x >> 2 & 0x00FF0000));
    auto more = [&] {
        for (u32 k = 0; k < J; k++) b[k] ^= b[k + K - J];
        for (u32 k = J; k < K; k++) b[k] ^= b[k - J];
    };
    for (u32 k = 0; k < 4; k++) more();
    for (; skip >= sizeof b; skip -= sizeof b) more();
    for (; n; skip = 0, more()) {
        const u32 k = std::min<u32>(n, sizeof b - skip);
        memcpy(to, (const u8 *)b + skip, k), to += k, n -= k;
    }
}

struct Rvz final : Packed {
    Image f;
    bool rvz = true, packed = false;
    u32 chunk = 0;
    u8 head[0x80];
    struct Range { u64 at, size; u32 group, groups; };
    std::vector<Range> plain;
    struct Part { u64 sector; Range r[2]; };  // in its data's bytes
    std::vector<Part> parts;
    std::vector<u8> groups;
    std::list<std::pair<u32, std::vector<u8>>> cache;
    std::unordered_map<u32, decltype(cache)::iterator> index;

    bool table(u64 at, u32 size, u32 want, std::vector<u8> &out) {
        std::vector<u8> in(size);
        if (!f.read(at, in.data(), size)) return false;
        if (packed) { if (!zstd_decode(in.data(), size, out)) return false; }
        else out = std::move(in);
        return out.size() >= want;
    }
    bool open(std::string &why) {
        u8 h[0x48 + 0xDC];
        why = "The image's header is damaged.";
        if (!f.read(0, h, sizeof h) || be32(h + 12) < 0xD4) return false;
        if (f.size < be64_(h + 0x2C)) return why = "The image isn't whole: " + std::to_string(f.size >> 20) + " of its " + std::to_string(be64_(h + 0x2C) >> 20) + " MB are here. Is one of its parts missing?", false;
        rvz = h[0] == 'R';
        const u8 *d = h + 0x48;
        const u32 kind = be32(d + 4);
        if (kind != 0 && kind != 5) return why = "This image's compression isn't read: only Zstandard is.", false;
        packed = kind == 5, chunk = be32(d + 12);
        memcpy(head, d + 0x10, 0x80);
        if (chunk < 0x8000 || chunk > 64 << 20 || chunk % 0x8000) return false;
        const u32 n_part = be32(d + 0x90), part_size = be32(d + 0x94), n_raw = be32(d + 0xB4), n_groups = be32(d + 0xC4), each = rvz ? 12 : 8;
        if (n_part > 64 || part_size < 0x30 || part_size > 0x1000 || n_raw > 0x10000 || n_groups > 0x4000000) return false;
        std::vector<u8> t(n_part * part_size);
        if (!f.read(be64_(d + 0x98), t.data(), t.size())) return false;
        for (u32 k = 0; k < n_part; k++) {
            const u8 *e = &t[k * part_size] + 16;  // (after its key, that isn't needed)
            Part p{be32(e), {}};
            for (u32 j = 0; j < 2; j++, e += 16) p.r[j] = {(be32(e) - p.sector) * 0x7C00, (u64)be32(e + 4) * 0x7C00, be32(e + 8), be32(e + 12)};
            parts.push_back(p);
        }
        if (!table(be64_(d + 0xB8), be32(d + 0xC0), n_raw * 24, t)) return false;
        for (u32 k = 0; k < n_raw; k++) {
            const u8 *e = &t[24 * k];
            Range r{be64_(e), be64_(e + 8), be32(e + 16), be32(e + 20)};
            const u32 before = r.at % 0x8000;
            r.at -= before, r.size += before;
            plain.push_back(r);
        }
        return table(be64_(d + 0xC8), be32(d + 0xD0), n_groups * each, groups);
    }
    // One chunk's bytes, `size` of them. `at`: where it is in what it's part of; `hashes`: a partition's, whose hashes' exceptions come first
    const u8 *group(u32 n, u32 size, u64 at, bool hashes) {
        if (auto it = index.find(n); it != index.end()) return cache.splice(cache.begin(), cache, it->second), cache.front().second.data();
        const u32 each = rvz ? 12 : 8;
        if ((n + 1ull) * each > groups.size()) return nullptr;
        const u8 *e = &groups[n * each];
        const u32 size_word = be32(e + 4), bytes = rvz ? size_word & 0x7FFFFFFF : size_word, again = rvz ? be32(e + 8) : 0;
        const bool z = packed && (!rvz || size_word >> 31);
        std::vector<u8> in(bytes), un, out(size);
        if (bytes) {
            if (!f.read((u64)be32(e) << 2, in.data(), bytes)) return nullptr;
            if (z) { if (!zstd_decode(in.data(), bytes, un)) return nullptr; }
            else un = std::move(in);
            size_t from = 0;
            if (hashes) {
                for (u32 k = 0; k < std::max(1u, chunk >> 21); k++) {
                    if (from + 2 > un.size()) return nullptr;
                    from += 2 + 22 * be16(&un[from]);
                }
                if (!z) from = (from + 3) & ~3u;
            }
            if (!again) {
                if (from < un.size()) memcpy(out.data(), &un[from], std::min<size_t>(size, un.size() - from));
            } else for (u32 to = 0; to < size && from + 4 <= un.size();) {
                const u32 w = be32(&un[from]), k = std::min(w & 0x7FFFFFFF, size - to), took = w >> 31 ? 68 : w;
                from += 4;
                if (from + took > un.size()) return nullptr;
                if (w >> 31) padding(&un[from], (at + to) % 0x8000, &out[to], k);
                else memcpy(&out[to], &un[from], k);
                from += took, to += k;
            }
        }
        cache.emplace_front(n, std::move(out)), index[n] = cache.begin();
        if (cache.size() > 48) index.erase(cache.back().first), cache.pop_back();
        return cache.front().second.data();
    }
    bool from(const Range *r, size_t count, bool hashes, u64 at, u8 *p, u32 n) {
        const u32 unit = hashes ? chunk / 0x8000 * 0x7C00 : chunk;
        while (n) {
            const Range *x = std::find_if(r, r + count, [&](const Range &q) { return at >= q.at && at < q.at + q.size; });
            if (x == r + count) {  // (nobody's: zeros up to the next one)
                u64 next = at + n;
                for (size_t k = 0; k < count; k++) if (r[k].at > at) next = std::min(next, r[k].at);
                const u32 k = next - at;
                memset(p, 0, k), p += k, at += k, n -= k;
                continue;
            }
            const u64 in = at - x->at, g = in / unit, left = x->size - g * unit;
            if (g >= x->groups) return false;
            const u32 have = std::min<u64>(unit, left), o = in % unit, k = std::min(n, have - o);
            const u8 *d = group(x->group + g, have, (hashes ? 0 : x->at) + g * unit + (hashes ? x->at : 0), hashes);
            if (!d) return false;
            memcpy(p, d + o, k), p += k, at += k, n -= k;
        }
        return true;
    }
    bool read(u64 at, void *to, u32 n) override {
        if (!from(plain.data(), plain.size(), false, at, (u8 *)to, n)) return false;
        for (u32 k = 0; k < n && at + k < 0x80; k++) ((u8 *)to)[k] = head[at + k];
        return true;
    }
    int part_at(u64 at) override {
        for (size_t k = 0; k < parts.size(); k++) if (parts[k].sector == at / 0x8000) return (int)k;
        return -1;
    }
    bool part_read(int part, u64 at, void *to, u32 n) override { return from(parts[part].r, 2, true, at, (u8 *)to, n); }
};
}  // namespace

std::unique_ptr<Packed> open_rvz(const std::string &path, std::string &why) {
    auto d = std::make_unique<Rvz>();
    if (!d->f.open(path)) return why = "The file can't be opened.", nullptr;
    if (!d->open(why)) return nullptr;
    return d;
}
