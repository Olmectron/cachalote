// The screen a game's settings are chosen on, before it starts and over it: sections on the left, the chosen one's rows on the right, and what
// each is for. Its keys and what's on it; Front::settings (front.h) draws it.
#pragma once
#include "../input/options.h"
#include "../mods/cheats.h"
#include "host.h"
#include "scroll.h"

struct Menu {
    enum Asked { STAY, CLOSE, LEAVE, START, ARRANGE, FOR_ALL, HOME, AGAIN, TYPE, PLUG, LOG_NOW };  // AGAIN: it's to start from the beginning; TYPE: `typed` is asked for, with what `ask` says; PLUG: a Game Boy's game for the Transfer Pak of player `plug`; LOG_NOW: the log is to be kept, and `kept_log` says how it went. What whoever shows it must do
    Menu(Options &o, bool wii, bool playing, bool docked, bool cafe = false, const Began &began = {});  // cafe: a Wii U's, that has options of its own, and only some of the others'
    Asked keys(const Input &in);   // sixty times a second
    const ui::Screen &screen();    // as it is now
    bool changed = true;           // since it was last drawn
    bool effects = false;          // new effects can be made while the picture goes on
    bool alike = false;            // others are playing the same
    int home = 0;                  // its icon in the HOME menu: 0 there can't be one, 1 it isn't there, 2 it is
    Cheats *cheats = nullptr;      // none: they aren't for this game
    const char *ask = nullptr;
    std::string text;              // what there's to begin with
    void typed(const std::string &t);
    int plug = 0;
    bool logs = false;             // it can be
    void kept_log(bool good) { said = good ? k_desk ? "It's kept, in the logs folder beside the program." : "It's kept. To share it, in the list: Settings, Logs." : "It couldn't be written on the card.", changed = true; }
    float cost = 0;                // ms the graphics chip takes to show a picture as it's chosen here, 0: not known
    struct Place { int section = 0, item = 0; bool in_rows = false, searching = false; u32 one = 0; bool fast = false; };
    Place place() const { return s.section < (int)pages.size() ? Place{s.section, s.item, s.in_rows, searching, one, ff_page} : Place{}; }
    void go(const Place &p);
    void held_as(bool single) { one = single; }  // whose list of buttons is seen first

private:
    struct Row { std::string name, value; int what, which; const char *about; };
    enum { P_GENERAL, P_GRAPHICS, P_SCREENS, P_CONTROLS, P_BUTTONS, P_MOTION, P_CHEATS, P_TOGETHER, P_ADVANCED };
    Options &o;
    const bool wii, playing, docked, cafe;
    const u32 shape;                        // as the game has it
    const Began began;
    ui::Screen s;
    Scroll scroll;
    std::vector<int> pages;
    controls::Kind kind = controls::KINDS;  // whose buttons are shown
    u32 one = 0;                            // of a single Joy-Con
    int asking = -1;                        // the action whose buttons are waited for
    bool ff_page = false;
    bool ready = false;
    u32 most = 0, waited = 0;
    int sure = -1;                          // the row, or button (~), that A does if it's pressed again
    std::string said;                       // what was just done
    // the search of the memory
    bool searching = false;                 // it's what's seen in Cheats
    std::string number = "100";             // what's looked for
    int typing = -1;                        // what's being asked for: -1, that; or the place it's written to
    bool naming = false;                    // or the name of the cheat of that place
    std::vector<u32> places;
    void look();                            // for those there are now
    Asked keep(const Row &r, u32 down);
    std::vector<Row> rows() const;
    controls::Kind shown() const;
    u32 advances() const;                   // seen on this screen
    bool late(int what) const;              // it's only looked at as the game starts, and it began with another
    void change(const Row &r, int by);
    Asked press(const Row &r, u32 down);
};
