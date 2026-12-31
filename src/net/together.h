// A game played on several consoles. Two ways, and both begin in a room one console makes and the others find:
//
// ALIKE: each console runs the whole program, draws it and is heard by itself, and only the controllers travel. The one that made the room says what
// each field's controllers are (its own, and the last that came from the others), and nobody runs a field before being told: so all of them see the
// same, to the last bit of memory. What each console's chip or clock does its own way (hw/system.h, `Same`) isn't seen by the program.
//
// CABLE: each console runs its own game, and only the network adapter's frames travel (hw/lan.h), for the games that had one of their own.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "../hw/lan.h"
#include "../hw/system.h"

struct Together : Same, Wire {
    enum What : u8 { ALIKE, CABLE };
    enum Way { WIRELESS = 1, NETWORK = 2 };  // the consoles' own local wireless, or the network they are on
    enum State {
        OFF,      // no link yet, or it can't be
        LOOKING,  // for rooms
        BUSY,     // making one, or going to one: some seconds
        ROOM,     // in one, before the game
        GETTING,  // the game is about to begin here: what it needs is on its way
        READY,    // it can begin
        PLAYING,
        ALONE,    // that's over, and each goes on by itself
    };
    struct Game {
        std::string title;
        u64 key = 0;          // of its disc: the same one is in all of them
        std::string saves;    // its folder
        bool wii = false;
        std::function<std::map<std::string, std::vector<u8>>()> kept;  // what's saved, as a file or two; none: those of its folder
    };
    struct Setup { s64 clock = 0; bool wide = true, widen = false; u32 language = language::ENGLISH; };  // what the program can see of a console
    struct Found { std::string name, game; u32 players = 0; bool fits = false, busy = false; What what = ALIKE; };  // fits: the same game
    struct Console { std::string name; u32 first = 0, count = 1; bool host = false, me = false; double trip = 0; };
    struct Seen {             // for the menus: how things are, at any time
        State state = OFF;
        bool host = false;
        What what = ALIKE;        // the room it's in
        u32 got = 0;              // GETTING: how much of what's saved has come, in a hundred
        std::vector<Found> rooms;
        std::vector<Console> consoles;
    };

    // ---- before the game: all of it comes back at once, and is done a little later
    virtual void open(Way way) = 0;
    virtual void make(What what) = 0;
    virtual void go(u32 room) = 0;         // one of Seen::rooms
    virtual void leave() = 0;              // the room
    virtual void players(u32 count) = 0;   // how many play on this console
    virtual void fair(bool on) = 0;        // the room's console waits for its own controllers as long as the others wait for theirs
    virtual void start(const Setup &s) = 0;  // the room's console: all begin
    virtual Seen seen() = 0;
    virtual std::string said() = 0;        // something to tell the player, once
    // ---- the game (what: ALIKE)
    virtual What what() = 0;
    virtual Way way() = 0;
    virtual Setup setup() = 0;
    virtual std::string saves() = 0;       // where it keeps what it saves: a guest has the room's, in a folder of its own
    std::function<void(u32 player, Pad &)> held;          // what a player of this console holds now: once a field
    std::function<void(u32 player, WiiPad &)> held_remote;  // and a hundred times a second
    std::function<bool(const std::string &)> waiting;  // called while it waits for others: what for. False: the player leaves
    virtual bool pad(u32 port, Pad &p) = 0;       // false: this console is alone, and its own controllers are
    virtual bool remote(u32 n, WiiPad &p) = 0;    // the same; a hundred times a second
    virtual int here(u32 port) const = 0;         // which of this console's players has that one; -1: none
    double waited = 0;                     // seconds, all in all, for the others
    virtual void stopped(bool on) = 0;     // this console's player opened a menu
    virtual bool hurry() = 0;              // this field needn't be shown: this console is too far behind the room's
    virtual u32 delay() const = 0;         // fields between a guest's hand and the game
    virtual std::string log() = 0;         // how it goes, since the last time
};
// Without menus, for tests: a room that begins with so many others in it, or, with none, to the first one found. False: it can't be
bool together_by_itself(Together &t, u32 others, Together::Way way, const Together::Setup &s, const std::function<bool(const std::string &)> &tell, Together::What what = Together::ALIKE);
extern const bool k_together;  // this build has a link
// Null in a build without a link. name: this console's, for the others; empty: its first user's
Together *new_together(const Together::Game &g, const std::string &name = "");
