// The console's zlib (zlib125): what's packed is unpacked in pieces of any size, as the program has them, from where the last one ended.
#include <map>
#include <memory>

#include "cafe.h"
#include "inflate.h"

namespace {
struct Zlib { b32 in, in_left, in_total, out, out_left, out_total, message, state, alloc, free, user, kind, sum, reserved; };  // the program's
struct Unpacker {
    std::vector<u8> hold;     // what was given and couldn't be read yet: the piece ended in the middle of something
    u64 bit = 0;              // where it's being read, in bits
    std::vector<u8> before = std::vector<u8>(1 << 15);
    u64 made = 0;
    enum { HEAD, BLOCK, STORED, CODED, TAIL, DONE, BAD } phase = HEAD;
    s32 window = 15;          // below 0: no head nor tail; more than 15: gzip's
    bool last = false, gzip = false, dry = false;
    u32 left = 0, back = 0;   // of what's stored; or of what's repeated, and from where
    Inflate::Codes codes[2];

    u32 peek(u32 n) const {   // (zeros after the end)
        const size_t at0 = bit >> 3;
        u64 w = 0;
        if (at0 + 8 <= hold.size()) memcpy(&w, &hold[at0], 8);
        else for (size_t k = at0; k < hold.size(); k++) w |= (u64)hold[k] << 8 * (k - at0);
        return (u32)(w >> (bit & 7) & ((1ull << n) - 1));
    }
    bool pass(u32 n) { return bit + n > 8 * (u64)hold.size() ? dry = true, false : (bit += n, true); }
    u32 take(u32 n) { const u32 v = peek(n); return pass(n) ? v : 0; }
    u32 symbol(const Inflate::Codes &c) {
        const u32 w = peek(15);
        if (const u16 q = c.quick[w & 1023]) return pass(q & 15), q >> 4;
        s32 code = 0, start = 0, at0 = 0;
        for (u32 l = 1; l < 16; l++) {
            code |= w >> (l - 1) & 1;
            if (code - c.count[l] < start) return pass(l), c.symbol[at0 + code - start];
            at0 += c.count[l], start = (start + c.count[l]) << 1, code <<= 1;
        }
        return phase = BAD, 256;
    }
    void head() {
        if (window < 0) { phase = BLOCK; return; }
        const u32 a = take(8), b = take(8);
        if (dry) return;
        gzip = window > 15 && a == 0x1F && b == 0x8B;
        if (!gzip) { phase = (a & 15) == 8 && !((a << 8 | b) % 31) && !(b & 32) ? BLOCK : BAD; return; }
        const u32 kind = take(8), flags = take(8);
        take(32), take(16);
        if (flags & 4) for (u32 n = take(16); n && !dry; n--) take(8);
        for (u32 f : {8, 16}) if (flags & f) while (take(8) && !dry) {}
        if (flags & 2) take(16);
        if (!dry) phase = kind == 8 ? BLOCK : BAD;
    }
    void block() {
        static const u8 k_order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        last = take(1);
        const u32 kind = take(2);
        if (dry) return;
        if (kind == 3) { phase = BAD; return; }
        if (!kind) { pass(-bit & 7), left = take(16), take(16); if (!dry) phase = STORED; return; }
        u8 length[320]{}, far[32]{};
        if (kind == 1) {
            for (u32 k = 0; k < 288; k++) length[k] = k < 144 ? 8 : k < 256 ? 9 : k < 280 ? 7 : 8;
            memset(far, 5, 30), codes[0].make(length, 288), codes[1].make(far, 30), phase = CODED;
            return;
        }
        const u32 n = take(5) + 257, m = take(5) + 1, k_ = take(4) + 4;
        for (u32 k = 0; k < k_; k++) length[k_order[k]] = take(3);
        if (dry) return;
        codes[0].make(length, 19), memset(length, 0, 19);
        for (u32 k = 0; k < n + m;) {
            const u32 s = symbol(codes[0]);
            if (dry || phase == BAD) return;
            if (s < 16) { length[k++] = s; continue; }
            const u32 v = s == 16 && k ? length[k - 1] : 0, r = s == 16 ? 3 + take(2) : s == 17 ? 3 + take(3) : 11 + take(7);
            if (dry) return;
            if (k + r > n + m) { phase = BAD; return; }
            for (u32 j = 0; j < r; j++) length[k++] = v;
        }
        memcpy(far, length + n, std::min(m, 32u)), memset(length + n, 0, sizeof length - n), codes[0].make(length, 288), codes[1].make(far, 32), phase = CODED;
    }
    // Until there's no more to read, no more room, or it's over
    void run(u8 *&to, u8 *const end) {
        static const u16 k_len[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const u8 k_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        const auto give = [&](u8 v) { *to++ = before[made++ & 0x7FFF] = v; };
        for (dry = false; phase != DONE && phase != BAD;) {
            const u64 was = bit;  // (what can't be read whole is read again when there's more)
            if (phase == HEAD) head();
            else if (phase == BLOCK) block();
            else if (phase == TAIL) { if (window >= 0) pass(-bit & 7), gzip ? (take(32), take(32)) : take(32); if (!dry) phase = DONE; }
            else if (phase == STORED) {
                while (left && to < end) { const u32 v = take(8); if (dry) return; give(v), left--; }
                if (left) return;
                phase = last ? TAIL : BLOCK;
            } else {
                for (; left && to < end; left--) give(before[(made - back) & 0x7FFF]);
                if (left) return;
                const u32 s = symbol(codes[0]);
                if (dry || phase == BAD || (to == end && s != 256)) { bit = was; return; }  // (with no room it may be over yet)
                if (s < 256) { give(s); continue; }
                if (s == 256) { phase = last ? TAIL : BLOCK; continue; }
                if (s > 285) { phase = BAD; return; }
                const u32 n = k_len[s - 257] + take(k_more[s - 257]), d = symbol(codes[1]);
                if (d > 29 && !dry) { phase = BAD; return; }
                const u32 more = d < 4 ? 0 : d / 2 - 1, far = d < 4 ? d + 1 : ((2 + (d & 1)) << more) + 1 + take(more);
                if (dry) { bit = was; return; }
                if (far > made) { phase = BAD; return; }
                left = n, back = far;
            }
            if (dry) { bit = was; return; }
        }
    }
};
std::map<u32, std::shared_ptr<Unpacker>> g_all;

s32 inflateInit2_(Zlib *z, s32 window, u32, u32) {
    const auto u = std::make_shared<Unpacker>();
    u->window = window, g_all[ea(z)] = u, z->state = ea(z), z->in_total = 0, z->out_total = 0, z->message = 0;
    return 0;
}
s32 inflateInit_(Zlib *z, u32, u32) { return inflateInit2_(z, 15, 0, 0); }
s32 inflateReset(Zlib *z) { const auto f = g_all.find(ea(z)); return f == g_all.end() ? -2 : inflateInit2_(z, f->second->window, 0, 0); }
s32 inflateEnd(Zlib *z) { z->state = 0; return g_all.erase(ea(z)) ? 0 : -2; }
s32 inflate(Zlib *z, u32) {
    const auto f = g_all.find(ea(z));
    if (f == g_all.end()) return -2;
    const std::shared_ptr<Unpacker> u = f->second;
    const Apart apart;
    const u32 given = z->in_left, room = z->out_left;
    const u8 *const in = at<u8>(z->in);
    u8 *const out = at<u8>(z->out), *to = out;
    const size_t had = u->hold.size();
    u->hold.insert(u->hold.end(), in, in + given);
    u->run(to, out + room);
    // What was read goes; what wasn't is the program's again, unless it's the beginning of something that needs more than there is
    const size_t read = std::min<size_t>((u->bit + 7) / 8, u->hold.size()), back = u->dry ? 0 : std::min<size_t>(u->hold.size() - read, given);
    u->hold.resize(u->hold.size() - back);
    const size_t gone = std::min<size_t>(u->bit >> 3, u->hold.size());
    u->hold.erase(u->hold.begin(), u->hold.begin() + gone), u->bit -= 8 * gone;
    const u32 used = given - (u32)back, made = (u32)(to - out);
    z->in += used, z->in_left = (u32)back, z->in_total += used, z->out += made, z->out_left = room - made, z->out_total += made;
    if (u->phase == Unpacker::BAD) return -3;
    if (u->phase == Unpacker::DONE) return 1;
    return !used && !made && had == u->hold.size() ? -5 : 0;
}
const Export k_list[] = {OURS(inflateInit2_), OURS(inflateInit_), OURS(inflateReset), OURS(inflateEnd), OURS(inflate)};
const Joins joins("zlib125", k_list);
}  // namespace
