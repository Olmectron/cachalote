// Game Boy games lent from one console to another, for a Nintendo 64's Transfer Pak: who has them makes a room, who wants one goes there, sees the list
// with each one's saves, and takes a game and a save. What the other's game changes in that save comes back.
//
// What's in this file is all that both sides need to agree on, and the side that lends, whole. It only needs the link (net.h, Toronja Loader's), so any
// program with that link can lend: fill `games`, call open(), and step() often.
#pragma once
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <net.h>

namespace lend {
using gbx::Net;
using gbx::Put;
using gbx::Take;
constexpr uint32_t VERSION = 1, PART = 32 << 10, MOST_GAME = 8 << 20, MOST_SAVE = 0x21000;
constexpr uint8_t ROOM = 0x49;  // (Net::Room::kind)
enum : uint8_t {
    // from who wants one
    HELLO = 1,  // u32 version, str its name
    TAKE,       // u32 game, str save ("": a new one), u32 the sum of the game it has already (0: it hasn't)
    BACK,       // u32 game, str save, u32 the sum of the save as it was lent, block pack(the save)
    // from who lends
    LIST = 16,  // u16 from, u16 all, u8 n; n times: u32 game, str name, u8 saves; so many times: str save, str when
    PART_OF,    // u8 what (0 the game, 1 the save), u32 from, u32 all, block. A game that it has already: one with from = all
    KEPT,       // u32 game, str save, u8 how (0 in its place; 1 beside it, because it isn't as it was lent any more; 2 it couldn't be), u32 the sum of what came
    NO,         // str why
};
inline uint32_t sum(const std::vector<uint8_t> &v) {
    uint64_t h = 14695981039346656037ull ^ v.size();
    for (const uint8_t b : v) h = (h ^ b) * 1099511628211ull;
    h ^= h >> 32;
    return (uint32_t)h ? (uint32_t)h : 1;
}
inline uint32_t sum(const std::string &s) { return sum(std::vector<uint8_t>(s.begin(), s.end())); }

struct Save { std::string name, when, path; };                         // name: the file's, without its folder
struct Game { std::string name, path, fresh; std::vector<Save> saves; };  // fresh: the path of a new save's file

struct Lender {
    std::vector<Game> games;
    std::string me, what = "Game Boy games";                            // this console's name, and what the room says it has
    std::function<bool(const std::string &path, std::vector<uint8_t> &to)> read_game;  // none: the file as it is
    std::function<void(const std::string &)> tell = [](const std::string &) {};          // something happened, in words
    uint32_t lent = 0, kept = 0;

    bool open(int way) {                                                // Net::WIRELESS or Net::NETWORK
        net.patience = 15;
        if (!net.open(way)) return false;
        Net::Room r;
        r.name = me, r.what = what, r.kind = ROOM, r.players = 1, r.most = 8;
        if (net.host(r)) return true;
        return net.close(), false;
    }
    void close() { net.close(), there.clear(); }
    bool is_open() const { return net.is_open(); }
    // How many are there. Waits at most so many milliseconds
    size_t step(int ms) {
        net.wait(ms), net.poll();
        for (Net::Msg m; net.next(m);) from(m);
        for (auto it = there.begin(); it != there.end();) {
            if (!net.alive(it->first)) { tell(it->second + " left."), goes.erase(it->first), it = there.erase(it); continue; }
            push(it->first), ++it;
        }
        net.poll();
        return there.size();
    }

  private:
    Net net;
    std::map<int, std::string> there;
    struct Going { std::vector<uint8_t> what[2]; uint32_t at[2]{}; };
    std::map<int, Going> goes;
    std::set<std::string> copied;

    static std::vector<uint8_t> file(const std::string &path, size_t most) {
        std::vector<uint8_t> v;
        if (FILE *f = path.empty() ? nullptr : fopen(path.c_str(), "rb")) {
            fseek(f, 0, SEEK_END);
            const long n = ftell(f);
            if (n > 0 && (size_t)n <= most) v.resize(n), fseek(f, 0, SEEK_SET), v.resize(fread(v.data(), 1, v.size(), f));
            fclose(f);
        }
        return v;
    }
    static bool put(const std::string &path, const std::vector<uint8_t> &v) {
        FILE *f = fopen((path + ".new").c_str(), "wb");
        if (!f) return false;
        const bool all = fwrite(v.data(), 1, v.size(), f) == v.size();
        if (fclose(f) || !all) return remove((path + ".new").c_str()), false;
        return remove(path.c_str()), !rename((path + ".new").c_str(), path.c_str());
    }
    static uint32_t id(const Game &g) { return sum(g.path); }
    const Game *game(uint32_t which) const { for (const Game &g : games) if (id(g) == which) return &g; return nullptr; }
    void no(int n, const char *why) { net.send(n, NO, Put{}.str(why).v); }
    void from(const Net::Msg &m) {
        Take t(m.d);
        if (m.type == HELLO) {
            const uint32_t v = t.get<uint32_t>();
            const std::string who = t.str();
            if (!t.ok || v != VERSION) return no(m.from, "The two programs are of versions that don't go together.");
            there[m.from] = who, tell(who + " is looking at the games.");
            for (size_t at = 0; at < games.size() || !at;) {
                Put p, in;
                uint8_t n = 0;
                const size_t from = at;
                for (; at < games.size() && n < 255 && in.v.size() < 8000; at++, n++) {
                    const Game &g = games[at];
                    const uint8_t many = (uint8_t)std::min<size_t>(g.saves.size(), 100);
                    (in << id(g)).str(g.name) << many;
                    for (uint8_t k = 0; k < many; k++) in.str(g.saves[k].name).str(g.saves[k].when);
                }
                p << (uint16_t)from << (uint16_t)games.size() << n, p.v.insert(p.v.end(), in.v.begin(), in.v.end());
                net.send(m.from, LIST, p.v);
                if (games.empty()) break;
            }
            return;
        }
        if (!there.count(m.from)) return;
        const Game *const g = game(t.get<uint32_t>());
        const std::string save = t.str();
        const uint32_t was = t.get<uint32_t>();
        if (!t.ok || !g) return no(m.from, "That game isn't there any more.");
        const Save *s = nullptr;
        for (const Save &x : g->saves) if (x.name == save) s = &x;
        if (m.type == TAKE) {
            Going &go = goes[m.from] = {};
            if (read_game ? !read_game(g->path, go.what[0]) : (go.what[0] = file(g->path, MOST_GAME)).empty()) return goes.erase(m.from), no(m.from, "The game couldn't be read.");
            if (!save.empty() && (!s || (go.what[1] = file(s->path, MOST_SAVE)).empty())) return goes.erase(m.from), no(m.from, "The save couldn't be read.");
            if (was && was == sum(go.what[0])) go.at[0] = go.what[0].size(), net.send(m.from, PART_OF, (Put{} << (uint8_t)0 << go.at[0] << go.at[0]).block({}).v);
            if (go.what[1].empty()) net.send(m.from, PART_OF, (Put{} << (uint8_t)1 << 0u << 0u).block({}).v);
            lent++, tell(there[m.from] + " takes " + g->name + ".");
        } else if (m.type == BACK) {
            std::vector<uint8_t> v;
            const std::vector<uint8_t> in = t.block();
            if (!t.ok || !gbx::unpack(in.data(), in.size(), v) || v.empty() || v.size() > MOST_SAVE) return no(m.from, "The save came damaged.");
            const std::string to = s ? s->path : g->fresh;
            const std::vector<uint8_t> now = file(to, MOST_SAVE);
            uint8_t how = 2;
            if (!to.empty() && now == v) how = 0;
            else if (!to.empty()) {
                // (one that was played here since then stays as it is, and the other's goes beside it)
                const bool as_lent = now.empty() ? save.empty() : sum(now) == was;
                const size_t dot = to.rfind('.'), bar = to.rfind('/');
                const std::string base = dot == to.npos || (bar != to.npos && dot < bar) ? to : to.substr(0, dot), end = to.substr(base.size());
                if (as_lent) how = (now.empty() || !copied.insert(to).second || put(base + "-before" + end, now)) && put(to, v) ? 0 : 2;  // (as it was the first time)
                else how = put(base + "-from-n64" + end, v) ? 1 : 2;
            }
            kept += how < 2;
            tell(how == 2 ? "The save of " + g->name + " couldn't be written." : how ? "The save of " + g->name + " came back changed, and the one here had changed too: both are kept." : "The save of " + g->name + " came back.");
            net.send(m.from, KEPT, ((Put{} << id(*g)).str(save) << how << sum(v)).v);
        }
    }
    // What's going there, a few parts at a time
    void push(int n) {
        const auto it = goes.find(n);
        if (it == goes.end()) return;
        Going &g = it->second;
        for (int k = 0; k < 2; k++) while (g.at[k] < g.what[k].size()) {
            if (net.waiting(n) > 4 * PART) return;
            const uint32_t all = g.what[k].size(), size = std::min(PART, all - g.at[k]);
            net.send(n, PART_OF, (Put{} << (uint8_t)k << g.at[k] << all).block({g.what[k].begin() + g.at[k], g.what[k].begin() + g.at[k] + size}).v);
            g.at[k] += size;
        }
        goes.erase(it);
    }
};
}  // namespace lend
