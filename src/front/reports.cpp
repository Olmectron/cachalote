#include "reports.h"

#include <algorithm>
#include <ctime>
#include <sys/stat.h>

#include "../net/page.h"
#include "../version.h"
#include "front.h"
#include "qr.h"
#include "updates.h"

using namespace controls;
using namespace ui;

namespace {
std::string text_of(const std::string &path, size_t from, size_t most) {
    std::string t;
    if (FILE *f = fopen(path.c_str(), "rb")) {
        fseek(f, 0, SEEK_END);
        const size_t n = (size_t)std::max(0l, ftell(f));
        fseek(f, (long)(from ? n - std::min(n, most) : 0), SEEK_SET), t.resize(std::min(n, most)), t.resize(fread(t.data(), 1, t.size(), f)), fclose(f);
    }
    return t;
}
// Its beginning, where the game is told, and its end, where what happened is
std::string both_ends(const std::string &path) {
    struct stat s;
    if (stat(path.c_str(), &s)) return "";
    return s.st_size < 300 << 10 ? text_of(path, 0, 300 << 10) : text_of(path, 0, 32 << 10) + "\n" + text_of(path, 1, 96 << 10);
}
std::string when(const std::string &path) {
    struct stat s;
    if (stat(path.c_str(), &s)) return "";
    char t[32] = "";
    if (const tm *const c = localtime(&s.st_mtime)) strftime(t, sizeof t, "%m-%d %H:%M", c);
    return t;
}
std::string token_file(const std::string &folder) { return folder + "/github.txt"; }
}  // namespace

Reports::Reports(const FrontHost &h) : host(h), folder(h.home + "/logs") {
    mkdir(folder.c_str(), 0777), ways.load(folder);
    failed = report::untold(host.home), look();
}
Reports::~Reports() {}
void Reports::look() {
    all.clear();
    // (the last one with a game in it, and the Wii U's part's, that are written apart; those that failed are among the kept ones)
    const auto good = [](const std::string &p) { const std::string t = both_ends(p); return t.find("\n[game] ") != t.npos && !report::end_of(t).failed; };
    for (const char *n : {"/log.txt", "/log-1.txt", "/log-2.txt"}) if (const std::string p = host.home + n; good(p)) { all.push_back(p); break; }
    if (const std::string p = host.home + "/wiiu/log.txt"; good(p)) all.push_back(p);
    for (std::string &p : report::kept(host.home)) all.push_back(std::move(p));
}
bool Reports::joined() const { struct stat s; return report::k_app[0] && !stat(token_file(folder).c_str(), &s); }
void Reports::send() {
    if (!joined() || !host.net || failed.empty()) return;
    const report::End e = report::end_of(both_ends(failed));
    const s64 now = host.now ? host.now() : 0;
    if (report::twice(folder, e, now, false)) { LOG("[log] not sent: it was told before, or there were too many today\n"); return; }
    sending = std::make_unique<Online>(host, 1500, [this, e, now, path = failed](icon::Net &net, std::string &why) {
        std::string pass = text_of(token_file(folder), 0, 400), where;
        pass.erase(pass.find_last_not_of("\r\n ") + 1);
        const bool good = report::send(net, pass, report::clean(text_of(path, 0, 8 << 20)), where, why);
        if (good) report::twice(folder, e, now, true);
        LOG("[log] %s\n", good ? ("sent: " + where).c_str() : ("not sent: " + why).c_str());
        return good;
    });
}

// A log, to be given: by a page for a phone of the same network, or by a question at GitHub that a phone's camera opens
void Front::share(const std::string &path) {
    const std::string log = report::clean(text_of(path, 0, 8 << 20)), here = host.address ? host.address() : "";
    std::unique_ptr<Page> page;
    if (!here.empty()) page = std::make_unique<Page>(here, report::page(log), log);
    const bool can = page && page->good();
    qr::Code codes[2];
    if (can) codes[0] = qr::make("http://" + page->address);
    // (as much as leaves each of its squares five points wide)
    codes[1] = qr::make(report::address(log, 790));
    const std::string game = report::end_of(log).game;
    int way = can ? 0 : 1;
    u32 was = 0;
    for (fresh = true, in.held = ~0u;;) {
        if (const u32 now = can ? page->seen + page->kept * 1000 : 0; now != was) was = now, fresh = true;
        if (fresh) {
            head("Share a log", plain_name(game, 30));
            const qr::Code &q = codes[way];
            constexpr int SIDE = 520, X = 40, Y = 112;
            c.rect(X, Y, SIDE, SIDE, 0xFFFFFFFF);
            if (q.side) {
                const int one = SIDE / (q.side + 8), all = one * q.side, x0 = X + (SIDE - all) / 2, y0 = Y + (SIDE - all) / 2;
                for (int y = 0; y < q.side; y++) for (int x = 0; x < q.side; x++) if (q.at(x, y)) c.rect(x0 + x * one, y0 + y * one, one, one, 0xFF000000);
            }
            int y = Y;
            const auto say = [&](const std::string &t, u32 colour) { for (const std::string &l : wrap(t.c_str(), 1240 - 600)) c.text(600, y, l.c_str(), colour), y += 26; y += 14; };
            if (way == 0) {
                say("With a phone or a computer on this same network:", S_TEXT), say("http://" + page->address, S_PICK);
                say("There you can keep the whole log, copy it, or tell of it at GitHub. This screen has to stay open meanwhile.", S_TEXT);
                if (was) say(page->kept ? "The log was taken." : "The page was opened.", S_PICK);
            } else {
                say("With a phone that has internet: its camera opens GitHub, with the most important part of the log already written.", S_TEXT);
                say("It asks for an account there. Nothing is sent until you press its button: you see it first, and can say what happened.", S_TEXT);
                if (!can) say("With the console on a network, the whole log could be taken from here too.", S_DIM);
            }
            say("It says which game it was, the options, and what the program did. Folders, addresses and anything of your account or console are left out. What's told at GitHub can be read by anybody.", S_DIM);
            say("On the card it's cachalote" + path.substr(std::min(host.home.size(), path.size())) + ".", S_DIM);
            foot(can ? way ? "B  Back     X  By the network" : "B  Back     X  By GitHub" : "B  Back");
        }
        if (!next() || in.down & B) break;
        if (in.down & X && can) way ^= 1, fresh = true;
    }
    fresh = true, in.held = ~0u;
}

// Its account at GitHub, for what's sent by itself: the code is written there, in a phone or a computer. True: it's joined
bool Front::join_account() {
    std::string why, pass;
    report::Login l;
    if (!online("GitHub", [](float &) { return "Asking for a code"; }, [&](icon::Net &net, std::string &no) { return report::begin(net, l, no); }, why)) { if (!over) say("GitHub", "No code came: " + why + "."); return false; }
    const bool good = online("GitHub", [&](float &) { return "In a phone or a computer, open " + l.address + " and write  " + l.code + "  there"; }, [&](icon::Net &net, std::string &no) {
        for (u32 past = 0; past < l.seconds && !net.stopped; past += l.every) {
            for (u32 k = 0; k < l.every * 10 && !net.stopped; k++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (const report::Answer a = net.stopped ? report::GONE : report::ask(net, l, pass, no); a != report::NOT_YET) return a == report::YES;
        }
        return no = "it took too long", false;
    }, why);
    if (good) if (FILE *f = fopen(token_file(reports->folder).c_str(), "w")) fprintf(f, "%s\n", pass.c_str()), fclose(f);
    if (!good && !over && !why.empty()) say("GitHub", "It wasn't joined: " + why + ".");
    return good;
}

// The last game stopped by itself
void Front::tell_failed() {
    const report::End e = report::end_of(both_ends(reports->failed));
    report::told(host.home);  // (it's now, or never)
    LOG("[log] the last one: %s, %s (%s); kept in %s\n", e.game.c_str(), e.what.c_str(), e.where.c_str(), reports->failed.c_str());
    if (reports->ways.tell == report::Ways::SEND && reports->joined()) return reports->send();
    if (reports->ways.tell == report::Ways::NO || k_desk) return;  // (a PC has said it with a window of its own)
    const auto lines = [&] {
        std::vector<std::string> v;
        for (const char *p : {"Its log says where, and can help whoever mends the program: would you like to share it?", "", "Nothing is sent by itself. The next screen shows how to give it, with a phone, and the log stays in the card for another time: Settings, Logs."})
            for (const std::string &l : *p ? wrap(p, 74 * 16) : std::vector<std::string>{""}) v.push_back(l);
        return v;
    }();
    int deaf = 45;
    for (fresh = true, in.held = ~0u;;) {
        if (fresh) {
            head("It stopped by itself");
            if (!e.game.empty()) c.text(40, 116, plain_name(e.game, 72).c_str(), S_PICK);
            for (size_t k = 0; k < lines.size(); k++) c.text(40, 172 + 28 * (int)k, lines[k].c_str(), S_TEXT);
            foot("B  No     X  Don't ask again     A  See how");
        }
        if (!next()) return;
        if (deaf) { deaf--, in.held = ~0u; continue; }
        if (in.down & X) reports->ways.tell = report::Ways::NO, reports->ways.save(reports->folder);
        if (in.down & A) return share(reports->failed);
        if (in.down & (B | X)) { fresh = true, in.held = ~0u; return; }
    }
}

void Front::logs_rows(Screen &m, int row) {
    using W = report::Ways;
    const W &w = reports->ways;
    static const char *const k_keep[] = {"Never", "If it fails", "Always"}, *const k_tell[] = {"Nothing", "Ask me", "Send its log"};
    m.rows = {{"Write a log", k_keep[w.keep]}, {"When a game stops by itself", k_tell[w.tell]}};
    if (k_desk) m.rows.pop_back();  // (there they're files beside the program)
    else for (const std::string &p : reports->all) m.rows.push_back({"Share: " + plain_name(report::end_of(both_ends(p)).game, 24), when(p)});
    if (row == 0) m.about.push_back({w.keep == W::ALWAYS ? "What the program does is written on the card, a little at a time: some 15 KB a minute, each ten seconds. It takes nothing from the game. The last three are kept."
                                   : w.keep == W::FAILED ? "It's kept in memory, and written only if the game stops by itself, or if you ask for it in the game's settings, in Advanced options."
                                                         : "Nothing is written. If something goes wrong, nobody will know where."});
    else if (row == 1) m.about.push_back({w.tell == W::SEND ? "The next time the list opens with internet, its log goes to the program's page at GitHub, as a question of yours, which anybody can read. Three in a day at most, and never the same twice."
                                        : w.tell == W::ASK ? "The next time the list opens, it offers to share the log. Nothing is sent by itself." : "Nothing is said. Its log is kept, and can be shared from here."});
    else m.about.push_back({"How to give it to whoever can mend it: with a phone, by the console's own network or by GitHub. It says which game it was and what the program did; nothing of yours."});
}
void Front::logs_pressed(int row, bool a, int step) {
    using W = report::Ways;
    W &w = reports->ways;
    const int by = step ? step : a ? 1 : 0;
    if (row == 0 && by) w.keep = (W::Keep)((w.keep + 3 + by) % 3), w.save(reports->folder), host.keep_log ? host.keep_log() : void();
    else if (row == 1 && by && !k_desk) {
        const int n = report::k_app[0] && updates ? 3 : 2;
        const W::Tell to = (W::Tell)((w.tell + n + by) % n);
        if (to == W::SEND && !reports->joined() && !join_account()) return;
        w.tell = to, w.save(reports->folder);
    } else if (row >= 2 && a && row - 2 < (int)reports->all.size()) share(reports->all[row - 2]);
}
