// What's chosen for a game (front/settings.h has the screen it's chosen on).
#pragma once
#include "../hw/joy.h"
#include "controls.h"
#include "language.h"

extern const char *const k_cafe_layouts[];
struct Options {
    controls::Settings controls;
    u32 handheld = 0, docked = 0;  // the frame buffer's size with the console in its player's hands and in its dock, 1 to 4 times the GameCube's; 0: as `scale` has it
    static constexpr u32 usual(bool in_dock) { return in_dock ? 2 : 1; }
    u32 scale(bool in_dock) const { const u32 s = in_dock ? docked : handheld; return s ? s : usual(in_dock); }
    u32 show_fps = 0, show_size = 0, show_stats = 0;  // front/readings.h
    u32 link = 0;                  // Toronja Link: 0 no, 1 by the network, 2 from console to console
    u32 between = 0;               // pictures in between for programs that draw thirty a second
    u32 exact = 0;                 // colors rounded at each of the chip's stages, as it does (g_quick_colors: where they aren't)
    u32 patient = 0;               // the picture waits for effects that are new
    u32 skip = 0;                  // when it's late, pictures left out
    u32 smaller = 0;               // the scene, when the graphics chip can't keep up: down to 75% of its size, or to 50%
    u32 slanted = 0;               // textures seen at a slant: as the game has them, sharper, sharpest
    // for the renderer, in quarters of a pixel for each of the console's
    u32 least(u32 scale) const { return smaller ? scale * (4 - std::min(smaller, 2u)) : 0; }
    u32 samples() const { return slanted ? slanted > 1 ? 16 : 4 : 1; }
    enum Shape : u32 { USUAL, NARROW, MORE, STRETCHED };
    u32 shape = USUAL;             // the picture's: a Wii's 16:9 and a GameCube's 4:3; both 4:3; 16:9 with more at the sides; as it is, but wide
    bool wide(bool wii) const { return wii ? shape != NARROW : shape >= MORE; }  // it's shown at 16:9
    u32 language = 0;              // the one the game finds its console in: 0, this console's own; or one of language::Language, and 1
    u32 speaks(u32 offered) const { return language::nearest(language ? language - 1 : language::console, offered); }
    std::string filter;            // the picture's (front/filters.h), by its file
    std::string around;            // the picture's surroundings (front/around.h), by their file
    // ---- Game Boy Advances, on the ports whose players have one (controls::Settings::kind)
    u32 wireless = 1;              // others' come from console to console, or by the network, as theirs do by themselves
    std::string cartridge[4];      // the files of this console's own, "": none
    u32 layout[4]{};               // how they're seen, by how many there are (front/screens.h)
    u32 mirrored = 0, unheard = 0;
    JoyPlan plan(bool wii) const;
    u32 remotes_silent = 0;        // the Wii Remotes' own speakers aren't heard
    // ---- a Wii U's two screens: how they're laid (k_cafe_layouts), and whether they change places. What's seen here; here too while Toronja Link has somebody; and there
    struct Screens { u32 layout = 0, swapped = 0; };
    static constexpr u32 CAFE_LAYOUTS = 7;
    Screens cafe{5, 0}, cafe_with{0, 0}, cafe_there{1, 0};
    bool load(const std::string &path);
    void save(const std::string &path) const;
};
