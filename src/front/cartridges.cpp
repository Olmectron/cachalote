#include "cartridges.h"

#include <dirent.h>
#include <strings.h>

#include <algorithm>

namespace cartridges {
static std::vector<std::string> g_list;
static std::string short_of(const std::string &file) { const size_t bar = file.rfind('/'); return file.substr(bar == file.npos ? 0 : bar + 1); }
void open(const std::vector<std::string> &folders) {
    g_list.clear();
    for (const std::string &folder : folders) {
        DIR *d = opendir((folder + "/").c_str());
        if (!d) continue;
        while (const dirent *e = readdir(d)) {
            const std::string file = e->d_name;
            if (file.size() < 5 || file[0] == '.' || strcasecmp(file.c_str() + file.size() - 4, ".gba")) continue;
            if (std::none_of(g_list.begin(), g_list.end(), [&](const std::string &s) { return !strcasecmp(short_of(s).c_str(), file.c_str()); })) g_list.push_back(folder + "/" + file);
        }
        closedir(d);
    }
    std::sort(g_list.begin(), g_list.end(), [](const std::string &a, const std::string &b) { return strcasecmp(short_of(a).c_str(), short_of(b).c_str()) < 0; });
}
std::string next(const std::string &file, int by) {
    const auto it = std::find(g_list.begin(), g_list.end(), file);
    const int n = (int)g_list.size() + 1, at = ((it == g_list.end() ? 0 : (int)(it - g_list.begin()) + 1) + by + n) % n;
    return at ? g_list[at - 1] : "";
}
std::string name(const std::string &file) {
    const std::string s = short_of(file);
    return s.size() > 4 ? s.substr(0, s.size() - 4) : s;
}
}  // namespace cartridges
