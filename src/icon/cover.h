// The pictures of a game's box there are on the net, for its icon: GameTDB has those of GameCube, Wii and Wii U games by the six letters of their discs.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../common.h"

namespace icon {
inline constexpr const char *k_gametdb = "art.gametdb.com";
struct Cover {
    std::string what, file;  // for the player: "Its box (French)"; a PNG or a JPEG, as it came
    bool open = false;       // all of the box's paper: its front is the right part
};
// Files by https, one after the other
struct Net {
    std::atomic<bool> stopped = false;
    virtual ~Net() = default;
    // What the server said of it (200: here it is). 0: nothing came, and why. It has its limits of time, and ends soon once it's stopped
    virtual int get(const std::string &host, const std::string &path, std::string &body, std::string &why) = 0;
    virtual void stop() { stopped = true; }  // from another thread
};
std::unique_ptr<Net> new_net();  // the console's (switch/net.cpp); null: it isn't on the internet
// Each picture as it comes, no two the same. How many there were. cafe: a Wii U's
int find_covers(const std::string &code, bool cafe, Net &net, const std::function<void(Cover &&)> &found, std::string &why);

// What a server answers, as it comes
struct HttpAnswer {
    int status = 0;
    std::string body;           // when it is done
    bool done = false, bad = false;
    bool keep = false;          // the server waits for another request
    void take(const char *p, size_t n);
    void closed();              // no more will come
private:
    std::string raw;
    size_t at = 0, size = 0;    // what comes next in raw; its body's
    bool head = false, chunks = false, sized = false;
    void finish();
};
}  // namespace icon
