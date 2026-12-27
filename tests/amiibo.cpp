// What Wii U programs see of an amiibo (wiiu/nfp.cpp): each of its functions, with a figure on a reader that's a file, and with one on Toronja Link's console, which
// tests/amiibo.py is. g++ -std=c++20 -DCAFE tests/amiibo.cpp wiiu/amiibo.cpp src/input/link.cpp -o amiibo; python3 tests/amiibo.py ./amiibo
#include <chrono>
#include <cstdarg>
#include <thread>

#include "../src/input/link.h"
#include "../wiiu/figure_pc.h"
#include "../wiiu/nfp.cpp"

u8 *g_mem;
Library *g_libraries;
Thread *g_now;
Cafe g_cafe;
static Thread g_thread;
static bool g_waits;
static u32 g_events[64];
void log_line(const char *f, ...) { va_list a; va_start(a, f), vfprintf(stderr, f, a), va_end(a); }
void plat_link_starts(bool) {}
void wait(u32, u64) { g_waits = true; }
u32 wake(u32, u32, u32) { return 0; }
u64 now() { return 0; }
void new_event(u32 a) { g_events[a / 4] = 1; }
void signal_event(u32 a) { g_events[a / 4]++; }
u32 user_setting(const std::string &, u32) { return 49; }
bool putting_off(const Cpu &) { return false; }
static u32 g_wrong;
static void is(const char *what, u32 got, u32 expected) { if (got != expected) g_wrong++, printf("%s: %x, not %x\n", what, got, expected); }
template <class F> static u32 done(F f) {  // a call that may wait
    for (u32 k = 0; k < 1000; k++) { g_waits = false; const u32 r = f(); if (!g_waits) return r; std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    return ~0u;
}
static bool until(u32 state, u32 most = 300) { for (u32 k = 0; k < most && g_state != state; k++) std::this_thread::sleep_for(std::chrono::milliseconds(10)), nfp_field(); return g_state == state; }

static void round(const char *who, bool has, u32 whose) {  // the whole of it with one figure; has: a game's data is on it already, that game's
    printf("%s\n", who);
    b32 *at0 = at<b32>(0x1000);
    is("found", until(FOUND), 1), is("its event", g_events[1], 2);
    Tag *t = at<Tag>(0x2000);
    is("tag", GetTagInfo(t), 0), is("uid", t->id.uid[0] | t->id.uid[6] << 8 | t->id.size << 16, 0x070704), is("its type", t->type, 2);
    is("no model yet", GetNfpRomInfo(at<Model>(0x2100)), failed(WRONG_STATE)), is("rom", MountRom(), 0), is("model", GetNfpRomInfo(at<Model>(0x2100)), 0);
    const Model &m = *at<Model>(0x2100);
    is("character", m.character[0] << 16 | m.character[1] << 8 | m.character[2], 0x010203), is("number", m.number, 0x1234), is("series", m.series, 9), is("type", m.type, 1);
    is("nothing of a game's from there", OpenApplicationArea(whose), failed(WRONG_STATE)), is("unmount", Unmount(), 0), is("mount", Mount(), 0);
    is("owner", GetNfpRegisterInfo(at<Owner>(0x2200)), 0);
    const Owner &o = *at<Owner>(0x2200);
    is("name", o.name[0] << 16 | o.name[1], u'A' << 16 | u'b'), is("since", o.since.year << 16 | o.since.month << 8 | o.since.day, 2024 << 16 | 5 << 8 | 17), is("mii", o.mii[0x5F], 0x5F);
    is("common", GetNfpCommonInfo(at<Common>(0x2300)), 0), is("writes", at<Common>(0x2300)->writes, 300), is("area's size", at<Common>(0x2300)->area, 0xD8);
    is("there is", IsExistApplicationArea(), has);
    u8 *mine = at<u8>(0x3000), *back = at<u8>(0x3200);
    for (u32 k = 0; k < 0xD8; k++) mine[k] = k * 7 + 1;
    Create *c = at<Create>(0x2400);
    is("create info", InitializeCreateInfo(c), 0), c->whose = whose, c->data = 0x3000, c->size = 0xD8;
    if (!has) is("none to open", done([&] { return OpenApplicationArea(whose); }), failed(NO_AREA)), is("made", done([&] { return CreateApplicationArea(c); }), 0);
    is("there's one", done([&] { return CreateApplicationArea(c); }), failed(THERE_IS_ONE));
    is("not to read yet", ReadApplicationArea(back, 0xD8), failed(WRONG_STATE)), is("another's", done([&] { return OpenApplicationArea(whose + 1); }), failed(ANOTHERS)), is("open", done([&] { return OpenApplicationArea(whose); }), 0);
    is("read", ReadApplicationArea(back, 0xD8), 0);
    if (!has) is("as it was made", memcmp(mine, back, 0xD8), 0); else is("as it was", back[5], 0xA5);
    for (u32 k = 0; k < 0xD8; k++) mine[k] = k ^ 0x5A;
    Id other = t->id;
    other.uid[0]++;
    is("another figure's", WriteApplicationArea(mine, 0xD8, &other), failed(ANOTHER_FIGURE)), is("too long", WriteApplicationArea(mine, 0xD9, &t->id), mistaken(TOO_LONG));
    is("written", WriteApplicationArea(mine, 0xD8, &t->id), 0), is("read again", ReadApplicationArea(back, 0x100), 0), is("the same", memcmp(mine, back, 0xD8) || back[0xD8], 0);
    is("to the figure", done(Flush), 0), is("nothing to write", done(Flush), 0), is("more writes", (GetNfpCommonInfo(at<Common>(0x2300)), at<Common>(0x2300)->writes), has ? 301 : 302);
    at0[0] = g_events[2], is("stop", StopDetection(), 0), is("it's gone", g_events[2], at0[0] + 1), is("ready", g_state, READY), is("start", StartDetection(), 0);
    // off and on at once: the figure is still there, and what was written is on it
    g_events[1] = 1, is("found again", until(FOUND), 1), is("mount", Mount(), 0), is("open", done([&] { return OpenApplicationArea(whose); }), 0), is("read", ReadApplicationArea(back, 0xD8), 0), is("as it was written", memcmp(mine, back, 0xD8), 0);
    is("stop", StopDetection(), 0), is("start for the next", StartDetection(), 0);
}
int main(int, char **v) {  // FIGURE [link]
    g_mem = (u8 *)calloc(1, 1 << 20), g_now = &g_thread, g_cafe.title_id = "0005000010112233";
    auto own = std::make_unique<FileFigure>();
    FileFigure &file = *own;
    amiibo::Reader reader(std::move(own));
    g_amiibos = &reader;
    std::unique_ptr<Link> link;
    is("not yet", StartDetection(), failed(WRONG_STATE)), is("begin", Initialize(), 0), is("twice", Initialize(), failed(WRONG_STATE));
    is("event", SetActivateEvent(4), 0), is("event", SetDeactivateEvent(8), 0), is("look", StartDetection(), 0), is("nobody", until(FOUND, 20), 0), is("looking", nfp_looking(), 1);
    file.put(v[1]), round("a figure here, new", false, 0x11223344), is("written to it", file.writes, 2);
    is("found", until(FOUND), 1), is("mount", Mount(), 0), g_events[2] = 1, file.put(""), is("taken away", until(TAKEN), 1), is("its event", g_events[2], 2), is("no more", GetNfpCommonInfo(at<Common>(0x2300)), failed(WRONG_STATE));
    is("stop", StopDetection(), 0);
    if (v[2]) {
        link.reset(new_link(false)), reader.link(link.get()), std::this_thread::sleep_for(std::chrono::milliseconds(1500)), g_events[1] = 1;
        is("look", StartDetection(), 0), round("a figure on the other console, with that game's data", true, 0xCAFE0001);
        is("stop", StopDetection(), 0), reader.link(nullptr);
    }
    bs32 r; r = failed(WRONG_STATE);
    is("its number", GetErrorCode(&r), 1680200), is("end", Finalize(), 0), is("over", GetNfpState(), 0);
    printf(g_wrong ? "%u wrong\n" : "all as it should be\n", g_wrong);
    g_amiibos = nullptr;
    return g_wrong != 0;
}
