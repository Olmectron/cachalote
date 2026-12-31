// Before a game, with others (net/together.h): the rooms there are, or one of its own, and who's in it.
#include "front.h"

#include <ctime>
#include <sys/stat.h>

#include "settings.h"

using namespace controls;
using namespace ui;
namespace {
struct Last {  // what was chosen the last time
    int way = Together::WIRELESS, players = 1, fair = 1, lan = 0;
    std::string file;
    explicit Last(const std::string &home) : file(home + "/together.txt") {
        if (FILE *f = fopen(file.c_str(), "r")) {
            if (fscanf(f, "way = %d\nplayers = %d\nfair = %d\nlan = %d", &way, &players, &fair, &lan) < 3) way = Together::WIRELESS, players = fair = 1, lan = 0;
            fclose(f);
        }
        way = std::clamp(way, 1, 2), players = std::clamp(players, 1, 4), fair = !!fair, lan = !!lan;
    }
    void save() const { if (FILE *f = fopen(file.c_str(), "w")) fprintf(f, "way = %d\nplayers = %d\nfair = %d\nlan = %d\n", way, players, fair, lan), fclose(f); }
};
enum What { MAKE, PLAYERS, WAY, FAIR, GAMES, GO, NOBODY, WHO, START };
struct Choice { What what; std::string label, value; int k = 0; bool dim = false, changes = false; };
std::string controllers(const Together::Console &c) {
    if (c.count == 1) return "controller " + std::to_string(c.first + 1);
    return "controllers " + std::to_string(c.first + 1) + (c.count == 2 ? " and " : " to ") + std::to_string(c.first + c.count);
}
}  // namespace

bool Front::others(const Game &g) {
    std::string why;
    Together::Game game{g.name, 1469598103934665603ull, host.home + "/saves/", g.wii};
    if (g.program) {
        if (FILE *f = fopen(g.path.c_str(), "rb")) { for (int c; (c = fgetc(f)) != EOF;) game.key = (game.key ^ (u8)c) * 1099511628211ull; fclose(f); }
        game.saves += g.path.substr(g.path.rfind('/') + 1);
    } else {
        const auto d = open_disc(g.path, host.home + "/common.key", why);
        if (!d) return ask(g.name, "It can't be opened.\n\n" + why, "A  Back"), false;
        game.key = disc_sum(*d), game.saves += d->id;
        game.kept = System::kept(host.home, *d);
    }
    mkdir((host.home + "/saves").c_str(), 0777), mkdir(game.saves.c_str(), 0777);
    std::unique_ptr<Together> t(new_together(game));
    if (!t) return ask(g.name, "This build has no link with other consoles.", "A  Back"), false;
    Last last(host.home);
    t->players(last.players), t->fair(last.fair), t->open((Together::Way)last.way);
    std::string said;
    Together::State was = Together::OFF;
    int here = 0;
    What on = NOBODY;  // (the cursor stays on what it's on, as rooms and people come and go)
    bool asked_start = false;
    in.held = ~0u;
    for (u32 frame = 0;; frame++) {
        const Together::Seen now = t->seen();
        if (const std::string w = t->said(); !w.empty()) said = w;
        if (now.state == Together::READY) break;
        if (now.state != was) was = now.state, here = now.state == Together::ROOM && now.host ? 99 : 0, on = NOBODY, asked_start = false;
        // ---- what there is to choose
        std::vector<Choice> v;
        const bool cable = now.what == Together::CABLE;
        const std::string players = std::to_string(last.players), way = last.way == Together::WIRELESS ? "Console to console (LDN)" : "By the network";
        if (now.state == Together::LOOKING) {
            const bool lan = last.lan && !g.wii;
            v.push_back({MAKE, "Make a room", "the others go to it"});
            for (u32 k = 0; k < now.rooms.size(); k++) {
                const Together::Found &r = now.rooms[k];
                v.push_back({GO, "Go to " + plain_name(r.name, 24) + "'s room", r.busy ? "already playing" : !r.fits ? "another game: " + plain_name(r.game, 22) : (r.what == Together::CABLE ? "network adapter, " : "") + std::to_string(r.players) + (r.players == 1 ? " player there" : " players there"), (int)k, r.busy || !r.fits});
            }
            if (now.rooms.empty()) v.push_back({NOBODY, "Looking for rooms" + std::string(frame / 30 % 4, '.'), "", 0, true});
            if (!g.wii) v.push_back({GAMES, "The game", lan ? "Each its own (network adapter)" : "One, for all", 0, false, true});
            if (!lan) v.push_back({PLAYERS, "Players on this console", players, 0, false, true});
            v.push_back({WAY, "Connection", way, 0, false, true});
        } else if (now.state == Together::ROOM) {
            for (const Together::Console &c : now.consoles) v.push_back({WHO, plain_name(c.name, 24) + (c.me ? " (this console)" : ""), cable ? "its own game" : controllers(c), 0, false});
            if (!cable) v.push_back({PLAYERS, "Players on this console", players, 0, false, true});
            if (now.host && !cable) v.push_back({FAIR, "Delay", last.fair ? "The same for all" : "Only the others'", 0, false, true});
            if (now.host) v.push_back({START, now.consoles.size() > 1 ? "Start the game" : "Nobody else is here yet", "", 0, now.consoles.size() < 2});
        } else if (now.state == Together::OFF) v = {{MAKE, "Try again", ""}, {WAY, "Connection", way, 0, false, true}};
        const int n = (int)v.size();
        here = std::clamp(here, 0, std::max(0, n - 1));
        if (on != NOBODY && on != GO && on != WHO) for (int k = 0; k < n; k++) if (v[k].what == on) here = k;
        // ---- drawn
        if (frame % 6 == 0 || fresh || in.down || in.moves) {
            fresh = true, head(plain_name(g.name, 40) + ": with others", now.state == Together::ROOM ? now.host ? "Your room" : "In " + plain_name(now.consoles.empty() ? "" : now.consoles[0].name, 16) + "'s room" : "");
            int y = 104;
            for (int k = 0; k < n; k++, y += 52) {
                const Choice &l = v[k];
                if (k == here) list::List::chosen(c, 30, y, 1204, 48);
                const u32 ink = l.dim ? S_DIM : k == here ? S_ROW_TEXT : S_TEXT;
                const std::string value = l.changes && k == here ? "<  " + l.value + "  >" : l.value;
                c.text(64, y + 16, l.label.c_str(), ink), c.text(1210 - text_w(value), y + 16, value.c_str(), l.dim ? S_DIM : k == here ? S_ROW_TEXT : S_PICK);
                zones.push_back({30, y, 1204, 52, 0, k});
            }
            std::string about;
            if (now.state == Together::BUSY || now.state == Together::GETTING) about = asked_start || now.state == Together::GETTING ? "The game's saved data goes to all the consoles..." + (now.state == Together::GETTING ? " " + std::to_string(now.got) + "%" : std::string()) : "One moment...";
            else if (n) switch (v[here].what) {
                case MAKE: case NOBODY: case GO:
                    about = last.way == Together::WIRELESS ? "The consoles talk to each other by themselves, without a router. The homebrew menu has to be open over the same game on each."
                                                           : "All the consoles have to be on the same network.";
                    about += last.lan && !g.wii ? "\nEach plays its own copy of this game, with its own saves: in the game, choose its LAN mode."
                                                : "\nEach needs this game, the same disc, and the same version of this program. All play one game, and each sees it on its own screen.";
                    break;
                case GAMES: about = "One, for all: any game, played as if all were at one console. Each its own: for the few games with a LAN mode, which were joined by the GameCube's network adapter."; break;
                case PLAYERS: about = "How many of the game's controllers are held here. Their kinds and buttons are the ones of this console's settings, from its player 1 on."; break;
                case WAY: about = "Console to console: the consoles' own local wireless, up close. By the network: through the router all are on. All the consoles have to choose the same one."; break;
                case FAIR: about = "The others' buttons take a moment to get here. With \"The same for all\" yours wait as long, so nobody has an advantage; with \"Only the others'\" yours don't wait."; break;
                case WHO: about = cable ? "Each console plays its own copy of the game: in it, all choose its LAN mode." : now.host ? "The game goes on from what this console has saved. The others get a copy of it, apart from their own." : "The game goes on from what the room's console has saved. Yours isn't touched."; break;
                case START: about = now.consoles.size() > 1 && cable ? "All begin at once. In the game, all choose its LAN mode." : now.consoles.size() > 1 ? "All begin at once. The game goes on from what this console has saved." : "On the other console, choose the same game and \"Together\": this room will be there."; break;
            }
            if (now.state == Together::ROOM && !now.host) about = "The game begins when " + plain_name(now.consoles.empty() ? "" : now.consoles[0].name, 24) + " says so.\n" + about;
            y = std::max(y + 14, 400);
            if (!said.empty()) for (const std::string &l : wrap(plain_name(said, 200).c_str(), 74 * 16)) c.text(40, y, l.c_str(), S_PICK), y += 28;
            y += 8;
            for (size_t p = 0; p < about.size();) {
                const size_t e = std::min(about.find('\n', p), about.size());
                for (const std::string &l : wrap(about.substr(p, e - p).c_str(), 74 * 16)) c.text(40, y, l.c_str(), S_DIM), y += 26;
                p = e + 1;
            }
            foot(now.state == Together::ROOM ? now.host ? "B  Leave the room     A  Choose     +  Start" : "B  Leave the room" : now.state == Together::BUSY ? "B  Back" : "B  Back     A  Choose");
        }
        if (!next()) return false;
        // ---- what's pressed
        if (tapped >= 0) { if (tapped == here || v[tapped].what == GO || v[tapped].what == MAKE || v[tapped].what == START) in.down |= A; here = tapped; }
        if (in.down & B) {
            if (now.state != Together::ROOM && now.state != Together::BUSY) return last.save(), fresh = true, false;
            t->leave(), said.clear();
            continue;
        }
        if (n && in.moves & (UP | DOWN)) here = list::List::move(list::LIST, here, n, 0, in.moves & DOWN ? 1 : -1, in.pressed());
        const What what = on = n ? v[here].what : NOBODY;
        int step = in.moves & LEFT ? -1 : in.moves & RIGHT || in.down & A ? 1 : 0;
        if (what == PLAYERS && step) last.players = (last.players - 1 + step + 4) % 4 + 1, t->players(last.players);
        if (what == GAMES && step) last.lan = !last.lan;
        if (what == FAIR && step) last.fair = !last.fair, t->fair(last.fair);
        if (what == WAY && step) last.way = 3 - last.way, said.clear(), t->open((Together::Way)last.way);
        const bool start = now.state == Together::ROOM && now.host && now.consoles.size() > 1 && (in.down & PLUS || (what == START && in.down & A));
        if (what == MAKE && in.down & A) said.clear(), now.state == Together::OFF ? t->open((Together::Way)last.way) : t->make(last.lan && !g.wii ? Together::CABLE : Together::ALIKE);
        if (what == GO && in.down & A && !v[here].dim) said.clear(), t->go(v[here].k);
        if (start) {
            const Options o = options_of(host, g.path);
            t->start({host.now ? host.now() : (s64)time(nullptr), o.wide(g.wii), !g.wii && o.shape == Options::MORE, o.speaks(languages_of(g))}), asked_start = true;
        }
    }
    last.save(), together = std::move(t), fresh = true;
    return true;
}
