// What's chosen for a game (front/settings.h has the screen it's chosen on).
#pragma once
#include "../hw/joy.h"
#include "controls.h"
#include "language.h"

extern const char *const k_cafe_layouts[];
struct Options {
    controls::Settings controls;
    u32 ir_side = 0, ir_loss = 0;
    float pointer_x(float x, bool strikers) const {
        constexpr float scale[] = {1, 1, 1.2f, 1.4f, 1.5f};
        return x * (!ir_side && strikers ? 1.5f : scale[ir_side < 5 ? ir_side : 0]);
    }
    bool outside(float x, float y) const {
        return ir_loss && (x > .98f || x < -.98f || y > .98f || y < -.98f);
    }
    u32 ir_top = 0; // Auto, original, or one of four extensions of the upward IR range.
    float pointer_y(float y, bool strikers) const {
        constexpr float extra[] = {0, 0, .2f, .4f, .6f, .8f};
        const float reach = !ir_top && strikers ? .8f : extra[ir_top < 6 ? ir_top : 0];
        // Preserve the bottom edge and move the center and upper edge together.
        return y + .5f * (y + 1.f) * reach;
    }
    // the frame buffer's size with the console in its player's hands and in its dock, in quarters of a pixel for each of the GameCube's; 0: as `usual` has it.
    // Among those to choose are the ones that a screen of 720 lines and one of 1080 have a line for each of
    u32 handheld = 0, docked = 0;
    static constexpr u32 SIZES[] = {0, 4, 6, 7, 8, 9, 10, 12, 16};
#ifdef DESKTOP
    static inline u32 by_screen = 8;  // (what a PC's screen is worth: always "in the dock")
    static u32 usual(bool) { return by_screen; }
#else
    static constexpr u32 usual(bool in_dock) { return in_dock ? 8 : 6; }
#endif
    u32 quarters(bool in_dock) const { const u32 q = in_dock ? docked : handheld; return q ? q : usual(in_dock); }
    u32 show_fps = 0, show_size = 0, show_stats = 0;  // front/readings.h
    u32 link = 0;                  // Toronja Link: 0 no, 1 by the network, 2 from console to console
    u32 between = 0;               // pictures in between: 1 up to sixty a second, 2 as many as the screen has times, a hundred and twenty
    u32 quick = 0;                 // a European game of 50 pictures a second goes at 60 (System::quick)
    u32 exact = 0;                 // colors rounded at each of the chip's stages, as it does (g_quick_colors: where they aren't)
    u32 patient = 0;               // the picture waits for effects that are new
    u32 skip = 0;                  // when it's late, pictures left out
    u32 smaller = 0;               // the scene, when the graphics chip can't keep up: down to 75% of its size, or to 50%
    u32 cheats = 1;                // the game's codes that are on are done (mods/codes.h)
    u32 vsync = 1;                 // each picture has its turn on the screen, and the program follows it. Without: the last one made is what's shown
    u32 pack = 1, dump = 0;        // the game's textures are a pack's, if there's one for it; and its own are kept as files (mods/textures.h)
    u32 slanted = 0;               // textures seen at a slant: as the game has them, sharper, sharpest
    // for the renderer, in quarters of a pixel for each of the console's
    u32 least(u32 quarters) const { return smaller ? (quarters * (4 - std::min(smaller, 2u)) + 3) / 4 : 0; }
    u32 samples() const { return slanted ? slanted > 1 ? 16 : 4 : 1; }
    enum Shape : u32 { USUAL, NARROW, MORE, STRETCHED };
    u32 wii_pal60 = 1, wii_progressive = 1, wii_init = 0;  // PAL60 is only offered on PAL discs
    u32 shape = USUAL;             // the picture's: a Wii's 16:9 and a GameCube's 4:3; both 4:3; 16:9 with more at the sides; as it is, but wide
    bool wide(bool wii) const { return wii ? shape != NARROW : shape >= MORE; }  // it's shown at 16:9
    u32 language = 0;              // the one the game finds its console in: 0, this console's own; or one of language::Language, and 1
    u32 speaks(u32 offered) const { return language::nearest(language ? language - 1 : language::console, offered); }
    std::string filter;            // the picture's (front/filters.h), by its file
    std::string around;            // the picture's surroundings (front/around.h), by their file
    // ---- Game Boy Advances, on the ports whose players have one (controls::Settings::kind)
    u32 wireless = 1;              // others' come from console to console, or by the network, as theirs do by themselves
    std::string cartridge[4];      // the files of this console's own, "": none
    // ---- what's plugged in a Nintendo 64's controllers (n64/machine.h), and a Transfer Pak's Game Boy game: that one is `cartridge` there, and this its save
    enum Plugged : u32 { BOTH_PAKS, RUMBLE, MEMORY, TRANSFER, NO_PAK, PAKS };
    u32 pak[4]{};
    std::string kept[4];
    u32 layout[4]{};               // how they're seen, by how many there are (front/screens.h)
    u32 mirrored = 0, unheard = 0;
    JoyPlan plan(bool wii) const;
    enum Speaker : u32 { BOTH, NOWHERE, HEARD, FELT };
    u32 remotes = BOTH;            // the Wii Remotes' own speakers: in the television's sound, and by what the controllers do in the hands (feel.h)
    bool remotes_heard() const { return remotes == BOTH || remotes == HEARD; }
    bool remotes_felt() const { return remotes == BOTH || remotes == FELT; }
    u32 still = 0;                 // the controllers' motors don't turn
    u32 volume = 0;                // k_volumes (louder.h): 0, the game's own
    u32 microphone = 0;            // where the games that listen to one hear: mic::Source
    // ---- a Wii U's two screens: how they're laid (k_cafe_layouts), and whether they change places. What's seen here; here too while Toronja Link has somebody; and there
    struct Screens { u32 layout = 0, swapped = 0; };
    static constexpr u32 CAFE_LAYOUTS = 7;
    Screens cafe{5, 0}, cafe_with{0, 0}, cafe_there{1, 0};
    bool load(const std::string &path);
    void save(const std::string &path) const;
};
