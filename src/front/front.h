// All that's seen before a program runs: the list of games, the program's own settings, and each game's window, with what its disc shows of
// itself (a Wii's channel, moving and heard, or a GameCube's picture), its settings and the button that starts it. The design is Toronja
// Loader's. It knows nothing of the platform: a FrontHost gives it the buttons, the screen touched and the sound.
#pragma once
#include <functional>
#include <future>

#include "../net/together.h"
#include "games.h"
#include "input.h"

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
    std::function<float()> filter_cost;                      // ms the graphics chip took to show the last picture; 0: not measured since something changed
};

struct Options;
std::string settings_file(const FrontHost &host, const std::string &path);  // a game's
Options options_of(const FrontHost &host, const std::string &path);  // a game's

struct Front {
    Front(const Stage &stage, const FrontHost &host);
    ~Front();
    std::string choose();                                    // a game's file, or nothing: the player leaves
    std::unique_ptr<Together> together;                      // who else plays it, if it's with others
    std::string name(const std::string &path) const;         // as the list has it
    std::vector<u32> wait(const std::string &path);          // the picture for while it gets ready, 1280x720
    // The settings of a game, in this design. playing: over its picture, which `show` draws with what it's given over it, once for each time it's called
    static int settings(const FrontHost &host, Options &o, const std::string &path, bool wii, bool playing, const std::string &title, const std::function<void(const u32 *over)> &show);

private:
    const Stage &stage;
    const FrontHost &host;
    Games games;
    list::List view;
    Input in;
    std::vector<u32> picture;                                // 1280x720
    ui::Canvas c;
    std::vector<list::Zone> zones;
    int at = 0, tapped = -1;
    bool fresh = true, over = false;                         // the picture must be drawn again; the program must end

    bool next(WiiLayout *behind = nullptr);                  // shows it, and reads what's pressed. False: the program must end
    void foot(const std::string &help);
    void head(const std::string &title, const std::string &right = "");
    void fill();
    void go_to(const std::string &path);
    std::string at_now() const { return games.all.empty() ? "" : games.all[at].path; }
    int own_settings();
    void browse();
    bool ask(const std::string &title, const std::string &text, const std::string &help);
    bool window(const Game &g);
    bool others(const Game &g);                              // others.cpp. True: it starts, for all
    bool settings(const Game &g);                            // true: it starts
    struct Shown { Banner banner; std::unique_ptr<WiiLayout> channel; Tune tune; };
    void bar(int pressed);
    void card(const Game &g, const Banner &b, float t);
};
