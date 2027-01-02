// What the menus have from whoever runs them, and the screen a game's settings are chosen on: before it starts and over it. The rest of them is front.h's.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "input.h"

namespace icon { struct Shortcut; struct Net; struct Shot; }
// Who asked for what's shown over a game, and what they have in their hands (guide.h)
struct Holder {
    enum Has { FULL, PAIR, OWN, LINKED, LEFT_SIDE, RIGHT_SIDE, LEFT_UP, RIGHT_UP, KEYS } has = FULL;  // OWN: the console's own; LINKED: another console, by Toronja Link; KEYS: a PC's; the others, a Joy-Con by itself
    int player = -1;      // -1: nobody did
    bool moves = false;   // what they hold feels its moving
    bool points = false;  // and that moves where it points
    bool touches = false; // there's a screen to touch, and it points, or is the GamePad's
    std::string (*key)(u32 buttons) = nullptr;  // KEYS: what's pressed for a button, or for all of a stick
};
// A PC has no card, no dock and no Joy-Cons: what the menus say of them isn't for it
#ifdef DESKTOP
constexpr bool k_desk = true;
#else
constexpr bool k_desk = false;
#endif
struct FrontHost {
    std::string home, root;                                  // the program's folder, and where going through the folders begins
    std::string other_theme;                                 // a theme.txt to begin with, when there's none in home
    const u16 *font = nullptr;                               // 16x16, a bit a point, from the letter 0 on
    std::function<bool(u32 &held, Touch &t)> read;           // once a picture. False: the program must end
    std::function<void(const s16 *stereo, u32 frames, u32 rate)> sound;
    std::function<u32()> sounding;                           // how many frames of it wait to be heard, at 48 kHz
    std::function<void()> arrange;                           // the console's own screen of who is which player
    std::function<s64()> now;                                // the clock on the wall, in seconds since 1970
    bool link = false;                                       // there can be others (net/together.h)
    std::function<bool()> docked = [] { return true; };      // the console is in its dock
    bool effects = false;                                    // new effects can be made while the picture goes on (gx/paint.h)
    bool alike = false;                                      // others are playing the same: the picture's shape is the room's
    // A game's icon in the console's HOME menu: whether it's there, to put it (its picture, 256x256), to take it out. None: not on this console
    std::function<bool(u64 id)> icon_there;
    std::function<bool(const icon::Shortcut &s, const std::vector<u32> &picture, std::string &why)> put_icon;
    std::function<bool(u64 id, std::string &why)> take_icon;
    std::function<void(std::string &name, const char *what)> type;  // the console's keyboard
    // Takes a drive on USB, usb:/ from then on: what it's called, or why there's none. None: this isn't a console
    std::function<bool(std::string &name, std::string &why)> drive;
    std::function<std::vector<std::string>()> drives;        // a PC's: "C:", "D:"
    bool network = false;                                    // net:/, the places of places/places.h
    std::function<void()> miis;                              // the console's own editor of Miis
    std::function<std::unique_ptr<icon::Net>()> net;         // null: it isn't on the internet
    std::string self, console;                               // the program's own file, and how the files published for this console are called (net/update.h). None: it isn't changed from here
    std::function<std::string()> address;                    // this console's in its network: "192.168.1.20"; empty: it isn't on any
    std::function<void()> keep_log;                          // how the log is written has changed (net/report.h)
    std::function<bool()> save_log;                          // the log as it is now, to be given later
    Holder holder;
    std::function<u32()> holding;                            // what that player holds, as the controls have it (input/controls.h). None: as `read` has it
    std::function<void()> in_menus;                          // from here on, keys are what the menus call them. None: there's only one way
    std::function<float()> filter_cost;                      // ms the graphics chip took to show the last picture; 0: not measured since something changed
};

struct Options;
struct Cheats;
// Which languages the game's console could be put in (input/language.h), and whether it's from where televisions had 50 pictures a second, and a Nintendo 64's cartridge; and what a game that's playing found as it started: -1, there's nothing to look at again
struct Began { u32 languages = 0; bool fifty = false; int language = -1, wide = -1, exact = -1; bool cartridge = false; char wii_region = 0; int pal60 = -1, progressive = -1, wii_init = -1; };
std::string short_name(const std::string &path);  // Game::file
std::string settings_file(const FrontHost &host, const std::string &path);  // a game's
Options options_of(const FrontHost &host, const std::string &path, bool cafe = false);  // a game's
// The settings of a game, in the menus' design; Menu::Asked. playing: over its picture, which `show` draws with what it's given over it, once for each time it's called
// home: of its icon in the HOME menu, whether it's there; true: once it has been put or taken out, if the player still wants. cafe: it's a Wii U's
int show_settings(const FrontHost &host, Options &o, const std::string &path, bool wii, bool playing, const std::string &title, const std::function<void(const u32 *over)> &show,
                  const std::function<bool(bool)> &home = {}, bool cafe = false, const Began &began = {}, Cheats *cheats = nullptr);
