// Small pieces of memory, kept by each thread for itself. The system's `malloc` has one lock, and three threads that compile shaders (gx/paint_dk.cpp) ask it for
// so many that each spends its time giving the lock to the next: slower than one alone. The compiler's own calls come here (switch/libs.sh renames them), and so does `new`.
// A piece that another thread lets go of is that one's from then on; whoever has many too many gives some to all, a lot at a time. None goes back to the system.
#include <malloc.h>

#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>

#include "../src/common.h"

namespace {
constexpr size_t STEP = 16, MOST = 1024, CHUNK = 128 << 10, KINDS = MOST / STEP + 1;
constexpr u32 LOT = 64;
struct Head { u32 kind, from; u64 size; };  // before each: kind 0, the system's, which starts `from` bytes before
struct Piece { Piece *next, *lot; };  // lot: of the first of a lot, the next lot
struct Kept { Piece *free[KINDS]; u32 count[KINDS]; u8 *at, *end; };
thread_local Kept g_kept;
Piece *g_lots[KINDS];
std::mutex g_mutex;
}  // namespace

extern "C" void *small_malloc(size_t n) {
    const size_t kind = n ? (n + STEP - 1) / STEP : 1;
    Head *h;
    if (kind > MOST / STEP) {
        if (n > PTRDIFF_MAX || !(h = (Head *)malloc(sizeof(Head) + n))) return nullptr;
        return h->kind = 0, h->from = sizeof(Head), h->size = n, h + 1;
    }
    Kept &k = g_kept;
    if (!k.free[kind] && __atomic_load_n(&g_lots[kind], __ATOMIC_RELAXED)) {
        const std::lock_guard<std::mutex> l(g_mutex);
        if (Piece *const p = g_lots[kind]) k.free[kind] = p, k.count[kind] = LOT, __atomic_store_n(&g_lots[kind], p->lot, __ATOMIC_RELAXED);
    }
    if (Piece *const p = k.free[kind]) return k.free[kind] = p->next, k.count[kind]--, p;
    const size_t all = sizeof(Head) + kind * STEP;
    if (size_t(k.end - k.at) < all) {
        if (!(k.at = (u8 *)malloc(CHUNK))) return k.end = nullptr;
        k.end = k.at + CHUNK;
    }
    h = (Head *)k.at, k.at += all;
    return h->kind = kind, h->size = kind * STEP, h + 1;
}
extern "C" void small_free(void *p) {
    if (!p) return;
    Head *const h = (Head *)p - 1;
    if (!h->kind) return free((u8 *)p - h->from);
    Kept &k = g_kept;
    Piece *&first = k.free[h->kind];
    ((Piece *)p)->next = first, first = (Piece *)p;
    if (++k.count[h->kind] < 4 * LOT) return;
    Piece *const lot = first, *last = lot;
    for (u32 n = 1; n < LOT; n++) last = last->next;
    first = last->next, last->next = nullptr, k.count[h->kind] -= LOT;
    const std::lock_guard<std::mutex> l(g_mutex);
    lot->lot = g_lots[h->kind], __atomic_store_n(&g_lots[h->kind], lot, __ATOMIC_RELAXED);
}
extern "C" void *small_aligned(size_t align, size_t n) {
    u8 *const all = n > PTRDIFF_MAX ? nullptr : (u8 *)malloc(n + align + sizeof(Head));
    if (!all) return nullptr;
    u8 *const p = (u8 *)(((uintptr_t)all + sizeof(Head) + align - 1) & ~(uintptr_t)(align - 1));
    Head *const h = (Head *)p - 1;
    return h->kind = 0, h->from = p - all, h->size = n, p;
}
extern "C" void *small_calloc(size_t a, size_t b) {
    size_t n;
    void *const p = __builtin_mul_overflow(a, b, &n) ? nullptr : small_malloc(n);
    return p ? memset(p, 0, n) : nullptr;
}
extern "C" void *small_realloc(void *p, size_t n) {
    if (!p) return small_malloc(n);
    const size_t had = ((Head *)p - 1)->size;
    if (n <= had && n * 4 > had) return p;
    void *const q = small_malloc(n);
    if (q) memcpy(q, p, n < had ? n : had), small_free(p);
    return q;
}
extern "C" char *small_strndup(const char *s, size_t n) {
    n = strnlen(s, n);
    char *const p = (char *)small_malloc(n + 1);
    if (p) memcpy(p, s, n), p[n] = 0;
    return p;
}
extern "C" char *small_strdup(const char *s) { return small_strndup(s, PTRDIFF_MAX - 1); }

void *operator new(size_t n) {
    if (void *const p = small_malloc(n)) return p;
    abort();  // (no exceptions here)
}
void *operator new[](size_t n) { return operator new(n); }
void operator delete(void *p) noexcept { small_free(p); }
void operator delete[](void *p) noexcept { small_free(p); }
void operator delete(void *p, size_t) noexcept { small_free(p); }
void operator delete[](void *p, size_t) noexcept { small_free(p); }
