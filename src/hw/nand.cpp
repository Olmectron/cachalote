// The Wii's own storage, kept in memory and in one file of the player's folder; and the settings the console would have in it.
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
static std::vector<u8> settings(bool wide) {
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
    item(3, "IPL.AR", {wide}), item(3, "IPL.ARN", {wide}), item(3, "IPL.SSV", {0}), item(3, "IPL.LNG", {1}), item(3, "IPL.PGS", {1}), item(3, "IPL.E60", {1});
    item(3, "IPL.SND", {1}), item(3, "IPL.DH", {0}), item(3, "IPL.CD", {1}), item(3, "IPL.CD2", {1}), item(3, "IPL.EULA", {1}), item(3, "IPL.UPT", {2});
    item(5, "IPL.CB", {0, 0, 0, 0}), item(5, "IPL.FRC", {0, 0, 0, 0x28}), item(2, "IPL.IDL", {0, 0}), item(2, "IPL.PC", bytes(0x4A)), item(1, "IPL.SADR", bytes(0x1007));
    item(5, "NET.WCFG", {0, 0, 0, 1}), item(5, "NET.CTPC", {0, 0, 0, 0}), item(5, "DEV.BTM", {0, 0, 0, 0}), item(5, "DEV.VIM", {0, 0, 0, 0}), item(5, "DEV.CTC", {0, 0, 0, 0}), item(3, "DEV.DSM", {1});
    item(3, "MPLS.MOVIE", {1});
    std::vector<u8> f(0x4000);
    memcpy(f.data(), "SCv0", 4), put16(&f[4], items.size());
    u32 at = 6 + 2 * (items.size() + 1);
    for (size_t k = 0; k < items.size(); k++) put16(&f[6 + 2 * k], at), std::copy(items[k].begin(), items[k].end(), f.begin() + at), at += items[k].size();
    put16(&f[6 + 2 * items.size()], at), memcpy(&f[0x3FFC], "SCed", 4);
    return f;
}
// setting.txt: the console's region, each byte mixed with a key that turns
static std::vector<u8> region(char c) {
    const char *area = c == 'J' ? "JPN" : c == 'K' ? "KOR" : c == 'E' ? "USA" : "EUR", *video = area[0] == 'E' ? "PAL" : "NTSC", *game = c == 'J' ? "JP" : c == 'K' ? "KR" : c == 'E' ? "US" : "EU";
    char t[256]{};
    snprintf(t, sizeof t, "AREA=%s\r\nMODEL=RVL-001(%s)\r\nDVD=0\r\nMPCH=0x7FFE\r\nCODE=LU\r\nSERNO=100000000\r\nVIDEO=%s\r\nGAME=%s\r\n", area, area, video, game);
    std::vector<u8> f(256);
    u32 key = 0x73B5DBFA;
    for (u32 k = 0; k < 256; k++) f[k] = t[k] ^ key, key = key << 1 | key >> 31;
    return f;
}

void Ipc::open_nand(System &s) {
    if (!s.host.saves.empty()) file = s.host.saves + "/wii.nand";
    FILE *f = file.empty() ? nullptr : fopen(file.c_str(), "rb");
    if (!f && !file.empty()) f = fopen((file + ".new").c_str(), "rb");  // (it was whole, and all but in the other's place)
    if (f) {  // each: the name's length, the name, kind, owner, rights, size, data
        u8 h[20];
        if (fread(h, 1, 8, f) == 8 && !memcmp(h, "TGWNAND1", 8)) while (fread(h, 1, 20, f) == 20) {
            Node n;
            std::string name(std::min(be32(h), 255u), 0);
            n.dir = h[4], memcpy(n.rights, h + 5, 4), n.owner = be32(h + 12), n.group = be16(h + 10), n.data.resize(std::min(be32(h + 16), 64u << 20));
            if (fread(name.data(), 1, name.size(), f) != name.size() || fread(n.data.data(), 1, n.data.size(), f) != n.data.size()) break;
            if (kept(name)) nodes[name] = std::move(n);
        }
        fclose(f);
    }
    const u32 id = s.disc ? be32(s.disc->id) : 0x48414F41;
    char dir[64];
    snprintf(dir, sizeof dir, "/title/00010000/%08x/data", id);
    for (const std::string d : {"/shared2/sys", "/title/00000001/00000002/data", "/tmp", "/shared1", "/sys", "/ticket", "/import", "/meta", (const char *)dir}) make_dirs(d);
    nodes["/shared2/sys/SYSCONF"].data = settings(s.wide);
    nodes["/title/00000001/00000002/data/setting.txt"].data = region(s.disc ? s.disc->id[3] : 'E');
}
void Ipc::save_nand(Worker &worker) {
    if (!dirty || file.empty()) return;
    dirty = false;
    std::map<std::string, Node> nodes;
    for (const auto &n : this->nodes) if (kept(n.first)) nodes.insert(n);
    worker.post([this, file = file, nodes = std::move(nodes)] {
    const std::string part = file + ".new";
    FILE *f = fopen(part.c_str(), "wb");
    if (!f) return void(not_written = true);
    bool ok = fwrite("TGWNAND1", 1, 8, f) == 8;
    for (const auto &[name, n] : nodes) {
        u8 h[20]{};
        put32(h, name.size()), h[4] = n.dir, memcpy(h + 5, n.rights, 4), put16(h + 10, n.group), put32(h + 12, n.owner), put32(h + 16, n.data.size());
        ok = ok && fwrite(h, 1, 20, f) == 20 && fwrite(name.data(), 1, name.size(), f) == name.size();
        // (a little at a time: while the card writes, who wants to read from it waits)
        for (size_t k = 0; ok && k < n.data.size(); k += 1 << 17) { const size_t part = std::min<size_t>(1 << 17, n.data.size() - k); ok = fwrite(&n.data[k], 1, part, f) == part; }
    }
    if (fclose(f) || !ok) return LOG("[nand] %s wasn't written whole\n", part.c_str()), void(not_written = true);
    remove(file.c_str());
    if (rename(part.c_str(), file.c_str())) not_written = true;
    });
}

// ---- the file system's requests; -101 an argument, -105 it's there already, -106 it isn't
s32 Ipc::fs_open(u32 &fd, const std::string &path, u32 mode) {
    const auto it = nodes.find(path);
    if (it == nodes.end()) return -106;
    if (it->second.dir) return -101;
    devices[fd] = {path, 0, mode, true};
    return fd;
}
s32 Ipc::fs(System &s, u32 what, u32 in, u32 in_size, u32 out, u32 room) {
    u8 *i = s.is_ram(in, in_size) ? s.ram(in) : nullptr, *o = room && s.is_ram(out, room) ? s.ram(out) : nullptr;
    auto name = [&](u32 at) { return std::string((const char *)i + at, strnlen((const char *)i + at, 64)); };
    switch (what) {
        case 2: if (o && room >= 28) for (u32 k = 0; k < 7; k++) put32(o + 4 * k, k_space[k]); return 0;
        case 3: case 9: {  // a folder, a file: owner, group, name, rights
            if (!i || in_size < 0x4A) return -101;
            const std::string p = name(6);
            if (nodes.count(p)) return -105;
            const auto up = nodes.find(parent(p));
            if (up == nodes.end() || !up->second.dir) return -106;
            Node &n = nodes[p];
            touch(p), n.dir = what == 3, n.owner = be32(i), n.group = be16(i + 4), memcpy(n.rights, i + 0x46, 4);
            return 0;
        }
        case 5: case 6: {
            if (!i || in_size < (what == 5 ? 0x4A : 1)) return -101;
            const std::string p = name(what == 5 ? 6 : 0);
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
            if (!nodes.count(p)) return -106;
            touch(p), std::erase_if(nodes, [&](const auto &n) { return n.first == p || n.first.compare(0, p.size() + 1, p + "/") == 0; });
            return 0;
        }
        case 8: {
            if (!i || in_size < 128) return -101;
            const std::string from = name(0), to = name(64);
            if (!nodes.count(from)) return -106;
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
    std::vector<u8> &d = it->second.data;
    switch (cmd) {
        case 3: {
            const u32 n = f.at < d.size() ? std::min<u32>(a1, d.size() - f.at) : 0;
            if (n && !s.is_ram(a0, n)) return -101;
            if (n) memcpy(s.ram(a0), &d[f.at], n);
            return f.at += n, n;
        }
        case 4:
            if (!(f.mode & 2)) return -102;
            if (!s.is_ram(a0, a1) || f.at + (u64)a1 > 64 << 20) return -101;
            if (f.at + a1 > d.size()) d.resize(f.at + a1);
            memcpy(d.data() + f.at, s.ram(a0), a1), f.at += a1, touch(f.name);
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
