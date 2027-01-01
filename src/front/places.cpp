// Where games are looked for: the card's folders, a USB drive's and those of the places on the network (places/places.h), which are written down here.
#include <atomic>
#include <thread>

#include "../hw/platform.h"
#include "front.h"
#include "scroll.h"

using namespace controls;
using namespace ui;
namespace {
struct Spot { std::string label, value, path; int place = -1; };  // place: of the book's; -2: one more
enum { NEW_ONE = -2 };
std::string seen(const std::string &path) {  // "net:/NAS/wii" -> "NAS/wii"
    if (path.size() > 1 && path[1] == ':') return path;  // (a PC's)
    return path.starts_with("net:/") ? path.substr(5) : path.starts_with("usb:") ? "USB drive" + path.substr(4) : path.substr(path.find(':') + 1);
}
}  // namespace

bool Front::meanwhile(const std::string &title, const std::string &what, const std::function<void()> &f) {
    std::atomic<bool> done = false;
    bool waits = true;
    const int patience = places::g_patience.seconds;
    std::thread t([&] { plat_worker_starts(), f(), done = true; });
    for (u32 k = 0; !done && !over; k++) {
        if (k >= 12 && k % 30 == 12) {  // (most don't take that long)
            head(title);
            c.text(64, 120, ((waits ? what : "Leaving it") + std::string(1 + k / 30 % 3, '.')).c_str(), S_DIM), foot("B  Leave it"), fresh = true;
        }
        if (next() && in.down & B) waits = false, places::g_patience.seconds = 0;
    }
    if (over) places::g_patience.seconds = 0;
    t.join(), places::g_patience.seconds = patience, fresh = true;
    return waits && !over;
}

void Front::browse() {
    const bool several = host.drive || host.network || host.drives;
    std::string where = several ? "" : host.root, from;  // "": the places themselves; from: where it was gone up from
    std::vector<Spot> v;
    std::string wrong;
    u32 images = 0;
    int here = 0;
    bool again = true;
    std::vector<places::Where> book;
    for (fresh = true;;) {
        if (again) {
            again = false, fresh = true, images = 0, v.clear(), wrong.clear();
            if (where.empty()) {
                book = places::book();
                if (!host.drives) v.push_back({"The card", "", host.root});
                else for (const std::string &d : host.drives()) v.push_back({d, "", d});
                if (host.drive) v.push_back({"USB drive", "", "usb:"});
                if (host.network) {
                    for (size_t k = 0; k < book.size(); k++) v.push_back({book[k].name, (book[k].passing ? "for now, " : "") + std::string(book[k].kind == places::NXN ? "companion" : places::k_schemes[book[k].kind]) + ", " + (book[k].host == "auto" ? "the first that answers" : book[k].host), "net:/" + book[k].name, (int)k});
                    v.push_back({"One more place on the network", "a computer, a NAS", "", NEW_ONE});
                }
            } else {
                std::vector<places::Entry> in;
                std::string called;
                bool good = false;
                if (!meanwhile(seen(where), where.starts_with("usb:") ? "Looking for a USB drive" : "Looking", [&] {
                        good = (!where.starts_with("usb:") || host.drive(called, wrong)) && look_in(where, in, wrong);
                    })) {
                    if (over) return;
                    in.clear(), good = false, wrong = "It wasn't waited for.";
                }
                if (good) wrong.clear();
                for (const places::Entry &e : in) if (!e.name.empty() && e.name[0] != '.') {
                    if (e.dir) v.push_back({e.name, "", where + "/" + e.name});
                    else images += is_game(e.name);
                }
                std::sort(v.begin(), v.end(), [](const Spot &a, const Spot &b) { return strcasecmp(a.label.c_str(), b.label.c_str()) < 0; });
            }
        }
        const int n = (int)v.size(), rows = 11;
        if (!from.empty()) { for (int k = 0; k < n; k++) if (v[k].path == from) here = k; from.clear(); }
        here = std::clamp(here, 0, std::max(0, n - 1));
        const auto folders = games.folders();
        const auto looked_in = [&](const std::string &path) { return std::find(folders.begin(), folders.end(), path) != folders.end(); };
        const bool root = where.empty(), there = !root && looked_in(where), place = root && n && v[here].place >= 0;
        if (fresh) {
            head(root ? "Where the games are" : seen(where).empty() ? "The card" : seen(where), root ? "" : std::to_string(images) + (images == 1 ? " game here" : " games here"));
            const int top = std::clamp(here - rows / 2, 0, std::max(0, n - rows));
            for (int k = top; k < std::min(n, top + rows); k++) {
                const int y = 98 + 50 * (k - top);
                const std::string value = !root && looked_in(v[k].path) ? "in the list" : v[k].value;
                if (k == here) list::List::chosen(c, 30, y, 1204, 46);
                c.text(64, y + 15, plain_name(v[k].label, 70 - (int)value.size()).c_str(), k == here ? S_ROW_TEXT : v[k].place == NEW_ONE ? S_PICK : S_TEXT);
                c.text(1210 - text_w(value), y + 15, value.c_str(), k == here ? S_ROW_TEXT : S_DIM), zones.push_back({30, y, 1204, 50, 0, k});
            }
            if (!wrong.empty()) { int y = 120; for (const std::string &l : wrap(("It can't be looked in: " + wrong).c_str(), 1150)) c.text(64, y, l.c_str(), S_WARN), y += 28; }
            else if (!n) c.text(64, 120, "No folders in this one.", S_DIM);
            list::List::bar(c, 1242, 98, rows * 50 - 4, top, rows, n);
            foot(root ? place ? "+  Close     Y  Forget it     X  Change it     A  Open" : "+  Close     A  Open"
                      : !wrong.empty() ? "+  Close     B  Up     Y  Try again" : std::string("+  Close     B  Up     X  ") + (there ? "Don't look here any more" : "Look for games here") + "     A  Open");
        }
        if (!next() || in.down & PLUS) return;
        const int was = here;
        if (tapped >= 0) { if (tapped == here) in.down |= A; here = tapped; }
        if (n && in.moves & (UP | DOWN)) here = list::List::move(list::LIST, here, n, 0, in.moves & DOWN ? 1 : -1, in.pressed());
        fresh |= here != was;
        if (root) {
            if (in.down & B) return;
            if (!n || !(in.down & (A | X | Y))) continue;
            const Spot r = v[here];
            if (r.place == NEW_ONE || (place && in.down & X && here == was)) {
                places::Where w = r.place >= 0 ? book[r.place] : places::Where{places::NXN, "Computer", "auto"};
                const std::string before = r.place >= 0 ? w.name : "";
                if (change(w, before.empty())) {
                    std::vector<places::Where> others = book;
                    if (r.place >= 0) others.erase(others.begin() + r.place);
                    w.name = places::good_name(w.name, others), w.passing = false;
                    if (r.place >= 0) book[r.place] = w; else book.push_back(w);
                    if (!places::keep(book) && (ask("The place", "It can't be written to the card: it's kept only until you leave.", "A  OK"), over)) return;
                    if (!before.empty() && before != w.name) for (const std::string &f : folders) if (f == "net:/" + before || f.starts_with("net:/" + before + "/")) games.drop_folder(f), games.add_folder("net:/" + w.name + f.substr(5 + before.size()));
                    if (before.empty()) where = "net:/" + w.name, here = 0;  // (to choose where in it)
                }
                if (over) return;
                again = fresh = true;
            } else if (place && in.down & Y && here == was) {
                if (ask("Forget " + r.label, "It isn't looked in any more. Nothing changes in the place itself.", "B  Back     A  Forget it")) games.drop_folder(r.path), book.erase(book.begin() + r.place), places::keep(book);
                if (over) return;
                again = fresh = true;
            } else if (in.down & A && !r.path.empty()) where = r.path, here = 0, again = true;
            continue;
        }
        if (in.down & Y && !wrong.empty()) again = true;
        if (in.down & X && wrong.empty()) {
            if (there) games.drop_folder(where);
            else games.add_folder(where);
            return;
        }
        if (in.down & A && n) where = v[here].path, here = 0, again = true;
        if (in.down & B) {
            const size_t cut = where.rfind('/');
            from = where;
            if (where == host.root && !several) return;
            where = where == host.root || (host.drives && where.size() == 2) || cut == std::string::npos || (where.starts_with("net:/") && cut == 4) ? "" : where.substr(0, cut), again = true, here = 0;
        }
    }
}

// A place on the network: what it speaks, where it is and who asks
bool Front::change(places::Where &w, bool fresh_one) {
    using places::NXN, places::SMB, places::NFS;
    enum { KIND, NAME, HOST, FOLDER, USER, PASSWORD, PORT };
    static constexpr int k_ports[places::KINDS] = {28380, 445, 2049, 80, 21};
    ui::Screen m;
    Scroll scroll;
    m.title = fresh_one ? "One more place" : w.name, m.sections = {"The place"}, m.buttons = {"Try it", fresh_one ? "Add it" : "Keep it"}, m.in_rows = true;
    std::string said;
    for (fresh = true;;) {
        std::vector<int> is = {KIND, NAME, HOST, FOLDER};
        if (w.kind != NXN && w.kind != NFS) is.push_back(USER), is.push_back(PASSWORD);
        is.push_back(PORT);
        const int n = (int)is.size();
        m.item = std::clamp(m.item, 0, n - 1);
        if (fresh) {
            const int on = is[m.item];
            m.rows.clear(), m.about.clear(), m.bg = S_BG, m.painted = true, m.status = {said, S_WARN};
            for (const int k : is) {
                ui::Row r;
                r.label = k == KIND ? "It speaks" : k == NAME ? "Its name here" : k == HOST ? "Address" : k == FOLDER ? w.kind == SMB ? "Shared folder" : "Folder" : k == USER ? "User" : k == PASSWORD ? "Password" : "Port";
                r.value = k == KIND ? places::k_kinds[w.kind] : k == NAME ? w.name : k == HOST ? w.host == "auto" ? "Whichever answers" : w.host.empty() ? "-" : w.host : k == FOLDER ? w.folder.empty() ? w.kind == SMB ? "any" : "all of it" : w.folder
                    : k == USER ? w.user.empty() ? "nobody" : w.user : k == PASSWORD ? w.password.empty() ? "none" : std::string(8, '*') : w.port ? std::to_string(w.port) : std::to_string(k_ports[w.kind]) + ", as usual";
                m.rows.push_back(r);
            }
            m.about.push_back({!m.in_rows ? m.section == 1 ? "Asks it for what it has, as it's written now." : m.section == 2 ? "Then its folders are gone through, to choose where the games are." : "Where it is and how it's asked."
                : on == KIND ? places::k_about[w.kind] : on == NAME ? "As it's seen in this program."
                : on == HOST ? w.kind == NXN ? "Its address in numbers, as 192.168.1.20. With none, whichever computer answers." : "Its address in numbers, as 192.168.1.20; its name does if the network knows it."
                : on == FOLDER ? w.kind == SMB ? "The shared folder's name, and one inside it if you like: games/wii. With none, all those it shares are seen." : "Where to begin in it: /games/wii. With none, everything it shows."
                : on == USER ? "Who asks. With none, as a guest, if it lets them in."
                : on == PASSWORD ? "It's written in places.txt, in this program's folder of the card, as it is: whoever has the card can read it." : "Only if it isn't the usual one. 0 is the usual one."});
            m.help = m.in_rows && on == KIND ? "Left/Right  Change      B  Back" : m.in_rows ? "A  Write it      B  Back" : "A  OK      B  Leave it as it was";
            scroll.fit(m), zones.clear(), theme::paint(c.px), ui::draw(c, m);
        }
        if (!next()) return false;
        u32 down = in.down;
        const int all = (int)(m.sections.size() + m.buttons.size());
        int step = 0;
        fresh |= scroll.keys(in, m), fresh |= down || in.moves || in.tap_x >= 0;
        if (in.tap_x >= 0) {
            const ui::Hit h = ui::hit(m, in.tap_x, in.tap_y);
            if (h.kind == ui::Hit::BACK) down |= B;
            if (h.kind == ui::Hit::BUTTON) m.section = 1 + h.index, m.in_rows = false, down |= A;
            if (h.kind == ui::Hit::SECTION) m.section = h.index, m.in_rows = false;
            if (h.kind == ui::Hit::ROW) step = h.step, down |= A * (m.in_rows && m.item == h.index && !h.step), m.in_rows = true, m.section = 0, m.item = h.index;
        }
        if (!m.in_rows) {
            if (down & B) return false;
            if (in.moves & (UP | DOWN)) m.section = (m.section + (in.moves & UP ? all - 1 : 1)) % all;
            else if (m.section == 0 && (down & A || in.moves & RIGHT)) m.in_rows = true;
            else if (down & A) {
                if (w.host.empty()) { said = "Its address is missing"; continue; }
                if (m.section == 2) return true;
                std::vector<places::Entry> in_it;
                std::string why;
                places::Got got = places::BROKE;
                if (!meanwhile(w.name, "Asking it", [&] {
                        const auto p = places::make(w);
                        if ((got = p->start())) why = p->why;
                        else if ((got = p->list("/", in_it))) why = p->why;
                    })) { if (over) return false; said = "It wasn't waited for"; continue; }
                said = got ? "No: " + why : "It answers: " + std::to_string(in_it.size()) + (in_it.size() == 1 ? " thing in it" : " things in it");
            }
            continue;
        }
        if (down & B) { m.in_rows = false, m.section = 1; continue; }
        if (in.moves & (UP | DOWN)) { m.item = (m.item + (in.moves & UP ? n - 1 : 1)) % n; continue; }
        if (!step) step = in.moves & LEFT ? -1 : in.moves & RIGHT ? 1 : 0;
        const int on = is[m.item];
        if (on == KIND) {
            if (!step && down & A) step = 1;
            if (!step) continue;
            w.kind = (places::Kind)((w.kind + places::KINDS + step) % places::KINDS), w.port = 0, said.clear();
            if (w.kind != NXN && w.host == "auto") w.host.clear();
            if (w.kind == NXN && w.host.empty()) w.host = "auto";
        } else if (down & A && host.type) {
            static const char *const k_what[] = {"", "Its name here", "Its address: 192.168.1.20, say", "The folder. None: all of it", "The user. None: a guest", "The password", "The port. 0: the usual one"};
            std::string t = on == NAME ? w.name : on == HOST ? w.host == "auto" ? "" : w.host : on == FOLDER ? w.folder : on == USER ? w.user : on == PASSWORD ? w.password : w.port ? std::to_string(w.port) : "";
            host.type(t, k_what[on]), in.held = ~0u, said.clear();
            while (!t.empty() && t.back() == ' ') t.pop_back();
            t.erase(0, std::min(t.find_first_not_of(' '), t.size()));
            if (on == NAME) { if (!t.empty()) w.name = t; }
            else if (on == HOST) {
                // (the whole of it, as others write it, does too)
                places::Where all = w;
                if (t.find("://") != t.npos && places::parse(t, all)) all.name = w.name, w = all;
                else w.host = t.empty() && w.kind == NXN ? "auto" : t;
            } else if (on == FOLDER) {
                std::replace(t.begin(), t.end(), '\\', '/');
                while (!t.empty() && t.back() == '/') t.pop_back();
                w.folder = t.empty() || t[0] == '/' ? t : "/" + t;
            } else if (on == USER) w.user = t;
            else if (on == PASSWORD) w.password = t;
            else w.port = (u16)std::clamp(atoi(t.c_str()), 0, 65535);
        }
    }
}
