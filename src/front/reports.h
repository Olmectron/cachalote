// The logs, in the list's own settings and when the last game stopped by itself (net/report.h)
#pragma once
#include <string>
#include <vector>

#include "../net/report.h"
#include "host.h"

struct Online;
struct Reports {
    const FrontHost &host;
    const std::string folder;
    report::Ways ways;
    std::string failed;                // the last game's log, if it stopped by itself and it hasn't been told yet
    std::vector<std::string> all;      // those that can be given: the last game's first
    explicit Reports(const FrontHost &host);
    ~Reports();
    void look();
    bool joined() const;               // there's an account
    void send();                       // the last one, by itself

private:
    std::unique_ptr<Online> sending;
};
