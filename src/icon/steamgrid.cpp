#include <set>
#include "steamgrid.h"
#include "../net/json.h"
#include <algorithm>
#include <cstdio>
#include <cerrno>

namespace icon {
static bool valid(const std::string &s) {
    return !s.empty() && s.size() <= 100 && s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == s.npos;
}
std::string steamgrid_key(const std::string &home) {
    FILE *f = fopen((home + "/steamgriddb.key").c_str(), "rb");
    if (!f) return {};
    char buf[128];
    std::string s(buf, fread(buf, 1, sizeof buf, f));
    fclose(f);
    s.erase(s.find_last_not_of(" \t\r\n") + 1);
    return valid(s) ? s : std::string();
}

// Some SD filesystems cannot rename over an existing file.
bool save_art(const std::string &path, const void *data, size_t bytes) {
    const auto tmp = path + ".tmp", old = path + ".bak";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, bytes, f) == bytes;
    ok = fclose(f) == 0 && ok;
    if (ok && !rename(tmp.c_str(), path.c_str())) return true;
    if (ok && errno == EEXIST && !rename(path.c_str(), old.c_str())) {
        if (!rename(tmp.c_str(), path.c_str())) {
            remove(old.c_str());
            return true;
        }
        rename(old.c_str(), path.c_str());
    }
    remove(tmp.c_str());
    return false;
}
bool steamgrid_save_key(const std::string &home, const std::string &key) {
    const auto path = home + "/steamgriddb.key";
    if (key.empty()) return !remove(path.c_str()) || errno == ENOENT;
    return valid(key) && save_art(path, key.data(), key.size());
}

static bool api(Net &net, const std::string &key, const std::string &path, Json &j, std::string &why) {
    if (!valid(key)) return why = "Check your SteamGridDB API key.", false;
    std::string body;
    net.pass = "Bearer " + key;
    int status = net.get("www.steamgriddb.com", "/api/v2/" + path, body, why);
    net.pass.clear();
    if (!status) return false;
    if (status == 401 || status == 403) return why = "Access denied. Check your API key.", false;
    if (status == 429) return why = "Request limit reached. Try again later.", false;
    if (status != 200) return why = "SteamGridDB HTTP " + std::to_string(status), false;
    j = Json::read(body);
    if (!j["success"].is() || j["data"].kind != Json::LIST) return why = "Invalid SteamGridDB response.", false;
    return true;
}
bool matches(Net &net, const std::string &key, const std::string &title, std::vector<Match> &out, std::string &why) {
    out.clear();
    std::string path = "search/autocomplete/";
    for (unsigned char ch : title) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-') path += char(ch);
        else {
            char hex[4];
            snprintf(hex, sizeof hex, "%%%02X", unsigned(ch));
            path += hex;
        }
    }
    Json j;
    if (!api(net, key, path, j, why)) return false;
    for (const auto &g : j["data"].list)
        if (g["id"].number()) out.push_back({g["id"].number(), g["name"].text});
    return true;
}
bool gallery(Net &net, const std::string &key, u64 id, Category kind, std::vector<Artwork> &out, std::string &why) {
    out.clear();
    static constexpr const char *paths[] = {"grids","icons","heroes","logos"};
    const auto path = std::string(paths[kind]) + "/game/" + std::to_string(id) + "?types=static&nsfw=false&humor=false&page=";
    std::set<std::string> seen;
    size_t read = 0;
    for (unsigned page = 0; !net.stopped; ++page) {
        Json j;
        if (!api(net, key, path + std::to_string(page), j, why)) return false;
        const auto before = seen.size();
        for (const auto &a : j["data"].list) {
            ++read;
            const auto &mime = a["mime"].text;
            const auto &url = a["url"].text;
            if (url.empty() || !seen.insert(url).second || a["nsfw"].is() || a["humor"].is()) continue;
            if (!mime.empty() && mime != "image/png" && mime != "image/jpeg") continue;
            out.push_back({url, a["thumb"].text, a["width"].number() > a["height"].number()});
        }
        if (seen.size() == before || read >= j["total"].number()) break;
    }
    if (kind == Grids) std::stable_partition(out.begin(), out.end(), [](const Artwork &a) { return a.wide; });
    return true;
}
bool image_file(Net &net, std::string url, std::string &file, std::string &why) {
    net.pass.clear();
    for (int i = 0; i < 3 && !net.stopped; ++i) {
        const auto pos = url.find('/', 8);
        if (!url.starts_with("https://") || pos == url.npos ||
            std::any_of(url.begin(), url.end(), [](unsigned char ch) { return ch <= 32 || ch == 127; })) break;
        const auto host = url.substr(8, pos - 8);
        if (host != "cdn.steamgriddb.com" && host != "cdn2.steamgriddb.com" && host != "cdn1.steamgriddb.com") break;
        file.clear();
        net.moved.clear();
        int status = net.get(host, url.substr(pos), file, why);
        if (!status) return false;
        if (status == 200) return true;
        if (status < 300 || status >= 400 || net.moved.empty()) return why = "Image HTTP " + std::to_string(status), false;
        url = net.moved;
    }
    return why = "Unsupported SteamGridDB image URL.", false;
}
}
