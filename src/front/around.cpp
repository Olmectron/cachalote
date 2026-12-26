// The holes are found as Toronja Loader finds those of its two screens, here for one: a picture made for one program serves the other.
#include "around.h"

#include <dirent.h>
#include <strings.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../third_party/stb/stb_image.h"
#pragma GCC diagnostic pop

namespace around {
namespace {
constexpr int W = Around::W, H = Around::H;
std::string g_folder;
std::vector<std::string> g_list;
struct Area { int x0 = W, y0 = H, x1 = 0, y1 = 0; long n = 0; long size() const { return (long)(x1 - x0) * (y1 - y0); } };

// To 16:9 about its middle, each pixel the mean of those under it, multiplied by its alpha
std::vector<u32> fit(const u8 *src, int w, int h) {
    std::vector<u32> px((size_t)W * H);
    const double k = std::min((double)w / W, (double)h / H), x0 = (w - W * k) / 2, y0 = (h - H * k) / 2;
    const auto first = [k](double from, int at, int most) { return std::clamp((int)(from + at * k), 0, most - 1); };
    const auto last = [k](double from, int at, int least, int most) { return std::clamp((int)std::ceil(from + (at + 1) * k - 1e-6), least + 1, most); };
    for (int y = 0; y < H; y++) {
        const int a = first(y0, y, h), b = last(y0, y, a, h);
        for (int x = 0; x < W; x++) {
            const int l = first(x0, x, w), r = last(x0, x, l, w);
            u64 sum[4]{}, n = (u64)(b - a) * (r - l);
            for (int j = a; j < b; j++) for (int i = l; i < r; i++) {
                const u8 *s = src + ((size_t)j * w + i) * 4;
                for (int c = 0; c < 3; c++) sum[c] += (u32)s[c] * s[3];
                sum[3] += s[3];
            }
            px[(size_t)y * W + x] = (u32)(sum[0] / (255 * n)) | (u32)(sum[1] / (255 * n)) << 8 | (u32)(sum[2] / (255 * n)) << 16 | (u32)(sum[3] / n) << 24;
        }
    }
    return px;
}
// The largest part that's seen through
Area clear_hole(const std::vector<u32> &px) {
    const auto open = [&](int i) { return px[i] >> 24 < 128; };
    std::vector<bool> seen((size_t)W * H);
    std::vector<int> todo;
    Area best;
    for (int i = 0; i < W * H; i++) {
        if (seen[i] || !open(i)) continue;
        Area a;
        todo.assign(1, i), seen[i] = true;
        while (!todo.empty()) {
            const int at = todo.back(), x = at % W, y = at / W;
            todo.pop_back();
            a.x0 = std::min(a.x0, x), a.y0 = std::min(a.y0, y), a.x1 = std::max(a.x1, x + 1), a.y1 = std::max(a.y1, y + 1), a.n++;
            for (const int j : {x ? at - 1 : -1, x < W - 1 ? at + 1 : -1, y ? at - W : -1, y < H - 1 ? at + W : -1}) if (j >= 0 && !seen[j] && open(j)) seen[j] = true, todo.push_back(j);
        }
        if (a.n > best.n) best = a;
    }
    return best.n * 10 >= W * H && best.n * 10 >= best.size() * 6 ? best : Area();
}
// The largest rectangle of one color with the shape of a screen, a quarter of the picture at least: one of these points is well inside of it
Area flat_hole(const std::vector<u32> &px) {
    const auto near = [&](u32 c, int j) {
        const auto part = [&](int s) { return std::abs((int)(c >> s & 255) - (int)(px[j] >> s & 255)) <= 8; };
        return part(0) && part(8) && part(16);
    };
    Area best;
    for (int y = 60; y < H - 31; y += 60) for (int x = 80; x < W - 31; x += 80) {
        const int i = y * W + x;
        const u32 c = px[i];
        if ((x >= best.x0 && x < best.x1 && y >= best.y0 && y < best.y1) || !near(c, i - 31) || !near(c, i + 31) || !near(c, i - 31 * W) || !near(c, i + 31 * W)) continue;
        // its color's stretch in each row above and below; it's as wide as most of them (its corners may be round, or something stand out of an edge)
        int top = y, end = y + 1;
        while (top > 0 && near(c, i - (y - top + 1) * W)) top--;
        while (end < H && near(c, i + (end - y) * W)) end++;
        std::vector<int> l, r;
        for (int j = top; j < end; j++) {
            int u = x, v = x + 1;
            while (u > 0 && near(c, j * W + u - 1)) u--;
            while (v < W && near(c, j * W + v)) v++;
            l.push_back(u), r.push_back(v);
        }
        std::vector<int> sl = l, sr = r;
        std::nth_element(sl.begin(), sl.begin() + sl.size() / 2, sl.end()), std::nth_element(sr.begin(), sr.begin() + sr.size() / 2, sr.end());
        Area a;
        a.x0 = sl[sl.size() / 2], a.x1 = sr[sr.size() / 2], a.y0 = a.y1 = y;
        const int spare = (a.x1 - a.x0) / 10;
        const auto in = [&](int j) { return l[j - top] <= a.x0 + spare && r[j - top] >= a.x1 - spare; };
        while (a.y0 > top && in(a.y0 - 1)) a.y0--;
        while (a.y1 < end && in(a.y1)) a.y1++;
        for (int j = a.y0; j < a.y1; j++) a.n += std::min(r[j - top], a.x1) - std::max(l[j - top], a.x0);
        const int w = a.x1 - a.x0, h = a.y1 - a.y0;
        if (w * 100 >= h * 120 && w * 100 <= h * 200 && (w < W - 8 || h < H - 8) && a.size() * 4 >= W * H && a.n * 10 >= a.size() * 9 && a.n > best.n) best = a;
    }
    return best;
}
}  // namespace

void open(const std::string &folder) {
    g_folder = folder, g_list.clear();
    if (DIR *d = opendir((folder + "/").c_str())) {
        while (const dirent *e = readdir(d)) {
            const char *dot = strrchr(e->d_name, '.');
            if (e->d_name[0] != '.' && dot) for (const char *k : {".png", ".jpg", ".jpeg", ".bmp"}) if (!strcasecmp(dot, k)) g_list.push_back(e->d_name);
        }
        closedir(d);
    }
    std::sort(g_list.begin(), g_list.end(), [](const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
}
static int place_of(const std::string &file) { return (int)(std::find(g_list.begin(), g_list.end(), file) - g_list.begin()); }
std::string next(const std::string &file, int by) {
    const int n = (int)g_list.size() + 1, has = place_of(file), at = ((has < n - 1 ? has + 1 : 0) + by + n) % n;
    return at ? g_list[at - 1] : "";
}
std::string name(const std::string &file) { return place_of(file) < (int)g_list.size() ? file.substr(0, file.rfind('.')) : ""; }

bool read(const std::string &file, Around &to, bool wide) {
    const auto no = [&](const char *why) { return LOG("[around] %s: %s\n", file.c_str(), why), false; };
    FILE *f = fopen((g_folder + "/" + file).c_str(), "rb");
    if (!f) return no("it isn't there");
    int w = 0, h = 0, n = 0;
    if (!stbi_info_from_file(f, &w, &h, &n) || w < 64 || h < 64 || (s64)w * h > 20000000) return fclose(f), no(w ? "it's too large, or too small" : "it isn't a picture that can be read");
    u8 *const src = stbi_load_from_file(f, &w, &h, &n, 4);
    fclose(f);
    if (!src) return no("it can't be read");
    to.px = fit(src, w, h), stbi_image_free(src);
    to.solid = std::all_of(to.px.begin(), to.px.end(), [](u32 p) { return p >> 24 == 255; });
    Area a = to.solid ? Area() : clear_hole(to.px);
    const bool clear = a.n;
    if (!clear) a = flat_hole(to.px);
    if (!a.n) a.x0 = 0, a.x1 = W, a.y0 = 0, a.y1 = H;
    // As large as goes in the hole; or as covers it, when the picture goes over the game's and little of it is hidden
    const float fw = wide ? 16 : 4, fh = wide ? 9 : 3, across = (a.x1 - a.x0) / fw, down = (a.y1 - a.y0) / fh, in = std::min(across, down), over = std::max(across, down);
    const float k = clear && over <= in * 1.12f && fw * over <= W && fh * over <= H ? over : in;
    // (in twos of these pixels, which are threes of a television's: nothing falls between two)
    const auto two = [](float v) { return (int)std::lround(v / 2) * 2; };
    to.w = two(fw * k), to.h = two(fh * k), to.x = std::clamp(two((a.x0 + a.x1 - to.w) / 2.0f), 0, W - to.w), to.y = std::clamp(two((a.y0 + a.y1 - to.h) / 2.0f), 0, H - to.h);
    // Where nothing of it is seen it needn't be drawn: inside of the hole's edges, however round they are, or all of the game's picture
    int *const c = to.inside;
    c[0] = to.x, c[1] = to.y, c[2] = to.x + to.w, c[3] = to.y + to.h;
    if (clear) {
        const auto bare = [&] {
            for (int y = c[1]; y < c[3]; y++) for (int x = c[0]; x < c[2]; x++) if (to.px[(size_t)y * W + x] >> 24) return false;
            return true;
        };
        int by = 0;
        for (; by <= 120 && !bare(); by += 6) c[0] = std::max(to.x, a.x0) + by, c[1] = std::max(to.y, a.y0) + by, c[2] = std::min(to.x + to.w, a.x1) - by, c[3] = std::min(to.y + to.h, a.y1) - by;
        if (by > 120) c[0] = c[1] = c[2] = c[3] = 0;
    }
    LOG("[around] %s: %dx%d, %s; the game at %d, %d, %dx%d\n", file.c_str(), w, h, clear ? "a hole" : a.n ? "a rectangle" : "no hole", to.x, to.y, to.w, to.h);
    return true;
}
}  // namespace around
