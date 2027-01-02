// Wii video preferences, read by the game from SYSCONF on boot.
#pragma once
#include <cstring>

namespace wii_video {
// Keep the region test used by the original NAND code, including for an absent ID.
inline bool european(char region) { return !std::strchr("EJKQTWN", region); }
struct Preferences {
    bool pal60 = true;
    bool progressive = true;
    unsigned init = 0; // 0 auto, 1 on, 2 off
    bool preset(const char *id) const {
        if (init) return init == 1;
        if (!std::memcmp(id, "RSPP01", 6)) return true;
        if (!std::memcmp(id, "R4QP01", 6)) return pal60;
        if (!id[3] || std::memcmp(id + 4, "01", 2)) return false;
        if (!std::memcmp(id, "RZT", 3)) return std::strchr("PEJKW", id[3]) != nullptr;
        return std::strchr("PEJK", id[3]) && (!std::memcmp(id, "SUP", 3) || !std::memcmp(id, "R64", 3));
    }
    bool e60(char region) const { return european(region) && pal60; }
};
}  // namespace wii_video
