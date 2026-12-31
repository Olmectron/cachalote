#include "places.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <strings.h>
#include <thread>

#include "wire.h"

namespace places {
const char *const k_kinds[KINDS] = {"nx2-flow's companion", "Shared folder (SMB)", "NFS", "Web server (HTTP, WebDAV)", "FTP"};
const char *const k_about[KINDS] = {"A computer with nx2-flow's companion, in Serve games. The quickest of them, and it finds the computer by itself.",
                                    "What Windows, Linux and nearly every NAS call a shared folder.",
                                    "How Linux and many NAS share folders with each other. It asks for no password: the server says which addresses it lets in.",
                                    "A folder served as web pages, or as a \"remote folder\" by WebDAV. With no secure connections (https).",
                                    "Many programs and phones have it. It's slow when a game jumps from one place of its disc to another."};
const char *const k_schemes[KINDS] = {"nxn", "smb", "nfs", "http", "ftp"};
Patience g_patience;
void (*g_near_starts)() = nullptr;

std::string Where::text(bool secret) const {
    std::string s = std::string(k_schemes[kind]) + "://";
    if (!user.empty()) s += escape(user, false) + (secret && !password.empty() ? ":" + escape(password, false) : "") + "@";
    s += host;
    if (port) s += ":" + std::to_string(port);
    return s + escape(folder, true);
}
bool parse(const std::string &url, Where &to) {
    const size_t s = url.find("://");
    if (s == std::string::npos) return false;
    u32 k = 0;
    std::string scheme = url.substr(0, s);
    if (scheme == "dav" || scheme == "webdav") scheme = "http";
    while (k < KINDS && strcasecmp(k_schemes[k], scheme.c_str())) k++;
    if (k == KINDS) return false;
    to.kind = (Kind)k, to.user = to.password = to.folder = "", to.port = 0;
    std::string rest = url.substr(s + 3);
    const size_t f = rest.find('/');
    if (f != std::string::npos) to.folder = unescape(rest.substr(f)), rest.resize(f);
    while (!to.folder.empty() && to.folder.back() == '/') to.folder.pop_back();
    if (const size_t a = rest.rfind('@'); a != std::string::npos) {
        const std::string who = rest.substr(0, a);
        const size_t c = who.find(':');
        to.user = unescape(who.substr(0, c)), to.password = c == std::string::npos ? "" : unescape(who.substr(c + 1));
        rest = rest.substr(a + 1);
    }
    if (const size_t c = rest.find(':'); c != std::string::npos) to.port = atoi(rest.c_str() + c + 1), rest.resize(c);
    to.host = rest;
    return !to.host.empty();
}
std::vector<Where> load(const std::string &file) {
    std::vector<Where> v;
    if (FILE *f = fopen(file.c_str(), "r")) {
        char line[1024];
        while (fgets(line, sizeof line, f)) {
            std::string s = line;
            while (!s.empty() && (u8)s.back() <= ' ') s.pop_back();
            const size_t e = s.find('=');
            if (s.empty() || s[0] == '#' || e == std::string::npos) continue;
            std::string name = s.substr(0, e), url = s.substr(e + 1);
            while (!name.empty() && name.back() == ' ') name.pop_back();
            while (!url.empty() && url[0] == ' ') url.erase(0, 1);
            Where w;
            if (parse(url, w)) w.name = good_name(name, v), v.push_back(w);
        }
        fclose(f);
    }
    return v;
}
bool save(const std::string &file, const std::vector<Where> &v) {
    FILE *f = fopen(file.c_str(), "w");
    if (!f) return false;
    fprintf(f, "# Where games are, besides the card: NAME = nxn://, smb://, nfs://, http:// or ftp://, then name:password@ if it asks for them, the computer, and /the/folder\n");
    for (const Where &w : v) if (!w.passing) fprintf(f, "%s = %s\n", w.name.c_str(), w.text().c_str());
    return !fclose(f);
}
std::string good_name(const std::string &name, const std::vector<Where> &others) {
    std::string s;
    for (const char c : name) if ((u8)c >= ' ' && !strchr("/\\:=#*?\"<>|", c)) s += c;
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    while (!s.empty() && (s[0] == ' ' || s[0] == '.')) s.erase(0, 1);
    if (s.empty()) s = "Network";
    const std::string first = s;
    for (int k = 2; std::any_of(others.begin(), others.end(), [&](const Where &w) { return !strcasecmp(w.name.c_str(), s.c_str()); }); k++) s = first + " " + std::to_string(k);
    return s;
}
std::unique_ptr<Place> make(const Where &w) {
    switch (w.kind) {
        case SMB: return make_smb(w);
        case NFS: return make_nfs(w);
        case HTTP: return make_http(w);
        case FTP: return make_ftp(w);
        default: return make_nxn(w);
    }
}

namespace {
using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }
// Connections whose file was closed wait for another one: opening each of a folder's hundreds would take a server's whole greeting. Not for long: servers hang up
struct Idle { std::string whose; std::unique_ptr<Place> place; Clock::time_point since; };
std::mutex g_idle_mutex;
std::vector<Idle> g_idle;
std::string whose(const Where &w) { return w.text(); }
void rest(const Where &w, std::unique_ptr<Place> &&p) {
    if (!p) return;
    std::vector<Idle> old;  // (closed out of the lock)
    std::lock_guard l(g_idle_mutex);
    if (g_idle.size() >= 6) old.push_back(std::move(g_idle.front())), g_idle.erase(g_idle.begin());
    g_idle.push_back({whose(w), std::move(p), Clock::now()});
}
// one that waits, or a new one: started either way
std::unique_ptr<Place> connect(const Where &w, Got &g, std::string &why, bool fresh = false) {
    if (!fresh) {
        std::lock_guard l(g_idle_mutex);
        for (size_t k = g_idle.size(); k--;) if (since(g_idle[k].since) > 20) g_idle.erase(g_idle.begin() + k);
        for (size_t k = g_idle.size(); k--;) if (g_idle[k].whose == whose(w)) { auto p = std::move(g_idle[k].place); g_idle.erase(g_idle.begin() + k); return g = FINE, std::move(p); }
    }
    auto p = make(w);
    if ((g = p->start())) return why = p->why, nullptr;
    return p;
}

// What's near what's read is kept, in pieces; those that come next are asked for by another thread as soon as somebody seems to go on from one to another.
struct Near final : Reader {
    static constexpr u32 PIECE = 128 << 10, PIECES = 40, AHEAD = 16;
    struct Piece { enum { NOTHING, WANTED, COMING, HERE } state = NOTHING; u64 at = 0; u32 used = 0; std::unique_ptr<u8[]> b; };
    const Where w;
    const std::string path;
    std::unique_ptr<Place> place;  // (link)
    std::mutex link, mutex;        // who's reading from the server; everything else
    std::condition_variable comes, wanted;
    std::atomic<u32> urgent{0};
    Piece pieces[PIECES];
    u32 clock = 0;
    u64 trails[4]{};  // where the last ones ended: a game's data and its music, each on its way
    u32 trail = 0;
    bool over = false, whole = true;  // whole: the last thing asked of the connection went well
    std::thread thread;
    std::unique_ptr<u8[]> room;  // the thread's: some pieces in one go
    Near(const Where &where, const std::string &p, std::unique_ptr<Place> &&with, u64 n) : w(where), path(p), place(std::move(with)) { size = n; }
    ~Near() override {
        { std::lock_guard l(mutex); over = true; }
        wanted.notify_all();
        if (thread.joinable()) thread.join();
        if (whole) rest(w, std::move(place));
    }

    // from the server, on another connection if this one broke. patient: until it's back, or for as long as g_patience says
    bool fetch(u64 at, u8 *to, u32 n, bool patient) {
        std::lock_guard l(link);
        const auto began = Clock::now();
        bool told = false;
        for (int k = 0;; k++) {
            const Got g = place ? place->read(at, to, n) : BROKE;
            if ((whole = !g)) { if (told && g_patience.tells) g_patience.tells(""); return true; }
            if (place) LOG("[places] %s, %s: %s\n", w.name.c_str(), path.c_str(), place->why.c_str());
            if (g != BROKE && k) break;
            if (k && (!patient || over || since(began) > g_patience.seconds)) break;
            if (k) { if (g_patience.tells && !told) told = true, g_patience.tells(w.name); std::this_thread::sleep_for(std::chrono::milliseconds(300)); }
            place = make(w);
            u64 its = 0;
            if (place->start() || place->open(path, its) || its != size) { LOG("[places] %s: %s\n", w.name.c_str(), place->why.c_str()), place.reset(); if (!patient) break; }
        }
        if (told && g_patience.tells) LOG("[places] %s isn't waited for any more\n", w.name.c_str()), g_patience.tells("");
        return false;
    }
    Piece *find(u64 at) { for (Piece &p : pieces) if (p.state != Piece::NOTHING && p.at == at) return &p; return nullptr; }
    Piece *spare() {  // the one nobody has used for the longest
        Piece *best = nullptr;
        for (Piece &p : pieces) if (p.state == Piece::NOTHING) { best = &p; break; } else if (p.state == Piece::HERE && (!best || p.used < best->used)) best = &p;
        if (best && !best->b) best->b.reset(new u8[PIECE]);
        return best;
    }
    u32 long_of(u64 at) const { return (u32)std::min<u64>(PIECE, size - at); }
    bool read(u64 at, void *out, u32 n) override {
        if (at > size || n > size - at) return false;
        u8 *to = (u8 *)out;
        const u64 from = at, end = at + n;
        std::unique_lock l(mutex);
        while (at < end) {
            const u64 base = at / PIECE * PIECE;
            Piece *p = find(base);
            if (p && p->state == Piece::WANTED) p->state = Piece::NOTHING, p = nullptr;  // (sooner by ourselves)
            if (p && p->state == Piece::COMING) { comes.wait(l, [&] { return p->state != Piece::COMING || p->at != base; }); continue; }
            if (p) {
                const u32 k = (u32)std::min<u64>(end - at, base + PIECE - at);
                memcpy(to, &p->b[at - base], k), p->used = ++clock, to += k, at += k;
                continue;
            }
            // as much as isn't here: straight to its place if it's long, or the piece it's in
            u64 stop = base + PIECE;
            while (stop < end && !find(stop)) stop += PIECE;
            const u64 upto = std::min(stop, end);
            if (upto - at >= PIECE || !(p = spare())) {
                l.unlock();
                urgent++;
                bool good = true;
                // (by way of memory of our own: the system takes nothing straight into a game's)
                const u32 step = (u32)std::min<u64>(upto - at, 1 << 20);
                const std::unique_ptr<u8[]> way(new u8[step]);
                for (u64 k = at; k < upto && good;) { const u32 some = (u32)std::min<u64>(upto - k, step); if ((good = fetch(k, way.get(), some, true))) memcpy(to + (k - at), way.get(), some); k += some; }
                urgent--;
                l.lock();
                if (!good) return false;
                to += upto - at, at = upto;
                continue;
            }
            p->state = Piece::COMING, p->at = base;
            l.unlock();
            urgent++;
            const bool good = fetch(base, p->b.get(), long_of(base), true);
            urgent--;
            l.lock();
            p->state = good ? Piece::HERE : Piece::NOTHING, p->used = ++clock, comes.notify_all();
            if (!good) return false;
        }
        // does this go on from where one ended? Then the next ones are wanted too
        for (u64 &t : trails) if (t && from + PIECE >= t && from <= t + 4 * PIECE) { t = end, ahead(end); return true; }
        trails[trail++ % 4] = end;
        return true;
    }
    void ahead(u64 at) {
        bool some = false;
        for (u64 b = at / PIECE * PIECE, k = 0; k < AHEAD && b < size; b += PIECE, k++) {
            if (Piece *p = find(b)) { p->used = ++clock; continue; }
            Piece *p = spare();
            if (!p) break;
            p->state = Piece::WANTED, p->at = b, p->used = ++clock, some = true;
        }
        if (!some) return;
        if (!thread.joinable()) thread = std::thread([this] { if (g_near_starts) g_near_starts(); run(); });
        wanted.notify_one();
    }
    void run() {
        room.reset(new u8[8 * PIECE]);
        for (std::unique_lock l(mutex);;) {
            Piece *first = nullptr;
            wanted.wait(l, [&] {
                first = nullptr;
                for (Piece &p : pieces) if (p.state == Piece::WANTED && (!first || p.at < first->at)) first = &p;
                return over || first;
            });
            if (over) return;
            if (urgent) { l.unlock(), std::this_thread::sleep_for(std::chrono::microseconds(300)), l.lock(); continue; }
            Piece *v[8] = {first};
            u32 n = 1;
            while (n < 8) if (Piece *p = find(first->at + n * PIECE); p && p->state == Piece::WANTED) v[n++] = p; else break;
            const u64 at = first->at;
            u32 all = 0;
            for (u32 k = 0; k < n; k++) v[k]->state = Piece::COMING, all += long_of(v[k]->at);
            l.unlock();
            const bool good = fetch(at, room.get(), all, false);
            if (good) for (u32 k = 0; k < n; k++) memcpy(v[k]->b.get(), &room[k * PIECE], long_of(at + k * PIECE));
            l.lock();
            for (u32 k = 0; k < n; k++) v[k]->state = good ? Piece::HERE : Piece::NOTHING;
            comes.notify_all();
        }
    }
};
}  // namespace

std::unique_ptr<Reader> open_file(const Where &w, const std::string &path, std::string &why, Got *got) {
    Got g = BROKE;
    for (int k = 0; k < 2 && g == BROKE; k++) {
        auto p = connect(w, g, why, k);
        u64 size = 0;
        if (!p) continue;
        if (!(g = p->open(path, size))) { if (got) *got = FINE; return std::make_unique<Near>(w, path, std::move(p), size); }
        why = p->why;
        if (g != BROKE) rest(w, std::move(p));
    }
    if (got) *got = g;
    return nullptr;
}
void forget() {
    std::vector<Idle> all;
    std::lock_guard l(g_idle_mutex);
    all.swap(g_idle);
}

namespace {
std::mutex g_book_mutex, g_look_mutex;
std::string g_file;
std::vector<Where> g_book;
struct Listing { std::string path, why; std::vector<Entry> in; Got got; Clock::time_point at; };
std::vector<Listing> g_seen;  // (g_look_mutex) the last ones asked for
// "NAME/a//b/" -> NAME, "/a/b"
bool parts(const std::string &path, Where &w, std::string &inside) {
    std::string s;
    for (const char c : path) if (c != '/' || (!s.empty() && s.back() != '/')) s += c;
    while (!s.empty() && s.back() == '/') s.pop_back();
    const size_t n = s.find('/');
    inside = n == std::string::npos ? "/" : s.substr(n);
    return named(s.substr(0, n), w);
}
}  // namespace
void open_book(const std::string &file) { auto v = load(file); std::lock_guard l(g_book_mutex); g_file = file, g_book = std::move(v); }
std::vector<Where> book() { std::lock_guard l(g_book_mutex); return g_book; }
bool keep(const std::vector<Where> &v) {
    { std::lock_guard l(g_look_mutex); g_seen.clear(); }
    std::lock_guard l(g_book_mutex);
    g_book = v;
    return save(g_file, v);
}
bool named(const std::string &name, Where &to) {
    if (name.starts_with("@")) return parse("nxn://" + name.substr(1), to) && (to.name = "the PC", to.passing = true);  // (of a program that starts this one)
    std::lock_guard l(g_book_mutex);
    for (const Where &w : g_book) if (!strcasecmp(w.name.c_str(), name.c_str())) return to = w, true;
    return false;
}
Got look(const std::string &path, std::vector<Entry> &to, std::string &why) {
    Where w;
    std::string inside;
    if (!parts(path, w, inside)) return why = "there's no such place", NOT_THERE;
    const std::string key = whose(w) + "|" + inside;
    std::lock_guard l(g_look_mutex);
    // (a server that doesn't answer isn't asked again for each of what's in it)
    for (const Listing &s : g_seen) if (s.path == key && since(s.at) < (s.got == BROKE ? 5 : 30)) return to = s.in, why = s.why, s.got;
    Listing now{key, "", {}, BROKE, {}};
    for (int k = 0; k < 2 && now.got == BROKE; k++) {
        auto p = connect(w, now.got, now.why, k);
        if (!p) continue;
        now.in.clear();
        if ((now.got = p->list(inside, now.in))) now.why = p->why;
        if (now.got != BROKE) rest(w, std::move(p));
    }
    if (now.got) LOG("[places] %s%s: %s\n", w.name.c_str(), inside.c_str(), now.why.c_str());
    std::erase_if(g_seen, [&](const Listing &s) { return s.path == key; });
    if (g_seen.size() >= 24) g_seen.erase(g_seen.begin());
    now.at = Clock::now(), g_seen.push_back(now);
    return to = now.in, why = now.why, now.got;
}
Got about(const std::string &path, Entry &to, std::string &why) {
    std::string s = path;
    while (!s.empty() && s.back() == '/') s.pop_back();
    const size_t cut = s.rfind('/');
    std::vector<Entry> in;
    if (cut == std::string::npos) { to = {s, true, 0}; Where w; return named(s, w) ? FINE : NOT_THERE; }
    if (const Got g = look(s.substr(0, cut), in, why)) return g;
    const std::string name = s.substr(cut + 1);
    const Entry *e = nullptr;
    for (const Entry &q : in) if (q.name == name) e = &q;
    if (!e) for (const Entry &q : in) if (!strcasecmp(q.name.c_str(), name.c_str())) e = &q;
    if (!e) return why = "it isn't there", NOT_THERE;
    to = *e;
    if (to.size != ~0ull || to.dir) return FINE;
    Got g;  // (a list that doesn't say how large each is: the file does)
    const auto r = open(path, why, &g);
    if (!r) return g;
    to.size = r->size;
    std::lock_guard l(g_look_mutex);
    for (Listing &q : g_seen) for (Entry &o : q.in) if (o.name == to.name && o.size == ~0ull && q.path.size() >= cut && q.path.ends_with(s.substr(s.find('/'), cut - s.find('/')))) o.size = to.size;
    return FINE;
}
std::unique_ptr<Reader> open(const std::string &path, std::string &why, Got *got) {
    Where w;
    std::string inside;
    if (!parts(path, w, inside)) { why = "there's no such place"; if (got) *got = NOT_THERE; return nullptr; }
    return open_file(w, inside, why, got);
}
}  // namespace places
