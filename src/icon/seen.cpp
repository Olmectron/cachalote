// The last picture a game was left with, for its icon. The program that runs Wii U games has only this of the icons' own
#include "seen.h"

#include "../input/jpeg_enc.h"
#include "shot.h"

namespace icon {
std::string seen_file(const std::string &home, const std::string &game) {
    u64 h = 14695981039346656037ull;
    for (char c : game) h = (h ^ (u8)(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 1099511628211ull;
    char name[40];
    snprintf(name, sizeof name, "/cache/%016llx.jpg", (unsigned long long)h);
    return home + name;
}
void keep_seen(const std::string &file, const u8 *rgba, u32 w, u32 h, bool wide) {
    if (!w || !h) return;
    // (one with nearly nothing in it says nothing of the game: the one before is better)
    u32 seen = 0;
    for (size_t k = 0, n = (size_t)w * h; k < n; k += 61) seen += std::max({rgba[4 * k], rgba[4 * k + 1], rgba[4 * k + 2]}) > 40;
    if (seen < (size_t)w * h / 61 / 10) return;
    Shot s{"", (int)w, (int)h, std::vector<u32>((size_t)w * h)};
    memcpy(s.px.data(), rgba, 4 * s.px.size());
    for (u32 &p : s.px) p |= 0xFF000000;
    // (as it was seen: its points aren't square)
    const int th = 360, tw = wide ? 640 : 480;
    const float kx = (float)w / tw, ky = (float)h / th;
    std::vector<u32> to((size_t)tw * th);
    for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
        const icon_detail::Rgba c = icon_detail::under(s, x * kx, y * ky, (x + 1) * kx, (y + 1) * ky);
        u32 &p = to[(size_t)y * tw + x];
        p = 0xFF000000;
        for (int k = 0; k < 3; k++) p |= (u32)std::clamp(c.c[k] + 0.5f, 0.0f, 255.0f) << 8 * k;
    }
    std::vector<u8> jpeg;
    jpeg_enc::encode((const u8 *)to.data(), tw, th, false, 88, jpeg);
    if (FILE *f = fopen(file.c_str(), "wb")) fwrite(jpeg.data(), 1, jpeg.size(), f), fclose(f);
}
}  // namespace icon
