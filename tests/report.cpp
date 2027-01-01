// The logs that are given to somebody (net/report.h) and the page for a phone (net/page.h): what's left out of them, what stays when there's little room, and GitHub's
// answers, by a server that isn't GitHub. For a build with -fsanitize=address,undefined: bash tests/report.sh
#include <cstdarg>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/hw/platform.h"
#include "../src/icon/cover.h"
#include "../src/net/json.h"
#include "../src/net/page.h"
#include "../src/net/report.h"
#include "../src/version.h"
void log_line(const char *, ...) {}
void plat_worker_starts() {}
static int tried, right;
#define IS(x) (tried++, (x) ? void(right++) : void(printf("line %d: not %s\n", __LINE__, #x)))
static bool has(const std::string &t, const char *w) { return t.find(w) != t.npos; }

static std::string unquoted(const std::string &s) {
    std::string to;
    for (size_t k = 0; k < s.size(); k++) {
        if (s[k] == '%') to += (char)strtoul(s.substr(k + 1, 2).c_str(), nullptr, 16), k += 2;
        else to += s[k] == '+' ? ' ' : s[k];
    }
    return to;
}
struct Hub final : icon::Net {  // as GitHub answers
    int polls = 0, until = 3, says = 201;
    std::string sent, ends;
    int get(const std::string &host, const std::string &path, std::string &body, std::string &) override {
        const std::string what = std::move(posts), kind = std::move(as), with = std::move(pass);
        posts.clear(), as.clear(), pass.clear();
        if (host == "github.com" && path == "/login/device/code") return body = kind == "application/x-www-form-urlencoded" && has(what, "client_id=") ? "{\"device_code\": \"d e\", \"user_code\": \"ABCD-1234\", \"verification_uri\": \"https://github.com/login/device\", \"expires_in\": 899, \"interval\": 7}" : "{}", 200;
        if (host == "github.com" && path == "/login/oauth/access_token") {
            if (!has(what, "device_code=d+e&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code")) return 400;
            return body = ++polls == 2 ? "{\"error\": \"slow_down\"}" : polls < until ? "{\"error\": \"authorization_pending\"}" : !ends.empty() ? "{\"error\": \"" + ends + "\"}" : "{\"access_token\": \"pass\", \"token_type\": \"bearer\"}", 200;
        }
        if (host == "api.github.com" && path == "/repos/Olmectron/cachalote/issues" && with == "Bearer pass" && kind == "application/json") return sent = what, body = says == 201 ? "{\"html_url\": \"https://github.com/x/1\"}" : "{\"message\": \"no\"}", says;
        return 401;
    }
};
static void write(const std::string &p, const std::string &t) { FILE *f = fopen(p.c_str(), "wb"); fwrite(t.data(), 1, t.size(), f), fclose(f); }
static std::string run(const std::string &c) { std::string t; FILE *p = popen(c.c_str(), "r"); for (int x; (x = fgetc(p)) != EOF;) t += (char)x; pclose(p); return t; }

int main() {
    using namespace report;
    const std::string game = "[game] A Game, 2, GXXE01; A Game (Europe).rvz; on a switch, handheld, 2x\n", fault = "[fault] kind 101, esr 96000045, at 0000007100123456 (program +123456, made code +ffffff8012345678), address 0000000000000010, lr +123400, sp 7000\n";
    std::string many;
    for (int k = 0; k < 3000; k++) many += "[speed] field " + std::to_string(k * 300) + ": 60.0 a second\n";
    const std::string log = "Cachalote 0.1.4\n[language] Spanish\n" + game + many + fault + "[fault] x0: 1\n";

    End e = end_of(log);
    IS(e.failed && e.game == "A Game, 2, GXXE01" && e.where == "program +123456"), IS(!end_of("Cachalote 0.1.4\n" + game + many).failed), IS(end_of("").game.empty());
    e = end_of(game + "[fault] kind 101, esr 1, at 1 (program +ffffff0000000000, made code +1a2b3c), address 0\n"), IS(e.failed && e.where == "made code +1a2b3c");
    e = end_of(game + "[end] St9bad_alloc, at field 7; 3 MB in use\n"), IS(e.failed && e.where == "St9bad_alloc");
    e = end_of(game + "sdmc:/x.rvz: The game stopped by itself: its program went on where there's none.\n"), IS(e.failed && e.where == "the game");
    IS(!end_of(game + "[end] field 5312, left \n").failed), IS(!end_of(game + "[end] field 5312, the program ended \n").failed);
    e = end_of(game + "[end] field 5312, left The program stopped: error 3\n"), IS(e.failed && e.where == "The program stopped: error 3");
    IS(title(end_of(log)) == "[log] A Game, 2, GXXE01: it stopped (program +123456)"), IS(title({}) == "[log] Cachalote");

    const auto cleaned = [](const std::string &l) { const std::string t = clean(l); return t.substr(0, t.size() - 1); };
    IS(cleaned("went to 192.168.1.67, port 80") == "went to (address), port 80"), IS(cleaned("10.0.0.1") == "(address)"), IS(cleaned("Cachalote 0.1.4 and 1.2.3.4.5 and 1234.1.1.1") == "Cachalote 0.1.4 and 1.2.3.4.5 and 1234.1.1.1");
    IS(cleaned("sdmc:/Juan's things/more/A Game (Europe).rvz: no") == "sdmc:/.../A Game (Europe).rvz: no"), IS(cleaned("[saves] sdmc:/cachalote/GC/EUR/Card A: 10") == "[saves] sdmc:/cachalote/GC/EUR/Card A: 10");
    IS(cleaned("net:/My NAS/games/x.iso") == "net:/.../x.iso"), IS(cleaned("usb:/x.iso") == "usb:/x.iso"), IS(cleaned("C:" "/Users/Somebody/games/x.iso") == "C:" "/Users/.../games/x.iso"), IS(cleaned("") == "");
    IS(clean(log) == log), IS(cleaned("[places] Juan's NAS, /Juan/x.iso: no such file") == "[places] (one): no such file");

    for (const size_t most : {200, 600, 900, 3000, 50000, 1000000}) {
        const std::string s = shorter(log, most);
        IS(s.size() <= std::max<size_t>(most, 1)), IS(s.size() == log.size() || (has(s, "Cachalote 0.1.4") && has(s, "...\n")));
        if (most >= 600) IS(has(s, "[game] A Game") && has(s, "program +123456")), IS(!s.compare(s.size() - 14, 14, "[fault] x0: 1\n"));
    }
    for (const size_t most : {700, 900, 6000}) {
        const std::string a = address(log, most), text = unquoted(a);
        IS(a.size() <= most && a.size() > most / 2), IS(has(a, "https://github.com/Olmectron/cachalote/issues/new?title=%5Blog%5D+A+Game") && a.find_first_of(" \n\"<>") == a.npos), IS(has(text, "program +123456") && has(text, "```\n"));
    }
    const std::string p = page("a <b> & \"c\"\n");
    IS(has(p, "a &lt;b&gt; &amp; &quot;c&quot;") && !has(p, "<b>") && has(p, "href=\"https://github.com/"));

    const std::string home = "/tmp/reporttest", folder = home + "/logs";
    (void)!system(("rm -rf " + home).c_str()), mkdir(home.c_str(), 0777), mkdir(folder.c_str(), 0777);
    Ways w;
    IS(w.keep == Ways::ALWAYS && w.tell == Ways::ASK), w.keep = Ways::FAILED, w.tell = Ways::NO, w.save(folder);
    Ways r;
    r.load(folder), IS(r.keep == Ways::FAILED && r.tell == Ways::NO), w.tell = Ways::SEND, w.save(folder), r.load(folder), IS(r.tell == (k_app[0] ? Ways::SEND : Ways::ASK));
    const auto nth = [&](int k) { return folder + "/kept-" + std::to_string(k) + ".txt"; };
    after(home), write(home + "/log-1.txt", game), after(home), IS(kept(home).empty() && untold(home).empty());
    for (int k = 1; k <= 8; k++) write(home + "/log-1.txt", log + std::to_string(k)), after(home), IS(untold(home) == nth(k));
    IS(kept(home).size() == 5 && kept(home)[0] == nth(8) && kept(home)[4] == nth(4)), IS(run("cat " + nth(8)) == log + "8");
    told(home), IS(untold(home).empty()), write(home + "/log-1.txt", game + "x: The game stopped by itself: no.\n"), after(home), IS(untold(home).empty() && kept(home)[0] == nth(8));
    mkdir((home + "/wiiu").c_str(), 0777), write(home + "/wiiu/log.txt", log), after(home), IS(untold(home) == nth(9)), told(home), after(home), IS(untold(home).empty() && kept(home)[0] == nth(9));
    IS(keep_failed(home, log) == nth(10) && untold(home) == nth(10)), remove(nth(10).c_str()), IS(untold(home).empty()), told(home);
    const End one = end_of(log), two = end_of(game + "[end] x, y\n"), three = end_of(game + "[end] z, y\n");
    IS(!twice(folder, one, 1000, false)), IS(!twice(folder, one, 1000, true)), IS(twice(folder, one, 900000, false)), IS(!twice(folder, two, 1001, true)), IS(!twice(folder, three, 1002, true)), IS(twice(folder, end_of(game + "[end] w, y\n"), 1003, false)), IS(!twice(folder, end_of(game + "[end] w, y\n"), 90000, false));

    Hub h;
    Login l;
    std::string pass, why, where;
    IS(begin(h, l, why) && l.code == "ABCD-1234" && l.every == 7 && l.seconds == 899 && l.address == "https://github.com/login/device");
    IS(ask(h, l, pass, why) == NOT_YET && l.every == 7), IS(ask(h, l, pass, why) == NOT_YET && l.every == 12), IS(ask(h, l, pass, why) == YES && pass == "pass");
    IS(report::send(h, pass, log, where, why) && where == "https://github.com/x/1");
    const Json j = Json::read(h.sent);
    IS(j["title"].text == title(one) && has(j["body"].text, "program +123456") && j["body"].text.size() < 60000);
    IS(!report::send(h, "other", log, where, why) && has(why, "joined")), h.says = 403, IS(!report::send(h, pass, log, where, why) && has(why, "403: no"));
    h.polls = 2, h.ends = "access_denied", IS(ask(h, l, pass, why) == GONE && has(why, "no")), h.polls = 2, h.ends = "expired_token", IS(ask(h, l, pass, why) == GONE && has(why, "long"));

    {
        Page g("127.0.0.1", p, log), other("127.0.0.1", p, log);
        IS(g.good() && other.good() && g.address != other.address);
        const std::string at = "http://" + g.address;
        IS(run("curl -s " + at) == p), IS(run("curl -s " + at + "cachalote-log.txt") == log), IS(run("curl -s -o /dev/null -w '%{http_code}' " + at.substr(0, at.size() - 8)) == "404"), IS(has(run("curl -s -I " + at), "200 OK"));
        IS(run("curl -s -X POST -d a=b -o /dev/null -w '%{http_code}' " + at) == "000"), IS(run("printf 'GET / HTT' | timeout 1 nc -q0 127.0.0.1 " + at.substr(17, 4) + "; curl -s " + at) == p), IS(g.seen >= 2 && g.kept == 1);
    }
    IS(run("curl -s -o /dev/null -w '%{http_code}' http://127.0.0.1:8080/") == "000");
    return printf("report: %d of %d\n", right, tried), right != tried;
}
