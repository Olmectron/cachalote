// A game's textures changed for others, larger ones as a rule: the packs there are for Dolphin, as they are, in HOME/Load/Textures/GAMEID (or its first
// three letters, for all of its editions), in whatever folders. A file's name says which texture it's for: its size, the sum of its bytes, that of the
// colors it uses if it has a palette, and its format. They're read by a thread of their own, and a game goes on with its own ones until they're there.
// And the other way: the game's own ones, kept as files with those names in HOME/Dump/Textures/GAMEID, to make a pack from.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../common.h"

u64 xxh64(const u8 *p, size_t n, u64 seed = 0);

struct Textures {
    struct Image {
        enum Kind : u8 { RGBA, BC1, BC2, BC3, BC7 } kind = RGBA;
        u32 w = 0, h = 0;
        std::vector<u32> at;    // where each level begins
        std::vector<u8> bytes;
        static u32 size_of(Kind k, u32 w, u32 h) { return k == RGBA ? 4 * w * h : (w + 3) / 4 * ((h + 3) / 4) * (k == BC1 ? 8 : 16); }
    };
    using Got = std::shared_ptr<const Image>;
    struct Name {
        u64 hash = 0, colors = 0;   // colors: 0 for one without a palette
        u16 w = 0, h = 0;
        u8 format = 0;
        bool mips = false, any = false, any_colors = false;  // any..: "$", whatever they are
        bool operator==(const Name &) const = default;
        std::string text() const;
    };
    struct Asked { u32 id; u64 hash; };  // who wants it

    static std::vector<std::string> folders(const std::string &home, const std::string &id);  // of its packs
    static bool read_name(const std::string &file, Name &n, u32 &mip);                        // false: it isn't one's
    static bool read_image(const std::vector<u8> &file, Image &to, std::string &why);         // a PNG or a DDS
    static Name name_of(const u8 *p, u32 bytes, u32 w, u32 h, u32 format, bool mips, const u8 *tlut);

    Textures(const std::string &home, const std::string &id, bool use, bool keep);
    ~Textures();
    const bool use, keeps;
    // One that's wanted now: it, if it's been read; else, if there's one, it comes by `next` in a while. levels: those the game's own has
    Got get(const Name &n, Asked who, u32 levels);
    bool next(Asked &who, Got &image);
    void keep(const Name &n, const u8 *p, u32 bytes, const u8 *tlut, u32 tlut_format);
    std::atomic<u32> files{0}, read{0}, kept{0};
    size_t cached = 96 << 20;  // bytes of those read that stay in memory, for a texture that comes and goes

private:
    struct Hash { size_t operator()(const Name &n) const { return n.hash ^ n.colors * 31 ^ (u64)n.format << 40 ^ (u64)n.w << 20 ^ n.h; } };
    struct File { std::string path; std::vector<std::pair<u32, std::string>> smaller; };
    struct Job { Name n; Asked who; u32 levels; std::vector<u8> raw, tlut; };  // raw: to be kept as a file
    const std::string home, id;
    std::unordered_map<Name, File, Hash> index;       // (once `ready`, nobody writes in it)
    std::atomic<bool> ready{false}, over{false};
    bool wild = false;
    std::unordered_set<Name, Hash> written, without;  // kept already; and those there's none for, or that can't be read
    std::vector<Job> early;                           // asked for before the files' names were known
    std::mutex mutex;
    std::condition_variable comes;
    std::deque<Job> jobs;
    std::deque<std::pair<Asked, Got>> done;
    struct Kept { Name n; Got image; };
    std::list<Kept> recent;                           // the last used first
    std::unordered_map<Name, std::list<Kept>::iterator, Hash> has;
    size_t holds = 0;
    std::thread thread;
    const File *find(const Name &n) const;
    void look(const std::string &folder, u32 deep);
    void run();
    void load(const Job &j);
    void save(const Job &j);
};
