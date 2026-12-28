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
    // Measured on a console in its dock, for a picture over the whole screen (2026-12-26; the smooth edges, 12-28). In the hands it's this, a ninth more: the chip goes two and a half times
    // slower and the screen has two and a quarter times fewer points. Those that aren't here take less than 4; tools/filtercost.py says how much a new one could, at most
    static const struct { const char *file; float ms; } k_heavy[] = {{"glow.glsl", 8.4f}, {"in-the-sun.glsl", 7.6f}, {"smooth-edges.glsl", 5.2f}, {"antenna-cable.glsl", 5},
                                                                  {"sharper.glsl", 4.3f}, {"crt.glsl", 4}};
#ifndef __SWITCH2__
    for (const auto &h : k_heavy) if (!strcasecmp(file.c_str(), h.file)) f.heavy = h.ms;
#endif
    return f;
}
// (a menu has seven lines of 45 letters for all it says of one: up to four of its own, two of this and one of what's measured)
std::string warning(const Filter &f) {
    return (f.heavy >= 7 ? "Heavy: about " : "Somewhat heavy: about ") + std::to_string((int)(f.heavy + 0.5f)) + " of the 16.7 ms each picture has. A game at its limit slows down.";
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
