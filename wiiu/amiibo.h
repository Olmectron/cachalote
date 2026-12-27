// Amiibos: the figure on this console's own reader, or on the one of a console that runs Toronja Link. nn_nfp (nfp.cpp) is what the programs see of it.
#pragma once
#include <memory>

#include "../src/common.h"

struct Link;
namespace amiibo {
constexpr u32 AREA = 0xD8, ALL = 0x298;
struct Day { u16 year = 0; u8 month = 0, day = 0; };  // January is 1, and so is the first
struct Figure {
    u8 uid[10]{}, uid_size = 0, character[3]{}, series = 0, type = 0, version = 0;  // character: the two of its number as they are there, and which one of it; type: 0 a figure, 1 a card, 2 of yarn
    u16 number = 0;                                                                 // the model's
    bool owned = false;                                                             // it has been given an owner and a name: these
    u8 mii[0x60]{}, letters = 0;                                                    // as it's kept there, a 3DS's
    u16 name[11]{};
    Day since, written;
    u16 writes = 0;
    bool known = false, has_area = false;                                           // known: what follows is
    u32 whose = 0;                                                                  // the program's number, which it opens it with
    u64 title = 0;
    u8 made_on = 0xFF;                                                              // 0 or 2 a 3DS, 1 a Wii U, 3 a Switch
    u8 area[AREA]{};                                                                // the program's own
};
void take(const u8 *all, Figure &f);  // what nfp:dbg's GetAll says of a figure, ALL bytes
enum Answer { OK, NO_AREA, ANOTHERS, ALREADY, GONE, FAILED };

// This console's own reader. Called by one thread at a time; it may take long
struct Own {
    enum Saw { CLOSED, EMPTY, SAME, NEW };                                          // CLOSED: there's no reader now
    virtual ~Own() = default;
    virtual Saw look(Figure &f) = 0;                                                // it's turned on if it isn't
    virtual void off() = 0;
    virtual Answer area(u32 whose, u8 *to) = 0;
    virtual Answer write(bool create, u32 whose, const u8 *data, u32 n) = 0;        // to the figure itself
    virtual bool owner() = 0;                                                       // the console's own screen that gives a figure its owner and name; false: it can't
};
// Whichever it's on. Its own thread talks to the readers, only while a program looks for a figure
struct Reader {
    explicit Reader(std::unique_ptr<Own> own);
    ~Reader();
    void look(bool on);
    void link(Link *l);                                                             // or null, before it goes away
    u32 there();                                                                    // the figure's number: another one each time one is put there; 0: none
    bool read(u32 number, Figure &f);
    // What takes long, done by its own thread, one at a time: to see the area (only if it isn't known), to write it, to make it, and the console's own screen for owners
    struct Job { enum What : u8 { SEE, WRITE, CREATE, OWNER } what; u32 number = 0, whose = 0; u8 area[AREA]{}; };
    void start(const Job &j);
    bool finished(Job &j, Answer &a);                                               // it's over: how it went, and the area

private:
    struct Parts;
    std::unique_ptr<Parts> p;
};
}  // namespace amiibo
extern amiibo::Reader *g_amiibos;  // whoever runs the program puts it there; null: no figure is ever found
void nfp_field();                  // once a field, with the system's lock
bool nfp_looking();                // the program waits for a figure
