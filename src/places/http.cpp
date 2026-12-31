// A web server's files: its folders by WebDAV (what NAS and "remote folder" programs speak) or, with one that doesn't know it, by the page of links it makes of a
// folder; its files in pieces, by Range. With a name and a password, "Basic".
#include <algorithm>
#include <cstdlib>
#include <strings.h>

#include "places.h"
#include "wire.h"

namespace places {
namespace {
std::string base64(const std::string &s) {
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string to;
    for (size_t j = 0; j < s.size(); j += 3) {
        const u32 v = (u8)s[j] << 16 | (j + 1 < s.size() ? (u8)s[j + 1] << 8 : 0) | (j + 2 < s.size() ? (u8)s[j + 2] : 0);
        to += k[v >> 18], to += k[v >> 12 & 63], to += j + 1 < s.size() ? k[v >> 6 & 63] : '=', to += j + 2 < s.size() ? k[v & 63] : '=';
    }
    return to;
}
std::string plain(std::string s) {  // &amp; and the like
    static const std::pair<const char *, const char *> k[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&apos;", "'"}, {"&#x27;", "'"}, {"&amp;", "&"}};
    for (const auto &[from, to] : k) for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at++) s.replace(at, strlen(from), to);
    return s;
}

struct Http final : Place {
    const Where w;
    Wire wire;
    std::string now;   // the file that's open, as it's asked for
    u64 whole = 0;
    // the answer that's coming
    int status = 0;
    u64 left = 0, total = 0;  // of its body; of the file, if it says so
    bool chunked = false, to_end = false, closes = false;
    explicit Http(const Where &where) : w(where) {}

    Got start() override { return wire.dial(w.host, w.port ? w.port : 80) ? FINE : (why = wire.why, BROKE); }
    std::string full(const std::string &path) const { return escape(w.folder + path, true); }
    // more: headers, each with its end. What's said before a body of `with`
    Got ask(const char *how, const std::string &path, const std::string &more, const std::string &with = "") {
        std::string q = std::string(how) + " " + (path.empty() ? "/" : path) + " HTTP/1.1\r\nHost: " + w.host + (w.port && w.port != 80 ? ":" + std::to_string(w.port) : "") + "\r\nUser-Agent: Cachalote\r\nAccept: */*\r\n" + more;
        if (!w.user.empty()) q += "Authorization: Basic " + base64(w.user + ":" + w.password) + "\r\n";
        if (!with.empty()) q += "Content-Length: " + std::to_string(with.size()) + "\r\n";
        q += "\r\n" + with;
        // (one that was kept open may have been closed there meanwhile: once more, then)
        for (int k = 0; k < 2; k++) {
            if (!wire && start()) return BROKE;
            std::string l;
            if (!wire.put(q.data(), q.size()) || !wire.line(l)) continue;
            if (strncasecmp(l.c_str(), "HTTP/1.", 7) || l.size() < 12) return wire.shut(), why = "something else answers there", REFUSED;
            status = atoi(l.c_str() + 9), left = total = 0, chunked = false, closes = l[7] == '0', to_end = true;
            while (wire.line(l) && !l.empty()) {
                const size_t c = l.find(':');
                if (c == std::string::npos) continue;
                const char *v = l.c_str() + c + 1;
                while (*v == ' ') v++;
                const std::string name = l.substr(0, c);
                if (!strcasecmp(name.c_str(), "Content-Length")) left = strtoull(v, nullptr, 10), to_end = false;
                else if (!strcasecmp(name.c_str(), "Transfer-Encoding")) chunked = !strcasecmp(v, "chunked"), to_end = false;
                else if (!strcasecmp(name.c_str(), "Connection")) closes = !strcasecmp(v, "close") || (closes && strcasecmp(v, "keep-alive"));
                else if (!strcasecmp(name.c_str(), "Content-Range")) { if (const char *s = strrchr(v, '/')) total = strtoull(s + 1, nullptr, 10); }
            }
            if (!wire) continue;
            if (status == 204 || status == 304 || !strcmp(how, "HEAD")) { total = std::max(total, left), left = 0, chunked = to_end = false; }
            if (status == 401 || status == 403) return pour(nullptr, 1 << 20), why = w.user.empty() ? "it asks for a name and a password" : "that name and that password aren't let in", REFUSED;
            if (status == 404 || status == 410) return pour(nullptr, 1 << 20), why = "it isn't there", NOT_THERE;
            return FINE;
        }
        return why = wire.why, BROKE;
    }
    // the body, to somewhere or to nowhere; false: it was lost, or it's longer than that
    bool pour(std::string *to, u64 most) {
        u64 all = 0;
        char b[4096];
        const auto part = [&](u64 n) {
            if ((all += n) > most) return wire.shut(), false;
            for (; n;) {
                const int k = wire.some(b, std::min<u64>(n, sizeof b));
                if (k <= 0) return wire.shut(), false;
                if (to) to->append(b, k);
                n -= k;
            }
            return true;
        };
        if (chunked) for (std::string l;;) {
            if (!wire.line(l)) return false;
            const u64 n = strtoull(l.c_str(), nullptr, 16);
            if (n && !part(n)) return false;
            if (!wire.line(l)) return false;
            if (!n) break;
        } else if (to_end) {
            for (int k; (k = wire.some(b, sizeof b)) > 0;) if ((all += k) > most) break; else if (to) to->append(b, k);
            wire.shut();
        } else if (left && !part(left)) return false;
        left = 0;
        if (closes) wire.shut();
        return true;
    }

    // <D:response><D:href>..</D:href> .. <D:collection/> .. <D:getcontentlength>..: whatever each server calls "D"
    static std::string inside(const std::string &x, const char *tag, size_t from, size_t to) {
        for (size_t at = from; (at = x.find(tag, at)) != std::string::npos && at < to; at++) {
            if (at < 1 || (x[at - 1] != '<' && x[at - 1] != ':') || (x[at + strlen(tag)] != '>' && x[at + strlen(tag)] != ' ')) continue;
            const size_t b = x.find('>', at), e = x.find('<', b);
            return b < to && e <= to ? x.substr(b + 1, e - b - 1) : "";
        }
        return "";
    }
    static std::string last(std::string href) {  // a link's own name, with a / if it had it
        href = href.substr(0, href.find_first_of("?#"));
        const bool dir = !href.empty() && href.back() == '/';
        while (!href.empty() && href.back() == '/') href.pop_back();
        return unescape(href.substr(href.rfind('/') + 1)) + (dir ? "/" : "");
    }
    static std::string path_of(std::string href) {  // http://host/a/b/ is /a/b
        if (const size_t s = href.find("://"); s != std::string::npos) href = href.find('/', s + 3) == std::string::npos ? "/" : href.substr(href.find('/', s + 3));
        while (href.size() > 1 && href.back() == '/') href.pop_back();
        return unescape(href);
    }
    Got list(const std::string &path, std::vector<Entry> &to) override {
        std::string at = full(path), x;
        if (at.empty() || at.back() != '/') at += '/';
        Got g = ask("PROPFIND", at, "Depth: 1\r\nContent-Type: application/xml\r\n", "<?xml version=\"1.0\"?><propfind xmlns=\"DAV:\"><prop><resourcetype/><getcontentlength/></prop></propfind>");
        if (g == BROKE || (g == REFUSED && status == 401)) return g;
        const bool dav = g == FINE && status == 207;
        if (g == FINE && !pour(&x, 32 << 20)) return why = "its answer didn't come whole", BROKE;
        if (dav) {
            const std::string own = path_of(at);
            for (size_t k = 0; (k = x.find("response", k)) != std::string::npos;) {
                if (k < 1 || (x[k - 1] != '<' && x[k - 1] != ':') || (x[k - 1] == ':' && x.rfind('<', k) + 1 < x.size() && x[x.rfind('<', k) + 1] == '/')) { k += 8; continue; }
                size_t e = k + 8;
                while ((e = x.find("response>", e)) != std::string::npos && x[x.rfind('<', e) + 1] != '/') e += 8;
                e = std::min(e, x.size());
                const std::string href = plain(inside(x, "href", k, e));
                std::string name = last(href);
                const size_t c = x.find("collection", k);
                const bool dir = c < e && x[x.rfind('<', c) + 1] != '/';
                if (!name.empty() && name.back() == '/') name.pop_back();
                if (!name.empty() && path_of(href) != own) to.push_back({name, dir, dir ? 0 : strtoull(inside(x, "getcontentlength", k, e).c_str(), nullptr, 10)});
                k = e;
            }
            return FINE;
        }
        // its page: the links to what's right inside
        if ((g = ask("GET", at, ""))) return g;
        x.clear();
        if (!pour(&x, 32 << 20)) return why = "its answer didn't come whole", BROKE;
        if (status != 200) return why = "the server doesn't show its folders (" + std::to_string(status) + ")", REFUSED;
        const std::string own = path_of(at);
        for (size_t k = 0; k + 6 < x.size(); k++) {
            if ((x[k] | 32) != 'h' || strncasecmp(&x[k], "href=", 5)) continue;
            const char q = x[k + 5];
            if (q != '"' && q != '\'') continue;
            const size_t e = x.find(q, k + 6);
            if (e == std::string::npos) break;
            const std::string href = plain(x.substr(k + 6, e - k - 6));
            k = e;
            if (href.empty() || strchr("?#", href[0]) || href.rfind("..", 0) == 0) continue;
            std::string name = last(href.rfind("./", 0) == 0 ? href.substr(2) : href);
            const std::string p = href[0] == '/' || href.find("://") != std::string::npos ? path_of(href) : (own == "/" ? "" : own) + "/" + (name.size() && name.back() == '/' ? name.substr(0, name.size() - 1) : name);
            if (name.empty() || name == "/" || p.size() <= own.size() || p.substr(0, p.rfind('/')) != (own == "/" ? "" : own)) continue;
            const bool dir = name.back() == '/';
            if (dir) name.pop_back();
            if (std::none_of(to.begin(), to.end(), [&](const Entry &o) { return o.name == name; })) to.push_back({name, dir, dir ? 0 : ~0ull});  // (as large as open() finds it)
        }
        return FINE;
    }
    Got open(const std::string &path, u64 &size) override {
        now = full(path);
        // (some don't know HEAD, and those that don't know Range must be told from those that do: a piece is asked for)
        if (const Got g = ask("GET", now, "Range: bytes=0-0\r\n")) return g;
        if (status == 200) return wire.shut(), why = "this server can't give a file in pieces, which games are read in", REFUSED;
        if (status != 206 || !total) return wire.shut(), why = "the server says " + std::to_string(status), status == 416 ? NOT_THERE : REFUSED;
        if (!pour(nullptr, 16)) return why = wire.why, BROKE;
        return size = whole = total, FINE;
    }
    Got read(u64 at, void *to, u32 n) override {
        if (!n) return FINE;
        if (const Got g = ask("GET", now, "Range: bytes=" + std::to_string(at) + "-" + std::to_string(at + n - 1) + "\r\n")) return g;
        if (status != 206 || (!chunked && left != n)) return wire.shut(), why = "the server says " + std::to_string(status), BROKE;
        if (chunked) {
            std::string x;
            if (!pour(&x, n) || x.size() != n) return why = "a piece didn't come whole", BROKE;
            return memcpy(to, x.data(), n), FINE;
        }
        if (!wire.take(to, n)) return why = wire.why, BROKE;
        left = 0;
        if (closes) wire.shut();
        return FINE;
    }
};
}  // namespace
std::unique_ptr<Place> make_http(const Where &w) { return std::make_unique<Http>(w); }
}  // namespace places
