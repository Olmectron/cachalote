#include "moved.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <vector>

#include "../common.h"

namespace moved {
static bool there(const std::string &path, bool *folder = nullptr) {
    struct stat s;
    if (stat(path.c_str(), &s)) return false;
    if (folder) *folder = S_ISDIR(s.st_mode);
    return true;
}
static std::vector<std::string> names(const std::string &folder) {
    std::vector<std::string> v;
    DIR *d = opendir((folder + "/").c_str());
    if (!d) return v;
    while (const dirent *e = readdir(d)) if (std::string(e->d_name) != "." && std::string(e->d_name) != "..") v.push_back(e->d_name);
    closedir(d);  // (before anything in it moves)
    return v;
}
struct Count { u32 came = 0, stayed = 0; };
static void one(const std::string &from, const std::string &to, Count &n) {
    bool a = false, b = false;
    if (!there(from, &a)) return;
    if (!there(to, &b)) {
        if (!rename(from.c_str(), to.c_str())) { n.came++; return; }
        if (!a || mkdir(to.c_str(), 0777)) { n.stayed++; return; }  // (what's in it, one by one)
        b = true;
    }
    if (!a || !b) { n.stayed++; return; }
    const u32 stayed = n.stayed;
    for (const std::string &name : names(from)) one(from + "/" + name, to + "/" + name, n);
    if (n.stayed == stayed) rmdir(from.c_str());  // (nothing's left in it)
}
// The files that say where something is: that to the end of the line, if it's in the new place
static void say(const std::string &file, const std::string &before, const std::string &now) {
    std::string text;
    FILE *f = fopen(file.c_str(), "rb");
    if (!f) return;
    char some[1024];
    for (size_t n; (n = fread(some, 1, sizeof some, f)) > 0;) text.append(some, n);
    fclose(f);
    bool changed = false;
    for (size_t at = 0; (at = text.find(before, at)) != text.npos;) {
        const size_t end = at + before.size(), line = std::min(text.find_first_of("\r\n", end), text.size());
        if ((end < line && text[end] != '/') || !there(now + text.substr(end, line - end))) { at = end; continue; }  // (another folder, whose name begins like it, or not here)
        text.replace(at, before.size(), now), at += now.size(), changed = true;
    }
    if (!changed || !(f = fopen(file.c_str(), "wb"))) return;
    fwrite(text.data(), 1, text.size(), f), fclose(f);
}
std::string bring(const std::string &before, const std::string &now) {
    bool folder = false;
    if (!there(before, &folder) || !folder) return "";
    Count n;
    one(before, now, n);
    for (const char *name : {"/last.txt", "/folders.txt"}) say(now + name, before, now);
    for (const std::string &name : names(now + "/settings")) say(now + "/settings/" + name, before, now);
    if (!n.came && !n.stayed) return "";
    return before + ": " + std::to_string(n.came) + " came to " + now + ", " + std::to_string(n.stayed) + " stayed";
}
}  // namespace moved
