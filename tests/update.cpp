// The program's own updates (net/update.h): what GitHub's list says, which version is newer, a file that comes in parts over a network that fails, and the file
// that's changed for another. For a build with -fsanitize=address,undefined.
// With an argument, "switch" or "switch2": from GitHub itself, by the curl there is, and that console's newest program is left in /tmp/update
#include <cstdarg>
#include <cstdlib>
#include <map>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/icon/cover.h"
#include "../src/net/json.h"
#include "../src/net/update.h"
#include "../src/places/digest.h"
#include "curl_net.h"

static bool g_loud;
void log_line(const char *f, ...) { if (!g_loud) return; va_list a; va_start(a, f), vprintf(f, a), va_end(a); }
static int tried, right;
#define IS(x) (tried++, (x) ? void(right++) : void(printf("line %d: not %s\n", __LINE__, #x)))

// A server with a file of a release's in another place, which fails as it's told to
struct Pretend final : icon::Net {
    std::string list, zip;
    int fails = 0, every = 0, asked = 0, good_for = 1000;  // every: one of so many fails; good_for: how often the other place answers before it has to be asked for again
    bool whole = false;
    int left = 0;
    int get(const std::string &host, const std::string &path, std::string &body, std::string &why) override {
        const u64 a = from, b = up_to;
        from = up_to = 0, asked++;
        if (fails && fails--) return why = "the network is gone", 0;
        if (every && asked % every == 0) return why = "it stopped coming", 0;
        if (host == "api.github.com") return body = list, 200;
        if (host == "github.com") return moved = "https://elsewhere.example/file?pass=AbC%2F", left = good_for, body.clear(), 302;
        if (host != "elsewhere.example" || path != "/file?pass=AbC%2F") return body = "?", 404;
        if (left-- <= 0) return body = "expired", 403;
        if (whole) return body = zip, 200;
        return body = zip.substr(a, b - a), 206;
    }
};
static std::string hex(const std::string &v) {
    std::string t;
    for (const u8 b : digest::sha256((const u8 *)v.data(), v.size())) { char c[3]; snprintf(c, 3, "%02x", b), t += c; }
    return t;
}
static std::string text_of(const std::string &p) {
    std::string t;
    if (FILE *f = fopen(p.c_str(), "rb")) { for (int c; (c = fgetc(f)) != EOF;) t += (char)c; fclose(f); }
    return t;
}
static void write(const std::string &p, const std::string &t) { FILE *f = fopen(p.c_str(), "wb"); fwrite(t.data(), 1, t.size(), f), fclose(f); }
static u32 crc(const std::string &v) {
    u32 c = ~0u;
    for (const char b : v) { c ^= (u8)b; for (int j = 0; j < 8; j++) c = c & 1 ? 0xEDB88320 ^ c >> 1 : c >> 1; }
    return ~c;
}
static void p16(std::string &t, u32 v) { t += (char)v, t += (char)(v >> 8); }
static void p32(std::string &t, u32 v) { p16(t, v), p16(t, v >> 16); }
static std::string zip_of(const std::map<std::string, std::string> &files, bool wrong = false) {
    std::string t, list;
    for (const auto &[name, v] : files) {
        const u32 at = (u32)t.size();
        const auto same = [&](std::string &to) { p16(to, 0), p16(to, 0), p16(to, 0), p32(to, crc(v) ^ wrong), p32(to, (u32)v.size()), p32(to, (u32)v.size()), p16(to, (u32)name.size()), p16(to, 0); };
        p32(t, 0x04034B50), p16(t, 20), p16(t, 0), same(t), t += name, t += v;
        p32(list, 0x02014B50), p16(list, 20), p16(list, 20), p16(list, 0), same(list), p16(list, 0), p16(list, 0), p16(list, 0), p32(list, 0), p32(list, at), list += name;
    }
    const u32 at = (u32)t.size();
    t += list, p32(t, 0x06054B50), p16(t, 0), p16(t, 0), p16(t, (u32)files.size()), p16(t, (u32)files.size()), p32(t, (u32)list.size()), p32(t, at), p16(t, 0);
    return t;
}
static std::string program_of(size_t n, u32 seed) {
    std::string t(n, 0);
    for (char &c : t) seed = seed * 1103515245 + 12345, c = (char)(seed >> 16);
    memcpy(&t[0x10], "NRO0", 4);
    const u32 size = (u32)n - 100;
    return memcpy(&t[0x18], &size, 4), t;
}
static std::string release(const std::string &tag, bool early, const std::string &file, const std::string &zip, const std::string &sum, const std::string &more = "") {
    return "{\"tag_name\": \"" + tag + "\", \"name\": \"One \\u00e9 \\ud83d\\udc0b\", \"draft\": false, \"prerelease\": " + (early ? "true" : "false") + ", \"published_at\": \"2027-01-02T10:00:00Z\", \"body\": \"# New\\r\\n- a \\\"thing\\\"\", " +
           "\"author\": {\"login\": \"x\", \"ids\": [1, -2.5e3, null, {}, []]}, \"assets\": [" + more + "{\"name\": \"" + file + "\", \"size\": " + std::to_string(zip.size()) + ", \"digest\": " +
           (sum.empty() ? "null" : "\"sha256:" + sum + "\"") + ", \"browser_download_url\": \"https://github.com/o/r/releases/download/" + tag + "/" + file + "\"}]}";
}

static int from_github(const std::string &console) {
    g_loud = true;
    CurlNet net;
    std::vector<update::Release> all;
    std::string why;
    mkdir("/tmp/update", 0777), update::folder = "/tmp/update";
    if (!update::look(net, console, all, why)) return printf("%s\n", why.c_str()), 1;
    for (const auto &r : all) printf("%s | %s | %s | %s | %llu | %s | %s%s\n%s\n", r.version.c_str(), r.title.c_str(), r.day.c_str(), r.early ? "early" : "whole", (unsigned long long)r.size, r.sum.c_str(), r.host.c_str(), r.path.c_str(), r.notes.substr(0, 300).c_str());
    std::atomic<u64> have = 0;
    std::vector<u8> program;
    if (!update::bring(net, all[0], have, program, why)) return printf("%s\n", why.c_str()), 1;
    return write("/tmp/update/" + console + ".nro", std::string(program.begin(), program.end())), 0;
}

int main(int argc, char **argv) {
    if (argc > 1) return from_github(argv[1]);
    using namespace update;
    std::string why;

    IS(compare("0.1.4", "0.1.4") == 0), IS(compare("0.1.5", "0.1.4") > 0), IS(compare("0.1.10", "0.1.9") > 0), IS(compare("0.1.9", "0.1.10") < 0), IS(compare("1.0", "0.9.9") > 0);
    IS(compare("0.1.4", "0.1.4-rc2") > 0), IS(compare("0.1.4-rc2", "0.1.4") < 0), IS(compare("0.1.4-rc10", "0.1.4-rc2") > 0), IS(compare("0.1.4.1", "0.1.4") > 0), IS(compare("0.2", "0.1.9") > 0);
    IS(compare("0.1.4.1", "0.1.4-rc1") > 0), IS(compare("0.1.5-rc1", "0.1.4") > 0), IS(compare("", "0.1") < 0);
    std::string host, path;
    IS(split("https://a.b/c?d=e", host, path) && host == "a.b" && path == "/c?d=e"), IS(split("https://a.b", host, path) && path == "/"), IS(!split("http://a.b/c", host, path)), IS(!split("https://u@a.b/", host, path)), IS(!split("https:///x", host, path));

    IS(Json::read("").kind == Json::NOTHING), IS(Json::read("{\"a\": [1, 2, {\"b\": true}]}")["a"].list.size() == 3), IS(Json::read("[1,]").kind == Json::NOTHING), IS(Json::read("[1 2]").kind == Json::NOTHING), IS(Json::read("{\"a\"}").kind == Json::NOTHING);
    IS(Json::read("[\"\\u00e9\\n\\\\\"]").list[0].text == "\u00e9\n\\"), IS(Json::read("[\"\\ud83d\\udc0b\"]").list[0].text == "\U0001F40B"), IS(Json::read("[\"\\ud83d\"]").kind == Json::NOTHING), IS(Json::read("[1] x").kind == Json::NOTHING);
    IS(Json::read(std::string(100000, '[')).kind == Json::NOTHING), IS(Json::read("[" + Json::quoted("a\"b\\c\n\t\x01 \u00e9") + "]").list[0].text == "a\"b\\c\n\t\x01 \u00e9");

    const std::string program = program_of(3 << 20 | 12345, 7), zip = zip_of({{"README.txt", "hello"}, {"switch/cachalote/cachalote.nro", program}, {"switch/other.nro", program_of(9000, 2)}}), sum = hex(zip);
    const std::string json = "[" + release("v0.1.2", false, "cachalote-0.1.2-switch.zip", zip, sum) + "," + release("v0.1.10", true, "cachalote-0.1.10-switch.zip", zip, sum, "{\"name\": \"cachalote-0.1.10-switch2.zip\", \"size\": 5, \"digest\": null, \"browser_download_url\": \"https://github.com/two\"}, ") +
                             "," + release("v0.1.3", false, "cachalote-0.1.3-windows.zip", zip, sum) + "]";
    std::vector<Release> all = read(json, "switch");
    IS(all.size() == 2 && all[0].version == "0.1.10" && all[1].version == "0.1.2"), IS(all[0].early && !all[1].early && all[0].day == "2027-01-02"), IS(all[0].title == "One \u00e9 \U0001F40B" && all[0].notes == "# New\r\n- a \"thing\"");
    IS(all[0].size == zip.size() && all[0].sum == sum && all[0].host == "github.com" && all[0].path == "/o/r/releases/download/v0.1.10/cachalote-0.1.10-switch.zip");
    IS(read(json, "switch2").size() == 1 && read(json, "switch2")[0].path == "/two" && read(json, "switch2")[0].sum.empty()), IS(read("{\"message\": \"no\"}", "switch").empty()), IS(read(json.substr(0, json.size() / 2), "switch").empty());
    for (size_t k = 0; k < json.size(); k += 7) { std::string t = json; t[k] ^= 0x15, read(t, "switch"); }

    Ways w;
    IS(w.news(all, "0.1.4") == &all[0]), IS(!w.news(all, "0.1.10")), IS(!w.news(all, "0.2")), w.early = false, IS(!w.news(all, "0.1.4")), IS(w.news(all, "0.1.1") == &all[1]), w.early = true, w.passed = "0.1.10", IS(!w.news(all, "0.1.4"));
    const std::string at = "/tmp/updatetest";
    mkdir(at.c_str(), 0777), mkdir((at + "/kept").c_str(), 0777);
    remove((at + "/kept/log.txt").c_str()), remove((at + "/kept/settings.txt").c_str()), remove((at + "/kept/before.nro").c_str()), remove((at + "/kept/before.txt").c_str());
    folder = at + "/kept";
    w.by_itself = false, w.looked = 1798831001, w.later = 5, w.save(folder);
    Ways r;
    r.load(folder), IS(!r.by_itself && r.early && r.passed == "0.1.10" && r.looked == 1798831001 && r.later == 5), w = {}, w.load(at + "/none"), IS(w.by_itself && w.early && w.passed.empty());

    std::atomic<u64> have = 0;
    std::vector<u8> got;
    const auto same = [&] { return std::string(got.begin(), got.end()) == program; };
    { Pretend n; n.list = json; all.clear(); IS(look(n, "switch", all, why) && all.size() == 2); n.fails = 1; IS(look(n, "switch", all, why)); n.fails = 9; IS(!look(n, "switch", all, why) && why == "the network is gone"); IS(!look(*std::make_unique<Pretend>(), "switch", all, why)); }
    all = read(json, "switch");
    { Pretend n; n.zip = zip; IS(bring(n, all[0], have, got, why) && same() && have == zip.size()); IS(n.asked == 5); }
    { Pretend n; n.zip = zip, n.every = 3; IS(bring(n, all[0], have, got, why) && same()); }
    { Pretend n; n.zip = zip, n.good_for = 2; IS(bring(n, all[0], have, got, why) && same()); }
    { Pretend n; n.zip = zip, n.whole = true; IS(bring(n, all[0], have, got, why) && same()); }
    { Pretend n; n.zip = zip, n.zip[500] ^= 1; IS(!bring(n, all[0], have, got, why) && why.find("published") != why.npos); }
    { Pretend n; n.zip = zip.substr(0, zip.size() - 1), n.every = 0; Release s = all[0]; s.size = 999999999; IS(!bring(n, s, have, got, why)); }
    { Pretend n; n.stopped = true; IS(!bring(n, all[0], have, got, why) && why == "stopped"); }

    const auto in = [&](const std::string &z) { return program_in(std::vector<u8>(z.begin(), z.end()), got, why); };
    IS(in(zip) && same()), IS(!in(zip_of({{"switch/cachalote/cachalote.nro", program}}, true))), IS(!in(zip_of({{"switch/other.nro", program}}))), IS(!in(zip_of({{"a/cachalote.nro", std::string(5000, 'x')}}))), IS(!in("")), IS(!in(zip.substr(0, 1000)));
    const std::string little = zip_of({{"a/cachalote.nro", program_of(5000, 3)}});
    for (size_t k = 0; k < little.size(); k++) { std::string z = little; z[k] ^= 0x55, in(z); }
    for (size_t k = 0; k < little.size(); k += 3) in(little.substr(0, k));

    const std::string self = at + "/me.nro";
    write(self, "the old one");
    IS(before(folder).empty()), in(zip);
    IS(put(self, folder, got, "0.1.4", why) && text_of(self) == program && text_of(folder + "/before.nro") == "the old one" && before(folder) == "0.1.4"), IS(access((self + ".new").c_str(), F_OK));
    IS(put_back(self, folder, "0.1.10", why) && text_of(self) == "the old one" && text_of(folder + "/before.nro") == program && before(folder) == "0.1.10");
    IS(put(self, folder, got, "0.1.4", why) && before(folder) == "0.1.4");
    remove((folder + "/before.nro").c_str()), IS(!put_back(self, folder, "x", why) && text_of(self) == program);
    IS(!put(at + "/none/me.nro", folder, got, "x", why)), IS(!put(at + "/gone.nro", folder, got, "x", why) && access((at + "/gone.nro").c_str(), F_OK) && access((at + "/gone.nro.new").c_str(), F_OK));
    IS(text_of(folder + "/log.txt").find("all of it came") != std::string::npos);
    return printf("update: %d of %d\n", right, tried), right != tried;
}
