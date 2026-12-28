// The games there are: files in some folders, what their discs say of themselves, and a picture of each, kept so that it's read only once.
#pragma once
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../input/language.h"
#include "banner.h"
#include "layout.h"
#include "list.h"
#include "stage.h"

struct Game {
    std::string path, file;     // file: its name, without the folder nor what a first part's name ends in
    u64 size = 0;               // of all its parts
    enum { UNKNOWN, KNOWN, BAD } state = UNKNOWN;
    bool wii = false, program = false;
    bool cafe = false;          // a Wii U's: another program runs it (wiiu/)
    int disc = 0, discs = 1;    // of a game on more than one: which of them it is, and how many are here. Only the first of them is in the list
    std::string id, name, maker, about, why;
    std::vector<u32> picture;   // list::PIC_W x PIC_H
};
inline u32 languages_of(const Game &g) { return g.program || g.id.size() < 4 ? 0 : language::offered(g.cafe ? language::WII_U : g.wii ? language::WII : language::GAMECUBE, g.id[3]); }
bool is_game(const std::string &file);
// A layout as it is now, seen_width by seen_height of it, to tw by th points, and how much there is to see in it. 0: it couldn't be drawn
u64 picture_now(const Stage &stage, WiiLayout &l, float seen_width, float seen_height, u32 tw, u32 th, std::vector<u32> &p);

struct Games {
    std::string home;           // the program's folder: games, cache, folders.txt and common.key are there
    std::vector<Game> all;      // by name
    ~Games() { stop(); }
    void look();                // in games, the folders of folders.txt, and those one deep in them
    void read(const u16 *font); // begins to read what they say, on another thread
    void stop();
    // What was read since the last time goes into `all`. A Wii's picture is drawn here, on the stage. True: something is new
    bool take(const Stage &stage);
    std::unique_ptr<Disc> next_disc(const Disc &now);  // the next one of the same game, wherever it is and whatever its file's name
    bool reading() const { return !done; }
    std::vector<std::string> folders() const;
    void add_folder(const std::string &path) const;

private:
    struct Found { Game g; std::unique_ptr<WiiLayout> icon; };
    std::thread thread;
    std::mutex mutex;
    std::deque<Found> found;
    std::vector<Game> rest;     // the discs that aren't in the list
    void fold();
    std::atomic<bool> stopping = false, done = true;
    std::string kept(const Game &g) const;
    bool load(Game &g) const;
    void save(const Game &g) const;
};
