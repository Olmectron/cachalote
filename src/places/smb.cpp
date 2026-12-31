// SMB, 2.0.2 and 2.1: the shared folders of Windows, of Samba and of nearly every NAS. smb://name:password@computer/share/folder. Who one is, by NTLM version
// 2; what's asked for goes signed, as the latest Windows want it. From the protocol's own documents, [MS-SMB2] and [MS-NLMP]: their names are in the comments.
#include <algorithm>
#include <chrono>
#include <utility>

#include "digest.h"
#include "places.h"
#include "wire.h"

namespace places {
namespace {
enum { NEGOTIATE, SESSION, LOGOFF, TREE, UNTREE, CREATE, CLOSE, FLUSH, READ, WRITE, LOCK, IOCTL, CANCEL, ECHO, QUERY };
constexpr u32 PENDING = 0x103, MORE = 0xC0000016, NO_MORE = 0x80000006;
const u8 k_ntlm[8] = {'N', 'T', 'L', 'M', 'S', 'S', 'P', 0};

std::vector<u8> bytes(const std::u16string &s) { return {(const u8 *)s.data(), (const u8 *)s.data() + 2 * s.size()}; }
// DER: a kind, its length, what's inside. (Never more than 65535 bytes here)
std::vector<u8> der(u8 kind, const std::vector<u8> &in) {
    std::vector<u8> v{kind};
    if (in.size() < 128) v.push_back(in.size());
    else if (in.size() < 256) v.push_back(0x81), v.push_back(in.size());
    else v.push_back(0x82), v.push_back(in.size() >> 8), v.push_back(in.size());
    return v.insert(v.end(), in.begin(), in.end()), v;
}
std::vector<u8> join(std::vector<u8> a, const std::vector<u8> &b) { return a.insert(a.end(), b.begin(), b.end()), a; }

struct Smb final : Place {
    const Where w;
    Wire wire;
    std::string share, folder;  // of w.folder: "share", "folder/inside"
    u64 message = 0, session = 0, id[2]{};
    u32 tree = 0, credits = 1, largest = 65536, status = 0;
    bool open_ = false, signs = false, large = false;
    digest::Sixteen key{};
    std::vector<u8> in;  // the last answer: its head and what's after it
    explicit Smb(const Where &where) : w(where) {
        const size_t s = w.folder.find('/', 1);
        share = w.folder.empty() ? "" : w.folder.substr(1, s == std::string::npos ? s : s - 1);
        if (s != std::string::npos) folder = w.folder.substr(s + 1);
    }
    u32 most() const override { return largest; }

    // to: a read's bytes go straight there, n of them at the most, and n is how many came
    bool ask(u16 what, const Bytes &body, u32 cost = 1, u8 *to = nullptr, u32 *n = nullptr) {
        Bytes q;
        q.bw(64 + body.size());
        q.raw("\xFE" "SMB", 4), q.h(64), q.h(large ? cost : 0), q.w(0), q.h(what), q.h(256), q.w(signs ? 8 : 0), q.w(0), q.d(message), q.w(0xFEFF), q.w(tree), q.d(session), q.fill(68), q.raw(body.data(), body.size());
        if (signs) {
            const auto s = digest::hmac(digest::sha256, key.data(), 16, &q[4], q.size() - 4);
            memcpy(&q[4 + 48], s.data(), 16);
        }
        const u64 mine = message;
        message += cost, credits -= std::min(credits, cost);
        if (!wire.put(q)) return why = wire.why, false;
        for (;;) {
            u8 h[4];
            if (!wire.take(h, 4)) return why = wire.why, false;
            const u32 size = be32(h) & 0xFFFFFF, first = to ? std::min(size, 80u) : size;
            if (h[0] || size < 64) return wire.shut(), why = "something else answers there", false;
            in.resize(first);
            if (!wire.take(in.data(), first)) return why = wire.why, false;
            if (memcmp(in.data(), "\xFE" "SMB", 4)) return wire.shut(), why = "it only speaks a version of SMB that's too old, or something else", false;
            Bits b(in);
            b.skip(8), status = b.w(), b.skip(2), credits += b.h(), b.skip(8);
            const u64 its = b.d();
            u32 left = size - first;
            const bool ours = its == mine && status != PENDING;
            if (ours && to && !status) {  // what was read begins after its head, at the place it says
                const u8 at = in.size() > 66 ? in[66] : 0;
                Bits r(in.data() + 64, in.size() - 64);
                r.skip(4);
                const u32 got = r.w();
                if (at < 80 || at - 80u > left || got > *n || got > left - (at - 80)) return wire.shut(), why = "the server's answer makes no sense", false;
                u8 skip[256];
                if (at > 80 && !wire.take(skip, at - 80)) return why = wire.why, false;
                if (!wire.take(to, got)) return why = wire.why, false;
                left -= at - 80 + got, *n = got;
            }
            for (u8 nothing[512]; left;) { const u32 k = std::min<u32>(left, sizeof nothing); if (!wire.take(nothing, k)) return why = wire.why, false; left -= k; }
            if (ours) return true;
        }
    }
    Got said(const char *what) {  // of a status
        switch (status) {
            case 0: return FINE;
            case 0xC000000F: case 0xC0000034: case 0xC000003A: case 0xC0000033: case 0xC00000BA: return why = "it isn't there", NOT_THERE;
            case 0xC00000CC: return why = "there's no shared folder called " + share + " there", NOT_THERE;
            case 0xC0000022: return why = w.user.empty() ? "it asks for a name and a password" : "that name isn't let in there", REFUSED;
            case 0xC000006D: case 0xC000006A: case 0xC0000064: return why = w.user.empty() ? "it asks for a name and a password" : "that name and that password aren't let in", REFUSED;
            case 0xC000006E: case 0xC0000072: case 0xC0000071: case 0xC0000234: case 0xC0000193: return why = "that name is known there, but it isn't let in now", REFUSED;
            case 0xC0000203: case 0xC000020C: case 0xC00000C9: return why = "the server ended the session", BROKE;
        }
        char t[96];
        return snprintf(t, sizeof t, "%s (%08x)", what, status), why = t, REFUSED;
    }

    Got start() override {
        if (share.empty()) return why = "the name of the shared folder is missing: smb://computer/folder", REFUSED;
        if (!wire.dial(w.host, w.port ? w.port : 445)) return why = wire.why, BROKE;
        Bytes q;
        q.h(36), q.h(2), q.h(1), q.h(0), q.w(0), q.raw("Cachalote reads!", 16), q.d(0), q.h(0x0202), q.h(0x0210);
        if (!ask(NEGOTIATE, q)) return BROKE;
        if (status) return why = "it only speaks a version of SMB that isn't read here", REFUSED;
        Bits b(in.data() + 64, in.size() - 64);
        b.h();
        const u16 security = b.h(), version = b.h();
        b.skip(18);
        const u32 can = b.w();
        b.w(), largest = b.w();  // (the most a transaction, then a read)
        large = version >= 0x0210 && can & 4;
        largest = std::clamp(largest, 4096u, large ? 1u << 20 : 65536u);
        if (const Got g = say_who()) return g;
        signs = signs && (security & 2 || !w.user.empty());
        Bytes t;
        const auto path = bytes(wide("\\\\" + w.host + "\\" + share));
        t.h(9), t.h(0), t.h(64 + 8), t.h(path.size()), t.raw(path.data(), path.size());
        if (!ask(TREE, t)) return BROKE;
        if (status) return said("the shared folder couldn't be opened");
        tree = Bits(&in[36], 4).w();
        return FINE;
    }
    Got say_who() {
        // NEGOTIATE_MESSAGE: Unicode, target, NTLM, always sign, extended security, target info, 128, 56
        constexpr u32 flags = 0x00000001 | 0x00000004 | 0x00000010 | 0x00000200 | 0x00008000 | 0x00080000 | 0x00800000 | 0x20000000 | 0x80000000;
        Bytes n;
        n.raw(k_ntlm, 8), n.w(1), n.w(flags), n.fill(32);
        // SPNEGO: NegTokenInit, the only way it knows being NTLM's (1.3.6.1.4.1.311.2.2.10), within GSS-API's (1.3.6.1.5.5.2)
        const std::vector<u8> ntlm = {0x2B, 6, 1, 4, 1, 0x82, 0x37, 2, 2, 10}, spnego = {0x2B, 6, 1, 5, 5, 2};
        const auto first = der(0x60, join(der(6, spnego), der(0xA0, der(0x30, join(der(0xA0, der(0x30, der(6, ntlm))), der(0xA2, der(4, n)))))));
        const auto setup = [&](const std::vector<u8> &token) {
            Bytes q;
            q.h(25), q.b(0), q.b(1), q.w(0), q.w(0), q.h(64 + 24), q.h(token.size()), q.d(0), q.raw(token.data(), token.size());
            return ask(SESSION, q);
        };
        if (!setup(first)) return BROKE;
        if (status != MORE) return status ? said("it doesn't let anybody in") : (why = "the server's answer makes no sense", REFUSED);
        session = Bits(&in[40], 8).d();
        const auto at = std::search(in.begin() + 64, in.end(), k_ntlm, k_ntlm + 8);
        if (in.end() - at < 48) return why = "the server doesn't take a name and a password (NTLM is off there)", REFUSED;
        const u8 *const c = &*at;
        const size_t room = in.end() - at;
        const u32 info_size = c[40] | c[41] << 8, info_at = Bits(c + 44, 4).w(), theirs = Bits(c + 20, 4).w();
        if (info_at > room || info_size > room - info_at) return why = "the server's answer makes no sense", REFUSED;
        std::vector<u8> info(c + info_at, c + info_at + info_size);
        // NTLMv2: the password's MD4 signs the name; that signs the server's question, with ours, the time and what it said of itself
        std::string user = w.user, domain;
        if (const size_t s = user.find_first_of("\\;"); s != std::string::npos) domain = user.substr(0, s), user = user.substr(s + 1);
        const bool guest = user.empty();
        if (guest) user = "guest";
        const auto pass = bytes(wide(w.password));
        const auto hash = digest::md4(pass.data(), pass.size());
        std::u16string upper = wide(user);
        for (char16_t &l : upper) if ((l >= 'a' && l <= 'z') || (l >= 0xE0 && l <= 0xFE && l != 0xF7)) l -= 32;
        const auto name = bytes(upper + wide(domain));
        const auto whose = digest::hmac(digest::md5, hash.data(), 16, name.data(), name.size());
        u64 time = ((u64)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count() + 11644473600ull) * 10000000;
        for (Bits i(info); !i.bad;) {  // (the server's own clock, if it says it: MsvAvTimestamp)
            const u16 kind = i.h(), size = i.h();
            if (!kind) break;
            const u8 *p = i.skip(size);
            if (kind == 7 && size == 8 && p) memcpy(&time, p, 8);
        }
        Bytes mine;
        const auto by = digest::md5((const u8 *)&time, 8);  // (our question: any number that isn't used twice)
        mine.w(0x0101), mine.w(0), mine.d(time), mine.raw(by.data(), 8), mine.w(0), mine.raw(info.data(), info.size()), mine.w(0);
        const auto proof = [&] { const auto all = join({c + 24, c + 32}, mine); return digest::hmac(digest::md5, whose.data(), 16, all.data(), all.size()); }();
        key = digest::hmac(digest::md5, whose.data(), 16, proof.data(), 16);
        const auto nt = join({proof.begin(), proof.end()}, mine), d = bytes(wide(domain)), u = bytes(wide(user)), here = bytes(wide("CACHALOTE"));
        const std::vector<u8> lm(24);
        Bytes a, after;
        const auto part = [&](const std::vector<u8> &v) { a.h(v.size()), a.h(v.size()), a.w(64 + after.size()), after.raw(v.data(), v.size()); };
        a.raw(k_ntlm, 8), a.w(3), part(lm), part(nt), part(d), part(u), part(here), part({}), a.w(flags & theirs), a.raw(after.data(), after.size());
        if (!setup(der(0xA1, der(0x30, der(0xA2, der(4, a)))))) return BROKE;
        if (status) return said("that name and that password aren't let in");
        const u16 as = Bits(&in[64 + 2], 2).h();
        signs = !(as & 3);  // (guests and nobody have nothing to sign with)
        return FINE;
    }

    std::u16string name_of(const std::string &path) const {
        std::string p = folder + path;
        for (char &c : p) if (c == '/') c = '\\';
        while (!p.empty() && p.back() == '\\') p.pop_back();
        while (!p.empty() && p[0] == '\\') p.erase(0, 1);
        return wide(p);
    }
    Got close_it() {
        if (!std::exchange(open_, false)) return FINE;
        Bytes q;
        q.h(24), q.h(0), q.w(0), q.d(id[0]), q.d(id[1]);
        return ask(CLOSE, q) ? FINE : BROKE;
    }
    Got open_as(const std::string &path, bool dir, u64 &size) {
        if (const Got g = close_it()) return g;
        const auto name = bytes(name_of(path));
        Bytes q;
        q.h(57), q.b(0), q.b(0), q.w(2), q.d(0), q.d(0), q.w(0x00120081), q.w(0), q.w(7), q.w(1), q.w(dir ? 1 : 0x40), q.h(64 + 56), q.h(name.size()), q.w(0), q.w(0), q.raw(name.data(), name.size());
        if (name.empty()) q.h(0);
        if (!ask(CREATE, q)) return BROKE;
        if (status) return said("it couldn't be opened");
        Bits b(in.data() + 64, in.size() - 64);
        b.skip(48), size = b.d(), b.skip(8), id[0] = b.d(), id[1] = b.d();
        return b.bad ? (why = "the server's answer makes no sense", REFUSED) : (open_ = true, FINE);
    }
    Got list(const std::string &path, std::vector<Entry> &to) override {
        u64 size;
        if (const Got g = open_as(path, true, size)) return g;
        for (bool first = true;; first = false) {
            Bytes q;
            q.h(33), q.b(1), q.b(first), q.w(0), q.d(id[0]), q.d(id[1]), q.h(64 + 32), q.h(2), q.w(65536), q.h('*');  // (FileDirectoryInformation)
            if (!ask(QUERY, q)) return BROKE;
            if (status == NO_MORE) break;
            if (status) return said("its folders can't be looked at");
            Bits h(in.data() + 64, in.size() - 64);
            h.h();
            const u32 at = h.h(), n = h.w();
            if (at > in.size() || n > in.size() - at) return why = "the server's answer makes no sense", REFUSED;
            for (u32 k = 0; k + 64 <= n;) {
                Bits b(&in[at + k], n - k);
                const u32 next = b.w();
                b.skip(36);
                const u64 end = b.d();
                b.skip(8);
                const u32 how = b.w(), l = b.w();
                const u8 *p = b.skip(l);
                if (!p) break;
                Entry e{narrow(p, l), (how & 16) != 0, how & 16 ? 0 : end};
                if (e.name != "." && e.name != "..") to.push_back(e);
                if (!next) break;
                k += next;
            }
        }
        return close_it();
    }
    Got open(const std::string &path, u64 &size) override { return open_as(path, false, size); }
    Got read(u64 at, void *to, u32 n) override {
        for (u8 *p = (u8 *)to; n;) {
            u32 now = std::min(n, largest);
            if (large) now = std::min(now, std::max(1u, credits) * 65536);
            Bytes q;
            q.h(49), q.b(80), q.b(0), q.w(now), q.d(at), q.d(id[0]), q.d(id[1]), q.w(1), q.w(0), q.w(0), q.w(0), q.b(0);
            u32 got = now;
            if (!ask(READ, q, large ? (now + 65535) / 65536 : 1, p, &got)) return BROKE;
            if (status == 0xC0000011) return why = "the file ended before it should", REFUSED;
            if (status) return said("it couldn't be read");
            if (!got) return why = "the file ended before it should", REFUSED;
            p += got, at += got, n -= got;
        }
        return FINE;
    }
};
}  // namespace
std::unique_ptr<Place> make_smb(const Where &w) { return std::make_unique<Smb>(w); }
}  // namespace places
