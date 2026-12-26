#include "package.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "key.h"

// (the files themselves, in the program)
#define FILE_IN(name, path) \
    __asm__(".pushsection .rodata." #name ",\"a\"\n.balign 16\n.globl " #name "\n" #name ":\n.incbin \"" path "\"\n.globl " #name "_end\n" #name "_end:\n.popsection"); \
    extern "C" const u8 name[], name##_end[]
FILE_IN(icon_main, "src/icon/main.nso");
FILE_IN(icon_npdm, "src/icon/main.npdm");

namespace icon {
namespace {
using Bytes = std::vector<u8>;
const char k_path[] = "3ds-nx: the path of the NRO", k_args[] = "3ds-nx: its arguments";  // (the places in main.nso, 512 and 1024 bytes)
size_t up(size_t n, size_t to) { return (n + to - 1) / to * to; }
void put(Bytes &b, const void *p, size_t n) { b.insert(b.end(), (const u8 *)p, (const u8 *)p + n); }
void w32(u8 *p, u32 v) { memcpy(p, &v, 4); }
void w64(u8 *p, u64 v) { memcpy(p, &v, 8); }
u32 r32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }

// ---- SHA-256
struct Hash { u8 b[32]; };
u32 ror(u32 v, int n) { return v >> n | v << (32 - n); }
// (the fractions of the first primes' cube roots, and of their square roots)
const u32 k_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74,
    0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
    0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e,
    0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
    0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
struct Sha {
    u32 h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    u8 buf[64];
    u64 size = 0;
    void block(const u8 *p) {
        u32 w[64], s[8];
        for (int i = 0; i < 16; i++) w[i] = be32(p + 4 * i);
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(s, h, sizeof s);
        for (int i = 0; i < 64; i++) {
            const u32 a = s[7] + (ror(s[4], 6) ^ ror(s[4], 11) ^ ror(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k_k[i] + w[i];
            const u32 b = (ror(s[0], 2) ^ ror(s[0], 13) ^ ror(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            memmove(s + 1, s, 28), s[4] += a, s[0] = a + b;
        }
        for (int i = 0; i < 8; i++) h[i] += s[i];
    }
    Sha &add(const void *d, size_t n) {
        for (const u8 *p = (const u8 *)d; n;) {
            const size_t in = size % 64, m = std::min(n, 64 - in);
            if (m == 64) block(p);
            else if (memcpy(buf + in, p, m); in + m == 64) block(buf);
            p += m, n -= m, size += m;
        }
        return *this;
    }
    Hash end() {
        u8 last[72] = {0x80}, l[8];
        put64(l, size * 8), add(last, 1 + (119 - size % 64) % 64), add(l, 8);
        Hash r;
        for (int i = 0; i < 8; i++) put32(r.b + 4 * i, h[i]);
        return r;
    }
};
Hash sha256(const void *p, size_t n) { return Sha().add(p, n).end(); }

// ---- AES-128, to encrypt
struct Aes {
    u8 r[176];
    static u8 x2(u8 v) { return (u8)(v << 1 ^ (v >> 7) * 0x1B); }
    static const u8 *box() {
        static const struct Box {
            u8 s[256];
            Box() {
                u8 p = 1, q = 1;
                do {
                    p = (u8)(p ^ x2(p)), q ^= q << 1, q ^= q << 2, q ^= q << 4;
                    if (q & 0x80) q ^= 9;
                    const auto rl = [&](int n) { return (u8)(q << n | q >> (8 - n)); };
                    s[p] = (u8)(q ^ rl(1) ^ rl(2) ^ rl(3) ^ rl(4) ^ 0x63);
                } while (p != 1);
                s[0] = 0x63;
            }
        } b;
        return b.s;
    }
    explicit Aes(const u8 *key) {
        const u8 *const s = box();
        memcpy(r, key, 16);
        u8 c = 1;
        for (int i = 16; i < 176; i += 4) {
            u8 t[4] = {r[i - 4], r[i - 3], r[i - 2], r[i - 1]};
            if (i % 16 == 0) { const u8 f = t[0]; t[0] = s[t[1]] ^ c, t[1] = s[t[2]], t[2] = s[t[3]], t[3] = s[f], c = x2(c); }
            for (int j = 0; j < 4; j++) r[i + j] = r[i - 16 + j] ^ t[j];
        }
    }
    void block(u8 *b) const {
        const u8 *const s = box();
        for (int j = 0; j < 16; j++) b[j] ^= r[j];
        for (int n = 1; n <= 10; n++) {
            u8 t[16];
            for (int j = 0; j < 16; j++) t[j] = s[b[(j + 4 * (j % 4)) % 16]];
            if (n < 10) for (int c = 0; c < 16; c += 4) {
                const u8 all = t[c] ^ t[c + 1] ^ t[c + 2] ^ t[c + 3], first = t[c];
                for (int j = 0; j < 4; j++) t[c + j] ^= all ^ x2(t[c + j] ^ (j < 3 ? t[c + j + 1] : first));
            }
            for (int j = 0; j < 16; j++) b[j] = t[j] ^ r[n * 16 + j];
        }
    }
    void counter(u64 at, u8 *p, size_t n) const {  // at: in blocks
        for (size_t done = 0; done < n; at++) {
            u8 c[16] = {};
            put64(c + 8, at), block(c);
            for (int k = 0; k < 16 && done < n; k++) p[done++] ^= c[k];
        }
    }
};

// ---- the files inside
Bytes pfs0(const std::vector<std::pair<std::string, const Bytes *>> &files) {
    std::string names;
    for (const auto &f : files) names += f.first + '\0';
    const size_t head = up(0x10 + 0x18 * files.size() + names.size(), 0x20);
    names.resize(head - 0x10 - 0x18 * files.size());
    Bytes b(0x10 + 0x18 * files.size());
    memcpy(&b[0], "PFS0", 4), w32(&b[4], files.size()), w32(&b[8], names.size());
    u64 at = 0, name = 0;
    for (size_t k = 0; k < files.size(); k++) {
        u8 *e = &b[0x10 + 0x18 * k];
        w64(e, at), w64(e + 8, files[k].second->size()), w32(e + 16, name);
        at += files[k].second->size(), name += files[k].first.size() + 1;
    }
    put(b, names.data(), names.size());
    for (const auto &f : files) put(b, f.second->data(), f.second->size());
    return b;
}

// a file system's section: its bytes and its header
struct Section {
    Bytes body, head = Bytes(0x200);
};
Section pfs_section(const Bytes &fs, size_t block) {
    Section s;
    for (size_t at = 0; at < fs.size(); at += block) put(s.body, sha256(&fs[at], std::min(block, fs.size() - at)).b, 32);
    const size_t hashes = s.body.size(), start = up(hashes, 0x200);
    u8 *h = s.head.data();
    h[0] = 2, h[2] = 1, h[3] = 2, h[4] = 3;
    memcpy(h + 8, sha256(s.body.data(), hashes).b, 32);
    w32(h + 0x28, block), w32(h + 0x2C, 2), w64(h + 0x38, hashes), w64(h + 0x40, start), w64(h + 0x48, fs.size());
    s.body.resize(start);
    put(s.body, fs.data(), fs.size());
    s.body.resize(up(s.body.size(), 0x200));
    return s;
}

Section romfs_section(const std::vector<std::pair<std::string, const Bytes *>> &files) {  // all of them in its root
    Bytes fs(0x200), entries;
    u32 buckets[3] = {~0u, ~0u, ~0u};
    for (size_t k = 0; k < files.size(); k++) {
        const auto &[name, data] = files[k];
        u32 x = 123456789;
        for (u8 c : name) x = (x >> 5 | x << 27) ^ c;
        const u32 at = entries.size();
        fs.resize(up(fs.size(), 16));
        entries.resize(at + 32 + up(name.size(), 4));
        u8 *e = &entries[at];
        w32(e + 4, k + 1 < files.size() ? entries.size() : ~0u), w64(e + 8, fs.size() - 0x200), w64(e + 16, data->size());
        w32(e + 24, buckets[x % 3]), w32(e + 28, name.size());
        buckets[x % 3] = at;
        memcpy(e + 32, name.data(), name.size());
        put(fs, data->data(), data->size());
    }
    fs.resize(up(fs.size(), 4));
    const u32 dirs = fs.size();
    const u32 dir[9] = {0, ~0u, ~0u, 0, ~0u, ~0u, 0, ~0u, 0};  // the hashes (one name, the root's, of hash 123456789), then the root
    static_assert(123456789 % 3 == 0);
    put(fs, dir, sizeof dir), put(fs, buckets, sizeof buckets), put(fs, entries.data(), entries.size());
    const u64 head[10] = {0x50, dirs, 12, dirs + 12, 24, dirs + 36, 12, dirs + 48, entries.size(), 0x200};
    memcpy(&fs[0], head, sizeof head);

    constexpr size_t block = 0x4000;
    Bytes level[6];
    level[5] = fs;
    for (int k = 4; k >= 0; k--) {
        Bytes up_to = level[k + 1];
        up_to.resize(up(up_to.size(), block));
        for (size_t at = 0; at < up_to.size(); at += block) put(level[k], sha256(&up_to[at], block).b, 32);
        level[k].resize(up(level[k].size(), block));
    }
    Section s;
    u8 *h = s.head.data();
    h[0] = 2, h[3] = 3, h[4] = 3;
    memcpy(h + 8, "IVFC", 4), w32(h + 12, 0x20000), w32(h + 16, 32), w32(h + 20, 7);
    for (int k = 0; k < 6; k++) {
        u8 *l = h + 0x18 + 0x18 * k;
        w64(l, s.body.size()), w64(l + 8, level[k].size()), w32(l + 16, 14);
        put(s.body, level[k].data(), level[k].size());
        s.body.resize(up(s.body.size(), block));
    }
    memcpy(h + 0xC8, sha256(level[0].data(), level[0].size()).b, 32);
    return s;
}

// RSA-2048 with key.h's: SHA-256 and PSS, a salt of 32 bytes
void mul(u32 *r, const u32 *a, const u32 *b, u32 n0) {  // Montgomery's: a * b / 2^2048
    u32 t[66] = {};
    for (int i = 0; i < 64; i++) {
        u64 c = 0;
        for (int j = 0; j < 64; j++) c += (u64)a[i] * b[j] + t[j], t[j] = (u32)c, c >>= 32;
        c += t[64], t[64] = (u32)c, t[65] = (u32)(c >> 32);
        const u32 m = t[0] * n0;
        c = ((u64)m * k_home_n[0] + t[0]) >> 32;
        for (int j = 1; j < 64; j++) c += (u64)m * k_home_n[j] + t[j], t[j - 1] = (u32)c, c >>= 32;
        c += t[64], t[63] = (u32)c, t[64] = t[65] + (u32)(c >> 32);
    }
    s64 c = 0;
    u32 d[64];
    for (int j = 0; j < 64; j++) c += (s64)t[j] - k_home_n[j], d[j] = (u32)c, c >>= 32;
    memcpy(r, t[64] || c >= 0 ? d : t, 256);
}
void sign(const u8 *p, size_t n, u8 *out) {
    const Hash m = sha256(p, n);
    u8 salt[32], em[256] = {};
    memcpy(salt, sha256(m.b, 32).b, 32);  // (any will do: the key is public)
    const Hash hash = Sha().add(em, 8).add(m.b, 32).add(salt, 32).end();
    constexpr size_t db = 256 - 32 - 1;
    em[db - 33] = 1, memcpy(em + db - 32, salt, 32);
    for (u32 k = 0, at = 0; at < db; k++) {
        const u8 count[4] = {0, 0, 0, (u8)k};
        const Hash x = Sha().add(hash.b, 32).add(count, 4).end();
        for (int i = 0; i < 32 && at < db; i++) em[at++] ^= x.b[i];
    }
    em[0] &= 0x7F, memcpy(em + db, hash.b, 32), em[255] = 0xBC;

    u32 n0 = 1, x[64], r[64], one[64] = {1};
    for (int i = 0; i < 5; i++) n0 *= 2 - k_home_n[0] * n0;
    n0 = -n0;
    for (int i = 0; i < 64; i++) x[i] = (u32)em[252 - 4 * i] << 24 | em[253 - 4 * i] << 16 | em[254 - 4 * i] << 8 | em[255 - 4 * i];
    u32 rr[64] = {1};  // 2^4096 mod n, by doubling
    for (int i = 0; i < 4096; i++) {
        u64 c = 0;
        for (u32 &w : rr) c += (u64)w << 1, w = (u32)c, c >>= 32;
        s64 b = 0;
        u32 d[64];
        for (int j = 0; j < 64; j++) b += (s64)rr[j] - k_home_n[j], d[j] = (u32)b, b >>= 32;
        if (c || b >= 0) memcpy(rr, d, 256);
    }
    mul(x, x, rr, n0), mul(r, one, rr, n0);
    for (int i = 2047; i >= 0; i--) {
        mul(r, r, r, n0);
        if (k_home_d[i / 32] >> i % 32 & 1) mul(r, r, x, n0);
    }
    mul(r, r, one, n0);
    for (int i = 0; i < 64; i++)
        for (int k = 0; k < 4; k++) out[255 - 4 * i - k] = (u8)(r[i] >> 8 * k);
}

Content content(u8 type, u64 id, Section s, const Keys &keys) {
    Content c;
    c.type = type;
    Bytes &f = c.file;
    f.resize(0xC00);
    u8 *h = f.data();
    memcpy(h + 0x200, "NCA3", 4), h[0x205] = type == 0 ? 1 : type == 1 ? 0 : 2;
    w64(h + 0x208, 0xC00 + s.body.size()), w64(h + 0x210, id), w32(h + 0x21C, 0x000C1100);
    w32(h + 0x240, 0xC00 / 0x200), w32(h + 0x244, (0xC00 + s.body.size()) / 0x200), h[0x248] = 1;
    memcpy(h + 0x280, sha256(s.head.data(), 0x200).b, 32);
    memcpy(h + 0x400, s.head.data(), 0x200);
    u8 body[16];
    memcpy(body, sha256(h + 0x200, 0x200).b, 16);  // (the body's key: any will do)
    for (int k = 0; k < 4; k++) memcpy(h + 0x300 + 16 * k, body, 16), Aes(keys.area).block(h + 0x300 + 16 * k);
    if (type == 1) sign(h + 0x200, 0x200, h + 0x100);
    Aes(body).counter(0xC0, s.body.data(), s.body.size());
    put(f, s.body.data(), s.body.size());
    h = f.data();
    const Aes one(keys.header[0]), two(keys.header[1]);
    for (int k = 0; k < 6; k++) {  // XTS, each 0x200 bytes a sector, its number written high byte first
        u8 t[16] = {};
        t[15] = (u8)k, two.block(t);
        for (u8 *p = h + 0x200 * k; p < h + 0x200 * (k + 1); p += 16) {
            for (int i = 0; i < 16; i++) p[i] ^= t[i];
            one.block(p);
            for (int i = 0; i < 16; i++) p[i] ^= t[i];
            u8 carry = 0;
            for (u8 &b : t) {
                const u8 next = b >> 7;
                b = (u8)(b << 1 | carry), carry = next;
            }
            if (carry) t[0] ^= 0x87;
        }
    }
    memcpy(c.id, sha256(f.data(), f.size()).b, 16);
    return c;
}

std::string hex(const u8 *p, size_t n) {
    std::string s;
    char b[3];
    for (size_t k = 0; k < n; k++) snprintf(b, sizeof b, "%02x", p[k]), s += b;
    return s;
}

void text(u8 *to, size_t most, std::string s) {  // cut between letters
    while (s.size() >= most) {
        while (!s.empty() && ((u8)s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty()) s.pop_back();
    }
    memcpy(to, s.data(), s.size());
}

}  // namespace

bool Keys::load(const std::string &path) {
    std::string all(1 << 18, 0);
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    all.resize(fread(all.data(), 1, all.size(), f)), fclose(f);
    int found = 0;
    const auto take = [&](const char *name, u8 *to, int n) {
        for (size_t s = 0; s < all.size();) {
            const size_t e = std::min(all.find('\n', s), all.size());
            std::string line;
            for (size_t k = s; k < e; k++)
                if (!isspace((u8)all[k])) line += all[k];
            s = e + 1;
            const std::string start = std::string(name) + "=";
            if (line.rfind(start, 0) || line.size() != start.size() + 32 * n) continue;
            for (int k = 0; k < 16 * n; k++) to[k] = (u8)strtoul(line.substr(start.size() + 2 * k, 2).c_str(), nullptr, 16);
            found++;
            return;
        }
    };
    take("header_key", header[0], 2), take("key_area_key_application_00", area, 1);
    return found == 2;
}

u64 id_of(const std::string &path) {
    std::string p = path.substr(std::min(path.find('/'), path.size()));
    for (char &c : p) c = (char)tolower((u8)c);  // (the card doesn't tell capitals apart)
    const Hash h = sha256(p.data(), p.size());
    return 0x01FF3F0000000000ull | (u64)h.b[0] << 32 | (u64)h.b[1] << 24 | (u64)h.b[2] << 16 | (h.b[3] & 0xE0) << 8;
}
bool ours(u64 id) { return id >> 40 == 0x01FF3F; }

bool make(const Icon &icon, const Keys &keys, Package &out, std::string &why) {
    if (icon.nro.size() >= 512 || icon.args.size() >= 1024) return why = "the path is too long", false;
    // the program: where it goes and with what
    Bytes main(icon_main, icon_main_end), npdm(icon_npdm, icon_npdm_end);
    for (const auto &[mark, value, room] : {std::tuple<const char *, const std::string &, size_t>{k_path, icon.nro, 512}, {k_args, icon.args, 1024}}) {
        const auto at = std::search(main.begin(), main.end(), mark, mark + strlen(mark) + 1);
        if (at == main.end()) return why = "this program is damaged", false;
        std::fill(at, at + room, 0), std::copy(value.begin(), value.end(), at);
    }
    const u32 aci = r32(&npdm[0x70]), acid = r32(&npdm[0x78]);
    w64(&npdm[aci + 0x10], icon.id), w64(&npdm[acid + 0x210], icon.id), w64(&npdm[acid + 0x218], icon.id);
    out.contents.push_back(content(1, icon.id, pfs_section(pfs0({{"main", &main}, {"main.npdm", &npdm}}), 0x10000), keys));

    // its name, its picture, and what the console asks of any title
    Bytes nacp(0x4000);
    for (int lang = 0; lang < 16; lang++) text(&nacp[0x300 * lang], 0x200, icon.name), text(&nacp[0x300 * lang + 0x200], 0x100, icon.author);
    // (Who plays isn't asked and no room is taken for saves, which are on the card: with it, an icon wouldn't open on a console with little free)
    w32(&nacp[0x302C], 0xBFF), nacp[0x3036] = 1;  // (the languages; the warning before closing)
    const u8 ages[16] = {12, 255, 255, 10, 255, 12, 12, 12, 12, 12, 13, 13, 255, 255, 255, 255};
    memcpy(&nacp[0x3040], ages, 16), memset(&nacp[0x3050], 0xFF, 16), memcpy(&nacp[0x3060], "1.0.0", 5);
    w64(&nacp[0x3038], icon.id), w64(&nacp[0x3070], icon.id + 0x1000), w64(&nacp[0x3078], icon.id);
    for (int k = 0; k < 8; k++) w64(&nacp[0x30B0 + 8 * k], 0x01FF3E0000000000);  // (whose rooms it finds by local wireless: those of every icon of Toronja Loader's for a file)
    nacp[0x30F0] = 2;
    out.contents.push_back(content(3, icon.id, romfs_section({{"control.nacp", &nacp}, {"icon_AmericanEnglish.dat", &icon.picture}}), keys));

    // the record of both
    Bytes m(0x30);
    w64(&m[0], icon.id), m[12] = 0x80, m[14] = 16, m[16] = (u8)out.contents.size(), w64(&m[0x20], icon.id + 0x800);
    for (const Content &c : out.contents) {
        put(m, sha256(c.file.data(), c.file.size()).b, 32), put(m, c.id, 16);
        u8 e[8] = {};
        w32(e, c.file.size()), e[6] = c.type;
        put(m, e, 8);
    }
    m.resize(m.size() + 32);
    u8 id[8];
    put64(id, icon.id);
    out.contents.push_back(content(0, icon.id, pfs_section(pfs0({{"Application_" + hex(id, 8) + ".cnmt", &m}}), 0x1000), keys));

    std::vector<std::pair<std::string, const Bytes *>> files;
    for (const Content &c : out.contents) files.push_back({hex(c.id, 16) + (c.type ? ".nca" : ".cnmt.nca"), &c.file});
    out.nsp = pfs0(files);
    return true;
}

}  // namespace icon
