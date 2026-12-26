#include "zstd.h"

#include <algorithm>

namespace {
u32 top_bit(u32 v) { return 31 - __builtin_clz(v); }

struct Backward {  // bits from the end to the start; past the start they are zeros
    const u8 *p;
    s64 at;  // bits left
    bool start(const u8 *from, size_t n) {
        if (!n || !from[n - 1]) return false;
        p = from, at = (s64)n * 8 - 8 + top_bit(from[n - 1]);
        return true;
    }
    u64 bits(s64 lo, u32 n) const {  // n <= 32, from bit lo on
        u64 v = 0;
        const s64 a = std::max<s64>(lo, 0), b = lo + n;
        if (b <= 0) return 0;
        for (s64 k = a >> 3, sh = 0; k <= (b - 1) >> 3; k++, sh += 8) v |= (u64)p[k] << sh;
        return (v >> (a & 7) & ((1ull << (b - a)) - 1)) << (a - lo);
    }
    u32 read(u32 n) { return n ? at -= n, (u32)bits(at, n) : 0; }
    u32 peek(u32 n) const { return (u32)bits(at - n, n); }
};

struct Fse {
    u32 log = 0;
    struct Entry { u8 symbol, bits; u16 base; } t[512];
    bool ready = false;
    void one(u8 symbol) { log = 0, t[0] = {symbol, 0, 0}, ready = true; }
    bool build(const s16 *p, u32 n, u32 log_) {
        log = log_;
        const u32 size = 1u << log;
        u32 high = size, next[256];
        for (u32 s = 0; s < n; s++) if (p[s] == -1) t[--high].symbol = s, next[s] = 1; else next[s] = p[s];
        const u32 step = (size >> 1) + (size >> 3) + 3;
        u32 at = 0;
        for (u32 s = 0; s < n; s++) for (s32 k = 0; k < p[s]; k++) {
            t[at].symbol = s;
            do at = (at + step) & (size - 1); while (at >= high);
        }
        if (at) return false;
        for (u32 k = 0; k < size; k++) {
            const u32 x = next[t[k].symbol]++;
            t[k].bits = log - top_bit(x), t[k].base = (x << t[k].bits) - size;
        }
        return ready = true;
    }
    // Its description, from p; how many bytes it took, 0 if damaged
    size_t read(const u8 *p, size_t n, u32 max_log, u32 max_symbols) {
        size_t at = 0;
        auto get = [&](u32 k) { u32 v = 0; for (u32 j = 0; j < k; j++, at++) if (at / 8 < n) v |= (u32)(p[at / 8] >> (at & 7) & 1) << j; return v; };
        const u32 l = get(4) + 5;
        if (l > max_log) return 0;
        s16 prob[256]{};
        u32 s = 0;
        for (s32 left = 1 << l; left > 0 && s < max_symbols;) {
            const u32 b = top_bit(left + 1) + 1, mask = (1u << (b - 1)) - 1, few = (1u << b) - 1 - (left + 1);
            u32 v = get(b);
            if ((v & mask) < few) at--, v &= mask;
            else if (v > mask) v -= few;
            const s32 q = (s32)v - 1;
            left -= q < 0 ? -q : q;
            if (left < 0) return 0;
            prob[s++] = q;
            if (!q) for (u32 r = 3; r == 3;) { r = get(2), s += r; if (s > max_symbols) return 0; }
        }
        const size_t took = (at + 7) / 8;
        return took <= n && build(prob, s, l) ? took : 0;
    }
};

const s16 k_ll[36] = {4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1};
const s16 k_ml[53] = {1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1};
const s16 k_of[29] = {1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1};
const u32 k_ll_base[36] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 18, 20, 22, 24, 28, 32, 40, 48, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536};
const u8 k_ll_bits[36] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
const u32 k_ml_base[21] = {35, 37, 39, 41, 43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051, 4099, 8195, 16387, 32771, 65539};
const u8 k_ml_bits[21] = {1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

struct Decoder {
    std::vector<u8> &out;
    size_t frame = 0;
    std::vector<u8> lit;
    std::vector<std::pair<u8, u8>> huff;  // (symbol, bits), by the next huff_log bits
    u32 huff_log = 0;
    Fse ll, of, ml;
    u32 rep[3];

    size_t tree(const u8 *p, size_t n) {
        if (!n) return 0;
        u8 w[256]{};
        u32 count = 0;
        size_t took;
        if (p[0] >= 128) {
            count = p[0] - 127, took = 1 + (count + 1) / 2;
            if (took > n) return 0;
            for (u32 k = 0; k < count; k++) w[k] = k & 1 ? p[1 + k / 2] & 15 : p[1 + k / 2] >> 4;
        } else {
            took = 1 + p[0];
            Fse f;
            Backward b;
            const size_t t = took <= n ? f.read(p + 1, p[0], 6, 256) : 0;
            if (!t || !b.start(p + 1 + t, p[0] - t)) return 0;
            u32 s[2];
            s[0] = b.read(f.log), s[1] = b.read(f.log);
            for (u32 k = 0; count < 254; k ^= 1) {
                const auto &e = f.t[s[k]];
                w[count++] = e.symbol, s[k] = e.base + b.read(e.bits);
                if (b.at < 0) { w[count++] = f.t[s[k ^ 1]].symbol; break; }
            }
            if (b.at >= 0) return 0;
        }
        u32 sum = 0;
        for (u32 k = 0; k < count; k++) { if (w[k] > 12) return 0; sum += w[k] ? 1u << (w[k] - 1) : 0; }
        if (!sum) return 0;
        huff_log = top_bit(sum) + 1;
        const u32 left = (1u << huff_log) - sum;
        if (huff_log > 11 || left & (left - 1)) return 0;
        w[count++] = top_bit(left) + 1;
        huff.resize(1u << huff_log);
        u32 at = 0;
        for (u32 r = 1; r <= huff_log; r++) for (u32 k = 0; k < count; k++) if (w[k] == r)
            for (u32 j = 0; j < 1u << (r - 1); j++) huff[at++] = {(u8)k, (u8)(huff_log + 1 - r)};
        return at == huff.size() ? took : 0;
    }
    bool stream(const u8 *p, size_t n, u8 *to, size_t count) {
        Backward b;
        if (!b.start(p, n)) return false;
        for (; count; count--) { const auto &e = huff[b.peek(huff_log)]; *to++ = e.first, b.at -= e.second; }
        return b.at == 0;
    }
    size_t literals(const u8 *p, size_t n) {
        if (!n) return 0;
        const u32 kind = p[0] & 3, form = p[0] >> 2 & 3, head = kind < 2 ? form == 1 ? 2 : form == 3 ? 3 : 1 : form < 2 ? 3 : form + 2;
        if (n < head) return 0;
        u64 v = 0;
        for (u32 k = 0; k < head; k++) v |= (u64)p[k] << 8 * k;
        if (kind < 2) {
            const u32 size = v >> (head == 1 ? 3 : 4), took = kind ? 1 : size;
            if (size > 1 << 17 || head + took > n) return 0;
            if (kind) lit.assign(size, p[head]);
            else lit.assign(p + head, p + head + size);
            return head + took;
        }
        const u32 b = form < 2 ? 10 : form == 2 ? 14 : 18, size = v >> 4 & ((1u << b) - 1), packed = v >> (4 + b) & ((1u << b) - 1);
        if (size > 1 << 17 || head + packed > n) return 0;
        const u8 *q = p + head;
        size_t have = packed;
        if (kind == 2) {
            const size_t t = tree(q, have);
            if (!t) return 0;
            q += t, have -= t;
        }
        if (huff.empty()) return 0;
        lit.resize(size);
        if (!form) return stream(q, have, lit.data(), size) ? head + packed : 0;
        if (have < 6) return 0;
        size_t at = 6;
        const size_t each = (size + 3) / 4;
        for (u32 k = 0; k < 4; k++) {
            const size_t bytes = k < 3 ? q[2 * k] | q[2 * k + 1] << 8 : have - std::min(at, have), first = each * k;
            if (at + bytes > have || first > size || !stream(q + at, bytes, lit.data() + first, k < 3 ? std::min(each, size - first) : size - first)) return 0;
            at += bytes;
        }
        return head + packed;
    }
    bool copy(size_t offset, size_t n) {
        const size_t at = out.size();
        if (!offset || offset > at - frame) return false;
        out.resize(at + n);
        u8 *to = out.data() + at;
        const u8 *from = to - offset;
        if (offset >= n) memcpy(to, from, n);
        else while (n--) *to++ = *from++;
        return true;
    }
    bool block(const u8 *p, size_t n) {
        size_t at = literals(p, n);
        if (!at || at >= n) return false;
        u32 count = p[at++];
        if (count == 255) { if (at + 2 > n) return false; count = (p[at] | p[at + 1] << 8) + 0x7F00, at += 2; }
        else if (count >= 128) { if (at >= n) return false; count = (count - 128) << 8 | p[at++]; }
        size_t used = 0;
        if (count) {
            if (at >= n) return false;
            const u32 modes = p[at++];
            auto table = [&](Fse &f, u32 mode, const s16 *def, u32 def_n, u32 def_log, u32 max_log, u32 max_symbols) {
                if (mode == 0) return f.build(def, def_n, def_log);
                if (mode == 1) return at < n && p[at] < max_symbols && (f.one(p[at++]), true);
                if (mode == 3) return f.ready;
                const size_t t = f.read(p + at, n - at, max_log, max_symbols);
                return at += t, t > 0;
            };
            Backward b;
            if (!table(ll, modes >> 6, k_ll, 36, 6, 9, 36) || !table(of, modes >> 4 & 3, k_of, 29, 5, 8, 32) || !table(ml, modes >> 2 & 3, k_ml, 53, 6, 9, 53) || !b.start(p + at, n - at)) return false;
            u32 l = b.read(ll.log), o = b.read(of.log), m = b.read(ml.log);
            for (u32 k = 0; k < count; k++) {
                const auto &el = ll.t[l], &eo = of.t[o], &em = ml.t[m];
                u32 offset = (1u << eo.symbol) + b.read(eo.symbol);
                const u32 match = em.symbol < 32 ? em.symbol + 3 : k_ml_base[em.symbol - 32] + b.read(k_ml_bits[em.symbol - 32]);
                const u32 plain = k_ll_base[el.symbol] + b.read(k_ll_bits[el.symbol]);
                if (offset > 3) offset -= 3, rep[2] = rep[1], rep[1] = rep[0], rep[0] = offset;
                else {
                    const u32 which = offset - 1 + !plain;
                    offset = which == 3 ? rep[0] - 1 : rep[which];
                    if (which > 1) rep[2] = rep[1];
                    if (which) rep[1] = rep[0], rep[0] = offset;
                }
                if (used + plain > lit.size()) return false;
                out.insert(out.end(), lit.begin() + used, lit.begin() + used + plain), used += plain;
                if (!copy(offset, match)) return false;
                if (k + 1 < count) l = el.base + b.read(el.bits), m = em.base + b.read(em.bits), o = eo.base + b.read(eo.bits);
            }
            if (b.at != 0) return false;
        }
        out.insert(out.end(), lit.begin() + used, lit.end());
        return true;
    }
};
}  // namespace

bool zstd_decode(const u8 *in, size_t size, std::vector<u8> &out) {
    out.clear();
    auto le = [&](size_t at, u32 n) { u64 v = 0; for (u32 k = 0; k < n; k++) v |= (u64)in[at + k] << 8 * k; return v; };
    for (size_t at = 0; at + 4 <= size;) {
        const u32 magic = le(at, 4);
        at += 4;
        if (magic >> 4 == 0x184D2A5) {  // something else's, to be passed over
            if (at + 4 > size) return false;
            at += 4 + le(at, 4);
            continue;
        }
        if (magic != 0xFD2FB528 || at >= size) return false;
        const u32 h = in[at++], one = h >> 5 & 1, len = h >> 6 ? 1u << (h >> 6) : one, dict = "\0\1\2\4"[h & 3];
        at += !one + dict;
        if (at + len > size) return false;
        const u64 total = len ? le(at, len) + (len == 2 ? 256 : 0) : 0;
        at += len;
        Decoder d{out};
        d.frame = out.size(), d.rep[0] = 1, d.rep[1] = 4, d.rep[2] = 8;
        if (total < 1u << 30) out.reserve(out.size() + total);
        for (bool last = false; !last;) {
            if (at + 3 > size) return false;
            const u32 b = le(at, 3), kind = b >> 1 & 3, n = b >> 3, took = kind == 1 ? 1 : n;
            at += 3, last = b & 1;
            if (at + took > size || kind == 3) return false;
            if (kind == 0) out.insert(out.end(), in + at, in + at + n);
            else if (kind == 1) out.insert(out.end(), n, in[at]);
            else if (!d.block(in + at, n)) return false;
            at += took;
        }
        if (h & 4) at += 4;  // (its checksum: the image has its own)
    }
    return true;
}
