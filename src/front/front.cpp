#include "front.h"

#include <dirent.h>
#include <sys/stat.h>

#include "../hw/platform.h"
#include "../version.h"
#include "cartridges.h"
#include "settings.h"

using namespace controls;
using namespace ui;
namespace {
constexpr int ROWS = 8;
constexpr const char *k_corner = "Cachalote " VERSION;
std::string size_name(u64 n) {
    char b[32];
    if (n >= 1000000000) snprintf(b, sizeof b, "%.2f GB", n / 1e9);
    else snprintf(b, sizeof b, "%.0f MB", std::max(n / 1e6, 1.0));
    return b;
}
std::string region(char c) { return c == 'E' ? "America" : c == 'J' ? "Japan" : c == 'K' || c == 'Q' || c == 'T' ? "Korea" : c == 'W' ? "Taiwan" : "Europe"; }
std::vector<std::string> wrapped(const std::string &s) {
    std::vector<std::string> v;
    for (size_t p = 0; p <= s.size();) {
        const size_t e = std::min(s.find('\n', p), s.size());
        const auto l = wrap(s.substr(p, e - p).c_str(), 74 * 16);
        if (l.empty()) v.push_back("");
        v.insert(v.end(), l.begin(), l.end()), p = e + 1;
    }
    return v;
}
// "the menus' own" files
std::string theme_file(const FrontHost &h) { return h.home + "/theme.txt"; }
}  // namespace
std::string settings_file(const FrontHost &h, const std::string &path) { return h.home + "/settings/" + short_name(path) + ".txt"; }

Front::Front(const Stage &st, const FrontHost &h) : stage(st), host(h), picture(1280 * 720), c{picture.data()} {
    g_font = host.font, games.home = host.home;
    for (const char *d : {"", "/games", "/settings", "/cache"}) mkdir((host.home + d).c_str(), 0777);
    theme::load(theme_file(host), host.other_theme);
}
Front::~Front() { games.stop(); }

bool Front::next(WiiLayout *behind) {
    stage.show(behind, fresh ? picture.data() : nullptr);
    fresh = false, tapped = -1;
    u32 held = 0;
    Touch t;
    if (!host.read(held, t)) return over = true, false;
    in.next(held, t);
    if (in.tap_x >= 0) for (const list::Zone &z : zones) if (in.tap_x >= z.x && in.tap_x < z.x + z.w && in.tap_y >= z.y && in.tap_y < z.y + z.h) {
        if (z.button) in.down |= z.button;
        else tapped = z.k;
        break;
    }
    return true;
}

void Front::head(const std::string &title, const std::string &right) {
    theme::paint(c.px), zones.clear();
    c.text(40, 28, plain_name(title, 37 - (right.size() + 1) / 2).c_str(), S_TEXT, 2);
    if (!right.empty()) c.text(1240 - text_w(right), 38, right.c_str(), S_DIM);
    c.rect(30, 84, 1220, 1, S_LINE);
}
// What the buttons do, along the bottom, each to be touched too: "B  Back     A  Choose"
void Front::foot(const std::string &help) {
    c.rect(30, 660, 1220, 1, S_LINE);
    std::vector<std::pair<std::string, std::string>> v;
    for (size_t p = 0; p < help.size();) {
        const size_t e = std::min(help.find("     ", p), help.size()), k = std::min(help.find("  ", p), e);
        v.push_back({help.substr(p, k - p), k < e ? help.substr(k + 2, e - k - 2) : ""}), p = std::min(help.find_first_not_of(' ', e), help.size());
    }
    int x = 1240;
    for (size_t i = v.size(); i-- > 0;) {
        const auto &[key, what] = v[i];
        const int w = text_w(key) + 10 + text_w(what);
        x -= w;
        c.text(x, 682, key.c_str(), S_PICK), c.text(x + text_w(key) + 10, 682, what.c_str(), S_TEXT);
        static const struct { const char *key; u32 b; } k_keys[] = {{"A", A}, {"B", B}, {"X", X}, {"Y", Y}, {"+", PLUS}, {"-", MINUS}, {"R3", R3}};
        for (const auto &k : k_keys) if (key == k.key) zones.insert(zones.begin(), {x - 12, 660, w + 24, 60, k.b, 0});
        x -= 30;
    }
}

bool Front::ask(const std::string &title, const std::string &text, const std::string &help) {
    const auto lines = wrapped(text);
    fresh = true;
    do {
        if (fresh) {
            head(title);
            for (size_t k = 0; k < lines.size() && k < 18; k++) c.text(40, 116 + 28 * (int)k, lines[k].c_str(), S_TEXT);
            foot(help);
        }
        if (!next()) return false;
    } while (!(in.down & (A | B)));
    fresh = true;
    return in.down & A;
}

// ---- the list
void Front::fill() {
    view.all.clear();
    for (const Game &g : games.all) {
        list::Entry e;
        e.name = g.name, e.picture = g.picture, e.warn = g.state == Game::BAD;
        // (the same game twice: from where each is)
        if (g.id.size() > 3) for (const Game &o : games.all) if (&o != &g && o.name == g.name) { e.name += " (" + region(g.id[3]) + ")"; break; }
        const std::string console = g.program ? "Program" : g.wii ? "Wii" : "GameCube";
        e.note = g.state == Game::BAD ? g.why : g.state == Game::UNKNOWN && !g.program ? "" : console + (g.maker.empty() ? "" : "  " + g.maker);
        if (g.state == Game::KNOWN) {
            e.facts.push_back({"Console", g.program ? "a program" : g.wii ? "Wii" : "GameCube"});
            if (!g.maker.empty()) e.facts.push_back({"Maker", g.maker});
            if (g.id.size() > 3) e.facts.push_back({"Region", region(g.id[3])}), e.facts.push_back({g.discs > 1 ? "Discs" : "Disc", g.id + (g.discs > 1 ? ", " + std::to_string(g.discs) + " of them" : g.disc ? ", number " + std::to_string(g.disc + 1) : "")});
        }
        e.facts.push_back({"Size", size_name(g.size)}), e.facts.push_back({"File", g.file});
        view.all.push_back(std::move(e));
    }
    fresh = true;
}
void Front::go_to(const std::string &path) {
    at = 0;
    for (size_t k = 0; k < games.all.size(); k++) if (games.all[k].path == path) at = (int)k;
    view.renew();
}
std::string Front::choose() {
    const std::string last_file = host.home + "/last.txt";
    std::string last;
    if (FILE *f = fopen(last_file.c_str(), "r")) {
        char line[1024] = "";
        if (fgets(line, sizeof line, f)) last = line, last.erase(last.find_last_not_of("\r\n") + 1);
        fclose(f);
    }
    games.look(), games.read(host.font), fill(), go_to(last);
    for (;;) {
        const int n = (int)games.all.size();
        int &how = theme::chosen().view;
        at = std::clamp(at, 0, std::max(0, n - 1)), how = std::clamp(how, 0, list::VIEWS - 1);
        if (fresh) {
            head("Cachalote", n ? std::to_string(at + 1) + " of " + std::to_string(n) : "");
            if (!n) {
                int y = 120;
                for (const std::string &l : wrapped("No games were found.\n\nPut your own discs' images in the card's cachalote/games folder: .iso, .gcm, .ciso, .wbfs or .rvz files, and programs, .dol and .elf.\n\n"
                                                    "With  -  you can go through the card's folders to choose another one, where they are already."))
                    c.text(40, y, l.c_str(), S_TEXT), y += 28;
            }
            view.draw(c, how, at, ROWS, 648, zones);
            foot(n ? "+  Leave     -  Folders     R3  View     Y  Settings     X  Options     A  Choose" : "+  Leave     -  Folders     Y  Settings");
        }
        if (!next()) return "";
        const std::string here = at_now();
        if (games.take(stage)) fill(), go_to(here);
        if (view.moving()) fresh = true;
        if (in.down & PLUS) return "";
        if (in.down & (L3 | R3)) how = (how + 1) % list::VIEWS, view.renew(), theme::save(theme_file(host)), fresh = true;
        const int was = at;
        if (tapped >= 0) {  // (the cursor goes there; on the one that has it, as A)
            if (tapped == at) in.down |= A;
            at = tapped;
        }
        const int dx = (in.moves & RIGHT ? 1 : 0) - (in.moves & LEFT ? 1 : 0), dy = (in.moves & DOWN ? 1 : 0) - (in.moves & UP ? 1 : 0);
        if (dx || dy) at = list::List::move(how, at, n, dx, dy, in.pressed());
        if (in.down & (L | ZL)) at = std::max(0, at - list::List::page(how, ROWS));
        if (in.down & (R | ZR)) at = std::min(std::max(0, n - 1), at + list::List::page(how, ROWS));
        fresh |= at != was;
        int asked = 0;
        if (in.down & Y) asked = own_settings(), fresh = true;
        if (over) return "";
        if (in.down & MINUS || asked == 2) browse(), asked = 1;
        if (over) return "";
        if (asked == 1) {
            const std::string now = at_now();
            games.look(), games.read(host.font), fill(), go_to(now);
            continue;
        }
        if (!n || !(in.down & (A | X))) continue;
        const Game g = games.all[at];
        bool start = false;
        if (in.down & X) {
            if (!(start = settings(g))) continue;
        }
        if (g.state == Game::BAD) { ask(g.name, "It can't be opened.\n\n" + g.why, "A  Back"); if (over) return ""; continue; }
        if (start || window(g)) {
            if (FILE *f = fopen(last_file.c_str(), "w")) fprintf(f, "%s\n", g.path.c_str()), fclose(f);
            return g.path;
        }
        if (over) return "";
        fresh = true;
    }
}

// The card's folders, to choose one more to look in
void Front::browse() {
    std::string where = host.root;
    int here = 0;
    std::vector<std::string> v;
    u32 images = 0;
    bool again = true;
    for (fresh = true;;) {
        if (again) {
            again = false, fresh = true, images = 0, v.clear();
            if (DIR *d = opendir((where + "/").c_str())) {
                while (const dirent *e = readdir(d)) {
                    struct stat st{};
                    if (e->d_name[0] == '.') continue;
                    if (e->d_type == DT_DIR || (e->d_type != DT_REG && !stat((where + "/" + e->d_name).c_str(), &st) && S_ISDIR(st.st_mode))) v.push_back(e->d_name);
                    else images += is_game(e->d_name);
                }
                closedir(d);
            }
            std::sort(v.begin(), v.end(), [](const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
        }
        const int n = (int)v.size(), rows = 11;
        here = std::clamp(here, 0, std::max(0, n - 1));
        if (fresh) {
            head(where == host.root ? "The card's folders" : where.substr(host.root.size()), std::to_string(images) + (images == 1 ? " game here" : " games here"));
            const int top = std::clamp(here - rows / 2, 0, std::max(0, n - rows));
            for (int k = top; k < std::min(n, top + rows); k++) {
                const int y = 98 + 50 * (k - top);
                if (k == here) list::List::chosen(c, 30, y, 1204, 46);
                c.text(64, y + 15, plain_name(v[k], 70).c_str(), k == here ? S_ROW_TEXT : S_TEXT), zones.push_back({30, y, 1204, 50, 0, k});
            }
            if (!n) c.text(64, 120, "No folders in this one.", S_DIM);
            list::List::bar(c, 1242, 98, rows * 50 - 4, top, rows, n);
            foot("+  Close     B  Up     X  Look for games in this folder     A  Open");
        }
        if (!next() || in.down & PLUS) return;
        const int was = here;
        if (tapped >= 0) { if (tapped == here) in.down |= A; here = tapped; }
        if (n && in.moves & (UP | DOWN)) here = list::List::move(list::LIST, here, n, 0, in.moves & DOWN ? 1 : -1, in.pressed());
        fresh |= here != was;
        if (in.down & X) return games.add_folder(where);
        if (in.down & A && n) where += "/" + v[here], here = 0, again = true;
        if (in.down & B) {
            if (where == host.root) return;
            where.resize(where.rfind('/')), here = 0, again = true;
        }
    }
}

// ---- the program's own settings: how the list looks, the colours of every menu. 1: look for the games again; 2: go through the folders
int Front::own_settings() {
    using namespace theme;
    static const char *const k_part[COLOURS] = {"Background", "Buttons and cursor", "Other buttons", "Values"}, *const k_of[3] = {"hue", "strength", "brightness"};
    static const char *const k_part_about[COLOURS] = {"What is behind everything.", "The button that goes on, and the frame of what is chosen.", "The buttons that aren't chosen, and the row under the cursor.", "What each option is set to."};
    ui::Screen m;
    Scroll scroll;
    m.title = "Settings", m.corner = k_corner, m.sections = {"Games list", "Theme", "Own colours"}, m.buttons = {"Back"};
    Chosen &t = chosen();
    const auto done = [&](int r) { return theme::save(theme_file(host)), r; };
    Hsv hsv{};
    for (fresh = true;;) {
        const int row = m.in_rows ? m.item : 0;
        if (fresh) {
            m.rows.clear(), m.about.clear(), m.bg = S_BG, m.painted = true;
            if (m.section == 0) {
                m.rows = {{"View", list::k_views[t.view]}, {"Look for games again", ""}, {"Look in another folder", ""}};
                if (host.miis) m.rows.push_back({"Make or change Miis", ""});
                m.about.push_back({row == 3 ? "In the console's own editor. The Wii's games find in their list the ones made there, when they start." : row == 0 ? std::string(list::k_views_about[t.view]) + " In the list, pressing a stick changes it too." : row == 1 ? "After copying more of them, or taking some away." : "To choose where else on the card the games are."});
            } else if (m.section == 1) {
                for (int i = 0; i < k_count; i++) {
                    ui::Row r;
                    r.label = k_themes[i].name, r.value = i == t.at ? "On" : "", r.swatch = k_themes[i].colour[PRIMARY], m.rows.push_back(r);
                }
                m.about.push_back({"The colours of the list, of the window before a game and of the menu over it."});
            } else if (m.section == 2) {
                for (int i = 0; i < COLOURS; i++) for (int k = 0; k < 3; k++) {
                    const Hsv h = i == row / 3 && m.in_rows ? hsv : to_hsv(t.colour(i));
                    ui::Row r;
                    r.label = std::string(k_part[i]) + ": " + k_of[k], r.value = std::to_string(k == 0 ? h.h : k == 1 ? h.s : h.v) + (k ? "%" : " deg"), r.swatch = t.colour(i), m.rows.push_back(r);
                }
                m.rows.push_back({"Back to the theme's own", ""});
                m.about.push_back({row < 12 ? std::string(k_part_about[row / 3]) + " Letters that wouldn't be read on it are made lighter or darker by themselves." : "Takes all of these colours away: the theme's are used."});
            } else m.about.push_back({"To the list of games."});
            m.item = std::clamp(m.item, 0, std::max(0, (int)m.rows.size() - 1));
            m.help = m.in_rows ? (m.section == 2 ? "Left/Right  Change      B  Back" : "A  Choose      B  Back") : "A  OK      B  Back";
            scroll.fit(m), zones.clear(), theme::paint(c.px), ui::draw(c, m);
        }
        if (!next()) return done(0);
        u32 down = in.down;
        const int n = (int)m.rows.size(), places = (int)(m.sections.size() + m.buttons.size()), was = m.item;
        int step = 0;
        fresh |= scroll.keys(in, m);
        fresh |= down || in.moves || in.tap_x >= 0;
        if (in.tap_x >= 0) {
            const ui::Hit h = ui::hit(m, in.tap_x, in.tap_y);
            if (h.kind == ui::Hit::BACK) down |= B;
            if (h.kind == ui::Hit::BUTTON) return done(0);
            if (h.kind == ui::Hit::SECTION) m.section = h.index, m.in_rows = false, m.item = 0;
            if (h.kind == ui::Hit::ROW) {
                const bool same = m.in_rows && m.item == h.index;
                m.in_rows = true, m.item = h.index;
                if (h.step) step = h.step;
                else if (same || m.section == 1) down |= A;
                if (m.section == 2 && m.item < 12 && m.item / 3 != was / 3) hsv = to_hsv(t.colour(m.item / 3));
            }
        }
        if (!m.in_rows) {
            if (down & B) return done(0);
            if (in.moves & (UP | DOWN)) m.section = (m.section + (in.moves & UP ? places - 1 : 1)) % places, m.item = 0;
            else if (down & A || in.moves & RIGHT) {
                if (m.section >= (int)m.sections.size()) return done(0);
                m.in_rows = true, m.item = m.section == 1 ? t.at : 0;
                if (m.section == 2) hsv = to_hsv(t.colour(0));
            }
            continue;
        }
        if (down & B) { m.in_rows = false, done(0); continue; }
        if (in.moves & (UP | DOWN)) m.item = (m.item + (in.moves & UP ? n - 1 : 1)) % n;
        else if (!step) step = in.moves & LEFT ? -1 : in.moves & RIGHT ? 1 : 0;
        if (m.section == 2 && m.item != was && m.item < 12 && (m.item / 3 != was / 3 || was >= 12)) hsv = to_hsv(t.colour(m.item / 3));
        if (m.section == 0) {
            if (m.item == 0 && (step || down & A)) t.view = (t.view + list::VIEWS + (step ? step : 1)) % list::VIEWS, view.renew();
            if (m.item == 3 && down & A) host.miis(), in.held = ~0u;
            else if (m.item && down & A) return done(m.item);
        } else if (m.section == 1) {
            if (down & A) t.at = m.item, std::fill(t.own, t.own + COLOURS, 0), apply();
        } else if (m.item == 12) {
            if (down & A) std::fill(t.own, t.own + COLOURS, 0), apply();
        } else if (step || down & A) {
            const int by = step ? step : 1;
            if (m.item % 3 == 0) hsv.h = (hsv.h + by * 5 + 360) % 360;
            else (m.item % 3 == 1 ? hsv.s : hsv.v) = std::clamp((m.item % 3 == 1 ? hsv.s : hsv.v) + by * 2, 0, 100);
            t.own[m.item / 3] = from_hsv(hsv), apply();
        }
    }
}

// ---- a game's settings (input/options.h)
Options options_of(const FrontHost &host, const std::string &path) {
    Options o;
    if (!o.load(settings_file(host, path))) o.load(host.home + "/settings/all.txt");
    return o;
}
bool Front::settings(const Game &g) {
    Options o = options_of(host, g.path);
    const int asked = settings(host, o, g.path, g.wii || g.program, false, g.name, [&](const u32 *over) { stage.show(nullptr, over); },
        host.put_icon && !g.program && g.state != Game::BAD ? std::function<bool(bool)>([&](bool ask) { return to_home(g, ask); }) : nullptr);
    fresh = true, in.held = ~0u;  // (the button that closed it isn't for what's under it)
    return asked == Menu::START && !over;
}
int Front::settings(const FrontHost &host, Options &o, const std::string &path, bool wii, bool playing, const std::string &title, const std::function<void(const u32 *)> &show, const std::function<bool(bool)> &home) {
    std::vector<u32> px(1280 * 720);
    Canvas c{px.data()};
    Input in;
    const bool docked = host.docked();
    Menu m(o, wii, playing, docked);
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
            all.save(host.home + "/settings/all.txt"), m.changed = true;
        }
        if (const float ms = host.filter_cost ? host.filter_cost() : 0; ms != m.cost) m.cost = ms, m.changed = true;
        if (asked == Menu::CLOSE || asked == Menu::LEAVE || asked == Menu::START) { left = asked; break; }
    }
    o.save(settings_file(host, path));
    return left;
}

// ---- a game's window
namespace {
constexpr int BAR = 606, BACK_W = 150, MIDDLE = (1280 + BACK_W) / 2;  // (the Wii's menu has its own buttons there: what channels show ends above them)
constexpr int THIRD = (1280 - BACK_W) / 3;  // (with "Together" among them)
enum { NO_BUTTON = -1, BACK, SETTINGS, OTHERS, START };
int button_at(int x, int y, bool link) {
    if (y < BAR) return NO_BUTTON;
    if (link) return x < BACK_W ? BACK : SETTINGS + std::min((x - BACK_W) / THIRD, 2);
    return x < BACK_W ? BACK : x < MIDDLE ? SETTINGS : START;
}
// The pad's button for it, small, in a disc: its letter drawn as strokes
void badge(Canvas &c, int x, int y, char key, u32 disc, u32 ink) {
    c.round_rect(x, y, 26, 26, 13, disc);
    const float cx = x + 13.0f, cy = y + 13.0f;
    const auto line = [&](float x0, float y0, float x1, float y1) { c.stroke(cx + x0, cy + y0, cx + x1, cy + y1, 2.2f, ink); };
    if (key == 'A') line(0, -6, -4.6f, 6), line(0, -6, 4.6f, 6), line(-2.7f, 2, 2.7f, 2);
    if (key == 'X') line(-4.6f, -6, 4.6f, 6), line(4.6f, -6, -4.6f, 6);
    if (key == 'Y') line(-4.6f, -6, 0, 0.5f), line(4.6f, -6, 0, 0.5f), line(0, 0.5f, 0, 6);
    if (key == 'B') line(-3.6f, -6, -3.6f, 6), line(-3.6f, -6, 1, -6), line(1, -6, 3.4f, -3.1f), line(3.4f, -3.1f, 1, -0.2f), line(-3.6f, -0.2f, 1.4f, -0.2f), line(1.4f, -0.2f, 4, 2.9f), line(4, 2.9f, 1.4f, 6), line(-3.6f, 6, 1.4f, 6);
}
}  // namespace
void Front::bar(int pressed) {
    const u32 bed = theme::mix(S_BG, theme::dark(S_BG) ? 0xff000000u : S_TEXT, 0.2f), shade = theme::mix(bed, 0xff000000u, 0.25f);
    for (int k = 0; k < 10; k++) c.glass(0, BAR - 1 - k, 1280, 1, 0, 0xff000000u, 60 - 6 * k);  // its shadow on what's above
    c.rect(0, BAR, 1280, 720 - BAR, bed), c.rect(0, BAR, 1280, 2, shade);
    const int y = BAR + 12, h = 720 - BAR - 26, cy = y + h / 2;
    const auto plate = [&](int x, int w, int which, u32 colour) {
        const bool down = pressed == which;
        c.round_rect(x, y + 4, w, h, 18, theme::mix(colour, 0xff000000u, 0.35f)), c.round_rect(x, y + (down ? 3 : 0), w, h, 18, down ? theme::mix(colour, 0xff000000u, 0.12f) : colour);
        return down ? 3 : 0;
    };
    {  // back: an arrow to the left
        const int d = plate(8, BACK_W - 14, BACK, S_ROW);
        c.tri(62, cy + d, 86, cy - 14 + d, 86, cy + 14 + d, S_ROW_TEXT), badge(c, 8 + BACK_W - 14 - 8 - 26, y + 7 + d, 'B', S_ROW_TEXT, S_ROW);
    }
    const auto wide = [&](int x, int w, int which, u32 colour, u32 ink, const char *label, char key) {
        const int d = plate(x, w, which, colour), total = 34 + 16 + text_w(label, 2), ix = x + (w - total) / 2, iy = cy + d;
        if (which == START) c.tri(ix + 4, iy - 16, ix + 4, iy + 16, ix + 32, iy, ink);
        else if (which == OTHERS) for (int k = 0; k < 2; k++) {  // two of them
            const int px = ix + 4 + 16 * k;
            c.round_rect(px, iy - 14 + 3 * k, 12, 12, 6, ink), c.round_rect(px - 4, iy + 1 + 3 * k, 20, 12, 6, ink);
        } else for (int k = 0; k < 3; k++) {  // three sliders
            static const int knob[3] = {9, 23, 14};
            const float ly = iy - 11.0f + k * 11.0f;
            c.stroke(ix + 1.0f, ly, ix + 33.0f, ly, 3.0f, ink), c.round_rect(ix + knob[k] - 6, (int)ly - 6, 12, 12, 6, ink), c.round_rect(ix + knob[k] - 3, (int)ly - 3, 6, 6, 3, colour);
        }
        c.text(ix + 50, iy - 16, label, ink, 2), badge(c, x + w - 36, y + 7 + d, key, ink, colour);
    };
    if (host.link) wide(BACK_W, THIRD - 6, SETTINGS, S_ROW, S_ROW_TEXT, "Settings", 'Y'), wide(BACK_W + THIRD, THIRD - 6, OTHERS, S_ROW, S_ROW_TEXT, "Together", 'X'), wide(BACK_W + 2 * THIRD, THIRD - 6, START, S_HI, S_INK, "Start", 'A');
    else wide(BACK_W, MIDDLE - BACK_W - 6, SETTINGS, S_ROW, S_ROW_TEXT, "Settings", 'Y'), wide(MIDDLE, 1280 - MIDDLE - 8, START, S_HI, S_INK, "Start", 'A');
}
// A game whose disc has nothing that moves: its picture on a plate of glass that floats, its name over it and its maker's lines under it
void Front::card(const Game &g, const Banner &b, float t) {
    theme::paint(c.px);
    const std::string name = plain_name(b.name.empty() ? g.name : b.name, 38);
    c.text((1280 - text_w(name, 2)) / 2, 34, name.c_str(), S_TEXT, 2);
    const bool old = !b.picture.empty();
    const int iw = old ? 576 : 384, ih = old ? 192 : 216, pw = iw + 64, ph = ih + 64, px = 640 - pw / 2, py = 276 - ph / 2 + (int)std::lround(6 * std::sin(t * 1.7f)), r = 40;
    const u32 glass = theme::dark(S_BG) ? theme::mix(S_BG, 0xffffffffu, 0.22f) : 0xffffffffu;
    for (int k = 0; k < 6; k++) c.glass(px - 10 + k * 2, py + 18 + k * 2, pw + 20 - k * 4, ph - k * 4 + 8, r, 0xff505050u, 10);  // its shadow
    c.glass(px, py, pw, ph, r, glass, 200), c.glass(px + 6, py + 6, pw - 12, ph / 2 - 6, r - 6, glass, 110);                      // and the light on its upper half
    if (old) c.picture(b.picture.data(), 96, 32, px + 32, py + 32, iw, ih, 20);
    else if (!g.picture.empty()) c.picture(g.picture.data(), list::PIC_W, list::PIC_H, px + 32, py + 32, iw, ih, 20);
    else {
        c.round_rect(px + 32, py + 32, iw, ih, 20, S_LINE);
        const std::string l = plain_name(g.name, 40).substr(0, 1);
        c.text(640 - 48, py + ph / 2 - 48, l.c_str(), theme::readable(S_TEXT, S_LINE), 6);
    }
    int y = 458;
    if (!b.maker.empty()) { const std::string m = plain_name(b.maker, 70); c.text(640 - text_w(m) / 2, y, m.c_str(), S_DIM), y += 34; }
    for (const std::string &l : wrap(plain_name(b.about, 300).c_str(), 60 * 16)) if (y < BAR - 24) c.text(640 - text_w(l) / 2, y, l.c_str(), S_TEXT), y += 26;
}
bool Front::window(const Game &g) {
    std::string why;
    // read on another thread: a card's discs take a while
    std::future<std::unique_ptr<Shown>> coming;
    if (!g.program) coming = std::async(std::launch::async, [&, path = g.path] {
        plat_worker_starts();
        auto s = std::make_unique<Shown>();
        std::string w;
        const auto d = open_disc(path, host.home + "/common.key", w);
        if (!d || !read_banner(*d, s->banner)) return s;
        if (!s->banner.channel.empty()) if (s->channel = std::make_unique<WiiLayout>(); !s->channel->load(s->banner.channel, host.font)) s->channel.reset();
        read_tune(s->banner.tune, s->tune);
        return s;
    });
    std::unique_ptr<Shown> s = std::make_unique<Shown>();
    u32 heard = 0, seen = 0;
    int pressed = NO_BUTTON, was = -2;
    bool started = false;
    for (u32 frame = 0;; frame++) {
        if (coming.valid() && coming.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            s = coming.get();
            if (s->channel) stage.put(*s->channel), s->channel->begin();
        }
        WiiLayout *const channel = s->channel.get();
        if (channel) {
            // it comes out of the card, over a third of a second
            constexpr u32 FADE = 20;
            if (seen <= FADE || pressed != was) {
                c.clear();
                if (seen < FADE) {
                    card(g, s->banner, frame / 60.0f);
                    const u32 k = 255 - 255 * seen / FADE;
                    for (u32 &p : picture) p = Canvas::over(0, p, k);
                }
                bar(pressed), fresh = true, was = pressed;
            }
            if (seen++) channel->step();
        } else {
            // (it floats: one picture of two is enough for that)
            if (frame % 2 == 0 || pressed != was) card(g, s->banner, frame / 60.0f), bar(pressed), fresh = true, was = pressed;
        }
        // the sound, a tenth of a second ahead
        const Tune &t = s->tune;
        while (host.sound && t.rate && heard < t.frames() && host.sounding() < 4800) {
            const u32 n = std::min(t.rate / 60 + 1, t.frames() - heard);
            host.sound(&t.stereo[2 * heard], n, t.rate), heard += n;
            if (heard == t.frames() && t.again < t.frames()) heard = t.again;
        }
        zones.clear();
        if (started || !next(channel)) break;
        int x, y;
        pressed = in.finger(x, y) ? button_at(x, y, host.link) : NO_BUTTON;
        if (in.tap_x >= 0) switch (button_at(in.tap_x, in.tap_y, host.link)) { case BACK: in.down |= B; break; case SETTINGS: in.down |= Y; break; case OTHERS: in.down |= X; break; case START: in.down |= A; }
        if (in.down & A) pressed = START, started = true;
        if (in.down & B) break;
        if (in.down & Y) {
            started = settings(g), was = -2;
            if (channel) seen = 21;
        }
        if (in.down & X && host.link) {
            started = others(g), was = -2, in.held = ~0u;
            if (channel) seen = 21;
            if (over) break;
        }
    }
    if (coming.valid()) coming.wait();
    return started && !over;
}

std::string Front::name(const std::string &path) const {
    for (const Game &g : games.all) if (g.path == path) return g.name;
    return short_name(path);
}
std::vector<u32> Front::wait(const std::string &path) {
    const Game *g = nullptr;
    for (const Game &o : games.all) if (o.path == path) g = &o;
    theme::paint(c.px);
    const std::string name = plain_name(this->name(path), 38), what = "Turning it into this console's own code...";
    if (g && !g->picture.empty()) c.picture(g->picture.data(), list::PIC_W, list::PIC_H, 640 - 192, 180, 384, 216, 27);
    c.text(640 - text_w(name, 2) / 2, 440, name.c_str(), S_TEXT, 2), c.text(640 - text_w(what) / 2, 500, what.c_str(), S_DIM);
    return picture;
}
