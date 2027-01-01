// Newer versions of the program, from the page of its releases at GitHub: which ones there are, the file of one of them for this console, brought whole and
// checked, and put where the program's is. All that's sent is the question for those files.
#pragma once
#include <atomic>
#include <string>
#include <vector>

#include "../common.h"

namespace icon { struct Net; }
namespace update {
struct Release {
    std::string version, title, notes, day;  // version: "0.1.4"; notes: as they're written there
    bool early = false;                      // a pre-release, GitHub calls it
    std::string host, path, sum;             // its .zip for this console, and its SHA-256
    u64 size = 0;
};
int compare(const std::string &a, const std::string &b);  // >0: a is the newer one. "0.1.4" goes after "0.1.4-rc2"
bool split(const std::string &url, std::string &host, std::string &path);  // one that begins with https://
// From GitHub's list, the newest first: only those with a file for `console`, which is how its name ends ("switch", "switch2")
std::vector<Release> read(const std::string &json, const std::string &console);

bool look(icon::Net &net, const std::string &console, std::vector<Release> &to, std::string &why);
// Its program, out of its .zip. have: how much of it has come, while it does
bool bring(icon::Net &net, const Release &r, std::atomic<u64> &have, std::vector<u8> &program, std::string &why);
bool program_in(const std::vector<u8> &zip, std::vector<u8> &program, std::string &why);
// In the place of `self`, whose file is kept in `folder` as before.nro, with its version in before.txt
bool put(const std::string &self, const std::string &folder, const std::vector<u8> &program, const std::string &was, std::string &why);
bool put_back(const std::string &self, const std::string &folder, const std::string &is, std::string &why);  // (the one there was takes its place again, and the other way round)
std::string before(const std::string &folder);  // which one is kept, or nothing

// What's remembered of it, in folder/settings.txt
struct Ways {
    bool by_itself = true;  // it looks when the list opens
    bool early = true;      // and those that are called early versions count
    std::string passed;     // don't tell of this one
    s64 looked = 0, later = 0;  // when it last did; don't tell before
    void load(const std::string &folder);
    void save(const std::string &folder) const;
    const Release *news(const std::vector<Release> &all, const std::string &is) const;  // what there is to tell of
};
// Each step, in the log and in folder/log.txt, which isn't begun anew with each start of the program
void tell(const char *f, ...) __attribute__((format(printf, 1, 2)));
extern std::string folder;
}  // namespace update
