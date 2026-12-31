// The system's files: /vol/content is the game's own (its archive or folder), /vol/save what it saves, in a folder of this console's card.
// Each call is done at once; those that promise an answer for later get it from the system's own thread.
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <deque>
#include <map>
#include <mutex>
#include <memory>

#include "cafe.h"
#include "zar.h"

Tree *g_tree;
void gpu_changed(u32 at, u32 size);
bool send_message(u32 queue, u32 a, u32 b, u32 c, u32 d);
Thread *system_thread(const char *name, void (*next)(Cpu &), u32 priority, u32 affinity);

namespace {
enum : s32 { OK = 0, END = -2, TOO_MANY = -3, EXISTS = -5, NOT_FOUND = -6, NOT_FILE = -7, NOT_FOLDER = -8, NO_ACCESS = -9, FULL = -12, UNSUPPORTED = -14, MEDIA = -17 };
struct Stat { b32 flags, mode, owner, group, size, room; b32 quota[2]; b32 id; b32 created[2], changed[2]; u8 a[0x30]; };
struct Entry { Stat stat; char name[256]; };
static_assert(sizeof(Stat) == 0x64 && sizeof(Entry) == 0x164);

struct Open {
    std::unique_ptr<Tree::File> theirs;  // of the game
    FILE *ours = nullptr;                // of the save
    u64 at = 0;
    bool folder = false, writes = false, reads = true, appends = false;
    std::vector<Tree::Entry> entries;
    std::string path;
    ~Open() { if (ours) fclose(ours); }
};
std::map<u32, std::unique_ptr<Open>> g_open;
u32 next_handle = 1;
std::string g_folder = "/vol/content/";
s32 last_error;

// Where a path is: in the game's tree (`content/...`), or in the save's folder on this console
[[gnu::noinline]] bool place(const std::string &asked, std::string &to, bool &saved) {
    std::string p = asked, clean;
    if (p.empty() || p[0] != '/') p = !p.compare(0, 4, "vol/") ? "/" + p : g_folder + p;  // (vol/content/...: from the top too)
    for (size_t k = 0; k < p.size();) {  // (. and .. and doubled slashes)
        size_t e = p.find('/', k);
        if (e == std::string::npos) e = p.size();
        const std::string part = p.substr(k, e - k);
        if (part == "..") clean.resize(clean.find_last_of('/') == std::string::npos ? 0 : clean.find_last_of('/'));
        else if (!part.empty() && part != ".") clean += "/" + part;
        k = e + 1;
    }
    if (!clean.compare(0, 12, "/vol/content") && (clean.size() == 12 || clean[12] == '/')) return to = "content" + clean.substr(12), saved = false, true;
    if (!clean.compare(0, 9, "/vol/save") && (clean.size() == 9 || clean[9] == '/')) return to = g_cafe.save_folder + clean.substr(9), saved = true, true;
    if (!clean.compare(0, 23, "/vol/storage_mlc01/usr/")) return to = g_cafe.shared_folder + clean.substr(22), saved = true, true;  // (what all the games keep together, as the list of Miis)
    if (!clean.compare(0, 19, "/vol/storage_mlc01/")) return to = g_cafe.console_folder + clean.substr(18), saved = true, true;  // (the console's own, if its owner has brought any of it)
    if (!clean.compare(0, 9, "/vol/code")) return to = "code" + clean.substr(9), saved = false, true;
    if (!clean.compare(0, 9, "/vol/meta")) return to = "meta" + clean.substr(9), saved = false, true;
    return false;
}
// Whether it's of what all programs share, whose folders are made as they're asked for, and not the program's own save (either may be in the other)
bool of_all(const std::string &p) {
    const std::string &all = g_cafe.shared_folder, &own = g_cafe.save_folder;
    return !p.compare(0, all.size(), all) && (p.compare(0, own.size(), own) || all.size() > own.size());
}
// What was brought from a console is only read, but for what the games keep, which is in it as it was there (usr)
bool of_console(const std::string &p) {
    const auto in = [&](const std::string &folder) { return !p.compare(0, folder.size(), folder) && (p.size() == folder.size() || p[folder.size()] == '/'); };
    return in(g_cafe.console_folder) && !in(g_cafe.shared_folder) && !in(g_cafe.save_folder);
}
void fill(Stat *s, const Tree::Entry &e, bool saved) {
    memset(s, 0, sizeof *s);
    s->flags = e.folder ? 0x80000000 : 0x01000000, s->mode = saved ? 0x666 : 0x444, s->size = s->room = (u32)e.size;
}
bool look(const std::string &asked, Tree::Entry &e, bool &saved) {
    std::string p;
    if (!place(asked, p, saved)) return false;
    if (!saved) return g_tree && g_tree->look(p, e);
    struct stat s;
    if (stat(p.c_str(), &s)) return false;
    return e = {p.substr(p.find_last_of('/') + 1), S_ISDIR(s.st_mode) != 0, S_ISDIR(s.st_mode) ? 0 : (u64)s.st_size}, true;
}
s32 failed(s32 e, const char *what, const std::string &path) { return LOG("[files] %s %s: %d\n", what, path.c_str(), e), last_error = e; }
// What Miis are made of (their shapes and pictures) is in the console, not in the games, and there are games that go no further without it. Theirs, when its
// owner has brought it from theirs; or else one of ours with nothing in it: all the parts are there, of no size, and a Mii isn't seen.
struct NoParts : Tree::File {
    NoParts() { size = 0x4A00; }
    u32 read(u64 at0, void *to, u32 n) override {
        if (at0 >= size) return 0;
        n = (u32)std::min<u64>(n, size - at0), memset(to, 0, n);
        static const u8 head[16] = {'F', 'F', 'R', 'A', 0, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0};  // its version, and how much it takes spread out
        for (u64 k = at0; k < sizeof head && k < at0 + n; k++) ((u8 *)to)[k - at0] = head[k];
        return n;
    }
};
bool of_miis(const std::string &path) { const size_t k = path.find_last_of('/'); return path.find("/10056000/content/") != std::string::npos && !path.compare(k + 1, 6, "FFLRes"); }
void make_folders(const std::string &p) { for (size_t k = 1; (k = p.find('/', k)) != std::string::npos; k++) mkdir(p.substr(0, k).c_str(), 0777); }

[[gnu::noinline]] s32 open_file(const std::string &asked, const std::string &how, b32 *handle) {
    std::string p;
    bool saved;
    if (!place(asked, p, saved)) return failed(NOT_FOUND, "open", asked);
    auto o = std::make_unique<Open>();
    o->path = asked, o->writes = how.find_first_of("wa+") != std::string::npos, o->reads = how.find_first_of("r+") != std::string::npos, o->appends = how.find('a') != std::string::npos;
    if (!saved) {
        if (o->writes) return failed(NO_ACCESS, "open to write", asked);
        if (!g_tree || !(o->theirs = g_tree->open(p))) return failed(NOT_FOUND, "open", asked);
    } else {
        struct stat s;
        const bool there = !stat(p.c_str(), &s);
        if (o->writes && of_console(p)) return failed(NO_ACCESS, "open to write", asked);
        if (there && S_ISDIR(s.st_mode)) return failed(NOT_FILE, "open", asked);
        if (!there && how[0] == 'r' && of_miis(p)) {
            LOG("[files] %s: not brought from a console; an empty one, and Miis aren't seen\n", asked.c_str());
            return o->theirs = std::make_unique<NoParts>(), *handle = next_handle, g_open[next_handle++] = std::move(o), OK;
        }
        if (!there && how[0] == 'r') return failed(NOT_FOUND, "open", asked);
        if (how[0] == 'w' && of_all(p)) make_folders(p);
        o->ours = fopen(p.c_str(), how[0] == 'w' ? "w+b" : how[0] == 'a' ? "a+b" : o->writes ? "r+b" : "rb");
        if (!o->ours) return failed(NOT_FOUND, "open", asked);
    }
    static const bool tell = getenv("FILES");
    if (tell) LOG("[files] %s\n", asked.c_str());
    *handle = next_handle, g_open[next_handle++] = std::move(o);
    return OK;
}
Open *opened(u32 h, bool folder = false) { const auto f = g_open.find(h); return f != g_open.end() && f->second->folder == folder ? f->second.get() : nullptr; }
u64 size_of(Open &o) {
    if (o.theirs) return o.theirs->size;
    fseek(o.ours, 0, SEEK_END);
    return ftell(o.ours);
}
s32 read_file(u32 h, u8 *to, u32 size, u32 count, u64 at, bool here) {
    Open *o = opened(h);
    if (!o || !o->reads) return NO_ACCESS;
    if (!here) at = o->at;
    const u64 n = (u64)size * count;
    u32 got = 0;
    static std::mutex one;  // (at a time)
    if (o->theirs) { Apart others; std::unique_lock l(one); got = o->theirs->read(at, to, (u32)n); }
    else if (!fseek(o->ours, at, SEEK_SET)) got = (u32)fread(to, 1, n, o->ours);
    if (got) gpu_changed(ea(to), got);  // (the disc writes by itself, past the caches)
    if (!here || true) o->at = at + got;
    return size ? got / size : 0;
}
s32 write_file(u32 h, const u8 *from, u32 size, u32 count, u64 at, bool here) {
    Open *o = opened(h);
    if (!o || !o->writes || !o->ours) return NO_ACCESS;
    if (!here) at = o->appends ? size_of(*o) : o->at;
    if (fseek(o->ours, at, SEEK_SET) || fwrite(from, size, count, o->ours) != count) return failed(FULL, "write", o->path);
    return o->at = at + (u64)size * count, count;
}
[[gnu::noinline]] s32 open_folder(const std::string &asked, b32 *handle) {
    std::string p;
    bool saved;
    Tree::Entry e;
    if (!place(asked, p, saved) || !look(asked, e, saved)) return failed(NOT_FOUND, "folder", asked);
    if (!e.folder) return failed(NOT_FOLDER, "folder", asked);
    auto o = std::make_unique<Open>();
    o->folder = true, o->path = asked, o->writes = saved;
    if (!saved) g_tree->list(p, o->entries);
    else if (DIR *d = opendir(p.c_str())) {
        while (const dirent *x = readdir(d)) if (std::string n = x->d_name; n != "." && n != ".." && look(asked + "/" + n, e, saved)) o->entries.push_back({n, e.folder, e.size});
        closedir(d);
    }
    *handle = next_handle, g_open[next_handle++] = std::move(o);
    return OK;
}
s32 read_folder(u32 h, Entry *to) {
    Open *o = opened(h, true);
    if (!o) return NO_ACCESS;
    if (o->at >= o->entries.size()) return END;
    const auto &e = o->entries[o->at++];
    fill(&to->stat, e, o->writes), snprintf(to->name, sizeof to->name, "%s", e.name.c_str());
    return OK;
}
s32 rewind_folder(u32 h) { Open *o = opened(h, true); return o ? o->at = 0, OK : (s32)NO_ACCESS; }
s32 close(u32 h) { return g_open.erase(h) ? OK : (s32)NO_ACCESS; }
s32 stat_of(const std::string &asked, Stat *to) {
    Tree::Entry e;
    bool saved;
    if (!look(asked, e, saved)) return failed(NOT_FOUND, "look at", asked);
    return fill(to, e, saved), OK;
}
s32 make_folder(const std::string &asked) {
    std::string p;
    bool saved;
    if (!place(asked, p, saved) || !saved || of_console(p)) return NO_ACCESS;
    if (!mkdir(p.c_str(), 0777)) return OK;
    struct stat s;
    return stat(p.c_str(), &s) ? NOT_FOUND : EXISTS;
}
s32 remove_it(const std::string &asked) {
    std::string p;
    bool saved;
    if (!place(asked, p, saved) || !saved || of_console(p)) return NO_ACCESS;
    return remove(p.c_str()) && rmdir(p.c_str()) ? (s32)NOT_FOUND : OK;
}
s32 rename_it(const std::string &from, const std::string &to) {
    std::string p, q;
    bool a, b;
    if (!place(from, p, a) || !place(to, q, b) || !a || !b || of_console(p) || of_console(q)) return NO_ACCESS;
    remove(q.c_str());
    return rename(p.c_str(), q.c_str()) ? (s32)NOT_FOUND : OK;
}

// ---- answers for later: a function to call, or a message
struct Async { b32 callback, param, queue; };
struct Later { u32 callback, client, block, param; s32 status; };
std::deque<Later> g_later;
constexpr u32 LATER = 0xF11E0000;
void later_next(Cpu &c) {
    if (g_later.empty()) return wait(LATER);
    const Later l = g_later.front();
    g_later.pop_front();
    c.gpr[0] = l.callback, c.gpr[3] = l.client, c.gpr[4] = l.block, c.gpr[5] = (u32)l.status, c.gpr[6] = l.param;
}
u32 answer_in(u32 block) { return (block + 63 & ~63u) + 0x96C; }  // (0x28 bytes; what the program keeps with it goes after)
s32 answer(const Async *a, u32 client, u32 block, s32 status) {
    static bool started;
    if (!started) started = true, system_thread("files", later_next, 0, 2);
    if (a->callback) g_later.push_back({a->callback, client, block, a->param, status}), wake(LATER);
    else if (a->queue) {  // (a message that has where the answer is, in the call's own block: the asked, the message itself, who asked and how it went)
        const u32 r = answer_in(block);
        b32 *const p = at<b32>(r);
        p[0] = a->callback, p[1] = a->param, p[2] = a->queue, p[3] = r, p[4] = p[5] = 0, p[6] = 8, p[7] = client, p[8] = block, p[9] = (u32)status;
        if (!send_message(a->queue, r, 0, 0, 8)) LOG("[files] no room for an answer's message\n");
    }
    return OK;
}

#define WITH_LATER(name, arguments, given, did)                                                   \
    s32 name(u32, u32 block, UNPACK arguments, u32) { (void)block; return did; }                  \
    s32 name##Async(u32 client, u32 block, UNPACK arguments, u32, const Async *async) { return answer(async, client, block, did); }
#define UNPACK(...) __VA_ARGS__
WITH_LATER(FSOpenFile, (const char *path, const char *how, b32 *handle), , open_file(text(path), text(how), handle))
WITH_LATER(FSCloseFile, (u32 handle), , close(handle))
WITH_LATER(FSReadFile, (u8 *to, u32 size, u32 count, u32 handle, u32), , read_file(handle, to, size, count, 0, false))
WITH_LATER(FSReadFileWithPos, (u8 *to, u32 size, u32 count, u32 at, u32 handle, u32), , read_file(handle, to, size, count, at, true))
WITH_LATER(FSWriteFile, (const u8 *from, u32 size, u32 count, u32 handle, u32), , write_file(handle, from, size, count, 0, false))
WITH_LATER(FSWriteFileWithPos, (const u8 *from, u32 size, u32 count, u32 at, u32 handle, u32), , write_file(handle, from, size, count, at, true))
WITH_LATER(FSOpenDir, (const char *path, b32 *handle), , open_folder(text(path), handle))
WITH_LATER(FSReadDir, (u32 handle, Entry *to), , read_folder(handle, to))
WITH_LATER(FSCloseDir, (u32 handle), , close(handle))
WITH_LATER(FSRewindDir, (u32 handle), , rewind_folder(handle))
WITH_LATER(FSGetStat, (const char *path, Stat *to), , stat_of(text(path), to))
WITH_LATER(FSMakeDir, (const char *path), , make_folder(text(path)))
WITH_LATER(FSRemove, (const char *path), , remove_it(text(path)))
WITH_LATER(FSRename, (const char *from, const char *to), , rename_it(text(from), text(to)))
s32 stat_file(u32 h, Stat *to) { Open *o = opened(h); return o ? fill(to, {"", false, size_of(*o)}, o->ours), OK : (s32)NO_ACCESS; }
s32 set_place(u32 h, u32 where) { Open *o = opened(h); return o ? o->at = where, OK : (s32)NO_ACCESS; }
s32 get_place(u32 h, b32 *to) { Open *o = opened(h); return o ? *to = (u32)o->at, OK : (s32)NO_ACCESS; }
s32 at_end(u32 h) { Open *o = opened(h); return !o ? (s32)NO_ACCESS : o->at >= size_of(*o) ? (s32)END : OK; }
s32 flush(u32 h) { Open *o = opened(h); return o && o->ours ? fflush(o->ours), OK : (s32)NO_ACCESS; }
s32 truncate_(u32 h) { Open *o = opened(h); return o && o->ours ? fflush(o->ours), ftruncate(fileno(o->ours), o->at) ? (s32)FULL : OK : (s32)NO_ACCESS; }
s32 set_folder(const char *p) { g_folder = text(p) + (text(p).ends_with('/') ? "" : "/"); return OK; }
s32 get_folder(char *to, u32 room) { snprintf(to, room, "%s", g_folder.c_str()); return OK; }  // (with its last slash: programs put names right after it)
s32 room_left(b64 *to) { return *to = 1ull << 30, OK; }
WITH_LATER(FSGetStatFile, (u32 handle, Stat *to), , stat_file(handle, to))
WITH_LATER(FSSetPosFile, (u32 handle, u32 where), , set_place(handle, where))
WITH_LATER(FSGetPosFile, (u32 handle, b32 *to), , get_place(handle, to))
WITH_LATER(FSIsEof, (u32 handle), , at_end(handle))
WITH_LATER(FSFlushFile, (u32 handle), , flush(handle))
WITH_LATER(FSTruncateFile, (u32 handle), , truncate_(handle))
WITH_LATER(FSChangeDir, (const char *path), , set_folder(path))
WITH_LATER(FSGetCwd, (char *to, u32 room), , get_folder(to, room))
WITH_LATER(FSGetFreeSpaceSize, (const char *, b64 *to), , room_left(to))
WITH_LATER(FSFlushQuota, (const char *), , OK)

s32 append(u32 h, u32 size, u32 count) {  // room at the end, and there it stays
    Open *o = opened(h);
    if (!o || !o->ours || !o->writes) return NO_ACCESS;
    const u64 was = size_of(*o);
    return fflush(o->ours), ftruncate(fileno(o->ours), was + (u64)size * count) ? (s32)FULL : (s32)count;
}
[[gnu::noinline]] s32 count_in(const std::string &path, b32 *to) { b32 h; const s32 e = open_folder(path, &h); if (e) return e; return *to = opened(h, true)->entries.size(), close(h); }
[[gnu::noinline]] u64 bytes_in(const std::string &path) {
    b32 h;
    if (open_folder(path, &h)) return 0;
    const auto all = opened(h, true)->entries;
    u64 n = 0;
    close(h);
    for (const auto &e : all) n += e.folder ? bytes_in(path + "/" + e.name) : e.size;
    return n;
}
s32 told(u8 *to, u32 n) { return memset(to, 0, n), OK; }
WITH_LATER(FSOpenFileEx, (const char *path, const char *how, u32, u32, u32, b32 *handle), , open_file(text(path), text(how), handle))
WITH_LATER(FSAppendFile, (u32 size, u32 count, u32 handle), , append(handle, size, count))
WITH_LATER(FSAppendFileEx, (u32 size, u32 count, u32 handle, u32), , append(handle, size, count))
WITH_LATER(FSChangeMode, (const char *, u32, u32), , OK)
WITH_LATER(FSGetEntryNum, (const char *path, b32 *to), , count_in(text(path), to))
WITH_LATER(FSGetDirSize, (const char *path, b64 *to), , (*to = bytes_in(text(path)), OK))
WITH_LATER(FSGetVolumeInfo, (const char *, u8 *to), , told(to, 0x1BC))
WITH_LATER(FSGetFileSystemInfo, (const char *, u8 *to), , told(to, 0x1C))
WITH_LATER(FSFlushMultiQuota, (const char *), , OK)
WITH_LATER(FSRollbackQuota, (const char *), , OK)
WITH_LATER(FSRegisterFlushQuota, (const char *), , OK)
WITH_LATER(FSMakeQuota, (const char *path, u32, u64), , make_folder(text(path)))
WITH_LATER(FSRemoveQuota, (const char *path), , remove_it(text(path)))
WITH_LATER(FSGetMountSource, (u32, u8 *), , (s32)END)  // (no card nor drive is in)
WITH_LATER(FSGetMountSourceNext, (u8 *), , (s32)END)
WITH_LATER(FSMount, (const u8 *, const char *, u32), , (s32)NOT_FOUND)
WITH_LATER(FSUnmount, (const char *), , OK)
WITH_LATER(FSBindMount, (const char *, const char *), , OK)
WITH_LATER(FSBindUnmount, (const char *), , OK)
s32 fine() { return OK; }
b32 *FSGetAsyncResult(const b32 *message) { return at<b32>(message[0]); }
void FSSetUserData(u32 block, u32 v) { *at<b32>(answer_in(block) + 0x28) = v; }
u32 FSGetUserData(u32 block) { return *at<b32>(answer_in(block) + 0x28); }
u32 one() { return 1; }
s32 FSGetLastError() { return last_error; }

// ---- what's saved, of each user or of all
[[gnu::noinline]] std::string saved(u32 slot, const char *path) { return std::string("/vol/save/") + ((slot & 255) == 255 ? "common/" : "80000001/") + text(path); }
// What another title keeps: by its whole number, or by the part of it that's the game's alone
[[gnu::noinline]] std::string of_title(u64 title, u32 slot, const char *path) {
    char p[64];
    return snprintf(p, sizeof p, "/vol/storage_mlc01/usr/save/%08x/%08x/user/%s", (u32)(title >> 32), (u32)title, (slot & 255) == 255 ? "common/" : "80000001/"), p + text(path);
}
u64 title_of(u32 high, u32 game, u32 kind) { return (u64)high << 32 | 0x10000000 | (game & 0xFFFFF) << 8 | (kind & 255); }
s32 SAVEInitSaveDir(u32 slot) { std::string p; bool s; if (place(saved(slot, ""), p, s)) make_folders(p + "/"); return OK; }
// (another title's files: the console's own, that aren't here)
s32 SAVEGetSharedDataTitlePath(u64 title, const char *path, char *to, u32 room) {
    return snprintf(to, room, "/vol/storage_mlc01/sys/title/%08x/%08x/content/%s", (u32)(title >> 32), (u32)title, path), OK;
}
s32 SAVEGetSharedSaveDataPath(u64 title, const char *path, char *to, u32 room) {
    return snprintf(to, room, "/vol/storage_mlc01/usr/save/%08x/%08x/user/common/%s", (u32)(title >> 32), (u32)title, path), OK;
}
s32 SAVEInit() { return SAVEInitSaveDir(255), SAVEInitSaveDir(1), OK; }
WITH_LATER(SAVEOpenFile, (u32 slot, const char *path, const char *how, b32 *handle), , open_file(saved(slot, path), text(how), handle))
WITH_LATER(SAVEOpenDir, (u32 slot, const char *path, b32 *handle), , open_folder(saved(slot, path), handle))
WITH_LATER(SAVEGetStat, (u32 slot, const char *path, Stat *to), , stat_of(saved(slot, path), to))
WITH_LATER(SAVEMakeDir, (u32 slot, const char *path), , make_folder(saved(slot, path)))
WITH_LATER(SAVERemove, (u32 slot, const char *path), , remove_it(saved(slot, path)))
WITH_LATER(SAVERename, (u32 slot, const char *from, const char *to), , rename_it(saved(slot, from), saved(slot, to)))
WITH_LATER(SAVEFlushQuota, (u32), , OK)
WITH_LATER(SAVEGetFreeSpaceSize, (u32, b64 *to), , room_left(to))

#define ANOTHERS(whose, who, title)                                                                                                                                    \
    WITH_LATER(SAVEOpenFile##whose, (UNPACK who, u32 slot, const char *path, const char *how, b32 *handle), , open_file(of_title(title, slot, path), text(how), handle)) \
    WITH_LATER(SAVEOpenDir##whose, (UNPACK who, u32 slot, const char *path, b32 *handle), , open_folder(of_title(title, slot, path), handle))                           \
    WITH_LATER(SAVEGetStat##whose, (UNPACK who, u32 slot, const char *path, Stat *to), , stat_of(of_title(title, slot, path), to))
ANOTHERS(OtherApplication, (u64 title), title)
ANOTHERS(OtherNormalApplication, (u32 game), title_of(0x00050000, game, 0))
ANOTHERS(OtherNormalApplicationVariation, (u32 game, u32 kind), title_of(0x00050000, game, kind))
ANOTHERS(OtherDemoApplication, (u32 game), title_of(0x00050002, game, 0))
ANOTHERS(OtherDemoApplicationVariation, (u32 game, u32 kind), title_of(0x00050002, game, kind))
WITH_LATER(SAVEChangeDir, (u32 slot, const char *path), , set_folder(saved(slot, path).c_str()))
WITH_LATER(SAVEChangeGroupMode, (u32, const char *, u32), , OK)
WITH_LATER(SAVEChangeGroupAndOthersMode, (u32, const char *, u32), , OK)
WITH_LATER(SAVERollbackQuota, (u32), , OK)

// ---- folders for a while: gone the next time one's asked for
[[gnu::noinline]] std::string temporary(u64 id, const char *path) { char p[48]; return snprintf(p, sizeof p, "/vol/storage_mlc01/usr/tmp/app_%08x/", (u32)id), p + text(path); }
[[gnu::noinline]] void empty(const std::string &path) {
    b32 h;
    if (open_folder(path, &h)) return;
    const auto all = opened(h, true)->entries;
    close(h);
    for (const auto &e : all) { if (e.folder) empty(path + "/" + e.name); remove_it(path + "/" + e.name); }
}
s32 TEMPCreateAndInitTempDir(u32, u32, b64 *id) {
    static u32 last;
    std::string p;
    bool s;
    *id = ++last;
    if (place(temporary(last, ""), p, s)) empty(temporary(last, "")), make_folders(p + "/");
    return OK;
}
s32 TEMPShutdownTempDir(u64 id) { return empty(temporary(id, "")), OK; }
s32 TEMPGetDirPath(u64 id, char *to, u32 room) { return snprintf(to, room, "%s", temporary(id, "").c_str()), OK; }
WITH_LATER(TEMPOpenFile, (u64 id, const char *path, const char *how, b32 *handle), , open_file(temporary(id, path), text(how), handle))
WITH_LATER(TEMPOpenDir, (u64 id, const char *path, b32 *handle), , open_folder(temporary(id, path), handle))
WITH_LATER(TEMPGetStat, (u64 id, const char *path, Stat *to), , stat_of(temporary(id, path), to))
WITH_LATER(TEMPMakeDir, (u64 id, const char *path), , make_folder(temporary(id, path)))
WITH_LATER(TEMPRemove, (u64 id, const char *path), , remove_it(temporary(id, path)))
WITH_LATER(TEMPRename, (u64 id, const char *from, const char *to), , rename_it(temporary(id, from), temporary(id, to)))
WITH_LATER(TEMPChangeDir, (u64 id, const char *path), , set_folder(temporary(id, path).c_str()))
WITH_LATER(TEMPChangeOthersMode, (u64, const char *, u32), , OK)
WITH_LATER(TEMPGetFreeSpaceSize, (u64, b64 *to), , room_left(to))

// ---- what's added to a game after it's bought: none here, as with a console that has bought none
u32 AOC_CalculateWorkBufferSize(u32 most) { return 0x80 + 0x61 * std::min(most, 256u); }
s32 AOC_ListTitle(b32 *n) { return *n = 0, OK; }
s32 AOC_OpenTitle(char *path) { if (path) *path = 0; return NOT_FOUND; }
s32 AOC_GetPurchaseInfo(b32 *has) { if (has) *has = 0; return OK; }

#define BOTH(f) OURS(f), OURS(f##Async)
const Export k_files[] = {
    BOTH(FSOpenFile), BOTH(FSCloseFile), BOTH(FSReadFile), BOTH(FSReadFileWithPos), BOTH(FSWriteFile), BOTH(FSWriteFileWithPos), BOTH(FSOpenDir), BOTH(FSReadDir), BOTH(FSCloseDir), BOTH(FSRewindDir),
    BOTH(FSGetStat), BOTH(FSMakeDir), BOTH(FSRemove), BOTH(FSRename), BOTH(FSGetStatFile), BOTH(FSSetPosFile), BOTH(FSGetPosFile), BOTH(FSIsEof), BOTH(FSFlushFile),
    BOTH(FSTruncateFile), BOTH(FSChangeDir), BOTH(FSGetCwd), BOTH(FSGetFreeSpaceSize), BOTH(FSFlushQuota), OURS(FSGetLastError), NAMED("FSInit", fine), NAMED("FSShutdown", fine),
    NAMED("FSAddClient", fine), NAMED("FSAddClientEx", fine), NAMED("FSDelClient", fine), NAMED("FSInitCmdBlock", fine), NAMED("FSSetCmdPriority", fine),
    NAMED("FSSetStateChangeNotification", fine), NAMED("FSGetVolumeState", one), NAMED("FSGetLastErrorCodeForViewer", fine), NAMED("FSGetErrorCodeForViewer", fine),
    BOTH(FSOpenFileEx), BOTH(FSAppendFile), BOTH(FSAppendFileEx), BOTH(FSChangeMode), BOTH(FSGetEntryNum), BOTH(FSGetDirSize), BOTH(FSGetVolumeInfo), BOTH(FSGetFileSystemInfo), BOTH(FSFlushMultiQuota), BOTH(FSRollbackQuota),
    BOTH(FSRegisterFlushQuota), BOTH(FSMakeQuota), BOTH(FSRemoveQuota), BOTH(FSGetMountSource), BOTH(FSGetMountSourceNext), BOTH(FSMount), BOTH(FSUnmount), BOTH(FSBindMount), BOTH(FSBindUnmount),
    OURS(FSGetAsyncResult), OURS(FSSetUserData), OURS(FSGetUserData), NAMED("FSCancelCommand", fine), NAMED("FSCancelAllCommands", fine), NAMED("FSGetClientNum", one),
};
const Export k_saves[] = {
    BOTH(SAVEOpenFile), BOTH(SAVEOpenDir), BOTH(SAVEGetStat), BOTH(SAVEMakeDir), BOTH(SAVERemove), BOTH(SAVERename), BOTH(SAVEFlushQuota), BOTH(SAVEGetFreeSpaceSize),
    OURS(SAVEGetSharedDataTitlePath), OURS(SAVEGetSharedSaveDataPath), OURS(SAVEInit), NAMED("SAVEShutdown", fine), OURS(SAVEInitSaveDir), NAMED("SAVEInitAccountSaveDir", SAVEInitSaveDir), NAMED("SAVEInitSaveDirByAppMeta", SAVEInitSaveDir),
    NAMED("SAVEInitCommonSaveDir", fine), NAMED("SAVEInitNoDeleteGroupSaveDir", fine), NAMED("SAVEUpdateSaveDir", fine), NAMED("SAVECheckSaveDirRequiredUpdate", fine), BOTH(SAVEChangeDir), BOTH(SAVEChangeGroupMode),
    BOTH(SAVEChangeGroupAndOthersMode), BOTH(SAVERollbackQuota),
#define ANOTHER(whose) BOTH(SAVEOpenFile##whose), BOTH(SAVEOpenDir##whose), BOTH(SAVEGetStat##whose)
    ANOTHER(OtherApplication), ANOTHER(OtherNormalApplication), ANOTHER(OtherNormalApplicationVariation), ANOTHER(OtherDemoApplication), ANOTHER(OtherDemoApplicationVariation),
};
const Export k_temporary[] = {
    NAMED("TEMPInit", fine), NAMED("TEMPShutdown", fine), OURS(TEMPCreateAndInitTempDir), OURS(TEMPShutdownTempDir), OURS(TEMPGetDirPath), NAMED("TEMPGetDirGlobalPath", TEMPGetDirPath), NAMED("TEMPMountTempDir", fine),
    NAMED("TEMPUnmountTempDir", fine), BOTH(TEMPOpenFile), BOTH(TEMPOpenDir), BOTH(TEMPGetStat), BOTH(TEMPMakeDir), BOTH(TEMPRemove), BOTH(TEMPRename), BOTH(TEMPChangeDir), BOTH(TEMPChangeOthersMode), BOTH(TEMPGetFreeSpaceSize),
};
const Export k_added[] = {
    NAMED("AOC_Initialize", fine), NAMED("AOC_Finalize", fine), OURS(AOC_CalculateWorkBufferSize), OURS(AOC_ListTitle), OURS(AOC_OpenTitle), NAMED("AOC_CloseTitle", fine), NAMED("AOC_DeleteContent", fine), OURS(AOC_GetPurchaseInfo),
    NAMED("AOC_GetErrorCode", fine),
};
const Joins a("coreinit", k_files), b("nn_save", k_saves), c("nn_temp", k_temporary), d("nn_aoc", k_added);
}  // namespace
