#include "screens.h"

#include "nx.h"

namespace screens {
struct Box { float x, y, w, h; };
static const Box k_all[Options::CAFE_LAYOUTS][2] = {  // the television's, the GamePad's; no width: it isn't there. In the order of k_cafe_layouts
    {{0, 0, 1280, 720}, {}},
    {{}, {0, 0, 1280, 720}},
    {{0, 180, 640, 360}, {640, 180, 640, 360}},
    {{0, 90, 960, 540}, {960, 270, 320, 180}},
    {{320, 0, 640, 360}, {320, 360, 640, 360}},
    {{0, 0, 1280, 720}, {908, 506, 360, 202}},
    {{0, 0, 1280, 720}, {1012, 565, 256, 144}},
};
static const Box &box(const Choice &c, u32 which) { return k_all[c.layout][which ^ c.swapped]; }
std::string name(const Choice &c) {
    std::string s = k_cafe_layouts[c.layout];
    if (c.swapped) s = c.layout < 2 ? k_cafe_layouts[!c.layout] : s + ", changed over";
    return s;
}
ScreenLayout place(const Choice &c, u32 w, u32 h, const float *finger) {
    ScreenLayout l;
    l.w = w, l.h = h;
    const float k = w / 1280.f;
    for (u32 n = 0; n < 2; n++) { const Box &b = box(c, n); l.on[n] = b.w > 0, l.box[n] = {b.x * k, b.y * k, b.w * k, b.h * k}; }
    if ((l.pointing = finger && l.on[1])) l.finger[0] = l.box[1].x + finger[0] * l.box[1].w, l.finger[1] = l.box[1].y + finger[1] * l.box[1].h;
    l.top = l.on[0] && l.on[1] && l.box[0].w < l.box[1].w ? 0 : 1;
    return l;
}
int touched(const Choice &c, float x, float y, float &to_x, float &to_y) {
    const bool small = box(c, 1).w > box(c, 0).w && box(c, 0).w > 0;  // (the smaller one is over the other)
    for (const int which : {small ? 0 : 1, small ? 1 : 0}) {
        const Box &b = box(c, which);
        if (b.w > 0 && x >= b.x && x <= b.x + b.w && y >= b.y && y <= b.y + b.h) return to_x = (x - b.x) / b.w, to_y = (y - b.y) / b.h, which;
    }
    return -1;
}
std::vector<u32> label(const std::string &text, u32 &w, u32 &h) {
    w = h = 0;
    const ConsoleFont &f = consoleGetDefault()->font;
    if (text.empty() || f.tileWidth != 16 || f.tileHeight != 16) return {};
    w = 16 * text.size() + 24, h = 32;
    std::vector<u32> p(w * h, 0xB0000000);
    for (u32 k = 0; k < text.size(); k++) {
        const u32 c = (u8)text[k] - f.asciiOffset;
        if (c >= f.numChars) continue;
        const u16 *const g = (const u16 *)f.gfx + 16 * c;
        for (u32 y = 0; y < 16; y++) for (u32 x = 0; x < 16; x++) if (g[y] >> (15 - x) & 1) p[(y + 8) * w + 12 + 16 * k + x] = 0xFFFFFFFF;
    }
    return p;
}
}  // namespace screens
