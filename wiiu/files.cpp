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
bool place(const std::string &asked, std::string &to, bool &saved) {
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

s32 open_file(const std::string &asked, const std::string &how, b32 *handle) {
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
        if (o->writes && !p.compare(0, g_cafe.console_folder.size(), g_cafe.console_folder)) return failed(NO_ACCESS, "open to write", asked);
        if (there && S_ISDIR(s.st_mode)) return failed(NOT_FILE, "open", asked);
        if (!there && how[0] == 'r' && of_miis(p)) {
            LOG("[files] %s: not brought from a console; an empty one, and Miis aren't seen\n", asked.c_str());
            return o->theirs = std::make_unique<NoParts>(), *handle = next_handle, g_open[next_handle++] = std::move(o), OK;
        }
        if (!there && how[0] == 'r') return failed(NOT_FOUND, "open", asked);
        if (how[0] == 'w' && !p.compare(0, g_cafe.shared_folder.size(), g_cafe.shared_folder)) make_folders(p);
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
s32 open_folder(const std::string &asked, b32 *handle) {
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
bool of_console(const std::string &p) { return !p.compare(0, g_cafe.console_folder.size(), g_cafe.console_folder); }  // (what was brought from one is only read)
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
s32 answer(const Async *a, u32 client, u32 block, s32 status) {
    static bool started;
    if (!started) started = true, system_thread("files", later_next, 0, 2);
    if (a->callback) g_later.push_back({a->callback, client, block, a->param, status}), wake(LATER);
    else if (a->queue) {
        // (what a message of theirs has: its own address, and that it's of the files)
        const u32 r = system_alloc(0x28);
        b32 *const p = at<b32>(r);
        p[0] = a->callback, p[1] = a->param, p[2] = a->queue, p[3] = client, p[4] = block, p[5] = (u32)status;
        LOG("[files] an answer by message: not done yet\n");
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

s32 fine() { return OK; }
u32 one() { return 1; }
s32 FSGetLastError() { return last_error; }

// ---- what's saved, of each user or of all
std::string saved(u32 slot, const char *path) { return std::string("/vol/save/") + ((slot & 255) == 255 ? "common/" : "80000001/") + text(path); }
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

#define BOTH(f) OURS(f), OURS(f##Async)
const Export k_files[] = {
    BOTH(FSOpenFile), BOTH(FSCloseFile), BOTH(FSReadFile), BOTH(FSReadFileWithPos), BOTH(FSWriteFile), BOTH(FSWriteFileWithPos), BOTH(FSOpenDir), BOTH(FSReadDir), BOTH(FSCloseDir), BOTH(FSRewindDir),
    BOTH(FSGetStat), BOTH(FSMakeDir), BOTH(FSRemove), BOTH(FSRename), BOTH(FSGetStatFile), BOTH(FSSetPosFile), BOTH(FSGetPosFile), BOTH(FSIsEof), BOTH(FSFlushFile),
    BOTH(FSTruncateFile), BOTH(FSChangeDir), BOTH(FSGetCwd), BOTH(FSGetFreeSpaceSize), BOTH(FSFlushQuota), OURS(FSGetLastError), NAMED("FSInit", fine), NAMED("FSShutdown", fine),
    NAMED("FSAddClient", fine), NAMED("FSAddClientEx", fine), NAMED("FSDelClient", fine), NAMED("FSInitCmdBlock", fine), NAMED("FSSetCmdPriority", fine),
    NAMED("FSSetStateChangeNotification", fine), NAMED("FSGetVolumeState", one), NAMED("FSGetLastErrorCodeForViewer", fine), NAMED("FSGetErrorCodeForViewer", fine),
};
const Export k_saves[] = {
    BOTH(SAVEOpenFile), BOTH(SAVEOpenDir), BOTH(SAVEGetStat), BOTH(SAVEMakeDir), BOTH(SAVERemove), BOTH(SAVERename), BOTH(SAVEFlushQuota), BOTH(SAVEGetFreeSpaceSize),
    OURS(SAVEGetSharedDataTitlePath), OURS(SAVEGetSharedSaveDataPath), OURS(SAVEInit), NAMED("SAVEShutdown", fine), OURS(SAVEInitSaveDir),
};
const Joins a("coreinit", k_files), b("nn_save", k_saves);
}  // namespace
