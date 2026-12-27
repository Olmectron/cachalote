// Toronja Loader's Game Boy Advance, in the builds that have it: GBA=<its source>. Those of players on other consoles (port/gba/joyport.h
// there), and those this console runs itself.
#ifdef TORONJA_GBA
#include <cable.h>
#include <game.h>
#include <joyport.h>
#include <localplay.h>
#include <rec.h>

#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdarg>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include "../version.h"
#include "joy.h"

void gbx::log(const char *f, ...) {
    char t[512];
    va_list a;
    va_start(a, f), vsnprintf(t, sizeof t, f, a), va_end(a);
    const size_t n = strlen(t);
    LOG("[gba] %s%s", t, n && t[n - 1] == '\n' ? "" : "\n");
}

namespace {
#ifdef __SWITCH2__
constexpr bool k_several = false;  // (the code they make is seen by one core only)
#else
constexpr bool k_several = true;
#endif
#ifdef __SWITCH__
constexpr const char *HOME = "sdmc:/" FOLDER;     // the players' cartridges: in roms there, or in the card's own roms/gba...
#else
constexpr const char *HOME = "b";                    // (tests/joylink.sh)
#endif
struct GbaLink final : JoyLink {
    gbx::JoyPorts j;
    u32 ports = 0;           // the others'
    int how = 0;
    u64 now = 0, again = 0;
    const char *way = "";    // what the player was last told of it: by which way, or that it can't be
    std::string words;
    // ---- one of this console's own: its time goes with the program's
    struct Own {
        gbx::Machine m;
        std::string path, save;
        u64 zero = 0, at = 0;
        u32 held = 0, rest = 0;
        bool on = false;
        std::mutex busy;  // whoever runs it, or looks at it
    } own[4];
    // Several are more than a thread has time for, and the program waits: a second one takes them from the last on, as this one goes from the
    // first. (Each is a machine of its own. Once a field is over all of them are there, and that thread has nothing to do.)
    std::atomic<u64> goal = 0;
    std::mutex mutex;
    std::condition_variable wake;
    std::thread helper;
    u32 asked = 0;
    bool over = false;
    void help() {
        plat_joy_starts();
        for (u32 seen = 0;;) {
            { std::unique_lock l(mutex); wake.wait(l, [&] { return over || asked != seen; }); if (over) return; seen = asked; }
            for (u32 k = 4; k--;) if (std::unique_lock l(own[k].busy, std::try_to_lock); l && own[k].on) to(own[k], goal);
        }
    }
    void ahead(u64 t) {  // they're all to get to there
        if (!helper.joinable()) return;
        goal = t;
        { std::lock_guard l(mutex); asked++; }
        wake.notify_one();
    }

    ~GbaLink() override {
        if (helper.joinable()) { { std::lock_guard l(mutex); over = true; } wake.notify_one(), helper.join(); }
        for (Own &o : own) out(o);
        j.close(), gbx::code_quit();  // (memory for code that isn't given back stays locked for the next program in this process)
    }
    void plan(const JoyPlan &p) override {
        for (u32 k = 0; k < 4; k++) {
            Own &o = own[k];
            const bool on = p.port[k] == JoyPlan::HERE;
            if (on == o.on && (!on || p.cartridge[k] == o.path)) continue;
            std::lock_guard l(o.busy);
            out(o);
            if (on) in(o, p.cartridge[k], k);
        }
        if (k_several && !helper.joinable() && std::count_if(own, own + 4, [](const Own &o) { return o.on; }) > 1) helper = std::thread([this] { help(); });
        const u32 others = p.mask(JoyPlan::AWAY);
        const int by = p.wireless ? gbx::JOY_WIRELESS : gbx::JOY_NETWORK;
        if (others == ports && by == how) return;
        j.close(), ports = others, how = by, again = 0, way = "";
    }
    void in(Own &o, const std::string &path, u32 k) {
        std::string why;
        o.path = path, o.save.clear();
        const auto c = path.empty() ? gbx::cartridge_none() : gbx::cartridge_open(path, &why);
        std::vector<u8> save;
        if (c && !path.empty()) {
            const std::string folder = std::string(HOME) + "/saves/gba", name = "/" + gbx::Game::short_name(path), file = name + ".sav";
            mkdir((std::string(HOME) + "/saves").c_str(), 0777), mkdir(folder.c_str(), 0777);
            // (several with the same game: each its own)
            o.save = folder + file;
            for (u32 n = 2; std::any_of(own, own + 4, [&](const Own &x) { return &x != &o && x.save == o.save; }); n++) o.save = folder + name + " (" + std::to_string(n) + ").sav";
            save = gbx::file_read(o.save);
            // (the first time, a copy of the one it has with Toronja Loader, or beside the game)
            if (save.empty()) save = gbx::file_read("sdmc:/3ds-nx/saves/gba" + file, 0x20000 + 64);
            if (save.empty()) save = gbx::file_read(path.substr(0, path.rfind('.')) + ".sav", 0x20000 + 64);
        }
        if (!c || !c->advance || !o.m.start(c, save, true, "", &why)) {
            words = "Port " + std::to_string(k + 1) + ": " + (why.empty() ? c ? "it isn't a Game Boy Advance game." : "there isn't enough memory." : why);
            if (path.empty()) return;
            return in(o, "", k), o.path = path, void();  // (without it, then)
        }
        o.zero = gbx::gba_now(*o.m.a) - now, o.at = now, o.on = true, o.rest = 0;
    }
    void out(Own &o) {
        if (o.on) keep(o, true), o.m.stop();
        o.on = false, o.path.clear(), o.save.clear();
    }
    void keep(Own &o, bool at_once) {  // what its cartridge remembers, when it hasn't changed for a moment
        gbx::Gba &g = *o.m.a;
        if (!g.save_dirty || o.save.empty() || (!at_once && g.save_quiet < 40)) return;
        g.save_dirty = false;
        const std::vector<u8> v = gbx::gba_save_get(g);
        if (!v.empty() && !gbx::file_write(o.save, {{v.data(), v.size()}})) LOG("[gba] %s can't be written\n", o.save.c_str());
    }
    void to(Own &o, u64 t) { if (t > o.at) gbx::gba_run_to(*o.m.a, o.zero + t), o.at = t; }

    void field(u64 t) override {
        now = t, ahead(t);
        for (Own &o : own) if (o.on) { std::lock_guard l(o.busy); to(o, t), gbx::gba_keys(*o.m.a, o.held), keep(o, false); }
        if (!ports) return;
        if (!j.is_open()) {  // (there may be no network yet)
            if (t < again) return;
            again = t + (5u << 24);
            const bool open = j.open("Toronja", how, ports, HOME);
            if (const char *const w = localplay::began_words(); strcmp(w, way)) words = way = w;
            if (!open) return;
        }
        j.field(t);
    }
    void run(int port, u64 t) override {
        now = std::max(now, t);
        Own &o = own[port];
        if (!o.on) return j.run(port, t);
        if (goal < t) ahead(t);
        std::lock_guard l(o.busy);
        to(o, t);
    }
    bool there(int port) override { return own[port].on || (j.is_open() && j.there(port)); }
    int command(int port, u64 t, const u8 *out, int out_n, u8 *in) override {
        now = std::max(now, t);
        Own &o = own[port];
        if (!o.on) return j.command(port, t, out, out_n, in);
        ahead(t);  // (the others are asked right after)
        std::lock_guard l(o.busy);
        return to(o, t), gbx::joy_command(*o.m.a, out, out_n, in);
    }
    std::string said() override { return words.empty() ? j.said() : std::exchange(words, {}); }
    void keys(int port, u32 held) override { own[port].held = held; }
    const u32 *picture(int port) override { return own[port].on ? gbx::gba_picture(*own[port].m.a) : nullptr; }
    int sound(int port, s16 *to, int most) override { return own[port].on ? gbx::gba_audio(*own[port].m.a, to, most) : 0; }
};
}  // namespace
const bool k_gba = true;
JoyLink *new_gba_link() { return new GbaLink; }
#endif
