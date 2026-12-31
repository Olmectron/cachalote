// What games save, as Dolphin's folders: cards made of .gci files and written back to them, a Wii's titles in folders, files of before that are taken apart, and
// writing cut short at any point (src/hw/saves.*, src/hw/nand.cpp). With a folder of old saves (GAME/card-a.raw, GAME/wii.nand): the same with those
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdarg>

#include "../src/hw/ios.h"

void log_line(const char *f, ...) { if (!getenv("TELL")) return; va_list a; va_start(a, f), vprintf(f, a), va_end(a); }
using Ipc = System::Ipc;
using saves::Card;
using Nodes = std::map<std::string, Ipc::Node>;
using Bytes = std::vector<u8>;
static u32 right = 0, all = 0;
static void check(const std::string &what, bool ok) { all++, right += ok; if (!ok) printf("WRONG: %s\n", what.c_str()); }
static u32 seed = 1;
static u32 dice(u32 n) { seed = seed * 1103515245 + 12345; return (seed >> 16) % n; }
static Bytes flat(const Blocks &b) { Bytes v(b.size()); return b.read(0, v.data(), v.size()), v; }
static Bytes file(const std::string &p) { Bytes v; return saves::read_all(p, v), v; }
static bool is_there(const std::string &p) { struct stat s; return !stat(p.c_str(), &s); }
static void clear(const std::string &p) { for (const auto &[n, d] : saves::names_in(p)) if (d) clear(p + "/" + n), rmdir((p + "/" + n).c_str()); else remove((p + "/" + n).c_str()); }
static bool alike(const Nodes &a, const Nodes &b) {
    for (const auto &[s, n] : a) { const auto it = b.find(s); if (it == b.end() || it->second.dir != n.dir || memcmp(it->second.rights, n.rights, 4) || it->second.group != n.group || it->second.owner != n.owner || flat(it->second.data) != flat(n.data)) return printf("  (%s)\n", s.c_str()), false; }
    return a.size() == b.size();
}

static Card::Save save(const char *game, const char *name, u32 blocks, u8 with) {
    Card::Save s(64 + blocks * 0x2000, 0xFF);
    memcpy(&s[0], game, 6), memset(&s[8], 0, 32), strcpy((char *)&s[8], name), put32(&s[0x28], 1000 + with), put16(&s[0x38], blocks);
    for (u32 k = 64; k < s.size(); k++) s[k] = k * 7 + with;
    return s;
}
static std::map<std::string, Bytes> known(const Bytes &card, bool &ok) {  // by game and name, without where they are
    std::vector<Card::Save> v;
    std::map<std::string, Bytes> m;
    ok = Card::saves_in(card, v);
    for (auto &s : v) put16(&s[0x36], 0), m[std::string((char *)&s[0], 6) + (char *)&s[8]] = s;
    return m;
}
// (what a program does with a card: a new save in blocks that are free, with both tables written again)
static void program_writes(Bytes &c, const Card::Save &s) {
    const u32 B = 0x2000, n = be16(&s[0x38]);
    const auto sums = [&](u32 from, u32 count, u32 to) { u16 a = 0, b = 0; for (u32 k = 0; k < count; k += 2) a += be16(&c[from + k]), b += ~be16(&c[from + k]); put16(&c[to], a == 0xFFFF ? 0 : a), put16(&c[to + 2], b == 0xFFFF ? 0 : b); };
    const u32 dir = be16(&c[2 * B + 0x1FFA]) > be16(&c[B + 0x1FFA]) ? 2 * B : B, map = be16(&c[4 * B + 4]) > be16(&c[3 * B + 4]) ? 4 * B : 3 * B, dir2 = 3 * B - dir, map2 = 7 * B - map;
    std::copy(&c[dir], &c[dir] + B, &c[dir2]), std::copy(&c[map], &c[map] + B, &c[map2]);
    std::vector<u32> at;
    for (u32 b = 5; b < c.size() / B && at.size() < n; b++) if (!be16(&c[map2 + 0xA + 2 * (b - 5)])) at.push_back(b);
    u8 *e = &c[dir2];
    while (*e != 0xFF && (memcmp(e, &s[0], 6) || memcmp(e + 8, &s[8], 32))) e += 64;
    memcpy(e, &s[0], 64), put16(e + 0x36, at[0]);
    for (u32 k = 0; k < n; k++) put16(&c[map2 + 0xA + 2 * (at[k] - 5)], k + 1 < n ? at[k + 1] : 0xFFFF), memcpy(&c[at[k] * B], &s[64 + k * B], B);
    put16(&c[dir2 + 0x1FFA], be16(&c[dir + 0x1FFA]) + 1), put16(&c[map2 + 4], be16(&c[map + 4]) + 1);
    sums(dir2, 0x1FFC, dir2 + 0x1FFC), sums(map2 + 4, 0x1FFC, map2);
}

int main(int count, char **args) {
    char temp[] = "savesXXXXXX";
    if (!mkdtemp(temp)) return 1;
    const std::string home = temp, folder = home + "/GC/USA/Card A";
    bool ok, ok2;
    // names
    for (const char *n : {"plain.dat", "with space", "a_b", "a__b", "___", "..", "a:b/c?d", "caf\xE9", "~x"}) check(std::string("a name there and back: ") + n, saves::from_file(saves::to_file(n)) == n);
    check("names a card can have", saves::to_file("a:b") == "a__3a__b" && saves::to_file("a__b") == "a__5f____5f__b" && saves::to_file("..") == "__2e____2e__" && saves::to_file("x.y") == "x.y");
    // an empty card, and one with saves of its own and of others
    const Bytes none = Card::empty(251, false);
    check("an empty card", none.size() == 2 << 20 && known(none, ok).empty() && ok);
    Card c;
    Bytes d = c.open(folder, "GAME01");
    check("a card of nothing is an empty one, and no folder is made", known(d, ok).empty() && ok && d.size() == none.size() && !is_there(home + "/GC"));
    program_writes(d, save("GAME01", "first", 3, 1));
    check("a first save", c.write(d) && file(folder + "/01-GAME-first.gci").size() == 64 + 3 * 0x2000);
    program_writes(d, save("GAME01", "second", 2, 2)), c.write(d);
    const auto was = known(d, ok);
    { Card again; check("read again, it's the same", known(again.open(folder, "GAME01"), ok2) == was && ok && ok2 && was.size() == 2); }
    { Card other; Bytes o = other.open(folder, "OTHR01"); check("another game sees them, and its own", known(o, ok) == was);
      program_writes(o, save("OTHR01", "its own", 4, 9)), other.write(o); check("and keeps its own", is_there(folder + "/01-OTHR-its own.gci"));
      check("one that formats the card loses only its own", other.write(none) && is_there(folder + "/01-GAME-first.gci") && !is_there(folder + "/01-OTHR-its own.gci") && is_there(folder + "/01-OTHR-its own.gci.deleted")); }
    { Card alone; check("without others'", known(alone.open(folder, "OTHR01", {}, false), ok).empty() && ok); }
    // changes in its place, of another size, and cut short anywhere
    Bytes changed = d;
    for (u32 b = 5; b < 256; b++) if (!memcmp(&d[b * 0x2000], &save("GAME01", "first", 3, 1)[64], 0x2000)) changed[b * 0x2000 + 77] ^= 1;
    check("a byte of a save", c.write(changed) && known(Card::look(folder, "GAME01"), ok) == known(changed, ok2) && known(changed, ok) != was);
    program_writes(changed, save("GAME01", "first", 5, 3));
    check("another in its place, larger", c.write(changed) && known(Card::look(folder, "GAME01"), ok) == known(changed, ok2) && file(folder + "/01-GAME-first.gci").size() == 64 + 5 * 0x2000);
    { const Bytes before = file(folder + "/01-GAME-first.gci"); Bytes half = d; std::fill(half.begin() + 0x2000, half.begin() + 0x6000, 0xFF);
      check("in the middle of something nothing's written", c.write(half) && file(folder + "/01-GAME-first.gci") == before); }
    {
        const std::string f = home + "/file";
        Bytes a(100000), b;
        for (u8 &x : a) x = dice(256);
        b = a;
        for (u32 k = 300; k < 700; k++) b[k] ^= 0x55;
        for (u32 k = 90000; k < 90010; k++) b[k] ^= 0x55;
        saves::write_all(f, {{a.data(), 100000}});
        check("a file, whole", file(f) == a && !is_there(f + "~new") && !is_there(f + "~part"));
        check("and some of it", saves::write_some(f, {{0, b.data(), 1024}, {89999, &b[89999], 100}}) && file(f) == b && !is_there(f + "~next"));
        // what's beside it when it's cut: all of what changes, or a part
        mkdir((home + "/cut").c_str(), 0777);
        const std::string g = home + "/cut/file";
        saves::write_all(g, {{a.data(), 100000}});
        const u32 places[] = {0, 1024, 89999, 100}, n = 2;
        Bytes next(20 + 16);
        Bytes bytes(b.begin(), b.begin() + 1024);
        bytes.insert(bytes.end(), &b[89999], &b[89999] + 100);
        const u64 sum = sum_of(bytes.data(), bytes.size()) ^ sum_of((const u8 *)places, 16);
        memcpy(&next[0], "CHANGES1", 8), memcpy(&next[8], &n, 4), memcpy(&next[12], &sum, 8), memcpy(&next[20], places, 16), next.insert(next.end(), bytes.begin(), bytes.end());
        bool cuts = true;
        for (u32 k = 0; k <= next.size(); k += k + 30 < next.size() ? 1 + dice(30) : 1) {
            FILE *o = fopen((g + "~next").c_str(), "wb");
            fwrite(next.data(), 1, k, o), fclose(o), saves::write_all(home + "/cut/other", {{a.data(), 10}});
            saves::finish(home + "/cut"), cuts = cuts && file(g) == (k == next.size() ? b : a) && !is_there(g + "~next");
        }
        check("cut while it's told what changes: as it was; and cut later, as it should be", cuts);
        rename(g.c_str(), (g + "~new").c_str()), saves::finish(home + "/cut"), check("cut before the new one had its name", file(g) == b);
        saves::write_all(g + "~part", {{a.data(), 10}}), saves::finish(home + "/cut"), check("one that wasn't whole goes", file(g) == b && !is_there(g + "~part"));
    }
    // large ones: a larger card
    { Card big; Bytes o = big.open(home + "/GC/EUR/Card A", "LARG02"); mkdir((home + "/GC/EUR").c_str(), 0777), mkdir((home + "/GC/EUR/Card A").c_str(), 0777);
      for (u32 k = 0; k < 3; k++) { const Bytes s = save("LARG02", ("n" + std::to_string(k)).c_str(), 100, k); FILE *f = fopen((home + "/GC/EUR/Card A/x" + std::to_string(k) + ".GCI").c_str(), "wb"); fwrite(s.data(), 1, s.size(), f), fclose(f); }
      o = big.open(home + "/GC/EUR/Card A", "LARG02"), check("more than a card has: a larger one", o.size() == 4 << 20 && known(o, ok).size() == 3 && ok); }

    // ---- a Wii's titles
    const std::string t = "/title/00010000/47414d45";
    mkdir((home + "/saves").c_str(), 0777);
    Nodes before;
    const auto put = [&](Nodes &to, const std::string &name, u32 size, u32 owner) { Ipc::Node &n = to[name]; Bytes b(size); for (u8 &x : b) x = dice(256); n.data = b, n.owner = owner, n.group = 7, n.rights[2] = 1; };
    for (const char *f : {"/title", "/title/00010000", "/shared2", "/shared2/sys"}) before[f].dir = true;
    before[t].dir = before[t + "/data"].dir = before[t + "/data/more"].dir = before[t + "/data/empty"].dir = true;
    put(before, t + "/data/banner.bin", 70000, 5), put(before, t + "/data/more/a:b", 100, 6), put(before, t + "/data/none", 0, 6), put(before, "/shared2/sys/x", 500, 8);
    const std::string nand = home + "/saves/wii.nand";
    u64 good = 0;
    Ipc::write_whole(nand, before, good);
    const auto start = [&](Ipc &i, const std::string &title) {
        i.file = nand, i.own = title, i.folder = home + "/Wii", i.written.clear();
        Ipc::read_nand(nand, i.written, i.good);
        const bool r = i.to_folders();
        for (const auto &n : i.written) if (n.first.compare(0, 2, Ipc::k_rights)) i.nodes.insert(n);
        i.bring(title + "/data");
        return r;
    };
    const auto of = [](const Nodes &n) { Nodes r; for (const auto &x : n) if (Ipc::of_title(x.first)) r.insert(x); return r; };
    {
        Ipc i;
        check("a file of before is taken apart", start(i, t) && is_there(nand + ".old") && file(home + "/Wii" + t + "/data/banner.bin") == flat(before[t + "/data/banner.bin"].data) && is_there(home + "/Wii" + t + "/data/more/a__3a__b"));
        check("and all is there", alike(of(before), of(i.nodes)) && alike(before, i.nodes));
        Ipc again;
        check("the second time too", start(again, t) && alike(before, again.nodes) && !is_there(nand + ".old2"));
        Nodes n;
        u64 g;
        const Bytes w = Ipc::whole(home, home + "/saves", t);
        FILE *f = fopen((home + "/w").c_str(), "wb");
        fwrite(w.data(), 1, w.size(), f), fclose(f), check("for another console, in one file as before", Ipc::read_nand(home + "/w", n, g) && alike(before, n));
        // changes
        bool same = true;
        for (u32 k = 0; k < 40; k++) {
            const u32 what = dice(6);
            const std::string name = t + "/data/f" + std::to_string(dice(4));
            if (what == 0) again.nodes.erase(name);
            else if (what == 1) put(again.nodes, name, dice(90000), 5);
            else if (what == 2 && again.nodes.count(name)) again.nodes[t + "/data/moved"] = again.nodes[name], again.nodes.erase(name);
            else if (again.nodes.count(name) && again.nodes[name].data.size() > 100) { Bytes some(50); again.nodes[name].data.write(dice(again.nodes[name].data.size() - 50), some.data(), 50); }
            const Nodes now = of(again.nodes);
            same = same && again.write_folders(now);
            Nodes there, file_;
            for (const auto &x : now) { Ipc::Node &r = file_[Ipc::k_rights + x.first]; r = x.second, r.data = Blocks(); }
            Ipc::read_title(home + "/Wii", t, file_, there);
            Nodes want = now;
            want.erase(t), same = same && alike(want, there);
        }
        check("forty changes, each there at once", same);
        Ipc other;
        other.folder = home + "/Wii", other.own = "/title/00010000/4f544852", other.bring(t + "/data/banner.bin"), check("another title's, when it's asked for", other.nodes.count(t + "/data/banner.bin"));
        Ipc with;
        with.folder = home + "/Wii", with.own = "/title/00010000/4f544852", with.same_for_all = true, with.bring(t + "/data/banner.bin"), check("but not when others play the same", with.nodes.empty());
    }
    // ---- those of a folder
    if (count > 1) for (const auto &[game, is_folder] : saves::names_in(args[1])) if (is_folder) {
        const std::string from = std::string(args[1]) + "/" + game, h = home + "/real", at = h + "/saves/" + game;
        clear(h), mkdir(h.c_str(), 0777), mkdir((h + "/saves").c_str(), 0777), mkdir(at.c_str(), 0777);
        if (Bytes b = file(from + "/card-a.raw"); !b.empty()) {
            saves::write_all(at + "/card-a.raw", {{b.data(), (u32)b.size()}});
            auto old = known(b, ok);
            Card x;
            const Bytes now = x.open(Card::folder_of(h, game.c_str()), game.c_str(), at + "/card-a.raw");
            u32 tied = 0;
            for (auto &[n, s] : old) tied += Card::sign(s, now);
            check(game + ": its card", ok && known(now, ok2) == old && ok2 && file(at + "/card-a.raw.old") == b && !is_there(at + "/card-a.raw") && saves::names_in(Card::folder_of(h, game.c_str())).size() == old.size());
            printf("%s: %zu saves%s\n", game.c_str(), old.size(), tied ? ", one of them tied to its card" : "");
        }
        if (is_there(from + "/wii.nand")) {
            Nodes old;
            Ipc i;
            u64 g;
            const Bytes b = file(from + "/wii.nand");
            saves::write_all(at + "/wii.nand", {{b.data(), (u32)b.size()}}), Ipc::read_nand(at + "/wii.nand", old, g);
            char title[32];
            snprintf(title, sizeof title, "/title/%08x/%08x", old.count("/title/00010001") ? 0x00010001 : 0x00010000, be32((const u8 *)game.data()));
            i.file = at + "/wii.nand", i.own = title, i.folder = h + "/Wii", i.written = old, i.to_folders();
            for (const auto &n : i.written) if (n.first.compare(0, 2, Ipc::k_rights)) i.nodes.insert(n);
            i.bring(i.own + "/data");
            if (old.count(i.own + "/data")) i.nodes.insert(*old.find(i.own + "/data"));  // (the folder alone, with nothing in it, is made as a game starts)
            check(game + ": its storage", alike(old, i.nodes) && file(at + "/wii.nand.old") == b);
            printf("%s: %zu files and folders of the game\n", game.c_str(), of(old).size());
        }
    }
    clear(home), rmdir(home.c_str());
    return printf("%u of %u right\n", right, all), right != all;
}
