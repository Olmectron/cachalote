#include "settings.h"

#include "around.h"
#include "cartridges.h"
#include "filters.h"
#include "gameboy.h"
#include "screens.h"
#include "../input/mic.h"
#include "../input/wii_video.h"
#include "../louder.h"

using namespace controls;
enum { R_LOG = -2, R_FPS = 0, R_RESOLUTION, R_STATS, R_HOME, R_ALL, R_USUAL, R_HANDHELD, R_DOCKED, R_SMALLER, R_FILTER, R_BETWEEN, R_QUICK, R_SLANTED, R_LAYOUT, R_NEXT, R_MIRRORED, R_UNHEARD, R_SHAPE, R_AROUND, R_PLAYER, R_CARTRIDGE, R_REMOTES, R_MOTORS, R_MIC, R_VOLUME, R_UPRIGHT, R_LEFT, R_OWN, R_LINKED, R_ARRANGE,
       R_KIND, R_HELD, R_ACTION, R_STICK, R_HALF, R_KIND_USUAL, R_MOTION, R_TOUCH, R_MOUSE, R_MOVE, R_LINK_TOUCH, R_LINK_MOVE, R_SPEED, R_IR_TOP, R_IR_SIDE, R_IR_LOSS, R_LINK, R_WAY, R_SKIP, R_PATIENT, R_EXACT, R_VSYNC, R_CAFE, R_CAFE_SWAPPED, R_LANGUAGE,
       R_PACK, R_DUMP, R_CHEATS, R_PAL60, R_PROGRESSIVE, R_BOOTVI, R_PAK, R_PLUG, R_SEARCH, R_CODE, R_S_TYPE, R_S_NUMBER, R_S_FIRST, R_S_ANY, R_S_EQUAL, R_S_CHANGED, R_S_SAME, R_S_MORE, R_S_LESS, R_S_NEW, R_PLACE };
constexpr int k_next = ACTIONS;  // Menu::asking, of the button for the next layout
// A Wii U's two screens, by where they're seen
static constexpr Options::Screens Options::*k_cafe[] = {&Options::cafe, &Options::cafe_with, &Options::cafe_there};

// A PC's: what it has nothing of isn't in the pages, and what's on the card is beside the program
static bool for_consoles(int what) {
    static constexpr int k_not[] = {R_HANDHELD, R_BETWEEN, R_ARRANGE, R_UPRIGHT, R_LEFT, R_LINKED, R_HELD, R_MOTION, R_TOUCH, R_MOVE, R_LINK_TOUCH, R_LINK_MOVE, R_LINK};
    return std::find(std::begin(k_not), std::end(k_not), what) != std::end(k_not);
}
static std::string on_a_desk(std::string t) {
    static constexpr const char *k_words[][2] = {{"on the card, in cachalote/", "in the program's "}, {"in the card's cachalote/", "in the program's "}, {"from the card's cachalote/", "from the program's "}, {"or in cachalote/", "or in its "},
        {"When the console can't", "When the computer can't"}, {" with the console in its dock. 2.25x has the lines of a 1080p TV. Auto is 2x there.", ". 2.25x has the lines of a 1080p screen, 3x those of 1440p. Auto goes by the screen's."},
        {"Auto: a USB one, or the headset's in the console's jack, or the console's own if it has one.", "Auto: the one Windows has chosen. It's open only while the game listens."},
        {"Auto: this console's, or the nearest", "Auto: Windows', or the nearest"}, {"A Joy-Con 2 laid on its side on a table and slid, as a mouse, moves where it points. Its R is then Click, the remote's A, and its ZR is Click-2, B, unless Buttons says otherwise. Picked up, it's a controller again. A USB mouse does it too.",
        "The mouse moves where it points. Its left button is Click, the remote's A, and the right one Click-2, B, unless Buttons says otherwise. Left still for three seconds, it lets a stick point."},
        {"In the hands, the attached Joy-Cons, the touch screen and the console's motion are this player's.", "What's done with the keyboard and the mouse is this player's. keys.txt, beside the program, says which key is each button."}};
    for (const auto &w : k_words) if (const size_t at = t.find(w[0]); at != t.npos) t.replace(at, strlen(w[0]), w[1]);
    return t;
}
Menu::Menu(Options &o, bool wii, bool playing, bool docked, bool cafe, const Began &began) : o(o), wii(wii), playing(playing), docked(docked), cafe(cafe), shape(o.shape), began(began) {
    pages = {P_GENERAL, P_GRAPHICS, P_SCREENS, P_CONTROLS, P_BUTTONS, P_CHEATS, P_TOGETHER, P_ADVANCED};
    if (wii) pages.insert(pages.begin() + 5, P_MOTION);
    if (k_desk) std::erase(pages, P_TOGETHER);
    if (began.cartridge) std::erase(pages, P_CHEATS);
    if (cafe) pages = {P_GENERAL, P_SCREENS, P_CONTROLS, P_BUTTONS, P_MOTION, P_TOGETHER, P_ADVANCED};
    static const char *const title[] = {"General", "Graphics", "Screens", "Controls", "Buttons", "Motion, pointer", "Cheats", "Multiplayer", "Advanced options"};
    for (int p : pages) s.sections.push_back(title[p]);
    if (!playing) s.buttons = {"Start the game"};
}
Kind Menu::shown() const {  // the first player's, unless another was asked for
    if (began.cartridge) return N64;
    if (kind != KINDS) return kind;
    const Kind k = cafe ? o.controls.of_cafe(0) : o.controls.of(0, wii);
    if (cafe) return k == NOTHING ? GAMEPAD : k;
    return k >= AWAY ? wii ? NUNCHUK : GAMECUBE : k;
}
u32 Menu::advances() const { return wii || began.cartridge || !k_gba ? 0 : std::popcount(o.plan(false).mask(JoyPlan::HERE)); }

bool Menu::late(int what) const {
    if (what == R_PAL60 || what == R_PROGRESSIVE || what == R_BOOTVI) {
        if (!playing || !wii || cafe || alike || !began.wii_region) return false;
        if (what == R_PAL60) return wii_video::european(began.wii_region) && began.pal60 >= 0 && began.pal60 != (int)o.wii_pal60;
        if (what == R_BOOTVI) return began.wii_init >= 0 && began.wii_init != (int)o.wii_init;
        return began.progressive >= 0 && began.progressive != (int)o.wii_progressive;
    }
    const int was = what == R_LANGUAGE ? began.language : what == R_SHAPE ? began.wide : what == R_EXACT ? began.exact : -1;
    return playing && was >= 0 && was != (what == R_LANGUAGE ? (int)o.speaks(began.languages) : what == R_SHAPE ? (int)o.wide(true) : (int)o.exact);
}

static std::string resolution(u32 quarters, u32 usual) {
    char t[48];
    const u32 q = quarters ? quarters : usual;
    snprintf(t, sizeof t, "%s%.4gx (%ux%u)", quarters ? "" : "Auto: ", q / 4.0, 160 * q, 120 * q);
    return t;
}
static u32 another_size(u32 quarters, int by) {
    const u32 *const all = Options::SIZES, n = std::size(Options::SIZES);
    u32 k = 0;
    while (k + 1 < n && all[k + 1] <= quarters) k++;  // (a file may have one that isn't among them)
    return all[(k + n + by) % n];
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
            add("Volume", std::to_string(k_volumes[o.volume]) + "%", R_VOLUME, 0, "100% is as the game has it, and some games are low. More makes what's low louder, and what's already loud doesn't break.");
            if (std::popcount(began.languages) > 1)
                add("Language", (language::has(began.languages, o.language - 1) ? "" : "Auto: ") + std::string(language::k_names[o.speaks(began.languages)]), R_LANGUAGE, 0,
                    "The one the game finds its console in, and speaks if it has it. Auto: this console's, or the nearest the game's own console had, or English. Some games have a menu of theirs for it instead.");
            if (home) add("Icon in the HOME menu", home == 2 ? "press A: take it out" : "press A: install it", R_HOME, 0, home == 2 ? "The game, its saves and its options stay on the card." : "To start the game from there, with a picture of your choice: the game's own, its cover from the internet or one of yours, in the card's cachalote/icons.");
            add(cafe ? "Use these for every Wii U game" : "Use these for every game", sure == R_ALL ? "done" : "press A", R_ALL, 0, "Games without options of their own begin with all of these from now on.");
            add("Restore default options", sure == R_USUAL ? "press A again" : said.empty() ? "press A" : "done", R_USUAL, 0, "Puts every option of this game back as it was. Saves are not touched.");
            break;
        case P_GRAPHICS: {
            static const char *const smaller[] = {"Off", "Down to 75%", "Down to 50%"}, *const slanted[] = {"Off", "4x", "16x"};
            add("Resolution (handheld)", resolution(o.handheld, Options::usual(false)), R_HANDHELD, 0, "How many times 640x480 the game is drawn at with the console in your hands. 1.5x has the lines of a 720p screen, and it's what Auto is there.");
            add(k_desk ? "Resolution" : "Resolution (docked)", resolution(o.docked, Options::usual(true)), R_DOCKED, 0, "How many times 640x480 the game is drawn at with the console in its dock. 2.25x has the lines of a 1080p TV. Auto is 2x there.");
            add("Dynamic resolution", smaller[o.smaller], R_SMALLER, 0, "When the graphics chip can't keep up, scenes are drawn smaller, only as much as it takes, and the game keeps its speed. They're large again when there's time.");
            static const char *const k_smooth[] = {"Off", "To 60", "Up to 120"};
            const Filter *f = filters::find(o.filter);
            add("Picture filter", f ? f->name : "None", R_FILTER, 0, f ? f->about.c_str() : "The picture as it is. A filter makes it look like another screen's, or drawn another way.");
            add("Frames in between (experimental)", k_smooth[std::min(o.between, 2u)], R_BETWEEN, 0, "Pictures made between the game's own: one of 30 a second moves as one of 60, and so does a European one of 50. Up to 120 is for screens that have them. All is seen a little later, and some games go in jerks with it, however fast the console is.");
            if (began.fifty && !began.cartridge) add("50 Hz games at 60", on(o.quick), R_QUICK, 0, alike ? "Not with others: all go at the game's own speed." : k_desk ?
                "For the European games that only show 50 pictures a second. Many were made for 60 and slowed down, and have their own speed back with this. Others go a fifth faster than they should. The sound is as it was." :
                "For the European games that only show 50 pictures a second. Many were made for 60 and slowed down, and have their own speed back with this. Others go a fifth faster than they should: for those there's Frames in between, above, which changes no speed. The sound is as it was.");
            add("Anisotropic filter", slanted[o.slanted], R_SLANTED, 0, "Floors, walls and roads seen from the side are blurred some way ahead. This takes more samples of them, and a little more of the graphics chip.");
            if (cheats) add("Texture pack", cheats->pack ? on(o.pack) : "None", R_PACK, 0, cheats->pack ? "Its textures in place of the game's. The first time each is seen, the game's own is there for a moment." : "There's none for this game. They're the ones made for Dolphin, and go in the card's cachalote/Load/Textures, in a folder with the game's ID.");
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
                static const char *const smaller[] = {"Off", "Down to 75%", "Down to 50%"};
                add("Dynamic resolution", smaller[o.smaller], R_SMALLER, 0, "When the graphics chip can't keep up, the television's picture is drawn smaller, only as much as it takes, and the game keeps its speed. It's large again when there's time.");
                add("Next layout, in the game", asking == k_next ? "Press them now..." : c.next_screens ? together(c.next_screens) : "None", R_NEXT, 0, "Goes through the layouts while you play. Held for a while, the two pictures change places. One button, or several together: A, and then press them all.");
                break;
            }
            if (const u32 n = advances()) {
                add("Screen layout", screens::name(n, o.layout[n - 1]), R_LAYOUT, 0, "Where the game's picture and those of the Game Boy Advances go. There's another one for each number of them.");
                add("Next layout, in the game", asking == k_next ? "Press them now..." : c.next_layout ? together(c.next_layout) : "None", R_NEXT, 0, "Goes through the layouts while you play, and says each one's name. One button, or several held together: A, and then press them all. The game doesn't get them then.");
                add("The other way around", on(o.mirrored), R_MIRRORED, 0, "What's on the right goes on the left.");
                add("Sound of the Game Boy Advances", on(!o.unheard), R_UNHEARD, 0, "Theirs, with the game's.");
            }
            if (wii) add("Picture shape", o.wide(true) ? "16:9" : "4:3", R_SHAPE, 0, "The television the game is told there is. At 16:9 most show more at the sides.");
            else add("Picture shape", o.shape == Options::MORE ? "16:9, more at the sides" : o.shape == Options::STRETCHED ? "16:9, stretched" : "4:3", R_SHAPE, 0, "More at the sides: scenes are drawn wider, and the score and the menus keep their form. Some games leave things out there. Stretched is for those with a wide picture of their own.");
            if (wii && began.wii_region && !alike) {
                if (wii_video::european(began.wii_region))
                    add("PAL60 (EuRGB60)", on(o.wii_pal60), R_PAL60, 0, "Ask PAL games for 60 Hz. For 50 Hz, turn this and Progressive scan off. The game chooses its video mode at startup.");
                add("Video at boot", o.wii_init == 1 ? "On" : o.wii_init == 2 ? "Off" : "Auto", R_BOOTVI, 0, "Start with the Wii video interface active. Auto uses the game profile. Off uses the original startup. Restart the game to apply.");
                add("Progressive scan", on(o.wii_progressive), R_PROGRESSIVE, 0, "Ask for 480p if supported. Turn this off to test interlaced video. Takes effect at the next start.");
            }
            const std::string a = around::name(o.around);
            add("Around the picture", a.empty() ? "None" : a, R_AROUND, 0, "A picture of yours, from the card's cachalote/pictures. If it has a hole, or a rectangle of one color, the game goes there; if not, it's seen at the sides. Not with Game Boy Advances on this screen.");
            break;
        }
        case P_CONTROLS: {
            if (cafe) for (u32 k = 0; k < 4; k++)
                add(player(k), k_kinds[c.of_cafe(k)], R_PLAYER, (int)k, "What the game believes this player has. There's one GamePad; the others are Pro Controllers, or Wii Remotes for the games that ask for them. Whatever they really hold plays it, with the buttons of the Buttons section.");
            else for (u32 k = 0; k < 4; k++) {
                const Kind is = began.cartridge ? c.of_64(k) : c.of(k, wii);
                add(player(k), k_kinds[is], R_PLAYER, (int)k, wii ? "What the game believes this player has. Whatever they really hold plays it, with the buttons of the Buttons section."
                    : began.cartridge ? "What the game believes this player has. Whatever they really hold plays it, with the buttons of the Buttons section."
                    : is == ADVANCE ? "A Game Boy Advance with its cable on this controller port, run here and seen beside the game (Screens says where). What this player holds plays it."
                    : is == AWAY ? "Another console's Game Boy Advance on this controller port: there, Toronja Loader has it. Multiplayer says how they find each other."
                                 : "What the game believes this player has. A Game Boy Advance is for the games that use one: built in, it's on this screen too.");
                if (is == N64) {
                    static const char *const k_paks[] = {"Rumble and Controller Pak", "Rumble Pak", "Controller Pak", "Transfer Pak", "Nothing"};
                    add("   Its pak", k_paks[std::min<u32>(o.pak[k], Options::PAKS - 1)], R_PAK, (int)k, "A Rumble Pak is its motor, and a Controller Pak keeps some games' saves: both at once is right for nearly all. A Transfer Pak takes a Game Boy's game, for those that read its save. Some games want it there before they start.");
                    if (o.pak[k] == Options::TRANSFER) {
                        add("   Its Game Boy game", o.cartridge[k].empty() ? "None: press A" : gameboy::name(o.cartridge[k]), R_PLUG, (int)k, "One of Toronja Loader's list, if it's on this card, or any other: .gb or .gbc, or in a .zip.");
                        if (!o.cartridge[k].empty()) add("   Its save", o.kept[k].empty() ? "None" : gameboy::name(o.kept[k]), R_PLUG, (int)k, "What the game reads, and may change. Before it does there's a copy of it, as it was, in cachalote/transfer/before.");
                    }
                }
                if (is == ADVANCE) add("   Its cartridge", o.cartridge[k].empty() ? "None" : cartridges::name(o.cartridge[k]), R_CARTRIDGE, (int)k, "With none, the game sends it what it has to run, which is what most do. A few look for a game of theirs in it: yours go in the card's cachalote/gba, or in roms/gba, as .gba.");
            }
            add("Who is which player", "press A", R_ARRANGE, 0, "The console's own screen, to connect controllers and put them in order: here a player's number is the console's.");
            static const char *const speaker[] = {"Heard and felt", "Off", "Heard", "Felt"};
            if (wii && !cafe) add("Sound of the Wii Remotes", speaker[o.remotes], R_REMOTES, 0, "A Wii Remote has a speaker, and games play some voices and effects there. Heard: with the rest of the game. Felt: the controller hums them in the hand, by vibrating at their notes.");
            add("Vibration", on(!o.still), R_MOTORS, 0, "Controllers vibrate when the game's do. (The sound of the Wii Remotes is apart.)");
            if (!began.cartridge) add("Microphone", mic::k_sources[o.microphone], R_MIC, 0, cafe ? "The GamePad's, for the games that listen to it. Auto: a USB one, or the headset's in the console's jack, or the console's own if it has one. A button can blow into it: Buttons."
                : wii ? "For the games to talk and to sing: they find the two that a Wii had, plugged in. Auto: a USB one, or the headset's in the console's jack, or the console's own if it has one. None: they're unplugged."
                : "For the few games that came with one: it's in the second memory card slot. Auto: a USB one, or the headset's in the console's jack, or the console's own if it has one.");
            static const char *const held[] = {"Auto", "Upright", "Sideways"};
            if (!began.cartridge) add("A single Joy-Con is held", held[c.upright], R_UPRIGHT, 0, "Upright is as a remote, pointing at the screen. Sideways is as a small controller. Auto: upright for whoever has a Wii Remote that points, sideways for the rest.");
            if (wii) add("Of two Joy-Cons, the remote is", c.left_remote ? "The left one" : "The right one", R_LEFT, 0, "With both apart, one in each hand, one is the Wii Remote and the other the Nunchuk, and each feels its own shaking and turning. The buttons go with them.");
            add(k_desk ? "The keyboard and the mouse" : "The console's own controls", player(c.own), R_OWN, 0, "In the hands, the attached Joy-Cons, the touch screen and the console's motion are this player's.");
            add("Toronja Link's controls", player(c.linked), R_LINKED, 0, "What the player with the other console does is this player's. They can share a number with somebody here.");
            break;
        }
        case P_BUTTONS: {
            const Kind k = shown();
            if (wii || (k_gba && !began.cartridge)) add("Buttons of the", k == ADVANCE ? "Game Boy Advance" : k_kinds[k], R_KIND, 0, "Each kind of controller has its own, for whoever has that one.");
            add("Held as", one ? "A single Joy-Con" : "A full controller", R_HELD, 0, "Which list is seen here: a Joy-Con by itself has fewer buttons, so it has its own. What's in your hands uses its list by itself.");
            const Actions a = actions(k);
            for (u32 j = 0; j < a.count; j++) add(a.list[j].name, asking == (int)j ? "Press them now..." : c.map[k][one][j] ? names(c.map[k][one][j]) : "None", R_ACTION, (int)j,
                !strcmp(a.list[j].key, "point") ? "To touch the GamePad's screen without a touch screen: while it's held, the right stick moves a finger there. Pressed and let go alone, it's the button it is."
                : !strcmp(a.list[j].key, "next") ? "With fewer controllers here than players: it goes on to play the Game Boy Advance nobody holds, and then comes back. A touch on a screen does it too."
                : !strcmp(a.list[j].key, "stand") ? "While it's held, the remote stands with its front up, as some games ask of whoever wants something of them, and its buttons are those of the one that points."
                : k == SIDEWAYS && !strcmp(a.list[j].key, "centre") ? "For whoever doesn't hold it flat. If the game asks where it points, it lifts the remote too, to the middle of the screen."
                : !strcmp(a.list[j].key, "hold-push") ? "While it's held, the stick chosen below takes the remote back, away from the screen, and pushes it forward: a cue's stroke, say. It's as well the button it is."
                : strstr(a.list[j].key, "-half") ? "The trigger down, but without its click, for games that look at how far it is: to throw water while running, for a lighter shield. The row below says how far. A GameCube controller's own triggers do it by themselves."
                : !strcmp(a.list[j].key, "hold-swing") ? "While it's held, the stick chosen below swings the remote: a flick of it is a stroke. With no button for this, it always does." : "Any of these does it. To choose them: A, and then press them all together.");
            if (k == GAMECUBE) add("   How far that is", std::to_string(c.half) + "%", R_HALF, 0, "Of the way to the click, for the two above.");
            const Sticks w = sticks(k);
            for (u32 j = 0; j < w.count; j++) add(w.list[j].name, k_sticks[c.stick[k][j]], R_STICK, (int)j,
                k == SIDEWAYS && j ? "For games held sideways that ask for something to be pointed at: moving it, or touching the screen, lifts the remote. It's back as soon as the cross is used, or in three seconds." :
                !strcmp(w.list[j].key, "push") ? "Back, the remote goes away from the screen; forward, towards it. Moving a controller that feels it back and forth does it too." :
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
            if (!cafe && !alike) {
                static const char *const reach[] = {"Auto", "Original", "+20%", "+40%", "+60%", "+80%"};
                static const char *const sides[] = {"Auto", "Original", "+20%", "+40%", "+50%"};
                add("IR side reach", sides[o.ir_side], R_IR_SIDE, 0, "Extend left and right for motion and stick. Auto uses +50% in European Mario Strikers only.");
                add("IR off-screen", o.ir_loss ? "On" : "Off", R_IR_LOSS, 0, "Simulate losing the sensor bar at the last 2% of either axis. Move back towards the center to recover. Games decide how to react.");
                add("IR top reach", reach[o.ir_top], R_IR_TOP, 0, "Extend the upper limit for both motion and stick. Auto uses +80% in European Mario Strikers and the original range elsewhere.");
            }
            add("How fast it points", std::to_string(c.speed) + "%", R_SPEED, 0, "More takes less moving.");
            break;
        }
        case P_CHEATS: {
            if (!cheats) { add("There are none", "", R_CODE, -1, "They're for games, and this isn't one."); break; }
            const Search *const f = cheats->search;
            if (searching && f) {
                if (!f->on) {
                    add("Kind of number", Search::k_types[f->type], R_S_TYPE, 0, "Lives, coins and energy are small numbers most often; points, large ones. Positions and speeds, and some games' energy, have decimals.");
                    add("Value", number, R_S_NUMBER, 0, "The one you see in the game now.");
                    add("Search for it", "press A", R_S_FIRST, 0, "Every place of the game's memory that has it. Then play on until it's another one, and come back here: there will be fewer each time.");
                    add("Search without knowing it", "press A", R_S_ANY, 0, "For something with no number to see, as an energy bar: everything is kept as it is now, and next time you say whether it went up or down.");
                    break;
                }
                add("Places found", std::to_string(f->found), R_S_NEW, 0, f->found > 40 ? "Play on until it changes, come back, and choose what has become of it: there will be fewer. A here begins another search." : "Below, with what each has now. A here begins another search.");
                add("Value", number, R_S_NUMBER, 0, "The one you see in the game now.");
                add("It's that value now", "press A", R_S_EQUAL, 0, "Those that have it stay.");
                add("It has gone up", "press A", R_S_MORE, 0, "Since the last time you were asked. Those that have stay.");
                add("It has gone down", "press A", R_S_LESS, 0, "Since the last time you were asked. Those that have stay.");
                add("It has changed", "press A", R_S_CHANGED, 0, "Since the last time you were asked. Those that have stay.");
                add("It's the same", "press A", R_S_SAME, 0, "Since the last time you were asked. Those that are stay.");
                for (size_t k = 0; k < places.size(); k++) {
                    char t[16];
                    snprintf(t, sizeof t, "%08X", places[k]);
                    add(t, (f->is_held(places[k]) ? "held   " : "") + Search::show(f->type, f->read(f->type, places[k])), R_PLACE, (int)k, "A writes another number there. X holds it at the one it has, whatever the game does. Y makes a cheat of it, for always. If the game goes wrong, it wasn't that one.");
                }
                break;
            }
            add("Cheats", on(o.cheats), R_CHEATS, 0, cheats->book.all.empty() ? "There are none for this game. They go in the card's cachalote/GameSettings, in the files Dolphin has them in, or in cachalote/codes, as lists of Gecko codes." : "All of them at once. Each keeps its own choice, below.");
            if (f) add("Search the memory", "press A", R_SEARCH, 0, "To make a cheat: finds where the game keeps a number, as lives or coins, to change it or hold it.");
            for (size_t k = 0; k < cheats->book.all.size(); k++) {
                const codes::Code &x = cheats->book.all[k];
                add(ui::plain_name(x.name, 40), x.wrong.empty() ? on(x.on) : "Can't be", R_CODE, (int)k, x.wrong.empty() ? x.about.c_str() : x.wrong.c_str());
            }
            break;
        }
        case P_TOGETHER: {
            static const char *const link[] = {"Off", "Wi-Fi network", "Local wireless"};
            add("Share screens", link[o.link], R_LINK, 0, "Shows the game on another console that runs Toronja Link, which can play on it too.");
            if (cafe) break;
            if (!wii && !began.cartridge && k_gba) add("Game Boy Advances", o.wireless ? "Local wireless (LDN)" : "Local network", R_WAY, 0, "For the players whose controller is another console's Game Boy Advance. Local wireless: from console to console, with no router; the homebrew menu must be open over the same game on each. Screens can't be shared that way then. Local network: the router all are on.");
            break;
        }
        case P_ADVANCED:
            add("Vertical sync", on(o.vsync), R_VSYNC, 0, "On: each picture is given its turn on the screen, and the game keeps in step with it. Off: the screen shows the last one there is, with nobody waiting. The answer to the buttons can be a little quicker, and the motion less even.");
            if (cafe) break;
            if (cheats) add("Save the game's textures", on(o.dump), R_DUMP, 0, "For who makes texture packs: each one that's seen is written on the card, in cachalote/Dump/Textures, with the name a pack has to give it.");
            add("Leave pictures out when late", on(o.skip), R_SKIP, 0, "When the console can't keep up, some pictures aren't drawn, and the game keeps its speed.");
            if (effects) add("Wait for new effects", on(o.patient), R_PATIENT, 0, "An effect takes a moment to be made the first time it's seen. Off: the game goes on, and it's missing for that moment. On: the game stops until it's there. They're kept for other times.");
            if (!began.cartridge) add("Exact colors", on(o.exact), R_EXACT, 0, "Off: colors are rounded only where it could be seen, which is much less work for the graphics chip. On: at each step, as the console's own does.");
            if (playing && logs) add("Keep its log", "press A", R_LOG, 0, "For when something looks or sounds wrong, or goes slow: what the program has done until now is kept on the card, to be shared from the list, in Settings, Logs.");
    }
    if (k_desk) std::erase_if(r, [](const Row &x) { return for_consoles(x.what); });
    return r;
}

const ui::Screen &Menu::screen() {
    const std::vector<Row> r = rows();
    s.item = std::clamp(s.item, 0, std::max(0, (int)r.size() - 1));
    s.rows.clear(), s.about.clear();
    for (const Row &x : r) {
        ui::Row to;
        to.label = x.name, to.value = x.value;
        if (x.what == R_BETWEEN && o.between) to.colour = ui::S_WARN;
        if (asking >= 0 && (x.what == R_ACTION ? asking == x.which : x.what == R_NEXT)) to.colour = ui::S_WARN;
        s.rows.push_back(to);
    }
    const bool again = !alike && (late(R_LANGUAGE) || late(R_SHAPE) || late(R_EXACT) || late(R_PAL60) || late(R_PROGRESSIVE) || late(R_BOOTVI));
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
        s.about.push_back({k_desk ? on_a_desk(at->about) : at->about});
        if (!k_desk && at->what == (docked ? R_DOCKED : R_HANDHELD)) s.about.push_back({"The one in use now: the console is " + std::string(docked ? "in its dock." : "in your hands."), ui::S_PICK});
        if (at->what == R_BETWEEN && o.between) s.about.insert(s.about.begin(), {o.vsync ? "Experimental: with jerks, flicker or parts out of place, put it at Off." : "None are made now: Vertical sync is off, in Advanced options.", ui::S_WARN});
        if (const Filter *f = at->what == R_FILTER ? filters::find(o.filter) : nullptr; f) {
            if (f->heavy) s.about.push_back({filters::warning(*f), ui::S_WARN});
            char t[96];
            if (cost > 0) snprintf(t, sizeof t, "Measured now: %.1f of the 16.7 ms.", cost), s.about.push_back({t, cost > 4 ? ui::S_WARN : ui::S_PICK});
        }
        const bool more = o.shape == Options::MORE;
        if (at->what == R_SHAPE && playing && !wii && alike && more != (shape == Options::MORE)) s.about.push_back({"With others, scenes are as wide as when they all started.", ui::S_WARN});
        if (at->what == R_CODE && at->which >= 0) {
            const codes::Code &x = cheats->book.all[at->which];
            if (!o.cheats) s.about.push_back({"None is done while Cheats, above, is off.", ui::S_WARN});
            else if (alike) s.about.push_back({"With others, none is done.", ui::S_WARN});
            if (x.name.size() > 40) s.about.push_back({x.name, ui::S_PICK});
        }
        if (late(at->what)) s.about.push_back({again ? "It counts from the game's next start. \"Start it again\", on the left, does that now." : "It counts from the game's next start. With others, it's the room's.", ui::S_WARN});
    }
    const bool act = at && (!at->value.compare(0, 5, "press") || at->what == R_S_NUMBER || at->what == R_S_NEW);
    s.help = asking >= 0 ? "Together, and let go" : !s.in_rows ? playing ? "A  OK      B  Back to the game" : "A  OK      B  Close" : at && (at->what == R_ACTION || at->what == R_NEXT) ? "A  Set   X  None   Y  As it comes   B  Back" : at && at->what == R_PLACE ? "A  Write   X  Hold   Y  Make a cheat   B  Back" : act ? "A  OK      B  Back" : "Left/Right  Change      B  Back";
    scroll.fit(s);
    return s;
}

template <class T> static void turn(T &v, int by, int n) { v = (T)(((int)v + by + n) % n); }
void Menu::change(const Row &r, int by) {
    Settings &c = o.controls;
    const Kind k = shown();
    switch (r.what) {
        case R_PAL60: o.wii_pal60 ^= 1; break;
        case R_BOOTVI: turn(o.wii_init, by, 3); break;
        case R_PROGRESSIVE: o.wii_progressive ^= 1; break;
        case R_IR_SIDE: turn(o.ir_side, by, 5); break;
        case R_IR_LOSS: turn(o.ir_loss, by, 2); break;
        case R_IR_TOP: turn(o.ir_top, by, 6); break;
        case R_FPS: o.show_fps ^= 1; break;
        case R_RESOLUTION: o.show_size ^= 1; break;
        case R_STATS: o.show_stats ^= 1; break;
        case R_HANDHELD: o.handheld = another_size(o.handheld, by); break;
        case R_DOCKED: o.docked = another_size(o.docked, by); break;
        case R_FILTER: o.filter = filters::next(o.filter, by); break;
        case R_AROUND: o.around = around::next(o.around, by); break;
        case R_BETWEEN: turn(o.between, by, 3); break;
        case R_QUICK: o.quick ^= 1; break;
        case R_SKIP: o.skip ^= 1; break;
        case R_PATIENT: o.patient ^= 1; break;
        case R_EXACT: o.exact ^= 1; break;
        case R_VSYNC: o.vsync ^= 1; break;
        case R_SMALLER: turn(o.smaller, by, 3); break;
        case R_SLANTED: turn(o.slanted, by, 3); break;
        case R_LAYOUT: if (const u32 n = advances()) turn(o.layout[n - 1], by, screens::count(n)); break;
        case R_MIRRORED: o.mirrored ^= 1; break;
        case R_UNHEARD: o.unheard ^= 1; break;
        case R_REMOTES: {
            static constexpr u32 k_order[] = {Options::BOTH, Options::HEARD, Options::FELT, Options::NOWHERE};
            u32 is = std::find(k_order, k_order + 4, o.remotes) - k_order;
            turn(is, by, 4), o.remotes = k_order[is];
            break;
        }
        case R_MOTORS: o.still ^= 1; break;
        case R_CHEATS: o.cheats ^= 1; break;
        case R_PACK: if (cheats->pack) o.pack ^= 1; break;
        case R_DUMP: o.dump ^= 1; break;
        case R_CODE: if (r.which >= 0 && cheats->book.all[r.which].wrong.empty()) cheats->book.set(r.which, !cheats->book.all[r.which].on); break;
        case R_S_TYPE: turn(cheats->search->type, by, Search::TYPES); break;
        case R_MIC: if (k_desk) o.microphone = o.microphone == mic::OFF ? mic::AUTO : mic::OFF; else turn(o.microphone, by, mic::SOURCES); break;
        case R_VOLUME: turn(o.volume, by, std::size(k_volumes)); break;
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
        case R_PLAYER: if (cafe) c.step_cafe(r.which, by); else if (began.cartridge) c.kind[r.which] = c.kind[r.which] == NOTHING ? NUNCHUK : NOTHING; else c.step(r.which, wii, by); break;
        case R_CAFE: turn((o.*k_cafe[r.which]).layout, by, Options::CAFE_LAYOUTS); if ((o.*k_cafe[r.which]).layout < 2) (o.*k_cafe[r.which]).swapped = 0; break;
        case R_CAFE_SWAPPED: (o.*k_cafe[r.which]).swapped ^= 1; break;
        case R_PAK: turn(o.pak[r.which], by, (int)Options::PAKS); break;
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
        case R_HALF: c.half = std::clamp((int)c.half + 10 * by, 10, 100); break;
    }
}
void Menu::go(const Place &p) {
    s.section = p.section, s.item = p.item, s.in_rows = p.in_rows, one = p.one, searching = p.searching && cheats && cheats->search;
    if (searching && cheats->search->on) look();
}
void Menu::look() { places = cheats->search->found <= 40 ? cheats->search->places(40) : std::vector<u32>(); }
Menu::Asked Menu::keep(const Row &r, u32 down) {
    Search &f = *cheats->search;
    const auto ask_for = [&](const char *what, std::string now, int where, bool name) { return ask = what, text = std::move(now), typing = where, naming = name, TYPE; };
    if (r.what == R_PLACE) {
        const u32 at = places[r.which], v = f.read(f.type, at);
        if (down & X) return f.hold(f.type, at, v, !f.is_held(at)), STAY;
        if (down & Y) return ask_for("The cheat's name", "", r.which, true);
        return down & A ? ask_for("The number to write", Search::show(f.type, v), r.which, false) : STAY;
    }
    if (!(down & A)) return STAY;
    u32 v = 0;
    const bool fine = Search::parse(f.type, number, v);
    switch (r.what) {
        case R_SEARCH: searching = true, s.item = 0; if (f.on) look(); return STAY;
        case R_S_NUMBER: return ask_for("The number you see in the game", number, -1, false);
        case R_S_NEW: f.end(), places.clear(), s.item = 0; return STAY;
        case R_S_FIRST: case R_S_EQUAL:
            if (!fine) return said = "\"" + number + "\" isn't a number of that kind.", STAY;
            if (r.what == R_S_FIRST) f.begin(&v); else f.keep(Search::EQUAL, v);
            break;
        case R_S_ANY: f.begin(nullptr); break;
        case R_S_CHANGED: f.keep(Search::CHANGED); break;
        case R_S_SAME: f.keep(Search::SAME); break;
        case R_S_MORE: f.keep(Search::MORE); break;
        case R_S_LESS: f.keep(Search::LESS); break;
    }
    return look(), said = f.found ? "" : "There's none left: begin another search.", STAY;
}
void Menu::typed(const std::string &t) {
    ask = nullptr, changed = true;
    if (t.empty() || !cheats || !cheats->search) return;
    Search &f = *cheats->search;
    if (typing < 0) return void(number = t);
    if (typing >= (int)places.size()) return;
    const u32 at = places[typing], n = Search::size_of(f.type);
    u32 v = f.read(f.type, at);
    if (!naming) {
        if (!Search::parse(f.type, t, v)) return void(said = "\"" + t + "\" isn't a number of that kind.");
        f.write(f.type, at, v);
        if (f.is_held(at)) f.hold(f.type, at, v, true);
        return;
    }
    // as a Gecko code: the memory past the first 24 MB needs another beginning
    codes::Code c;
    c.name = t;
    const u32 far = at & 0xFE000000, head = (n == 1 ? 0u : n == 2 ? 0x02000000u : 0x04000000u) | (at & 0x01FFFFFF);
    if (far != 0x80000000) c.words = {0x42000000, far};
    c.words.insert(c.words.end(), {head, v});
    if (far != 0x80000000) c.words.insert(c.words.end(), {0xE0000000, 0x80008000});
    f.hold(f.type, at, v, false);
    said = cheats->book.keep(c) ? "It's among this game's cheats now, and on." : "It couldn't be written on the card.";
}
Menu::Asked Menu::press(const Row &r, u32 down) {
    Settings &c = o.controls;
    const int was = std::exchange(sure, -1);
    if (r.what >= R_SEARCH && r.what != R_CODE && r.what != R_S_TYPE) return keep(r, down);
    if (r.what == R_ACTION && down & (X | Y)) {
        const Action &a = actions(shown()).list[r.which];
        c.set(shown(), one, r.which, down & X ? 0 : one ? a.single : a.full);
    } else if (r.what == R_NEXT && down & (X | Y)) (cafe ? c.next_screens : c.next_layout) = down & X ? 0 : cafe ? L3 | R3 : R3;
    else if (down & A) switch (r.what) {
        case R_NEXT: asking = k_next, ready = false, most = waited = 0; break;
        case R_ACTION: asking = r.which, ready = false, most = waited = 0; break;
        case R_ARRANGE: return ARRANGE;
        case R_LOG: return LOG_NOW;
        case R_PLUG: return plug = r.which, PLUG;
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
        else if (most) o.controls.set(shown(), one, asking, most);
        return asking = -1, changed = true, STAY;
    }
    if (playing && in.down & (PLUS | MINUS) && (in.held & (PLUS | MINUS)) == (PLUS | MINUS)) return CLOSE;  // (as it was opened)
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
    } else if (down & B && searching && s.section < (int)pages.size() && pages[s.section] == P_CHEATS) searching = false, s.item = 0;
    else if (down & B) s.in_rows = false;
    else if (in.moves & (UP | DOWN)) s.item = (s.item + (in.moves & UP ? n - 1 : 1)) % n;
    else if (in.moves & (LEFT | RIGHT)) change(r[s.item], in.moves & RIGHT ? 1 : -1);
    return STAY;
}
