// What every menu is drawn with, and the screen of options, as Toronja Loader has them. Everything goes into a picture of 1280x720, R lowest, whose
// colours are already multiplied by their alpha: it's laid over whatever the graphics chip has drawn (Renderer::note).
#pragma once
#include "theme.h"

namespace ui {
inline const u16 *g_font;  // the letters: 16x16, a bit a point, from 0 on
struct Canvas {
    u32 *px;
    static constexpr int W = 1280, H = 720;
    int clip_top = 0, clip_bottom = H;  // the rows drawn
    // a parts of 255 of c over a point
    static u32 over(u32 d, u32 c, u32 a) {
        const u32 k = 255 - a;
        const u32 rb = (c & 0xff00ff) * a + (d & 0xff00ff) * k + 0x800080, ga = ((c >> 8 & 0xff) | 0xff0000) * a + (d >> 8 & 0xff00ff) * k + 0x800080;
        return ((rb + (rb >> 8 & 0xff00ff)) >> 8 & 0xff00ff) | ((ga + (ga >> 8 & 0xff00ff)) & 0xff00ff00);
    }
    void clear(u32 c = 0) { std::fill_n(px, W * H, c); }
    void rect(int x, int y, int w, int h, u32 c) {
        const int x0 = std::max(0, x), x1 = std::min(W, x + w);
        for (int j = std::max(clip_top, y); j < std::min(clip_bottom, y + h) && x0 < x1; j++) std::fill_n(px + j * W + x0, x1 - x0, c);
    }
    static int inset(int j, int h, int r) {  // how much of row j a round corner takes
        const int dy = j < r ? r - j : j >= h - r ? j - (h - r - 1) : 0;
        return dy ? r - (int)std::sqrt((float)std::max(0, r * r - dy * dy)) : 0;
    }
    void round_rect(int x, int y, int w, int h, int r, u32 c) { for (int j = 0; j < h; j++) { const int i = inset(j, h, r); rect(x + i, y + j, w - 2 * i, 1, c); } }
    void glass(int x, int y, int w, int h, int r, u32 c, int a) {
        for (int j = std::max(0, clip_top - y); j < h && y + j < clip_bottom; j++) {
            const int in = inset(j, h, r);
            u32 *row = px + (y + j) * W;
            for (int i = std::max(0, x + in); i < std::min(W, x + w - in); i++) row[i] = over(row[i], c, a);
        }
    }
    // a line with round ends, its edge smoothed
    void stroke(float x0, float y0, float x1, float y1, float width, u32 c) {
        const float half = width / 2, dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
        for (int j = std::max(clip_top, (int)(std::min(y0, y1) - half - 1)); j <= std::min(clip_bottom - 1, (int)(std::max(y0, y1) + half + 1)); j++)
            for (int i = std::max(0, (int)(std::min(x0, x1) - half - 1)); i <= std::min(W - 1, (int)(std::max(x0, x1) + half + 1)); i++) {
                const float qx = i + 0.5f - x0, qy = j + 0.5f - y0, t = len2 > 0 ? std::clamp((qx * dx + qy * dy) / len2, 0.0f, 1.0f) : 0.0f;
                const float ex = qx - t * dx, ey = qy - t * dy, cover = std::clamp(half + 0.5f - std::sqrt(ex * ex + ey * ey), 0.0f, 1.0f);
                if (cover > 0) px[j * W + i] = over(px[j * W + i], c, (u32)(cover * 255));
            }
    }
    // a filled triangle, its edge smoothed (nine samples a point)
    void tri(float ax, float ay, float bx, float by, float cx, float cy, u32 c) {
        const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (area == 0) return;
        const int x0 = std::max(0, (int)std::min({ax, bx, cx})), x1 = std::min(W - 1, (int)std::max({ax, bx, cx}) + 1);
        const int y0 = std::max(clip_top, (int)std::min({ay, by, cy})), y1 = std::min(clip_bottom - 1, (int)std::max({ay, by, cy}) + 1);
        for (int j = y0; j <= y1; j++) for (int i = x0; i <= x1; i++) {
            int in = 0;
            for (int k = 0; k < 9; k++) {
                const float qx = i + (k % 3 + 0.5f) / 3, qy = j + (k / 3 + 0.5f) / 3;
                const float e0 = (bx - ax) * (qy - ay) - (by - ay) * (qx - ax), e1 = (cx - bx) * (qy - by) - (cy - by) * (qx - bx), e2 = (ax - cx) * (qy - cy) - (ay - cy) * (qx - cx);
                in += area > 0 ? (e0 >= 0 && e1 >= 0 && e2 >= 0) : (e0 <= 0 && e1 <= 0 && e2 <= 0);
            }
            if (in) px[j * W + i] = over(px[j * W + i], c, in * 255 / 9);
        }
    }
    int text(int x, int y, const char *s, u32 c, int scale = 1) {
        for (; *s; s++, x += 16 * scale) {
            if (!g_font) continue;
            const u16 *g = g_font + 16 * (u8)*s;
            for (int j = 0; j < 16; j++) for (int i = 0; i < 16; i++) if (g[j] & (0x8000 >> i)) {
                int n = 1;
                while (i + n < 16 && g[j] & (0x8000 >> (i + n))) n++;
                rect(x + i * scale, y + j * scale, n * scale, scale, c), i += n;
            }
        }
        return x;
    }
    // a picture of w by h over this rectangle, the points between its own smoothed. round: its corners'. The colours aren't multiplied by their alpha
    void picture(const u32 *from, int fw, int fh, int x, int y, int w, int h, int round = 0, int fade = 255) {
        for (int j = std::max(0, clip_top - y); j < h && y + j < clip_bottom; j++) {
            const int in = round ? inset(j, h, round) : 0, fy = std::clamp((2 * j + 1) * fh * 128 / h - 128, 0, (fh - 1) * 256), v = fy & 255;
            const u32 *a = from + (fy >> 8) * fw, *b = from + std::min(fh - 1, (fy >> 8) + 1) * fw;
            u32 *row = px + (y + j) * W;
            for (int i = std::max(in, -x); i < w - in && x + i < W; i++) {
                const int fx = std::clamp((2 * i + 1) * fw * 128 / w - 128, 0, (fw - 1) * 256), u = fx & 255, l = fx >> 8, r = std::min(fw - 1, l + 1);
                const auto mix = [](u32 p, u32 q, u32 t) {
                    const u32 rb = (p & 0xff00ff) * (256 - t) + (q & 0xff00ff) * t, ga = (p >> 8 & 0xff00ff) * (256 - t) + (q >> 8 & 0xff00ff) * t;
                    return (rb >> 8 & 0xff00ff) | (ga & 0xff00ff00);
                };
                const u32 p = mix(mix(a[l], a[r], u), mix(b[l], b[r], u), v), alpha = (p >> 24) * fade / 255;
                if (alpha) row[x + i] = alpha == 255 ? p : over(row[x + i], p, alpha);
            }
        }
    }
};
inline int text_w(const std::string &s, int scale = 1) { return (int)s.size() * 16 * scale; }

// A game's name in the letters the screen's font has: an accented Latin letter as its plain one, any other sign left out. Cut with
// three dots when longer than `most` letters.
inline std::string plain_name(const std::string &s, size_t most) {
    static const char k_fold[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";  // U+00C0 to U+00FF
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            out += (char)c;
        } else if (c == 0xC3 && i + 1 < s.size()) {
            const unsigned char d = (unsigned char)s[++i];
            if (d >= 0x80 && d <= 0xBF) out += k_fold[d - 0x80];
        } else if (c >= 0xC0) {  // (some other sign: its following bytes go with it)
            while (i + 1 < s.size() && ((unsigned char)s[i + 1] & 0xC0) == 0x80) i++;
        }
    }
    if (out.size() > most && most > 3) out = out.substr(0, most - 3) + "...";
    return out;
}

// s in lines of at most `width` pixels, broken at spaces (a word longer than a line is cut)
inline std::vector<std::string> wrap(const char *s, int width) {
    const size_t most = std::max(1, width / 16);
    std::vector<std::string> lines;
    std::string line, word;
    auto put = [&](std::string w) {
        while (w.size() > most) lines.push_back(w.substr(0, most)), w.erase(0, most);
        if (line.empty()) line = w;
        else if (line.size() + 1 + w.size() <= most) line += " " + w;
        else lines.push_back(line), line = w;
    };
    for (const char *p = s;; p++) {
        if (*p && *p != ' ') { word += *p; continue; }
        if (!word.empty()) put(word), word.clear();
        if (!*p) break;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

// the cursor's frame around a box: a ring in the highlight colour, the background's (bg) inside it
inline void ring(Canvas &c, int x, int y, int w, int h, u32 bg) {
    c.round_rect(x - 5, y - 5, w + 10, h + 10, 10, S_HI);
    c.round_rect(x - 2, y - 2, w + 4, h + 4, 7, bg);
}

// ---------------------------------------------------------------- a screen of options
// Laid out as a console's settings are: the sections down the left with a button or two under them, the chosen section's rows on the
// right, a few lines about the chosen row under those, and what the buttons do along the bottom. What is in it is the caller's.
struct Row {
    std::string label, value;
    u32 colour = S_VALUE;
    bool dim = false;       // it does nothing now
    bool submenu = false;
    u32 swatch = 0;         // a colour shown before the value
};
struct Line {
    std::string text;
    u32 colour = S_DIM;
};
struct Screen {
    std::string title, corner;            // the corner's, where a long title leaves room
    Line status;                          // a line under the title
    std::vector<std::string> sections;
    int marked = -1;                      // a section with something to say: a ! beside it
    std::vector<std::string> buttons;     // under the sections: the cursor's places after the last of them
    int section = 0, item = 0;            // section: from sections.size() up, a button
    bool in_rows = false;                 // the rows have the cursor (else the sections)
    std::vector<Row> rows;
    std::vector<Line> about;              // each wrapped to the width there is
    int about_at = 0;                     // the first line of them that's seen, if they don't fit (scroll.h)
    std::string help;
    u32 bg = S_BG;
    bool painted = false;                 // the background is there already (theme::paint)
    bool back = true;                     // "Back", in the bottom left corner
};
constexpr int k_side_x = 48, k_side_w = 330, k_top = 124, k_px = 450, k_pw = 774, k_end = 648, k_button_h = 64;
struct Places {  // where the parts of a screen are
    int buttons_y, side_pitch, side_h, pitch, row_h, shown, first;
    int button_y(int i) const { return buttons_y + i * (k_button_h + 12); }
};
inline Places places_of(const Screen &s) {
    Places p;
    const int b = (int)s.buttons.size(), n = (int)s.sections.size(), rows = (int)s.rows.size();
    p.buttons_y = k_end - b * k_button_h - std::max(0, b - 1) * 12;
    p.side_pitch = std::min(68, (p.buttons_y - 8 - k_top) / std::max(1, n));
    p.side_h = p.side_pitch - 12;
    // a long list is closer together, and goes up and down with the cursor: the lines about a row keep their place under it
    p.pitch = rows > 5 ? 56 : 68, p.row_h = p.pitch - 12;
    p.shown = std::min(rows, rows > 5 ? 6 : 5);
    p.first = s.in_rows ? std::clamp(s.item - p.shown / 2, 0, rows - p.shown) : 0;
    return p;
}
struct Words {  // what's said of a row: in lines, where they begin, and how many there's room for
    static constexpr int STEP = 24;
    std::vector<Line> lines;
    int y, room;
};
inline Words words_of(const Screen &s) {
    const Places p = places_of(s);
    Words w;
    w.y = k_top + p.shown * p.pitch + (p.shown ? 20 : 12), w.room = (k_end + 8 - 16 - w.y) / Words::STEP + 1;
    for (const Line &l : s.about) for (const std::string &t : wrap(l.text.c_str(), k_pw - 40)) w.lines.push_back({t, l.colour});
    return w;
}
struct Hit {
    enum Kind { NONE, BACK, SECTION, BUTTON, ROW } kind = NONE;
    int index = 0;
    int step = 0;  // on a row's value: the half touched, -1 or 1
};
inline Hit hit(const Screen &s, int x, int y) {
    const Places p = places_of(s);
    if (y >= 672 && x >= 0 && x < 260) return {Hit::BACK, 0, 0};
    if (x >= k_side_x && x < k_side_x + k_side_w) {
        for (int i = 0; i < (int)s.buttons.size(); i++)
            if (y >= p.button_y(i) && y < p.button_y(i) + k_button_h) return {Hit::BUTTON, i, 0};
        for (int i = 0; i < (int)s.sections.size(); i++)
            if (y >= k_top + i * p.side_pitch - 6 && y < k_top + i * p.side_pitch + p.side_h + 6) return {Hit::SECTION, i, 0};
    } else if (x >= k_px && x < k_px + k_pw) {
        for (int k = 0; k < p.shown; k++) {
            if (y < k_top + k * p.pitch - 6 || y >= k_top + k * p.pitch + p.row_h + 6) continue;
            const int i = p.first + k, vw = text_w(s.rows[(size_t)i].value), vx = k_px + k_pw - 20 - vw;
            if (s.rows[(size_t)i].submenu) return {Hit::ROW, i, 0};
            return {Hit::ROW, i, x < vx - 24 ? 0 : x < vx + vw / 2 ? -1 : 1};
        }
    }
    return {};
}
inline std::string cut(const std::string &s, int most) {
    return (int)s.size() <= most ? s : most > 1 ? s.substr(0, (size_t)most - 1) + "~" : "";
}
inline void draw(Canvas &c, const Screen &s) {
    const Places p = places_of(s);
    if (!s.painted) c.rect(0, 0, 1280, 720, s.bg);
    const std::string title = cut(s.title, 35);
    const int title_y = s.status.text.empty() ? 30 : 22;
    c.text(72, title_y, title.c_str(), S_TEXT, 2);
    if (72 + text_w(title, 2) + 24 < 1280 - 72 - text_w(s.corner)) c.text(1280 - 72 - text_w(s.corner), title_y + 8, s.corner.c_str(), S_DIM);
    if (!s.status.text.empty()) c.text(72, 64, cut(s.status.text, 71).c_str(), s.status.colour);
    c.rect(40, 88, 1200, 1, S_LINE);
    // the sections, and the buttons under them
    const int n = (int)s.sections.size();
    for (int i = 0; i < n; i++) {
        const int y = k_top + i * p.side_pitch;
        const bool here = i == s.section;
        if (here && !s.in_rows) ring(c, k_side_x, y, k_side_w, p.side_h, s.bg);
        if (here) c.rect(k_side_x + 10, y + 12, 4, p.side_h - 24, S_HI);
        c.text(k_side_x + 28, y + (p.side_h - 16) / 2, s.sections[(size_t)i].c_str(), here ? S_PICK : S_TEXT);
        if (i == s.marked) c.text(k_side_x + k_side_w - 32, y + (p.side_h - 16) / 2, "!", S_WARN);
    }
    for (int i = 0; i < (int)s.buttons.size(); i++) {
        const int y = p.button_y(i);
        const bool here = s.section == n + i;
        const std::string &t = s.buttons[(size_t)i];
        c.round_rect(k_side_x, y, k_side_w, k_button_h, k_button_h / 2, here ? S_HI : S_ROW);
        c.text(k_side_x + (k_side_w - text_w(t)) / 2, y + 24, t.c_str(), here ? S_INK : S_ROW_TEXT);
    }
    c.rect(410, 108, 1, k_end - 108, S_LINE);
    // the chosen section's rows
    const int rows = (int)s.rows.size();
    for (int k = 0; k < p.shown; k++) {
        const Row &r = s.rows[(size_t)(p.first + k)];
        const int y = k_top + k * p.pitch, ty = y + (p.row_h - 16) / 2;
        c.rect(k_px, y + p.row_h + 6, k_pw, 1, S_LINE);
        if (s.in_rows && p.first + k == s.item) ring(c, k_px, y, k_pw, p.row_h, s.bg);
        const int most = (k_pw - 40) / 16, v_most = std::min((int)r.value.size(), most - 8);
        const std::string v = cut(r.value, v_most), label = cut(r.label, most - (v.empty() ? 0 : (int)v.size() + 1));
        c.text(k_px + 20, ty, label.c_str(), r.dim ? S_DIM : S_TEXT);
        if (r.submenu) {
            const int x = k_px + k_pw - 22, mid = ty + 8;
            c.stroke(x - 9, mid - 9, x, mid, 4, r.colour);
            c.stroke(x, mid, x - 9, mid + 9, 4, r.colour);
        } else c.text(k_px + k_pw - 20 - text_w(v), ty, v.c_str(), r.dim ? S_DIM : r.colour);
        if (r.swatch) c.round_rect(k_px + k_pw - 20 - text_w(v) - 56, ty - 6, 40, 28, 6, S_DIM), c.round_rect(k_px + k_pw - 20 - text_w(v) - 54, ty - 4, 36, 24, 5, r.swatch);
    }
    if (rows > p.shown && p.shown > 0) {  // where in the list this is
        const int h = p.shown * p.pitch - 12, bar = std::max(24, h * p.shown / rows);
        c.rect(k_px + k_pw + 14, k_top, 4, h, S_ROW);
        c.rect(k_px + k_pw + 14, k_top + (h - bar) * p.first / (rows - p.shown), 4, bar, S_DIM);
    }
    const Words w = words_of(s);
    const int said = (int)w.lines.size(), from = std::clamp(s.about_at, 0, std::max(0, said - w.room));
    for (int k = from; k < std::min(said, from + w.room); k++) c.text(k_px + 20, w.y + (k - from) * Words::STEP, w.lines[(size_t)k].text.c_str(), w.lines[(size_t)k].colour);
    if (said > w.room) {  // where in them this is
        const int h = w.room * Words::STEP - 8, bar = std::max(24, h * w.room / said);
        c.rect(k_px + k_pw + 14, w.y, 4, h, S_ROW);
        c.rect(k_px + k_pw + 14, w.y + (h - bar) * from / (said - w.room), 4, bar, S_HI);
    }
    c.rect(40, 672, 1200, 1, S_LINE);
    if (s.back) c.tri(52, 696, 68, 686, 68, 706, S_TEXT), c.text(80, 720 - 32, "Back", S_TEXT);  // (a touch here does it)
    const std::string help = (said > w.room ? "Right stick  More      " : "") + s.help;
    c.text(1280 - 72 - text_w(help), 720 - 32, help.c_str(), S_TEXT);
}
}  // namespace ui
