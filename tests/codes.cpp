// Codes read and done: the files Dolphin and the Wii's lists have, each kind of line against what its documents say, and the search for a number.
// g++ -std=gnu++20 -O1 tests/codes.cpp src/mods/codes.cpp src/mods/run.cpp src/mods/search.cpp -o codes && ./codes
#include "../src/mods/run.h"

#include <sys/stat.h>

#include <cstring>

#include "../src/mods/search.h"

void log_line(const char *, ...) {}
static int bad, done;
template <class A, class B> static void is(const char *what, A got, B want) { done++; if (!(got == (A)want)) bad++, printf("%s: %llx, not %llx\n", what, (unsigned long long)got, (unsigned long long)want); }
static void same(const char *what, const std::string &got, const std::string &want) { done++; if (got != want) bad++, printf("%s:\n%s\n-- not --\n%s\n", what, got.c_str(), want.c_str()); }

struct Ram : codes::Memory {
    std::vector<u8> m = std::vector<u8>(0x01800000), m2 = std::vector<u8>(0x1000);
    std::vector<u32> changes, calls;
    u8 *at(u32 a, u32 n) override { return a >= 0x80000000 && a + n <= 0x81800000 ? &m[a - 0x80000000] : a >= 0x90000000 && a + n <= 0x90001000 ? &m2[a - 0x90000000] : nullptr; }
    void changed(u32 a, u32) override { changes.push_back(a); }
    bool is_code(u32 a) override { return a >= 0x80004000 && a < 0x80008000; }
    void call(u32 a) override { calls.push_back(a); }
    u32 w(u32 a) { return be32(at(a, 4)); }
    void w(u32 a, u32 v) { u8 *p = at(a, 4); p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v; }
};
static codes::Book book_of(const char *section, const char *text) {
    codes::Book b;
    codes::read_ini(std::string(section) + "\n$It\n" + text, b.all);
    for (auto &c : b.all) { c.on = true; if (!c.wrong.empty()) bad++, printf("wrong: %s\n", c.wrong.c_str()); }
    return b;
}
static void run(Ram &r, const char *section, const char *text, int times = 1) {
    codes::Runner n;
    n.take(book_of(section, text), true);
    while (times--) n.field(r);
}
#define G(text) run(r, "[Gecko]", text)
#define AR(text) run(r, "[ActionReplay]", text)

int main() {
    Ram r;
    const u32 D = 0x80100000;
    // ---- files
    {
        const std::string ini = "\xEF\xBB\xBF[Core]\r\nCPUThread = False\r\n[OnFrame]\r\n$A patch\r\n0x80004000:dword:0x60000000\r\n0x80004004:byte:0x12:0x34\r\n[OnFrame_Enabled]\r\n$A patch\r\n"
            "[Gecko]\n$First [Someone]\n04100000 00000001\n*It does this.\n*And that.\n$Second\n04100004 0000XXXX\n[ActionReplay]\n$Third\n04100008 00000003\n$Fourth\nABCD-1234-EFGHJ\n[Gecko_Enabled]\n$First\n$Not here\n[Video]\nX = 1\n";
        std::vector<codes::Code> v;
        codes::read_ini(ini, v);
        is("codes", v.size(), 5u), is("patch words", v[0].words.size(), 8u), is("a patch that looks", v[0].words[5], 9u), is("patch on", v[0].on, true), is("on", v[1].on, true), is("off", v[2].on, false);
        same("by", v[1].by, "Someone"), same("name", v[1].name, "First"), same("notes", v[1].notes, "It does this. And that."), is("to fill in", v[2].wrong.empty(), false), is("scrambled", v[4].wrong.empty(), false), is("fine", v[3].wrong.empty(), true);
        v[1].on = false, v[3].on = true;
        same("choices", codes::with_choices("[Core]\nA = 1\n[Gecko_Enabled]\n$First\n$Not here\n[Gecko]\n$First [Someone]\n04100000 00000001\n", v),
             "[Core]\nA = 1\n[Gecko]\n$First [Someone]\n04100000 00000001\n[OnFrame_Enabled]\n$A patch\n[ActionReplay_Enabled]\n$Third\n[Gecko_Enabled]\n$Not here\n");
        same("as text", codes::to_text(v[0]), "$A patch\n0x80004000:dword:0x60000000\n0x80004004:byte:0x12:0x34\n");
        v.clear(), codes::read_list("GAMEID\nA game's name\n\nInfinite something [Me]\n04100000 00000063\n* C2004000 00000001\n60000000 00000000\nWhat it does\nand more\n\nOther\n20100000 0000FFFF # looks\nE0000000 80008000\n", v);
        is("list", v.size(), 2u), is("its lines", v[0].words.size(), 6u), same("list's by", v[0].by, "Me"), same("list's notes", v[0].notes, "What it does and more"), is("comment", v[1].words[1], 0xFFFFu);
        v.clear(), codes::read_gct({0, 0xD0, 0xC0, 0xDE, 0, 0xD0, 0xC0, 0xDE, 4, 0x10, 0, 0, 0, 0, 0, 9, 0xF0, 0, 0, 0, 0, 0, 0, 0}, "X.gct", v), is("gct", v.size() == 1 && v[0].words.size() == 2 && v[0].words[1] == 9, true);
        // a folder of its own: what's chosen stays
        mkdir("codes-test", 0777), mkdir("codes-test/GameSettings", 0777), mkdir("codes-test/codes", 0777);
        const auto put = [](const char *path, const char *t) { FILE *f = fopen(path, "wb"); fputs(t, f), fclose(f); };
        put("codes-test/GameSettings/GAM.ini", "[Gecko]\n$All of them\n04100000 00000001\n[Gecko_Enabled]\n$All of them\n"), put("codes-test/GameSettings/GAME01.ini", "[Core]\nX = 1\n[Gecko]\n$Own\n04100000 00000002\n");
        put("codes-test/codes/GAME01.txt", "GAME01\nName\n\nListed\n04100000 00000003\n");
        codes::Book b;
        b.open("codes-test", "GAME01"), is("three", b.all.size(), 3u), is("usual", b.all[1].on && b.all[1].usual, true);
        b.set(1, false), b.set(0, true), b.open("codes-test", "GAME01"), is("chosen", b.all[0].on && !b.all[1].on && !b.all[2].on, true);
        codes::Code mine;
        mine.name = "Mine", mine.words = {0x04100000, 7}, is("kept", b.keep(mine), true), mine.words[1] = 8, is("kept again", b.keep(mine), true);
        b.open("codes-test", "GAME01"), is("five", b.all.size(), 5u), same("another name", b.all[4].name, "Mine (2)"), is("on", b.all[4].on && b.all[3].on, true), is("dropped", b.drop(3), true), is("not its own", b.drop(0), false);
        b.open("codes-test", "GAME01"), is("four", b.all.size(), 4u), same("the other stays", b.all[3].name, "Mine (2)");
    }
    // ---- patches
    r.w(0x80004000, 1), r.w(D, 0x11223344), run(r, "[OnFrame]", "0x80100000:byte:0xAA\n0x80100002:word:0xBBCC\n0x80100010:dword:0x12345678:0x00000001\n0x80004000:dword:0x5:0x1\n");
    is("patch", r.w(D), 0xAA22BBCC), is("not as expected", r.w(D + 16), 0u), is("as expected", r.w(0x80004000), 5u), is("told", r.changes.back(), 0x80004000);
    // ---- an Action Replay's
    r = Ram();
    AR("00100000 00000312\n02100010 00011234\n04100020 12345678\n05000000 00000009"), is("bytes", r.w(D), 0x12121212u), is("halves", r.w(D + 16), 0x12341234u), is("word", r.w(D + 32), 0x12345678u), is("far", r.w(0x81000000), 9u);
    r.w(D + 64, D + 0x100), AR("40100040 00000577\n42100040 00041234\n44100040 11111111"), is("by pointer", r.w(D + 0x100), 0x11111111u), is("its byte", r.w(D + 0x104), 0x00770000u), is("its half", r.w(D + 0x108), 0x12340000u);
    r.w(D, 5), AR("84100000 00000003"), is("adds", r.w(D), 8u), r.w(D, 0x3F800000), AR("86100000 40000000"), is("adds with a fraction", r.w(D), 0x40400000u);
    r = Ram(), r.w(D, 7);
    AR("0C100000 00000007\n04100010 00000001\n14100000 00000007\n04100014 00000001\n04100018 00000001"), is("so", r.w(D + 16), 1u), is("not so", r.w(D + 20), 0u), is("one line", r.w(D + 24), 1u);
    r = Ram(), r.w(D, 7), AR("4C100000 00000008\n04100010 00000001\n04100014 00000001\n04100018 00000001"), is("two lines", r.w(D + 16) | r.w(D + 20), 0u), is("and on", r.w(D + 24), 1u);
    r = Ram(), r.w(D, 7), AR("8C100000 00000008\n04100010 00000001\n04100014 00000001\n00000000 40000000\n04100018 00000001"), is("until", r.w(D + 16) | r.w(D + 20), 0u), is("and on", r.w(D + 24), 1u);
    r = Ram(), r.w(D, 0xFFFFFFFF), AR("1C100000 00000001\n04100010 00000001\n34100000 00000001\n04100014 00000001\n3C100000 00000010\n04100018 00000001"), is("below, with a sign", r.w(D + 16), 1u), is("above, without", r.w(D + 20), 1u), is("bits", r.w(D + 24), 1u);
    r = Ram(), AR("00000000 84100000\n00000005 01030002"), is("fill", r.w(D) == 5 && r.w(D + 8) == 6 && r.w(D + 16) == 7 && !r.w(D + 24), true);
    r = Ram(), r.w(D, 0xAABBCCDD), AR("00000000 86100010\n80100000 00000003"), is("copy", r.w(D + 16), 0xAABBCC00u);
    // ---- Gecko's
    r = Ram(), G("00100000 00030012\n02100010 00011234\n04100020 12345678\n06100030 00000006\nAABBCCDD EEFF0000\n08100040 00000063\n20020008 00000001"), is("bytes", r.w(D), 0x12121212u), is("halves", r.w(D + 16), 0x12341234u), is("word", r.w(D + 32), 0x12345678u);
    is("string", r.w(D + 0x30) == 0xAABBCCDD && r.w(D + 0x34) == 0xEEFF0000, true), is("in rows", r.w(D + 0x40) == 0x63 && r.w(D + 0x48) == 0x64 && r.w(D + 0x50) == 0x65 && !r.w(D + 0x58), true);
    r = Ram(), r.w(D, 0x00AB0007);
    G("20100000 00AB0007\n04100010 00000001\n22100000 00AB0007\n04100014 00000001\nE2000001 00000000\n04100018 00000001\n28100003 FF000007\n0410001C 00000001\nE0000000 80008000\n04100020 00000001");
    is("so", r.w(D + 16), 1u), is("inside, not so", r.w(D + 20), 0u), is("one ends", r.w(D + 24), 1u), is("half, after one ends", r.w(D + 28), 1u), is("all end", r.w(D + 32), 1u);
    r = Ram(), r.w(D, 5), G("24100000 00000005\n04100010 00000001\nE2100000 00000000\n04100014 00000001\nE0000000 80008000"), is("otherwise", !r.w(D + 16) && r.w(D + 20) == 1, true);
    r = Ram(), r.w(D, D + 0x200), G("48000000 80100000\nDE000000 80008180\n14000010 0000BEEF\nE0000000 80008000"), is("by pointer", r.w(D + 0x210), 0xBEEFu);
    r = Ram(), G("48000000 80100000\nDE000000 80008180\n14000010 0000BEEF\nE0000000 80008000"), is("by none", r.w(0x80000010), 0u);
    r = Ram(), G("42000000 90000000\n04000010 00000005\nE0000000 80008000\n04100000 00000001"), is("the other memory", be32(r.at(0x90000010, 4)), 5u), is("and back", r.w(D), 1u);
    r = Ram(), G("80000001 00000005\n80100001 00000002\n84200001 80100000\n86100001 00000003\n84200011 80100010\n80000002 80100000\n88020001 00000002\n84200001 80100020\n82200003 80100010\n84200003 80100024"), is("numbers", r.w(D), 7u), is("times", r.w(D + 16) == 21 && r.w(D + 20) == 21, true), is("with memory", r.w(D + 32), 28u), is("loaded", r.w(D + 36), 21u);
    r = Ram(), G("80000001 80100000\n60000003 00000000\n86210001 00000000\n86010001 00000001\n80100001 00000004\n62000000 00000000"), is("four times", r.w(D) == 1 && r.w(D + 4) == 1 && r.w(D + 8) == 1 && r.w(D + 12) == 1 && !r.w(D + 16), true);
    r = Ram(), G("66200001 00000000\n04100000 00000001\n04100004 00000001"), is("gone past", !r.w(D) && r.w(D + 4) == 1, true);
    r = Ram(), run(r, "[Gecko]", "A8000000 00000003\n04100000 00000001\nE0000000 80008000", 2), is("not yet", r.w(D), 0u), run(r, "[Gecko]", "A8000000 00000003\n04100000 00000001\nE0000000 80008000", 3), is("the third time", r.w(D), 1u);
    {
        codes::Runner n;
        r = Ram(), n.take(book_of("[Gecko]", "20100000 00000001\nCC000000 00000000\n04100010 00000001\nE0000000 80008000"), true);
        const auto on = [&](u32 button) { r.w(D, button), r.w(D + 16, 0), n.field(r); return r.w(D + 16); };
        is("switch", on(0) == 0 && on(1) == 1 && on(1) == 1 && on(0) == 1 && on(1) == 0 && on(0) == 0 && on(1) == 1, true);
    }
    {
        codes::Runner n;
        r = Ram(), r.w(0x80004100, 0x38600001), r.w(0x80004200, 0x38600002);
        n.take(book_of("[Gecko]", "C2004100 00000002\n38600063 7C601B78\n60000000 00000000\n04004200 60000000\nC0000000 00000001\n4E800020 00000000"), true);
        n.first(r);
        const u32 b = r.w(0x80004100), to = 0x80004100 + ((s32)(b << 6) >> 6);
        is("a branch", b >> 26, 18u), is("to its room", to, 0x80001900u), is("its first", r.w(to), 0x38600063u), is("and back", to + 12 + ((s32)(r.w(to + 12) << 6) >> 6), 0x80004104u), is("written before", r.w(0x80004200), 0x60000000u), is("nothing else runs", r.calls.size(), 0u);
        r.changes.clear(), n.field(r), is("nothing new", r.changes.size(), 1u), is("called", r.calls.size() == 1 && r.w(r.calls[0]) == 0x4E800020, true);  // (the function's)
        n.take({}, true), n.field(r), is("as it was", r.w(0x80004100) == 0x38600001 && r.w(0x80004200) == 0x38600002, true);
        n.take(book_of("[Gecko]", "C6004100 80005000"), true), n.first(r), is("jump", r.w(0x80004100), 0x48000F00u);
        n.take(book_of("[Gecko]", "04100000 00000001\n20100000 00000000\n04004200 60000000"), true), r.w(D, 0), n.first(r), is("only code, and only what's sure", !r.w(D) && r.w(0x80004200) == 0x38600002, true);
        r.w(0x80004300, 0x11112222), n.take(book_of("[Gecko]", "F2004300 01000001\n60000000 00000000"), true), r.w(0x80004304, 0), n.field(r), is("as it expects", r.w(0x80004300) >> 26, 18u);
        r.w(0x80100400, 0xCAFEBABE), r.w(0x80100404, 0x12345678), n.take(book_of("[Gecko]", "F6000001 80108018\nCAFEBABE 12345678\n14000008 00000077\nE0000000 80008000"), true), n.field(r), is("found", r.w(0x80100408), 0x77u);
    }
    // ---- the search
    {
        std::vector<u8> a(0x10000), b(0x1000);
        Search s;
        s.parts = {{0x80000000, a.data(), 0x10000}, {0x90000000, b.data(), 0x1000}}, s.type = Search::HALF;
        a[0x101] = 100, b[0x21] = 100, a[0x203] = 100;
        u32 v = 0;
        is("reads", Search::parse(Search::HALF, "100", v) && v == 100, true), is("too large", Search::parse(Search::BYTE, "256", v), false), is("below 0", Search::parse(Search::BYTE, "-1", v) && v == 255, true), is("words", Search::parse(Search::WORD, "abc", v), false);
        v = 100, s.begin(&v), is("three", s.found, 3u), a[0x101] = 99, s.keep(Search::LESS), is("one", s.found, 1u), is("where", s.places(5)[0], 0x80000100u), s.write(s.type, 0x80000100, 777), is("written", s.read(s.type, 0x80000100), 777u);
        s.begin(nullptr), is("all", s.found, (0x10000u + 0x1000) / 2), b[0x31] = 1, s.keep(Search::CHANGED), is("the one", s.found == 1 && s.places(9)[0] == 0x90000030, true), s.keep(Search::SAME), is("still", s.found, 1u);
        s.type = Search::FLOAT, a[0x40] = 0x40, a[0x41] = 0x20, Search::parse(Search::FLOAT, "2.5", v), s.begin(&v), is("with decimals", s.found == 1 && s.places(1)[0] == 0x80000040, true), same("shown", Search::show(Search::FLOAT, v), "2.5");
        s.hold(s.type, 0x80000040, v, true), is("held", s.is_held(0x80000040) != nullptr, true), s.hold(s.type, 0x80000040, v, false), is("let go", s.held.size(), 0u);
    }
    printf("%d of %d right\n", done - bad, done);
    return bad != 0;
}
