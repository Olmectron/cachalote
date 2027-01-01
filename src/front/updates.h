// What looks for newer versions of the program while the list is seen (net/update.h)
#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../icon/cover.h"
#include "../net/update.h"
#include "host.h"

// What takes long and is done with the network, by a thread of its own, until it's told to stop
struct Online {
    std::atomic<bool> done = false;
    std::string why;  // once it's done: why it couldn't be
    bool good = false;
    Online(const FrontHost &host, u32 wait_ms, std::function<bool(icon::Net &, std::string &)> f);
    ~Online();
    void stop();

private:
    std::mutex mutex;
    std::unique_ptr<icon::Net> net;
    bool stopped = false;
    std::thread thread;
};

struct Updates {
    const FrontHost &host;
    const std::string folder;
    update::Ways ways;
    std::vector<update::Release> all;  // those there are, once it has looked
    std::string said;                  // what came of it, for who asked
    explicit Updates(const FrontHost &host);
    static bool can(const FrontHost &host) { return host.net && !host.console.empty() && !host.self.empty(); }
    void begin();                      // if it's to be done by itself, and it's time
    void leave() { looking.reset(); }
    const update::Release *news();     // once: something newer has been found
    bool look(icon::Net &net, std::string &why);
    void found(bool good, const std::string &why);

private:
    std::vector<update::Release> coming;  // (the other thread's, until it's done)
    std::unique_ptr<Online> looking;
};
