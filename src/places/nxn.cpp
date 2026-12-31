// NXN1, the protocol nx2-flow and nxflow read games from a computer with; its companion serves it (Serve games). A request "NXN1", what for, an offset, a
// size; an answer "NXN1", how it went, a size, and that many bytes. Everything's little endian.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdlib>

#include "places.h"
#include "wire.h"

#ifdef __SWITCH__
#include "../input/link.h"
#endif

namespace places {
namespace {
constexpr u16 PORT = 28380;
struct Nxn final : Place {
    enum { OPEN = 1, READ = 2, LIST = 3 };
    const Where w;
    Wire wire;
    explicit Nxn(const Where &where) : w(where) {}

    Got start() override {
        std::string host = w.host;
        u16 port = w.port ? w.port : PORT;
        if (host == "auto") {  // (where it was the last time, if it's still there: asking everybody takes a moment)
            static std::mutex m;
            static std::string last;
            static u16 its;
            std::lock_guard l(m);
            if (!last.empty() && wire.dial(last, its, 1000)) return FINE;
            if (!find_nxn(host, port)) return why = "no computer answered: is the companion serving games, on this same network?", BROKE;
            last = host, its = port;
        }
        return wire.dial(host, port) ? FINE : (why = wire.why + ": is the companion serving games there?", BROKE);
    }
    Got ask(u32 what, u64 at, u32 n, const std::string &path, u64 &size) {
        Bytes q;
        q.raw("NXN1", 4), q.w(what), q.d(at), q.w(n), q.w(0), q.raw(path.data(), path.size());
        u8 a[16];
        if (!wire.put(q) || !wire.take(a, 16)) return why = wire.why, BROKE;
        if (memcmp(a, "NXN1", 4)) return wire.shut(), why = "something else answers there", REFUSED;
        Bits b(a + 4, 12);
        const u32 how = b.w();
        size = b.d();
        return !how ? FINE : how == 2 ? (why = "it isn't in the folder that's served", NOT_THERE) : (why = "the computer couldn't read it", REFUSED);
    }
    std::string full(const std::string &path) const { return path == "/" && !w.folder.empty() ? w.folder : w.folder + path; }
    Got list(const std::string &path, std::vector<Entry> &to) override {
        const std::string p = full(path);
        u64 n = 0;
        if (const Got g = ask(LIST, 0, p.size(), p, n)) return g;
        std::string t(std::min<u64>(n, 16 << 20), 0);
        if (!wire.take(t.data(), t.size())) return why = wire.why, BROKE;
        for (size_t k = 0; k < t.size();) {  // "D name" or "F size name"
            const size_t e = std::min(t.find('\n', k), t.size());
            std::string l = t.substr(k, e - k);
            k = e + 1;
            if (!l.empty() && l.back() == '\r') l.pop_back();
            if (l.size() > 2 && l[0] == 'D') to.push_back({l.substr(2), true, 0});
            else if (l.size() > 2 && l[0] == 'F') if (const size_t s = l.find(' ', 2); s != std::string::npos) to.push_back({l.substr(s + 1), false, strtoull(l.c_str() + 2, nullptr, 10)});
        }
        return FINE;
    }
    Got open(const std::string &path, u64 &size) override { const std::string p = full(path); return ask(OPEN, 0, p.size(), p, size); }
    Got read(u64 at, void *to, u32 n) override {
        for (u8 *p = (u8 *)to; n;) {
            const u32 now = std::min(n, most());
            u64 size = 0;
            if (const Got g = ask(READ, at, now, "", size)) return g;
            if (size != now) return wire.shut(), why = "the file ended before it should", BROKE;
            if (!wire.take(p, now)) return why = wire.why, BROKE;
            p += now, at += now, n -= now;
        }
        return FINE;
    }
};
}  // namespace
std::unique_ptr<Place> make_nxn(const Where &w) { return std::make_unique<Nxn>(w); }

bool find_nxn(std::string &host, u16 &port) {
    u32 own = 0;
#ifdef __SWITCH__
    if (!switch_sockets()) return false;
    own = gethostid();
#endif
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    const int on = 1;
    const timeval wait{0, 600000};
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on), setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    bool found = false;
    for (int round = 0; round < 3 && !found; round++) {
        for (const u32 to : {0xFFFFFFFFu, ntohl(own) | 0xFF}) {  // everybody, and everybody on this console's own part of the network
            sockaddr_in a{};
            a.sin_family = AF_INET, a.sin_port = htons(PORT), a.sin_addr.s_addr = htonl(to);
            sendto(fd, "NXN1?", 5, 0, (const sockaddr *)&a, sizeof a);
        }
        u8 b[64];
        sockaddr_in from{};
        socklen_t size = sizeof from;
        const ssize_t n = recvfrom(fd, b, sizeof b, 0, (sockaddr *)&from, &size);
        if (n < 7 || memcmp(b, "NXN1!", 5)) continue;
        const u32 who = ntohl(from.sin_addr.s_addr);  // (one on this network, or it isn't the player's)
        if (who >> 24 != 10 && who >> 20 != 0xAC1 && who >> 16 != 0xC0A8 && who >> 24 != 127) continue;
        port = b[5] | b[6] << 8, host = inet_ntoa(from.sin_addr), found = true;
    }
    return ::close(fd), found;
}
}  // namespace places
