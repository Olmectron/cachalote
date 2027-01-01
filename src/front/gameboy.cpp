#include "gameboy.h"

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include <algorithm>
#include <ctime>
#include <set>

#include "../net/shelf.h"
#include "../version.h"
#include "scroll.h"
#include "theme.h"

using namespace controls;
using namespace ui;

namespace gameboy {
static bool ends(const std::string &s, const char *e) { const size_t n = strlen(e); return s.size() > n && !strcasecmp(s.c_str() + s.size() - n, e); }
static std::string file_of(const std::string &p) { return p.substr(p.rfind('/') + 1); }
static std::string folder_of(const std::string &p) { const size_t bar = p.rfind('/'); return bar == p.npos ? "" : p.substr(0, bar); }
static std::string without_end(const std::string &f) { const size_t dot = f.rfind('.'); return dot == f.npos || dot < f.rfind('/') + 1 ? f : f.substr(0, dot); }
static bool is_game(const std::string &f) { return ends(f, ".gb") || ends(f, ".gbc") || ends(f, ".sgb"); }
static bool is_save(const std::string &f) { return ends(f, ".sav") || ends(f, ".srm") || ends(f, ".ram"); }
static bool is_zip(const std::string &f) { return ends(f, ".zip"); }
static bool less(const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) < 0; }
std::string name(const std::string &path) { return plain_name(without_end(file_of(path)), 60); }

std::string save_name(const std::string &path) {
    std::string out;
    for (const char c : without_end(file_of(path))) {
        const char l = tolower((u8)c);
        if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9')) out += l;
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    if (out.size() > 80) out.resize(80);
    return out.empty() ? "game" : out;
}

struct Entry { std::string name; bool folder; };
static std::vector<Entry> list(const std::string &folder) {
    std::vector<Entry> v;
    if (DIR *d = opendir((folder + "/").c_str())) {
        while (const dirent *e = readdir(d)) if (e->d_name[0] != '.') {
            bool is = e->d_type == DT_DIR;
            if (struct stat s; e->d_type == DT_UNKNOWN && !stat((folder + "/" + e->d_name).c_str(), &s)) is = S_ISDIR(s.st_mode);
            v.push_back({e->d_name, is});
        }
        closedir(d);
    }
    std::sort(v.begin(), v.end(), [](const Entry &a, const Entry &b) { return a.folder != b.folder ? a.folder : less(a.name, b.name); });
    return v;
}
static void seek(const std::string &folder, int deep, bool zips, std::set<std::string> &seen, std::vector<Game> &to) {
    if (!seen.insert(folder).second) return;
    for (const Entry &e : list(folder)) {
        const std::string path = folder + "/" + e.name;
        // (a .zip is looked at only where it says what it is, as there)
        if (e.folder) { if (deep) seek(path, deep - 1, zips || !strcasecmp(e.name.c_str(), "gb") || !strcasecmp(e.name.c_str(), "gbc"), seen, to); }
        else if (is_game(e.name) || (zips && is_zip(e.name))) to.push_back({path});
    }
}
std::vector<Game> of_toronja(const std::string &root) {
    const std::string its = root + "/3ds-nx";
    struct stat s;
    if (stat(its.c_str(), &s)) return {};
    std::vector<Game> v;
    std::set<std::string> seen;
    for (const char *f : {"/3ds-nx/roms", "/roms/gb", "/roms/gbc", "/roms", "/gb", "/gbc", "/gba"}) seek(root + f, 3, ends(f, "/gb") || ends(f, "/gbc"), seen, v);
    if (FILE *f = fopen((its + "/folders.txt").c_str(), "r")) {
        char line[512];
        while (fgets(line, sizeof line, f)) {
            std::string l = line;
            while (!l.empty() && (u8)l.back() <= ' ') l.pop_back();
            const size_t is = l.find('=');
            if (l.compare(0, 6, "folder") || is == l.npos) continue;
            const size_t from = l.find_first_not_of(' ', is + 1);
            if (from != l.npos && l[from] == '/') seek(root + l.substr(from), 3, false, seen, v);  // (the card's: a drive on USB may not be there)
        }
        fclose(f);
    }
    std::sort(v.begin(), v.end(), [](const Game &a, const Game &b) { return less(file_of(a.path), file_of(b.path)); });
    return v;
}
std::vector<Save> saves_of(const std::string &root, const std::string &home, const std::string &game) {
    std::vector<Save> v;
    const auto add = [&](const std::string &p, const char *from) {
        struct stat s;
        if (!stat(p.c_str(), &s) && !S_ISDIR(s.st_mode) && std::none_of(v.begin(), v.end(), [&](const Save &x) { return !strcasecmp(x.path.c_str(), p.c_str()); })) v.push_back({p, from});
    };
    const std::string its = save_name(game), there = root + "/3ds-nx/saves/gb", base = without_end(game);
    add(there + "/" + its + ".sav", "Toronja Loader's");
    for (const Entry &e : list(there)) if (!e.folder && is_save(e.name) && !e.name.compare(0, its.size(), its)) add(there + "/" + e.name, "Toronja Loader's");
    for (const char *e : {".sav", ".srm", ".SAV"}) add(base + e, "Beside the game");
    for (const char *e : {".sav", ".srm"}) add(home + "/transfer/" + file_of(base) + e, "In cachalote/transfer");
    return v;
}

// ---- the screens
namespace {
enum { BACK = -1, SECTION = -2, END = -3, AGAIN = -4 };
struct Asks {
    const FrontHost &host;
    const std::function<void(const u32 *)> &show;
    const bool playing;
    ui::Screen s;
    std::vector<std::string> abouts;
    std::vector<u32> px = std::vector<u32>(1280 * 720);
    Input in;
    Scroll scroll;
    bool first = true;
    std::function<bool()> stale;  // what's shown isn't so any more: AGAIN
    void rows(std::vector<ui::Row> r, std::vector<std::string> a) { s.rows = std::move(r), abouts = std::move(a), s.item = 0; }
    // The row that was chosen, or what else was asked
    int ask() {
        Canvas c{px.data()};
        const int m = s.sections.size();
        for (bool changed = true;;) {
            const int n = s.rows.size();
            if (changed) {
                s.item = std::clamp(s.item, 0, std::max(0, n - 1)), s.in_rows &= n > 0;
                s.about.clear();
                if (const size_t k = s.in_rows || m < 2 ? s.item : abouts.size() - 1; k < abouts.size()) s.about.push_back({abouts[k]});
                s.corner = "Cachalote " VERSION, s.painted = true, s.bg = S_BG;
                s.help = s.in_rows ? "A  Choose    B  Back" : "A  Go in    B  Back";
                if (playing) c.clear(), c.glass(0, 0, 1280, 720, 0, S_BG, 243);
                else theme::paint(c.px);
                ui::draw(c, s), show(c.px), changed = false;
            } else if (stale && stale()) return AGAIN;
            else show(nullptr);
            u32 held = 0;
            Touch t;
            if (!host.read(held, t)) return END;
            if (std::exchange(first, false)) in.held = held;
            in.next(held, t);
            if (scroll.keys(in, s)) changed = true;
            u32 down = in.down;
            if (!(down & (A | B | L | R | ZL | ZR)) && !in.moves && in.tap_x < 0) continue;
            changed = true;
            if (in.tap_x >= 0) {
                const ui::Hit h = ui::hit(s, in.tap_x, in.tap_y);
                if (h.kind == ui::Hit::BACK) down |= B;
                else if (h.kind == ui::Hit::SECTION) { s.section = h.index, s.in_rows = false; return SECTION; }
                else if (h.kind == ui::Hit::ROW) { s.in_rows = true, s.item = h.index; return h.index; }
            }
            if (down & (L | ZL | R | ZR) && m > 1) { s.section = (s.section + (down & (L | ZL) ? m - 1 : 1)) % m; return SECTION; }
            if (!s.in_rows) {
                if (down & B) return BACK;
                if (in.moves & (UP | DOWN)) { s.section = (s.section + (in.moves & UP ? m - 1 : 1)) % m; return SECTION; }
                if (down & A || in.moves & RIGHT) s.in_rows = n > 0, s.item = 0;
            } else if (down & B) {
                if (m < 2) return BACK;
                s.in_rows = false;
            } else if (in.moves & (UP | DOWN)) s.item = (s.item + (in.moves & UP ? n - 1 : 1)) % n;
            else if (down & A) return s.item;
        }
    }
};
std::string when(const std::string &path) {
    struct stat s;
    if (stat(path.c_str(), &s)) return "";
    const time_t t = s.st_mtime;
    char b[32]{};
    if (const tm *l = t > 86400 * 3650 ? localtime(&t) : nullptr) strftime(b, sizeof b, "%Y-%m-%d %H:%M", l);
    return b;
}
// Goes through the folders from there. 1: a file was chosen; 0: nothing; -1: the program must end
int go_through(Asks &a, std::string where, const std::string &top, bool (*wanted)(const std::string &), const char *what, std::string &chosen) {
    a.s.sections = {"Folders"}, a.s.section = 0;
    for (std::string from;;) {
        std::vector<Entry> v;
        if (where.size() > top.size()) v.push_back({"..", true});
        for (Entry &e : list(where)) if (e.folder || wanted(e.name)) v.push_back(std::move(e));
        std::vector<ui::Row> rows;
        std::vector<std::string> about;
        const std::string here = where.size() <= top.size() ? "The card itself." : "In " + plain_name(where.substr(top.size()), 90) + ".";
        int at = 0;
        for (const Entry &e : v) {
            if (e.name == from) at = rows.size();
            rows.push_back({e.name == ".." ? "Up" : plain_name(e.name, 60), e.folder ? "folder" : ""}), about.push_back(here + " " + what);
        }
        if (v.empty()) about.push_back(here + " There's nothing in it.");
        a.rows(rows, about), a.s.item = at, a.s.in_rows = true;
        const int k = a.ask();
        if (k == END) return -1;
        if (k == BACK || k < 0) return 0;
        if (v[k].name == "..") from = file_of(where), where = folder_of(where);
        else if (v[k].folder) from.clear(), where += "/" + v[k].name;
        else return chosen = where + "/" + v[k].name, 1;
    }
}
// ---- what another console lends (net/shelf.h)
void lent_rows(const shelf::Seen &now, std::vector<ui::Row> &rows, std::vector<std::string> &about) {
    const auto add = [&](const std::string &l, const std::string &v, const std::string &a, u32 color = S_VALUE) { rows.push_back({l, v, color}), about.push_back(now.said.empty() ? a : a + " " + now.said); };
    switch (now.state) {
        case shelf::OFF:
            add("By local wireless", "LDN", "The other console needs a Toronja Loader that lends its Game Boy games, with that open. While it's used, this one isn't on the internet.");
            add("By the network", "", "The same, with both consoles on the same network.");
            break;
        case shelf::OPENING: add("A moment", "", "It's being opened."); break;
        case shelf::GOING: add("Going to " + plain_name(now.whose, 30), "", "A moment."); break;
        case shelf::LOOKING:
            for (const std::string &r : now.rooms) add(plain_name(r, 40), "lends its games", "Press A to see them.");
            add("Stop looking", now.rooms.empty() ? "nobody yet" : "", "The ones that lend their games appear here.");
            break;
        case shelf::READY:
            for (const shelf::Game &g : now.games)
                add(plain_name(g.name, 60), g.saves.empty() ? "no save" : g.saves.size() > 1 ? std::to_string(g.saves.size()) + " saves" : "1 save",
                    (g.saves.empty() ? "It hasn't been played there yet: there's nothing of it to be read." : "Its save is from " + g.saves[0].when + ".") + std::string(" Of ") + plain_name(now.whose, 30) + ".", g.saves.empty() ? S_DIM : S_VALUE);
            add("Leave " + plain_name(now.whose, 30), "", now.games.empty() ? "There are no Game Boy games there." : "What was lent isn't there any more the next time this game begins.");
            break;
        case shelf::TAKING: add("It's coming", std::to_string(now.got) + " %", "The game and its save are kept in cachalote/transfer/lent. What this game changes in the save goes back by itself."); break;
        case shelf::AWAY:
            add(plain_name(now.whose, 30) + " isn't there", "", "It's being looked for.");
            add("Look for another", "", "What was lent isn't there any more the next time this game begins.");
            break;
    }
}
// False: the program must end
bool go_lent(Asks &a, const FrontHost &host, const shelf::Seen &now, int k, u32 &taken) {
    switch (now.state) {
        case shelf::OFF: shelf::open(host.home, k == 0); break;
        case shelf::LOOKING: if (k < (int)now.rooms.size()) shelf::go(k); else shelf::close(); break;
        case shelf::AWAY: if (k == 1) shelf::close(); break;
        case shelf::READY: {
            if (k >= (int)now.games.size()) { shelf::close(); break; }
            const shelf::Game &g = now.games[k];
            std::vector<ui::Row> rows;
            std::vector<std::string> about;
            for (const shelf::Save &s : g.saves) rows.push_back({plain_name(s.name, 44), s.when}), about.push_back("In " + plain_name(now.whose, 30) + ".");
            rows.push_back({"A new one", ""}), about.push_back("Empty, as a cartridge that was never played.");
            const int page = a.s.section, item = a.s.item;
            const auto stale = std::exchange(a.stale, nullptr);
            a.s.sections = {plain_name(g.name, 17)}, a.s.section = 0, a.rows(rows, about), a.s.in_rows = true;
            const int s = a.ask();
            a.s.section = page, a.s.item = item, a.s.in_rows = true;
            if (s == END) return false;
            if (s >= 0) taken = now.taken, shelf::take(k, s < (int)g.saves.size() ? s : -1);
            break;
        }
        default: break;
    }
    return true;
}
}  // namespace
}  // namespace gameboy

bool choose_gameboy(const FrontHost &host, const std::function<void(const u32 *)> &show, bool playing, int player, std::string &game, std::string &save) {
    using namespace gameboy;
    Asks a{host, show, playing};
    a.s.title = "Transfer Pak, player " + std::to_string(player + 1);
    const std::string ours = host.home + "/transfer";
    mkdir(ours.c_str(), 0777), mkdir((ours + "/before").c_str(), 0777);
    std::vector<Game> its;
    if (!k_desk) its = of_toronja(host.root);
    enum { ITS, OTHERS, LENT };
    std::vector<int> pages;
    if (!its.empty()) pages.push_back(ITS);
    pages.push_back(OTHERS);
    if (shelf::k_there) pages.push_back(LENT);
    static constexpr const char *k_pages[] = {"Toronja Loader", "Folders", "Another console"};
    bool again = false;
    u32 taken = ~0u;
    for (int page = 0;;) {
        const int was_item = a.s.item;
        const shelf::Seen now = pages[page] == LENT ? shelf::seen() : shelf::Seen();
        if (pages[page] == LENT && taken != ~0u && now.taken != taken) return game = now.game, save = now.save, true;
        if (now.state != shelf::TAKING && now.state != shelf::READY) taken = ~0u;
        a.stale = pages[page] == LENT ? std::function<bool()>([c = now.changes, got = now.got] { const shelf::Seen s = shelf::seen(); return s.changes != c || s.got != got; }) : nullptr;
        // the game
        a.s.sections.clear(), a.s.section = page;
        for (const int p : pages) a.s.sections.push_back(k_pages[p]);
        std::vector<ui::Row> rows;
        std::vector<std::string> about;
        if (pages[page] == ITS) for (const Game &g : its) {
            const std::vector<Save> s = saves_of(host.root, host.home, g.path);
            rows.push_back({name(g.path), s.empty() ? "no save" : s.size() > 1 ? std::to_string(s.size()) + " saves" : "1 save", s.empty() ? S_DIM : S_VALUE});
            about.push_back(s.empty() ? "It hasn't been played there yet: there's nothing of it to be read." : "Its save is from " + when(s[0].path) + ".");
        } else if (pages[page] == LENT) lent_rows(now, rows, about);
        else {
            rows = {{"Choose in the folders", ""}, {"None", ""}};
            about = {"It begins in cachalote/transfer, and from there you can go to any other.", "Nothing goes in the Transfer Pak."};
        }
        about.push_back(pages[page] == ITS ? "The games of its list, on this same card." : pages[page] == LENT ? "The games of another console with Toronja Loader, by local wireless or by the network." : "Any .gb or .gbc of the card, or in a .zip.");
        const bool was = a.s.in_rows;
        a.rows(rows, about);
        if (pages.size() == 1) a.s.in_rows = true;
        else a.s.in_rows = was && again;
        if (again) a.s.item = was_item;
        again = false;
        int k = a.ask();
        if (k == END) return false;
        if (k == BACK) return true;
        page = a.s.section;
        if (k == SECTION) continue;
        if (again = pages[page] == LENT; again) {
            if (k != AGAIN && !go_lent(a, host, now, k, taken)) return false;
            continue;
        }
        std::string g;
        if (pages[page] == ITS) g = its[k].path;
        else if (k == 1) return game.clear(), save.clear(), true;
        else if (const int got = go_through(a, ours, host.root, [](const std::string &f) { return is_game(f) || is_zip(f); }, "A Game Boy's game: .gb, .gbc, or in a .zip.", g); got < 0) return false;
        else if (!got) continue;
        // and its save
        const std::vector<Save> s = saves_of(host.root, host.home, g);
        rows.clear(), about.clear();
        for (const Save &x : s) rows.push_back({plain_name(file_of(x.path), 44), when(x.path)}), about.push_back(x.from + ".");
        rows.push_back({"Another file", ""}), about.push_back("It begins in cachalote/transfer, and from there you can go to any other: .sav or .srm.");
        rows.push_back({"A new one", ""}), about.push_back("Empty, as a cartridge that was never played. It's kept in cachalote/transfer.");
        a.s.sections = {plain_name(name(g), 17)}, a.s.section = 0, a.rows(rows, about), a.s.in_rows = true;
        k = a.ask();
        if (k == END) return false;
        if (k < 0) continue;
        std::string is;
        if (k < (int)s.size()) is = s[k].path;
        else if (k == (int)s.size()) {
            const int got = go_through(a, ours, host.root, is_save, "A save of that game: .sav or .srm.", is);
            if (got < 0) return false;
            if (!got) continue;
        } else {
            const std::string first = ours + "/" + file_of(without_end(g));
            struct stat there;
            is = first + ".sav";
            for (int n = 2; !stat(is.c_str(), &there); n++) is = first + "-" + std::to_string(n) + ".sav";
        }
        return game = g, save = is, true;
    }
}
