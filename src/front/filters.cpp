#include "filters.h"

#include <dirent.h>
#include <strings.h>

#include <algorithm>
#include <cstring>

#include "filter_texts.h"

namespace filters {
static std::vector<Filter> g_list;
const std::vector<Filter> &list() { return g_list; }
const Filter *find(const std::string &file) {
    for (const Filter &f : g_list) if (!strcasecmp(f.file.c_str(), file.c_str())) return &f;
    return nullptr;
}
std::string next(const std::string &file, int by) {
    const Filter *f = find(file);
    const int n = (int)g_list.size() + 1, at = ((f ? (int)(f - g_list.data()) + 1 : 0) + by + n) % n;
    return at ? g_list[at - 1].file : "";
}
static Filter from(const std::string &file, const std::string &text) {
    const auto line = [&](const char *what) {
        const size_t at = text.find(what);
        if (at == text.npos) return std::string();
        const size_t a = text.find_first_not_of(' ', at + strlen(what)), b = std::min(text.find_first_of("\r\n", at), text.size());
        return a == text.npos || a >= b ? std::string() : text.substr(a, b - a);
    };
    Filter f{file, line("// name:"), line("// about:"), text};
    if (f.name.empty()) f.name = file.substr(0, file.rfind('.'));
    // By the instructions each is for that chip and what it reads, for every point of 1280x720 at 307 MHz (tools/filtercost.py); 1920x1080 at 768 is much the same.
    // Those that aren't here take less than 4
    static const struct { const char *file; float ms; } k_heavy[] = {{"smooth-edges.glsl", 20}, {"glow.glsl", 6.7f}, {"sharper.glsl", 5.5f}, {"in-the-sun.glsl", 5.3f}, {"painting.glsl", 4.7f}};
#ifndef __SWITCH2__
    for (const auto &h : k_heavy) if (!strcasecmp(file.c_str(), h.file)) f.heavy = h.ms;
#endif
    return f;
}
std::string warning(const Filter &f) {
    if (f.heavy >= 10) return "Very heavy: it alone takes more than the graphics chip has for each picture. Games are slower with it.";
    return "Heavy: about " + std::to_string((int)(f.heavy + 0.5f)) + " ms of the 17 the graphics chip has for each picture. A game that's at its limit gets slower; Dynamic resolution, or a lower one, makes room for it.";
}
void open(const std::vector<std::string> &folders) {
    g_list.clear();
    for (const FilterText &t : k_filter_texts) g_list.push_back(from(t.file, t.text));
    const size_t ours = g_list.size();
    for (const std::string &folder : folders) {
        DIR *d = opendir((folder + "/").c_str());
        if (!d) continue;
        while (const dirent *e = readdir(d)) {
            const std::string file = e->d_name;
            if (file.size() < 6 || file[0] == '.' || strcasecmp(file.c_str() + file.size() - 5, ".glsl")) continue;
            std::string text(1 << 16, 0);
            FILE *f = fopen((folder + "/" + file).c_str(), "rb");
            if (!f) continue;
            text.resize(fread(text.data(), 1, text.size(), f)), fclose(f);
            if (text.find("filter_at") == text.npos || !text.compare(0, 8, "#version")) continue;
            if (const Filter *had = find(file)) { if (&folder == &folders[0]) g_list[had - g_list.data()] = from(file, text); }
            else g_list.push_back(from(file, text));
        }
        closedir(d);
    }
    std::sort(g_list.begin() + ours, g_list.end(), [](const Filter &a, const Filter &b) { return strcasecmp(a.name.c_str(), b.name.c_str()) < 0; });
}
}  // namespace filters
