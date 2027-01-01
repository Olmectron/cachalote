#include "report.h"

#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include "../icon/cover.h"
#include "../version.h"
#include "json.h"

namespace report {
const char k_app[] = "";
namespace {
constexpr char k_page[] = "/Olmectron/cachalote/issues", k_untold[] = "/logs/untold.txt", k_game[] = "the game";
constexpr u32 KEPT = 5, A_DAY = 3;

std::string text_of(const std::string &path, size_t most = 8 << 20) {
    std::string t;
    if (FILE *f = fopen(path.c_str(), "rb")) {
        fseek(f, 0, SEEK_END);
        const size_t n = (size_t)std::max(0l, ftell(f)), some = std::min(n, most);
        fseek(f, (long)(n - some), SEEK_SET), t.resize(some), t.resize(fread(t.data(), 1, some, f)), fclose(f);
    }
    return t;
}
template <class F> void each_line(const std::string &t, F f) {
    for (size_t p = 0; p < t.size();) {
        const size_t e = std::min(t.find('\n', p), t.size());
        f(t.substr(p, e - p)), p = e + 1;
    }
}
bool starts(const std::string &s, const char *w) { return !s.rfind(w, 0); }
std::string percent(const std::string &s) {
    std::string to;
    for (const char c : s) {
        if (isalnum((u8)c) || strchr("-_.~", c)) to += c;
        else if (c == ' ') to += '+';
        else { char b[4]; snprintf(b, sizeof b, "%%%02X", (u8)c), to += b; }
    }
    return to;
}
std::string for_html(const std::string &s) {
    std::string to;
    for (const char c : s) c == '<' ? to += "&lt;" : c == '>' ? to += "&gt;" : c == '&' ? to += "&amp;" : c == '"' ? to += "&quot;" : to += c;
    return to;
}
// What matters in a line that says how it failed
bool tells(const std::string &l) { return starts(l, "[fault]") || starts(l, "[end]") || starts(l, "[lost]") || starts(l, "[stuck]") || starts(l, "[game]") || l.find("stopped by itself") != l.npos; }
std::string body(const std::string &text) { return "```\n" + text + "\n```\n"; }
}  // namespace

End end_of(const std::string &log) {
    End e;
    each_line(log, [&](const std::string &l) {
        if (starts(l, "[game] ")) e.game = l.substr(7, l.find("; ") == l.npos ? l.npos : l.find("; ") - 7);
        if (e.failed) return;
        if (starts(l, "[fault] kind ")) {  // (an address in the program's own file is the same in every console; one in a game's code is that game's)
            const size_t a = l.find("(program +"), b = l.find(", made code +");
            const std::string in = a == l.npos ? "" : l.substr(a + 10, l.find(',', a) - a - 10), made = b == l.npos ? "" : l.substr(b + 13, l.find(')', b) - b - 13);
            const u64 at = strtoull(in.c_str(), nullptr, 16), code = strtoull(made.c_str(), nullptr, 16);
            char w[64];
            if (at < 0x4000000) snprintf(w, sizeof w, "program +%llx", (unsigned long long)at);
            else if (code < 0x8000000) snprintf(w, sizeof w, "made code +%llx", (unsigned long long)code);
            else snprintf(w, sizeof w, "elsewhere");
            e.failed = true, e.what = "it stopped", e.where = w;
        } else if (starts(l, "[end] field ")) {  // (the Wii U's part says it always: why, if it wasn't who plays)
            size_t a = l.find(", left "), n = 7;
            if (a == l.npos) a = l.find(", the program ended "), n = 20;
            if (a != l.npos && a + n < l.size()) e.failed = true, e.what = "it ended", e.where = l.substr(a + n, 80);
        } else if (starts(l, "[end] ")) e.failed = true, e.what = "it ended", e.where = l.substr(6, l.find(',') == l.npos ? l.npos : l.find(',') - 6);
        else if (l.find("The game stopped by itself") != l.npos) e.failed = true, e.what = "the game stopped by itself", e.where = k_game;
    });
    return e;
}

std::string clean(const std::string &log) {
    std::string to;
    to.reserve(log.size());
    each_line(log, [&](std::string l) {
        // (a place of the network has the name its owner gave it: only how it went)
        if (starts(l, "[places] ")) { const size_t a = l.rfind(": "); l = "[places] (one)" + (a == l.npos ? "" : l.substr(a)); }
        // an address of a network: four numbers with dots
        for (size_t k = 0; k < l.size(); k++) {
            if (!isdigit((u8)l[k]) || (k && (isalnum((u8)l[k - 1]) || l[k - 1] == '.'))) continue;
            size_t p = k;
            int n = 0;
            for (; n < 4; n++) {
                const size_t a = p;
                while (p < l.size() && isdigit((u8)l[p])) p++;
                if (p == a || p - a > 3) break;
                if (n < 3) { if (p < l.size() && l[p] == '.') p++; else break; }
            }
            if (n == 4 && (p == l.size() || (l[p] != '.' && !isalnum((u8)l[p])))) l.replace(k, p - k, "(address)"), k += 8;
        }
        // where a file is, but for its name: what's under the program's own folder is the same for all
        for (const char *const w : {"sdmc:/", "usb:/", "net:/", "pc:/", "ums0:/"}) for (size_t at = 0; (at = l.find(w, at)) != l.npos;) {
            size_t e = at + strlen(w);
            if (!l.compare(at, 15, "sdmc:/cachalote")) { at = e; continue; }
            // (names have spaces: the last slash before something that can't be in one)
            const size_t stop = std::min(l.find_first_of("\"<>|*?\t", e), l.size()), next = std::min(l.find(": ", e), stop), slash = l.rfind('/', next ? next - 1 : 0);
            if (slash != l.npos && slash >= e) l.replace(e, slash - e, "...");
            at = e;
        }
        if (const size_t u = l.find(":/Users/"); u != l.npos) if (const size_t a = l.find('/', u + 8); a != l.npos) l.replace(u + 8, a - u - 8, "...");
        to += l + "\n";
    });
    return to;
}

std::string shorter(const std::string &log, size_t most) {
    if (log.size() <= most) return log;
    std::vector<std::string> all;
    each_line(log, [&](const std::string &l) { all.push_back(l); });
    std::vector<bool> in(all.size());
    size_t used = 8;
    const auto take = [&](size_t k) { if (in[k]) return true; if (used + all[k].size() + 1 > most) return false; return in[k] = true, used += all[k].size() + 1, true; };
    if (!all.empty()) take(0);
    for (size_t k = 0; k < all.size(); k++) if (tells(all[k])) take(k);
    for (size_t k = 1; k < std::min<size_t>(all.size(), 12) && used < most / 3; k++) take(k);
    for (size_t k = all.size(); k-- > 0;) if (!take(k)) break;
    std::string to;
    bool gap = false;
    for (size_t k = 0; k < all.size(); k++) {
        if (in[k]) to += all[k] + "\n", gap = false;
        else if (!std::exchange(gap, true)) to += "...\n";
    }
    return to;
}
std::string title(const End &e) {
    std::string t = e.failed ? "[log] " + (e.game.empty() ? "" : e.game + ": ") + e.what + (e.where == "the game" ? "" : " (" + e.where + ")") : "[log] " + (e.game.empty() ? std::string("Cachalote") : e.game);
    return t;
}
std::string address(const std::string &log, size_t most) {
    const std::string before = std::string("https://github.com") + k_page + "/new?title=" + percent(title(end_of(log))) + "&body=";
    for (size_t n = std::min<size_t>(log.size(), most); n > 100; n -= std::max<size_t>(n / 12, 1)) if (std::string a = before + percent("What happened, in your words: \n\n" + body(shorter(log, n))); a.size() <= most) return a;
    return before;
}
std::string page(const std::string &log) {
    const std::string text = for_html(log);
    return "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Cachalote's log</title><style>body{font:17px sans-serif;max-width:50em;margin:1em auto;padding:0 1em;"
           "background:#10161c;color:#e8eef2}a.b,button{display:block;margin:.6em 0;padding:.8em;border:0;border-radius:.5em;background:#2c7da0;color:#fff;text-align:center;text-decoration:none;font:inherit;width:100%;box-sizing:border-box}"
           "textarea{width:100%;height:22em;box-sizing:border-box;background:#0a0e12;color:#b8c8d0;font:12px monospace}</style></head><body><h2>Cachalote's log</h2><p>" + for_html(title(end_of(log)).substr(6)) + "</p>"
           "<a class=\"b\" href=\"cachalote-log.txt\" download>Keep the whole log</a><button onclick=\"var t=document.getElementById('t');t.focus();t.select();t.setSelectionRange(0,9999999);document.execCommand('copy');this.textContent='Copied'\">Copy it</button>"
           "<a class=\"b\" href=\"" + for_html(address(log, 6000)) + "\">Tell of it at GitHub</a><p>GitHub asks for an account there. Nothing is sent until you press its button: you see it first, and can add what happened and the whole log, "
           "as a file. What's told there can be read by anybody.</p><textarea id=\"t\" readonly>" + text + "</textarea></body></html>";
}

void Ways::load(const std::string &folder) {
    each_line(text_of(folder + "/settings.txt"), [&](const std::string &l) {
        const int v = atoi(l.c_str() + std::min(l.find('=') + 1, l.size()));
        if (starts(l, "keep=") && v >= NEVER && v <= ALWAYS) keep = (Keep)v;
        if (starts(l, "tell=") && v >= NO && v <= SEND) tell = (Tell)v;
    });
    if (tell == SEND && !k_app[0]) tell = ASK;
}
void Ways::save(const std::string &folder) const { if (FILE *f = fopen((folder + "/settings.txt").c_str(), "w")) fprintf(f, "keep=%d\ntell=%d\n", keep, tell), fclose(f); }

std::vector<std::string> kept(const std::string &home) {
    std::vector<std::pair<s64, std::string>> v;
    const std::string folder = home + "/logs";
    if (DIR *d = opendir(folder.c_str())) {
        while (dirent *e = readdir(d)) {
            const std::string n = e->d_name;
            struct stat s;
            if (n.size() > 4 && !strcasecmp(n.c_str() + n.size() - 4, ".txt") && starts(n, "kept-") && !stat((folder + "/" + n).c_str(), &s)) v.push_back({atoll(n.c_str() + 5), folder + "/" + n});
        }
        closedir(d);
    }
    std::sort(v.rbegin(), v.rend());
    std::vector<std::string> to;
    for (auto &[k, p] : v) to.push_back(std::move(p));
    return to;
}
std::string keep_failed(const std::string &home, const std::string &text) {
    const std::string at = keep_this(home, text);
    if (FILE *f = at.empty() ? nullptr : fopen((home + k_untold).c_str(), "w")) fprintf(f, "%s\n", at.c_str()), fclose(f);
    return at;
}
void after(const std::string &home) {
    const std::string ours = home + "/log-1.txt", cafe = home + "/wiiu/log.txt";
    for (const std::string &p : {ours, cafe}) {
        const End e = end_of(text_of(p, 64 << 10));  // (a log may be megabytes, and this is at each start)
        if (!e.failed || (p == ours && e.where == k_game)) continue;  // (when it was the game, the program went on, and kept it)
        keep_failed(home, text_of(p));
        if (p == cafe) { const std::string old = home + "/wiiu/log-1.txt"; remove(old.c_str()), rename(p.c_str(), old.c_str()); }
    }
}
std::string untold(const std::string &home) {
    std::string t = text_of(home + k_untold, 1024);
    struct stat s;
    t.erase(t.find_last_not_of("\r\n ") + 1);
    return t.empty() || stat(t.c_str(), &s) ? "" : t;
}
void told(const std::string &home) { remove((home + k_untold).c_str()); }
std::string keep_this(const std::string &home, const std::string &t) {
    const std::vector<std::string> those = kept(home);
    const s64 last = those.empty() ? 0 : atoll(those[0].c_str() + those[0].find("/kept-") + 6);
    const std::string to = home + "/logs/kept-" + std::to_string(last + 1) + ".txt";
    FILE *f = fopen(to.c_str(), "wb");
    if (!f) return "";
    const bool good = fwrite(t.data(), 1, t.size(), f) == t.size();
    fclose(f);
    for (size_t k = KEPT - 1; k < those.size(); k++) remove(those[k].c_str());
    return good ? to : "";
}

// ---- GitHub, with its owner's account
static int post(icon::Net &net, const std::string &host, const std::string &path, const std::string &text, const char *as, Json &to, std::string &why) {
    std::string b;
    net.posts = text, net.as = as;
    const int is = net.get(host, path, b, why);
    return to = Json::read(b), is;
}
bool begin(icon::Net &net, Login &l, std::string &why) {
    Json j;
    const int is = post(net, "github.com", "/login/device/code", std::string("client_id=") + k_app, "application/x-www-form-urlencoded", j, why);
    l.code = j["user_code"].text, l.address = j["verification_uri"].text, l.device = j["device_code"].text;
    if (const u64 n = j["interval"].number()) l.every = (u32)n;
    if (const u64 n = j["expires_in"].number()) l.seconds = (u32)n;
    if (is == 200 && !l.code.empty() && !l.device.empty()) return true;
    if (is) why = "GitHub answered " + std::to_string(is);
    return false;
}
Answer ask(icon::Net &net, Login &l, std::string &pass, std::string &why) {
    Json j;
    const int is = post(net, "github.com", "/login/oauth/access_token", std::string("client_id=") + k_app + "&device_code=" + percent(l.device) + "&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code", "application/x-www-form-urlencoded", j, why);
    if (!is) return NOT_YET;  // (the network: another time)
    if (pass = j["access_token"].text; !pass.empty()) return YES;
    const std::string &e = j["error"].text;
    if (e == "slow_down") l.every += 5;
    if (e == "slow_down" || e == "authorization_pending") return NOT_YET;
    return why = e == "access_denied" ? "it was told no" : e == "expired_token" ? "it took too long" : "GitHub answered " + (e.empty() ? std::to_string(is) : e), GONE;
}
bool send(icon::Net &net, const std::string &pass, const std::string &log, std::string &where, std::string &why) {
    Json j;
    net.pass = "Bearer " + pass;
    const int is = post(net, "api.github.com", std::string("/repos") + k_page, "{\"title\": " + Json::quoted(title(end_of(log))) + ", \"body\": " + Json::quoted("Sent by itself when the game stopped.\n\n" + body(shorter(log, 50000))) + "}", "application/json", j, why);
    where = j["html_url"].text;
    if (is == 201) return true;
    if (is) why = is == 401 ? "the account has to be joined again" : "GitHub answered " + std::to_string(is) + (j["message"].text.empty() ? "" : ": " + j["message"].text);
    return false;
}
bool twice(const std::string &folder, const End &e, s64 now, bool sent) {
    const std::string path = folder + "/sent.txt", is = VERSION " " + e.game + " " + e.where;
    std::string all = text_of(path, 16 << 10);
    u32 today = 0;
    bool was = false;
    each_line(all, [&](const std::string &l) {
        const size_t s = l.find(' ');
        if (s == l.npos) return;
        today += now - atoll(l.c_str()) < 86400, was |= l.substr(s + 1) == is;
    });
    if (sent) if (FILE *f = fopen(path.c_str(), "a")) fprintf(f, "%lld %s\n", (long long)now, is.c_str()), fclose(f);
    return was || today >= A_DAY;
}
}  // namespace report
