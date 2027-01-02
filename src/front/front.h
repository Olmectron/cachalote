// All that's seen before a program runs: the list of games, the program's own settings, and each game's window, with what its disc shows of
// itself (a Wii's channel, moving and heard, or a GameCube's picture), its settings and the button that starts it. The design is Toronja
// Loader's. It knows nothing of the platform: a FrontHost gives it the buttons, the screen touched and the sound.
#pragma once
#include <functional>
#include <future>

#include "../icon/cover.h"
#include "../icon/package.h"
#include "../net/together.h"
#include "games.h"
#include "tabs.h"
#include "host.h"

namespace update { struct Release; }
struct Updates;
struct Reports;
struct Front {
    Front(const Stage &stage, const FrontHost &host);
    ~Front();
    std::string choose();                                    // a game's file, or nothing: the player leaves
    std::unique_ptr<Together> together;                      // who else plays it, if it's with others
    bool again = false;                                      // there's another version of the program in its place: it's to be started
    std::string name(const std::string &path) const;         // as the list has it
    std::vector<u32> wait(const std::string &path);          // the picture for while it gets ready, 1280x720
    static int settings(const FrontHost &host, Options &o, const std::string &path, bool wii, bool playing, const std::string &title, const std::function<void(const u32 *over)> &show,
                        const std::function<bool(bool)> &home = {}, bool cafe = false, const Began &began = {}, Cheats *cheats = nullptr) { return show_settings(host, o, path, wii, playing, title, show, home, cafe, began, cheats); }

private:
    const Stage &stage;
    const FrontHost &host;
    Games games;
    Tabs tabs;
    std::vector<size_t> visible;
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
    std::string at_now() const { return at < 0 || size_t(at) >= visible.size() ? "" : games.all[visible[at]].path; }
    int own_settings(bool coversOnly = false);
    // Its own versions (updates.cpp)
    std::unique_ptr<Updates> updates;                        // null: they can't be changed here
    bool version(const update::Release &r, bool came);
    bool bring_version(const update::Release &r);
    bool online(const std::string &title, const std::function<std::string(float &part)> &what, const std::function<bool(icon::Net &, std::string &why)> &f, std::string &why);
    // The logs of games that went wrong (reports.cpp)
    std::unique_ptr<Reports> reports;
    void share(const std::string &path);
    void tell_failed();
    bool join_account();
    void logs_rows(ui::Screen &m, int row);
    void logs_pressed(int row, bool a, int step);
    void updates_rows(ui::Screen &m, int row);
    void updates_pressed(int row, bool a, int step);
    // The folders to look for games in, and the places on the network (places.cpp)
    void browse();
    bool change(places::Where &w, bool fresh_one);           // one of those places. True: it's to be kept
    bool meanwhile(const std::string &title, const std::string &what, const std::function<void()> &f);  // f takes long. False: the player didn't wait
    bool ask(const std::string &title, const std::string &text, const std::string &help);
    bool window(const Game &g);
    bool others(const Game &g);                              // others.cpp. True: it starts, for all
    bool settings(const Game &g);                            // true: it starts
    // Its icon in the HOME menu (home.cpp)
    struct ToHome;
    enum class Gallery { All, Steam, SD };
    bool to_home(const Game &g, bool ask, Gallery gallery = Gallery::All);
    std::vector<u32> local_art(const Game &g, bool home, icon::Shot *logo = nullptr);
    void say(const std::string &title, const std::string &text) { ask(title, text, "A  OK"); }
    bool choose_picture(ToHome &h, int &at);                 // false: B
    std::vector<u32> confirm_icon(ToHome &h, const std::string &source, std::vector<u32> made);  // empty: B
    std::vector<u32> artwork(const Game &g, bool home, icon::Shot *logo = nullptr, u64 match = 0);
    std::vector<u32> adjust(const icon::Shot &s, bool home, const Game &g, u64 match = 0);
    void put_at(const icon::Shot &s, int x, int y);
    struct Shown { Banner banner; std::unique_ptr<WiiLayout> channel; Tune tune; std::vector<u32> still; };  // still: a Wii U's, 1280x720
    void bar(int pressed, const Game &g);
    void card(const Game &g, const Shown &s, float t);
};
