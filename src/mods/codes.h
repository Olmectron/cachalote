// Cheats and patches, in the files Dolphin has them in: GameSettings/GAMEID.ini, with its [OnFrame], [ActionReplay] and [Gecko] and which of them are on. Besides, the
// lists that go around for the Wii's cheat programs: codes/GAMEID.txt and GAMEID.gct. What they do is done here, natively: run.h.
#pragma once
#include <string>
#include <vector>

#include "../common.h"

namespace codes {
enum Kind : u8 { PATCH, REPLAY, GECKO };
struct Code {
    std::string name, by, notes;  // by: whoever made it
    Kind kind = GECKO;
    bool on = false, usual = false;  // usual: on, unless the game's own file says otherwise
    std::vector<u32> words;       // two a line. A patch's are four: its address, how many bytes and whether it compares (| 8), what's written, what has to be there before
    std::string wrong;            // why it can't be done
    std::string about;            // for whoever chooses: its notes, whose it is
};
struct Book {
    std::vector<Code> all;
    u32 changes = 0;              // one more each time something here changes
    void open(const std::string &home, const std::string &id, u32 revision = 0);
    void set(size_t k, bool on);  // and it's written
    bool keep(Code c);            // one more, of the player's, at the end of the game's file; on
    bool drop(size_t k);          // out of the game's file, if it's there

private:
    std::string file;             // GameSettings/GAMEID.ini
    void write() const;
};
// (what's read from a file goes to the end of `to`)
void read_ini(const std::string &text, std::vector<Code> &to);
void read_list(const std::string &text, std::vector<Code> &to);        // codes' names, their lines and what's said of them, with a line between each two
void read_gct(const std::vector<u8> &d, const std::string &name, std::vector<Code> &to);
// Its sections of what's on, as `all` is, and the rest as it was
std::string with_choices(const std::string &text, const std::vector<Code> &all);
std::string to_text(const Code &c);                                    // as it is in its section
}  // namespace codes
