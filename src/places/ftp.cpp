// FTP. A file comes from where it's asked to begin until somebody closes it: what's read on from there costs nothing more, going elsewhere is a new transfer.
#include <algorithm>
#include <cstdlib>
#include <strings.h>

#include "places.h"
#include "wire.h"

namespace places {
namespace {
struct Ftp final : Place {
    const Where w;
    Wire wire, data;
    std::string now, said;
    u64 at_now = ~0ull, whole = 0;
    bool simple = false;  // it doesn't know MLSD
    explicit Ftp(const Where &where) : w(where) {}

    int answer() {  // "123 text", or "123-" and lines until "123 "; 0: it was lost
        if (!wire.line(said)) return 0;
        const std::string code = said.substr(0, 3);
        if (said.size() > 3 && said[3] == '-') for (std::string l; !(l.size() > 3 && !l.compare(0, 3, code) && l[3] == ' ');) if (!wire.line(l)) return 0;
        return atoi(code.c_str());
    }
    int ask(const std::string &q) { return wire.put((q + "\r\n").data(), q.size() + 2) ? answer() : 0; }
    Got lost() { return why = wire.why, wire.shut(), data.shut(), at_now = ~0ull, BROKE; }
    Got start() override {
        if (!wire.dial(w.host, w.port ? w.port : 21)) return why = wire.why, BROKE;
        int r = answer();
        if (r != 220) return r ? (why = "it doesn't let anybody in now", REFUSED) : lost();
        r = ask("USER " + (w.user.empty() ? "anonymous" : w.user));
        if (r == 331) r = ask("PASS " + (w.user.empty() ? "cachalote@" : w.password));
        if (r != 230 && r != 202) return r ? (why = w.user.empty() ? "it asks for a name and a password" : "that name and that password aren't let in", REFUSED) : lost();
        return ask("TYPE I") ? FINE : lost();
    }
    std::string full(const std::string &path) const { return path == "/" ? w.folder.empty() ? "/" : w.folder : w.folder + path; }
    Got other() {  // a connection for what's asked for next
        int r = ask("EPSV");
        if (!r) return lost();
        u32 port = 0;
        if (r == 229) { if (const size_t a = said.find("|||"); a != std::string::npos) port = atoi(said.c_str() + a + 3); }
        if (!port) {
            if (!(r = ask("PASV"))) return lost();
            const size_t a = said.find('(');
            u32 n[6]{};
            if (r != 227 || a == std::string::npos || sscanf(said.c_str() + a + 1, "%u,%u,%u,%u,%u,%u", &n[0], &n[1], &n[2], &n[3], &n[4], &n[5]) != 6) return why = "it gives no way to send files", REFUSED;
            port = n[4] << 8 | n[5];
        }
        return data.dial(w.host, port) ? FINE : (why = data.why, BROKE);  // (at the address that's known, whatever it says its own is)
    }
    Got end_of_file() {  // the transfer that was going on, if one was
        const bool all = at_now == whole;
        at_now = ~0ull;
        if (!data) return FINE;
        if (all) data.shut();
        else data.cut();
        return answer() ? FINE : lost();
    }
    Got list(const std::string &path, std::vector<Entry> &to) override {
        if (const Got g = end_of_file()) return g;
        for (int k = simple; k < 2; k++) {
            if (const Got g = other()) return g;
            const int r = k ? ask("CWD " + full(path)) == 250 ? ask("LIST") : 550 : ask("MLSD " + full(path));
            if (!r) return lost();
            if (r == 550 || r == 501) { data.shut(); if (k || r == 550) return why = "it isn't there", NOT_THERE; }
            if (r != 150 && r != 125) { data.shut(), simple = true; continue; }
            std::string l;
            while (data.line(l)) {
                if (!k) {  // type=file;size=123;... name
                    const size_t s = l.find(' ');
                    if (s == std::string::npos) continue;
                    Entry e{l.substr(s + 1)};
                    std::string facts = l.substr(0, s);
                    for (char &c : facts) c |= c >= 'A' && c <= 'Z' ? 32 : 0;
                    if (facts.find("type=cdir") != std::string::npos || facts.find("type=pdir") != std::string::npos) continue;
                    e.dir = facts.find("type=dir") != std::string::npos;
                    if (const size_t z = facts.find("size="); z != std::string::npos && !e.dir) e.size = strtoull(facts.c_str() + z + 5, nullptr, 10);
                    to.push_back(e);
                } else if (!l.empty() && strchr("d-l", l[0])) {  // drwxr-xr-x 2 who whose 4096 Jan 1 12:00 name
                    size_t at = 0, size = 0;
                    for (int f = 0; f < 8 && at != std::string::npos; f++) {
                        at = l.find_first_not_of(' ', at);
                        if (f == 4) size = at;
                        if (at != std::string::npos) at = l.find(' ', at);
                    }
                    if (at == std::string::npos || at + 1 >= l.size()) continue;
                    std::string name = l.substr(at + 1);
                    if (l[0] == 'l') name = name.substr(0, name.find(" -> "));
                    if (name != "." && name != "..") to.push_back({name, l[0] == 'd', l[0] == 'd' ? 0 : l[0] == 'l' ? ~0ull : strtoull(l.c_str() + size, nullptr, 10)});
                } else if (!l.empty() && l[0] >= '0' && l[0] <= '9' && l.size() > 39) {  // 01-31-26  12:00PM  <DIR> or a size  name
                    const bool dir = l.find("<DIR>") == 24;
                    to.push_back({l.substr(39), dir, dir ? 0 : strtoull(l.c_str() + 17, nullptr, 10)});
                }
            }
            data.shut();
            return answer() ? FINE : lost();
        }
        return why = "its folders can't be looked at", REFUSED;
    }
    Got open(const std::string &path, u64 &size) override {
        if (const Got g = end_of_file()) return g;
        now = full(path);
        const int r = ask("SIZE " + now);
        if (!r) return lost();
        if (r != 213) return why = "it isn't there", NOT_THERE;
        return size = whole = strtoull(said.c_str() + 4, nullptr, 10), FINE;
    }
    Got read(u64 at, void *to, u32 n) override {
        u8 *p = (u8 *)to;
        // (a little further on: what's between is let go by, which is sooner than another transfer)
        if (data && at > at_now && at - at_now <= 256 << 10) for (u8 b[4096]; at_now < at;) {
            const int k = data.some(b, std::min<u64>(sizeof b, at - at_now));
            if (k <= 0) break;
            at_now += k;
        }
        if (!data || at_now != at) {
            if (const Got g = end_of_file()) return g;
            if (const Got g = other()) return g;
            int r = ask("REST " + std::to_string(at));
            if (r == 350) r = ask("RETR " + now);
            else if (r) return data.shut(), why = "this server only gives files from their beginning", REFUSED;
            if (!r) return lost();
            if (r != 150 && r != 125) return data.shut(), why = "it couldn't be read: " + said, REFUSED;
            at_now = at;
        }
        if (!data.take(p, n)) return lost();
        if ((at_now += n) == whole) return end_of_file();
        return FINE;
    }
};
}  // namespace
std::unique_ptr<Place> make_ftp(const Where &w) { return std::make_unique<Ftp>(w); }
}  // namespace places
