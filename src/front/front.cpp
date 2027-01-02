#include <cerrno>
#include "front.h"

#include <dirent.h>
#include <sys/stat.h>

#include "../../wiiu/about.h"
#include "../hw/platform.h"
#include "../version.h"
#include "cartridges.h"
#include "reports.h"
#include "settings.h"
#include "updates.h"
#include "../mods/textures.h"
#include "../icon/steamgrid.h"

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
std::string cover_path(const std::string &home, const Game &g) {
    u64 h = 14695981039346656037ull;
    for (unsigned char c : g.path) h = (h ^ c) * 1099511628211ull;
    char b[40]; snprintf(b, sizeof b, "/cache/%016llx.sgdb", (unsigned long long)h); return home + b;
}
std::string theme_file(const FrontHost &h) { return h.home + "/theme.txt"; }
}  // namespace

Front::Front(const Stage &st, const FrontHost &h) : stage(st), host(h), picture(1280 * 720), c{picture.data()} {
    g_font = host.font, games.home = host.home;
    for (const char *d : {"", "/games", "/settings", "/cache", "/covers", "/icons", "/logos"}) mkdir((host.home + d).c_str(), 0777);
    tabs.load(host.home);
    theme::load(theme_file(host), host.other_theme);
    if (Updates::can(host)) updates = std::make_unique<Updates>(host);
    reports = std::make_unique<Reports>(host);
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
    int used = 0;
    for (const auto &[key, what] : v) used += text_w(key) + 10 + text_w(what);
    const int gap = v.size() < 2 ? 30 : std::clamp((1200-used)/(int(v.size())-1), 0, 30);
    const int pad = std::min(12, gap/2);
    int x = 1240;
    for (size_t i = v.size(); i-- > 0;) {
        const auto &[key, what] = v[i];
        const int w = text_w(key) + 10 + text_w(what);
        x -= w;
        c.text(x, 682, key.c_str(), S_PICK), c.text(x + text_w(key) + 10, 682, what.c_str(), S_TEXT);
        static const struct { const char *key; u32 b; } k_keys[] = {{"A", A}, {"B", B}, {"X", X}, {"Y", Y}, {"+", PLUS}, {"-", MINUS}, {"L3", L3}, {"R3", R3}};
        for (const auto &k : k_keys) if (key == k.key) zones.insert(zones.begin(), {x - pad, 660, w + 2*pad, 60, k.b, 0});
        x -= gap;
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
    visible.clear();
    for (const Game &g : games.all) {
        const int system = g.program ? -1 : g.cartridge ? Tabs::N64 : g.cafe ? Tabs::U : g.wii ? Tabs::Wii : Tabs::Cube;
        if (tabs.current != Tabs::All && tabs.current != Tabs::Favorites && tabs.current != system) continue;
        list::Entry e;
        e.favorite = marked(favorite_file(host.home,g.path));
        if (tabs.current == Tabs::Favorites && !e.favorite) continue;
        visible.push_back(size_t(&g-games.all.data()));
        e.name = g.name, e.picture = g.picture, e.warn = g.state == Game::BAD;
        {
            if (FILE *f = fopen(cover_path(host.home,g).c_str(), "rb")) {
                std::vector<u32> px(list::PIC_W * list::PIC_H);
                if (fread(px.data(),4,px.size(),f)==px.size()) e.picture.swap(px);
                fclose(f);
            }
        }
        // (the same game twice: from where each is)
        if (g.id.size() > 3) for (const Game &o : games.all) if (&o != &g && o.name == g.name) { e.name += " (" + region(g.id[3]) + ")"; break; }
        const std::string console = g.program ? "Program" : g.cartridge ? "Nintendo 64" : g.cafe ? "Wii U" : g.wii ? "Wii" : "GameCube";
        e.note = g.state == Game::BAD ? g.why : g.state == Game::UNKNOWN && !g.program ? "" : console + (g.maker.empty() ? "" : "  " + g.maker);
        if (g.state == Game::KNOWN) {
            e.facts.push_back({"Console", g.program ? "a program" : console});
            if (!g.maker.empty()) e.facts.push_back({"Maker", g.maker});
            if (g.id.size() > 3) e.facts.push_back({"Region", region(g.id[3])}), e.facts.push_back({g.discs > 1 ? "Discs" : "Disc", g.id + (g.discs > 1 ? ", " + std::to_string(g.discs) + " of them" : g.disc ? ", number " + std::to_string(g.disc + 1) : "")});
        }
        if (g.size) e.facts.push_back({"Size", size_name(g.size)});
        e.facts.push_back({"File", g.file});
        view.all.push_back(std::move(e));
    }
    fresh = true;
}
void Front::go_to(const std::string &path) {
    at = 0;
    for (size_t k = 0; k < visible.size(); k++) if (games.all[visible[k]].path == path) at = (int)k;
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
    bool sought = at_now() != last;  // (it may be in a folder that takes long to be looked in)
    if (!reports->failed.empty()) tell_failed();
    if (over) return "";
    if (updates) updates->begin();
    for (;;) {
        int n = (int)visible.size();
        int &how = theme::chosen().view;
        at = std::clamp(at, 0, std::max(0, n - 1)), how = std::clamp(how, 0, list::VIEWS - 1);
        if (fresh) {
            head("");
            int left = 60;
            c.text(24,34,"L",S_DIM);
            for (int id : tabs.order) if (tabs.enabled(id)) {
                const int width = text_w(tabs.label(id))+34;
                const bool on = id == tabs.current;
                c.round_rect(left,14,width,54,10,on ? S_HI : S_ROW);
                c.text(left+17,33,tabs.label(id),on ? S_INK : S_ROW_TEXT);
                zones.push_back({left,14,width,54,0,-2-id});
                left += width+10;
            }
            c.text(left+8,34,"R",S_DIM);
            const auto num = std::to_string(n ? at+1 : 0)+"/"+std::to_string(n);
            c.text(1240-text_w(num),34,num.c_str(),S_DIM);
            if (!n && tabs.current != Tabs::All)
                c.text(40,140,tabs.current == Tabs::Favorites ? "Mark a game in X > General > Favorite." : "No games in this tab.",S_DIM);
            else if (!n) {
                int y = 120;
                for (const std::string &l : wrapped(k_desk ? "No games were found.\n\nPut your own discs' images in the games folder, beside this program: .rvz, .iso, .gcm, .ciso, .wbfs or .wad files, and programs, .dol and .elf.\n\n"
                                                             "With  -  you can choose another folder where they are already.\n\n"
                                                             "On the keyboard, A is Enter or A, and B is Escape or Backspace; X, Y, + and - are themselves."
                                                           : "No games were found.\n\nPut your own discs' images in the card's cachalote/games folder: .rvz, .iso, .gcm, .ciso, .wbfs or .wad files, .wua for the Wii U, and programs, .dol and .elf.\n\n"
                                                    "With  -  you can choose another folder where they are already: of the card, of a drive on USB, or of a computer or a NAS on the network."))
                    c.text(40, y, l.c_str(), S_TEXT), y += 28;
            }
            view.draw(c, how, at, ROWS, 648, zones);
            if (!games.note.empty()) c.rect(30, 636, 1220, 24, S_ROW), c.text(40, 640, cut(games.note, 74).c_str(), S_WARN);
            foot(n ? "+  Leave     -  Folders     L3  Game Cover     R3  Change View     Y  Settings     X  Options     A  Choose" : "+  Leave     -  Folders     Y  Settings");
        }
        if (!next()) return "";
        if (const update::Release *const r = updates ? updates->news() : nullptr) {
            const update::Release now = *r;
            if (version(now, true)) bring_version(now);
            if (over) return "";
            in.held = ~0u;
            continue;
        }
        const std::string here = at_now();
        if (sought && (in.down || in.moves || in.tap_x >= 0)) sought = false;
        if (games.take(stage)) { fill(), go_to(here); if (sought) { const int was = at; go_to(last); if (at_now() == last) sought = false; else at = was; } }
        n = int(visible.size());
        if (tapped <= -2 || in.down & (L | R)) {
            if (tapped <= -2) tabs.current = -2-tapped;
            else tabs.step(in.down & L ? -1 : 1);
            tabs.save(host.home);
            fill(), go_to(here);
            continue;
        }
        if (tapped >= n) tapped = -1;
        if (view.moving()) fresh = true;
        if (in.down & PLUS) return "";
        if (n && (in.down & L3)) {
            const auto selected = at_now();
            own_settings(true);
            if (over) return "";
            fill(), go_to(selected);
            continue;
        }
        if (in.down & R3) how = (how + 1) % list::VIEWS, view.renew(), theme::save(theme_file(host)), fresh = true;
        const int was = at;
        if (tapped >= 0) {  // (the cursor goes there; on the one that has it, as A)
            if (tapped == at) in.down |= A;
            at = tapped;
        }
        const int dx = (in.moves & RIGHT ? 1 : 0) - (in.moves & LEFT ? 1 : 0), dy = (in.moves & DOWN ? 1 : 0) - (in.moves & UP ? 1 : 0);
        if (dx || dy) at = list::List::move(how, at, n, dx, dy, in.pressed());
        if (in.down & ZL) at = std::max(0, at - list::List::page(how, ROWS));
        if (in.down & ZR) at = std::min(std::max(0, n - 1), at + list::List::page(how, ROWS));
        fresh |= at != was;
        int asked = 0;
        if (in.down & Y) {
            asked = own_settings();
            fill(), go_to(here);
            in.down = 0;
        }
        if (over) return "";
        if (in.down & MINUS || asked == 2) browse(), asked = 1;
        if (over) return "";
        if (asked == 1) {
            const std::string now = at_now();
            games.look(), games.read(host.font), fill(), go_to(now);
            continue;
        }
        if (!n || !(in.down & (A | X))) continue;
        const Game g = games.all[visible[at]];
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

// ---- the program's own settings: how the list looks, the colours of every menu. 1: look for the games again; 2: go through the folders
int Front::own_settings(bool coversOnly) {
    using namespace theme;
    static const char *const k_part[COLOURS] = {"Background", "Buttons and cursor", "Other buttons", "Values"}, *const k_of[3] = {"hue", "strength", "brightness"};
    static const char *const k_part_about[COLOURS] = {"What is behind everything.", "The button that goes on, and the frame of what is chosen.", "The buttons that aren't chosen, and the row under the cursor.", "What each option is set to."};
    ui::Screen m;
    Scroll scroll;
    m.title = "Settings", m.corner = k_corner, m.sections = {"Games list", "Theme", "Own colours"}, m.buttons = {"Back"};
    enum class Page { Games, Tabs, Covers, Local, Steam };
    Page page = coversOnly ? Page::Covers : Page::Games;
    if (coversOnly) {
        m.in_rows = true;
        m.title = plain_name(games.all[visible[at]].name, 32);
    }
    const int tabsRow = host.miis ? 4 : 3, coversRow = tabsRow + 1;
    const auto submenu = [&](const char *name) {
        m.rows.push_back({name, ""});
        m.rows.back().submenu = true;
    };
    const auto openPage = [&](Page nextPage, int item = 0) {
        page = nextPage;
        m.item = item;
        m.about_at = 0;
        fresh = true;
    };
    const auto goBack = [&] {
        switch (page) {
            case Page::Local: openPage(Page::Covers, 0); break;
            case Page::Steam: openPage(Page::Covers, 1); break;
            case Page::Tabs: openPage(Page::Games, tabsRow); break;
            case Page::Covers: openPage(Page::Games, coversRow); break;
            case Page::Games: m.in_rows = false; break;
        }
    };
    const int p_updates = updates ? (int)m.sections.size() : -1;
    if (updates) m.sections.push_back("Updates");
    const int p_logs = (int)m.sections.size();
    m.sections.push_back("Logs");
    if (coversOnly) m.sections.resize(1);
    Chosen &t = chosen();
    const auto done = [&](int r) { return theme::save(theme_file(host)), r; };
    Hsv hsv{};
    for (fresh = true;;) {
        const int row = m.in_rows ? m.item : 0;
        if (fresh) {
            m.rows.clear(), m.about.clear(), m.bg = S_BG, m.painted = true;
            m.sections[0] = page == Page::Tabs ? "Tabs" : page == Page::Covers ? "Game covers" :
                            page == Page::Local ? "SD images" : page == Page::Steam ? "SteamGridDB" : "Games list";
            if (m.section == 0 && page == Page::Games) {
                m.rows = {{"View", list::k_views[t.view]}, {"Look for games again", ""}, {"Look in another folder", ""}};
                if (host.miis) m.rows.push_back({"Make or change Miis", ""});
                submenu("Tabs");
                submenu("Game covers");
                if (row == tabsRow) m.about.push_back({"Press A to choose and reorder the tabs. Press B to return."});
                else if (row == coversRow) m.about.push_back({"Press A to choose covers and HOME icons from the SD card or SteamGridDB."});
                else m.about.push_back({row == 3 ? "In the console's own editor. The Wii's games find in their list the ones made there, when they start." : row == 0 ? std::string(list::k_views_about[t.view]) + " In the list, R3 changes the view and L3 opens Game covers." : row == 1 ? "After copying more of them, or taking some away." : k_desk ? "To choose where else the games are." : "To choose where else on the card the games are."});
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
            } else if (page == Page::Covers) {
                submenu("SD images");
                submenu("SteamGridDB");
                m.about.push_back({row == 0 ? "Choose a cover or HOME icon from your SD card." :
                    "Set your API key and browse artwork for the selected game."});
            } else if (page == Page::Tabs) {
                for (int id : tabs.order) m.rows.push_back({tabs.label(id),tabs.enabled(id) ? "On" : "Off"});
                m.rows.push_back({"Restore default tabs",""});
                m.about.push_back({"At least one tab stays on. L/R switches tabs. ZL/ZR changes pages. Hiding Favorites keeps your choices. You can change Tab order using X and Y."});
            } else if (m.section == p_updates) updates_rows(m, row);
            else if (m.section == p_logs) logs_rows(m, row);
            else if (page == Page::Local) {
                m.rows = {{"Choose menu cover", ""}, {"Restore original cover", ""}};
                if (host.put_icon) m.rows.push_back({"Choose HOME icon", ""});
                m.about.push_back({row == 1 ? "Remove the saved cover for this game. Your original files stay on the SD card." :
                    "Choose a PNG, JPG or BMP from cachalote/covers or cachalote/icons. Press Y to switch folders."});
            }
            else if (page == Page::Steam) {
                m.rows = {{"API key", icon::steamgrid_key(host.home).empty() ? "Not set" : "Configured"}, {"Remove API key", ""}, {"Download covers for selected game", ""}, {"Remove selected game cover", ""}};
                if (host.put_icon) m.rows.push_back({"Choose HOME icon for selected game", ""});
                m.about.push_back({"Optional artwork provider. Get a key at steamgriddb.com/profile/preferences/api. For HOME icons press Y in the icon chooser."});
            }
            else m.about.push_back({"To the list of games."});
            m.item = std::clamp(m.item, 0, std::max(0, (int)m.rows.size() - 1));
            m.help = m.in_rows ? (m.section == 2 ? "Left/Right  Change      B  Back" : "A  Choose      B  Back") : "A  OK      B  Back";
            if (m.in_rows && page == Page::Tabs) m.help = "A  Change    X  Move up    Y  Move down    B  Back";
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
            if (h.kind == ui::Hit::BUTTON) {
                if (page == Page::Games || (coversOnly && page == Page::Covers)) return done(0);
                goBack();
                continue;
            }
            if (h.kind == ui::Hit::SECTION) {
                if (coversOnly) continue;
                openPage(Page::Games);
                m.section = h.index;
                m.in_rows = false;
                continue;
            }
            if (h.kind == ui::Hit::ROW) {
                const bool same = m.in_rows && m.item == h.index;
                m.in_rows = true, m.item = h.index;
                if (h.step) step = h.step;
                else if (same || m.section == 1 || m.rows[h.index].submenu) down |= A;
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
        if (down & B) {
            if (coversOnly && page == Page::Covers) return done(0);
            goBack();
            if (!m.in_rows) done(0);
            continue;
        }
        if (in.moves & (UP | DOWN)) m.item = (m.item + (in.moves & UP ? n - 1 : 1)) % n;
        else if (!step) step = in.moves & LEFT ? -1 : in.moves & RIGHT ? 1 : 0;
        if (m.section == 2 && m.item != was && m.item < 12 && (m.item / 3 != was / 3 || was >= 12)) hsv = to_hsv(t.colour(m.item / 3));
        if (m.section == 0 && m.rows[m.item].submenu) {
            if (down & A || step > 0) {
                if (page == Page::Covers) openPage(m.item == 0 ? Page::Local : Page::Steam);
                else openPage(m.item == tabsRow ? Page::Tabs : Page::Covers);
            }
            continue;
        }
        if (page == Page::Tabs) {
            const auto here = at_now();
            if (m.item < Tabs::Count) {
                const int by = down & X ? -1 : down & Y ? 1 : 0;
                if (by) {
                    const int to = std::clamp(m.item+by,0,int(Tabs::Count)-1);
                    std::swap(tabs.order[m.item],tabs.order[to]);
                    m.item = to;
                } else if (down & A || step) tabs.toggle(tabs.order[m.item]);
                else continue;
            } else if (m.item == Tabs::Count && down & A) tabs = Tabs{};
            else continue;
            if (!tabs.save(host.home)) say("Tabs","Could not save tab settings.");
            fill(), go_to(here);
        } else if (m.section == p_updates || m.section == p_logs) {
            m.section == p_logs ? logs_pressed(m.item, down & A, step) : updates_pressed(m.item, down & A, step);
            if (over) return done(0);
            if (down & A) in.held = ~0u;
        } else if (page == Page::Steam || page == Page::Local) {
            if (down & A) {
                const bool local = page == Page::Local;
                const int item = local ? m.item + 2 : m.item;
                const char *title = local ? "SD images" : "SteamGridDB";
                std::string key;
                if (item == 0) {
                    if (host.type) host.type(key, "SteamGridDB API key");
                    else say(title, "Put your key in cachalote/steamgriddb.key.");
                    if (!key.empty() && !icon::steamgrid_save_key(host.home, key)) say(title, "Could not save API key.");
                }
                else if (item == 1) { if (!icon::steamgrid_save_key(host.home, "")) say(title, "Could not remove API key."); }
                else if (item >= 2 && !games.all.empty() && at >= 0 && at < (int)visible.size()) {
                    const Game g = games.all[visible[at]];
                    const auto path = cover_path(host.home,g);
                    if (item == 4) {
                        if (host.put_icon && !g.program && g.state != Game::BAD) to_home(g, true, local ? Gallery::SD : Gallery::Steam);
                        else say(title, "This game cannot have a HOME icon.");
                    } else if (item == 3) {
                        if (remove(path.c_str()) && errno != ENOENT) say(title, "Could not remove cover.");
                    } else {
                        const auto px = local ? local_art(g, false) : artwork(g, false);
                        if (!px.empty()) say(title, icon::save_art(path, px.data(), px.size() * sizeof(u32))
                            ? "Cover saved." : "Could not write the cover. Check the SD card and free space.");
                    }
                } else if (item >= 2) say(title, "Select a game first.");
                fill();
                in.held = ~0u; fresh = true;
            }
        } else if (m.section == 0) {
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

// ---- a game's settings (host.h)
bool Front::settings(const Game &g) {
    Options o = options_of(host, g.path, g.cafe);
    Cheats cheats;
    if (!g.id.empty() && !g.cafe && !g.cartridge) cheats.book.open(host.home, g.id), cheats.pack = !Textures::folders(host.home, g.id).empty();
    const int asked = settings(host, o, g.path, g.wii || g.program || g.cafe, false, g.name, [&](const u32 *over) { stage.show(nullptr, over); },
        host.put_icon && !g.program && g.state != Game::BAD ? std::function<bool(bool)>([&](bool ask) { return to_home(g, ask); }) : nullptr, g.cafe, {languages_of(g), !g.cafe && !g.cartridge && of_fifty(g.id), -1, -1, -1, g.cartridge}, g.id.empty() || g.cafe || g.cartridge ? nullptr : &cheats);
    fresh = true, in.held = ~0u;  // (the button that closed it isn't for what's under it)
    fill(), go_to(g.path);
    return asked == Menu::START && !over;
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
void Front::bar(int pressed, const Game &g) {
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
    if (host.link && !g.cafe && !g.cartridge) wide(BACK_W, THIRD - 6, SETTINGS, S_ROW, S_ROW_TEXT, "Settings", 'Y'), wide(BACK_W + THIRD, THIRD - 6, OTHERS, S_ROW, S_ROW_TEXT, "Together", 'X'), wide(BACK_W + 2 * THIRD, THIRD - 6, START, S_HI, S_INK, "Start", 'A');
    else wide(BACK_W, MIDDLE - BACK_W - 6, SETTINGS, S_ROW, S_ROW_TEXT, "Settings", 'Y'), wide(MIDDLE, 1280 - MIDDLE - 8, START, S_HI, S_INK, "Start", 'A');
}
// A game whose disc has nothing that moves: its picture on a plate of glass that floats, its name over it and its maker's lines under it
void Front::card(const Game &g, const Shown &s, float t) {
    const Banner &b = s.banner;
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
    if (!g.program && !g.cartridge) coming = std::async(std::launch::async, [&, path = g.path] {
        plat_worker_starts();
        auto s = std::make_unique<Shown>();
        std::string w;
        if (g.cafe) {
            AboutCafe a;
            about_cafe(path, host.home, a, &s->still, 1280, 720, CAFE_START), s->banner.maker = g.maker;
            if (cafe_tune(path, host.home, s->tune.stereo, s->tune.again)) s->tune.rate = 48000;
            return s;
        }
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
    const bool link = host.link && !g.cafe && !g.cartridge;
    for (u32 frame = 0;; frame++) {
        if (coming.valid() && coming.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            s = coming.get();
            if (s->channel) stage.put(*s->channel), s->channel->begin();
        }
        WiiLayout *const channel = s->channel.get();
        if (channel || !s->still.empty()) {
            // it comes out of the card, over a third of a second. (A Wii U's is what its television shows while it starts, and doesn't move)
            constexpr u32 FADE = 20;
            if (seen <= FADE || pressed != was) {
                c.clear();
                if (seen < FADE) card(g, *s, frame / 60.0f);
                const u32 k = 255 * std::min(seen, FADE) / FADE;
                if (!channel) for (size_t j = 0; j < picture.size(); j++) picture[j] = Canvas::over(picture[j], s->still[j], k);
                else if (seen < FADE) for (u32 &p : picture) p = Canvas::over(0, p, 255 - k);
                bar(pressed, g), fresh = true, was = pressed;
            }
            if (seen++ && channel) channel->step();
        } else {
            // (it floats: one picture of two is enough for that)
            if (frame % 2 == 0 || pressed != was) card(g, *s, frame / 60.0f), bar(pressed, g), fresh = true, was = pressed;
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
        pressed = in.finger(x, y) ? button_at(x, y, link) : NO_BUTTON;
        if (in.tap_x >= 0) switch (button_at(in.tap_x, in.tap_y, link)) { case BACK: in.down |= B; break; case SETTINGS: in.down |= Y; break; case OTHERS: in.down |= X; break; case START: in.down |= A; }
        if (in.down & A) pressed = START, started = true;
        if (in.down & B) break;
        if (in.down & Y) {
            started = settings(g), was = -2;
            if (channel) seen = 21;
        }
        if (in.down & X && link) {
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
