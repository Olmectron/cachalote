// A game's settings: where they're kept (input/options.h), and their screen, which settings.cpp says what it has and does (host.h)
#include "../version.h"
#include "canvas.h"
#include "cartridges.h"
#include "host.h"
#include "settings.h"

using namespace controls;
using namespace ui;
static constexpr const char *k_corner = "Cachalote " VERSION;
std::string short_name(const std::string &path) {
    std::string f = path.substr(path.rfind('/') + 1);  // (npos + 1: all)
    if (f.size() > 6 && !strcasecmp(f.c_str() + f.size() - 6, ".part0")) f.resize(f.size() - 6);
    return f;
}
std::string settings_file(const FrontHost &h, const std::string &path) { return h.home + "/settings/" + short_name(path) + ".txt"; }
static std::string for_all(const FrontHost &host, bool cafe) { return host.home + (cafe ? "/settings/all-wiiu.txt" : "/settings/all.txt"); }
Options options_of(const FrontHost &host, const std::string &path, bool cafe) {
    Options o;
    if (!o.load(settings_file(host, path))) o.load(for_all(host, cafe));
    return o;
}
int show_settings(const FrontHost &host, Options &o, const std::string &path, bool wii, bool playing, const std::string &title, const std::function<void(const u32 *)> &show, const std::function<bool(bool)> &home, bool cafe, const Began &began) {
    std::vector<u32> px(1280 * 720);
    Canvas c{px.data()};
    Input in;
    const bool docked = host.docked();
    Menu m(o, wii, playing, docked, cafe, began);
    m.alike = host.alike, m.effects = host.effects, m.home = home ? 1 + home(false) : 0;
    std::vector<std::string> folders = {host.home + "/gba", host.home + "/roms/gba", host.home + "/roms", host.root + "/roms/gba", host.root + "/roms", host.root + "/gba", host.root + "/3ds-nx/roms/gba", host.root + "/3ds-nx/roms"};
    if (!wii && k_gba) cartridges::open(folders);
    int left = Menu::STAY;
    g_font = host.font;
    for (bool first = true;; first = false) {
        if (m.changed) {
            m.changed = false;
            ui::Screen s = m.screen();
            s.title = plain_name(title, 34), s.corner = k_corner, s.painted = true, s.bg = S_BG;
            if (playing) c.clear(), c.glass(0, 0, 1280, 720, 0, S_BG, 243);
            else theme::paint(c.px);
            ui::draw(c, s), show(c.px);
        } else show(nullptr);
        u32 held = 0;
        Touch t;
        if (!host.read(held, t)) { left = Menu::LEAVE; break; }
        if (first) in.held = held;
        in.next(held, t);
        const Menu::Asked asked = m.keys(in);
        if (asked == Menu::ARRANGE && host.arrange) host.arrange(), m.changed = true;
        if (asked == Menu::HOME) {
            m.home = 1 + home(true), m.changed = true, in.held = ~0u;
        }
        if (asked == Menu::FOR_ALL) {
            Options all = o;
            for (std::string &c : all.cartridge) c.clear();
            all.save(for_all(host, cafe)), m.changed = true;
        }
        if (const float ms = host.filter_cost ? host.filter_cost() : 0; ms != m.cost) m.cost = ms, m.changed = true;
        if (asked == Menu::CLOSE || asked == Menu::LEAVE || asked == Menu::START || asked == Menu::AGAIN) { left = asked; break; }
    }
    o.save(settings_file(host, path));
    return left;
}
