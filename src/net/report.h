// The log of a game that went wrong, to be given to who can mend it: what was the last one's end, its text without what's of the player's own, a question for
// GitHub with the most important of it in the address itself, and, for who wants it, sent by itself with their own account there.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "../common.h"

namespace icon { struct Net; }
namespace report {
// How a log ended
struct End {
    bool failed = false;
    std::string game, what, where;  // what was played; what happened, in a few words; and where in the program, so that the same isn't told twice
};
End end_of(const std::string &log);
std::string clean(const std::string &log);                     // without addresses of networks, names of folders, and the like
std::string shorter(const std::string &log, size_t most);      // its first lines, those that say what failed, and as many of the last ones as fit
std::string title(const End &e);
std::string address(const std::string &log, size_t most);      // https://github.com/..., a question with that title and what fits of it: whoever opens it sees it before it's sent
std::string page(const std::string &log);                      // for a browser: to keep it, to copy it, and to GitHub

// What's remembered, in folder/settings.txt
struct Ways {
    enum Keep { NEVER, FAILED, ALWAYS } keep = ALWAYS;         // when a log is written
    enum Tell { NO, ASK, SEND } tell = ASK;                    // when a game stops by itself
    void load(const std::string &folder);
    void save(const std::string &folder) const;
};
// As the program starts: the logs of the last time, ours and the Wii U's part's. One that failed is kept in the folder, where the last five are, and is to be told of
void after(const std::string &home);
std::string keep_failed(const std::string &home, const std::string &text);  // where
std::string untold(const std::string &home);                   // the one nobody has been told of yet, or none
void told(const std::string &home);
std::vector<std::string> kept(const std::string &home);        // the last one first
std::string keep_this(const std::string &home, const std::string &text);  // one more among them: where

// By itself: what GitHub calls an app, which can only write questions in this program's page, and only for who let it. None yet: k_app is empty, and nothing of it is offered
extern const char k_app[];
struct Login { std::string code, address, device; u32 every = 5, seconds = 900; };
bool begin(icon::Net &net, Login &l, std::string &why);        // what's to be written in github.com/login/device, by who has the account
enum Answer { YES, NOT_YET, GONE };
Answer ask(icon::Net &net, Login &l, std::string &pass, std::string &why);
bool send(icon::Net &net, const std::string &pass, const std::string &log, std::string &where, std::string &why);
bool twice(const std::string &folder, const End &e, s64 now, bool sent);  // it was already told of, or too many were today. sent: now it is
}  // namespace report
