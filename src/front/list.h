// How the list of games shows them: five views of the same list, as Toronja Loader's are, for pictures of 16 by 9. Each draws what it shows and
// says where the games are, for the touch screen, and how the cursor moves in it.
#pragma once
#include "canvas.h"

namespace list {
using namespace ui;
enum View { LIST, GRID, SMALL, CAROUSEL, DETAILS, VIEWS };
inline constexpr const char *k_views[VIEWS] = {"List", "Grid", "Small pictures", "Carousel", "Details"};
inline constexpr const char *k_views_about[VIEWS] = {"A line for each game, with what it has.", "Large pictures, fifteen at a time.", "Many small pictures, and the chosen one's name above.",
                                                     "One game in the middle, the others at its sides.", "The names on the left, and all about the chosen game on the right."};
constexpr u32 PIC_W = 240, PIC_H = 135;
struct Entry {
    std::string name, note;                 // the note: what it is, or what keeps it from being played
    bool favorite = false;
    bool warn = false;
    std::vector<u32> picture;               // PIC_W x PIC_H; empty: none
    std::vector<std::pair<std::string, std::string>> facts;  // for the details
};
struct Zone { int x, y, w, h; u32 button; int k; };  // button: what a touch there presses; 0: it is game or row k

class List {
public:
    std::vector<Entry> all;
    bool moving() const { return on_its_way; }  // the carousel, to the cursor
    void renew() { pos = -1; }

    // how far a page goes, for L and R
    static int page(int view, int rows) { return view == GRID ? 15 : view == SMALL ? 28 : view == CAROUSEL ? 5 : view == DETAILS ? 12 : rows; }
    // the cursor moved: dx, dy as pressed (not held) or held. Round again from an end only when pressed
    static int move(int view, int at, int n, int dx, int dy, bool pressed) {
        if (!n) return 0;
        const int across = view == GRID ? 5 : view == SMALL ? 7 : 1;
        int to = at + (view == CAROUSEL ? dx + dy : across > 1 ? dx + dy * across : dy);
        if (dy && across > 1) {  // (up and down keep the column; from the last full row down to the last game)
            if (to >= n) to = at / across < (n - 1) / across ? n - 1 : pressed ? at % across : at;
            if (to < 0) to = pressed ? std::min(n - 1, (n - 1) / across * across + at % across) : at;
            return to;
        }
        return to < 0 ? pressed ? n - 1 : 0 : to >= n ? pressed ? 0 : n - 1 : to;
    }
    // rows: how many the list view has room for; bottom: where the views end
    void draw(Canvas &c, int view, int at, int rows, int bottom, std::vector<Zone> &zones) {
        const int n = (int)all.size();
        on_its_way = false;
        if (!n) return;
        switch (view) {
            case GRID: return grid(c, at, bottom, zones);
            case SMALL: return small(c, at, zones);
            case CAROUSEL: return carousel(c, at, bottom, zones);
            case DETAILS: return details(c, at, bottom, zones);
        }
        const int top = std::clamp(at - rows / 2, 0, std::max(n - rows, 0));
        for (int k = top; k < n && k < top + rows; k++) {
            const Entry &e = all[k];
            const int y = 96 + 69 * (k - top);
            const bool here = k == at;
            if (here) chosen(c, 30, y, 1204, 66);
            picture(c, k, 50, y + 6, 96, 54);
            c.text(164, y + (e.note.empty() ? 25 : 14), plain_name(e.name, 64).c_str(), name_colour(e, here));
            c.text(164, y + 38, plain_name(e.note, 65).c_str(), e.warn ? (here ? S_ROW_WARN : S_WARN) : here ? S_ROW_DIM : S_DIM);
            zones.push_back({30, y, 1204, 66, 0, k});
        }
        bar(c, 1242, 96, rows * 69 - 3, top, rows, n);
    }
    // a row under the cursor, in any list of the menus
    static void chosen(Canvas &c, int x, int y, int w, int h) { c.round_rect(x, y, w, h, 10, S_ROW), c.rect(x + 6, y + 10, 4, h - 20, S_HI); }
    static void bar(Canvas &c, int x, int y, int h, int top, int rows, int n) {
        if (n <= rows) return;
        const int b = std::max(24, h * rows / n);
        c.round_rect(x, y, 6, h, 3, S_ROW), c.round_rect(x, y + (h - b) * top / (n - rows), 6, b, 3, S_DIM);
    }

private:
    float pos = -1;  // the carousel's place, on its way to the cursor
    bool on_its_way = false;

    static u32 name_colour(const Entry &e, bool here) { return e.warn ? (here ? S_ROW_WARN : S_WARN) : here ? S_ROW_TEXT : S_TEXT; }
    // game k's picture, its corners round; one without, its first letter. fade: 0 to 255, how much of it there is
    void picture(Canvas &c, int k, int x, int y, int w, int h, int fade = 255) {
        const Entry &e = all[k];
        if (!e.picture.empty()) c.picture(e.picture.data(), PIC_W, PIC_H, x, y, w, h, h / 8, fade);
        else {
        c.glass(x, y, w, h, h / 8, S_LINE, fade);
        const std::string l = plain_name(e.name, 40).substr(0, 1);
        const int z = std::max(1, h / 32);
        c.text(x + w / 2 - 8 * z, y + h / 2 - 8 * z, l.c_str(), theme::readable(S_TEXT, S_LINE), z);
        }
        if (e.favorite && fade > 120 && w >= 32 && h >= 28) {
            c.round_rect(x+4,y+4,24,24,7,0xff181818);
            for (int j=-9;j<=9;j++) for (int i=-9;i<=9;i++) {
                const double a = std::atan2(double(i),double(-j));
                if (i*i+j*j <= std::pow(6.5+2.7*std::cos(5*a),2))
                    c.rect(x+16+i,y+16+j,1,1,0xff44dfff);
            }
        }
    }
    // a name in lines of `most` letters, two at the most
    static std::vector<std::string> two(const std::string &name, int most) {
        std::vector<std::string> l = wrap(plain_name(name, 200).c_str(), most * 16);
        if (l.size() > 2) l.resize(2), l[1] = plain_name(l[1] + "...", most);
        return l;
    }

    void grid(Canvas &c, int at, int bottom, std::vector<Zone> &zones) {
        constexpr int k_across = 5, k_w = 240, k_ph = 112, k_pw = k_ph * 16 / 9;
        const int k_h = std::min(184, (bottom - 94) / 3);
        const int n = (int)all.size(), lines = (n + k_across - 1) / k_across, top = std::clamp(at / k_across - 1, 0, std::max(lines - 3, 0));
        for (int k = top * k_across; k < n && k < (top + 3) * k_across; k++) {
            const Entry &e = all[k];
            const int x = 34 + k % k_across * k_w, y = 94 + (k / k_across - top) * k_h;
            const bool here = k == at;
            if (here) c.round_rect(x + 2, y, k_w - 8, k_h - 6, 16, S_HI), c.round_rect(x + 6, y + 4, k_w - 16, k_h - 14, 13, S_ROW);
            picture(c, k, x + (k_w - 4 - k_pw) / 2, y + 12, k_pw, k_ph);
            const auto l = two(e.name, 13);
            for (size_t i = 0; i < l.size(); i++) c.text(x + 2 + (k_w - 8 - text_w(l[i])) / 2, y + k_h - 52 + 20 * (int)i, l[i].c_str(), name_colour(e, here));
            zones.push_back({x, y, k_w, k_h, 0, k});
        }
        bar(c, 1246, 98, 3 * k_h - 14, top, 3, lines);
    }
    void small(Canvas &c, int at, std::vector<Zone> &zones) {
        constexpr int k_across = 7, k_w = 168, k_h = 106;
        const int n = (int)all.size(), lines = (n + k_across - 1) / k_across, top = std::clamp(at / k_across - 1, 0, std::max(lines - 4, 0));
        // the chosen one's name in a balloon over its picture
        const int ax = 50 + at % k_across * k_w + k_w / 2, ay = 216 + (at / k_across - top) * k_h;
        const Entry &e = all[at];
        c.round_rect(50, 98, 1172, 92, 18, S_ROW);
        const std::string name = plain_name(e.name, 35), note = plain_name(e.note, 70);
        c.text(640 - text_w(name, 2) / 2, e.note.empty() ? 128 : 114, name.c_str(), name_colour(e, true), 2);
        c.text(640 - text_w(note) / 2, 158, note.c_str(), e.warn ? S_ROW_WARN : S_ROW_DIM);
        if (ay < 230) c.tri(ax - 14, 190, ax + 14, 190, ax, 206, S_ROW);
        for (int k = top * k_across; k < n && k < (top + 4) * k_across; k++) {
            const int x = 50 + k % k_across * k_w, y = 216 + (k / k_across - top) * k_h;
            const bool here = k == at;
            const int h = here ? 90 : 76, w = h * 16 / 9, px = x + (k_w - w) / 2, py = y + (k_h - h) / 2 - 2;
            if (here) c.round_rect(px - 5, py - 5, w + 10, h + 10, h / 8 + 5, S_HI);
            picture(c, k, px, py, w, h);
            if (all[k].warn) c.round_rect(px + w - 20, py + 6, 14, 14, 7, S_WARN);
            zones.push_back({x, y, k_w, k_h, 0, k});
        }
        bar(c, 1246, 216, 4 * k_h - 8, top, 4, lines);
    }
    void carousel(Canvas &c, int at, int bottom, std::vector<Zone> &zones) {
        const int n = (int)all.size();
        if (pos < 0 || std::fabs(pos - (float)at) > 6) pos = (float)at;
        pos += ((float)at - pos) * 0.28f;
        if (std::fabs(pos - (float)at) < 0.01f) pos = (float)at;
        on_its_way = pos != (float)at;
        struct Place { int k, w, h, x; };
        std::vector<Place> v;
        for (int k = std::max(0, (int)pos - 4); k < n && k <= (int)pos + 5; k++) {
            const float d = (float)k - pos, a = std::fabs(d), h = a < 1 ? 252 - 112 * a : std::max(60.0f, 140 - 24 * (a - 1)), x = 640 + (d < 0 ? -1 : 1) * (a < 1 ? 366 * a : 366 + 238 * (a - 1));
            v.push_back({k, (int)std::lround(h * 16 / 9), (int)std::lround(h), (int)std::lround(x)});
        }
        std::sort(v.begin(), v.end(), [](const Place &a, const Place &b) { return a.h < b.h; });  // (the largest over the others)
        for (const Place &p : v) {
            const int y = 288 - p.h / 2, x = p.x - p.w / 2;
            if (x + p.w < 0 || x > 1280) continue;
            if (p.k == at) c.round_rect(x - 12, y - 12, p.w + 24, p.h + 24, p.h / 8 + 12, S_HI), c.round_rect(x - 7, y - 7, p.w + 14, p.h + 14, p.h / 8 + 7, S_BG);
            picture(c, p.k, x, y, p.w, p.h, p.k == at ? 255 : std::clamp(280 - 40 * std::abs(p.k - at), 90, 255));
            zones.insert(zones.begin(), {x, y, p.w, p.h, 0, p.k});  // (and the first to be touched)
        }
        const Entry &e = all[at];
        int y = 462;
        for (const std::string &t : two(e.name, 37)) c.text(640 - text_w(t, 2) / 2, y, t.c_str(), e.warn ? S_WARN : S_TEXT, 2), y += 42;
        const std::string note = plain_name(e.note, 72);
        c.text(640 - text_w(note) / 2, y + 6, note.c_str(), e.warn ? S_WARN : S_DIM);
        // where in the list this is
        const int w = 400, b = std::max(16, w / n);
        if (n > 1) c.round_rect(640 - w / 2, bottom - 20, w, 6, 3, S_ROW), c.round_rect(640 - w / 2 + (int)((float)(w - b) * pos / (float)(n - 1)), bottom - 20, b, 6, 3, S_HI);
    }
    void details(Canvas &c, int at, int bottom, std::vector<Zone> &zones) {
        constexpr int k_h = 42;
        const int k_rows = (bottom - 98) / k_h, n = (int)all.size(), top = std::clamp(at - k_rows / 2, 0, std::max(n - k_rows, 0));
        for (int k = top; k < n && k < top + k_rows; k++) {
            const int y = 98 + k_h * (k - top);
            if (k == at) chosen(c, 30, y, 548, k_h - 2);
            c.text(52, y + 12, plain_name(all[k].name, 32).c_str(), name_colour(all[k], k == at));
            zones.push_back({30, y, 560, k_h, 0, k});
        }
        bar(c, 586, 98, k_rows * k_h - 4, top, k_rows, n);
        c.rect(606, 98, 1, bottom - 98, S_LINE);
        const Entry &e = all[at];
        c.round_rect(636, 106, 336, 192, 24, S_ROW), picture(c, at, 644, 114, 320, 176);
        int y = 112;
        for (const std::string &t : wrap(plain_name(e.name, 200).c_str(), 250)) if (y < 280) c.text(988, y, t.c_str(), S_TEXT), y += 24;
        y = 322;
        for (const auto &[k, v] : e.facts) {
            if (y + 20 > bottom) break;
            c.text(636, y, k.c_str(), S_DIM);
            for (const std::string &t : wrap(plain_name(v, 160).c_str(), 1240 - 820)) if (y + 20 <= bottom) c.text(820, y, t.c_str(), S_VALUE), y += 24;
            y += 10;
        }
        if (e.warn && !e.note.empty()) for (const std::string &t : wrap(plain_name(e.note, 160).c_str(), 600)) if (y + 20 <= bottom) c.text(636, y, t.c_str(), S_WARN), y += 24;
    }
};
}  // namespace list
