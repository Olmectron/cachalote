// The screen a game's settings are chosen on, before it starts and over it: sections on the left, the chosen one's rows on the right, and what
// each is for. Its keys and what's on it; Front::settings (front.h) draws it.
#pragma once
#include "../input/options.h"
#include "host.h"
#include "scroll.h"

struct Menu {
    enum Asked { STAY, CLOSE, LEAVE, START, ARRANGE, FOR_ALL, HOME, AGAIN };  // AGAIN: it's to start from the beginning. What whoever shows it must do
    Menu(Options &o, bool wii, bool playing, bool docked, bool cafe = false, const Began &began = {});  // cafe: a Wii U's, that has options of its own, and only some of the others'
    Asked keys(const Input &in);   // sixty times a second
    const ui::Screen &screen();    // as it is now
    bool changed = true;           // since it was last drawn
    bool effects = false;          // new effects can be made while the picture goes on
    bool alike = false;            // others are playing the same
    int home = 0;                  // its icon in the HOME menu: 0 there can't be one, 1 it isn't there, 2 it is
    float cost = 0;                // ms the graphics chip takes to show a picture as it's chosen here, 0: not known

private:
    struct Row { std::string name, value; int what, which; const char *about; };
    enum { P_GENERAL, P_GRAPHICS, P_SCREENS, P_CONTROLS, P_BUTTONS, P_MOTION, P_TOGETHER, P_ADVANCED };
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
    bool ready = false;
    u32 most = 0, waited = 0;
    int sure = -1;                          // the row, or button (~), that A does if it's pressed again
    std::string said;                       // what was just done
    std::vector<Row> rows() const;
    controls::Kind shown() const;
    u32 advances() const;                   // seen on this screen
    bool late(int what) const;              // it's only looked at as the game starts, and it began with another
    void change(const Row &r, int by);
    Asked press(const Row &r, u32 down);
};
