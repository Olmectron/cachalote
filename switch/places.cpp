// A drive on USB and the network's places as devices of the C library's: whoever reads a game with fopen reads it from there too. The console gives a program one
// session of usb:hs, so there's one drive, taken when it's first asked for and let go at the end. The Switch's is read by libusbhsfs, the Switch 2's by nx2-flow's
// usbms: its service speaks another way.
#include "places.h"

#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <new>
#include <strings.h>
#include <switch.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/hw/platform.h"
#include "../src/places/places.h"

#ifdef __SWITCH2__
#include "../third_party/usbms/usbms.h"
#else
#include <dirent.h>
#include "../third_party/libusbhsfs/include/usbhsfs.h"
#endif

namespace places {
namespace {
std::recursive_mutex g_usb;  // everything of the drive's
bool g_taken;
u32 g_times;                 // one more each time it's taken: what was open before isn't any more
u64 g_failed;                // when there was none, so as not to wait for it again for each thing asked
std::string g_called, g_why;
constexpr u64 SECOND = 1000000000;
u64 now() { return armTicksToNs(armGetSystemTick()); }

#ifdef __SWITCH2__
u32 g_form = 0x1000;         // of a transfer's four parts: the largest that goes well
Result g_session;
Result session(Service *to) { return g_session = smGetService(to, "usb:hs"); }
void say(const char *line) { LOG("[usb] %s\n", line); }
double speed() {             // MB/s of 8 MB at the partition's beginning; 0: it can't be read this way
    const UsbmsInfo *const i = usbms_info();
    if (!i->block_size) return 0;
    const std::unique_ptr<u8[]> b(new u8[0x40000]);
    const u64 t = now();
    for (u32 k = 0, n = 0x40000 / i->block_size; k < 32; k++) if (usbms_read_blocks(i->partition_lba + k * n, n, b.get())) return 0;
    return (8 << 20) * 1e3 / (double)(now() - t);
}
bool take_drive(bool again) {
    const auto start = [&](u32 form) {
        g_session = 0;
        if (usbms_open(session, say, again ? 2000 : 4000)) return g_why = g_session == 0x615 ? "it's in use by another program: close this one from HOME and open it again" : "", false;
        const int r = usbms_attach(form, 4);
        return !r && !usbms_mount() ? true : (g_why = r == USBMS_NO_DRIVE ? "" : usbms_error(), usbms_close(), false);
    };
    if (again) return start(g_form);
    if (!start(0x10000) && !(g_why.empty() ? false : start(0x1000))) return false;
    double best = 0;
    for (const u32 form : {0x1000u, 0x4000u, 0x10000u}) {
        if (usbms_set_transfer(form, 4)) break;
        const double s = speed();
        LOG("[usb] in fours of %u KB: %.1f MB/s\n", form >> 10, s);
        if (!s) {  // (after one that fails it takes no more: from the start, the way that's known to go well)
            usbms_close(), g_form = 0x1000;
            if (!start(g_form)) return false;
            best = 0;
            break;
        }
        if (s > best * 1.05) best = s, g_form = form;
    }
    if (best) usbms_set_transfer(g_form, 4);
    const UsbmsInfo *const i = usbms_info();
    char b[40];
    snprintf(b, sizeof b, "%.8s %.16s", i->vendor, i->product), g_called = b;
    return true;
}
void leave_drive() { usbms_close(); }
bool list(const std::string &path, std::vector<Entry> &to) {
    return usbms_list(path.c_str(), [](const char *name, int dir, u64 size, void *v) { ((std::vector<Entry> *)v)->push_back({name, dir != 0, size}); }, &to) >= 0;
}
struct File {
    UsbmsFile *f = nullptr;
    bool open(const std::string &path, u64 &size) { return f = usbms_file_open(path.c_str(), &size); }
    bool read(u64 at, void *to, u32 n) { return !usbms_file_read(f, at, to, n); }
    void close() { if (f) usbms_file_close(f), f = nullptr; }
};
#else
std::string g_drive;         // libusbhsfs's own name for it: ums0:
bool g_started;
bool take_drive(bool again) {
    if (!g_started) {
        usbHsFsSetFileSystemMountFlags(UsbHsFsMountFlags_ReadOnly);
        if (const Result rc = usbHsFsInitialize(0); R_FAILED(rc)) {
            char b[80];
            snprintf(b, sizeof b, "drives can't be read now (error %04d-%04d)", 2000 + R_MODULE(rc), R_DESCRIPTION(rc));
            return g_why = b, false;
        }
        g_started = true;
    }
    for (int k = 0; k < (again ? 10 : 40) && !usbHsFsGetMountedDeviceCount() && g_patience.seconds > 0; k++) svcSleepThread(SECOND / 10);
    UsbHsFsDevice d{};
    if (!usbHsFsGetMountedDeviceCount() || usbHsFsListMountedDevices(&d, 1) != 1) return g_why = usbHsFsGetPhysicalDeviceCount() ? "it has no FAT32 nor exFAT that can be read" : "", false;
    g_drive = d.name, g_called = std::string(d.manufacturer) + " " + d.product_name;
    return true;
}
void leave_drive() { if (g_started) usbHsFsExit(), g_started = false; }
bool list(const std::string &path, std::vector<Entry> &to) {
    const std::string at = g_drive + path;
    DIR *const d = opendir(at.c_str());
    if (!d) return false;
    while (const dirent *const e = readdir(d)) {
        const std::string n = e->d_name;
        struct stat st{};
        if (n == "." || n == ".." || stat((at + (at.back() == '/' ? "" : "/") + n).c_str(), &st)) continue;
        to.push_back({n, S_ISDIR(st.st_mode), S_ISDIR(st.st_mode) ? 0 : (u64)st.st_size});
    }
    return closedir(d), true;
}
struct File {
    int f = -1;
    bool open(const std::string &path, u64 &size) {
        f = ::open((g_drive + path).c_str(), O_RDONLY);
        if (f < 0) return false;
        struct stat st{};
        if (fstat(f, &st)) return close(), false;
        return size = st.st_size, true;
    }
    bool read(u64 at, void *to, u32 n) {
        if (lseek(f, (off_t)at, SEEK_SET) < 0) return false;
        for (u32 k = 0; k < n;) { const ssize_t r = ::read(f, (u8 *)to + k, n - k); if (r <= 0) return false; k += (u32)r; }
        return true;
    }
    void close() { if (f >= 0) ::close(f), f = -1; }
};
#endif

bool taken(bool again = false) {
    if (g_taken) return true;
    if (g_failed && !again && now() - g_failed < 3 * SECOND) return false;
    g_why.clear();
    if (!(g_taken = take_drive(again))) { g_failed = now(); if (g_why.empty()) g_why = "no drive answered: is it plugged in?"; LOG("[usb] %s\n", g_why.c_str()); return false; }
    while (!g_called.empty() && g_called.back() == ' ') g_called.pop_back();
    g_times++, g_failed = 0;
    LOG("[usb] %s\n", g_called.c_str());
    return true;
}
struct OnDrive final : Reader {
    const std::string path;
    File f;
    u32 times = 0;
    explicit OnDrive(const std::string &p) : path(p) {}
    ~OnDrive() override { std::lock_guard l(g_usb); if (g_taken && times == g_times) f.close(); }
    bool open() {
        u64 its = 0;
        if (!f.open(path, its) || (times && its != size)) return false;
        return size = its, times = g_times, true;
    }
    // A drive taken out while a game plays is waited for, and the same file goes on where it was
    bool read(u64 at, void *to, u32 n) override {
        std::unique_lock l(g_usb);
        const u64 began = now();
        for (bool told = false;;) {
            if (g_taken && (times == g_times || open()) && f.read(at, to, n)) { if (told && g_patience.tells) g_patience.tells(""); return true; }
            if (!told) LOG("[usb] a read failed\n");
            if ((s64)(now() - began) > g_patience.seconds * (s64)SECOND) { if (told && g_patience.tells) g_patience.tells(""); return false; }
            if (g_patience.tells && !told) g_patience.tells("the USB drive");
            told = true;
#ifdef __SWITCH2__
            leave_drive();  // (libusbhsfs watches by itself for it to come back)
#endif
            g_taken = false;
            if (!taken(true)) l.unlock(), svcSleepThread(SECOND / 3), l.lock();
        }
    }
};

// ---- the two of them, for the C library
bool is_usb(const char *path) { return !strncasecmp(path, "usb:", 4); }
std::string inside(const char *path) {  // "usb:/a//b/" -> "/a/b"
    const char *const c = strchr(path, ':');
    std::string s = "/";
    for (const char *p = c ? c + 1 : path; *p; p++) if (*p != '/' || s.back() != '/') s += *p;
    if (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}
int as_errno(Got g) { return g == NOT_THERE ? ENOENT : g == REFUSED ? EACCES : EIO; }
struct { std::string path; std::vector<Entry> in; u32 times = 0; } g_last;  // the drive's folder asked for the last: a look at one asks for each of its names
Got in_folder(const char *path, std::vector<Entry> &to) {
    std::string why;
    const std::string at = inside(path);
    if (!is_usb(path)) {
        if (at != "/") return look(at, to, why);
        for (const Where &w : book()) to.push_back({w.name, true, 0});
        return FINE;
    }
    std::lock_guard l(g_usb);
    if (!taken()) return BROKE;
    if (g_last.times != g_times || g_last.path != at) {
        std::vector<Entry> v;
        if (!list(at, v)) return NOT_THERE;
        g_last.in.swap(v), g_last.path = at, g_last.times = g_times;
    }
    return to = g_last.in, FINE;
}
Got one(const char *path, Entry &to) {
    const std::string at = inside(path);
    std::string why;
    if (at == "/") return to = {"", true, 0}, FINE;
    if (!is_usb(path)) return about(at, to, why);
    std::vector<Entry> v;
    const size_t cut = at.rfind('/');
    if (const Got g = in_folder(("usb:" + at.substr(0, cut + 1)).c_str(), v)) return g;
    for (const Entry &e : v) if (!strcasecmp(e.name.c_str(), at.c_str() + cut + 1)) return to = e, FINE;
    return NOT_THERE;
}
int bad(_reent *r, int e) { return r->_errno = e, -1; }
void tell(struct stat *st, const Entry &e) {
    memset(st, 0, sizeof *st);
    st->st_mode = e.dir ? S_IFDIR | 0555 : S_IFREG | 0444, st->st_nlink = 1, st->st_size = e.size == ~0ull ? 0 : (off_t)e.size;
}
struct Opened { Reader *r; u64 at; };
int d_open(_reent *r, void *to, const char *path, int flags, int) {
    if ((flags & O_ACCMODE) != O_RDONLY) return bad(r, EROFS);
    const std::string at = inside(path);
    std::unique_ptr<Reader> f;
    if (is_usb(path)) {
        std::lock_guard l(g_usb);
        if (!taken()) return bad(r, EIO);
        auto d = std::make_unique<OnDrive>(at);
        if (!d->open()) return bad(r, ENOENT);
        f = std::move(d);
    } else {
        std::string why;
        Got g = NOT_THERE;
        if (!(f = open(at, why, &g))) return bad(r, as_errno(g));
    }
    return *(Opened *)to = {f.release(), 0}, 0;
}
int d_close(_reent *, void *fd) { return delete ((Opened *)fd)->r, 0; }
ssize_t d_read(_reent *r, void *fd, char *to, size_t n) {
    Opened &o = *(Opened *)fd;
    if (o.at >= o.r->size || !n) return 0;
    const u32 some = (u32)std::min<u64>(std::min<u64>(n, 64 << 20), o.r->size - o.at);
    if (!o.r->read(o.at, to, some)) return bad(r, EIO);
    return o.at += some, (ssize_t)some;
}
off_t d_seek(_reent *r, void *fd, off_t by, int from) {
    Opened &o = *(Opened *)fd;
    const s64 to = (s64)by + (from == SEEK_SET ? 0 : from == SEEK_CUR ? (s64)o.at : (s64)o.r->size);
    return to < 0 ? bad(r, EINVAL) : (off_t)(o.at = (u64)to);
}
int d_fstat(_reent *, void *fd, struct stat *st) { return tell(st, {"", false, ((Opened *)fd)->r->size}), 0; }
int d_stat(_reent *r, const char *path, struct stat *st) {
    Entry e;
    if (const Got g = one(path, e)) return bad(r, as_errno(g));
    return tell(st, e), 0;
}
struct Listed { std::vector<Entry> v; size_t at; };
DIR_ITER *d_opendir(_reent *r, DIR_ITER *d, const char *path) {
    std::vector<Entry> v;
    if (const Got g = in_folder(path, v)) return bad(r, as_errno(g)), nullptr;
    return new (d->dirStruct) Listed{std::move(v), 0}, d;
}
int d_rewind(_reent *, DIR_ITER *d) { return ((Listed *)d->dirStruct)->at = 0; }
int d_next(_reent *r, DIR_ITER *d, char *name, struct stat *st) {
    Listed &l = *(Listed *)d->dirStruct;
    if (l.at >= l.v.size()) return bad(r, ENOENT);
    const Entry &e = l.v[l.at++];
    if (snprintf(name, 256, "%s", e.name.c_str()); st) tell(st, e);
    return 0;
}
int d_closedir(_reent *, DIR_ITER *d) { return ((Listed *)d->dirStruct)->~Listed(), 0; }
}  // namespace

static std::mutex g_said_lock;
static std::string g_said;
static std::atomic<bool> g_news{false};
bool news(std::string &what) {
    if (!g_news.exchange(false)) return false;
    std::lock_guard l(g_said_lock);
    return what = g_said, true;
}
void devices(const std::string &home) {
    static devoptab_t d[2]{};
    if (d[0].name) return;
    for (devoptab_t &t : d) {
        t.name = &t == d ? "usb" : "net", t.structSize = sizeof(Opened), t.dirStateSize = sizeof(Listed);
        t.open_r = d_open, t.close_r = d_close, t.read_r = d_read, t.seek_r = d_seek, t.fstat_r = d_fstat, t.stat_r = t.lstat_r = d_stat;
        t.diropen_r = d_opendir, t.dirreset_r = d_rewind, t.dirnext_r = d_next, t.dirclose_r = d_closedir;
        AddDevice(&t);
    }
    g_patience.tells = [](const std::string &what) {
        LOG("[places] %s%s\n", what.empty() ? "it's back" : "waiting for ", what.c_str());
        std::lock_guard l(g_said_lock);
        g_said = what.empty() ? "" : "Waiting for " + what, g_news = true;
    };
    g_near_starts = [] { svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, 1 << 2); }, open_book(home + "/places.txt");
}
bool drive(std::string &name, std::string &why) {
    std::lock_guard l(g_usb);
    const bool is = taken(true);
    return name = g_called, why = is ? "" : g_why, is;
}
void let_go() {
    g_patience.seconds = 0, forget();
    std::lock_guard l(g_usb);
#ifdef __SWITCH2__
    if (g_taken)
#endif
        leave_drive();
    g_taken = false;
}
}  // namespace places
