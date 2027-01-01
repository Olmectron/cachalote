// A game's icon for the HOME menu, but for the console's part: the files of the title that's installed, what a server answers, which covers are asked for, and
// files with pictures that are broken. For a build with -fsanitize=address,undefined; all that isn't the icons' own can be left out by the linker:
// bash tests/icontest.sh
#include <cstdarg>
#include <cstdlib>
#include <map>
#include <random>

#include "../src/disc/disc.h"
#include "../src/icon/cover.h"
#include "../src/icon/game.h"
#include "../src/icon/package.h"
#include "../src/icon/shot.h"
void log_line(const char *, ...) {}
static int tried, right;
#define IS(x) (tried++, (x) ? void(right++) : void(printf("line %d: not %s\n", __LINE__, #x)))

struct Pretend final : icon::Net {
    std::map<std::string, std::string> files;
    std::string asked;
    int most = 1000;
    int get(const std::string &, const std::string &path, std::string &body, std::string &why) override {
        asked += path.substr(4) + "\n";
        if (!most--) return why = "gone", 0;
        const auto f = files.find(path);
        return f == files.end() ? 404 : (body = f->second, 200);
    }
};
struct Made final : Disc {  // a disc with these files, and their table
    std::vector<u8> all = std::vector<u8>(0x800);
    void put(u32 at, u32 v) { for (int k = 0; k < 4; k++) all[at + k] = (u8)(v >> (24 - 8 * k)); }
    Made(const std::vector<std::pair<std::string, std::vector<u8>>> &files) {
        std::string names;
        const u32 table = 0x800, n = (u32)files.size() + 1;
        all.resize(table + 12 * n + 4096);
        put(0x424, table), put(table, 0x01000000), put(table + 8, n);
        for (u32 k = 1; k < n; k++) {
            const u32 at = (u32)all.size();
            put(table + 12 * k, (u32)names.size()), put(table + 12 * k + 4, at), put(table + 12 * k + 8, (u32)files[k - 1].second.size());
            names += files[k - 1].first + '\0', all.insert(all.end(), files[k - 1].second.begin(), files[k - 1].second.end()), all.resize((all.size() + 31) & ~31);
        }
        memcpy(&all[table + 12 * n], names.data(), names.size()), put(0x428, 12 * n + (u32)names.size()), put(0x42C, 12 * n + (u32)names.size());
        memcpy(id, "TESTED", 6);
    }
    bool read(u64 at, void *to, u32 n) override {
        for (u32 k = 0; k < n; k++) ((u8 *)to)[k] = at + k < all.size() ? all[at + k] : 0;
        return true;
    }
};
static void w16(std::vector<u8> &v, size_t at, u32 x) { v[at] = (u8)(x >> 8), v[at + 1] = (u8)x; }
static void w32(std::vector<u8> &v, size_t at, u32 x) { w16(v, at, x >> 16), w16(v, at + 2, x); }

int main() {
    // The title: the same bytes as Toronja Loader's maker gives with these made-up keys
    const char *const keys = "icontest.keys";
    if (FILE *f = fopen(keys, "wb")) {
        fputs("other = 00\n header_key=000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\r\nkey_area_key_application_00 = f0e1d2c3b4a5968778695a4b3c2d1e0f\n", f), fclose(f);
    }
    icon::Keys k;
    IS(k.load(keys) && !icon::Keys().load("nothing here"));
    remove(keys);
    icon::Icon i{0x01FF3F0B8EDA6000, "Ñandú – ゼルダ", "2003 Someone & Sons", std::vector<u8>(5000, 0x5A), "sdmc:/switch/cachalote/cachalote.nro", "\"sdmc:/switch/cachalote/cachalote.nro\" \"sdmc:/cachalote/games/x y.rvz\""};
    icon::Package p;
    std::string why;
    IS(icon::make(i, k, p, why) && p.contents.size() == 3 && p.contents.back().type == 0);
    u64 sum = 14695981039346656037ull;
    for (const u8 b : p.nsp) sum = (sum ^ b) * 1099511628211ull;
    if (sum != ICON_SUM) printf("the title's sum is %016llx\n", (unsigned long long)sum);
    IS(sum == ICON_SUM);
    i.args = std::string(2000, 'x');
    IS(!icon::make(i, k, p, why) && !why.empty());
    IS(icon::ours(icon::id_of("sdmc:/a.iso")) && icon::id_of("sdmc:/a.iso") != icon::id_of("sdmc:/b.iso") && !icon::ours(0x0100000000001000));

    // A server's answer, in pieces of any size
    const std::string answers[] = {"HTTP/1.1 200 OK\r\nContent-Length: 11\r\nConnection: keep-alive\r\n\r\nhello there", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n6\r\nhello \r\n5;x=1\r\nthere\r\n0\r\n\r\n",
                                   "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nconnection: close\r\n\r\nhello there"};
    std::mt19937 r(1);
    for (const std::string &a : answers) for (int t = 0; t < 40; t++) {
        icon::HttpAnswer h;
        for (size_t at = 0; at < a.size() && !h.done;) { const size_t n = std::min<size_t>(1 + r() % (1 + t), a.size() - at); h.take(a.data() + at, n), at += n; }
        if (!h.done) h.closed();
        IS(h.done && !h.bad && h.status == 200 && h.body == "hello there");
    }
    for (const char *a : {"nonsense\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\n", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffffff\r\n"}) { icon::HttpAnswer h; h.take(a, strlen(a)), h.closed(); IS(h.bad || !h.done); }

    // Covers: a kind that's there keeps the ones like it from being asked for; the same picture isn't given twice
    {
        Pretend net;
        const std::string png = "\x89PNG";
        net.files = {{"/wii/coverfull/EN/ABCP01.png", png + "1"}, {"/wii/cover/FR/ABCP01.png", png + "1"}, {"/wii/cover/DE/ABCP01.png", png + "2"}, {"/wii/disc/EN/ABCP01.png", png + "3"}, {"/wii/cover/ES/ABCP01.png", "<html>"}};
        std::string got;
        IS(icon::find_covers("ABCP01", false, net, [&](icon::Cover &&c) { got += c.what + (c.open ? "*" : "") + "|"; }, why) == 3);
        IS(got == "Its cover (English)*|Its disc (English)|Its cover (German)|");
        IS(net.asked.find("cover/EN/") == std::string::npos && net.asked.find("/US/") == std::string::npos);
        net.most = 2, net.asked.clear();
        IS(!icon::find_covers("ABCE01", false, net, [](icon::Cover &&) {}, why) && why == "gone" && std::count(net.asked.begin(), net.asked.end(), '\n') == 3);
        net.most = 1000, got.clear();  // (a Wii U's are in another place, and none of them is a whole paper)
        net.files = {{"/wiiu/coverHQ/EN/ABCP01.jpg", "\xff\xd8\xff" "1"}, {"/wiiu/cover/FR/ABCP01.jpg", "\xff\xd8\xff" "2"}, {"/wiiu/cover3D/EN/ABCP01.png", png + "3"}, {"/wiiu/disc/EN/ABCP01.png", png + "4"}, {"/wii/cover/DE/ABCP01.png", png}};
        IS(icon::find_covers("ABCP01", true, net, [&](icon::Cover &&c) { got += c.what + (c.open ? "*" : "") + "|"; }, why) == 4);
        IS(got == "Its cover (English)|Its box (English)|Its disc (English)|Its cover (French)|");
        // a cartridge's: by its file's name, one that is another's, and by its four letters
        const std::string there = "/libretro-thumbnails/Nintendo_-_Nintendo_64/master/Named_Boxarts/";
        net.files = {{there + "A%20Game%20(USA).png", png + "1"}, {there + "A%20Game%20(USA)%20(Rev%201).png", "A Game (USA).png"}, {there + "Who_%20(Japan).png", png + "2"},
                     {"/libretro/libretro-database/master/metadat/no-intro/Nintendo%20-%20Nintendo%2064.dat", "game (\n\tname \"B (USA)\"\n\tserial \"NBBE\"\n)\ngame (\n\tname \"Who? (Japan)\"\n\tregion \"Japan\"\n\tserial \"NWHJ\"\n)\n"}};
        const auto given = [&](const char *file, const char *code) { got.clear(); return icon::find_covers_64(file, code, net, [&](icon::Cover &&c) { got += c.file.substr(4) + "|"; }, why); };
        IS(given("A Game (USA).z64", "NAGE") == 1 && got == "1|");
        IS(given("A Game (USA) (Rev 1).z64", "NAGE") == 1 && got == "1|");
        IS(given("mine.z64", "NWHJ") == 1 && got == "2|");
        IS(!given("mine.z64", "NBBE") && !given("mine.z64", "NXXE"));
    }

    // Pictures in a title's files: one of 64x64 in a texture's header, as it is and packed; then the same files with anything in them
    std::vector<u8> tex(0x40 + 64 * 64 * 2);
    memcpy(&tex[0], "TEX1", 4), w16(tex, 8, 1), w32(tex, 0xC, 0x20), tex[0x20] = 4, w16(tex, 0x22, 64), w16(tex, 0x24, 64), w32(tex, 0x3C, 0x20);
    for (size_t at = 0x40; at < tex.size(); at += 2) w16(tex, at, r() & 0xF81F);
    std::vector<u8> packed = {'Y', 'a', 'z', '0', 0, 0, (u8)(tex.size() >> 8), (u8)tex.size(), 0, 0, 0, 0, 0, 0, 0, 0};
    for (size_t at = 0; at < tex.size(); at++) { if (at % 8 == 0) packed.push_back(0xFF); packed.push_back(tex[at]); }
    const std::atomic<bool> stop = false;
    for (const std::vector<u8> &v : {tex, packed}) {
        Made d({{"Title.bmd", v}, {"subtitle.bmd", tex}, {"other.bmd", tex}});
        const auto s = icon::of_disc(d, 3, stop);
        IS(s.size() == 1 && s[0].w == 64 && s[0].h == 64 && s[0].px.size() == 64 * 64);
    }
    static constexpr char k_heads[][5] = {"TEX1", "TEX0", "RARC", "Yaz0", {0, 0x20, (char)0xAF, 0x30}};
    for (int t = 0; t < 3000; t++) {
        std::vector<u8> v(t % 3 ? tex : packed);
        for (int n = 1 + r() % 12; n--;) v[r() % (r() % 4 ? 0x60 : v.size())] = (u8)(r() % 3 ? r() % 4 : r());
        for (int n = r() % 3; n--;) memcpy(&v[4 * (r() % 32)], k_heads[r() % 5], 4);
        if (t % 5 == 0) memcpy(&v[0], k_heads[r() % 5], 4);
        Made d({{"logo.arc", v}});
        icon::of_disc(d, 3, stop), icon::of_archive(v, "", 3);
    }
    // An icon of any picture is 256x256 and solid
    for (int t = 0; t < 60; t++) {
        icon::Shot s{"", 1 + (int)(r() % 700), 1 + (int)(r() % 500), {}, t % 2 == 0, icon::Shot::OWN};
        s.px.resize((size_t)s.w * s.h);
        for (u32 &x : s.px) x = r();
        const std::vector<u32> made = icon::icon_of(s, t % 3 == 0);
        IS(made.size() == 256 * 256 && std::all_of(made.begin(), made.end(), [](u32 x) { return x >> 24 == 255; }));
        icon::small_of(s, 140, 100);
    }
    printf("icons: %d of %d right\n", right, tried);
    return right != tried;
}
