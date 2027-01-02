// The Wii's own storage, kept in memory and in one file of the player's folder; and the settings the console would have in it.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>

#include "ios.h"

using Ipc = System::Ipc;

// a block's bytes; blocks free, used, bad and kept apart; names free and used
constexpr u32 k_space[7] = {0x4000, 0x5DEC, 0x1DD4, 0x10, 0x2F0, 0x146B, 0x394};

static std::string parent(const std::string &p) { return p.substr(0, p.rfind('/')); }

void Ipc::make_dirs(const std::string &path) {
    for (size_t k = path.find('/', 1);; k = path.find('/', k + 1)) {
        nodes[path.substr(0, k)].dir = true;
        if (k == std::string::npos) return;
    }
}

// SYSCONF: "SCv0", how many, where each is, then the items: 3 bits of kind and 5 of the name's length, the name, the value
using wii_video::european;
static std::vector<u8> settings(bool wide, bool pal60, bool progressive, u8 language) {
    std::vector<std::vector<u8>> items;
    auto item = [&](u32 kind, const char *name, std::vector<u8> v) {
        const u32 n = strlen(name);
        std::vector<u8> i{(u8)(kind << 5 | (n - 1))};
        i.insert(i.end(), name, name + n);
        if (kind == 1) i.push_back((v.size() - 1) >> 8);
        if (kind <= 2) i.push_back(v.size() - 1);
        i.insert(i.end(), v.begin(), v.end()), items.push_back(i);
    };
    auto bytes = [](u32 n) { return std::vector<u8>(n); };
    std::vector<u8> known = bytes(0x461);  // the remotes the console knows: how many, then an address (first byte first) and a name for each
    known[0] = 4;
    for (u32 k = 0; k < 4; k++) {
        const u8 address[6] = {0x00, 0x1B, 0x79, 0x19, 0x02, (u8)k};
        memcpy(&known[1 + 70 * k], address, 6), strcpy((char *)&known[7 + 70 * k], "Nintendo RVL-CNT-01");
    }
    item(1, "BT.DINF", known), item(1, "BT.CDIF", bytes(0x205));
    item(5, "BT.SENS", {0, 0, 0, 2}), item(3, "BT.BAR", {1}), item(3, "BT.SPKV", {0x58}), item(3, "BT.MOT", {1});
    item(2, "IPL.NIK", {0, 'P', 0, 'l', 0, 'a', 0, 'y', 0, 'e', 0, 'r', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    item(3, "IPL.AR", {wide}), item(3, "IPL.ARN", {wide}), item(3, "IPL.SSV", {0}), item(3, "IPL.LNG", {language}), item(3, "IPL.PGS", {progressive}), item(3, "IPL.E60", {pal60});  // (an American game may take that last one for its word)
    item(3, "IPL.SND", {1}), item(3, "IPL.DH", {0}), item(3, "IPL.CD", {1}), item(3, "IPL.CD2", {1}), item(3, "IPL.EULA", {1}), item(3, "IPL.UPT", {2});
    item(5, "IPL.CB", {0, 0, 0, 0}), item(5, "IPL.FRC", {0, 0, 0, 0x28}), item(2, "IPL.IDL", {0, 0}), item(2, "IPL.PC", bytes(0x4A)), item(1, "IPL.SADR", bytes(0x1007));
    item(5, "NET.WCFG", {0, 0, 0, 1}), item(5, "NET.CTPC", {0, 0, 0, 0}), item(5, "DEV.BTM", {0, 0, 0, 0}), item(5, "DEV.VIM", {0, 0, 0, 0}), item(5, "DEV.CTC", {0, 0, 0, 0}), item(3, "DEV.DSM", {1});
    item(7, "MPLS.MOVIE", {1});  // (what's shown the first time a Motion Plus is wanted, by another program of the disc: seen)
    std::vector<u8> f(0x4000);
    memcpy(f.data(), "SCv0", 4), put16(&f[4], items.size());
    u32 at = 6 + 2 * (items.size() + 1);
    for (size_t k = 0; k < items.size(); k++) put16(&f[6 + 2 * k], at), std::copy(items[k].begin(), items[k].end(), f.begin() + at), at += items[k].size();
    put16(&f[6 + 2 * items.size()], at), memcpy(&f[0x3FFC], "SCed", 4);
    return f;
}
// setting.txt: the console's region, each byte mixed with a key that turns
static std::vector<u8> region(char c) {
    const char *area = c && strchr("KQT", c) ? "KOR" : c == 'J' ? "JPN" : c == 'W' ? "TWN" : european(c) ? "EUR" : "USA", *video = area[0] == 'E' ? "PAL" : "NTSC", *game = area[0] == 'K' ? "KR" : c == 'J' ? "JP" : c == 'W' ? "TW" : area[0] == 'E' ? "EU" : "US";
    char t[256]{};
    snprintf(t, sizeof t, "AREA=%s\r\nMODEL=RVL-001(%s)\r\nDVD=0\r\nMPCH=0x7FFE\r\nCODE=LU\r\nSERNO=100000000\r\nVIDEO=%s\r\nGAME=%s\r\n", area, area, video, game);
    std::vector<u8> f(256);
    u32 key = 0x73B5DBFA;
    for (u32 k = 0; k < 256; k++) f[k] = t[k] ^ key, key = key << 1 | key >> 31;
    return f;
}

// What the console's menu makes for the messages between consoles, as they are before any: the settings, twice; both mailboxes' lists; the friends, and their
// keys; what's to be fetched. A game that finds none takes the storage for a broken one
static void make_messages(std::map<std::string, Ipc::Node> &nodes) {
    const std::string at = "/shared2/wc24/";
    auto file = [&](const char *name, u32 size, std::initializer_list<u32> words) {
        std::vector<u8> f(size);
        u32 k = 0;
        for (u32 w : words) put32(&f[4 * k++], w);
        if (!nodes.count(at + name)) nodes[at + name].data = f;
    };
    constexpr u32 k_settings = 0x57634366, k_mail = 0x57635466, k_friends = 0x5763466C, k_keys = 0x57634673, k_fetch = 0x5763446C;  // "WcCf", "WcTf", "WcFl", "WcFs", "WcDl"
    std::vector<u8> f(0x400);
    put32(&f[0], k_settings), put32(&f[4], 8);
    u32 sum = 0;
    for (u32 k = 0; k < 0xFF; k++) sum += be32(&f[4 * k]);
    put32(&f[0x3FC], sum);
    for (const char *n : {"nwc24msg.cfg", "nwc24msg.cbk"}) if (!nodes.count(at + n)) nodes[at + n].data = f;
    file("mbox/wc24send.ctl", 0x4000, {k_mail, 4, 0, 127, 0, 0x4000, 1, 0x80});
    file("mbox/wc24recv.ctl", 0x8000, {k_mail, 4, 0, 255, 0, 0x8000, 1, 0x80});
    file("mbox/wc24send.mbx", 0x4000, {}), file("mbox/wc24recv.mbx", 0x4000, {});  // (they only have to be there)
    file("nwc24fl.bin", 0x40 + 100 * 8 + 100 * 0x140, {k_friends, 2, 100, 0});
    file("nwc24fls.bin", 0x40 + 100 * 0x90, {k_keys, 2, 100, 0});
    file("nwc24dl.bin", 0x80 + 32 * 0x10 + 120 * 0x200, {k_fetch, 1, 0, 0, 0x00200008, 0x00780000});
}

// The file: "TGWNAND2", then what changed each time, one after the other: "MORE", its bytes, their sum, and they. For each name that changed, 0 and the
// name if it's gone; or 1, the name, kind, rights, group, owner, size, how many of its pieces are here, and each: which, or that with its highest bit for one of
// zeros, and its bytes. (Names: their length in 2 bytes first.) Before 0.1.1 it was all written each time: "TGWNAND1" and for each the name's length,
// kind, rights, group, owner, size, the name and the data; what changed goes after that too.
bool Ipc::read_nand(const std::string &path, std::map<std::string, Node> &to, u64 &good) {
    FILE *f = open_file(path.c_str(), "rb");
    if (!f) return false;
    std::vector<u8> d;
    u8 h[20];
    good = 0;
    bool more = fread(h, 1, 8, f) == 8 && !memcmp(h, "TGWNAND", 7);
    if (more) good = 8;
    for (bool old = more && h[7] == '1'; more && fread(h, 1, 16, f) == 16;) {
        if (memcmp(h, "MORE", 4)) {
            if (!old || fread(h + 16, 1, 4, f) != 4) break;
            Node n;
            std::string name(std::min(be32(h), 255u), 0);
            n.dir = h[4], memcpy(n.rights, h + 5, 4), n.owner = be32(h + 12), n.group = be16(h + 10), d.resize(std::min(be32(h + 16), 64u << 20));
            if (fread(name.data(), 1, name.size(), f) != name.size() || fread(d.data(), 1, d.size(), f) != d.size()) break;
            n.data = d, good += 20 + name.size() + d.size(), to[name] = std::move(n);
            continue;
        }
        u64 sum;
        memcpy(&sum, h + 8, 8), d.resize(std::min(be32(h + 4), 128u << 20));
        if (fread(d.data(), 1, d.size(), f) != d.size() || sum_of(d.data(), d.size()) != sum) break;  // (cut short: as if it had never been)
        good += 16 + d.size();
        const u8 *p = d.data(), *const end = p + d.size();
        while (p + 3 <= end) {
            const bool here = *p;
            const std::string name((const char *)p + 3, std::min<size_t>(be16(p + 1), end - p - 3));
            p += 3 + name.size();
            if (!here) { to.erase(name); continue; }
            if (p + 19 > end) break;
            Node &n = to[name];
            n.dir = p[0], memcpy(n.rights, p + 1, 4), n.group = be16(p + 5), n.owner = be32(p + 7), n.data.resize(std::min(be32(p + 11), 64u << 20));
            for (u32 left = be32(p + 15), k = (p += 19, 0); k < left && p + 4 <= end; k++) {
                const u32 which = be32(p) & 0x7FFFFFFF, at = which * Blocks::SIZE, size = which < n.data.at.size() ? std::min(Blocks::SIZE, n.data.size() - at) : 0;
                const bool zeros = be32(p) >> 31;
                p += 4;
                if (zeros) { if (size) n.data.at[which] = nullptr; continue; }
                if (!size || p + size > end) { p = end; break; }
                n.data.write(at, p, size), p += size;
            }
        }
    }
    fclose(f);
    return good;
}
std::vector<u8> Ipc::changes(const std::map<std::string, Node> &from, const std::map<std::string, Node> &to) {
    std::vector<u8> d;
    const auto put = [&](u64 v, u32 n) { while (n--) d.push_back(v >> 8 * n); };
    const auto name = [&](u32 here, const std::string &s) { put(here, 1), put(s.size(), 2), d.insert(d.end(), s.begin(), s.end()); };
    for (const auto &[s, n] : from) if (!to.count(s)) name(0, s);
    for (const auto &[s, n] : to) {
        const auto it = from.find(s);
        const Node *was = it == from.end() ? nullptr : &it->second;
        std::vector<u32> which;
        static const std::shared_ptr<const Blocks::Piece> none;
        for (u32 k = 0; k < n.data.at.size(); k++) if (!Blocks::same(n.data.at[k], was && k < was->data.at.size() ? was->data.at[k] : none)) which.push_back(k);
        if (was && which.empty() && was->dir == n.dir && !memcmp(was->rights, n.rights, 4) && was->group == n.group && was->owner == n.owner && was->data.size() == n.data.size()) continue;
        name(1, s), put(n.dir, 1), d.insert(d.end(), n.rights, n.rights + 4), put(n.group, 2), put(n.owner, 4), put(n.data.size(), 4), put(which.size(), 4);
        for (const u32 k : which) {
            const u8 *p = n.data.at[k] ? n.data.at[k]->data() : nullptr;
            const bool zeros = !p || Blocks::zeros(p, Blocks::SIZE);
            put(k | (u32)zeros << 31, 4);
            if (!zeros) d.insert(d.end(), p, p + std::min(Blocks::SIZE, n.data.size() - k * Blocks::SIZE));
        }
    }
    return d;
}
static bool write_more(FILE *f, const std::vector<u8> &d) {
    u8 h[16] = {'M', 'O', 'R', 'E'};
    const u64 sum = sum_of(d.data(), d.size());
    put32(h + 4, d.size()), memcpy(h + 8, &sum, 8);
    bool ok = fwrite(h, 1, 16, f) == 16;
    // (a little at a time: while the card writes, who wants to read from it waits)
    for (size_t k = 0; ok && k < d.size(); k += 1 << 16) { const size_t part = std::min<size_t>(1 << 16, d.size() - k); ok = fwrite(&d[k], 1, part, f) == part; }
    return ok;
}
bool Ipc::write_whole(const std::string &path, const std::map<std::string, Node> &nodes, u64 &good) {
    const std::string part = path + ".new";
    const std::vector<u8> d = changes({}, nodes);
    FILE *f = fopen(part.c_str(), "wb");
    if (!f) return false;
    const bool ok = fwrite("TGWNAND2", 1, 8, f) == 8 && write_more(f, d);
    if (fclose(f) || !ok) return LOG("[nand] %s wasn't written whole\n", part.c_str()), false;
    remove(path.c_str());
    if (rename(part.c_str(), path.c_str())) return false;
    return good = 24 + d.size(), true;
}
// ---- the titles' folders
std::string Ipc::title_of(const Disc *d) {
    char t[64];
    return snprintf(t, sizeof t, "/title/%08x/%08x", d && d->installed ? d->installed->high : 0x00010000, d ? be32(d->id) : 0x48414F41), t;
}
std::string Ipc::place(const std::string &name) {
    std::string s;
    for (size_t k = 1; k <= name.size();) {
        const size_t e = std::min(name.find('/', k), name.size());
        s += "/" + saves::to_file(name.substr(k, e - k)), k = e + 1;
    }
    return s;
}
void Ipc::read_title(const std::string &folder, const std::string &title, const std::map<std::string, Node> &file, std::map<std::string, Node> &to) {
    std::vector<std::pair<std::string, std::string>> left{{title, folder + place(title)}};
    while (!left.empty()) {
        const auto [name, at] = left.back();
        left.pop_back(), saves::finish(at);
        for (const auto &[n, is_folder] : saves::names_in(at)) {
            if (name == title && n != "data") continue;  // (its programs, if somebody brought them too)
            const std::string whole = name + "/" + saves::from_file(n);
            std::vector<u8> d;
            if (!is_folder && !saves::read_all(at + "/" + n, d)) { LOG("[saves] %s can't be read\n", whole.c_str()); continue; }
            Node &x = to[whole];
            if (const auto r = file.find(k_rights + whole); r != file.end()) x = r->second;
            if ((x.dir = is_folder)) left.push_back({whole, at + "/" + n});
            else x.data = d;
        }
    }
}
void Ipc::bring(const std::string &name) {
    if (folder.empty() || !of_title(name + "/")) return;
    const std::string title = name.substr(0, 24);
    // (playing together all must have the same: this one's, that all were given)
    if (title != own && same_for_all) return;
    if (!looked.insert(title).second) return;
    std::map<std::string, Node> there;
    read_title(folder, title, written_rights, there);
    if (there.empty()) return;
    if (title != own) LOG("[saves] another title's are asked for: %s\n", title.c_str());
    make_dirs(title);
    for (auto &n : there) nodes.insert(n);
    const std::lock_guard l(folders);
    on_card.merge(there);
}
// A file of before 0.1.3 has them all in it: they go to their folders, those that aren't there yet, and it's left with another name
bool Ipc::to_folders() {
    std::set<std::string> titles;
    for (const auto &[n, x] : written) if (of_title(n)) titles.insert(n.substr(0, 24));
    if (!titles.empty()) {
        struct stat st;
        for (const std::string &t : titles) {
            const std::string at = folder + place(t), part = at + "/data~part";
            if (!stat((at + "/data").c_str(), &st)) { LOG("[saves] %s: there's one of its own already\n", t.c_str()); continue; }
            bool ok = true, any = false;
            saves::make_folders(part);
            for (const auto &[n, x] : written) {
                if (n.compare(0, 30, t + "/data/")) continue;
                const std::string to = part + place(n.substr(29));
                if (x.dir) { saves::make_folders(to); continue; }
                std::vector<u8> d(x.data.size());
                x.data.read(0, d.data(), d.size()), saves::make_folders(to.substr(0, to.rfind('/')));
                ok = ok && saves::write_all(to, {{d.data(), (u32)d.size()}}), any = true;
            }
            if (!any) { rmdir(part.c_str()), rmdir(at.c_str()); continue; }
            if (!ok || rename(part.c_str(), (at + "/data").c_str())) return LOG("[saves] %s can't be put in a folder of its own: they stay in one file\n", t.c_str()), folder.clear(), false;
            LOG("[saves] %s: from one file to %s/data\n", t.c_str(), at.c_str());
        }
        std::string to = file + ".old";
        for (u32 k = 2; !stat(to.c_str(), &st); k++) to = file + ".old" + std::to_string(k);
        std::map<std::string, Node> rest;
        for (const auto &[n, x] : written) {
            if (!of_title(n)) { rest[n] = x; continue; }
            Node &r = rest[k_rights + n];
            r = x, r.data = Blocks();
        }
        if (!rename(file.c_str(), to.c_str())) write_whole(file, rest, good);
        written = std::move(rest);
    }
    for (const auto &[n, x] : written) if (!n.compare(0, 2, k_rights)) written_rights[n] = x;
    return true;
}
bool Ipc::write_folders(const std::map<std::string, Node> &now) {
    const std::lock_guard l(folders);
    bool ok = true;
    static const std::shared_ptr<const Blocks::Piece> none;
    // What's new first, and only then what's gone goes: a file with another name now is never in neither
    for (const auto &[name, n] : now) {
        const auto it = on_card.find(name);
        const Node *const was = it == on_card.end() || it->second.dir != n.dir ? nullptr : &it->second;
        const std::string at = folder + place(name);
        if (n.dir) { if (!was) saves::make_folders(at), on_card[name] = n; continue; }
        const auto bytes = [&](u32 k) { return n.data.at[k] ? n.data.at[k]->data() : nullptr; };
        const auto length = [&](u32 k) { return std::min(Blocks::SIZE, n.data.size() - k * Blocks::SIZE); };
        std::vector<saves::Part> some;
        saves::Parts all;
        for (u32 k = 0; k < n.data.at.size(); k++) {
            all.push_back({bytes(k), length(k)});
            if (was && was->data.size() == n.data.size() && !Blocks::same(n.data.at[k], was->data.at[k])) some.push_back({k * Blocks::SIZE, bytes(k), length(k)});
        }
        if (was && was->data.size() == n.data.size()) {
            if (some.empty()) continue;
            if (2 * some.size() <= all.size() && saves::write_some(at, some)) { on_card[name] = n; continue; }
        }
        if (!was) saves::make_folders(at.substr(0, at.rfind('/')));
        if (saves::write_all(at, all)) on_card[name] = n; else ok = false;
    }
    for (auto it = on_card.end(); it != on_card.begin();) {  // (what's in a folder before it)
        --it;
        if (now.count(it->first)) continue;
        const std::string at = folder + place(it->first);
        if (it->second.dir ? rmdir(at.c_str()) : remove(at.c_str())) LOG("[saves] %s can't be taken out\n", at.c_str());
        it = on_card.erase(it);
    }
    return ok;
}
std::vector<u8> Ipc::whole(const std::string &home, const std::string &saves, const std::string &title) {
    std::map<std::string, Node> file, to;
    u64 good = 0;
    if (!saves.empty()) read_nand(saves + "/wii.nand", file, good);
    if (!home.empty()) read_title(home + "/Wii", title, file, to);
    const bool apart = !to.empty();
    if (apart) for (std::string at : {title.substr(0, 6), title.substr(0, 15), title}) to[at].dir = true;
    for (const auto &[n, x] : file) if (kept(n) && n.compare(0, 2, k_rights) && !(apart && of_title(n))) to.insert({n, x});
    if (to.empty()) return {};
    const std::vector<u8> d = changes({}, to);
    std::vector<u8> v(24 + d.size());
    const u64 sum = sum_of(d.data(), d.size());
    memcpy(&v[0], "TGWNAND2MORE", 12), put32(&v[12], d.size()), memcpy(&v[16], &sum, 8), std::copy(d.begin(), d.end(), v.begin() + 24);
    return v;
}
void Ipc::open_nand(System &s) {
    if (!s.host.saves.empty()) file = s.host.saves + "/wii.nand";
    if (!file.empty() && (read_nand(file, written, good) || read_nand(file + ".new", written, good))) {  // (.new: it was whole, and all but in the other's place)
        u64 live = 0;
        std::erase_if(written, [](const auto &n) { return !kept(n.first); });
        for (const auto &n : written) for (const auto &p : n.second.data.at) if (p) live += Blocks::SIZE;
        if (good > (2 << 20) + 3 * live) write_whole(file, written, good);  // (what changed since long ago, or a file of before 0.1.1)
    }
    own = title_of(s.disc), same_for_all = s.same;
    if (!s.host.home.empty() && s.disc) folder = s.host.home + "/Wii", to_folders();
    for (const auto &n : written) if (n.first.compare(0, 2, k_rights)) nodes.insert(n);
    bring(own + "/data");
    const std::string dir = own + "/data";
    for (const std::string d : {"/shared2/sys", "/title/00000001/00000002/data", "/tmp", "/shared1", "/shared2/wc24/mbox", "/shared2/menu/FaceLib", "/sys", "/ticket", "/import", "/meta", dir.c_str()}) make_dirs(d);
    const auto video = s.same ? wii_video::Preferences{} : s.video_prefs;  // shared sessions keep stock settings on all peers
    const bool e60 = video.e60(s.disc ? s.disc->id[3] : 'E');
    nodes["/shared2/sys/SYSCONF"].data = settings(s.wide, e60, video.progressive, language::on_wii(s.language));
    make_messages(nodes);
    // (playing together all must have the same: what the room's console had, or ours)
    // (or those of a Wii, if their owner has brought them)
    std::vector<u8> theirs;
    if (Node &miis = nodes["/shared2/menu/FaceLib/RFL_DB.dat"]; !folder.empty() && !s.same && saves::read_all(folder + "/shared2/menu/FaceLib/RFL_DB.dat", theirs) && theirs.size() == 0xBE6C0
                                                                && !memcmp(theirs.data(), "RNOD", 4)) miis.data = theirs;
    else if (!miis.data.size() || (!s.same && !s.host.miis.empty())) {
        std::vector<u8> was(miis.data.size());
        miis.data.read(0, was.data(), was.size());
        miis.data = mii_file(s.same ? std::vector<Mii>() : s.host.miis, &was);
    }
    nodes["/title/00000001/00000002/data/setting.txt"].data = region(s.disc ? s.disc->id[3] : 'E');
}
void Ipc::save_nand(Worker &worker) {
    if (!dirty || file.empty()) return;
    dirty = false;
    std::map<std::string, Node> nodes, titles;
    for (const auto &n : this->nodes) if (kept(n.first)) {
        if (folder.empty() || !of_title(n.first)) { nodes.insert(n); continue; }
        titles.insert(n);
        Node &r = nodes[k_rights + n.first];
        r = n.second, r.data = Blocks();
    }
    worker.post([this, nodes = std::move(nodes), titles = std::move(titles)]() mutable {
        if (!folder.empty() && !write_folders(titles)) not_written = true;
        const std::vector<u8> d = changes(written, nodes);
        if (d.empty()) return;
        FILE *f = good ? fopen(file.c_str(), "r+b") : nullptr;
        if (!f) return write_whole(file, nodes, good) ? void(written = std::move(nodes)) : void(not_written = true);
        fseek(f, 0, SEEK_END);
        bool ok = (u64)ftell(f) == good || !ftruncate(fileno(f), good);  // (an end cut short goes)
        ok = ok && !fseek(f, good, SEEK_SET) && write_more(f, d);
        if (fclose(f) || !ok) return LOG("[nand] %s wasn't written whole\n", file.c_str()), void(not_written = true);
        good += 16 + d.size(), written = std::move(nodes);
    });
}

// ---- the file system's requests; -101 an argument, -105 it's there already, -106 it isn't
s32 Ipc::fs_open(u32 &fd, const std::string &path, u32 mode) {
    bring(path);
    const auto it = nodes.find(path);
    if (it == nodes.end()) return -106;
    if (it->second.dir) return -101;
    devices[fd] = {path, 0, mode, true};
    return fd;
}
s32 Ipc::fs(System &s, u32 what, u32 in, u32 in_size, u32 out, u32 room) {
    u8 *i = s.is_ram(in, in_size) ? s.ram(in) : nullptr, *o = room && s.is_ram(out, room) ? s.ram(out) : nullptr;
    auto name = [&](u32 at) { return i && at < in_size ? std::string((const char *)i + at, strnlen((const char *)i + at, std::min(64u, in_size - at))) : std::string(); };
    switch (what) {
        case 2: if (o && room >= 28) for (u32 k = 0; k < 7; k++) put32(o + 4 * k, k_space[k]); return 0;
        case 3: case 9: {  // a folder, a file: owner, group, name, rights
            if (!i || in_size < 0x4A) return -101;
            const std::string p = name(6);
            if (bring(p), nodes.count(p)) return -105;
            const auto up = nodes.find(parent(p));
            if (up == nodes.end() || !up->second.dir) return -106;
            Node &n = nodes[p];
            touch(p), n.dir = what == 3, n.owner = be32(i), n.group = be16(i + 4), memcpy(n.rights, i + 0x46, 4);
            return 0;
        }
        case 5: case 6: {
            if (!i || in_size < (what == 5 ? 0x4A : 1)) return -101;
            const std::string p = name(what == 5 ? 6 : 0);
            bring(p);
            const auto it = nodes.find(p);
            if (it == nodes.end()) return -106;
            Node &n = it->second;
            if (what == 5) { touch(p), n.owner = be32(i), n.group = be16(i + 4), memcpy(n.rights, i + 0x46, 4); return 0; }
            if (!o || room < 0x4A) return -101;
            memset(o, 0, room), put32(o, n.owner), put16(o + 4, n.group), snprintf((char *)o + 6, 64, "%s", p.c_str()), memcpy(o + 0x46, n.rights, 4);
            return 0;
        }
        case 7: {
            if (!i) return -101;
            const std::string p = name(0);
            if (bring(p), !nodes.count(p)) return -106;
            touch(p), std::erase_if(nodes, [&](const auto &n) { return n.first == p || n.first.compare(0, p.size() + 1, p + "/") == 0; });
            return 0;
        }
        case 8: {
            if (!i || in_size < 128) return -101;
            const std::string from = name(0), to = name(64);
            if (bring(from), bring(to), !nodes.count(from)) return -106;
            if (from == to) return 0;
            touch(from), touch(to);
            std::erase_if(nodes, [&](const auto &n) { return n.first == to || n.first.compare(0, to.size() + 1, to + "/") == 0; });
            std::map<std::string, Node> moved;
            for (auto it = nodes.begin(); it != nodes.end();) {
                if (it->first != from && it->first.compare(0, from.size() + 1, from + "/")) { ++it; continue; }
                moved[to + it->first.substr(from.size())] = std::move(it->second), it = nodes.erase(it);
            }
            nodes.merge(moved);
            for (auto &d : devices) if (d.second.file && d.second.name == from) d.second.name = to;
            return 0;
        }
        case 10: return 0;
    }
    return 0;
}
s32 Ipc::fs_vectors(System &s, u32 what, u32 ins, u32 outs, const std::function<std::pair<u32, u32>(u32)> &vec) {
    const auto [at, len] = vec(0);
    if (!ins || !s.is_ram(at, len)) return -101;
    const std::string p((const char *)s.ram(at), strnlen((const char *)s.ram(at), std::min(len, 64u)));
    bring(p);
    auto put = [&](u32 k, u32 v) { const u32 to = vec(k).first; if (s.is_ram(to, 4)) put32(s.ram(to), v); };
    if (what == 4) {  // a folder's names: in a path (and how many fit); out the names, how many
        const auto it = nodes.find(p);
        if (it == nodes.end()) return -106;
        if (!it->second.dir) return -101;
        std::string all;
        u32 n = 0;
        const u32 most = ins > 1 && s.is_ram(vec(1).first, 4) ? be32(s.ram(vec(1).first)) : ~0u;
        for (auto k = nodes.upper_bound(p + "/"); k != nodes.end() && !k->first.compare(0, p.size() + 1, p + "/"); ++k)
            if (k->first.find('/', p.size() + 1) == std::string::npos && n < most) all += k->first.substr(p.size() + 1) + '\0', n++;
        if (ins > 1) {
            const auto [to, room] = vec(2);
            if (s.is_ram(to, room)) memcpy(s.ram(to), all.data(), std::min<size_t>(room, all.size()));
        }
        put(ins + outs - 1, n);
        return 0;
    }
    if (what == 12) {  // how much a folder holds: blocks of 16 KB, and names
        u32 blocks = 0, n = 0;
        for (const auto &[name, x] : nodes) if (name == p || !name.compare(0, p.size() + 1, p + "/")) blocks += (x.data.size() + 0x3FFF) >> 14, n++;
        if (!n) return -106;
        put(ins, blocks), put(ins + 1, n);
        return 0;
    }
    LOG("[ios] /dev/fs: vectors, %x\n", what);
    return 0;
}
s32 Ipc::fs_file(System &s, Open &f, u32 cmd, u32 a0, u32 a1, u32 out, u32 room) {
    const auto it = nodes.find(f.name);
    if (it == nodes.end()) return -106;
    Blocks &d = it->second.data;
    switch (cmd) {
        case 3: {
            const u32 n = f.at < d.size() ? std::min<u32>(a1, d.size() - f.at) : 0;
            if (n && !s.is_ram(a0, n)) return -101;
            d.read(f.at, s.ram(a0), n);
            return f.at += n, n;
        }
        case 4:
            if (!(f.mode & 2)) return -102;
            if (!s.is_ram(a0, a1) || f.at + (u64)a1 > 64 << 20) return -101;
            d.write(f.at, s.ram(a0), a1), f.at += a1, touch(f.name);
            return a1;
        case 5: {
            const s64 to = (s32)a0 + (a1 == 0 ? 0 : a1 == 1 ? (s64)f.at : (s64)d.size());
            if (to < 0 || to > (s64)d.size()) return -101;
            return f.at = to;
        }
        case 6:
            if (room >= 8 && s.is_ram(out, 8)) put32(s.ram(out), d.size()), put32(s.ram(out) + 4, f.at);
            return 0;
    }
    return -101;
}
