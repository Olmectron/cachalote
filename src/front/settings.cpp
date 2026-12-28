#include "settings.h"

#include "around.h"
#include "cartridges.h"
#include "filters.h"
#include "screens.h"

using namespace controls;
enum { R_FPS, R_RESOLUTION, R_STATS, R_HOME, R_ALL, R_USUAL, R_HANDHELD, R_DOCKED, R_SMALLER, R_FILTER, R_BETWEEN, R_SLANTED, R_LAYOUT, R_NEXT, R_MIRRORED, R_UNHEARD, R_SHAPE, R_AROUND, R_PLAYER, R_CARTRIDGE, R_REMOTES, R_UPRIGHT, R_LEFT, R_OWN, R_LINKED, R_ARRANGE,
       R_KIND, R_HELD, R_ACTION, R_STICK, R_KIND_USUAL, R_MOTION, R_TOUCH, R_MOUSE, R_MOVE, R_LINK_TOUCH, R_LINK_MOVE, R_SPEED, R_LINK, R_WAY, R_SKIP, R_PATIENT, R_EXACT, R_CAFE, R_CAFE_SWAPPED, R_LANGUAGE };
constexpr int k_next = ACTIONS;  // Menu::asking, of the button for the next layout
// A Wii U's two screens, by where they're seen
static constexpr Options::Screens Options::*k_cafe[] = {&Options::cafe, &Options::cafe_with, &Options::cafe_there};

Menu::Menu(Options &o, bool wii, bool playing, bool docked, bool cafe, const Began &began) : o(o), wii(wii), playing(playing), docked(docked), cafe(cafe), shape(o.shape), began(began) {
    pages = {P_GENERAL, P_GRAPHICS, P_SCREENS, P_CONTROLS, P_BUTTONS, P_TOGETHER, P_ADVANCED};
    if (wii) pages.insert(pages.begin() + 5, P_MOTION);
    if (cafe) pages = {P_GENERAL, P_SCREENS, P_CONTROLS, P_BUTTONS, P_MOTION, P_TOGETHER};
    static const char *const title[] = {"General", "Graphics", "Screens", "Controls", "Buttons", "Motion, pointer", "Multiplayer", "Advanced options"};
    for (int p : pages) s.sections.push_back(title[p]);
    if (!playing) s.buttons = {"Start the game"};
}
Kind Menu::shown() const {  // the first player's, unless another was asked for
    if (kind != KINDS) return kind;
    const Kind k = cafe ? o.controls.of_cafe(0) : o.controls.of(0, wii);
    if (cafe) return k == NOTHING ? GAMEPAD : k;
    return k >= AWAY ? wii ? NUNCHUK : GAMECUBE : k;
}
u32 Menu::advances() const { return wii || !k_gba ? 0 : std::popcount(o.plan(false).mask(JoyPlan::HERE)); }

bool Menu::late(int what) const {
    const int was = what == R_LANGUAGE ? began.language : what == R_SHAPE ? began.wide : what == R_EXACT ? began.exact : -1;
    return playing && was >= 0 && was != (what == R_LANGUAGE ? (int)o.speaks(began.languages) : what == R_SHAPE ? (int)o.wide(true) : (int)o.exact);
}

static std::string resolution(u32 scale, u32 usual) {
    char t[48];
    const u32 k = scale ? scale : usual;
    snprintf(t, sizeof t, "%s%ux (%ux%u)", scale ? "" : "Auto: ", k, 640 * k, 480 * k);
    return t;
}
std::vector<Menu::Row> Menu::rows() const {
    const Settings &c = o.controls;
    const auto on = [](bool b) { return std::string(b ? "On" : "Off"); };
    const auto player = [](u32 k) { return "Player " + std::to_string(k + 1); };
    std::vector<Row> r;
    const auto add = [&](std::string name, std::string value, int what, int which, const char *about) { r.push_back({std::move(name), std::move(value), what, which, about}); };
    if (s.section >= (int)pages.size()) return r;
    switch (pages[s.section]) {
        case P_GENERAL:
            if (cafe) add("Show FPS", on(o.show_fps), R_FPS, 0, "How many pictures a second the game shows, in a corner.");
            else {
                add("Show FPS", on(o.show_fps), R_FPS, 0, "The frame rate, in a corner while the game plays. Many games draw 30 pictures a second and that's all of them: when the game itself is slower than it should be, its speed is beside it.");
                add("Show resolution", on(o.show_size), R_RESOLUTION, 0, "The resolution the game is drawn at, under the frame rate.");
                add("Show clocks and load", on(o.show_stats), R_STATS, 0, "The CPU's, the GPU's and the memory's clocks, and how busy each is, under the frame rate.");
            }
            if (std::popcount(began.languages) > 1)
                add("Language", (language::has(began.languages, o.language - 1) ? "" : "Auto: ") + std::string(language::k_names[o.speaks(began.languages)]), R_LANGUAGE, 0,
                    "The one the game finds its console in, and speaks if it has it. Auto: this console's, or the nearest the game's own console had, or English. Some games have a menu of theirs for it instead.");
            if (home) add("Icon in the HOME menu", home == 2 ? "press A: take it out" : "press A: install it", R_HOME, 0, home == 2 ? "The game, its saves and its options stay on the card." : "To start the game from there, with a picture of your choice: the game's own, its cover from the internet or one of yours, in the card's cachalote/icons.");
            add(cafe ? "Use these for every Wii U game" : "Use these for every game", sure == R_ALL ? "done" : "press A", R_ALL, 0, "Games without options of their own begin with all of these from now on.");
            add("Restore default options", sure == R_USUAL ? "press A again" : said.empty() ? "press A" : "done", R_USUAL, 0, "Puts every option of this game back as it was. Saves are not touched.");
            break;
        case P_GRAPHICS: {
            static const char *const smaller[] = {"Off", "Down to 75%", "Down to 50%"}, *const slanted[] = {"Off", "4x", "16x"};
            add("Resolution (handheld)", resolution(o.handheld, Options::usual(false)), R_HANDHELD, 0, "How many times the GameCube's 640x480 the game is drawn at with the console in your hands. Auto is 1x there.");
            add("Resolution (docked)", resolution(o.docked, Options::usual(true)), R_DOCKED, 0, "How many times the GameCube's 640x480 the game is drawn at with the console in its dock. Auto is 2x there.");
            add("Dynamic resolution", smaller[o.smaller], R_SMALLER, 0, "When the graphics chip can't keep up, scenes are drawn smaller, only as much as it takes, and the game keeps its speed. They're large again when there's time.");
            const Filter *f = filters::find(o.filter);
            add("Picture filter", f ? f->name : "None", R_FILTER, 0, f ? f->about.c_str() : "The picture as it is. A filter makes it look like another screen's, or drawn another way.");
            add("Frames in between", on(o.between), R_BETWEEN, 0, "For games that draw 30 pictures a second: another one is made between each two, and they look smoother. Each is seen a little later. There are none while the console is late.");
            add("Anisotropic filter", slanted[o.slanted], R_SLANTED, 0, "Floors, walls and roads seen from the side are blurred some way ahead. This takes more samples of them, and a little more of the graphics chip.");
            break;
        }
        case P_SCREENS: {
            if (cafe) {
                static const char *const where[] = {"Layout here", "Here, with Toronja Link", "On Toronja Link"},
                    *const about[] = {"Where the television's picture and the GamePad's go on this console. A touch on the GamePad's picture is one on its screen.",
                                      "The same, while another console is connected with Toronja Link: the GamePad's picture can be only there.",
                                      "What's sent to the other console: the GamePad's picture, the television's, or both. The same buttons change it there."};
                for (int k = 0; k < 3; k++) {
                    const Options::Screens &c = o.*k_cafe[k];
                    add(where[k], k_cafe_layouts[c.layout], R_CAFE, k, about[k]);
                    if (c.layout > 1) add("   The other way around", on(c.swapped), R_CAFE_SWAPPED, k, "Each one goes in the other's place.");
                }
                add("Next layout, in the game", asking == k_next ? "Press them now..." : c.next_screens ? together(c.next_screens) : "-", R_NEXT, 0, "Goes through the layouts while you play. Held for a while, the two pictures change places. One button, or several together: A, and then press them all.");
                break;
            }
            if (const u32 n = advances()) {
                add("Screen layout", screens::name(n, o.layout[n - 1]), R_LAYOUT, 0, "Where the game's picture and those of the Game Boy Advances go. There's another one for each number of them.");
                add("Next layout, in the game", asking == k_next ? "Press them now..." : c.next_layout ? together(c.next_layout) : "-", R_NEXT, 0, "Goes through the layouts while you play, and says each one's name. One button, or several held together: A, and then press them all. The game doesn't get them then.");
                add("The other way around", on(o.mirrored), R_MIRRORED, 0, "What's on the right goes on the left.");
                add("Sound of the Game Boy Advances", on(!o.unheard), R_UNHEARD, 0, "Theirs, with the game's.");
            }
            if (wii) add("Picture shape", o.wide(true) ? "16:9" : "4:3", R_SHAPE, 0, "The television the game is told there is. At 16:9 most show more at the sides.");
            else add("Picture shape", o.shape == Options::MORE ? "16:9, more at the sides" : o.shape == Options::STRETCHED ? "16:9, stretched" : "4:3", R_SHAPE, 0, "More at the sides: scenes are drawn wider, and the score and the menus keep their form. Some games leave things out there. Stretched is for those with a wide picture of their own.");
            const std::string a = around::name(o.around);
            add("Around the picture", a.empty() ? "None" : a, R_AROUND, 0, "A picture of yours, from the card's cachalote/pictures. If it has a hole, or a rectangle of one color, the game goes there; if not, it's seen at the sides. Not with Game Boy Advances on this screen.");
            break;
        }
        case P_CONTROLS: {
            if (cafe) for (u32 k = 0; k < 4; k++)
                add(player(k), k_kinds[c.of_cafe(k)], R_PLAYER, (int)k, "What the game believes this player has. There's one GamePad; the others are Pro Controllers, or Wii Remotes for the games that ask for them. Whatever they really hold plays it, with the buttons of the Buttons section.");
            else for (u32 k = 0; k < 4; k++) {
                const Kind is = c.of(k, wii);
                add(player(k), k_kinds[is], R_PLAYER, (int)k, wii ? "What the game believes this player has. Whatever they really hold plays it, with the buttons of the Buttons section."
                    : is == ADVANCE ? "A Game Boy Advance with its cable on this controller port, run here and seen beside the game (Screens says where). What this player holds plays it."
                    : is == AWAY ? "Another console's Game Boy Advance on this controller port: there, Toronja Loader has it. Multiplayer says how they find each other."
                                 : "What the game believes this player has. A Game Boy Advance is for the games that use one: built in, it's on this screen too.");
                if (is == ADVANCE) add("   Its cartridge", o.cartridge[k].empty() ? "None" : cartridges::name(o.cartridge[k]), R_CARTRIDGE, (int)k, "With none, the game sends it what it has to run, which is what most do. A few look for a game of theirs in it: yours go in the card's cachalote/gba, or in roms/gba, as .gba.");
            }
            add("Who is which player", "press A", R_ARRANGE, 0, "The console's own screen, to connect controllers and put them in order: here a player's number is the console's.");
            if (wii && !cafe) add("Sound of the Wii Remotes", on(!o.remotes_silent), R_REMOTES, 0, "A Wii Remote has a speaker, and games play some voices and effects there. They're heard with the rest of the game.");
            static const char *const held[] = {"Auto", "Upright", "Sideways"};
            add("A single Joy-Con is held", held[c.upright], R_UPRIGHT, 0, "Upright is as a remote, pointing at the screen. Sideways is as a small controller. Auto: upright for whoever has a Wii Remote that points, sideways for the rest.");
            if (wii) add("Of two Joy-Cons, the remote is", c.left_remote ? "The left one" : "The right one", R_LEFT, 0, "With both apart, one in each hand, one is the Wii Remote and the other the Nunchuk, and each feels its own shaking and turning. The buttons go with them.");
            add("The console's own controls", player(c.own), R_OWN, 0, "In the hands, the attached Joy-Cons, the touch screen and the console's motion are this player's.");
            add("Toronja Link's controls", player(c.linked), R_LINKED, 0, "What the player with the other console does is this player's. They can share a number with somebody here.");
            break;
        }
        case P_BUTTONS: {
            const Kind k = shown();
            if (wii || k_gba) add("Buttons of the", k == ADVANCE ? "Game Boy Advance" : k_kinds[k], R_KIND, 0, "Each kind of controller has its own, for whoever has that one.");
            add("Held as", one ? "A single Joy-Con" : "A full controller", R_HELD, 0, "A Joy-Con by itself has fewer buttons, so it has its own list.");
            const Actions a = actions(k);
            for (u32 j = 0; j < a.count; j++) add(a.list[j].name, asking == (int)j ? "Press them now..." : c.map[k][one][j] ? names(c.map[k][one][j]) : "-", R_ACTION, (int)j,
                !strcmp(a.list[j].key, "point") ? "To touch the GamePad's screen without a touch screen: while it's held, the right stick moves a finger there. Pressed and let go alone, it's the button it is."
                : !strcmp(a.list[j].key, "next") ? "With fewer controllers here than players: it goes on to play the Game Boy Advance nobody holds, and then comes back. A touch on a screen does it too."
                : !strcmp(a.list[j].key, "hold-swing") ? "While it's held, the stick chosen below swings the remote: a flick of it is a stroke. With no button for this, it always does." : "Any of these does it. To choose them: A, and then press them all together.");
            const Sticks w = sticks(k);
            for (u32 j = 0; j < w.count; j++) add(w.list[j].name, k_sticks[c.stick[k][j]], R_STICK, (int)j,
                k == SIDEWAYS && j ? "For games held sideways that ask for something to be pointed at: moving it, or touching the screen, lifts the remote for two seconds, with the buttons of the one that points." :
                strcmp(w.list[j].key, "swing") ? "The stick that moves it." : "For games played by moving the remote, without moving anything: its front goes where the stick goes, down to the floor and up to the sky.");
            add("Every button back to its own", sure == R_KIND_USUAL ? "done" : "press A", R_KIND_USUAL, 0, "This controller's buttons and sticks go back to what they were at first.");
            break;
        }
        case P_MOTION: {
            static const char *const motion[] = {"Off", "Only shaking", "All of it"};
            add(cafe ? "Motion is the game's" : "Motion is the remote's", motion[c.motion], R_MOTION, 0, cafe ? "Moving the controller, or the console, moves the GamePad or the remote the game sees." : "Moving the controller moves the remote the game sees.");
            add("Touch points", on(c.touch_points), R_TOUCH, 0, cafe ? "For a Wii Remote: touching the television's picture points there." : "Touching the screen points there, for the player who has the console's own controls.");
            add("A mouse points", on(c.mouse_points), R_MOUSE, 0, "A Joy-Con 2 laid on its side on a table and slid, as a mouse, moves where it points. Its R is then Click, the remote's A, and its ZR is Click-2, B, unless Buttons says otherwise. Picked up, it's a controller again. A USB mouse does it too.");
            add("Moving points", on(c.motion_points), R_MOVE, 0, "Moving the controller, or the console, moves where it points. The button for the pointer's middle puts it back there.");
            add("Touch points, on Toronja Link", on(c.link_touch), R_LINK_TOUCH, 0, "The other console's touch screen points.");
            add("Moving points, on Toronja Link", on(c.link_motion), R_LINK_MOVE, 0, "Moving the other console moves where it points.");
            add("How fast it points", std::to_string(c.speed) + "%", R_SPEED, 0, "More takes less moving.");
            break;
        }
        case P_TOGETHER: {
            static const char *const link[] = {"Off", "Wi-Fi network", "Local wireless"};
            add("Share screens", link[o.link], R_LINK, 0, "Shows the game on another console that runs Toronja Link, which can play on it too.");
            if (cafe) break;
            if (!wii && k_gba) add("Game Boy Advances", o.wireless ? "Local wireless (LDN)" : "Local network", R_WAY, 0, "For the players whose controller is another console's Game Boy Advance. Local wireless: from console to console, with no router; the homebrew menu must be open over the same game on each. Screens can't be shared that way then. Local network: the router all are on.");
            break;
        }
        case P_ADVANCED:
            add("Leave pictures out when late", on(o.skip), R_SKIP, 0, "When the console can't keep up, some pictures aren't drawn, and the game keeps its speed.");
            if (effects) add("Wait for new effects", on(o.patient), R_PATIENT, 0, "An effect takes a moment to be made the first time it's seen. Off: the game goes on, and it's missing for that moment. On: the game stops until it's there. They're kept for other times.");
            add("Exact colors", on(o.exact), R_EXACT, 0, "Off: colors are rounded only where it could be seen, which is much less work for the graphics chip. On: at each step, as the console's own does.");
    }
    return r;
}

const ui::Screen &Menu::screen() {
    const std::vector<Row> r = rows();
    s.item = std::clamp(s.item, 0, std::max(0, (int)r.size() - 1));
    s.rows.clear(), s.about.clear();
    for (const Row &x : r) {
        ui::Row to;
        to.label = x.name, to.value = x.value;
        if (asking >= 0 && (x.what == R_ACTION ? asking == x.which : x.what == R_NEXT)) to.colour = ui::S_WARN;
        s.rows.push_back(to);
    }
    const bool again = !alike && (late(R_LANGUAGE) || late(R_SHAPE) || late(R_EXACT));
    if (playing) {
        s.buttons = {"Back to the game"};
        if (again) s.buttons.push_back(sure == ~1 ? "A again: start" : "Start it again");
        const int last = (int)s.buttons.size();
        s.buttons.push_back(sure == ~last ? "A again: close" : "Close the game");
    }
    const Row *const at = r.empty() ? nullptr : &r[s.in_rows ? s.item : 0];
    if (!said.empty()) s.about.push_back({said, ui::S_PICK});
    if (!at) s.about.push_back({!playing ? "The game starts with these options." : s.section == (int)pages.size() ? "+ and - together, or B, do the same."
                                : again && s.section == (int)pages.size() + 1 ? "The game starts from the beginning, with what you've changed. What you haven't saved in the game is lost." : "Closes the game. What you haven't saved in the game is lost."});
    else {
        s.about.push_back({at->about});
        if (at->what == (docked ? R_DOCKED : R_HANDHELD)) s.about.push_back({"The one in use now: the console is " + std::string(docked ? "in its dock." : "in your hands."), ui::S_PICK});
        if (at->what == R_BETWEEN && o.between) s.about.push_back({"Made frames can show graphical glitches: flicker, or parts out of place.", ui::S_WARN});
        if (const Filter *f = at->what == R_FILTER ? filters::find(o.filter) : nullptr; f) {
            if (f->heavy) s.about.push_back({filters::warning(*f), ui::S_WARN});
            char t[96];
            if (cost > 0) snprintf(t, sizeof t, "Measured now: %.1f of the 16.7 ms.", cost), s.about.push_back({t, cost > 4 ? ui::S_WARN : ui::S_PICK});
        }
        const bool more = o.shape == Options::MORE;
        if (at->what == R_SHAPE && playing && !wii && alike && more != (shape == Options::MORE)) s.about.push_back({"With others, scenes are as wide as when they all started.", ui::S_WARN});
        if (late(at->what)) s.about.push_back({again ? "It counts from the game's next start. \"Start it again\", on the left, does that now." : "It counts from the game's next start. With others, it's the room's.", ui::S_WARN});
    }
    const bool act = at && !at->value.compare(0, 5, "press");
    s.help = asking >= 0 ? "Together, and let go" : !s.in_rows ? playing ? "A  OK      B  Back to the game" : "A  OK      B  Close" : at && (at->what == R_ACTION || at->what == R_NEXT) ? "A  Set   X  None   Y  As it comes   B  Back" : act ? "A  OK      B  Back" : "Left/Right  Change      B  Back";
    scroll.fit(s);
    return s;
}

template <class T> static void turn(T &v, int by, int n) { v = (T)(((int)v + by + n) % n); }
void Menu::change(const Row &r, int by) {
    Settings &c = o.controls;
    const Kind k = shown();
    switch (r.what) {
        case R_FPS: o.show_fps ^= 1; break;
        case R_RESOLUTION: o.show_size ^= 1; break;
        case R_STATS: o.show_stats ^= 1; break;
        case R_HANDHELD: turn(o.handheld, by, 5); break;
        case R_DOCKED: turn(o.docked, by, 5); break;
        case R_FILTER: o.filter = filters::next(o.filter, by); break;
        case R_AROUND: o.around = around::next(o.around, by); break;
        case R_BETWEEN: o.between ^= 1; break;
        case R_SKIP: o.skip ^= 1; break;
        case R_PATIENT: o.patient ^= 1; break;
        case R_EXACT: o.exact ^= 1; break;
        case R_SMALLER: turn(o.smaller, by, 3); break;
        case R_SLANTED: turn(o.slanted, by, 3); break;
        case R_LAYOUT: if (const u32 n = advances()) turn(o.layout[n - 1], by, screens::count(n)); break;
        case R_MIRRORED: o.mirrored ^= 1; break;
        case R_UNHEARD: o.unheard ^= 1; break;
        case R_REMOTES: o.remotes_silent ^= 1; break;
        case R_SHAPE: {
            if (wii) { o.shape = o.wide(true) ? Options::NARROW : Options::USUAL; break; }
            int v = o.wide(false) ? o.shape - 1 : 0;
            turn(v, by, 3), o.shape = v ? v + 1 : Options::USUAL;
            break;
        }
        case R_LANGUAGE:
            if (!language::has(began.languages, o.language - 1)) o.language = 0;
            do turn(o.language, by, language::COUNT + 1); while (o.language && !language::has(began.languages, o.language - 1));
            break;
        case R_LINK: turn(o.link, by, 3); break;
        case R_WAY: o.wireless ^= 1; break;
        case R_PLAYER: if (cafe) c.step_cafe(r.which, by); else c.step(r.which, wii, by); break;
        case R_CAFE: turn((o.*k_cafe[r.which]).layout, by, Options::CAFE_LAYOUTS); if ((o.*k_cafe[r.which]).layout < 2) (o.*k_cafe[r.which]).swapped = 0; break;
        case R_CAFE_SWAPPED: (o.*k_cafe[r.which]).swapped ^= 1; break;
        case R_CARTRIDGE: o.cartridge[r.which] = cartridges::next(o.cartridge[r.which], by); break;
        case R_UPRIGHT: turn(c.upright, by, 3); break;
        case R_LEFT: c.left_remote ^= 1; break;
        case R_MOUSE: c.mouse_points ^= 1; break;
        case R_OWN: turn(c.own, by, 4); break;
        case R_LINKED: turn(c.linked, by, 4); break;
        case R_MOTION: turn(c.motion, by, 3); break;
        case R_TOUCH: c.touch_points ^= 1; break;
        case R_MOVE: c.motion_points ^= 1; break;
        case R_LINK_TOUCH: c.link_touch ^= 1; break;
        case R_LINK_MOVE: c.link_motion ^= 1; break;
        case R_SPEED: c.speed = std::clamp((int)c.speed + 10 * by, 20, 300); break;
        case R_KIND: if (cafe) {
            static constexpr Kind list[] = {GAMEPAD, PRO, NUNCHUK, REMOTE, SIDEWAYS, CLASSIC};
            int v = 0;
            while (v < 5 && list[v] != k) v++;
            turn(v, by, 6), kind = list[v];
        } else if (wii) { int v = k; turn(v, by, ADVANCE), kind = (Kind)v; } else kind = k == ADVANCE ? GAMECUBE : ADVANCE; break;
        case R_HELD: one ^= 1; break;
        case R_STICK: turn(c.stick[k][r.which], by, 3); break;
    }
}
Menu::Asked Menu::press(const Row &r, u32 down) {
    Settings &c = o.controls;
    const int was = std::exchange(sure, -1);
    if (r.what == R_ACTION && down & (X | Y)) {
        const Action &a = actions(shown()).list[r.which];
        c.map[shown()][one][r.which] = down & X ? 0 : one ? a.single : a.full;
    } else if (r.what == R_NEXT && down & (X | Y)) (cafe ? c.next_screens : c.next_layout) = down & X ? 0 : cafe ? L3 | R3 : R3;
    else if (down & A) switch (r.what) {
        case R_NEXT: asking = k_next, ready = false, most = waited = 0; break;
        case R_ACTION: asking = r.which, ready = false, most = waited = 0; break;
        case R_ARRANGE: return ARRANGE;
        case R_HOME: return HOME;
        case R_ALL: sure = R_ALL; return FOR_ALL;
        case R_USUAL: if (was == R_USUAL) o = {}, said = "Every option is as it was at first."; else sure = R_USUAL; break;
        case R_KIND_USUAL: c.usual(shown()), sure = R_KIND_USUAL; break;
        default: change(r, 1);
    }
    return STAY;
}
Menu::Asked Menu::keys(const Input &now) {
    Input in = now;
    const std::vector<Row> r = rows();
    const int n = (int)r.size(), places = (int)(s.sections.size() + s.buttons.size());
    if (asking >= 0) {  // the most that's held at once, from none to none
        const u32 held = in.held & (asking == k_next ? 0xFFFF : ~TOUCH);
        waited++;
        if (!ready) ready = !(held & ~SHAKE);
        else most |= held;
        if (!ready || (!most && waited < 400) || (most && held & most)) return STAY;
        if (most && asking == k_next) can_be_held(most) ? void((cafe ? o.controls.next_screens : o.controls.next_layout) = most) : void(said = "+ and - open these settings: with those, it takes another button too.");
        else if (most) o.controls.map[shown()][one][asking] = most;
        return asking = -1, changed = true, STAY;
    }
    if (scroll.keys(in, s)) changed = true;
    u32 down = in.down;
    if (!(down & (A | B | X | Y | L | R | ZL | ZR)) && !in.moves && in.tap_x < 0) return STAY;
    changed = true, said.clear();
    const auto button = [&](int b) {
        if (!b) return playing ? CLOSE : START;
        if (sure == ~b) return b < (int)s.buttons.size() - 1 ? AGAIN : LEAVE;  // (asked twice: what isn't saved is lost)
        return sure = ~b, STAY;
    };
    if (in.tap_x >= 0) {
        const ui::Hit h = ui::hit(s, in.tap_x, in.tap_y);
        switch (h.kind) {
            case ui::Hit::BACK: down |= B; break;
            case ui::Hit::BUTTON: s.section = (int)s.sections.size() + h.index, s.in_rows = false; return button(h.index);
            case ui::Hit::SECTION: s.section = h.index, s.in_rows = false, s.item = 0, sure = -1; return STAY;
            case ui::Hit::ROW: {
                s.in_rows = true, s.item = h.index;
                const Row &row = r[h.index];
                if (h.step && row.value.compare(0, 5, "press") && row.value != "done" && row.what != R_ACTION && row.what != R_NEXT) return sure = -1, change(row, h.step), STAY;
                return press(row, A);
            }
            case ui::Hit::NONE: return sure = -1, STAY;
        }
    }
    if (down & A && !s.in_rows && s.section >= (int)s.sections.size()) return button(s.section - (int)s.sections.size());
    if (down & (A | X | Y) && s.in_rows) return press(r[s.item], down);
    sure = -1;
    if (down & (L | ZL | R | ZR)) {  // the sections, from wherever it is
        const int all = (int)s.sections.size();
        s.section = (std::min(s.section, all - 1) + (down & (L | ZL) ? all - 1 : 1)) % all, s.item = 0;
    } else if (!s.in_rows) {
        if (down & B) return CLOSE;
        if (in.moves & (UP | DOWN)) s.section = (s.section + (in.moves & UP ? places - 1 : 1)) % places, s.item = 0;
        else if (s.section < (int)s.sections.size()) s.in_rows = down & A || in.moves & RIGHT, s.item = 0;
    } else if (down & B) s.in_rows = false;
    else if (in.moves & (UP | DOWN)) s.item = (s.item + (in.moves & UP ? n - 1 : 1)) % n;
    else if (in.moves & (LEFT | RIGHT)) change(r[s.item], in.moves & RIGHT ? 1 : -1);
    return STAY;
}
