#include "games.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>

#include "../../n64/rom.h"
#include "../../wiiu/about.h"
#include "../hw/platform.h"
#include "../icon/seen.h"
#include "../icon/shot.h"
#include "host.h"
#include "picture.h"

static bool ends(const std::string &s, const char *with) { const size_t n = strlen(with); return s.size() > n && !strcasecmp(s.c_str() + s.size() - n, with); }
bool is_game(const std::string &file) {
    if (file.empty() || file[0] == '.') return false;
    const std::string f = short_name(file);
    for (const char *x : {".iso", ".gcm", ".ciso", ".wbfs", ".rvz", ".wia", ".wad", ".dol", ".elf"}) if (ends(f, x)) return true;
    return is_cafe_file(f) || n64::named_as_rom(f);  // (a .zip may have something else in it: that's seen later)
}

std::vector<std::string> Games::folders() const {
    std::vector<std::string> v;
    if (FILE *f = fopen((home + "/folders.txt").c_str(), "r")) {
        char line[1024];
        while (fgets(line, sizeof line, f)) {
            std::string s = line;
            while (!s.empty() && (u8)s.back() < ' ') s.pop_back();
            if (!s.empty()) v.push_back(s);
        }
        fclose(f);
    }
    return v;
}
static void write_folders(const std::string &file, const std::vector<std::string> &v) {
    if (FILE *f = fopen(file.c_str(), "w")) { for (const std::string &s : v) fprintf(f, "%s\n", s.c_str()); fclose(f); }
}
void Games::drop_folder(const std::string &path) const {
    auto v = folders();
    if (std::erase_if(v, [&](const std::string &s) { return s == path || s.starts_with(path + "/"); })) write_folders(home + "/folders.txt", v);
}
void Games::add_folder(const std::string &path) const {
    const auto v = folders();
    if (path == home + "/games" || std::find(v.begin(), v.end(), path) != v.end()) return;
    if (FILE *f = fopen((home + "/folders.txt").c_str(), "a")) fprintf(f, "%s\n", path.c_str()), fclose(f);
}

bool look_in(const std::string &folder, std::vector<places::Entry> &to, std::string &why) {
    if (folder.starts_with("net:")) {
        const std::string in = folder.size() > 5 ? folder.substr(5) : "";
        if (in.empty()) for (const places::Where &w : places::book()) to.push_back({w.name, true, 0});
        return in.empty() || !places::look(in, to, why);
    }
    DIR *d = opendir((folder + "/").c_str());
    if (!d) return why = folder.starts_with("usb:") ? "no drive answered: is it plugged in?" : "it isn't there", false;
    while (const dirent *e = readdir(d)) {
        struct stat st{};
        if (e->d_name[0] != '.') to.push_back({e->d_name, e->d_type == DT_DIR || (e->d_type != DT_REG && !stat((folder + "/" + e->d_name).c_str(), &st) && S_ISDIR(st.st_mode)), ~0ull});
    }
    return closedir(d), true;
}
// The games in a folder and in those inside it. False: it can't be looked in
static bool games_in(const std::string &folder, u32 deep, std::vector<Game> &to, std::string &why, const std::atomic<bool> *stopping = nullptr) {
    std::vector<places::Entry> all;
    if (!look_in(folder, all, why)) return false;
    std::vector<std::string> inside;
    for (const places::Entry &e : all) {
        if (stopping && *stopping) break;
        const std::string &n = e.name, path = folder + "/" + n;
        struct stat st{};
        if (n.empty() || n[0] == '.') continue;
        if (e.dir) { if (!is_cafe_folder(path)) { inside.push_back(path); continue; } }
        else if (!is_game(n)) continue;
        Game g;
        g.path = path, g.file = short_name(n), g.name = g.file.substr(0, g.file.rfind('.')), g.program = ends(g.file, ".dol") || ends(g.file, ".elf"), g.cartridge = n64::named_as_rom(g.file);
        if (ends(g.name, ".nkit")) g.name.resize(g.name.size() - 5);
        g.cafe = e.dir || is_cafe_file(n), g.size = e.dir ? 0 : e.size != ~0ull ? e.size : !stat(path.c_str(), &st) ? st.st_size : 0;
        if (g.cafe && !g.size) g.name = g.file;
        if (ends(n, ".part0")) for (u32 k = 1; !stat((path.substr(0, path.size() - 1) + std::to_string(k)).c_str(), &st); k++) g.size += st.st_size;
        to.push_back(std::move(g));
    }
    if (deep) for (const std::string &f : inside) if (!stopping || !*stopping) games_in(f, deep - 1, to, why, stopping);
    return true;
}
void Games::look(bool wait) {
    stop(), later.clear(), note.clear();
    { std::lock_guard l(mutex); found.clear(); }
    std::vector<Game> before, now;
    std::string why;
    before.swap(all);
    for (Game &g : rest) before.push_back(std::move(g));
    rest.clear();
    games_in(home + "/games", 1, now, why);
    for (const std::string &f : folders()) {
        if (wait || !far(f)) { games_in(f, 1, now, why); continue; }
        later.push_back(f);  // (what was there the last time, meanwhile)
        for (Game &g : before) if (g.path.starts_with(f + "/")) now.push_back(std::move(g)), g.path.clear();
    }
    for (Game &g : now) {
        if (std::any_of(all.begin(), all.end(), [&](const Game &o) { return o.path == g.path; })) continue;
        for (Game &o : before) if (o.path == g.path && o.size == g.size && o.state == Game::KNOWN) { g = std::move(o); break; }
        all.push_back(std::move(g));
    }
    std::sort(all.begin(), all.end(), [](const Game &a, const Game &b) { return strcasecmp(a.name.c_str(), b.name.c_str()) < 0; });
    fold();
}
// A game on two discs is one in the list. (What says so is the discs' own headers: the same code, and which of them each is)
void Games::fold() {
    for (size_t k = 0; k < all.size(); k++) {
        const Game &g = all[k];
        if (g.state != Game::KNOWN || !g.disc || g.id.empty()) continue;
        Game *first = nullptr;
        for (Game &o : all) if (o.state == Game::KNOWN && o.id == g.id && o.disc < g.disc && (!first || o.disc < first->disc)) first = &o;
        if (first) first->discs++, rest.push_back(g), all.erase(all.begin() + k), k--;
    }
}
std::unique_ptr<Disc> Games::next_disc(const Disc &now) {
    std::unique_ptr<Disc> best;
    if (all.empty()) look(true);
    const auto after = [&](int n) { return (n - now.number + 255) % 255; };  // (after the last one, the first)
    for (const auto *in : {&all, &rest}) for (const Game &g : *in) {
        if (g.program || g.cafe || g.cartridge || (g.state == Game::KNOWN && g.id != now.id)) continue;
        std::string why;
        auto d = open_disc(g.path, home + "/common.key", why);
        if (d && !strcmp(d->id, now.id) && d->number != now.number && (!best || after(d->number) < after(best->number))) best = std::move(d);
    }
    return best;
}

// ---- what was read other times: a file for each, named after the game's own and its size (a Wii U's, after where it is: whole discs are all as large,
// and those who make them call them all "game")
std::string Games::kept(const Game &g) const {
    u64 h = 14695981039346656037ull ^ g.size;
    for (char c : g.cafe ? g.path : g.file) h = (h ^ (u8)c) * 1099511628211ull;
    char name[32];
    snprintf(name, sizeof name, g.cafe ? "/cache/%016llx.cafe" : "/cache/%016llx.game", (unsigned long long)h);
    return home + name;
}
static constexpr u32 k_kind = 0x32474754;  // goes up when the file, or how pictures are made, changes
bool Games::load(Game &known) const {
    FILE *f = fopen(kept(known).c_str(), "rb");
    if (!f) return false;
    Game g = known;
    u32 head[6];
    bool good = fread(head, 4, 6, f) == 6 && head[0] == k_kind;
    std::string *const texts[4] = {&g.id, &g.name, &g.maker, &g.about};
    for (u32 k = 0; k < 4 && good; k++) good = head[2 + k] < 4096 && (texts[k]->resize(head[2 + k]), fread(texts[k]->data(), 1, head[2 + k], f) == head[2 + k]);
    g.wii = head[1] & 1, g.disc = head[1] >> 8 & 255;
    if (good && head[1] & 2) g.picture.resize(list::PIC_W * list::PIC_H), good = fread(g.picture.data(), 4, g.picture.size(), f) == g.picture.size();
    fclose(f);
    if (good) g.state = Game::KNOWN, known = std::move(g);
    return good;
}
void Games::save(const Game &g) const {
    mkdir((home + "/cache").c_str(), 0777);
    FILE *f = fopen(kept(g).c_str(), "wb");
    if (!f) return;
    const u32 head[6] = {k_kind, (u32)g.wii | (u32)!g.picture.empty() << 1 | (u32)g.disc << 8, (u32)g.id.size(), (u32)g.name.size(), (u32)g.maker.size(), (u32)g.about.size()};
    fwrite(head, 4, 6, f);
    for (const std::string *t : {&g.id, &g.name, &g.maker, &g.about}) fwrite(t->data(), 1, t->size(), f);
    fwrite(g.picture.data(), 4, g.picture.size(), f), fclose(f);
}

// A GameCube's picture is three times as wide as tall: its first and last rows' colors go on above and below it
static std::vector<u32> widen(const std::vector<u32> &from) {
    std::vector<u32> to(list::PIC_W * list::PIC_H);
    u32 edge[2];
    for (u32 e = 0; e < 2; e++) {
        u32 sum[3]{}, n = 0;
        for (u32 x = 0; x < 96; x++) if (const u32 p = from[(e ? 31 * 96 : 0) + x]; p >> 24) { n++; for (u32 b = 0; b < 3; b++) sum[b] += p >> 8 * b & 255; }
        edge[e] = 0xFF000000;
        for (u32 b = 0; b < 3; b++) edge[e] |= (n ? sum[b] / n : 0x40) << 8 * b;
    }
    constexpr u32 tall = list::PIC_W / 3, above = (list::PIC_H - tall) / 2;
    for (u32 y = 0; y < list::PIC_H; y++) for (u32 x = 0; x < list::PIC_W; x++) {
        u32 &p = to[y * list::PIC_W + x];
        const float t = (float)y / list::PIC_H;
        p = theme::mix(edge[0], edge[1], t);
        if (y < above || y >= above + tall) continue;
        // (between its points)
        const float u = std::clamp((x + 0.5f) * 96 / list::PIC_W - 0.5f, 0.0f, 95.0f), v = std::clamp((y - above + 0.5f) * 32 / tall - 0.5f, 0.0f, 31.0f);
        const u32 i = (u32)u, j = (u32)v, i1 = std::min(95u, i + 1), j1 = std::min(31u, j + 1);
        const auto at = [&](u32 a, u32 b) { const u32 q = from[b * 96 + a]; return q >> 24 ? q | 0xFF000000 : p; };
        p = theme::mix(theme::mix(at(i, j), at(i1, j), u - i), theme::mix(at(i, j1), at(i1, j1), u - i), v - j);
    }
    return to;
}

// A cartridge has no picture of its own: the last one that was seen of it, its middle
static void last_seen(const std::string &home, Game &g) {
    icon::Shot s;
    std::string why;
    if (!g.cartridge || !picture::read(icon::seen_file(home, g.path), s.w, s.h, s.px, why)) return;
    const icon::Shot t = icon::small_of(s, list::PIC_W, list::PIC_H * 2);
    if (t.w != (int)list::PIC_W || t.h < (int)list::PIC_H) return;
    const auto from = t.px.begin() + (size_t)(t.h - list::PIC_H) / 2 * list::PIC_W;
    g.picture.assign(from, from + list::PIC_W * list::PIC_H);
}

void Games::read(const u16 *font) {
    if (thread.joinable()) return;
    std::vector<Game> todo;
    for (const Game &g : all) if (g.state == Game::UNKNOWN) todo.push_back(g);
    if (todo.empty() && later.empty()) return;
    stopping = false, done = false;
    thread = std::thread([this, font, todo = std::move(todo), far = later, known = all]() mutable {
        plat_worker_starts();
        const auto give = [&](Game &&g, std::unique_ptr<WiiLayout> icon) { std::lock_guard l(mutex); found.push_back({std::move(g), std::move(icon)}); };
        for (Game &g : todo) if (!stopping && load(g)) last_seen(home, g), give(std::move(g), nullptr), g.file.clear();  // first what's known: that's quick
        for (const std::string &f : far) {
            if (stopping) break;
            Found a;
            a.folder = f;
            if (games_in(f, 1, a.in, a.why, &stopping)) a.why.clear();
            for (Game &g : a.in) if (std::none_of(known.begin(), known.end(), [&](const Game &o) { return o.path == g.path && o.size == g.size && o.state == Game::KNOWN; })) load(g), todo.push_back(g);
            if (!stopping) { std::lock_guard l(mutex); found.push_back(std::move(a)); }
        }
        for (Game &g : todo) {
            if (stopping) break;
            if (g.state == Game::KNOWN) continue;
            if (g.file.empty()) continue;
            std::unique_ptr<WiiLayout> icon;
            if (g.program) g.state = Game::KNOWN;
            else if (g.cartridge) {
                n64::Rom r;
                if (n64::open_rom(g.path, r, g.why, true)) g.state = Game::KNOWN, g.id = r.id, save(g), last_seen(home, g);
                else g.state = Game::BAD;
            }
            else if (g.cafe) {
                AboutCafe a;
                if (about_cafe(g.path, home, a, &g.picture, list::PIC_W, list::PIC_H, CAFE_ICON)) {
                    g.state = Game::KNOWN, g.id = a.id, g.maker = a.maker;
                    if (!a.name.empty()) g.name = a.name;
                    save(g);
                } else g.state = Game::BAD, g.why = a.why;
            }
            else if (const auto d = open_disc(g.path, home + "/common.key", g.why)) {
                Banner b;
                g.state = Game::KNOWN, g.wii = d->wii, g.id = d->id, g.disc = d->number;
                if (read_banner(*d, b)) {
                    if (!b.name.empty()) g.name = b.name;
                    g.maker = b.maker, g.about = b.about;
                    if (!b.picture.empty()) g.picture = widen(b.picture);
                    if (icon = std::make_unique<WiiLayout>(); b.icon.empty() || !icon->load(b.icon, font)) icon.reset();
                } else if (!d->title.empty()) g.name = d->title;
                if (!icon) save(g);
            } else g.state = Game::BAD;
            give(std::move(g), std::move(icon));
        }
        done = true;
    });
}
void Games::stop() {
    if (!thread.joinable()) return;
    const int patience = places::g_patience.seconds.exchange(0);  // (nor is a server waited for)
    stopping = true, thread.join(), stopping = false, done = true, places::g_patience.seconds = patience;
}

u64 picture_now(const Stage &stage, WiiLayout &l, float seen_width, float seen_height, u32 tw, u32 th, std::vector<u32> &p) {
    std::vector<u8> seen;
    u32 w = 0, h = 0;
    u64 detail = 1;
    if (!stage.look(l, seen_width, seen_height, seen, w, h) || w < tw || h < th) return 0;
    p.assign(tw * th, 0xFF000000);
    for (u32 y = 0; y < th; y++) for (u32 x = 0; x < tw; x++) {
        u32 sum[3]{}, n = 0;
        for (u32 j = y * h / th; j < (y + 1) * h / th; j++) for (u32 i = x * w / tw; i < (x + 1) * w / tw; i++, n++) for (u32 b = 0; b < 3; b++) sum[b] += seen[4 * (j * w + i) + b];
        u32 &q = p[y * tw + x];
        for (u32 b = 0; b < 3; b++) q |= sum[b] / std::max(1u, n) << 8 * b;
        if (x) for (u32 b = 0; b < 24; b += 8) detail += std::abs((int)(q >> b & 255) - (int)(p[y * tw + x - 1] >> b & 255));
    }
    return detail;
}
// Of what its icon does with time, the moment with the most to see
static std::vector<u32> best_picture(const Stage &stage, WiiLayout &l) {
    std::vector<u32> best;
    u64 most = 0;
    stage.put(l, Stage::SECOND);  // (beside a channel's, which may be seen now)
    for (u32 k = 0; k < 6; k++) {
        std::vector<u32> p;
        const u64 detail = picture_now(stage, l, 170, 96, list::PIC_W, list::PIC_H, p);
        if (!detail) break;
        if (detail > most * 11 / 10 || best.empty()) most = detail, best.swap(p);
        for (u32 n = 0; n < 60; n++) l.step();
    }
    return best;
}
bool Games::take(const Stage &stage) {
    bool some = false;
    for (u32 drawn = 0; !drawn;) {
        Found f;
        {
            std::lock_guard l(mutex);
            if (found.empty()) break;
            f = std::move(found.front()), found.pop_front();
        }
        some = true;
        if (!f.folder.empty()) {
            if (!f.why.empty()) note = f.folder.substr(f.folder.starts_with("net:/") ? 5 : 0) + ": " + f.why;
            for (auto *v : {&all, &rest}) std::erase_if(*v, [&](const Game &g) { return g.path.starts_with(f.folder + "/") && std::none_of(f.in.begin(), f.in.end(), [&](const Game &o) { return o.path == g.path && o.size == g.size; }); });
            for (Game &g : f.in) if (std::none_of(all.begin(), all.end(), [&](const Game &o) { return o.path == g.path; }) && std::none_of(rest.begin(), rest.end(), [&](const Game &o) { return o.path == g.path; })) all.push_back(std::move(g));
            continue;
        }
        if (f.icon) f.g.picture = best_picture(stage, *f.icon), save(f.g), drawn++;  // (one each time: that's felt)
        if (f.g.state == Game::BAD && f.g.cartridge && ends(f.g.file, ".zip")) { std::erase_if(all, [&](const Game &g) { return g.path == f.g.path; }); continue; }  // (nothing for these consoles)
        for (Game &g : all) if (g.path == f.g.path) { g = std::move(f.g); break; }
    }
    if (!some) return false;
    fold();
    if (done) {  // the names are all here: in their order
        std::lock_guard l(mutex);
        if (found.empty()) std::stable_sort(all.begin(), all.end(), [](const Game &a, const Game &b) { return strcasecmp(a.name.c_str(), b.name.c_str()) < 0; });
    }
    return true;
}
