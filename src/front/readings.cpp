#include "readings.h"

#include <cstdarg>
#include <cstdio>

#include "canvas.h"

namespace readings {
static std::string form(const char *f, ...) {
    char t[96];
    va_list a;
    return va_start(a, f), vsnprintf(t, sizeof t, f, a), va_end(a), t;
}
std::vector<Line> lines(const Measured &m, bool fps, bool size, bool stats) {
    std::vector<Line> l;
    if (fps) {
        const u32 own = m.shown + 0.5f, all = m.shown + m.made + 0.5f, speed = m.speed * 100 + 0.5f;
        // (a game may draw thirty a second, or twenty: what tells whether it's all right is its speed)
        l.push_back({form("%u FPS", all) + (all > own + 1 ? form(" (game %u)", own) : "") + (speed < 98 ? form("  %u%%", speed) : ""), speed >= 97 ? GREEN : speed >= 75 ? YELLOW : RED});
    }
    if (size && m.quarters) {
        const u32 w = 160 * m.quarters, h = 120 * m.quarters;
        l.push_back({m.quarters == m.largest ? form("%.4gx %ux%u", m.quarters / 4.0, w, h) : form("%.2fx %ux%u (%.4gx)", m.quarters / 4.0, w, h, m.largest / 4.0)});
    }
    if (stats) {
        const auto busy = [](u32 v) { return v >= 90 ? YELLOW : WHITE; };
        if (m.cpu) l.push_back({form("CPU %u MHz", m.cpu)});
        static const char *const k_who[3] = {"game", "picture", "help"};
        for (u32 k = 0; k < 3; k++) if (m.core[k] <= 100) l.push_back({form(" core %u %u%% (%s)", k, m.core[k], k_who[k]), busy(m.core[k])});
        if (m.gpu || m.chip <= 100) l.push_back({"GPU" + (m.gpu ? form(" %u MHz", m.gpu) : "") + (m.chip <= 100 ? form(" %u%%", m.chip) : ""), m.chip <= 100 ? busy(m.chip) : WHITE});
        if (m.memory || m.all) l.push_back({"RAM" + (m.all ? form(" %u/%u MB", m.used, m.all) : "") + (m.memory ? form(" %u MHz", m.memory) : "")});
    }
    return l;
}
// The font's letters have sixteen points a side: at another size each pixel is covered in part. Kept, for this is done while a game plays
static const std::vector<u8> &letters(u32 side) {
    static std::vector<u8> all;
    static u32 had = 0;
    if (had == side) return all;
    had = side, all.assign(256 * side * side, 0);
    u8 *to = all.data();
    for (u32 c = 0; c < 256; c++) for (u32 y = 0; y < side; y++) for (u32 x = 0; x < side; x++) {
        u32 in = 0;
        for (u32 s = 0; s < 16; s++) in += ui::g_font[16 * c + (8 * y + 2 * (s / 4) + 1) * 2 / side] >> (15 - (8 * x + 2 * (s % 4) + 1) * 2 / side) & 1;
        *to++ = in * 255 / 16;
    }
    return all;
}
Drawn draw(const std::vector<Line> &l, u32 side, u32 ground) {
    const u32 pitch = side * 5 / 4, edge = side / 2;
    Drawn d;
    size_t most = 0;
    for (const Line &x : l) most = std::max(most, x.text.size());
    if (!most || !ui::g_font) return d;
    d.w = most * side + 2 * edge, d.h = l.size() * pitch + 2 * edge - (pitch - side), d.px.assign(d.w * d.h, ground);
    const u8 *const font = letters(side).data();
    for (size_t n = 0; n < l.size(); n++) for (size_t k = 0; k < l[n].text.size(); k++) {
        const u8 *in = font + (u8)l[n].text[k] * side * side;
        for (u32 y = 0; y < side; y++) {
            u32 *to = &d.px[(edge + n * pitch + y) * d.w + edge + k * side];
            for (u32 x = 0; x < side; x++, in++) if (*in) to[x] = ui::Canvas::over(to[x], l[n].colour, *in);
        }
    }
    return d;
}
}  // namespace readings
