// NFS, version 3 over TCP: what Linux and most NAS share folders with. Who asks is a number (the place's name, if it's one; 0 otherwise, which servers take
// for nobody in particular).
#include <algorithm>
#include <cstdlib>

#include "places.h"
#include "wire.h"

namespace places {
namespace {
struct Rpc {
    Wire wire;
    u32 id = 0x43414348, whose = 0;
    std::vector<u8> in;  // the last answer, after its head
    std::string why;
    static void text(Bytes &q, const void *p, u32 n) { q.bw(n), q.raw(p, n), q.fill((q.size() + 3) & ~size_t(3)); }
    static void text(Bytes &q, const std::string &s) { text(q, s.data(), s.size()); }
    // to, n: where the last `n` bytes of the answer go, of a read: they aren't kept twice. Those it had go to n
    bool call(u32 program, u32 version, u32 what, const Bytes &args, u8 *to = nullptr, u32 *n = nullptr) {
        Bytes q;
        q.bw(0), q.bw(++id), q.bw(0), q.bw(2), q.bw(program), q.bw(version), q.bw(what);
        Bytes who;
        who.bw(0), text(who, "cachalote"), who.bw(whose), who.bw(whose), who.bw(0);
        q.bw(1), text(q, who.data(), who.size()), q.bw(0), q.bw(0), q.raw(args.data(), args.size());
        put32(q.data(), 0x80000000u | (u32)(q.size() - 4));
        if (!wire.put(q)) return why = wire.why, false;
        in.clear();
        u32 got = 0;
        for (bool last = false; !last;) {  // it comes in parts, each with its size
            u8 h[4];
            if (!wire.take(h, 4)) return why = wire.why, false;
            u32 left = be32(h) & 0x7FFFFFFF;
            last = h[0] >> 7;
            if (left > 64 << 20) return wire.shut(), why = "something else answers there", false;
            const u32 head = to ? 200 : left;  // (a read's answer has some 130 bytes before what was read)
            while (left) {
                const u32 k = in.size() < head || !to ? std::min(left, to ? head - (u32)in.size() : left) : left;
                if (in.size() < head || !to) { const size_t was = in.size(); in.resize(was + k); if (!wire.take(&in[was], k)) return why = wire.why, false; }
                else { if (got + k > *n + 8 || !wire.take(to + got, k)) return wire.shut(), why = wire.why, false; got += k; }
                left -= k;
            }
        }
        Bits b(in);
        const bool mine = b.bw() == id && b.bw() == 1;
        if (!mine || b.bw()) return why = "the server doesn't take what it's asked (it may only speak NFS 4)", false;
        b.bw();
        const u32 v = b.bw();
        b.skip((v + 3) & ~3u);
        if (b.bw() || b.bad) return why = "the server doesn't speak NFS 3", false;
        in.erase(in.begin(), in.end() - (b.e - b.p));
        if (n) *n = got;
        return true;
    }
};
constexpr u32 PORTS = 100000, NFS = 100003, MOUNT = 100005;

struct Nfs final : Place {
    using Handle = std::vector<u8>;
    const Where w;
    Rpc rpc;
    Handle root, file;
    u32 piece = 65536;
    std::vector<u8> spare;
    explicit Nfs(const Where &where) : w(where) { rpc.whose = atoi(w.user.c_str()); }
    u32 most() const override { return piece; }

    Got broke() { return why = rpc.why, rpc.wire ? REFUSED : BROKE; }
    u32 port_of(u32 program) {
        Bytes q;
        q.bw(program), q.bw(3), q.bw(6), q.bw(0);
        Rpc r;
        if (!r.wire.dial(w.host, 111)) return why = r.wire.why, 0;
        if (!r.call(PORTS, 2, 3, q)) return why = r.why, 0;
        return Bits(r.in).bw();
    }
    Got start() override {
        const u32 mount = port_of(MOUNT), port = w.port ? w.port : port_of(NFS);
        if (!mount || !port) { if (why.empty()) why = "NFS isn't served there"; return BROKE; }
        Rpc m;
        m.whose = rpc.whose;
        if (!m.wire.dial_as_root(w.host, mount)) return why = m.wire.why, BROKE;
        const auto of = [&](const std::string &folder) {
            Bytes q;
            Rpc::text(q, folder.empty() ? "/" : folder);
            if (!m.call(MOUNT, 3, 1, q)) return false;
            Bits b(m.in);
            if (b.bw()) return false;
            const u32 n = b.bw();
            const u8 *p = b.skip(n);
            if (p) root.assign(p, p + n);
            return p != nullptr;
        };
        std::string rest;
        if (!of(w.folder)) {  // a folder inside one that's shared, or none: which are?
            std::string best, all;
            if (m.wire && m.call(MOUNT, 3, 5, {})) for (Bits b(m.in); b.bw() && !b.bad;) {
                const u32 n = b.bw();
                const u8 *p = b.skip((n + 3) & ~3u);
                if (!p) break;
                const std::string s((const char *)p, n);
                all += (all.empty() ? "" : ", ") + s;
                if (s.size() > best.size() && !w.folder.compare(0, s.size(), s) && (s == "/" || w.folder[s.size()] == '/')) best = s;
                while (b.bw() && !b.bad) b.skip((b.bw() + 3) & ~3u);
            }
            if (best.empty() || !of(best)) return why = all.empty() ? "it shares nothing with this console" : "it isn't shared with this console. What is: " + all, REFUSED;
            rest = w.folder.substr(best == "/" ? 0 : best.size());
        }
        if (!rpc.wire.dial_as_root(w.host, port)) return why = rpc.wire.why, BROKE;
        if (!rest.empty()) { bool dir; u64 size; Handle h; if (const Got g = walk(rest, h, dir, size)) return g; root = h; }
        Bytes q;
        Rpc::text(q, root.data(), root.size());
        if (!rpc.call(NFS, 3, 19, q)) return broke();
        Bits b(rpc.in);
        if (b.bw() == 0) { if (b.bw()) b.skip(84); if (const u32 n = b.bw(); n >= 4096 && !b.bad) piece = std::min(n, 1u << 20) & ~4095u; }
        return FINE;
    }
    static void about(Bits &b, bool &dir, u64 &size) { dir = b.bw() == 2, b.skip(16), size = b.bd(), b.skip(56); }
    // a name after another from the root
    Got walk(const std::string &path, Handle &h, bool &dir, u64 &size) {
        h = root, dir = true, size = 0;
        for (size_t k = 0; k < path.size();) {
            const size_t e = std::min(path.find('/', k), path.size());
            const std::string name = path.substr(k, e - k);
            k = e + 1;
            if (name.empty()) continue;
            Bytes q;
            Rpc::text(q, h.data(), h.size()), Rpc::text(q, name);
            if (!rpc.call(NFS, 3, 3, q)) return broke();
            Bits b(rpc.in);
            if (const u32 r = b.bw()) return why = r == 13 || r == 1 ? "the server doesn't let it be read" : "it isn't there", r == 13 || r == 1 ? REFUSED : NOT_THERE;
            const u32 n = b.bw();
            const u8 *p = b.skip((n + 3) & ~3u);
            if (!p) return why = "the server's answer makes no sense", REFUSED;
            h.assign(p, p + n);
            if (b.bw()) about(b, dir, size);
            else {
                Bytes a;
                Rpc::text(a, h.data(), h.size());
                if (!rpc.call(NFS, 3, 1, a)) return broke();
                Bits c(rpc.in);
                if (!c.bw()) about(c, dir, size);
            }
        }
        return FINE;
    }
    Got list(const std::string &path, std::vector<Entry> &to) override {
        Handle h;
        bool dir;
        u64 size, from = 0;
        if (const Got g = walk(path, h, dir, size)) return g;
        u8 check[8]{};
        for (bool end = false; !end;) {
            Bytes q;
            Rpc::text(q, h.data(), h.size()), q.bd(from), q.raw(check, 8), q.bw(8192), q.bw(32768);
            if (!rpc.call(NFS, 3, 17, q)) return broke();
            Bits b(rpc.in);
            if (const u32 r = b.bw()) return why = r == 13 || r == 1 ? "the server doesn't let it be read" : "its folders can't be looked at", REFUSED;
            if (b.bw()) b.skip(84);
            if (const u8 *p = b.skip(8)) memcpy(check, p, 8);
            u32 n = 0;
            for (; b.bw() && !b.bad; n++) {
                Entry e;
                b.skip(8);
                const u32 l = b.bw();
                if (const u8 *p = b.skip((l + 3) & ~3u)) e.name.assign((const char *)p, l);
                from = b.bd();
                bool known = b.bw();
                if (known) about(b, e.dir, e.size);
                Handle own;
                if (b.bw()) { const u32 k = b.bw(); if (const u8 *p = b.skip((k + 3) & ~3u)) own.assign(p, p + k); }
                if (!b.bad && e.name != "." && e.name != "..") { if (!known) e.size = ~0ull; to.push_back(e); }
            }
            end = b.bw() || !n || b.bad;
        }
        return FINE;
    }
    Got open(const std::string &path, u64 &size) override {
        bool dir;
        if (const Got g = walk(path, file, dir, size)) return g;
        return dir ? (why = "it's a folder", NOT_THERE) : FINE;
    }
    Got read(u64 at, void *to, u32 n) override {
        for (u8 *p = (u8 *)to; n;) {
            const u32 now = std::min(n, piece);
            Bytes q;
            Rpc::text(q, file.data(), file.size()), q.bd(at), q.bw(now);
            // (what's read comes after its size: the first bytes with the head, the rest straight to its place, a little further on)
            if (spare.size() < piece + 256) spare.resize(piece + 256);
            u32 got = now;
            if (!rpc.call(NFS, 3, 6, q, spare.data(), &got)) return broke();
            Bits b(rpc.in);
            if (const u32 r = b.bw()) return why = r == 13 || r == 1 ? "the server doesn't let it be read" : "the server couldn't read it", r == 70 ? BROKE : REFUSED;
            if (b.bw()) b.skip(84);
            b.skip(8);
            const u32 k = b.bw(), first = std::min<u32>(b.e - b.p, k);
            if (b.bad || !k || k > now || k - first > got) return why = "the file ended before it should", REFUSED;
            memcpy(p, b.p, first), memcpy(p + first, spare.data(), k - first);
            p += k, at += k, n -= k;
        }
        return FINE;
    }
};
}  // namespace
std::unique_ptr<Place> make_nfs(const Where &w) { return std::make_unique<Nfs>(w); }
}  // namespace places
