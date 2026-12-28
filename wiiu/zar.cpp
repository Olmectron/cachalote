// .wua: an archive of a title's folders, decrypted. 64 KB blocks, each packed with zstd unless that made it no smaller; at its end, where each
// block is (sixteen by one place and their sizes), the names, the tree (sorted, so a name is found by halves; we just look), and where all that is.
#include "zar.h"

#include <dirent.h>
#include <sys/stat.h>
#include <strings.h>

#include <algorithm>
#include <mutex>

#include "../src/disc/parts.h"
#include "../src/disc/zstd.h"

namespace {
constexpr u32 BLOCK = 65536, KEPT = 24;

struct Archive {
    Image image;
    std::vector<u8> places, names, tree;
    struct Kept { u64 block = ~0ull; u32 used = 0; std::vector<u8> bytes; } kept[KEPT];
    u32 clock = 0;
    std::mutex mutex;
    u64 packed = 0;  // where the blocks begin

    struct Node { u32 name, a, b, c; bool file() const { return name >> 31; } u64 at() const { return a | (u64)(c & 0xFFFF) << 32; } u64 size() const { return b | (u64)(c >> 16) << 32; } };
    Node node(u32 n) const { const u8 *p = &tree[16 * n]; return {be32(p), be32(p + 4), be32(p + 8), be32(p + 12)}; }
    std::string name(const Node &n) const {
        const u32 o = n.name & 0x7FFFFFFF;
        if (o >= names.size()) return {};
        u32 len = names[o] & 0x7F, from = o + 1;
        if (names[o] & 0x80) len |= names[o + 1] << 7, from++;
        return from + len <= names.size() ? std::string((const char *)&names[from], len) : std::string();
    }
    bool open(const std::string &path, std::string &why) {
        u8 foot[144];
        if (!image.open(path) || image.size < sizeof foot || !image.read(image.size - sizeof foot, foot, sizeof foot)) return why = "The file can't be read.", false;
        if (be32(foot + 140) != 0x169F52D6 || be64(foot + 128) != image.size) return why = "It isn't a whole .wua file.", false;
        std::vector<u8> *const to[3] = {&places, &names, &tree};
        packed = be64(foot);
        for (u32 k = 0; k < 3; k++) {
            const u64 at = be64(foot + 16 * (k + 1)), n = be64(foot + 16 * (k + 1) + 8);
            if (at > image.size || n > 1 << 28) return why = "The file is damaged.", false;
            to[k]->resize(n), image.read(at, to[k]->data(), (u32)n);
        }
        return tree.size() >= 16 || (why = "The file is empty.", false);
    }
    const u8 *block(u64 n) {
        Kept *old = kept;
        for (Kept &k : kept) {
            if (k.block == n) return k.used = ++clock, k.bytes.data();
            if (k.used < old->used) old = &k;
        }
        const u64 r = n / 16 * 40;
        if (r + 40 > places.size()) return nullptr;
        u64 from = packed + be64(&places[r]);
        for (u32 k = 0; k < n % 16; k++) from += be16(&places[r + 8 + 2 * k]) + 1u;
        const u32 size = be16(&places[r + 8 + 2 * (n % 16)]) + 1u;
        std::vector<u8> in(size);
        if (!image.read(from, in.data(), size)) return nullptr;
        old->block = ~0ull, old->bytes.clear();
        if (size == BLOCK) old->bytes.swap(in);
        else if (!zstd_decode(in.data(), size, old->bytes) || old->bytes.size() != BLOCK) return nullptr;
        old->block = n, old->used = ++clock;
        return old->bytes.data();
    }
    bool find(u32 from, const std::string &path, u32 &to) const {
        for (size_t p = 0; p < path.size();) {
            size_t q = path.find('/', p);
            if (q == std::string::npos) q = path.size();
            if (q > p) {
                const Node n = node(from);
                if (n.file()) return false;
                u32 k = 0;
                for (; k < n.b; k++) if (const std::string s = name(node(n.a + k)); s.size() == q - p && !strncasecmp(s.c_str(), path.c_str() + p, q - p)) break;
                if (k == n.b) return false;
                from = n.a + k;
            }
            p = q + 1;
        }
        return to = from, true;
    }
};

struct Title : Tree {
    std::shared_ptr<Archive> z;
    u32 top = 0;
    struct In : File {
        std::shared_ptr<Archive> z;
        u64 from = 0;
        u32 read(u64 at, void *to, u32 n) override {
            if (at >= size) return 0;
            n = (u32)std::min<u64>(n, size - at);
            std::lock_guard l(z->mutex);
            for (u32 done = 0; done < n;) {
                const u64 p = from + at + done;
                const u32 in = p % BLOCK, now = std::min(n - done, BLOCK - in);
                const u8 *b = z->block(p / BLOCK);
                if (!b) return done;
                memcpy((u8 *)to + done, b + in, now), done += now;
            }
            return n;
        }
    };
    std::unique_ptr<File> open(const std::string &path) override {
        u32 n;
        if (!z->find(top, path, n) || !z->node(n).file()) return nullptr;
        auto f = std::make_unique<In>();
        f->z = z, f->from = z->node(n).at(), f->size = z->node(n).size();
        return f;
    }
    bool look(const std::string &path, Entry &e) override {
        u32 n;
        if (!z->find(top, path, n)) return false;
        const auto x = z->node(n);
        return e = {z->name(x), !x.file(), x.file() ? x.size() : 0}, true;
    }
    bool list(const std::string &path, std::vector<Entry> &to) override {
        u32 n;
        if (!z->find(top, path, n) || z->node(n).file()) return false;
        const auto f = z->node(n);
        for (u32 k = 0; k < f.b; k++) { const auto x = z->node(f.a + k); to.push_back({z->name(x), !x.file(), x.file() ? x.size() : 0}); }
        return true;
    }
};

struct Folder : Tree {
    std::string top;
    struct In : File {
        FILE *f = nullptr;
        ~In() { if (f) fclose(f); }
        u32 read(u64 at, void *to, u32 n) override { return fseeko(f, at, SEEK_SET) ? 0 : (u32)fread(to, 1, n, f); }
    };
    std::unique_ptr<File> open(const std::string &path) override {
        Entry e;
        if (!look(path, e) || e.folder) return nullptr;
        auto f = std::make_unique<In>();
        if (!(f->f = fopen((top + path).c_str(), "rb"))) return nullptr;
        return f->size = e.size, std::move(f);
    }
    bool look(const std::string &path, Entry &e) override {
        struct stat s;
        if (stat((top + path).c_str(), &s)) return false;
        return e = {path.substr(path.find_last_of('/') + 1), S_ISDIR(s.st_mode), (u64)s.st_size}, true;
    }
    bool list(const std::string &path, std::vector<Entry> &to) override {
        DIR *d = opendir((top + path).c_str());
        if (!d) return false;
        while (const dirent *x = readdir(d)) if (Entry e; x->d_name[0] != '.' && look(path + "/" + x->d_name, e)) to.push_back(e);
        return closedir(d), true;
    }
};
// A game with its update over it: what the update has is taken from there
struct Updated : Tree {
    std::unique_ptr<Tree> game, update;
    std::unique_ptr<File> open(const std::string &path) override { auto f = update->open(path); return f ? std::move(f) : game->open(path); }
    bool look(const std::string &path, Entry &e) override { return update->look(path, e) || game->look(path, e); }
    bool list(const std::string &path, std::vector<Entry> &to) override {
        const size_t from = to.size();
        const bool one = update->list(path, to);
        const size_t k = to.size();
        const bool two = game->list(path, to);
        to.erase(std::remove_if(to.begin() + k, to.end(), [&, end = to.data() + k](const Entry &e) { return std::any_of(to.data() + from, end, [&](const Entry &u) { return !strcasecmp(u.name.c_str(), e.name.c_str()); }); }), to.end());
        return one || two;
    }
};
std::unique_ptr<Tree> with(std::unique_ptr<Tree> game, std::unique_ptr<Tree> update) {
    auto t = std::make_unique<Updated>();
    t->game = std::move(game), t->update = std::move(update);
    return t;
}
}  // namespace

std::unique_ptr<Tree> open_tree(const std::string &path, const std::string &home, std::string &why) {
    struct stat s;
    if (const size_t dot = path.find_last_of('.'); dot != std::string::npos && (!strcasecmp(&path[dot], ".wux") || !strcasecmp(&path[dot], ".wud"))) return open_wiiu_disc(path, home, why);
    if (!stat(path.c_str(), &s) && S_ISDIR(s.st_mode)) {
        auto f = std::make_unique<Folder>();
        f->top = path + "/";
        Tree::Entry e;
        if (!f->look("code", e)) return why = "There's no `code` folder in it.", nullptr;
        if (!f->look("update/code", e)) return f;
        auto u = std::make_unique<Folder>();
        return u->top = path + "/update/", with(std::move(f), std::move(u));
    }
    auto t = std::make_unique<Title>();
    t->z = std::make_shared<Archive>();
    if (!t->z->open(path, why)) return nullptr;
    const auto root = t->z->node(0);
    u32 game = 0;
    std::string id;
    for (u32 k = 0; k < root.b; k++) {  // its titles: 0005000010xxxxxx_v0. 0005000e are updates, 0005000c more content
        const std::string n = t->z->name(t->z->node(root.a + k));
        if (!game && (!strncasecmp(n.c_str(), "00050000", 8) || !strncasecmp(n.c_str(), "00050002", 8))) game = root.a + k, id = n.substr(8, 8);
    }
    if (!game) return why = "There's no game in it.", nullptr;
    t->top = game;
    auto u = std::make_unique<Title>();
    long newest = -1;
    for (u32 k = 0; k < root.b; k++) {  // (its newest update)
        const std::string n = t->z->name(t->z->node(root.a + k));
        const size_t v = n.find_last_of('v');
        if (strncasecmp(n.c_str(), "0005000e", 8) || strcasecmp(n.substr(8, 8).c_str(), id.c_str()) || v == std::string::npos) continue;
        if (const long is = strtol(&n[v + 1], nullptr, 10); is > newest) newest = is, u->top = root.a + k;
    }
    if (newest < 0) return t;
    return u->z = t->z, with(std::move(t), std::move(u));
}
