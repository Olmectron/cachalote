#include "page.h"

#ifndef DESKTOP
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <random>

#include "../hw/platform.h"
#include "../input/link.h"
#ifdef __SWITCH__
extern "C" void randomGet(void *to, size_t size);
#endif

Page::Page(const std::string &here, std::string html, std::string file) {
#ifdef __SWITCH__
    if (!switch_sockets(&sockets)) return;
#endif
    const int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return;
    const int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    sockaddr_in a = {};
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_ANY);
    u16 port = 8080;
    for (bool is = false; !is; port++) {
        a.sin_port = htons(port), is = !bind(s, (const sockaddr *)&a, sizeof a) && !listen(s, 4);
        if (is) break;
        if (port > 8090) { ::close(s); return; }
    }
    listens = s;
    std::string word;
#ifdef __SWITCH__  // (the library's own gives the same each time)
    u32 r[6];
    randomGet(r, sizeof r);
#else
    std::random_device one;
    u32 r[6] = {one(), one(), one(), one(), one(), one()};
#endif
    for (const u32 x : r) word += "abcdefghijkmnpqrstuvwxyz"[x % 24];
    address = here + ":" + std::to_string(port) + "/" + word + "/";
    LOG("[page] open, at port %u\n", port);
    thread = std::thread([this, word, html = std::move(html), file = std::move(file)] {
        plat_worker_starts();
        while (!ends) {
            pollfd p = {listens, POLLIN, 0};
            if (poll(&p, 1, 100) <= 0) continue;
            const int c = accept(listens, nullptr, nullptr);
            if (c >= 0) answer(c, word, html, file), ::close(c);
        }
    });
}
void Page::answer(int s, const std::string &word, const std::string &html, const std::string &file) {
    std::string q;
    char b[1024];
    for (u32 waited = 0; q.find("\r\n\r\n") == q.npos && q.size() < 16 << 10 && !ends;) {
        pollfd p = {s, POLLIN, 0};
        if (poll(&p, 1, 100) <= 0) { if (++waited > 30) return; continue; }
        const ssize_t n = recv(s, b, sizeof b, 0);
        if (n <= 0) return;
        q.append(b, n);
    }
    const bool head = !q.rfind("HEAD ", 0);
    if (!head && q.rfind("GET ", 0)) return;
    const size_t from = q.find(' ') + 1;
    const std::string asked = q.substr(from, q.find_first_of(" ?\r", from) - from), ours = "/" + word;
    const bool page = asked == ours + "/" || asked == ours, log = asked == ours + "/cachalote-log.txt";
    const std::string none = "There's nothing here.", &body = page ? html : log ? file : none;
    std::string h = "HTTP/1.1 " + std::string(page || log ? "200 OK" : "404 Not Found") + "\r\nContent-Type: " + (page ? "text/html" : "text/plain") + "; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) +
                    "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n" + (log ? "Content-Disposition: attachment; filename=\"cachalote-log.txt\"\r\n" : "") + "\r\n";
    if (!head) h += body;
    for (size_t at = 0, waited = 0; at < h.size() && !ends;) {
        pollfd p = {s, POLLOUT, 0};
        if (poll(&p, 1, 100) <= 0) { if (++waited > 50) return; continue; }
        const ssize_t n = send(s, h.data() + at, std::min<size_t>(h.size() - at, 32 << 10), 0);
        if (n <= 0) return;
        at += n, waited = 0;
    }
    if (page) seen++; else if (log) kept++;
    shutdown(s, SHUT_WR);
    for (u32 k = 0; k < 10; k++) { pollfd p = {s, POLLIN, 0}; if (poll(&p, 1, 100) > 0 && recv(s, b, sizeof b, 0) <= 0) break; }
}
Page::~Page() {
    ends = true;
    if (thread.joinable()) thread.join();
    if (listens >= 0) ::close(listens);
#ifdef __SWITCH__
    if (sockets) switch_sockets_close(sockets);
#endif
}
#else
Page::Page(const std::string &, std::string, std::string) {}
Page::~Page() {}
#endif
