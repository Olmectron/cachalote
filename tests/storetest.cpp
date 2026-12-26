// What a console keeps, by pieces: written, changed, cut short and read again (src/hw/store.*, and the file of src/hw/nand.cpp)
#include <unistd.h>

#include "../src/hw/ios.h"

void log_line(const char *, ...) {}
using Ipc = System::Ipc;
using Nodes = std::map<std::string, Ipc::Node>;
static u32 right = 0, all = 0;
static void check(const char *what, bool ok) { all++, right += ok; if (!ok) printf("WRONG: %s\n", what); }
static u32 seed = 1;
static u32 dice(u32 n) { seed = seed * 1103515245 + 12345; return (seed >> 16) % n; }
static std::vector<u8> flat(const Blocks &b) { std::vector<u8> v(b.size()); return b.read(0, v.data(), v.size()), v; }
static bool alike(const Nodes &a, const Nodes &b) {
    if (a.size() != b.size()) return false;
    for (const auto &[s, n] : a) {
        const auto it = b.find(s);
        if (it == b.end() || it->second.dir != n.dir || memcmp(it->second.rights, n.rights, 4) || it->second.group != n.group || it->second.owner != n.owner || flat(it->second.data) != flat(n.data)) return false;
    }
    return true;
}
static long size_of(const std::string &p) { FILE *f = fopen(p.c_str(), "rb"); if (!f) return -1; fseek(f, 0, SEEK_END); const long n = ftell(f); fclose(f); return n; }

int main() {
    char dir[] = "storeXXXXXX";
    if (!mkdtemp(dir)) return 1;
    const std::string nand = std::string(dir) + "/wii.nand", card = std::string(dir) + "/card.raw";
    // pieces against a plain vector
    Blocks b;
    std::vector<u8> v;
    bool same = true;
    std::vector<std::pair<Blocks, std::vector<u8>>> copies;
    for (u32 k = 0; k < 4000; k++) {
        const u32 what = dice(20), n = dice(40000), at = dice(v.size() + 1);
        if (what == 0) b.resize(n), v.resize(n);
        else if (what == 1) { if (copies.size() > 8) copies.erase(copies.begin()); copies.push_back({b, v}); }
        else {
            std::vector<u8> d(n);
            if (dice(3)) for (u8 &x : d) x = dice(256);
            b.write(at, d.data(), n), v.resize(std::max<size_t>(v.size(), at + n)), std::copy(d.begin(), d.end(), v.begin() + at);
        }
        if (k % 50 == 0) same = same && flat(b) == v;
    }
    for (const auto &c : copies) same = same && flat(c.first) == c.second;
    check("pieces hold what a vector does, and copies of them what there was", same);
    // the file: changes one after the other
    Nodes now, there, read;
    u64 good = 0, g2 = 0;
    const auto fill = [&](const char *name, u32 n, u32 bytes) { auto &x = now[name]; x.owner = dice(1000), x.group = dice(99); x.data.resize(n); std::vector<u8> d(bytes); for (u8 &c : d) c = dice(256); x.data.write(dice(n - bytes + 1), d.data(), bytes); };
    now["/title"].dir = true, fill("/title/a", 14 << 20, 1000), fill("/title/b", 50816, 50816), fill("/title/c", 900000, 100000);
    check("a new file", Ipc::write_whole(nand, now, good) && Ipc::read_nand(nand, read, g2) && g2 == good && alike(now, read));
    check("zeros aren't written", size_of(nand) < 400000);
    there = now;
    std::vector<Nodes> states{now};
    std::vector<u64> ends{good};
    for (u32 k = 0; k < 30; k++) {
        const u32 what = dice(5);
        if (what == 0) now.erase("/title/b");
        else if (what == 1) fill("/title/b", 1 + dice(60000) + 1000, 1000);
        else if (what == 2 && now.count("/title/c")) now["/title/d"] = now["/title/c"], now.erase("/title/c");
        else if (what == 3) fill("/title/c", 700000 + dice(300000), 5000);
        else fill("/title/a", 14 << 20, 500);
        const auto d = Ipc::changes(there, now);
        if (!d.empty()) {
            FILE *f = fopen(nand.c_str(), "ab");
            const u64 sum = sum_of(d.data(), d.size());
            u8 h[16] = {'M', 'O', 'R', 'E'};
            put32(h + 4, d.size()), memcpy(h + 8, &sum, 8), fwrite(h, 1, 16, f), fwrite(d.data(), 1, d.size(), f), fclose(f);
            good += 16 + d.size();
        }
        there = now, states.push_back(now), ends.push_back(good);
    }
    read.clear();
    check("thirty changes", Ipc::read_nand(nand, read, g2) && g2 == good && alike(now, read));
    check("nothing changed: nothing to write", Ipc::changes(read, now).empty());
    bool cuts = true;
    for (int k = 29; k >= 0; k--) if (ends[k + 1] > ends[k]) {
        if (truncate(nand.c_str(), ends[k] + 1 + dice(ends[k + 1] - ends[k] - 1))) break;
        read.clear();
        cuts = cuts && Ipc::read_nand(nand, read, g2) && g2 == ends[k] && alike(states[k], read);
    }
    check("cut short anywhere: as it was before that change", cuts);
    // a file of before, with a change after it
    now.clear(), now["/x"].dir = true, fill("/y", 100000, 70000);
    if (FILE *f = fopen(nand.c_str(), "wb")) {
        fwrite("TGWNAND1", 1, 8, f), good = 8;
        for (const auto &[s, n] : now) {
            u8 h[20]{};
            put32(h, s.size()), h[4] = n.dir, memcpy(h + 5, n.rights, 4), put16(h + 10, n.group), put32(h + 12, n.owner), put32(h + 16, n.data.size());
            const auto d = flat(n.data);
            fwrite(h, 1, 20, f), fwrite(s.data(), 1, s.size(), f), fwrite(d.data(), 1, d.size(), f), good += 20 + s.size() + d.size();
        }
        fclose(f);
    }
    read.clear();
    check("a file of before", Ipc::read_nand(nand, read, g2) && g2 == good && alike(now, read));
    // the memory card
    std::vector<u8> c(1 << 19), d(1 << 19);
    for (u8 &x : c) x = dice(256);
    {
        InPlace p{card, {}};
        check("a new card", !p.open(d) && p.write(c) && size_of(card) == 1 << 19);
        c[5] ^= 1, c[300000] ^= 1;
        check("two pieces of it change", p.write(c) && size_of(card + ".next") < 0);
    }
    { InPlace p{card, {}}; check("and are there", p.open(d) && d == c); }
    // turned off after writing what will change
    c[100000] ^= 7;
    if (FILE *f = fopen((card + ".next").c_str(), "wb")) {
        const u32 n = 1, which = 100000 / 8192;
        const u64 sum = sum_of(&c[which * 8192], 8192) ^ sum_of((const u8 *)&which, 4);
        fwrite("TGWNEXT1", 1, 8, f), fwrite(&n, 4, 1, f), fwrite(&which, 4, 1, f), fwrite(&sum, 8, 1, f), fwrite(&c[which * 8192], 1, 8192, f), fclose(f);
    }
    { InPlace p{card, {}}; check("a change that was about to be made is made", p.open(d) && d == c && size_of(card + ".next") < 0); }
    if (FILE *f = fopen((card + ".next").c_str(), "wb")) fwrite("TGWNEXT1\1\0\0\0", 1, 12, f), fclose(f);
    { InPlace p{card, {}}; check("one cut short isn't", p.open(d) && d == c && size_of(card + ".next") < 0); }
    remove(nand.c_str()), remove((nand + ".new").c_str()), remove(card.c_str()), rmdir(dir);
    printf("store: %u of %u right\n", right, all);
    return right != all;
}
