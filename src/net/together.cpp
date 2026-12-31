// (together.h.) The link itself is Toronja Loader's (port/gba/net.h there: rooms, and messages in order and none lost over the consoles' local
// wireless or their network), in the builds that have its source: GBA=<it>.
//
// Alike. The room's console never waits for a guest's hand: each field it takes what came last, and so its word is final and a late datagram is
// only a late button. It waits when a guest is several fields behind, which is how the slowest one sets the pace. A guest waits for each field's
// word. If its word comes always early, it leaves a picture out and is that much closer.
#include "together.h"

#ifdef TORONJA_GBA
#include <net.h>
#include <localplay.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <sys/stat.h>
#include <thread>

#include "../gx/feeder.h"
#include "../hw/platform.h"

extern const char k_build[];  // a sum of the sources that must be the same on all of them: the build scripts write it

namespace {
using gbx::Net;
using gbx::Put;
using gbx::Take;
using gbx::net_seconds;
constexpr u32 VERSION = 2;
constexpr u8 ROOM_ALIKE = 0x47, ROOM_CABLE = 0x48;  // (Net::Room::kind: Toronja Loader's own are below)
enum : u8 { M_HELLO = 1, M_NO, M_ROOM, M_COUNT, M_START, M_FILE, M_FIELD, M_HELD, M_STOPPED, M_OUT, M_FRAME };
constexpr u32 PART = 256 << 10, FAR = 3, MOST_PEEKS = 256;  // FAR: fields a guest may be behind, besides what the link takes
constexpr double FIELD = 1 / 60.0;

struct In { Pad pad; WiiPad wii; };  // what one player holds
// ---- as it travels: small, and the same numbers on every console, the one it's held on too
constexpr float FORCE = 4096, UNIT = 32767, TURN = 2048;
void put(Put &p, float v, float by) { p << (s16)std::clamp<long>(std::lround(v * by), -32768, 32767); }
void write(Put &p, const In &in) {
    const Pad &a = in.pad;
    const WiiPad &w = in.wii;
    p << (u8)(a.connected | w.connected << 1);
    if (a.connected) p << a.buttons << a.x << a.y << a.cx << a.cy << a.l << a.r;
    if (!w.connected) return;
    p << (u8)(w.pointing | w.c << 1 | w.z << 2 | w.plugged << 3) << w.buttons << w.classic;
    for (float v : {w.point_x, w.point_y, w.lean_x, w.lean_z}) put(p, v, UNIT / 2);
    for (float v : {w.stick_x, w.stick_y, w.right_x, w.right_y}) put(p, v, UNIT);
    for (float v : w.force) put(p, v, FORCE);
    for (float v : w.nunchuk_force) put(p, v, FORCE);
    for (float v : w.turn) put(p, v, TURN);
    put(p, w.near, FORCE);
}
void read(Take &t, In &in) {
    in = {};
    Pad &a = in.pad;
    WiiPad &w = in.wii;
    const u8 has = t.get<u8>();
    a.connected = has & 1, w.connected = has >> 1 & 1;
    if (a.connected) a.buttons = t.get<u16>(), a.x = t.get<u8>(), a.y = t.get<u8>(), a.cx = t.get<u8>(), a.cy = t.get<u8>(), a.l = t.get<u8>(), a.r = t.get<u8>();
    if (!w.connected) return;
    const u8 is = t.get<u8>();
    w.pointing = is & 1, w.c = is >> 1 & 1, w.z = is >> 2 & 1, w.plugged = (WiiPad::Plugged)std::min(is >> 3, 2);
    w.buttons = t.get<u16>(), w.classic = t.get<u16>();
    for (float *v : {&w.point_x, &w.point_y, &w.lean_x, &w.lean_z}) *v = t.get<s16>() * (2 / UNIT);
    for (float *v : {&w.stick_x, &w.stick_y, &w.right_x, &w.right_y}) *v = t.get<s16>() * (1 / UNIT);
    for (float &v : w.force) v = t.get<s16>() * (1 / FORCE);
    for (float &v : w.nunchuk_force) v = t.get<s16>() * (1 / FORCE);
    for (float &v : w.turn) v = t.get<s16>() * (1 / TURN);
    w.near = t.get<s16>() * (1 / FORCE);
}
// Two of the same player, one after the other, as one: what was pressed in the first is still seen
void merge(In &to, const In &before) {
    to.pad.buttons |= before.pad.buttons, to.pad.l = std::max(to.pad.l, before.pad.l), to.pad.r = std::max(to.pad.r, before.pad.r);
    to.wii.buttons |= before.wii.buttons, to.wii.classic |= before.wii.classic, to.wii.c |= before.wii.c, to.wii.z |= before.wii.z;
}

// ---- files, whole, by parts (gbx::pack makes runs of zeros short: a card's empty places are ones, so they're turned)
std::vector<u8> read_file(const std::string &path) {
    std::vector<u8> v;
    if (FILE *f = fopen(path.c_str(), "rb")) {
        fseek(f, 0, SEEK_END), v.resize(std::clamp(ftell(f), 0l, 64l << 20)), rewind(f);
        v.resize(fread(v.data(), 1, v.size(), f)), fclose(f);
    }
    return v;
}
const char *const k_files[] = {"card-a.raw", "card-b.raw", "wii.nand"};

u64 mix(u64 h, u64 v) { return h = (h ^ v) * 0xFF51AFD7ED558CCDull, h ^ h >> 32; }
u32 short_of(u64 h) { return (u32)(h ^ h >> 32); }

struct Real final : Together {
    const Game game;
    std::string me;
    Net net;
    // ---- shared by the program's thread and the link's: under `mutex`
    std::mutex mutex;
    std::condition_variable came;
    std::atomic<State> state = OFF;
    What is = ALIKE;
    std::atomic<Way> by = WIRELESS;
    bool hosting = false, equal = true, quit = false;
    int host_peer = -1;
    u32 mine = 1;                        // players here
    struct Held { u32 ran; std::vector<In> in; };
    struct Sum { u32 field, cpu, memory; };
    struct Guest {
        std::string name;
        u32 first = 0, count = 1, ran = 0;
        bool in = false, stopped = false;
        std::deque<Held> held;           // came, and not yet used
        std::vector<In> last;
        std::deque<Sum> claims;          // what it says it saw, to be looked at when this console gets there
        u32 spare = 99, watched = 0;     // the fewest that were left after taking one, lately
        double late = 2, trip = 0;       // fields between its hand and the game, more or less
    };
    std::map<int, Guest> guests;         // by the link's numbers, in the order they came
    std::vector<Console> consoles;       // as the room's console tells them
    std::vector<Net::Room> found;
    std::string words, stopper;
    Setup now;
    std::map<std::string, std::vector<u8>> files;
    size_t to_come = 0, whole = 0;
    // ---- the game
    struct Field { u32 number; In in[4]; std::vector<u32> peeks; u8 delay; double at; };
    std::deque<Field> fields;            // a guest's, to run
    Field field_now{};
    std::vector<In> own;                 // what's held here
    u32 own_first = 0;                   // from which player on
    std::deque<std::vector<In>> own_late;
    double field_took = 0, waited_all = 0;
    u32 waits = 0, left_out = 0;
    u8 sensing = 0;  // which remotes' Motion Plus is being used
    u32 late = 0, calm = 0;  // late: how many fields the room's console holds its own hand back
    std::atomic<u32> told_delay = 0;
    std::vector<u32> agreed, seen_here;  // pixels read back: those all are given, and this field's, of the room's console
    u32 asked = 0;                       // of them, in this field
    Sum sums[128]{};
    double spare = 1;                    // the least time a field's word waited to be used, lately
    u32 watched = 0;
    bool behind = false;
    std::deque<std::vector<u8>> frames_in;
    std::atomic<bool> any_in = false;
    // ---- for the menus: under `small`, which is never held long
    std::mutex small;
    Seen shown;
    std::string shown_words;
    std::deque<std::function<void()>> todo;
    std::thread thread;                  // (the last)

    Real(const Game &g, const std::string &name) : game(g), me(name) { thread = std::thread([this] { run(); }); }
    ~Real() override {
        { std::lock_guard l(small); quit = true; }
        thread.join();
    }

    // This console's first user, known once the link is open
    void name_me() {
#ifdef __SWITCH__
        if (me.empty()) {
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
        }
#endif
        if (me.empty()) me = "Toronja";
    }
    // ---- the link's thread
    void run() {
        plat_link_starts(true);
        double looked = 0;
        for (;;) {
            std::deque<std::function<void()>> now;
            {
                std::lock_guard l(small);
                if (quit) break;
                now.swap(todo);
            }
            {
                std::lock_guard l(mutex);
                for (const auto &f : now) f();
                if (net.is_open()) step(looked);
            }
            came.notify_all();
            if (net.is_open()) net.wait(state == PLAYING ? 3 : 10);  // (it touches nothing of the rest)
            else std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        std::lock_guard l(mutex);
        net.close();
    }
    void later(std::function<void()> f) { std::lock_guard l(small); todo.push_back(std::move(f)); }
    void step(double &looked) {
        net.poll();
        for (Net::Msg m; net.next(m);) hosting ? from_guest(m) : from_host(m);
        if (hosting) {
            for (auto it = guests.begin(); it != guests.end();) {
                if (net.alive(it->first)) { it->second.trip = net.round_trip(it->first), ++it; continue; }
                const Guest g = std::move(it->second);
                it = guests.erase(it);
                if (g.in) say(g.name + " isn't here any more."), room_changed();
                if (g.stopped && stopper == g.name) tell_stopped("", -1);
            }
        } else if (host_peer >= 0 && !net.alive(host_peer)) {
            const std::string who = consoles.empty() ? "The other console" : consoles[0].name;
            host_peer = -1;
            if (state == PLAYING || state == READY) state = ALONE, say(who + " left: your game goes on by itself.");
            else if (state != LOOKING) back_to_looking(words.empty() ? who + (state == BUSY ? " doesn't answer." : " closed the room.") : "");
        }
        if (state == LOOKING && net_seconds() - looked > 0.25) looked = net_seconds(), found = net.rooms();
        show();
        net.poll();  // (what was answered goes now)
    }
    void show() {
        std::lock_guard l(small);
        shown.state = state, shown.host = hosting, shown.what = is, shown.got = whole ? 100 * (whole - std::min(whole, to_come)) / whole : 0, shown.rooms.clear(), shown.consoles = consoles;
        if (state == LOOKING) for (const Net::Room &r : found) {
            const bool ours = r.kind == ROOM_ALIKE || r.kind == ROOM_CABLE;
            if (ours) shown.rooms.push_back({r.name, r.what, r.players, r.extra == (u32)game.key || (r.kind == ROOM_CABLE && !game.wii), r.busy, r.kind == ROOM_CABLE ? CABLE : ALIKE});
        }
        if (!words.empty()) shown_words = std::exchange(words, {});
    }
    void say(const std::string &w) { LOG("[together] %s\n", w.c_str()), words = w; }
    void back_to_looking(const std::string &why) {
        if (!why.empty()) say(why);
        net.alone(), hosting = false, host_peer = -1, guests.clear(), consoles.clear(), files.clear(), to_come = 0, found.clear(), state = LOOKING;
    }

    // ---- the menus
    void open(Way w) override {
        by = w;
        later([this, w] {
            back_to_looking("");
            state = BUSY, show();
            state = net.open(w == WIRELESS ? Net::WIRELESS : Net::NETWORK) ? LOOKING : OFF;
            net.patience = 8;
            if (state != OFF) name_me();
            if (const char *const t = localplay::began_words(); state == OFF) say(w == WIRELESS && *t ? t : "There's no network here."), show();
        });
    }
    u32 most() const { return is == CABLE ? 8 : 4; }
    Net::Room room() const {
        Net::Room r;
        u32 n = mine;
        for (const auto &[k, g] : guests) if (g.in) n += g.count;
        r.name = me, r.what = game.title, r.kind = is == CABLE ? ROOM_CABLE : ROOM_ALIKE, r.players = n, r.most = most(), r.extra = (u32)game.key, r.busy = state != ROOM;
        return r;
    }
    void make(What w) override {
        later([this, w] {
            if (state != LOOKING) return;
            is = w, state = BUSY, show();
            if (!net.host(room())) return say("The room couldn't be made. Is flight mode on?"), void(state = LOOKING);
            hosting = true, state = ROOM, room_changed();
        });
    }
    void go(u32 n) override {
        later([this, n] {
            if (state != LOOKING) return;
            std::vector<Net::Room> v;
            for (const Net::Room &r : found) if (r.kind == ROOM_ALIKE || r.kind == ROOM_CABLE) v.push_back(r);
            if (n >= v.size()) return;
            state = BUSY, consoles = {{v[n].name, 0, 1, true}}, show();
            if ((host_peer = net.join(v[n])) < 0) return back_to_looking("It wasn't possible to go to " + v[n].name + "'s room.");
            is = v[n].kind == ROOM_CABLE ? CABLE : ALIKE;
            Put p;
            p << VERSION << game.key << (u8)mine;
            net.send(host_peer, M_HELLO, p.str(k_build).str(me).v);
        });
    }
    void leave() override { later([this] { if (state == ROOM || state == BUSY || state == GETTING) back_to_looking(""); }); }
    void players(u32 n) override {
        later([this, n] {
            mine = std::clamp(n, 1u, 4u);
            if (hosting && state == ROOM) room_changed();
            else if (host_peer >= 0) net.send(host_peer, M_COUNT, Put{}.operator<<((u8)mine).v);
        });
    }
    void fair(bool on) override { later([this, on] { equal = on; }); }
    Seen seen() override { std::lock_guard l(small); return shown; }
    std::string said() override { std::lock_guard l(small); return std::exchange(shown_words, {}); }
    What what() override { return is; }
    Way way() override { return by; }
    Setup setup() override { std::lock_guard l(mutex); return now; }
    std::string saves() override { return hosting || is == CABLE ? game.saves : game.saves + "/others"; }

    // The room's console: who has which controllers, told to all. Those who don't fit any more are told so
    void room_changed() {
        consoles.clear(), consoles.push_back({me, 0, mine, true, true});
        u32 next = mine;
        for (auto &[n, g] : guests) if (g.in) {
            if (is == ALIKE && state == ROOM) {
                if (next + g.count > 4) { no(n, "There are only four controllers."), g.in = false; continue; }
                g.first = next, next += g.count;
            }
            consoles.push_back({g.name, g.first, g.count, false, false, g.trip});
        }
        for (auto &[n, g] : guests) if (g.in) {
            Put p;
            p << (u8)consoles.size();
            for (size_t k = 0; k < consoles.size(); k++) p.str(consoles[k].name) << (u8)consoles[k].first << (u8)consoles[k].count;
            size_t at = 1;
            for (const auto &[other, o] : guests) { if (other == n) break; at += o.in; }
            net.send(n, M_ROOM, (p << (u8)at).v);
        }
        if (state == ROOM) net.update(room());
    }
    void no(int n, const std::string &why) { net.send(n, M_NO, Put{}.str(why).v); }
    void from_guest(const Net::Msg &m) {
        Take t(m.d);
        const auto it = guests.find(m.from);
        if (m.type == M_HELLO) {
            const u32 version = t.get<u32>();
            const u64 key = t.get<u64>();
            Guest g;
            g.count = std::clamp<u32>(t.get<u8>(), 1, 4);
            const std::string build = t.str();
            g.name = t.str(), g.trip = net.round_trip(m.from);
            if (!t.ok) return net.drop(m.from);
            u32 all = mine;
            for (const auto &[n, o] : guests) all += o.in ? o.count : 0;
            if (version != VERSION || (is == ALIKE && build != k_build)) return no(m.from, me + " has another version of this program: copy the same one to both consoles.");
            if (key != game.key && is == ALIKE) return no(m.from, me + " has another disc of this game: it has to be the same one, region and all.");
            if (state != ROOM) return no(m.from, me + " is already playing.");
            if (is == ALIKE && all + g.count > 4) return no(m.from, "There's no room for more players.");
            g.in = true, say(g.name + " is here."), guests[m.from] = std::move(g);
            return room_changed();
        }
        if (it == guests.end() || !it->second.in) return;
        Guest &g = it->second;
        switch (m.type) {
            case M_COUNT: if (state == ROOM) g.count = std::clamp<u32>(t.get<u8>(), 1, 4), room_changed(); break;
            case M_STOPPED: g.stopped = t.get<u8>(), tell_stopped(g.stopped ? g.name : "", m.from); break;
            case M_HELD: {
                Held h;
                h.ran = t.get<u32>();
                const u32 cpu = t.get<u32>(), memory = t.get<u32>();
                h.in.resize(g.count);
                for (In &i : h.in) read(t, i);
                if (!t.ok) break;
                g.ran = std::max(g.ran, h.ran);
                g.claims.push_back({h.ran, cpu, memory}), g.held.push_back(std::move(h));
                look(m.from, g);
                break;
            }
            case M_FRAME: {
                for (const auto &[n, o] : guests) if (n != m.from && o.in) net.send(n, M_FRAME, m.d);
                came_in(m.d);
                break;
            }
        }
    }
    // Does a guest still see what's seen here? One that doesn't can't be helped: it goes on by itself
    void look(int n, Guest &g) {
        for (; g.in && !g.claims.empty(); g.claims.pop_front()) {
            const Sum c = g.claims.front(), &s = sums[c.field % 128];
            if ((s32)(c.field - s.field) > 0) return;  // (not there yet)
            if (c.field != s.field || (s.cpu == c.cpu && s.memory == c.memory)) continue;
            LOG("[together] field %u: %s's isn't this one: %08x %08x there, %08x %08x here\n", c.field, g.name.c_str(), c.cpu, c.memory, s.cpu, s.memory);
            net.send(n, M_OUT, (Put{} << c.field).v), g.in = false, room_changed();
            say(g.name + "'s console didn't see the same game any more, and goes on alone.");
        }
    }
    void came_in(const std::vector<u8> &f) { if (frames_in.size() < 512) frames_in.push_back(f), any_in = true; }
    void tell_stopped(const std::string &who, int but) {
        stopper = who;
        for (const auto &[n, o] : guests) if (n != but && o.in) net.send(n, M_STOPPED, Put{}.str(who).v);
    }
    void from_host(const Net::Msg &m) {
        if (m.from != host_peer) return;
        Take t(m.d);
        switch (m.type) {
            case M_NO: back_to_looking(t.str()); break;
            case M_ROOM: {
                std::vector<Console> v(t.get<u8>());
                for (Console &c : v) c.name = t.str(), c.first = t.get<u8>(), c.count = t.get<u8>();
                const u32 at = t.get<u8>();
                if (!t.ok || v.empty() || at >= v.size()) break;
                v[0].host = v[at].me = true, consoles = std::move(v);
                if (state == BUSY) state = ROOM;
                break;
            }
            case M_START: {
                now.clock = t.get<s64>(), now.wide = t.get<u8>(), now.widen = t.get<u8>(), now.language = std::min<u32>(t.get<u8>(), language::COUNT - 1), equal = t.get<u8>();
                to_come = whole = t.get<u32>(), files.clear();
                state = to_come ? GETTING : got_all();
                break;
            }
            case M_FILE: {
                const std::string name = t.str();
                const u32 size = t.get<u32>(), at = t.get<u32>(), n = t.get<u32>();
                const u8 turned = t.get<u8>();
                std::vector<u8> part;
                if (!t.ok || size > 64u << 20 || at > size || n > size - at || !gbx::unpack(t.p, t.end - t.p, part) || part.size() != n) break;
                std::vector<u8> &f = files[name];
                f.resize(size);
                for (u32 k = 0; k < n; k++) f[at + k] = part[k] ^ turned;
                to_come -= std::min<size_t>(to_come, n);
                if (!to_come && state == GETTING) state = got_all();
                break;
            }
            case M_FIELD: {
                Field f;
                f.number = t.get<u32>(), f.delay = t.get<u8>(), f.at = net_seconds();
                for (In &i : f.in) read(t, i);
                f.peeks.resize(std::min<u32>(t.get<u16>(), MOST_PEEKS));
                for (u32 &v : f.peeks) v = t.get<u32>();
                if (t.ok) fields.push_back(std::move(f));
                break;
            }
            case M_STOPPED: stopper = t.str(); break;
            case M_OUT:
                LOG("[together] field %u wasn't the same here\n", t.get<u32>());
                say("This console didn't see the same game any more: yours goes on alone."), state = ALONE;
                break;
            case M_FRAME: came_in(m.d); break;
        }
    }

    // ---- it begins
    void start(const Setup &s) override {
        later([this, s] {
            if (state != ROOM || !hosting) return;
            now = s, state = BUSY, show();
            std::map<std::string, std::vector<u8>> all;
            u32 size = 0;
            if (is == ALIKE && game.kept) all = game.kept();
            else if (is == ALIKE) for (const char *n : k_files) all[n] = read_file(game.saves + "/" + n);
            std::erase_if(all, [](const auto &f) { return f.second.empty(); });
            for (const auto &[name, f] : all) size += f.size();
            for (const auto &[n, g] : guests) if (g.in) net.send(n, M_START, (Put{} << s.clock << (u8)s.wide << (u8)s.widen << (u8)s.language << (u8)equal << size).v);
            for (const auto &[name, f] : all) {
                const u8 turned = name[0] == 'c' ? 0xFF : 0;
                for (u32 at = 0; at < f.size(); at += PART) {
                    const u32 n = std::min<size_t>(PART, f.size() - at);
                    std::vector<u8> part(f.begin() + at, f.begin() + at + n);
                    for (u8 &b : part) b ^= turned;
                    Put p;
                    p.str(name) << (u32)f.size() << at << n << turned;
                    const std::vector<u8> small = gbx::pack(part);
                    p.v.insert(p.v.end(), small.begin(), small.end());
                    for (const auto &[to, g] : guests) if (g.in) net.send(to, M_FILE, p.v);
                }
            }
            LOG("[together] %zu consoles begin; %u bytes of what's saved were sent\n", consoles.size(), size);
            state = READY, net.update(room());  // (who comes now is told that it began)
        });
    }
    // A guest has all it needs: the room's saves go to a folder of their own, where only they are
    State got_all() {
        if (is == ALIKE) {
            const std::string to = saves();
            mkdir(game.saves.c_str(), 0777), mkdir(to.c_str(), 0777);
            for (const char *n : k_files) {
                remove((to + "/" + n).c_str());
                const auto it = files.find(n);
                if (it == files.end()) continue;
                FILE *f = fopen((to + "/" + n).c_str(), "wb");
                const bool ok = f && fwrite(it->second.data(), 1, it->second.size(), f) == it->second.size();
                if (f) fclose(f);
                if (!ok) return back_to_looking("What the room has saved couldn't be written on the card."), LOOKING;
            }
        }
        files.clear();
        return READY;
    }

    // ---- the game, on the program's thread
    // Until `ready`, or until all is over. Others are told that this one is still here by the link's thread
    template <class F> void wait(std::unique_lock<std::mutex> &l, System &s, F ready, const std::function<std::string()> &whom) {
        const double t0 = net_seconds();
        while (!ready() && state == PLAYING && !s.quit) {
            came.wait_for(l, std::chrono::milliseconds(4));
            if (net_seconds() - t0 < 0.5 || !waiting) continue;
            const std::string what = !stopper.empty() ? stopper + " has a menu open." : "Waiting for " + whom() + "...";
            l.unlock();
            const bool stays = waiting(what);
            l.lock();
            if (!stays) s.quit = true;
        }
        const double took = net_seconds() - t0;
        waited += took;
        if (took > 0.0005) waits++, waited_all += took;
    }
    // What two consoles that see the same have alike: the processor, and a part of the memory, another one each field
    Sum sum(System &s) {
        u64 h = 1, m = 1;
        const Cpu &c = s.cpu;
        for (u32 v : c.gpr) h = mix(h, v);
        for (const auto &f : c.fpr) { u64 v[2]; memcpy(v, f, 16), h = mix(mix(h, v[0]), v[1]); }
        h = mix(mix(mix(mix(h, c.lr), c.ctr), c.pc), s.time()), h = mix(h, cr_pack(c)), h = mix(h, c.msr);
        // (what's on its way from the disc, or is being mixed, is there sooner on some consoles)
        if (s.settled()) {
            const auto part = [&](u32 from, u32 size, u32 parts) {
                const u32 n = size / parts;
                const u8 *p = s.mem + from + s.frames % parts * n;
                u64 a = 1, b = 2, x, y;
                for (const u8 *const end = p + n; p < end; p += 16) memcpy(&x, p, 8), memcpy(&y, p + 8, 8), a = (a ^ x) * 0x9E3779B97F4A7C15ull, b = (b + y) * 0xC2B2AE3D27D4EB4Full, a ^= a >> 29;
                m = mix(mix(m, a), b);
            };
            part(0, 24 << 20, 128);
            if (s.wii) part(0x10000000, 64 << 20, 512);
        }
        return {s.frames, short_of(h), short_of(m)};
    }
    void field(System &s) override {
        const double began = net_seconds();
        std::unique_lock l(mutex);
        if (is == CABLE || state == ALONE || state < READY) return;
        if (state == READY) {
            state = PLAYING, own_late.clear();
            for (const Console &c : consoles) if (c.me) {
                own.assign(c.count, {}), own_first = c.first;
                say(c.count == 1 ? "You are player " + std::to_string(c.first + 1) + "." : "You are players " + std::to_string(c.first + 1) + (c.count == 2 ? " and " : " to ") + std::to_string(c.first + c.count) + ".");
            }
            for (auto &[n, g] : guests) g.last.assign(g.count, {});
        }
        const Sum is_now = sums[s.frames % 128] = sum(s);
        for (u32 k = 0; k < own.size(); k++) if (held) own[k].pad = {}, held(k, own[k].pad);
        hosting ? as_host(l, s) : as_guest(l, s, is_now);
        if (state != PLAYING) return;
        if (!field_now.peeks.empty()) agreed = field_now.peeks;
        asked = 0, field_took = std::max(field_took, net_seconds() - began);
    }
    void as_host(std::unique_lock<std::mutex> &l, System &s) {
        Field f{};
        f.number = s.frames, f.at = net_seconds(), f.peeks = std::exchange(seen_here, {});
        // Guests that are far behind are waited for
        const auto slow = [&]() -> const Guest * {
            for (const auto &[n, g] : guests) if (g.in && (s32)(s.frames - g.ran) > (s32)(FAR + std::min(20.0, std::ceil(g.trip / FIELD)))) return &g;
            return nullptr;
        };
        wait(l, s, [&] { return !slow(); }, [&] { const Guest *g = slow(); return g ? g->name : std::string(); });
        for (auto &[n, g] : guests) look(n, g);
        // its own hand, as late as theirs if it's to be fair
        own_late.push_back(own);
        double most = 0;
        for (const auto &[n, g] : guests) if (g.in) most = std::max(most, g.late);
        calm = std::abs(most - late) > 0.7 ? calm + 1 : 0;
        if (calm > 45) late = std::clamp(std::lround(most), 0l, 12l), calm = 0;
        if (!equal || !most) late = 0;
        std::vector<In> give = own_late.front();  // (later than before: the same one again. Sooner: two as one)
        if (own_late.size() > late) own_late.pop_front();
        for (; own_late.size() > late; own_late.pop_front()) {
            for (u32 k = 0; k < own.size(); k++) merge(own_late.front()[k], give[k]);
            give = own_late.front();
        }
        for (u32 k = 0; k < own.size() && k < 4; k++) f.in[k] = give[k];
        // and each guest's: the next that came. Were there more of them, or one always left over, one is made of two
        for (auto &[n, g] : guests) if (g.in) {
            if (!g.held.empty()) {
                Held h = std::move(g.held.front());
                g.held.pop_front();
                g.spare = std::min<u32>(g.spare, g.held.size());
                const bool sooner = ++g.watched >= 60 && g.spare;
                if (g.watched >= 60) g.watched = 0, g.spare = 99;
                for (bool one = sooner; g.held.size() > 1 || (one && !g.held.empty()); one = false) {
                    for (u32 k = 0; k < g.count; k++) merge(g.held.front().in[k], h.in[k]);
                    h = std::move(g.held.front()), g.held.pop_front();
                }
                g.last = std::move(h.in), g.late += ((double)(s.frames - h.ran) - g.late) / 32;
            }
            for (u32 k = 0; k < g.count && g.first + k < 4; k++) f.in[g.first + k] = g.last[k];
        }
        f.delay = std::clamp(std::lround(most), 0l, 255l), told_delay = f.delay;
        Put p;
        p << f.number << f.delay;
        for (const In &i : f.in) write(p, i);
        p << (u16)f.peeks.size();
        for (u32 v : f.peeks) p << v;
        for (const auto &[n, g] : guests) if (g.in) net.send(n, M_FIELD, p.v);
        net.poll();
        // (as they will read it, to the last bit)
        Take t(p.v);
        t.get<u32>(), t.get<u8>();
        for (In &i : f.in) read(t, i);
        field_now = std::move(f);
    }
    void as_guest(std::unique_lock<std::mutex> &l, System &s, const Sum &sum) {
        Put p;
        p << s.frames << sum.cpu << sum.memory;
        for (const In &i : own) write(p, i);
        net.send(host_peer, M_HELD, p.v), net.poll();
        wait(l, s, [&] { return !fields.empty(); }, [&] { return consoles.empty() ? std::string("the other console") : consoles[0].name; });
        if (state != PLAYING || fields.empty()) return;
        field_now = std::move(fields.front()), fields.pop_front();
        if (field_now.number != s.frames) return say("The game's fields got lost."), LOG("[together] %u came for %u\n", field_now.number, s.frames), void(state = ALONE);
        told_delay = field_now.delay;
        // How early was its word? If all of a while's could have been used a picture sooner, one is left out
        spare = std::min(spare, net_seconds() - field_now.at);
        if (fields.size() >= 4) behind = true;
        else if (fields.size() < 2) behind = false;
        if (++watched < 120) return;
        if (spare > 1.4 * FIELD) behind = true;
        spare = 1, watched = 0;
    }
    bool hurry() override { return state == PLAYING && behind ? left_out++, true : false; }
    std::string log() override {
        std::lock_guard l(mutex);
        if (state != PLAYING) return "alone";
        char t[200];
        double trip = host_peer >= 0 ? net.round_trip(host_peer) : 0;
        for (const auto &[n, g] : guests) trip = std::max(trip, g.trip);
        snprintf(t, sizeof t, "%zu consoles, %.1f ms there and back; waited %u times, %.1f ms in all, %.1f at most; %u fields late, %zu words waiting, %u pictures left out", consoles.size(), trip * 1000, waits, waited_all * 1000,
                 field_took * 1000, told_delay.load(), fields.size(), left_out);
        return waits = left_out = 0, waited_all = field_took = 0, t;
    }
    u32 delay() const override { return told_delay; }
    int here(u32 port) const override { return is != ALIKE || state != PLAYING ? (int)port : port >= own_first && port < own_first + own.size() ? (int)(port - own_first) : -1; }
    bool pad(u32 port, Pad &p) override { return state == PLAYING && is == ALIKE && (p = field_now.in[port & 3].pad, true); }
    bool remote(u32 n, WiiPad &p) override {
        if (state == ALONE || is == CABLE) return false;
        sensing = (sensing & ~(1 << (n & 3))) | p.sensing << (n & 3);
        if (!n && held_remote) for (u32 k = 0; k < own.size(); k++) own[k].wii = {}, own[k].wii.sensing = sensing, held_remote(k, own[k].wii);
        return p = field_now.in[n & 3].wii, true;
    }
    u32 peek(System &s, u32 at) override {
        const bool depth = at >> 22 & 1;
        if (state != PLAYING || is == CABLE) return s.gx_now().peek(at);
        if (hosting && seen_here.size() < MOST_PEEKS) seen_here.push_back(s.gx_now().peek(at));
        // The same one of the last field that had any, as the room's console saw it
        const u32 k = asked++;
        return agreed.empty() ? depth ? 0xFFFFFF : 0 : agreed[std::min<size_t>(k, agreed.size() - 1)];
    }
    void stopped(bool on) override {
        std::lock_guard l(mutex);
        if (state != PLAYING) return;
        if (hosting) tell_stopped(on ? me : "", -1), stopper.clear();
        else net.send(host_peer, M_STOPPED, (Put{} << (u8)on).v);
        net.poll();
    }

    // ---- the cable: the room's console passes them on
    u32 number() override {
        std::lock_guard l(mutex);
        for (u32 k = 0; k < consoles.size(); k++) if (consoles[k].me) return k + 1;
        return 1;
    }
    void send(const u8 *p, u32 n) override {
        std::lock_guard l(mutex);
        if (hosting) { for (const auto &[k, g] : guests) if (g.in && net.waiting(k) < 256 << 10) net.send(k, M_FRAME, p, n); }
        else if (host_peer >= 0 && net.waiting(host_peer) < 256 << 10) net.send(host_peer, M_FRAME, p, n);
        net.poll();
    }
    bool take(std::vector<u8> &f) override {
        if (!any_in) return false;
        std::lock_guard l(mutex);
        if (frames_in.empty()) return false;
        return f = std::move(frames_in.front()), frames_in.pop_front(), any_in = !frames_in.empty(), true;
    }
};
}  // namespace
const bool k_together = true;
Together *new_together(const Together::Game &g, const std::string &name) { return new Real(g, name); }
bool together_by_itself(Together &t, u32 others, Together::Way way, const Together::Setup &s, const std::function<bool(const std::string &)> &tell, Together::What what) {
    t.open(way);
    for (bool asked = false, began = false;; std::this_thread::sleep_for(std::chrono::milliseconds(20))) {
        const Together::Seen now = t.seen();
        if (!tell(t.said())) return false;
        if (now.state == Together::READY) return true;
        if (now.state == Together::LOOKING && !asked) {
            if (others) t.make(what), asked = true;
            else for (u32 k = 0; k < now.rooms.size() && !asked; k++) if (now.rooms[k].fits) t.go(k), asked = true;
        }
        if (now.state == Together::BUSY || now.state == Together::ROOM) asked = false;
        if (now.state == Together::ROOM && now.host && now.consoles.size() == others + 1 && !began) t.start(s), began = true;
    }
}
#else
const bool k_together = false;
Together *new_together(const Together::Game &, const std::string &) { return nullptr; }
bool together_by_itself(Together &, u32, Together::Way, const Together::Setup &, const std::function<bool(const std::string &)> &, Together::What) { return false; }
#endif
