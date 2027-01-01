// Types, byte order and the log: what every part uses.
#pragma once
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s8 = int8_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;

// The consoles are big endian, every host here is little endian: their memory is kept as it is there, and turned at each access.
inline u16 be16(const void *p) { u16 v; memcpy(&v, p, 2); return __builtin_bswap16(v); }
// Where the time goes, in the processor's own ticks (nothing on other processors): what the console's program writes to its log
inline u64 ticks_now() {
#ifdef __aarch64__
    u64 t;
#ifdef __SWITCH__
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t));  // (the only one Horizon lets a program read)
#else
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(t));
#endif
    return t;
#elif defined(DESKTOP)
    return __builtin_ia32_rdtsc();
#else
    return 0;
#endif
}
#ifdef DESKTOP
u64 desktop_ticks_second();  // desktop/system.cpp
#endif
inline u64 ticks_second();
inline u64 ticks_ns(u64 t) { return (unsigned __int128)t * 1000000000 / ticks_second(); }
inline u64 ticks_second() {
#ifdef __aarch64__
    u64 f;
    __asm__("mrs %0, cntfrq_el0" : "=r"(f));
    return f;
#elif defined(DESKTOP)
    static const u64 f = desktop_ticks_second();
    return f;
#else
    return 1;
#endif
}
struct Spent { u64 graphics = 0, drawing = 0, disc = 0, translating = 0; u32 draws = 0, copies = 0, pictures = 0, peeks = 0, translated = 0, vertices = 0; u64 textures = 0, hashed = 0, walking = 0, reader = 0, joy = 0, mixing = 0; u32 told_late = 0, away = 0; u64 waits = 0, saved = 0; u32 tried = 0, stepped = 0, held = 0; };  // (reader, joy, mixing: waiting for them; away: what translated code asked C++ to read or write; waits: looking for the program's waiting loops, how often and by how many instructions, how often one was known, and the cycles not done)
inline Spent g_spent;
inline u32 be32(const void *p) { u32 v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
inline u64 be64(const void *p) { u64 v; memcpy(&v, p, 8); return __builtin_bswap64(v); }
inline void put16(void *p, u16 v) { v = __builtin_bswap16(v); memcpy(p, &v, 2); }
inline void put32(void *p, u32 v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
inline void put64(void *p, u64 v) { v = __builtin_bswap64(v); memcpy(p, &v, 8); }

// For what's read or written in many small pieces: the console's library asks the system for each kilobyte, and each time takes as long as sixty-four of them
inline FILE *open_file(const char *path, const char *how) { FILE *f = fopen(path, how); if (f) setvbuf(f, nullptr, _IOFBF, 1 << 16); return f; }

// What each of the threads waits for or does, while it lasts: what the log says if it all stops
enum Who { THE_PROGRAM, THE_READER, THE_PAINTER, WHOS };
inline std::atomic<const char *> g_doing[WHOS];
struct At {
    const Who who;
    const char *const was;
    At(Who w, const char *now) : who(w), was(g_doing[w].exchange(now, std::memory_order_relaxed)) {}
    ~At() { g_doing[who].store(was, std::memory_order_relaxed); }
};

void log_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LOG(...) log_line(__VA_ARGS__)
