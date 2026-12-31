#include "wire.h"
#include "places.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

#ifdef __SWITCH__
#include "../input/link.h"
#endif

namespace places {
static constexpr int k_wait = 10;  // seconds with nothing coming

// Until there's something to do with it, by parts: a program that ends waits for nobody (g_patience)
static bool ready(int fd, short what, int ms) {
    for (; ms > 0 && g_patience.seconds > 0; ms -= 100) {
        pollfd p = {fd, what, 0};
        if (const int r = poll(&p, 1, std::min(ms, 100)); r > 0) return true;
        else if (r < 0 && errno != EINTR) return false;
    }
    return false;
}
static ssize_t came(int fd, void *p, size_t most) {
    for (;;) {
        const ssize_t k = recv(fd, p, most, MSG_DONTWAIT);
        if (k >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || !ready(fd, POLLIN, k_wait * 1000)) return k;
    }
}
bool Wire::lost(const char *what) { return why = what, shut(), false; }
void Wire::cut() {  // (closed as usual, whoever was sending into a full buffer only finds out when it asks again if there's room: seconds)
    const linger l{1, 0};
    if (fd >= 0) setsockopt(fd, SOL_SOCKET, SO_LINGER, &l, sizeof l);
    shut();
}
void Wire::shut() { if (fd >= 0) ::close(fd); fd = -1, kept.clear(); }
bool Wire::dial(const std::string &host, u16 port, int patience) { return dial(host, port, patience, false); }
bool Wire::dial_as_root(const std::string &host, u16 port) { return dial(host, port, 4000, true); }
bool Wire::dial(const std::string &host, u16 port, int patience, bool root) {
    shut();
#ifdef __SWITCH__
    if (!switch_sockets()) return why = "the console's network can't be used now", false;
#endif
    sockaddr_in to{};
    to.sin_family = AF_INET, to.sin_port = htons(port);
    if (!inet_aton(host.c_str(), &to.sin_addr)) {
        addrinfo hints{}, *found = nullptr;
        hints.ai_family = AF_INET, hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host.c_str(), nullptr, &hints, &found) || !found) return why = "nobody on the network is called " + host + ": try its address, in numbers", false;
        to.sin_addr = ((const sockaddr_in *)found->ai_addr)->sin_addr;
        freeaddrinfo(found);
    }
    // (a console's first try may fail where the second one works)
    for (int k = 0; k < 2 && g_patience.seconds > 0; k++) {
        if (k) usleep(200000);
        if ((fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) continue;
        const int on = 1, room = 1 << 20;
        setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &room, sizeof room);
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        if (root) for (u16 own = 1023; own > 900; own--) {
            sockaddr_in a{};
            a.sin_family = AF_INET, a.sin_port = htons(own);
            if (!bind(fd, (const sockaddr *)&a, sizeof a) || errno != EADDRINUSE) break;
        }
        const int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        bool there = !connect(fd, (const sockaddr *)&to, sizeof to);
        if (!there && errno == EINPROGRESS) {
            int error = 0;
            socklen_t n = sizeof error;
            there = ready(fd, POLLOUT, patience) && !getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &n) && !error;
        }
        if (!there) { ::close(fd), fd = -1; continue; }
        fcntl(fd, F_SETFL, flags);
        timeval t{k_wait, 0};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
        return true;
    }
    return why = host + " doesn't answer", false;
}
bool Wire::put(const void *p, size_t n) {
    for (const u8 *at = (const u8 *)p; n;) {
        const ssize_t k = fd < 0 ? -1 : send(fd, at, n, MSG_NOSIGNAL);
        if (k <= 0) return lost("the connection was lost");
        at += k, n -= k;
    }
    return true;
}
int Wire::some(void *p, size_t most) {
    if (!kept.empty()) {
        const size_t k = std::min(most, kept.size());
        return memcpy(p, kept.data(), k), kept.erase(0, k), (int)k;
    }
    const ssize_t k = fd < 0 ? -1 : came(fd, p, most);
    if (k < 0) lost("the connection was lost");
    return (int)k;
}
bool Wire::take(void *p, size_t n) {
    for (u8 *at = (u8 *)p; n;) {
        const int k = some(at, n);
        if (k <= 0) return lost("the connection was lost");
        at += k, n -= k;
    }
    return true;
}
bool Wire::line(std::string &to) {
    for (to.clear();;) {
        if (const size_t e = kept.find('\n'); e != std::string::npos) {
            to = kept.substr(0, e), kept.erase(0, e + 1);
            if (!to.empty() && to.back() == '\r') to.pop_back();
            return true;
        }
        char b[2048];
        const ssize_t k = fd < 0 || kept.size() > 65536 ? -1 : came(fd, b, sizeof b);
        if (k <= 0) return lost("the connection was lost");
        kept.append(b, k);
    }
}

std::u16string wide(const std::string &s) {
    std::u16string to;
    for (size_t k = 0; k < s.size();) {
        const u8 c = s[k];
        const u32 n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        u32 v = n == 1 ? c : c & (0xFF >> (n + 1));
        for (u32 j = 1; j < n; j++) v = v << 6 | (k + j < s.size() ? s[k + j] & 63 : 0);
        k += n;
        if (v < 0x10000) to += (char16_t)v;
        else v -= 0x10000, to += (char16_t)(0xD800 | v >> 10), to += (char16_t)(0xDC00 | (v & 1023));
    }
    return to;
}
std::string narrow(const u8 *p, size_t bytes) {
    std::string to;
    for (size_t k = 0; k + 1 < bytes; k += 2) {
        u32 v = p[k] | p[k + 1] << 8;
        if (v >= 0xD800 && v < 0xDC00 && k + 3 < bytes) v = 0x10000 + ((v & 1023) << 10 | ((p[k + 2] | p[k + 3] << 8) & 1023)), k += 2;
        if (v < 0x80) to += (char)v;
        else if (v < 0x800) to += (char)(0xC0 | v >> 6), to += (char)(0x80 | (v & 63));
        else if (v < 0x10000) to += (char)(0xE0 | v >> 12), to += (char)(0x80 | (v >> 6 & 63)), to += (char)(0x80 | (v & 63));
        else to += (char)(0xF0 | v >> 18), to += (char)(0x80 | (v >> 12 & 63)), to += (char)(0x80 | (v >> 6 & 63)), to += (char)(0x80 | (v & 63));
    }
    return to;
}
std::string unescape(const std::string &s) {
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; };
    std::string to;
    for (size_t k = 0; k < s.size(); k++) {
        if (s[k] == '%' && k + 2 < s.size() && digit(s[k + 1]) >= 0 && digit(s[k + 2]) >= 0) to += (char)(digit(s[k + 1]) << 4 | digit(s[k + 2])), k += 2;
        else to += s[k];
    }
    return to;
}
std::string escape(const std::string &s, bool path) {
    std::string to;
    for (const char c : s) {
        if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || strchr("-_.~", c) || (path && c == '/')) { to += c; continue; }
        char h[4];
        snprintf(h, sizeof h, "%%%02X", (u8)c), to += h;
    }
    return to;
}
}  // namespace places
