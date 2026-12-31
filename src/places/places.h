// Where games can be other than the card: a computer, a NAS or a server on the network, read only. Each protocol has a file of its own; what's common is in
// places.cpp and wire.h. The console's program gives them to the C library as net:/NAME/..., and a drive on USB as usb:/... (switch/places.cpp): everything
// else opens a game there as it does one of the card's.
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../common.h"

namespace places {
enum Kind : u8 { NXN, SMB, NFS, HTTP, FTP, KINDS };
extern const char *const k_kinds[KINDS], *const k_about[KINDS], *const k_schemes[KINDS];

// smb://user:password@server:port/share/folder, and so on. The host of an nxn can be "auto": whichever computer answers
struct Where {
    Kind kind = NXN;
    std::string name;              // as the player knows it: a folder's name in net:/
    std::string host, folder;      // folder: "" or "/some/folder", with no / at its end
    std::string user, password;    // empty: nobody in particular
    u16 port = 0;                  // 0: the protocol's own
    bool passing = false;          // for this run only: it isn't written down
    std::string text(bool secret = true) const;  // as it's written in the file; without its password
};
bool parse(const std::string &url, Where &to);
std::vector<Where> load(const std::string &file);  // a line each: NAME = URL
bool save(const std::string &file, const std::vector<Where> &v);
std::string good_name(const std::string &name, const std::vector<Where> &others);  // one that can be a folder's, and nobody else's

struct Entry { std::string name; bool dir = false; u64 size = 0; };
enum Got : u8 { FINE, NOT_THERE, REFUSED, BROKE };  // BROKE: another connection may do

// One connection. Paths begin at the place's folder: "/", "/wii/Game.rvz". `why`, in the player's words, after anything but FINE
struct Place {
    std::string why;
    virtual ~Place() = default;
    virtual Got start() = 0;  // to be called once, before anything else
    virtual Got list(const std::string &path, std::vector<Entry> &to) = 0;
    virtual Got open(const std::string &path, u64 &size) = 0;      // one at a time: the last one is the one that's read
    virtual Got read(u64 at, void *to, u32 n) = 0;                 // all of it, or it isn't FINE
    virtual u32 most() const { return 1 << 20; }                   // what's worth asking for in one go
};
std::unique_ptr<Place> make(const Where &w);
std::unique_ptr<Place> make_nxn(const Where &), make_smb(const Where &), make_nfs(const Where &), make_http(const Where &), make_ftp(const Where &);
// A computer that serves games by nx2-flow's protocol, on this network
bool find_nxn(std::string &host, u16 &port);

// A file of a place, for whoever reads it as they please: what's near is asked for before it's needed, by a thread of its own, and a connection that breaks
// is made again. Reads may come from any thread
struct Reader {
    virtual ~Reader() = default;
    u64 size = 0;
    virtual bool read(u64 at, void *to, u32 n) = 0;
};
// seconds: how long a server that went away is waited for; 0 or less: not a moment more, the program is ending. tells: what's waited for, and "" once it's back
struct Patience { std::atomic<int> seconds{12}; void (*tells)(const std::string &what) = nullptr; };
extern Patience g_patience;
extern void (*g_near_starts)();  // what a file's own thread does first
std::unique_ptr<Reader> open_file(const Where &w, const std::string &path, std::string &why, Got *got = nullptr);
void forget();  // the connections that wait for more to do

// The player's places, those of a file; whoever wants, on any thread
void open_book(const std::string &file);
std::vector<Where> book();
bool keep(const std::vector<Where> &v);  // from now on, and in the file
bool named(const std::string &name, Where &to);  // or "@address:port": a computer that isn't in the book, by nx2-flow's protocol
// "NAME/folder/file": what's in a folder (kept for a moment: a look at a folder asks for each of its names), one of its names, and a file to read
Got look(const std::string &path, std::vector<Entry> &to, std::string &why);
Got about(const std::string &path, Entry &to, std::string &why);
std::unique_ptr<Reader> open(const std::string &path, std::string &why, Got *got = nullptr);
}  // namespace places
