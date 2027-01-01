#include "cover.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace icon {
static bool picture(const std::string &f) { return !f.rfind("\x89PNG", 0) || !f.rfind("\xff\xd8\xff", 0); }

int find_covers(const std::string &code, bool cafe, Net &net, const std::function<void(Cover &&)> &found, std::string &why) {
    static constexpr struct { char region; const char *folders; } k_regions[] = {{'E', "US"}, {'J', "JA"}, {'K', "KO"}, {'Q', "KO"}, {'T', "KO"}, {'W', "ZH"}, {'R', "RU,EN"}, {'D', "DE,EN"},
        {'F', "FR,EN"}, {'S', "ES,EN"}, {'I', "IT,EN"}, {'H', "NL,EN"}, {'U', "AU,EN"}, {'A', "US,EN,JA"}};
    static constexpr struct { const char *folder, *name; } k_languages[] = {{"US", "American"}, {"EN", "English"}, {"FR", "French"}, {"DE", "German"}, {"ES", "Spanish"}, {"IT", "Italian"},
        {"NL", "Dutch"}, {"PT", "Portuguese"}, {"RU", "Russian"}, {"AU", "Australian"}, {"JA", "Japanese"}, {"KO", "Korean"}, {"ZH", "Chinese"}, {"other", "other"}};
    if (code.size() != 6) return 0;
    std::string folders = "EN,FR,DE,ES,IT,NL,PT,RU,AU";  // (Europe's: P, X, Y, Z...)
    for (const auto &r : k_regions) if (r.region == code[3]) folders = r.folders;
    folders += ",other";
    std::vector<std::string> had;
    bool lost = false, first = true;  // lost: the net is gone, or the player is
    // (a Wii U's papers are JPEGs, and there's one of the front alone that's large enough)
    const char *const large = cafe ? "coverHQ" : "coverfull", *const paper = cafe ? ".jpg" : ".png";
    const auto take = [&](const char *kind, const std::string &folder, const std::string &what, const char *end) {
        std::string file;
        if (lost || net.stopped) return lost = true, false;
        const int says = net.get(k_gametdb, std::string(cafe ? "/wiiu/" : "/wii/") + kind + "/" + folder + "/" + code + end, file, why);
        if (!says) return lost = true, false;
        if (says != 200 || !picture(file)) return false;
        // (many languages have the very same)
        if (std::find(had.begin(), had.end(), file) == had.end()) had.push_back(file), found({what, std::move(file), !cafe && kind == large});
        return true;
    };
    for (size_t at = 0; at < folders.size() && !lost;) {
        const size_t e = std::min(folders.find(',', at), folders.size());
        const std::string folder = folders.substr(at, e - at);
        std::string language;
        for (const auto &l : k_languages) if (folder == l.folder) language = std::string(" (") + l.name + ")";
        at = e + 1;
        if (!take(large, folder, "Its cover" + language, paper) && !take("cover", folder, "Its cover" + language, paper)) continue;
        if (std::exchange(first, false)) take("cover3D", folder, "Its box" + language, ".png"), take("disc", folder, "Its disc" + language, ".png");
    }
    return (int)had.size();
}

int find_covers_64(const std::string &file, const std::string &code, Net &net, const std::function<void(Cover &&)> &found, std::string &why) {
    static constexpr struct { const char *folder, *what; } k_kinds[] = {{"Named_Boxarts", "Its box"}, {"Named_Titles", "Its title"}, {"Named_Snaps", "A moment of it"}};
    const auto in_url = [](const std::string &s) {
        std::string r;
        for (const unsigned char c : s) {
            char b[4];
            if (isalnum(c) || strchr("-_.()", c)) r += (char)c;
            else snprintf(b, sizeof b, "%%%02X", c), r += b;
        }
        return r;
    };
    int n = 0;
    bool lost = false;
    const auto take = [&](const std::string &name, const char *folder, const char *what) {
        std::string is = name;
        for (char &c : is) if (strchr("&*/:`<>?\\|\"", c)) c = '_';
        is += ".png";
        for (int again = 0; again < 3; again++) {
            std::string got;
            if (lost || net.stopped) return lost = true, false;
            const int says = net.get(k_github_raw, std::string("/libretro-thumbnails/Nintendo_-_Nintendo_64/master/") + folder + "/" + in_url(is), got, why);
            if (!says) return lost = true, false;
            if (says != 200) return false;
            if (picture(got)) return n++, found({what, std::move(got)}), true;
            // (one that is another's says only its name)
            if (got.size() > 250 || got.size() < 5 || got.substr(got.size() - 4) != ".png" || got.find('/') != got.npos) return false;
            is = got;
        }
        return false;
    };
    std::string name = file.substr(0, file.rfind('.'));
    if (!take(name, k_kinds[0].folder, k_kinds[0].what) && !lost && code.size() == 4) {
        std::string list;
        if (net.get(k_github_raw, "/libretro/libretro-database/master/metadat/no-intro/Nintendo%20-%20Nintendo%2064.dat", list, why) != 200) return n;
        for (size_t at = 0; (at = list.find("\tserial \"" + code + "\"", at)) != list.npos; at++) {
            const size_t from = list.rfind("\tname \"", at);
            if (from == list.npos) break;
            name = list.substr(from + 7, list.find('"', from + 7) - from - 7);
            if (take(name, k_kinds[0].folder, k_kinds[0].what) || lost) break;
        }
    }
    for (int k = 1; k < 3; k++) take(name, k_kinds[k].folder, k_kinds[k].what);
    return n;
}

void HttpAnswer::take(const char *p, size_t n) {
    if (done || bad) return;
    raw.append(p, n);
    if (!head) {
        const size_t end = raw.find("\r\n\r\n");
        if (end == raw.npos) return void(bad = raw.size() > 64 << 10);
        std::string h = raw.substr(0, end + 2);
        const std::string whole = h;
        if (h.rfind("HTTP/1.", 0)) return void(bad = true);
        const int says = atoi(h.c_str() + std::min(h.find(' '), h.size()));
        if (says / 100 == 1) return raw.erase(0, end + 4), take("", 0);  // (more to come)
        status = says, head = true, at = end + 4;
        for (char &c : h) c = (char)tolower((unsigned char)c);
        const auto field = [&](const char *name, const std::string &in) {
            const size_t a = h.find(std::string("\r\n") + name + ":");
            if (a == h.npos) return std::string();
            const size_t b = h.find_first_not_of(' ', a + strlen(name) + 3);
            return in.substr(b, h.find("\r\n", b) - b);
        };
        chunks = field("transfer-encoding", h) == "chunked", keep = field("connection", h) != "close", moved = field("location", whole);
        const std::string length = field("content-length", h);
        sized = !chunks && (!length.empty() || status == 204 || status == 304), size = strtoul(length.c_str(), nullptr, 10);
        if (size > 32u << 20) return void(bad = true);
    }
    if (sized && raw.size() - at >= size) return body.assign(raw, at, size), finish();
    while (chunks) {
        const size_t line = raw.find("\r\n", at);
        if (line == raw.npos) return;
        const size_t part = strtoul(raw.c_str() + at, nullptr, 16);
        if (part > 32u << 20 || body.size() > 32u << 20) return void(bad = true);
        if (raw.size() < line + 2 + part + 2) return;
        if (!part) return finish();
        body.append(raw, line + 2, part), at = line + 2 + part + 2;
    }
    if (raw.size() > 34u << 20) bad = true;
}
void HttpAnswer::closed() {
    if (done || bad) return;
    keep = false;
    if (head && !sized && !chunks) body.assign(raw, at, raw.npos), finish();
    else bad = true;
}
void HttpAnswer::finish() {
    done = true, raw = std::string();
}

}  // namespace icon
