// A game's icon in the console's HOME menu: the pictures it can have, the one chosen as it will be there, and its name. The chooser opens at once
// with what there is; the rest joins as it comes, from the disc, from the net and from the card.
#include "../icon/game.h"
#include "../hw/platform.h"
#include "../../wiiu/about.h"
#include "front.h"
#include "picture.h"

using namespace controls;
using namespace ui;
using icon::Shot;

namespace {
std::string stem(const std::string &file) { return file.substr(0, file.rfind('.')); }
Shot own_picture(const std::string &folder, const std::string &file) {
    Shot s{"cachalote/icons/" + file, 0, 0, {}, false, Shot::OWN};
    std::string why;
    if (!picture::read(folder + "/" + file, s.w, s.h, s.px, why)) return s.what += ": " + why, s.px.clear(), s;
    return s.w > 512 || s.h > 512 ? icon::small_of(s, 512, 512) : s;
}
// Its name, for one with no other picture
Shot name_card(const std::string &name, const std::string &console) {
    constexpr int N = icon::SIDE;
    std::vector<u32> px(1280 * 720);
    Canvas c{px.data()};
    c.rect(0, 0, N, N, S_ROW), c.rect(0, 0, N, 52, S_HI);
    c.text((N - text_w(console)) / 2, 18, console.c_str(), S_INK);
    // (in large letters if they fit: seven across, four lines)
    int large = 2;
    const std::string all = plain_name(name, 90);
    std::vector<std::string> lines = wrap(all.c_str(), 7 * 16);
    size_t longest = 0, letters = 0;
    for (const char l : all) longest = std::max(longest, letters = l == ' ' ? 0 : letters + 1);
    if (longest > 7 || lines.size() > 4) large = 1, lines = wrap(all.c_str(), 15 * 16);
    const int step = 22 * large;
    for (size_t k = 0; k < lines.size(); k++) c.text((N - text_w(lines[k], large)) / 2, 156 - step * (int)lines.size() / 2 + step * (int)k, lines[k].c_str(), S_ROW_TEXT, large);
    Shot s{"Its name", N, N, std::vector<u32>(N * N), true, Shot::NAME};
    for (int y = 0; y < N; y++) std::copy_n(&px[y * 1280], N, &s.px[y * N]);
    return s;
}
// The front of a box's whole paper: its right part, as wide for its height as the boxes are
void only_front(Shot &s) {
    const int w = std::min(s.w, (int)std::lround(s.h * 160 / 224.0));
    std::vector<u32> px((size_t)w * s.h);
    for (int y = 0; y < s.h; y++) std::copy_n(&s.px[(size_t)y * s.w + s.w - w], w, &px[(size_t)y * w]);
    s.w = w, s.px.swap(px);
}

// What's looked for meanwhile
struct Finder {
    std::mutex mutex;
    std::vector<Shot> found;                   // not in the list yet
    std::unique_ptr<WiiLayout> channel;        // for who has the graphics chip to draw it
    std::atomic<bool> stop = false, covers = false, reading = true;
    std::unique_ptr<icon::Net> net;
    std::vector<std::thread> threads;

    void add(Shot &&s) { const std::lock_guard l(mutex); found.push_back(std::move(s)); }
    Finder(const Game &g, const std::string &home, const u16 *font, const std::vector<std::string> &files, std::unique_ptr<icon::Net> n) : net(std::move(n)) {
        threads.emplace_back([=, this] {
            plat_worker_starts();
            // (a Wii U's icon is what its own console's menu has: it goes before what others made of it)
            if (g.cafe) for (CafeImage &i : cafe_images(g.path, home)) add({i.what, (int)i.w, (int)i.h, std::move(i.px), false, i.w == i.h ? Shot::CHOSEN : Shot::CHANNEL});
            for (const std::string &f : files) if (!stop) add(own_picture(home + "/icons", f));
            std::string why;
            if (const auto d = stop || g.cafe || g.cartridge ? nullptr : open_disc(g.path, home + "/common.key", why)) {
                for (Shot &s : icon::of_saves(home, *d)) add(std::move(s));
                Banner b;
                if (!stop && read_banner(*d, b)) {
                    if (!b.picture.empty()) add({"The disc's own picture", 96, 32, b.picture, true, Shot::ICON});
                    if (auto l = std::make_unique<WiiLayout>(); !b.channel.empty() && !stop && l->load(b.channel, font)) { const std::lock_guard k(mutex); channel = std::move(l); }
                    for (auto [from, most] : {std::pair{&b.channel, 3}, {&b.icon, 1}}) if (!stop) for (Shot &s : icon::of_archive(*from, "A picture of its channel", most)) add(std::move(s));
                }
                if (!stop) for (Shot &s : icon::of_disc(*d, 3, stop)) add(std::move(s));
            }
            reading = false;
        });
        if (net) covers = true, threads.emplace_back([=, this] {
            plat_worker_starts();
            std::string why;
            const auto one = [&](icon::Cover &&c) {
                Shot s{c.what, 0, 0, {}, false, Shot::COVER};
                std::string no;
                if (!picture::read((const u8 *)c.file.data(), c.file.size(), s.w, s.h, s.px, no)) return LOG("[icon] %s: %s\n", c.what.c_str(), no.c_str());
                if (c.open && s.w > s.h) only_front(s);
                add(s.w > 512 || s.h > 512 ? icon::small_of(s, 512, 512) : std::move(s));
            };
            const int n = g.cartridge ? icon::find_covers_64(g.file, g.id, *net, one, why) : icon::find_covers(g.id, g.cafe, *net, one, why);
            LOG("[icon] %d covers %s\n", n, why.c_str()), covers = false;
        });
    }
    ~Finder() {
        stop = true;
        if (net) net->stop();
        for (std::thread &t : threads) t.join();
    }
};
// Of what its channel shows with time, the moment with the most to see, and another if it's quite different
struct Moments {
    std::unique_ptr<WiiLayout> l;
    u32 at = 0;
    struct One { u64 detail; Shot s; };
    std::vector<One> all;
    static constexpr int W = 512, H = 288;
    void step(const Stage &stage, Finder &f) {  // a little each time
        if (!l) {
            const std::lock_guard k(f.mutex);
            if (!(l = std::move(f.channel))) return;
            stage.put(*l, Stage::SECOND), l->begin();
        }
        for (u32 k = 0; k < 40; k++) l->step();
        std::vector<u32> px;
        const u64 detail = picture_now(stage, *l, 608, 456, W, H, px);
        if (detail > 1) all.push_back({detail, {"Its channel", W, H, std::move(px), false, Shot::CHANNEL}});
        if (detail && ++at < 12) return;
        l.reset();
        std::stable_sort(all.begin(), all.end(), [](const One &a, const One &b) { return a.detail > b.detail; });
        const auto apart = [](const Shot &a, const Shot &b) {
            u64 d = 0;
            for (size_t k = 0; k < a.px.size(); k += 7) for (u32 s = 0; s < 24; s += 8) d += std::abs((int)(a.px[k] >> s & 255) - (int)(b.px[k] >> s & 255));
            return d / (a.px.size() / 7 * 3);
        };
        // (where that menu has its buttons there may be nothing)
        int rows = H;
        const auto black = [&](int y) { return std::all_of(all.begin(), all.end(), [&](const One &o) { return std::all_of(&o.s.px[y * W], &o.s.px[y * W] + W, [](u32 p) { return !(p & 0xF0F0F0); }); }); };
        while (!all.empty() && rows > H * 3 / 4 && black(rows - 1)) rows--;
        for (One &o : all) o.s.h = rows, o.s.px.resize(W * rows);
        for (size_t k = 1; k < all.size(); k++) if (all[k].detail * 2 > all[0].detail && apart(all[k].s, all[0].s) > 24) { all[k].s.what += ", later", f.add(std::move(all[k].s)); break; }
        if (!all.empty()) f.add(std::move(all[0].s));
        all.clear();
    }
};
}  // namespace

struct Front::ToHome {
    icon::Shortcut cut;
    std::vector<Shot> shots;
    std::unique_ptr<Finder> finder;
    Moments moments;
};

void Front::put_at(const Shot &p, int x, int y) {
    for (int j = 0; j < p.h; j++) for (int i = 0; i < p.w; i++) {
        const u32 q = p.px[(size_t)j * p.w + i];
        u32 &d = picture[(size_t)(y + j) * 1280 + x + i];
        if (q >> 24) d = Canvas::over(d, q, q >> 24) | 0xFF000000;
    }
}

bool Front::choose_picture(ToHome &h, int &at) {
    constexpr int ACROSS = 5, DOWN_ = 3, W = 232, H = 166, GAP = 12, X0 = 36, Y0 = 100;
    std::vector<Shot> small(h.shots.size());
    int top = 0;
    bool touched = at > 0;
    std::string going_was;
    for (fresh = true;;) {
        std::vector<Shot> more;
        if (h.finder) h.moments.step(stage, *h.finder);
        {
            const std::lock_guard l(h.finder->mutex);
            more.swap(h.finder->found);
        }
        for (Shot &s : more) {
            if (std::any_of(h.shots.begin(), h.shots.end(), [&](const Shot &o) { return o.w == s.w && o.h == s.h && o.px == s.px; })) continue;
            size_t k = 0;
            while (k < h.shots.size() && h.shots[k].place <= s.place) k++;
            h.shots.insert(h.shots.begin() + k, std::move(s)), small.insert(small.begin() + k, Shot()), fresh = true;
            if (touched && (int)k <= at) at++;  // (the cursor stays with its picture)
        }
        const int n = (int)h.shots.size();
        at = std::clamp(at, 0, n - 1), top = std::clamp(top, at / ACROSS - DOWN_ + 1, at / ACROSS);
        const std::string going = h.finder->covers ? "Looking for its covers..." : h.finder->reading || h.moments.l ? "Looking for more..." : "";
        fresh |= going != going_was, going_was = going;
        if (fresh) {
            head(h.cut.name, "Its icon in the HOME menu");
            const int first = top * ACROSS, end = std::min(n, first + ACROSS * DOWN_);
            for (int k = first; k < end; k++) {
                const int x = X0 + (k - first) % ACROSS * (W + GAP), y = Y0 + (k - first) / ACROSS * (H + GAP);
                Shot &p = small[k];
                if (p.what.empty()) p = icon::small_of(h.shots[k], W - 12, H - 12), p.what = "made";
                if (k == at) ring(c, x, y, W, H, S_ROW);
                c.round_rect(x, y, W, H, 7, S_ROW);
                if (p.px.empty()) c.text(x + W / 2 - 8, y + H / 2 - 8, "?", S_ROW_WARN);
                else put_at(p, x + (W - p.w) / 2, y + (H - p.h) / 2);
                zones.push_back({x, y, W, H, 0, k});
            }
            list::List::bar(c, 1262, Y0, DOWN_ * (H + GAP) - GAP, top, DOWN_, (n + ACROSS - 1) / ACROSS);
            const Shot &s = h.shots[at];
            c.text(40, 636, plain_name(s.what, 74 - going.size()).c_str(), s.px.empty() ? S_WARN : S_TEXT);
            c.text(1240 - text_w(going), 636, going.c_str(), S_DIM);
            foot("B  Back     X  SD images     Y  SteamGridDB HOME icons     A  Choose");
        }
        if (!next()) return false;
        const int was = at;
        if (tapped >= 0) { if (tapped == at) in.down |= A; at = tapped; }
        if (in.moves & RIGHT) at = std::min(at + 1, n - 1);
        if (in.moves & LEFT) at = std::max(at - 1, 0);
        if (in.moves & DOWN && at / ACROSS < (n - 1) / ACROSS) at = std::min(at + ACROSS, n - 1);
        if (in.moves & UP && at >= ACROSS) at -= ACROSS;
        touched |= in.down || in.moves || tapped >= 0, fresh |= at != was;
        if (in.down & B) return false;
        if (in.down & X) return at = -2, true;
        if (in.down & Y) return at = -1, true;
        if (in.down & A && !h.shots[at].px.empty()) return true;
    }
}

std::vector<u32> Front::confirm_icon(ToHome &h, const std::string &source, std::vector<u32> made) {
    constexpr int N = icon::SIDE, X0 = 48, Y0 = 116;
    const std::vector<std::string> about = [] {
        std::vector<std::string> v;
        for (const char *p : {"It starts this program with the game: if the program is moved, or the game gets another name, the icon won't work.",
                              "It takes two keys of your console's own, from switch/prod.keys on the card: Lockpick_RCM makes that file.",
                              "Your own pictures can be chosen too: PNG, JPEG or BMP files in the card's cachalote/icons. One named as the game's file goes first."}) {
            for (std::string &l : wrap(p, 74 * 16)) v.push_back(std::move(l));
            v.push_back("");
        }
        return v;
    }();
    for (fresh = true;;) {
        if (fresh) {
            head("Install it in the HOME menu?");
            c.rect(X0 - 2, Y0 - 2, N + 4, N + 4, S_LINE);
            for (int j = 0; j < N; j++) std::copy_n(&made[j * N], N, &picture[(Y0 + j) * 1280 + X0]);
            std::vector<std::string> name = wrap(plain_name(h.cut.name, 100).c_str(), 28 * 16);
            if (name.size() > 4) name.resize(4);
            int y = Y0 + 10;
            for (const std::string &l : name) c.text(340, y, l.c_str(), S_TEXT, 2), y += 42;
            c.text(340, y + 8, plain_name(h.cut.author, 56).c_str(), S_DIM), c.text(340, Y0 + N - 18, plain_name(source, 56).c_str(), S_DIM);
            for (size_t k = 0; k < about.size() && k < 9; k++) c.text(40, 410 + 26 * (int)k, about[k].c_str(), S_DIM);
            foot("B  Back" + std::string(host.type ? "     X  Change the name" : "") + "     A  Install");
        }
        if (h.finder) h.moments.step(stage, *h.finder);
        if (!next() || in.down & B) return fresh = true, std::vector<u32>();
        if (in.down & X && host.type) {
            std::string name = h.cut.name;
            host.type(name, "Its name in the HOME menu"), fresh = true, in.held = ~0u;
            if (!name.empty()) h.cut.name = name;
        }
        else if (in.down & A) return fresh = true, made;
    }
}

bool Front::to_home(const Game &g, bool asked, Gallery gallery) {
    const u64 id = icon::id_of(g.path);
    if (!asked) return host.icon_there(id);
    std::string why;
    in.held = ~0u;
    if (host.icon_there(id)) {
        if (gallery != Gallery::All) {
            say(g.name, "Already installed. To change its icon, remove the forwarder first in General > Icon in the HOME menu.");
            return true;
        }
        if (!ask(g.name, "Take its icon out of the HOME menu?\n\nThe game, its saves and its options stay on the card.", "B  Back     A  Take it out")) return true;
        if (!host.take_icon(id, why)) say(g.name, "It couldn't be taken out: " + why + ".");
        return host.icon_there(id);
    }
    ToHome h;
    const std::string console = g.cafe ? "Wii U" : g.cartridge ? "Nintendo 64" : g.wii ? "Wii" : "GameCube";
    h.cut = {id, g.name, g.maker.empty() ? console : g.maker, g.path};
    std::vector<u32> result;
    if (gallery != Gallery::All) {
        const bool sd = gallery == Gallery::SD;
        auto frame = sd ? local_art(g, true) : artwork(g, true);
        if (frame.empty()) return false;
        result = confirm_icon(h, sd ? "SD images" : "SteamGridDB", std::move(frame));
    } else {
        if (g.wii && !g.picture.empty()) h.shots.push_back({"Its channel, small", (int)list::PIC_W, (int)list::PIC_H, g.picture, false, Shot::ICON});
        if (Shot s{"The last picture you saw of it", 0, 0, {}, false, Shot::SEEN}; picture::read(icon::seen_file(host.home, g.path), s.w, s.h, s.px, why)) h.shots.push_back(std::move(s));
        h.shots.push_back(name_card(g.name, console));
        // (one of the player's named as the game, or as its file, goes before all)
        std::vector<std::string> files = picture::in(host.home + "/icons");
        for (size_t k = files.size(); k-- > 0;) {
            if (strcasecmp(stem(files[k]).c_str(), stem(g.file).c_str()) && strcasecmp(stem(files[k]).c_str(), g.name.c_str()) && strcasecmp(stem(files[k]).c_str(), g.id.c_str())) continue;
            Shot s = own_picture(host.home + "/icons", files[k]);
            if (s.px.empty()) continue;
            s.place = Shot::CHOSEN, h.shots.insert(h.shots.begin(), std::move(s)), files.erase(files.begin() + k);
        }
        h.finder = std::make_unique<Finder>(g, host.home, host.font, files, host.net ? host.net() : nullptr);
        for (int at = 0; !over && result.empty() && choose_picture(h, at);) {
            const bool sd = at == -2, steam = at == -1;
            if (sd || steam) at = 0;
            auto frame = sd ? local_art(g, true) : steam ? artwork(g, true) : adjust(h.shots[at], true, g);
            if (!frame.empty()) result = confirm_icon(h, sd ? "SD images" : steam ? "SteamGridDB" : h.shots[at].what, std::move(frame));
            fresh = true;
        }
        h.finder.reset();
    }
    if (result.empty() || over) return false;
    // (its files are made and encrypted, and written on the card: a second or two)
    auto putting = std::async(std::launch::async, [&] { return plat_worker_starts(), host.put_icon(h.cut, result, why); });
    head(h.cut.name), c.text(40, 116, "Installing it in the HOME menu...", S_TEXT), fresh = true;
    while (putting.wait_for(std::chrono::seconds(0)) != std::future_status::ready) next();
    const bool good = putting.get();
    say(h.cut.name, good ? "Done: its icon is in the HOME menu." : "Its icon couldn't be installed in the HOME menu: " + why + ".");
    return host.icon_there(id);
}
