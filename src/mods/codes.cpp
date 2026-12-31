#include "codes.h"

#include <sys/stat.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace codes {
static const char *const k_sections[] = {"OnFrame", "ActionReplay", "Gecko"};
static bool read_file(const std::string &path, std::string &to) {
    FILE *const f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char part[4096];
    to.clear();
    for (size_t n; (n = fread(part, 1, sizeof part, f)) && to.size() < 8 << 20;) to.append(part, n);
    return fclose(f), true;
}
static std::string trimmed(const std::string &s) {
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == s.npos ? "" : s.substr(a, b - a + 1);
}
template <class F> static void lines(const std::string &text, F each) {
    for (size_t at = text.compare(0, 3, "\xEF\xBB\xBF") ? 0 : 3; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        each(trimmed(text.substr(at, end - at))), at = end + 1;
    }
}
static bool hex(const std::string &s, size_t at, u32 n, u32 &v) {  // exactly so many digits
    v = 0;
    if (at + n > s.size()) return false;
    for (u32 k = 0; k < n; k++) {
        const char c = s[at + k];
        if (!isxdigit((u8)c)) return false;
        v = v << 4 | (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
    }
    return true;
}
// A line of a code: 1, two words; -1, it would be one but for what the player was to put there; -2, an Action Replay's, as its box has it: scrambled. 0: something else
static int code_line(const std::string &s, u32 (&w)[2]) {
    const size_t gap = s.find_first_of(" \t");
    if (s.size() == 15 && s[4] == '-' && s[9] == '-') return -2;
    if (s.size() < 17 || gap != 8) return 0;
    const std::string b = trimmed(s.substr(9));
    const size_t end = b.find_first_of(" \t#*;");  // (some have a comment after them)
    const std::string second = b.substr(0, end);
    if (second.size() != 8) return 0;
    if (hex(s, 0, 8, w[0]) && hex(second, 0, 8, w[1])) return 1;
    const auto near = [](const std::string &t) { return std::all_of(t.begin(), t.begin() + 8, [](char c) { return isalnum((u8)c) || c == '?' || c == '_'; }) && std::any_of(t.begin(), t.begin() + 8, [](char c) { return isdigit((u8)c) || c == 'X' || c == '?'; }); };
    return near(s) && near(second) ? -1 : 0;
}
static void add_line(Code &c, const std::string &s) {
    u32 w[2];
    switch (code_line(s, w)) {
        case 1: c.words.insert(c.words.end(), w, w + 2); break;
        case -1: if (c.wrong.empty()) c.wrong = "Its lines have values to be filled in: " + s; break;
        case -2: c.wrong = "It's scrambled, as the Action Replay's box has it. Dolphin writes it the other way when it's added there."; break;
        default: if (c.wrong.empty()) c.wrong = "A line of it isn't a code: " + s.substr(0, 40);
    }
}
static void add_patch(Code &c, const std::string &s) {  // 0x80001234:dword:0x60000000, and :0x what's there before
    std::vector<std::string> p;
    for (size_t at = 0; at <= s.size();) { const size_t end = std::min(s.find_first_of(":=", at), s.size()); p.push_back(trimmed(s.substr(at, end - at))), at = end + 1; }
    const u32 size = p.size() < 3 ? 0 : p[1] == "byte" ? 1 : p[1] == "word" ? 2 : p[1] == "dword" ? 4 : 0;
    if (!size) return void(c.wrong = "A line of it isn't a patch: " + s.substr(0, 40));
    const auto number = [](const std::string &t) { return (u32)strtoull(t.c_str(), nullptr, 0); };
    const bool looks = p.size() > 3 && !p[3].empty();
    c.words.insert(c.words.end(), {number(p[0]), size | (looks ? 8u : 0u), number(p[2]), looks ? number(p[3]) : 0});
}

void read_ini(const std::string &text, std::vector<Code> &to) {
    const size_t first = to.size();
    int section = -1, state = 0;  // state: 1, which are on; -1, off
    std::vector<std::pair<Code, int>> said;
    lines(text, [&](std::string s) {
        if (s.empty()) return;
        if (s[0] == '[') {
            const std::string name = s.substr(1, s.find(']') - 1);
            section = -1;
            for (int k = 0; k < 3; k++) if (!name.compare(0, strlen(k_sections[k]), k_sections[k])) {
                const std::string rest = name.substr(strlen(k_sections[k]));
                if (rest.empty() || rest == "_Enabled" || rest == "_Disabled") section = k, state = rest.empty() ? 0 : rest == "_Enabled" ? 1 : -1;
            }
            return;
        }
        if (section < 0 || s[0] == '#') return;
        const bool was_on = s[0] == '+' && s.size() > 1 && s[1] == '$';  // (as they said it once)
        if (was_on) s.erase(0, 1);
        if (s[0] == '$') {
            Code c;
            c.kind = (Kind)section, c.on = was_on, c.name = trimmed(s.substr(1));
            if (state) return said.push_back({c, state}), void();
            if (const size_t a = c.name.rfind('['); section == GECKO && a != c.name.npos && a && c.name.back() == ']') c.by = c.name.substr(a + 1, c.name.size() - a - 2), c.name = trimmed(c.name.substr(0, a));
            return to.push_back(c), void();
        }
        if (state || to.size() == first || to.back().kind != section) return;
        Code &c = to.back();
        if (s[0] == '*') c.notes += (c.notes.empty() ? "" : " ") + trimmed(s.substr(1));
        else if (section == PATCH) add_patch(c, s);
        else add_line(c, s);
    });
    for (const auto &[c, state] : said) for (Code &x : to) if (x.kind == c.kind && x.name == c.name) x.on = state > 0;
}
void read_list(const std::string &text, std::vector<Code> &to) {
    std::vector<std::string> block;
    const auto end = [&] {
        Code c;
        size_t k = 0;
        u32 w[2];
        for (; k < block.size() && !code_line(block[k], w); k++) if (!k) c.name = block[0]; else c.notes += (c.notes.empty() ? "" : " ") + block[k];
        if (k && k < block.size()) {  // (what has no lines of code is about the game)
            for (; k < block.size(); k++) if (code_line(block[k], w)) add_line(c, block[k]); else c.notes += (c.notes.empty() ? "" : " ") + block[k];
            if (const size_t a = c.name.rfind('['); a != c.name.npos && a && c.name.back() == ']') c.by = c.name.substr(a + 1, c.name.size() - a - 2), c.name = trimmed(c.name.substr(0, a));
            to.push_back(c);
        }
        block.clear();
    };
    lines(text, [&](std::string s) {
        if (s.empty()) return end();
        u32 w[2];
        if (s[0] == '*' && code_line(trimmed(s.substr(1)), w)) s = trimmed(s.substr(1));  // (the lines of one that's on, for some programs)
        block.push_back(s);
    });
    end();
}
void read_gct(const std::vector<u8> &d, const std::string &name, std::vector<Code> &to) {
    if (d.size() < 16 || be32(&d[0]) != 0x00D0C0DE || be32(&d[4]) != 0x00D0C0DE) return;
    Code c;
    c.name = name, c.notes = "All the codes of that file, together.";
    for (size_t k = 8; k + 8 <= d.size() && be32(&d[k]) != 0xF0000000; k += 8) c.words.insert(c.words.end(), {be32(&d[k]), be32(&d[k + 4])});
    if (!c.words.empty()) to.push_back(c);
}

std::string to_text(const Code &c) {
    std::string t = "$" + c.name + (c.by.empty() ? "" : " [" + c.by + "]") + "\n";
    char l[64];
    if (c.kind == PATCH) for (size_t k = 0; k + 4 <= c.words.size(); k += 4) {
        const u32 size = c.words[k + 1] & 7;
        snprintf(l, sizeof l, "0x%08X:%s:0x%0*X", c.words[k], size == 1 ? "byte" : size == 2 ? "word" : "dword", (int)size * 2, c.words[k + 2]), t += l;
        if (c.words[k + 1] & 8) snprintf(l, sizeof l, ":0x%0*X", (int)size * 2, c.words[k + 3]), t += l;
        t += "\n";
    } else for (size_t k = 0; k + 2 <= c.words.size(); k += 2) snprintf(l, sizeof l, "%08X %08X\n", c.words[k], c.words[k + 1]), t += l;
    if (!c.notes.empty()) t += "*" + c.notes + "\n";
    return t;
}
std::string with_choices(const std::string &text, const std::vector<Code> &all) {
    std::string t, others[3][2];  // (others: codes that are in some file that isn't here)
    int ours = -1;
    lines(text, [&](const std::string &s) {
        if (!s.empty() && s[0] == '[') {
            ours = -1;
            for (int k = 0; k < 3; k++) for (int e = 0; e < 2; e++) if (s == "[" + std::string(k_sections[k]) + (e ? "_Enabled]" : "_Disabled]")) ours = 2 * k + e;
        }
        if (ours < 0) t += s + "\n";
        else if (s.size() > 1 && s[0] == '$' && std::none_of(all.begin(), all.end(), [&](const Code &c) { return c.kind == ours / 2 && !s.compare(1, s.npos, c.name); })) others[ours / 2][ours & 1] += s + "\n";
    });
    while (t.size() > 1 && t.ends_with("\n\n")) t.pop_back();
    for (u32 k = 0; k < 3; k++) for (const bool on : {true, false}) {
        std::string names = others[k][on];
        for (const Code &c : all) if (c.kind == k && c.on == on && (on || c.usual)) names += "$" + c.name + "\n";
        if (!names.empty()) t += "[" + std::string(k_sections[k]) + (on ? "_Enabled" : "_Disabled") + "]\n" + names;
    }
    return t;
}

void Book::open(const std::string &home, const std::string &id, u32 revision) {
    all.clear(), changes++;
    const std::string folder = home + "/GameSettings/";
    file = folder + id + ".ini";
    std::vector<std::string> inis = {id.substr(0, 1), id.substr(0, 3), id};
    if (id.size() < 6) inis = {id};
    std::string t;
    const auto list = [&](const std::string &path) { if (read_file(path, t)) read_list(t, all); };
    for (const std::string &in : {home + "/codes/", folder}) {
        list(in + id + ".txt");
        if (read_file(in + id + ".gct", t)) read_gct({t.begin(), t.end()}, id + ".gct", all);
    }
    if (revision) inis.push_back(id + "r" + std::to_string(revision));
    // (which of the lists' are on is said in the .ini too: it's the last to be read)
    for (const std::string &n : inis) {
        const size_t before = all.size();
        const bool own = n.size() >= id.size();
        if (!own || n == id) for (Code &c : all) c.usual = c.on;
        if (read_file(folder + n + ".ini", t)) read_ini(t, all);
        if (!own) for (size_t k = before; k < all.size(); k++) all[k].usual = all[k].on;
    }
    for (Code &c : all) {
        if (c.words.empty() && c.wrong.empty()) c.wrong = "It has no lines.";
        c.about = (c.notes.empty() ? "" : c.notes + " ") + (c.by.empty() ? "" : "By " + c.by + ". ") + (c.kind == PATCH ? "A patch." : c.kind == REPLAY ? "An Action Replay code." : "A Gecko code.");
    }
    if (!all.empty()) LOG("[codes] %zu for %s, %zu of them on\n", all.size(), id.c_str(), (size_t)std::count_if(all.begin(), all.end(), [](const Code &c) { return c.on; }));
}
void Book::write() const {
    std::string t;
    read_file(file, t);
    mkdir(file.substr(0, file.rfind('/')).c_str(), 0777);
    const std::string now = with_choices(t, all), fresh = file + ".new";
    FILE *const f = fopen(fresh.c_str(), "wb");
    if (!f) return LOG("[codes] %s can't be written\n", fresh.c_str()), void();
    const bool whole = fwrite(now.data(), 1, now.size(), f) == now.size();
    if (fclose(f) || !whole) return remove(fresh.c_str()), void();
    remove(file.c_str()), rename(fresh.c_str(), file.c_str());
}
void Book::set(size_t k, bool on) { if (k < all.size() && all[k].on != on) all[k].on = on, changes++, write(); }
static std::string section_of(Kind k) { return "[" + std::string(k_sections[k]) + "]"; }
bool Book::keep(Code c) {
    std::string t;
    read_file(file, t);
    for (u32 n = 2; std::any_of(all.begin(), all.end(), [&](const Code &x) { return x.kind == c.kind && x.name == c.name; }); n++)
        c.name = c.name.substr(0, c.name.find(" (")) + " (" + std::to_string(n) + ")";
    // at the end of its section, or in a new one
    const std::string head = section_of(c.kind);
    const size_t at = t.compare(0, head.size(), head) ? t.find("\n" + head) : 0;
    if (at == t.npos) t += (t.empty() || t.back() == '\n' ? "" : "\n") + head + "\n" + to_text(c);
    else {
        size_t end = t.find("\n[", at + 1);
        if (end == t.npos) end = t.size(), t += t.back() == '\n' ? "" : "\n", end = t.size();
        else end++;
        t.insert(end, to_text(c));
    }
    mkdir(file.substr(0, file.rfind('/')).c_str(), 0777);
    FILE *const f = fopen(file.c_str(), "wb");
    if (!f) return false;
    const bool whole = fwrite(t.data(), 1, t.size(), f) == t.size();
    if (fclose(f) || !whole) return false;
    return c.on = true, c.about = "A Gecko code.", all.push_back(c), changes++, write(), true;
}
bool Book::drop(size_t k) {
    if (k >= all.size()) return false;
    std::string t, out;
    if (!read_file(file, t)) return false;
    const Code c = all[k];
    bool in = false, its = false, gone = false;
    lines(t, [&](const std::string &s) {
        if (!s.empty() && s[0] == '[') in = s == section_of(c.kind), its = false;
        else if (in && !s.empty() && s[0] == '$') its = s == "$" + c.name + (c.by.empty() ? "" : " [" + c.by + "]"), gone |= its;
        if (!its) out += s + "\n";
    });
    if (!gone) return false;
    FILE *const f = fopen(file.c_str(), "wb");
    if (!f) return false;
    fwrite(out.data(), 1, out.size(), f), fclose(f);
    return all.erase(all.begin() + k), changes++, write(), true;
}
}  // namespace codes
