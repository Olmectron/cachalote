#include "updates.h"

#include <chrono>
#include <cstring>
#include <sys/stat.h>

#include "../hw/platform.h"
#include "../version.h"
#include "front.h"

using namespace controls;
using namespace ui;

Online::Online(const FrontHost &host, u32 wait_ms, std::function<bool(icon::Net &, std::string &)> f) {
    thread = std::thread([this, wait_ms, f = std::move(f), &host] {
        plat_worker_starts();
        const auto stays = [&] { const std::lock_guard l(mutex); return !stopped; };
        for (u32 k = 0; k < wait_ms && stays(); k += 20) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (stays()) {
            auto n = host.net();
            icon::Net *const is = n.get();
            { const std::lock_guard l(mutex); net = std::move(n); if (is && stopped) is->stop(); }
            if (!is) why = "the console isn't on the internet";
            else good = f(*is, why);
            std::unique_ptr<icon::Net> gone;
            { const std::lock_guard l(mutex); gone = std::move(net); }
        }
        done = true;
    });
}
void Online::stop() {
    const std::lock_guard l(mutex);
    stopped = true;
    if (net) net->stop();
}
Online::~Online() { stop(), thread.join(); }

// ---- what's looked for by itself
Updates::Updates(const FrontHost &h) : host(h), folder(h.home + "/updates") {
    mkdir(folder.c_str(), 0777), update::folder = folder, ways.load(folder);
}
bool Updates::look(icon::Net &net, std::string &why) {
    return coming.clear(), update::look(net, host.console, coming, why);
}
void Updates::begin() {
    const s64 now = host.now ? host.now() : 0;
    if (!ways.by_itself || (now >= ways.looked && now - ways.looked < 3600) || (now < ways.later && ways.later - now <= 86400)) return;
    update::tell("this is %s, for the %s, in %s; early ones %s. Looking by itself", VERSION, host.console.c_str(), host.self.c_str(), ways.early ? "count" : "don't count");
    looking = std::make_unique<Online>(host, 600, [this](icon::Net &net, std::string &why) { return look(net, why); });
}
void Updates::found(bool good, const std::string &why) {
    if (!good) { said = "GitHub couldn't be asked: " + why + "."; return; }
    all = std::move(coming);
    const update::Release *const r = ways.news(all, VERSION);
    said = r ? "There's a newer one: " + r->version + "." : "This is the newest one, " VERSION ".";
    update::tell("%s", r ? ("newer: " + r->version).c_str() : "none newer");
    if (!r && host.now) ways.looked = host.now(), ways.save(folder);
}
const update::Release *Updates::news() {
    if (!looking || !looking->done) return nullptr;
    const bool good = looking->good;
    const std::string why = looking->why;
    if (!good && !why.empty()) update::tell("nothing was found out: %s", why.c_str());
    looking.reset(), found(good, why);
    return good ? ways.news(all, VERSION) : nullptr;
}

// ---- its windows
namespace {
std::string megabytes(u64 n) { char b[32]; return snprintf(b, sizeof b, "%.1f MB", (double)n / 1e6), b; }
// What's written in Markdown, as plain lines: without the boxes of warnings, and how to get it, which are the same in each one
std::vector<std::string> plain_notes(const std::string &s) {
    std::vector<std::string> v;
    size_t left_out = 0;  // how deep the title of what isn't wanted is
    for (size_t p = 0; p < s.size();) {
        const size_t e = std::min(s.find('\n', p), s.size());
        std::string l = s.substr(p, e - p), to;
        p = e + 1;
        for (; p + 2 < s.size() && !l.empty() && s[p] == ' ' && s[p + 1] == ' ' && s[p + 2] > ' ' && s[p + 2] != '-';) {  // (a line that goes on in the next one)
            const size_t to_end = std::min(s.find('\n', p), s.size());
            if (l.back() == '\r') l.pop_back();
            l += s.substr(p + 1, to_end - p - 1), p = to_end + 1;
        }
        for (size_t m; (m = l.find("\u2212")) != l.npos;) l.replace(m, strlen("\u2212"), "-");
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (!l.empty() && (l[0] == '>' || l[0] == '|')) continue;
        const bool title = !l.empty() && l[0] == '#';
        if (title) {
            const size_t deep = l.find_first_not_of('#');
            l.erase(0, l.find_first_not_of("# "));
            if (deep == 1) continue;  // (its name)
            if (!left_out || deep <= left_out) left_out = !l.rfind("Getting it", 0) ? deep : 0;
        }
        if (left_out) continue;
        for (size_t k = 0; k < l.size(); k++) {
            if (l[k] == '`' || (l[k] == '*' && (k + 1 < l.size() ? l[k + 1] == '*' || (k && l[k - 1] == '*') || l[k + 1] != ' ' : true))) continue;
            const size_t a = l[k] == '[' ? l.find("](", k) : l.npos, b = a != l.npos ? l.find(')', a) : l.npos;
            if (b != l.npos) {
                if (b + 1 >= l.size() && to.ends_with(". ")) break;  // (where more of it is told, and nothing else: there's nowhere to go from here)
                to += l.substr(k + 1, a - k - 1), k = b;
                continue;
            }
            to += l[k];
        }
        if (to.empty() && (v.empty() || v.back().empty())) continue;
        if (title && !v.empty() && !v.back().empty()) v.push_back("");
        const std::vector<std::string> w = wrap(plain_name(to, 2000).c_str(), 74 * 16);
        for (size_t k = 0; k < w.size(); k++) v.push_back((k && to[0] == '-' ? "  " : "") + w[k]);
        if (w.empty()) v.push_back("");
    }
    return v;
}
}  // namespace

// What one of them says of itself. came: it was found by itself. True: it's to be put
bool Front::version(const update::Release &r, bool came) {
    constexpr int SHOWN = 18;
    const int order = update::compare(r.version, VERSION);
    const auto notes = plain_notes(r.notes);
    int top = 0, deaf = came ? 45 : 0;  // (what was pressed for the list isn't for it)
    in.held = ~0u;
    for (fresh = true;;) {
        if (fresh) {
            head("Cachalote " + plain_name(r.version, 20) + (came ? " is out" : ""), r.day);
            c.text(40, 100, ("This one is " VERSION ". Download: " + megabytes(r.size) + (r.early ? ". An early version, still being tested." : ".")).c_str(), S_DIM);
            for (int k = 0; k < SHOWN && top + k < (int)notes.size(); k++) c.text(40, 140 + 28 * k, notes[top + k].c_str(), S_TEXT);
            list::List::bar(c, 1262, 140, SHOWN * 28, top, SHOWN, (int)notes.size());
            foot(came ? "B  Later     X  Not this one     A  Update" : order > 0 ? "B  Back     A  Update" : order ? "B  Back     A  Go back to it" : "B  Back     A  Install it again");
        }
        if (!next()) return false;
        if (deaf) { deaf--, in.held = ~0u; continue; }
        const int was = top;
        if (in.moves & DOWN) top++;
        if (in.moves & UP) top--;
        if (in.down & R) top += SHOWN - 2;
        if (in.down & L) top -= SHOWN - 2;
        top = std::clamp(top, 0, std::max(0, (int)notes.size() - SHOWN)), fresh |= top != was;
        if (in.down & X && came) { updates->ways.passed = r.version, updates->ways.save(updates->folder), update::tell("%s: not this one", r.version.c_str()); return fresh = true, false; }
        if (in.down & B) {
            if (came && host.now) updates->ways.later = host.now() + 86400, updates->ways.save(updates->folder), update::tell("%s: later", r.version.c_str());
            return fresh = true, false;
        }
        if (in.down & A) return fresh = true, true;
    }
}

// Something with the network, with what it's doing on the screen: a line, and how much of it is done if that's known. B stops it
bool Front::online(const std::string &title, const std::function<std::string(float &)> &what, const std::function<bool(icon::Net &, std::string &)> &f, std::string &why) {
    Online o(host, 0, f);
    std::string was;
    bool leaves = false;
    for (u32 k = 0; !o.done; k++) {
        float part = -1;
        const std::string now = (leaves ? "Leaving it" : what(part)) + (part < 0 ? std::string(1 + k / 30 % 3, '.') : "");
        if (fresh || now != was) {
            was = now, head(title), c.text(64, 120, now.c_str(), S_TEXT);
            if (part >= 0) c.round_rect(64, 170, 1152, 20, 10, S_ROW), c.round_rect(64, 170, std::max(20, (int)(1152 * std::min(part, 1.0f))), 20, 10, S_HI);
            foot("B  Leave it"), fresh = true;
        }
        if ((!next() || in.down & B) && !leaves) leaves = true, o.stop();
    }
    return fresh = true, why = o.why, o.good && !leaves;
}

bool Front::bring_version(const update::Release &r) {
    const std::string title = "Cachalote " + plain_name(r.version, 20);
    std::atomic<u64> have = 0;
    std::atomic<bool> writes = false;
    std::string why;
    const bool good = online(title, [&](float &part) {
        part = (float)have / (float)std::max<u64>(r.size, 1);
        return writes ? "Installing it" : have ? "Downloading: " + megabytes(have) + " of " + megabytes(r.size) : std::string("Connecting");
    }, [&](icon::Net &net, std::string &no) {
        std::vector<u8> program;
        if (!update::bring(net, r, have, program, no)) return false;
        return writes = true, update::put(host.self, updates->folder, program, VERSION, no);
    }, why);
    if (!good && !writes) return say(title, "It couldn't be downloaded: " + why + ".\n\nNothing has changed. What happened is written in cachalote/updates/log.txt."), false;
    if (!good && !why.empty()) return say(title, "It couldn't be installed: " + why + ".\n\nThe one you had is still there. What happened is written in cachalote/updates/log.txt."), false;
    const bool knows = update::compare(r.version, "0.1.4") > 0;
    say(title, std::string("It's installed. The program closes and opens again with it.\n\nThe one you had is kept: ") + (knows ? "you can go back to it in Settings, Updates." : "it's cachalote/updates/before.nro. That version has no updates of its own: to come back, that file has to be put by hand in the place of " + host.self + "."));
    return again = over = true;
}

// In the program's own settings: rows, and what each does
void Front::updates_rows(ui::Screen &m, int row) {
    const update::Ways &w = updates->ways;
    m.rows = {{"Look when the list opens", w.by_itself ? "On" : "Off"}, {"Early versions", w.early ? "Also" : "No"}, {"Look now", ""}};
    const std::string kept = update::before(updates->folder);
    if (!kept.empty()) m.rows.push_back({"Go back to " + kept, ""});
    const int first = (int)m.rows.size();
    for (const update::Release &r : updates->all) m.rows.push_back({r.version, !update::compare(r.version, VERSION) ? "This one" : r.early ? "Early" : ""});
    m.about.push_back({row == 0 ? "If there's internet, it asks GitHub for a newer version, once an hour at most, and tells you. Nothing changes until you say so, and nothing of yours is sent. Off: only when you choose Look now."
                     : row == 1 ? "Those that are still being tested: what's new comes sooner, with its faults."
                     : row == 2 ? updates->said.empty() ? "This one is " VERSION ". The versions that are published appear below, and any of them can be installed." : updates->said + " Any of those below can be installed."
                     : row < first ? "The one you had before the last change. This one is kept in exchange, to come back."
                     : "From " + updates->all[std::min<size_t>(row - first, updates->all.size() - 1)].day + ". Press A to read what's in it, and to install it."});
}
void Front::updates_pressed(int row, bool a, int step) {
    update::Ways &w = updates->ways;
    const std::string kept = update::before(updates->folder);
    const int first = 3 + !kept.empty();
    if (row == 0 && (a || step)) w.by_itself = !w.by_itself, w.looked = w.later = 0, w.save(updates->folder);
    else if (row == 1 && (a || step)) w.early = !w.early, w.looked = w.later = 0, w.save(updates->folder);
    else if (row == 2 && a) {
        std::string why;
        updates->leave(), update::tell("this is %s, for the %s, in %s. Looking because it was asked to", VERSION, host.console.c_str(), host.self.c_str());
        const bool good = online("Updates", [](float &) { return "Asking GitHub"; }, [&](icon::Net &net, std::string &no) { return updates->look(net, no); }, why);
        w.passed.clear(), updates->found(good, why);
        if (!good && !over) say("Updates", updates->said + "\n\nWhat happened is written in cachalote/updates/log.txt.");
        else if (const update::Release *const r = w.news(updates->all, VERSION); r && version(*r, false)) bring_version(*r);
    } else if (row == 3 && first == 4 && a) {
        if (!ask("Updates", "Go back to " + kept + "?\n\nThis one, " VERSION ", is kept to come back to it. Saves and options stay as they are.", "B  Back     A  Go back")) return;
        std::string why;
        if (!update::put_back(host.self, updates->folder, VERSION, why)) say("Updates", "It couldn't be done: " + why + ".");
        else again = over = true;
    } else if (row >= first && a && row - first < (int)updates->all.size()) {
        const update::Release r = updates->all[row - first];
        if (version(r, false)) bring_version(r);
    }
}
