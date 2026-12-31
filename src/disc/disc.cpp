#ifdef __ARM_FEATURE_AES
#include <arm_neon.h>
#endif
#include "disc.h"

#include <dirent.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <list>
#include <mutex>
#include <unordered_map>

#include "parts.h"

namespace {
struct Plain : Disc {
    Image f;
    bool read(u64 at, void *to, u32 n) override { return f.read(at, to, n); }
};

struct Blocks : Disc {  // images that leave out the blocks nobody wrote: CISO and WBFS
    Image f;
    u32 block = 0;
    std::vector<u64> where;  // of each block in the file, 0 for one left out
    bool read(u64 at, void *to, u32 n) override {
        for (u8 *p = (u8 *)to; n;) {
            const u64 b = at / block;
            const u32 o = at % block, k = std::min(n, block - o);
            if (b < where.size() && where[b]) { if (!f.read(where[b] + o, p, k)) return false; }
            else memset(p, 0, k);
            at += k, p += k, n -= k;
        }
        return true;
    }
};

bool open_ciso(Blocks &d) {
    std::vector<u8> h(0x8000);
    if (!d.f.read(0, h.data(), h.size())) return false;
    d.block = h[4] | h[5] << 8 | h[6] << 16 | h[7] << 24;
    if (!d.block || d.block & (d.block - 1)) return false;
    u64 at = 0x8000;
    for (u32 k = 8; k < h.size(); k++) d.where.push_back(h[k] ? at : 0), at += h[k] ? d.block : 0;
    return true;
}

bool open_wbfs(Blocks &d) {  // (a file with one disc in it, as the ones made for USB loaders are)
    u8 h[0x200];
    if (!d.f.read(0, h, sizeof h) || h[8] < 9 || h[8] > 12 || h[9] < 15 || h[9] > 26) return false;
    const u32 sector = 1u << h[8];
    d.block = 1u << h[9];
    if (!h[12]) return false;
    const u32 n = (u32)((143432ull * 2 * 0x8000 + d.block - 1) / d.block);
    std::vector<u8> t(2 * n);
    if (!d.f.read(sector + 0x100, t.data(), t.size())) return false;
    for (u32 k = 0; k < n; k++) d.where.push_back((u64)be16(&t[2 * k]) * d.block);
    return true;
}

// ---- AES
struct Aes {
    u8 box[256], inv[256];
    Aes() {
        u8 p = 1, q = 1;
        do {
            p ^= p << 1 ^ (p & 0x80 ? 0x1B : 0);
            q ^= q << 1, q ^= q << 2, q ^= q << 4;
            if (q & 0x80) q ^= 9;
            auto rot = [](u8 v, int n) { return (u8)(v << n | v >> (8 - n)); };
            box[p] = q ^ rot(q, 1) ^ rot(q, 2) ^ rot(q, 3) ^ rot(q, 4) ^ 0x63;
        } while (p != 1);
        box[0] = 0x63;
        for (u32 k = 0; k < 256; k++) inv[box[k]] = k;
        for (u32 k = 0; k < 256; k++) {
            auto mul = [](u8 a, u8 b) { u8 r = 0; for (; b; b >>= 1, a = a << 1 ^ (a & 0x80 ? 0x1B : 0)) if (b & 1) r ^= a; return r; };
            const u8 v = inv[k];
            t[k] = mul(v, 14) | mul(v, 9) << 8 | mul(v, 13) << 16 | (u32)mul(v, 11) << 24;
            m[k] = mul(k, 14) | mul(k, 9) << 8 | mul(k, 13) << 16 | (u32)mul(k, 11) << 24;
        }
    }
    u32 t[256], m[256];  // InvSubBytes and InvMixColumns of one byte; InvMixColumns alone
};
const Aes &aes() { static const Aes a; return a; }
u32 rol(u32 v, u32 n) { return n ? v << n | v >> (32 - n) : v; }

// ---- a Wii disc's game partition: groups of 0x8000 bytes, each 0x400 of hashes and 0x7C00 of data, encrypted
struct WiiData : Disc {
    std::unique_ptr<Disc> raw;
    u64 data = 0;
    u8 key[16];
    std::list<std::pair<u64, std::vector<u8>>> cache;  // the last groups read, decrypted
    std::unordered_map<u64, decltype(cache)::iterator> index;
    bool whole(u64 at, void *to, u32 n) override { return raw->read(at, to, n); }
    const u8 *group(u64 n) {
        if (auto it = index.find(n); it != index.end()) return cache.splice(cache.begin(), cache, it->second), cache.front().second.data();
        std::vector<u8> in(0x8000), out(0x7C00);
        if (!raw->read(data + n * 0x8000, in.data(), 0x8000)) return nullptr;
        u8 iv[16];
        memcpy(iv, &in[0x3D0], 16);
        aes_decrypt(key, iv, &in[0x400], out.data(), 0x7C00);
        cache.emplace_front(n, std::move(out)), index[n] = cache.begin();
        if (cache.size() > 64) index.erase(cache.back().first), cache.pop_back();
        return cache.front().second.data();
    }
    bool read(u64 at, void *to, u32 n) override {
        for (u8 *p = (u8 *)to; n;) {
            const u32 o = at % 0x7C00, k = std::min(n, 0x7C00 - o);
            const u8 *g = group(at / 0x7C00);
            if (!g) return false;
            memcpy(p, g + o, k), at += k, p += k, n -= k;
        }
        return true;
    }
};

// The same partition kept in clear, as some images are (two bytes of the disc's header say so): with its hashes still, or its data alone
struct ClearData : Disc {
    std::unique_ptr<Disc> raw;
    u64 data = 0;
    bool hashes = false;
    bool whole(u64 at, void *to, u32 n) override { return raw->read(at, to, n); }
    bool read(u64 at, void *to, u32 n) override {
        if (!hashes) return raw->read(data + at, to, n);
        for (u8 *p = (u8 *)to; n;) {
            const u32 o = at % 0x7C00, k = std::min(n, 0x7C00 - o);
            if (!raw->read(data + at / 0x7C00 * 0x8000 + 0x400 + o, p, k)) return false;
            at += k, p += k, n -= k;
        }
        return true;
    }
};

struct PackedData : Disc {
    std::unique_ptr<Disc> raw;
    int part = 0;
    bool whole(u64 at, void *to, u32 n) override { return raw->read(at, to, n); }
    bool read(u64 at, void *to, u32 n) override { return static_cast<Packed *>(raw.get())->part_read(part, at, to, n); }
};

std::unique_ptr<Disc> open_wii(std::unique_ptr<Disc> raw, bool packed, const std::string &common_key, const std::string &path, std::string &why) {
    u8 h[32], magic[4], clear[2]{};
    raw->read(0x40000, h, 32), raw->read(0x60, clear, 2);
    u64 part = 0;
    for (u32 t = 0; t < 4 && !part; t++) {
        const u32 n = be32(h + 8 * t);
        const u64 table = (u64)be32(h + 8 * t + 4) << 2;
        for (u32 k = 0; k < std::min(n, 32u) && !part; k++) {
            u8 e[8];
            raw->read(table + 8 * k, e, 8);
            if (!be32(e + 4)) part = (u64)be32(e) << 2;  // (type 0: the game)
        }
    }
    if (!part) return why = "This Wii disc has no game partition.", nullptr;
    u8 ticket[0x2A4], where[8];
    raw->read(part, ticket, sizeof ticket), raw->read(part + 0x2B8, where, 8);
    if (packed) {
        auto p = std::make_unique<PackedData>();
        p->part = static_cast<Packed *>(raw.get())->part_at(part + ((u64)be32(where) << 2)), p->raw = std::move(raw);
        if (p->part < 0) return why = "The image has no game partition.", nullptr;
        return p;
    }
    if (clear[1]) {
        auto p = std::make_unique<ClearData>();
        p->data = part + ((u64)be32(where) << 2), p->hashes = !clear[0], p->raw = std::move(raw);
        if (!p->read(0x18, magic, 4) || be32(magic) != 0x5D1C9EA3) return why = "The image is damaged.", nullptr;
        return p;
    }
    auto d = std::make_unique<WiiData>();
    d->data = part + ((u64)be32(where) << 2);
    const std::vector<Key> keys = wii_keys(common_key, path);
    if (keys.empty()) return why = "Wii discs are encrypted: a 16-byte file with your console's common key is needed (" + common_key + ").", nullptr;
    u8 first[0x420], begins[32];
    if (!raw->read(d->data, first, sizeof first)) return why = "The image is damaged.", nullptr;
    d->raw = std::move(raw);
    for (const Key &common : keys) {
        u8 iv[16]{};
        memcpy(iv, ticket + 0x1DC, 8);  // the title id
        aes_decrypt(common.data(), iv, ticket + 0x1BF, d->key, 16);
        memcpy(iv, first + 0x3D0, 16), aes_decrypt(d->key, iv, first + 0x400, begins, 32);
        if (be32(begins + 0x18) == 0x5D1C9EA3) return d;
    }
    return why = "The common key given doesn't open this disc.", nullptr;
}
}  // namespace

void aes_decrypt(const u8 key[16], u8 iv[16], const u8 *from, u8 *to, u32 n) {
    const Aes &a = aes();
    u32 w[44];  // the round keys, columns with their first byte low
    memcpy(w, key, 16);
    for (u32 k = 4, rc = 1; k < 44; k++) {
        u32 t = w[k - 1];
        if (!(k & 3)) {
            t = t >> 8 | t << 24;
            t = a.box[t & 255] | a.box[t >> 8 & 255] << 8 | a.box[t >> 16 & 255] << 16 | (u32)a.box[t >> 24] << 24;
            t ^= rc, rc = (rc << 1) ^ (rc & 0x80 ? 0x11B : 0);
        }
        w[k] = w[k - 4] ^ t;
    }
    auto mix = [&](u32 v) { return a.m[v & 255] ^ rol(a.m[v >> 8 & 255], 8) ^ rol(a.m[v >> 16 & 255], 16) ^ rol(a.m[v >> 24], 24); };
    for (u32 k = 4; k < 40; k++) w[k] = mix(w[k]);
#ifdef __ARM_FEATURE_AES  // the host's processor has it, and four blocks go through at once
    uint8x16_t keys[11], last = vld1q_u8(iv);
    for (u32 k = 0; k < 11; k++) keys[k] = vld1q_u8((const u8 *)(w + 4 * k));
    const auto rounds = [&]<class... B>(B &...b) {
        for (u32 k = 10; k > 1; k--) ((b = vaesimcq_u8(vaesdq_u8(b, keys[k]))), ...);
        ((b = veorq_u8(vaesdq_u8(b, keys[1]), keys[0])), ...);
    };
    for (; n >= 64; n -= 64, from += 64, to += 64) {
        const uint8x16_t a0 = vld1q_u8(from), a1 = vld1q_u8(from + 16), a2 = vld1q_u8(from + 32), a3 = vld1q_u8(from + 48);
        uint8x16_t b0 = a0, b1 = a1, b2 = a2, b3 = a3;
        rounds(b0, b1, b2, b3);
        vst1q_u8(to, veorq_u8(b0, last)), vst1q_u8(to + 16, veorq_u8(b1, a0)), vst1q_u8(to + 32, veorq_u8(b2, a1)), vst1q_u8(to + 48, veorq_u8(b3, a2)), last = a3;
    }
    for (; n >= 16; n -= 16, from += 16, to += 16) {
        const uint8x16_t a0 = vld1q_u8(from);
        uint8x16_t b0 = a0;
        rounds(b0), vst1q_u8(to, veorq_u8(b0, last)), last = a0;
    }
    vst1q_u8(iv, last);
#endif
    for (; n >= 16; n -= 16, from += 16, to += 16) {
        u32 s[4], r[4];
        u8 in[16];
        memcpy(in, from, 16), memcpy(s, in, 16);
        for (u32 c = 0; c < 4; c++) s[c] ^= w[40 + c];
        for (u32 round = 9; round; round--) {
            for (u32 c = 0; c < 4; c++)
                r[c] = a.t[s[c] & 255] ^ rol(a.t[s[(c + 3) & 3] >> 8 & 255], 8) ^ rol(a.t[s[(c + 2) & 3] >> 16 & 255], 16) ^ rol(a.t[s[(c + 1) & 3] >> 24], 24) ^ w[4 * round + c];
            memcpy(s, r, 16);
        }
        for (u32 c = 0; c < 4; c++)
            r[c] = (a.inv[s[c] & 255] | a.inv[s[(c + 3) & 3] >> 8 & 255] << 8 | a.inv[s[(c + 2) & 3] >> 16 & 255] << 16 | (u32)a.inv[s[(c + 1) & 3] >> 24] << 24) ^ w[c];
        u8 out[16];
        memcpy(out, r, 16);
        for (u32 k = 0; k < 16; k++) to[k] = out[k] ^ iv[k];
        memcpy(iv, in, 16);
    }
}

std::vector<Disc::File> Disc::files() {
    u8 h[12];
    std::vector<File> out;
    if (!read(0x424, h, 12)) return out;
    const u32 shift = wii ? 2 : 0;
    const u64 at = (u64)be32(h) << shift;
    const u32 size = be32(h + 4) << shift;
    if (size < 12 || size > 16 << 20) return out;
    std::vector<u8> t(size + 1);
    if (!read(at, t.data(), size)) return out;
    const u32 n = be32(&t[8]);
    if (n > size / 12) return out;
    const char *names = (const char *)&t[12 * n];
    const u32 names_size = size - 12 * n;
    std::vector<std::pair<u32, std::string>> dirs{{n, ""}};  // each open folder's end
    for (u32 k = 1; k < n; k++) {
        while (dirs.size() > 1 && k >= dirs.back().first) dirs.pop_back();
        const u8 *e = &t[12 * k];
        const u32 name = be32(e) & 0xFFFFFF;
        const std::string path = dirs.back().second + (name < names_size ? names + name : "?");
        if (e[0]) dirs.push_back({be32(e + 8), path + "/"});
        else out.push_back({path, (u64)be32(e + 4) << shift, be32(e + 8)});
    }
    return out;
}

// What a file gives: its sixteen bytes; the copy of a console's keys, that has it at a place of its own; or a text, each 32 digits together
static void keys_in(const std::string &path, std::vector<Key> &to) {
    Image f;
    if (!f.open(path) || f.size < 16 || f.size > 1 << 20) return;
    std::vector<u8> b(f.size);
    if (!f.read(0, b.data(), b.size())) return;
    const auto one = [&](const u8 *p) {
        Key k;
        memcpy(k.data(), p, 16);
        if (std::find(to.begin(), to.end(), k) == to.end()) to.push_back(k);
    };
    if (b.size() == 16) return one(&b[0]);
    Key k{};
    u32 n = 0;
    b.push_back(0);
    bool text = true;
    for (const u8 c : b) {
        const int low = c | 32, d = c >= '0' && c <= '9' ? c - '0' : low >= 'a' && low <= 'f' ? low - 'a' + 10 : -1;
        if (d >= 0) { if (n < 32) k[n / 2] = k[n / 2] << 4 | d; n++; continue; }
        if (c == ' ' && n < 32 && b.size() < 80) continue;  // (it may be in groups)
        if (n == 32) one(k.data());
        n = 0, text &= !c || c == '\t' || c == '\r' || c == '\n' || c >= 32;
    }
    if (!text && b.size() > 0x24) one(&b[0x14]);         // the console's own memory for them
    if (!text && b.size() > 0x124) one(&b[0x114]);       // the same, after a page of text
}

std::vector<Key> wii_keys(const std::string &common_key, const std::string &image) {
    static std::mutex one;
    static std::string known;
    static std::vector<Key> keys;
    const std::lock_guard lock(one);
    if (known != common_key) {
        known = common_key, keys.clear(), keys_in(common_key, keys);
        const std::string home = common_key.substr(0, common_key.rfind('/') + 1), card = home.size() > 1 ? home.substr(0, home.rfind('/', home.size() - 2) + 1) : "";
        for (const std::string &dir : {home, home + "keys/", home + "games/", card, card + "switch/", card + "switch/cachalote/"}) {
            DIR *d = dir.empty() ? nullptr : opendir(dir.c_str());
            if (!d) continue;
            std::vector<std::string> all;
            while (const dirent *e = readdir(d)) {
                std::string n = e->d_name;
                for (char &c : n) c = tolower((u8)c);
                const bool named = n.find("key") != n.npos && (n.find("common") != n.npos || n.find("kor") != n.npos || n.find("wii") != n.npos);
                if ((named && n.find("prod") == n.npos) || n == "keys.txt" || n == "keys.bin" || n == "key.bin" || n == "ckey.bin" || n == "otp.bin") all.push_back(dir + e->d_name);
            }
            closedir(d);
            std::sort(all.begin(), all.end());
            for (const std::string &f : all) keys_in(f, keys);
        }
    }
    std::vector<Key> some = keys;
    const size_t slash = image.rfind('/'), dot = image.rfind('.');
    if (slash != image.npos) for (const char *n : {"common.key", "common-key.bin"}) keys_in(image.substr(0, slash + 1) + n, some);
    if (dot != image.npos && dot > slash + 1) keys_in(image.substr(0, dot) + ".key", some);
    return some;
}

std::unique_ptr<Disc> open_disc(const std::string &path, const std::string &common_key, std::string &why) {
    Image f;
    u8 magic[8];
    if (!f.open(path)) return why = "The file can't be opened.", nullptr;
    f.read(0, magic, 8);
    bool packed = false;
    std::unique_ptr<Disc> d;
    if (!memcmp(magic, "CISO", 4) || !memcmp(magic, "WBFS", 4)) {
        auto b = std::make_unique<Blocks>();
        b->f.swap(f);
        if (!(magic[0] == 'C' ? open_ciso(*b) : open_wbfs(*b))) return why = "The image's header is damaged.", nullptr;
        d = std::move(b);
    } else if (!memcmp(magic, "RVZ\1", 4) || !memcmp(magic, "WIA\1", 4)) {
        if (!(d = open_rvz(path, why))) return nullptr;
        packed = true;
    } else if (be32(magic) == 32 && !memcmp(magic + 4, "Is\0", 4)) {
        if (!(d = open_wad(path, common_key, why))) return nullptr;
    } else if (!memcmp(magic, "\1\xC0\x0B\xB1", 4)) return why = "GCZ images aren't read: turn it into an RVZ or an ISO first.", nullptr;
    else {
        auto p = std::make_unique<Plain>();
        p->f.swap(f);
        d = std::move(p);
    }
    u8 h[0x60];
    d->read(0, h, sizeof h);
    const bool wii = be32(h + 0x18) == 0x5D1C9EA3, gc = be32(h + 0x1C) == 0xC2339F3D;
    if (!wii && !gc) return why = "This isn't a GameCube or Wii disc image.", nullptr;
    if (wii && !d->installed && !(d = open_wii(std::move(d), packed, common_key, path, why))) return nullptr;
    d->wii = wii;
    memcpy(d->id, h, 6), d->number = h[6], d->path = path;
    d->title.assign((const char *)h + 0x20, strnlen((const char *)h + 0x20, 0x40));
    return d;
}

u64 disc_sum(Disc &d) {
    std::vector<u8> b(0x440), p;
    if (!d.read(0, b.data(), 0x440)) return 0;
    const u64 dol = (u64)be32(&b[0x420]) << (d.wii ? 2 : 0);
    u8 h[0x100];
    if (!d.read(dol, h, sizeof h)) return 0;
    u32 size = 0x100;
    for (u32 k = 0; k < 18; k++) size = std::max(size, be32(h + 4 * k) + be32(h + 0x90 + 4 * k));
    p.resize(std::min(size, 24u << 20)), b.resize(0x440);
    if (!d.read(dol, p.data(), p.size())) return 0;
    u64 v = 14695981039346656037ull;
    for (const auto *of : {&b, &p}) for (u8 x : *of) v = (v ^ x) * 1099511628211ull;
    return v;
}
