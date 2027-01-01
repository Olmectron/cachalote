// (shelf.h)
#include "shelf.h"

#ifdef TORONJA_GBA
#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include <localplay.h>

#include "../hw/platform.h"
#include "lender.h"

namespace shelf {
using namespace lend;
const bool k_there = true;
namespace {
std::vector<u8> read_all(const std::string &path) {
    std::vector<u8> v;
    if (FILE *f = fopen(path.c_str(), "rb")) {
        fseek(f, 0, SEEK_END), v.resize(std::clamp(ftell(f), 0l, (long)MOST_GAME)), fseek(f, 0, SEEK_SET);
        v.resize(fread(v.data(), 1, v.size(), f)), fclose(f);
    }
    return v;
}
bool write_all(const std::string &path, const void *p, size_t n) {
    FILE *f = fopen((path + ".new").c_str(), "wb");
    if (!f) return false;
    const bool all = fwrite(p, 1, n, f) == n;
    if (fclose(f) || !all) return remove((path + ".new").c_str()), false;
    return remove(path.c_str()), !rename((path + ".new").c_str(), path.c_str());
}
std::string as_file(const std::string &s) {
    std::string to;
    for (const char c : s) to += (u8)c < 32 || strchr("\\/:*?\"<>|", c) ? '_' : c;
    while (!to.empty() && (to.back() == ' ' || to.back() == '.')) to.pop_back();
    return to.empty() ? "a console" : to.substr(0, 90);
}
// Beside each save that was lent there's a file, .lent: whose it is, and the sum of what that console has, as far as it's known
struct Lent { u32 game = 0, sum = 0; std::string save; };
bool read_lent(const std::string &save, Lent &l) {
    const std::vector<u8> v = read_all(save + ".lent");
    unsigned g = 0, s = 0;
    int at = 0;
    const std::string t(v.begin(), v.end());
    if (sscanf(t.c_str(), "%x %x %n", &g, &s, &at) < 2) return false;
    l = {g, s, t.substr(at, t.find('\n', at) - at)};
    return true;
}
bool write_lent(const std::string &save, const Lent &l) {
    char b[300];
    return write_all(save + ".lent", b, snprintf(b, sizeof b, "%08x %08x %s\n", l.game, l.sum, l.save.c_str()));
}

struct Link {
    const std::string home;
    const bool wireless;
    std::mutex small;                     // over `shown` and `todo`
    Seen shown;
    std::deque<std::function<void()>> todo;
    bool quit = false, busy = false;      // busy: something's going back
    std::thread thread;
    // ---- the thread's
    Net net;
    State state = OPENING;
    std::vector<Net::Room> found;
    std::string whose, where;             // where: its folder
    std::vector<Game> games;
    int peer = -1;
    double looked = 0;
    std::vector<u8> parts[2];
    size_t got[2]{}, all[2]{};
    u32 had = 0;                          // the sum of the game that was here already
    Game of;
    std::string of_save, game_path, save_path;
    std::set<std::string> lent;           // the saves it took
    std::set<std::string> going;          // saves that went back, and nothing was said of them yet

    Link(const std::string &h, bool w) : home(h), wireless(w) { shown.state = OPENING, thread = std::thread([this] { run(); }); }
    ~Link() {
        { std::lock_guard l(small); quit = true; }
        thread.join();
    }
    void later(std::function<void()> f) { std::lock_guard l(small); todo.push_back(std::move(f)); }
    void say(const std::string &w) { LOG("[lent] %s\n", w.c_str()); std::lock_guard l(small); shown.said = w, shown.changes++; }
    void show(State s) {
        state = s;
        std::lock_guard l(small);
        shown.state = s, shown.changes++, shown.whose = whose, shown.got = 0;
        shown.rooms.clear();
        for (const Net::Room &r : found) shown.rooms.push_back(r.name);
        shown.games = games;
    }
    static std::string my_name() {
        std::string me;
#ifdef __SWITCH__
        uint64_t seed;
        uint16_t n[11]{};
        uint8_t mac[6];
        localplay::identity(&seed, n, mac);
        for (int k = 0; k < 10 && n[k]; k++) {
            const u32 c = n[k];
            if (c < 0x80) me += (char)c;
            else if (c < 0x800) me += (char)(0xC0 | c >> 6), me += (char)(0x80 | (c & 63));
            else me += (char)(0xE0 | c >> 12), me += (char)(0x80 | (c >> 6 & 63)), me += (char)(0x80 | (c & 63));
        }
#endif
        return me.empty() ? "Cachalote" : me;
    }
    void run() {
        plat_link_starts(true);
        if (!net.open(wireless ? Net::WIRELESS : Net::NETWORK)) {
            const char *const t = localplay::began_words();
            say(wireless && *t ? t : wireless ? "The local wireless couldn't be used." : "There's no network here."), show(OFF);
        } else net.patience = 10, show(LOOKING);
        for (;;) {
            std::deque<std::function<void()>> now;
            {
                std::lock_guard l(small);
                if (quit) break;
                now.swap(todo);
                busy |= !now.empty();
            }
            for (const auto &f : now) f();
            if (!net.is_open()) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); continue; }
            net.wait(state == READY || state == AWAY ? 50 : 10), net.poll();
            for (Net::Msg m; net.next(m);) from(m);
            if (peer >= 0 && !net.alive(peer)) {
                const std::string who = whose;
                lost(), games.clear();
                say(who + (state == GOING ? " doesn't answer." : lent.empty() ? " isn't there any more." : " isn't there any more. What was lent stays here, and goes back when it's found again."));
                show(lent.empty() ? LOOKING : AWAY);
            }
            if ((state == LOOKING || (state == AWAY && peer < 0)) && net_seconds() - looked > 0.5) look();
            net.poll();
            std::lock_guard l(small);
            busy = peer >= 0 && !going.empty();
        }
        net.close();
    }
    void lost() { net.alone(), peer = -1, going.clear(), parts[0].clear(), parts[1].clear(); }
    void look() {
        looked = gbx::net_seconds();
        std::vector<Net::Room> v;
        for (Net::Room &r : net.rooms()) if (r.kind == ROOM) v.push_back(std::move(r));
        if (state == AWAY) {  // (the one that lent it)
            for (const Net::Room &r : v) if (r.name == whose) { if ((peer = net.join(r)) >= 0) hello(); break; }
            return;
        }
        const bool same = v.size() == found.size() && std::equal(v.begin(), v.end(), found.begin(), [](const Net::Room &a, const Net::Room &b) { return a.name == b.name && a.addr == b.addr; });
        found = std::move(v);
        if (!same) show(state);
    }
    static double net_seconds() { return gbx::net_seconds(); }
    void hello() { net.send(peer, HELLO, (Put{} << lend::VERSION).str(my_name()).v); }
    void go(u32 n) {
        if (state != LOOKING || n >= found.size()) return;
        whose = found[n].name, where = home + "/transfer/lent/" + as_file(whose), games.clear(), show(GOING);
        if ((peer = net.join(found[n])) < 0) return say("It wasn't possible to go to " + whose + "."), show(LOOKING);
        hello();
    }
    void take(u32 n, int k) {
        if (state != READY || n >= games.size()) return;
        of = games[n], of_save = k >= 0 && (size_t)k < of.saves.size() ? of.saves[k].name : "";
        mkdir((home + "/transfer").c_str(), 0777), mkdir((home + "/transfer/lent").c_str(), 0777), mkdir(where.c_str(), 0777);
        const std::string base = where + "/" + as_file(of.name);
        game_path = base + ".gb", save_path = base + (of_save.empty() ? "" : " - " + as_file(of_save.substr(0, of_save.rfind('.')))) + ".sav";
        if (Lent l; read_lent(save_path, l) && sum(read_all(save_path)) != l.sum && l.sum) return say("The save that's here hasn't gone back yet. Try again in a moment.");  // (never over what hasn't)
        const std::vector<u8> here = read_all(game_path);
        had = here.empty() ? 0 : sum(here);
        for (int p = 0; p < 2; p++) parts[p].clear(), got[p] = 0, all[p] = ~0u;
        net.send(peer, TAKE, (Put{} << of.id).str(of_save).operator<<(had).v), show(TAKING);
    }
    void from(const Net::Msg &m) {
        if (m.from != peer) return;
        Take t(m.d);
        if (m.type == LIST) {
            const u32 at = t.get<u16>(), many = t.get<u16>(), n = t.get<u8>();
            if (!at) games.clear();
            for (u32 k = 0; k < n && t.ok; k++) {
                Game g;
                g.id = t.get<u32>(), g.name = t.str();
                for (u32 s = t.get<u8>(); s-- && t.ok;) { const std::string a = t.str(), b = t.str(); g.saves.push_back({a, b}); }
                if (t.ok) games.push_back(std::move(g));
            }
            if (games.size() < many && t.ok) return;
            give_all();
            if (state == GOING || state == AWAY) show(READY);
        } else if (m.type == PART_OF) {
            const u32 k = t.get<u8>() & 1, at = t.get<u32>(), whole = t.get<u32>();
            const std::vector<u8> b = t.block();
            if (state != TAKING || !t.ok || whole > (k ? MOST_SAVE : MOST_GAME) || at > whole || b.size() > whole - at) return;
            all[k] = whole, got[k] = at + b.size();
            if (b.empty()) parts[k].clear();
            else parts[k].resize(whole), std::copy(b.begin(), b.end(), parts[k].begin() + at);
            if (all[0] != ~0u) { std::lock_guard l(small); shown.got = all[0] ? 100ull * got[0] / all[0] : 100; }
            if (all[0] != got[0] || all[1] != got[1]) return;
            if (!parts[0].empty() && !write_all(game_path, parts[0].data(), parts[0].size())) return say("There's no room on the card."), show(READY);
            if (parts[1].empty()) remove(save_path.c_str());
            else if (!write_all(save_path, parts[1].data(), parts[1].size())) return say("There's no room on the card."), show(READY);
            write_lent(save_path, {of.id, parts[1].empty() ? 0 : sum(parts[1]), of_save});
            parts[0].clear(), parts[1].clear(), lent.insert(save_path), say(whose + " lent " + of.name + ".");
            { std::lock_guard l(small); shown.taken++, shown.lent = lent, shown.game = game_path, shown.save = save_path; }
            show(READY);
        } else if (m.type == KEPT) {
            const u32 game = t.get<u32>();
            const std::string save = t.str();
            const u32 how = t.get<u8>(), is = t.get<u32>();
            if (!t.ok) return;
            each([&](const std::string &path, Lent &l) {
                if (l.game != game || l.save != save) return;
                going.erase(path);
                if (how < 2) l.sum = is, write_lent(path, l);
                say(how == 2 ? "The save couldn't be written there. It stays here, and goes back another time." : how ? "The save went back, beside the one there: it had changed too." : "The save went back to " + whose + ".");
            });
            give_all();  // (it may have been written again)
        } else if (m.type == NO) {
            say(t.str());
            if (state == TAKING) show(READY);
            else if (state == GOING || state == AWAY) lost(), lent.clear(), show(LOOKING);
        }
    }
    void each(const std::function<void(const std::string &, Lent &)> &f) {
        std::vector<std::string> v;
        if (DIR *d = opendir((where + "/").c_str())) {
            while (const dirent *e = readdir(d)) if (const std::string n = e->d_name; n.size() > 5 && !n.compare(n.size() - 5, 5, ".lent")) v.push_back(where + "/" + n.substr(0, n.size() - 5));
            closedir(d);
        }
        for (const std::string &p : v) if (Lent l; read_lent(p, l)) f(p, l);
    }
    // What was written here since it was lent, and that console doesn't know
    void give_all() {
        if (peer >= 0) each([&](const std::string &path, Lent &l) {
            const std::vector<u8> v = read_all(path);
            if (!v.empty() && sum(v) != l.sum && going.insert(path).second) net.send(peer, BACK, (Put{} << l.game).str(l.save).operator<<(l.sum).block(gbx::pack(v)).v), LOG("[lent] %s goes back\n", path.c_str());
        });
    }
};
std::mutex g_mutex;
std::unique_ptr<Link> g_link;
template <class F> void with(const F &f) { std::lock_guard l(g_mutex); if (g_link) f(*g_link); }
}  // namespace

void open(const std::string &home, bool wireless) {
    close();
    std::lock_guard l(g_mutex);
    g_link = std::make_unique<Link>(home, wireless);
}
void close() {
    std::unique_ptr<Link> was;
    { std::lock_guard l(g_mutex); was = std::move(g_link); }
    if (!was) return;
    for (int k = 0; k < 60; k++) {
        if (std::lock_guard l(was->small); !was->busy && was->todo.empty()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}
void go(u32 n) { with([&](Link &l) { l.later([&l, n] { l.go(n); }); }); }
void take(u32 n, int save) { with([&](Link &l) { l.later([&l, n, save] { l.take(n, save); }); }); }
Seen seen() {
    Seen s;
    with([&](Link &l) { std::lock_guard k(l.small); s = l.shown; });
    return s;
}
bool here(const std::string &save) {
    bool is = false;
    with([&](Link &l) { std::lock_guard k(l.small); is = l.shown.lent.count(save); });
    return is;
}
void written(const std::string &save) { if (is_lent(save)) with([&](Link &l) { l.later([&l] { l.give_all(); }); }); }
}  // namespace shelf
#else
namespace shelf {
const bool k_there = false;
void open(const std::string &, bool) {}
void close() {}
void go(u32) {}
void take(u32, int) {}
Seen seen() { return {}; }
bool here(const std::string &) { return false; }
void written(const std::string &) {}
}  // namespace shelf
#endif
