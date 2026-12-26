// The program's folder when it had another name: what's there comes to the one it has now
#pragma once
#include <string>

namespace moved {
// Nothing is copied, so gigabytes take no time, and nothing's written over: what's in both stays where it was. What it did, for the log, or nothing
std::string bring(const std::string &before, const std::string &now);
}
