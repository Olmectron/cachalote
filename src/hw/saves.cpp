#include "saves.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "store.h"

namespace saves {
// ---- files. "~part" is one being written: it's nothing yet. "~new" is whole, and goes in the other's place. "~next" is what changes in one, and where
static bool put(FILE *f, const u8 *p, size_t n) {
    static const u8 zeros[0x4000]{};
    // (a little at a time: while the card writes, who wants to read from it waits)
    for (size_t k = 0; k < n;) {
        const size_t part = std::min<size_t>(p ? 1 << 16 : sizeof zeros, n - k);
        if (fwrite(p ? p + k : zeros, 1, part, f) != part) return false;
        k += part;
    }
    return true;
}
bool write_all(const std::string &path, const Parts &all) {
    const std::string part = path + "~part", next = path + "~new";
    FILE *f = fopen(part.c_str(), "wb");
    if (!f) return LOG("[saves] %s can't be written\n", path.c_str()), false;
    bool ok = true;
    for (const auto &[p, n] : all) ok = ok && put(f, p, n);
    if (fclose(f) || !ok) return LOG("[saves] %s wasn't written whole\n", path.c_str()), remove(part.c_str()), false;
    remove(next.c_str());
    if (rename(part.c_str(), next.c_str())) return false;
    remove(path.c_str()), remove((path + "~next").c_str());
    return !rename(next.c_str(), path.c_str());
}
static constexpr char k_changes[9] = "CHANGES1";  // then how many, their sum, where each goes and how long it is, and their bytes
static bool change(const std::string &path, const std::vector<Part> &some) {
    FILE *f = fopen(path.c_str(), "r+b");
    if (!f) return false;
    bool ok = true;
    for (const Part &p : some) ok = ok && !fseek(f, p.at, SEEK_SET) && put(f, p.p, p.n);
    return !fclose(f) && ok;
}
bool write_some(const std::string &path, const std::vector<Part> &some) {
    if (some.empty()) return true;
    const std::string next = path + "~next";
    std::vector<u32> where;
    std::vector<u8> d;
    for (const Part &p : some) where.push_back(p.at), where.push_back(p.n), p.p ? d.insert(d.end(), p.p, p.p + p.n) : d.insert(d.end(), p.n, 0);
    const u32 n = some.size();
    const u64 sum = sum_of(d.data(), d.size()) ^ sum_of((const u8 *)where.data(), 4 * where.size());
    FILE *f = fopen(next.c_str(), "wb");
    if (!f) return LOG("[saves] %s can't be changed\n", path.c_str()), false;
    const bool ok = put(f, (const u8 *)k_changes, 8) && put(f, (const u8 *)&n, 4) && put(f, (const u8 *)&sum, 8) && put(f, (const u8 *)where.data(), 4 * where.size()) && put(f, d.data(), d.size());
    if (fclose(f) || !ok) return LOG("[saves] what changes in %s wasn't written whole\n", path.c_str()), remove(next.c_str()), false;
    return change(path, some) && !remove(next.c_str());
}
void finish(const std::string &folder) {
    for (const auto &[name, is_folder] : names_in(folder)) {
        const size_t at = name.rfind('~');
        if (is_folder || at == std::string::npos) continue;
        const std::string end = name.substr(at), from = folder + "/" + name, path = folder + "/" + name.substr(0, at);
        if (end == "~part") remove(from.c_str());
        else if (end == "~new") remove(path.c_str()), rename(from.c_str(), path.c_str());
        else if (end == "~next") {
            std::vector<u8> d;
            u32 n = 0;
            u64 sum = 0;
            if (read_all(from, d) && d.size() > 20 && !memcmp(d.data(), k_changes, 8)) memcpy(&n, &d[8], 4), memcpy(&sum, &d[12], 8);
            const size_t head = 20 + 8 * (size_t)n;
            const bool whole = n && head <= d.size() && (sum_of(&d[head], d.size() - head) ^ sum_of(&d[20], head - 20)) == sum;
            std::vector<Part> some;
            for (u32 k = 0, to = head; whole && k < n; k++) {
                Part p{};
                memcpy(&p.at, &d[20 + 8 * k], 4), memcpy(&p.n, &d[24 + 8 * k], 4), p.p = &d[to], to += p.n;
                some.push_back(p);
            }
            LOG("[saves] %s: its last change was %s\n", path.c_str(), whole ? "written now" : "cut short, and isn't there");
            if (!whole || change(path, some)) remove(from.c_str());
        }
    }
}
bool read_all(const std::string &path, std::vector<u8> &to, size_t most) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    rewind(f), to.resize(std::min<size_t>(std::max(n, 0l), most));
    const bool ok = fread(to.data(), 1, to.size(), f) == to.size();
    return fclose(f), ok;
}
void make_folders(const std::string &path) {
    for (size_t k = path.find('/', 1); k != std::string::npos; k = path.find('/', k + 1)) if (path[k - 1] != ':') mkdir(path.substr(0, k).c_str(), 0777);
    mkdir(path.c_str(), 0777);
}
std::vector<std::pair<std::string, bool>> names_in(const std::string &folder) {
    std::vector<std::pair<std::string, bool>> v;
    if (DIR *d = opendir(folder.c_str())) {
        while (const dirent *e = readdir(d)) {
            const std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            struct stat s;
            v.push_back({name, e->d_type == DT_DIR || (e->d_type != DT_REG && !stat((folder + "/" + name).c_str(), &s) && S_ISDIR(s.st_mode))});
        }
        closedir(d);
    }
    return std::sort(v.begin(), v.end()), v;
}

std::string to_file(const std::string &name) {
    std::string s;
    const auto code = [&](u8 c) { char t[8]; snprintf(t, sizeof t, "__%02x__", c), s += t; };
    const bool dots = name.find_first_not_of('.') == std::string::npos;
    for (size_t k = 0; k < name.size(); k++) {
        const u8 c = name[k];
        if (c == '_' && k + 1 < name.size() && name[k + 1] == '_') code(c), code(c), k++;
        else if (c < 32 || c > 126 || strchr("\"*/:<>?\\|", c) || (dots && c == '.')) code(c);
        else s += c;
    }
    return s;
}
std::string from_file(const std::string &f) {
    std::string s;
    for (size_t k = 0; k < f.size();) {
        if (f.size() - k >= 6 && !f.compare(k, 2, "__") && isxdigit((u8)f[k + 2]) && isxdigit((u8)f[k + 3]) && !f.compare(k + 4, 2, "__")) s += (char)strtoul(f.substr(k + 2, 2).c_str(), nullptr, 16), k += 6;
        else s += f[k++];
    }
    return s;
}

// ---- a memory card: five blocks of 8 KB (the header; what's in it, twice; which block goes after which, twice), then those of the saves
constexpr u32 BLOCK = 0x2000, FIRST = 5, NAMES = 127;
static void checks(std::vector<u8> &d, u32 from, u32 n, u32 to) {
    u16 sum = 0, inv = 0;
    for (u32 k = 0; k < n; k += 2) sum += be16(&d[from + k]), inv += ~be16(&d[from + k]);
    put16(&d[to], sum == 0xFFFF ? 0 : sum), put16(&d[to + 2], inv == 0xFFFF ? 0 : inv);
}
static bool checked(std::vector<u8> d, u32 from, u32 n, u32 at) {
    const u32 was = be32(&d[at]);
    return checks(d, from, n, at), be32(&d[at]) == was;
}
static void names_of(std::vector<u8> &d, u32 k) { checks(d, BLOCK * (1 + k), 0x1FFC, BLOCK * (1 + k) + 0x1FFC); }
static void map_of(std::vector<u8> &d, u32 k) { checks(d, BLOCK * (3 + k) + 4, 0x1FFC, BLOCK * (3 + k)); }

const char *Card::region_of(char c) { return c == 'E' ? "USA" : strchr("JWKQT", c) ? "JAP" : "EUR"; }
std::vector<u8> Card::empty(u32 blocks, bool japanese) {
    std::vector<u8> d((blocks + FIRST) * BLOCK, 0xFF);
    std::fill(d.begin(), d.begin() + FIRST * BLOCK, 0);
    // Its serial number goes with when it was made and with the card's own chip (zeros: the console's memory says the same). They're always those: some games'
    // saves are tied to it, and the card is made again each time
    const u64 when = 0x000A0B0C0D0E0F00ull;
    put32(&d[0x0C], when >> 32), put32(&d[0x10], (u32)when);
    u64 r = when;
    for (u32 k = 0; k < 12; k++) {
        r = (u64)((s64)(r * 1103515245 + 12345) >> 16), d[k] = (u8)r;
        r = (u64)((s64)(r * 1103515245 + 12345) >> 16) & 0x7FFF;
    }
    put16(&d[0x22], d.size() >> 17), put16(&d[0x24], japanese), std::fill(d.begin() + 0x26, d.begin() + 0x1FC, 0xFF), std::fill(d.begin() + 0x200, d.begin() + BLOCK, 0xFF);
    checks(d, 0, 0x1FC, 0x1FC);
    for (u32 k = 0; k < 2; k++) {
        const u32 names = BLOCK * (1 + k), map = BLOCK * (3 + k);
        std::fill(d.begin() + names, d.begin() + names + BLOCK, 0xFF), put16(&d[names + 0x1FFA], k), names_of(d, k);
        put16(&d[map + 4], k), put16(&d[map + 6], blocks), put16(&d[map + 8], FIRST - 1), map_of(d, k);
    }
    return d;
}
bool Card::right(const Save &s) { return s.size() > 64 && s[0] != 0xFF && s.size() == 64 + (size_t)be16(&s[0x38]) * BLOCK; }
bool Card::saves_in(const std::vector<u8> &c, std::vector<Save> &to) {
    if (c.size() < FIRST * BLOCK || c.size() % BLOCK) return false;
    // (of the two copies, the newer one that's whole)
    const auto newer = [&](u32 a, u32 b, u32 count, u32 from, u32 at) {
        const bool x = checked({c.begin() + a, c.begin() + a + BLOCK}, from, 0x1FFC, at), y = checked({c.begin() + b, c.begin() + b + BLOCK}, from, 0x1FFC, at);
        return !x && !y ? 0 : !y ? a : !x ? b : (s16)be16(&c[a + count]) >= (s16)be16(&c[b + count]) ? a : b;
    };
    const u32 names = newer(BLOCK, 2 * BLOCK, 0x1FFA, 0, 0x1FFC), map = newer(3 * BLOCK, 4 * BLOCK, 4, 4, 0), blocks = c.size() / BLOCK;
    if (!names || !map) return false;
    for (u32 k = 0; k < NAMES; k++) {
        const u8 *const e = &c[names + 64 * k];
        if (e[0] == 0xFF && e[1] == 0xFF) continue;
        Save s(e, e + 64);
        u32 b = be16(e + 0x36);
        for (u32 n = be16(e + 0x38); n; n--) {
            if (b < FIRST || b >= blocks) return false;
            s.insert(s.end(), &c[b * BLOCK], &c[b * BLOCK] + BLOCK), b = be16(&c[map + 0x0A + 2 * (b - FIRST)]);
        }
        if (right(s)) to.push_back(std::move(s));
    }
    return true;
}
std::string Card::file_of(const Save &s) {
    const char *const p = (const char *)s.data();
    return to_file(std::string(p + 4, 2)) + "-" + to_file(std::string(p, 4)) + "-" + to_file(std::string(p + 8, strnlen(p + 8, 32))) + ".gci";
}
// Two makers wrote the card's number in their saves, for them not to be copied, with a sum of it all. What's in the save has to agree with its own sum: only then
// is it known what this is
bool Card::sign(Save &s, const std::vector<u8> &card) {
    u32 number[2]{};
    for (u32 k = 0; k < 8; k++) number[k & 1] ^= be32(&card[4 * k]);
    u32 name = 0x811C9DC5;  // (which file it is, by its name: each has its own way)
    for (u32 k = 8; k < 40 && s[k]; k++) name = (name ^ s[k]) * 0x01000193;
    u8 *const d = &s[64];
    const u32 size = s.size() - 64;
    if (name == 0xB18FC89F && size >= 4 * BLOCK) {
        const auto sum = [&] {
            u16 c = 0xFFFF;
            for (u32 k = 2; k < 0x8000; k++) { c ^= d[k]; for (u32 b = 0; b < 8; b++) c = c & 1 ? c >> 1 ^ 0x8408 : c >> 1; }
            return (u16)~c;
        };
        if (sum() != be16(d)) return false;
        put16(d + 0x2066, number[0] >> 16), put16(d + 0x7580, number[1] >> 16), put16(d + 0x2060, number[0]), put16(d + 0x2200, number[1]);
        return put16(d, sum()), true;
    }
    const bool third = name == 0x8A81F8B2;
    if ((third || name == 0x52ACBFE3) && size >= 2 * BLOCK) {
        const auto sum = [&] {
            u32 c = 0xDEBB20E3;
            for (u32 k = 0x204C; k < (third ? 0x2174u : 0x2164u); k++) { c ^= d[k]; for (u32 b = 0; b < 8; b++) c = c & 1 ? c >> 1 ^ 0xEDB88320 : c >> 1; }
            return ~c;
        };
        if (sum() != be32(d + 0x2048)) return false;
        put32(d + 0x2158, number[0]), put32(d + 0x215C, number[1]);
        return put32(d + 0x2048, sum()), true;
    }
    return false;
}

std::vector<u8> Card::build(const char *id, bool others, std::vector<std::pair<std::string, Save>> all, std::map<std::string, std::pair<std::string, Save>> *in) {
    // This game's first; those of the same name, the last one that was written
    const auto ours = [&](const Save &s) { return !memcmp(s.data(), id, 6); };
    std::stable_sort(all.begin(), all.end(), [&](const auto &a, const auto &b) { return ours(a.second) != ours(b.second) ? ours(a.second) : key(a.second) != key(b.second) ? key(a.second) < key(b.second) : be32(&a.second[0x28]) > be32(&b.second[0x28]); });
    u32 own = 0, used = 0, count = 0;
    for (const auto &[file, s] : all) if (ours(s)) own += be16(&s[0x38]);
    // (as large as those that were sold with 251 blocks, that all games take; or the next one with room)
    u32 blocks = 256;
    while (blocks < 2048 && own + 32 > blocks - FIRST) blocks *= 2;
    std::vector<u8> d = empty(blocks - FIRST, id[3] == 'J');
    std::string last;
    for (auto &[file, s] : all) {
        const u32 n = be16(&s[0x38]);
        const std::string what = key(s);
        if (what == last || count == NAMES || used + n > blocks - FIRST || (!ours(s) && (!others || used + n + 128 > blocks - FIRST || count > 100))) continue;
        last = what;
        Save now = s;
        sign(now, d);
        u8 *const e = &d[BLOCK + 64 * count++];
        put16(&now[0x36], FIRST + used), memcpy(e, now.data(), 64), memcpy(&d[(FIRST + used) * BLOCK], &now[64], n * BLOCK);
        for (u32 k = 0; k < n; k++) put16(&d[3 * BLOCK + 0x0A + 2 * (used + k)], k + 1 < n ? FIRST + used + k + 1 : 0xFFFF);
        used += n;
        if (in) (*in)[what] = {file, std::move(s)};
    }
    put16(&d[3 * BLOCK + 6], blocks - FIRST - used), put16(&d[3 * BLOCK + 8], FIRST + used - 1);
    std::copy(&d[BLOCK], &d[2 * BLOCK], &d[2 * BLOCK]), std::copy(&d[3 * BLOCK], &d[4 * BLOCK], &d[4 * BLOCK]);
    put16(&d[2 * BLOCK + 0x1FFA], 1), put16(&d[4 * BLOCK + 4], 1);
    for (u32 k = 0; k < 2; k++) names_of(d, k), map_of(d, k);
    return d;
}
static std::vector<std::pair<std::string, Card::Save>> all_in(const std::string &folder) {
    std::vector<std::pair<std::string, Card::Save>> all;
    for (const auto &[name, is_folder] : names_in(folder)) {
        const size_t dot = name.rfind('.');
        Card::Save s;
        if (is_folder || dot == std::string::npos || strcasecmp(name.c_str() + dot, ".gci")) continue;
        if (read_all(folder + "/" + name, s, 17 << 20) && Card::right(s)) all.push_back({name, std::move(s)});
        else LOG("[saves] %s isn't a save as they should be\n", name.c_str());
    }
    return all;
}
static bool there_is(const std::vector<std::pair<std::string, Card::Save>> &all, const Card::Save &s) {
    return std::any_of(all.begin(), all.end(), [&](const auto &a) { return !memcmp(a.second.data(), s.data(), 6) && !memcmp(&a.second[8], &s[8], 32); });
}
std::vector<u8> Card::look(const std::string &from, const char *id, const std::string &before) {
    auto all = all_in(from);
    std::vector<u8> whole;
    std::vector<Save> old;
    if (!before.empty() && read_all(before, whole, 17 << 20)) saves_in(whole, old);
    for (Save &s : old) if (!there_is(all, s)) all.push_back({file_of(s), std::move(s)});
    return build(id, false, std::move(all), nullptr);
}
std::vector<Card::Save> Card::of(const std::string &home, const char *id, const std::string &before) {
    std::vector<Save> v, old;
    std::vector<u8> whole;
    for (auto &[file, s] : all_in(folder_of(home, id))) if (!memcmp(s.data(), id, 6)) v.push_back(std::move(s));
    if (v.empty() && read_all(before, whole, 17 << 20)) saves_in(whole, old);
    for (Save &s : old) if (!memcmp(s.data(), id, 6)) v.push_back(std::move(s));
    return v;
}
std::vector<u8> Card::open(const std::string &from, const char *id, const std::string &before, bool others) {
    folder = from, ours = std::string(id, 6), there.clear();
    finish(folder);
    auto all = all_in(folder);
    struct stat st;
    if (!before.empty() && !stat(before.c_str(), &st)) {
        std::vector<u8> whole;
        std::vector<Save> old;
        InPlace f{before, {}};
        bool ok = f.open(whole), moved = true;
        ok = ok && saves_in(whole, old), make_folders(folder);
        for (Save &s : old) if (!there_is(all, s)) {
            std::string file = file_of(s);
            moved = write_all(folder + "/" + file, {{s.data(), (u32)s.size()}}) && moved, all.push_back({std::move(file), std::move(s)});
        }
        LOG("[saves] %s: %s, %zu saves in it%s\n", before.c_str(), ok ? "one card in a file" : "a card that isn't whole", old.size(), moved ? "" : "; some couldn't be written apart");
        if (moved) {
            std::string to = before + ".old";
            for (u32 k = 2; !stat(to.c_str(), &st); k++) to = before + ".old" + std::to_string(k);
            rename(before.c_str(), to.c_str());
        }
    }
    std::vector<u8> d = build(id, others, std::move(all), &there);
    LOG("[saves] %s: %zu saves, a card of %zu blocks\n", folder.c_str(), there.size(), d.size() / BLOCK - FIRST);
    return d;
}
bool Card::write(const std::vector<u8> &card) {
    std::vector<Save> now;
    if (!saves_in(card, now)) return LOG("[saves] the program is in the middle of something with its card\n"), true;  // (it'll write more, and then it's asked again)
    bool ok = true, made = false;
    std::map<std::string, bool> seen;
    for (Save &s : now) {
        const std::string what = key(s);
        seen[what] = true;
        const auto it = there.find(what);
        // (where it is in the card is nobody else's business)
        if (it != there.end() && it->second.second.size() == s.size()) {
            const Save &was = it->second.second;
            memcpy(&s[0x36], &was[0x36], 2);
            std::vector<Part> some;
            for (u32 at = 0; at < s.size();) {
                const u32 n = at ? std::min<u32>(BLOCK, s.size() - at) : 64;
                if (memcmp(&s[at], &was[at], n)) some.push_back({at, &s[at], n});
                at += n;
            }
            if (some.empty()) continue;
            const std::string path = folder + "/" + it->second.first;
            if (write_some(path, some) || write_all(path, {{s.data(), (u32)s.size()}})) it->second.second = std::move(s); else ok = false;
            continue;
        }
        if (!made) make_folders(folder), made = true;
        const std::string file = it != there.end() ? it->second.first : file_of(s);
        if (!write_all(folder + "/" + file, {{s.data(), (u32)s.size()}})) { ok = false; continue; }
        there[what] = {file, std::move(s)};
    }
    // One that isn't in it any more: the program took it out. The file stays, with another name, until there's another to do that with. Those of other games
    // aren't touched: a card that's formatted is only this game's
    for (auto it = there.begin(); it != there.end();) {
        if (seen.count(it->first) || it->first.compare(0, 6, ours)) { ++it; continue; }
        const std::string path = folder + "/" + it->second.first;
        remove((path + ".deleted").c_str()), rename(path.c_str(), (path + ".deleted").c_str());
        it = there.erase(it);
    }
    return ok;
}
}  // namespace saves
