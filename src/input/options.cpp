#include "options.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <type_traits>
#include <cstring>

#include "../net/shelf.h"

using namespace controls;
static const struct { const char *key; u32 most; u32 Options::*field; } k_numbers[] = {{"show.fps", 1, &Options::show_fps}, {"show.resolution", 1, &Options::show_size}, {"show.stats", 1, &Options::show_stats},
    {"cheats", 1, &Options::cheats}, {"texture.pack", 1, &Options::pack}, {"texture.dump", 1, &Options::dump}, {"microphone", 4, &Options::microphone}, {"volume", 3, &Options::volume}, {"link", 2, &Options::link}, {"between", 2, &Options::between}, {"50.at.60", 1, &Options::quick}, {"skip", 1, &Options::skip}, {"wait.effects", 1, &Options::patient}, {"exact.colors", 1, &Options::exact}, {"vsync", 1, &Options::vsync}, {"shape", 3, &Options::shape}, {"language", language::COUNT, &Options::language}, {"smaller", 2, &Options::smaller}, {"slanted", 2, &Options::slanted}, {"gba.wireless", 1, &Options::wireless}, {"gba.mirrored", 1, &Options::mirrored}, {"gba.unheard", 1, &Options::unheard}, {"remote.silent", 3, &Options::remotes}, {"motors.off", 1, &Options::still}};
using NumberOption = std::remove_extent_t<decltype(k_numbers)>;
static constexpr NumberOption k_fast[] = {
    {"fast.speed", 7, &Options::ff_speed}, {"fast.toggle", 1, &Options::ff_toggle}, {"fast.key", 65535, &Options::ff_key},
    {"fast.audio", 2, &Options::ff_audio}, {"fast.skip", 1, &Options::ff_skip}
};
static constexpr std::span<NumberOption> k_groups[] = {k_numbers, k_fast};
const char *const k_cafe_layouts[Options::CAFE_LAYOUTS] = {"TV only", "GamePad only", "Side by side", "Large TV", "Stacked", "Overlay", "Overlay, small"};
static const struct { const char *key; Options::Screens Options::*field; } k_screens[] = {{"wiiu.screens", &Options::cafe}, {"wiiu.screens.with-link", &Options::cafe_with}, {"wiiu.screens.on-link", &Options::cafe_there}};
static const struct { const char *key; u32 Options::*field; } k_sizes[] = {{"size.handheld", &Options::handheld}, {"size.docked", &Options::docked}};  // (written as times: 1.5)
static u32 number(const std::string &s) { return strtoul(s.c_str(), nullptr, 10); }
static u32 size_of(const std::string &s) { const double times = atof(s.c_str()); return times > 0 ? std::clamp((u32)(std::min(times, 4.0) * 4 + 0.5), 4u, 16u) : 0; }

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
        for (auto group : k_groups) for (const auto &n : group) if (key == n.key) this->*n.field = std::min(number(value), n.most), known = true;
        for (const auto &n : k_sizes) if (key == n.key) this->*n.field = size_of(value), known = true;
        for (const auto &n : k_screens) if (key == n.key) (this->*n.field) = {std::min(number(value), CAFE_LAYOUTS - 1), value.find("swapped") != value.npos}, known = true;
        if (known) continue;
        if (key == "fast.mute") { ff_audio = number(value) ? 1 : 0; continue; }
        if (key == "filter") filter = value;
        else if (key == "around") around = value;
        else if (const int k = one_of("cartridge"); k >= 0) cartridge[k] = value;
        else if (const int k = one_of("layout"); k >= 0) layout[k] = number(value);
        else if (const int k = one_of("pak"); k >= 0) pak[k] = std::min<u32>(number(value), PAKS - 1);
        else if (const int k = one_of("pak.save"); k >= 0) kept[k] = value;
        // (as the files of before had them: one size for both, and which of these ports others' Advances were on)
        else if (key == "size") handheld = docked = size_of(value);
        else if (key == "gba") { static const u32 ports[8] = {0, 2, 1, 3, 7, 15, 6, 14}; away = ports[number(value) & 7]; }
        else if (!read(controls, key, value)) LOG("[settings] %s: what's \"%s\"?\n", path.c_str(), s.c_str());
    }
    for (u32 k = 0; k < 4; k++) if (away >> k & 1) controls.kind[k] = AWAY;
    // (what another console lent another day went back with it)
    for (u32 k = 0; k < 4; k++) if (shelf::is_lent(cartridge[k]) && !shelf::here(kept[k])) cartridge[k].clear(), kept[k].clear();
    return fclose(f), true;
}
void Options::save(const std::string &path) const {
    FILE *f = fopen(path.c_str(), "w");
    if (!f) return LOG("[settings] %s can't be written\n", path.c_str());
    static const Options usual;
    for (const auto &n : k_sizes) if (this->*n.field) fprintf(f, "%s = %.4g\n", n.key, this->*n.field / 4.0);
    for (auto group : k_groups) for (const auto &n : group) if (this->*n.field != usual.*n.field) fprintf(f, "%s = %u\n", n.key, this->*n.field);
    for (const auto &n : k_screens) if (const Screens &a = this->*n.field, &b = usual.*n.field; a.layout != b.layout || a.swapped != b.swapped) fprintf(f, "%s = %u%s\n", n.key, a.layout, a.swapped ? " swapped" : "");
    if (!filter.empty()) fprintf(f, "filter = %s\n", filter.c_str());
    if (!around.empty()) fprintf(f, "around = %s\n", around.c_str());
    for (u32 k = 0; k < 4; k++) {
        if (!cartridge[k].empty()) fprintf(f, "cartridge%u = %s\n", k + 1, cartridge[k].c_str());
        if (layout[k]) fprintf(f, "layout%u = %u\n", k + 1, layout[k]);
        if (pak[k]) fprintf(f, "pak%u = %u\n", k + 1, pak[k]);
        if (!kept[k].empty()) fprintf(f, "pak.save%u = %s\n", k + 1, kept[k].c_str());
    }
    for (const auto &[k, v] : write(controls)) fprintf(f, "%s = %s\n", k.c_str(), v.c_str());
    fclose(f);
}
