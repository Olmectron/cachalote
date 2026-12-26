#include "options.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace controls;
static const struct { const char *key; u32 most; u32 Options::*field; } k_numbers[] = {{"size.handheld", 4, &Options::handheld}, {"size.docked", 4, &Options::docked}, {"show.fps", 1, &Options::show_fps}, {"show.resolution", 1, &Options::show_size}, {"show.stats", 1, &Options::show_stats},
    {"link", 2, &Options::link}, {"between", 1, &Options::between}, {"skip", 1, &Options::skip}, {"wait.effects", 1, &Options::patient}, {"exact.colors", 1, &Options::exact}, {"shape", 3, &Options::shape}, {"smaller", 2, &Options::smaller}, {"slanted", 2, &Options::slanted}, {"gba.wireless", 1, &Options::wireless}, {"gba.mirrored", 1, &Options::mirrored}, {"gba.unheard", 1, &Options::unheard}, {"remote.silent", 1, &Options::remotes_silent}};
static u32 number(const std::string &s) { return strtoul(s.c_str(), nullptr, 10); }

JoyPlan Options::plan(bool wii) const {
    JoyPlan p;
    p.wireless = wireless;
    if (!wii && k_gba) for (u32 k = 0; k < 4; k++) {
        const Kind is = controls.of(k, false);
        p.port[k] = is == ADVANCE ? JoyPlan::HERE : is == AWAY ? JoyPlan::AWAY : JoyPlan::NOBODY;
        if (is == ADVANCE) p.cartridge[k] = cartridge[k];
    }
    return p;
}
bool Options::load(const std::string &path) {
    FILE *f = fopen(path.c_str(), "r");
    if (!f) return false;
    char line[1024];
    u32 away = 0;
    while (fgets(line, sizeof line, f)) {
        std::string s = line;
        while (!s.empty() && (u8)s.back() <= ' ') s.pop_back();
        const size_t is = s.find(" = ");
        if (is == s.npos) continue;
        const std::string key = s.substr(0, is), value = s.substr(is + 3);
        const auto one_of = [&](const char *name) { const size_t n = strlen(name); return key.size() == n + 1 && !key.compare(0, n, name) && key[n] >= '1' && key[n] <= '4' ? key[n] - '1' : -1; };
        bool known = false;
        for (const auto &n : k_numbers) if (key == n.key) this->*n.field = std::min(number(value), n.most), known = true;
        if (known) continue;
        if (key == "filter") filter = value;
        else if (key == "around") around = value;
        else if (const int k = one_of("cartridge"); k >= 0) cartridge[k] = value;
        else if (const int k = one_of("layout"); k >= 0) layout[k] = number(value);
        // (as the files of before had them: one size for both, and which of these ports others' Advances were on)
        else if (key == "size") handheld = docked = std::min(number(value), 4u);
        else if (key == "gba") { static const u32 ports[8] = {0, 2, 1, 3, 7, 15, 6, 14}; away = ports[number(value) & 7]; }
        else if (!read(controls, key, value)) LOG("[settings] %s: what's \"%s\"?\n", path.c_str(), s.c_str());
    }
    for (u32 k = 0; k < 4; k++) if (away >> k & 1) controls.kind[k] = AWAY;
    return fclose(f), true;
}
void Options::save(const std::string &path) const {
    FILE *f = fopen(path.c_str(), "w");
    if (!f) return LOG("[settings] %s can't be written\n", path.c_str());
    static const Options usual;
    for (const auto &n : k_numbers) if (this->*n.field != usual.*n.field) fprintf(f, "%s = %u\n", n.key, this->*n.field);
    if (!filter.empty()) fprintf(f, "filter = %s\n", filter.c_str());
    if (!around.empty()) fprintf(f, "around = %s\n", around.c_str());
    for (u32 k = 0; k < 4; k++) {
        if (!cartridge[k].empty()) fprintf(f, "cartridge%u = %s\n", k + 1, cartridge[k].c_str());
        if (layout[k]) fprintf(f, "layout%u = %u\n", k + 1, layout[k]);
    }
    for (const auto &[k, v] : write(controls)) fprintf(f, "%s = %s\n", k.c_str(), v.c_str());
    fclose(f);
}
