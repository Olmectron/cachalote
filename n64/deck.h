// A Nintendo 64 in the place of a System's own program: its pictures are drawn with that System's renderer, and its host gives the controllers and takes the sound.
#pragma once
#include "../src/hw/system.h"
#include "machine.h"

namespace n64 {

struct Deck : OtherConsole {
    explicit Deck(System &s) : s(s) {}
    System &s;
    Machine m;
    bool start(Rom &&rom, const std::string &saves = "");  // saves: the folder and the name its files begin with
    ~Deck();                                               // (what was changed is kept)
    void plug(u32 port, Pak, const std::string &game, const std::string &save, const std::string &before);  // a Transfer Pak's: a Game Boy's game, its save, and the folder for copies of it
    void field() override;
    struct { Pak pak = Pak::NONE; std::string game, save; } plugged[4];
    double seconds() const override { return m.rom.fifty ? 1 / 50.0 : 1 / 60.0; }
};

}  // namespace n64
