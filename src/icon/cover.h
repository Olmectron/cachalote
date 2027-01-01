// The pictures of a game's box there are on the net, for its icon: GameTDB has those of GameCube, Wii and Wii U games by the six letters of their discs, and
// Libretro's those of the Nintendo 64's, by the names No-Intro gives them.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../common.h"

namespace icon {
inline constexpr const char *k_gametdb = "art.gametdb.com", *k_github_raw = "raw.githubusercontent.com";
struct Cover {
    std::string what, file;  // for the player: "Its box (French)"; a PNG or a JPEG, as it came
    bool open = false;       // all of the box's paper: its front is the right part
};
// Files by https, one after the other
struct Net {
    std::atomic<bool> stopped = false;
    u64 from = 0, up_to = 0;     // which of the file's bytes the next ones are asked for, the last one not among them. 0 and 0: all. (Each says so again)
    std::string moved;           // where the last one is instead, if that's what the server said: "https://..."
    std::string posts, as;       // what's sent with the next one, if anything is, and what of: "application/json"
    std::string pass;            // the next one's "Authorization"
    virtual ~Net() = default;
    // What the server said of it (200: here it is). 0: nothing came, and why. It has its limits of time, and ends soon once it's stopped
    virtual int get(const std::string &host, const std::string &path, std::string &body, std::string &why) = 0;
    virtual void stop() { stopped = true; }  // from another thread
};
std::unique_ptr<Net> new_net();  // the console's (switch/net.cpp); null: it isn't on the internet
// Each picture as it comes, no two the same. How many there were. cafe: a Wii U's
int find_covers(const std::string &code, bool cafe, Net &net, const std::function<void(Cover &&)> &found, std::string &why);
// A Nintendo 64's: by its file's name, if it's one of those, or by the four letters of its cartridge
int find_covers_64(const std::string &file, const std::string &code, Net &net, const std::function<void(Cover &&)> &found, std::string &why);

// What a server answers, as it comes
struct HttpAnswer {
    int status = 0;
    std::string body;           // when it is done
    bool done = false, bad = false;
    bool keep = false;          // the server waits for another request
    std::string moved;          // where it says that it is
    void take(const char *p, size_t n);
    void closed();              // no more will come
private:
    std::string raw;
    size_t at = 0, size = 0;    // what comes next in raw; its body's
    bool head = false, chunks = false, sized = false;
    void finish();
};
}  // namespace icon
