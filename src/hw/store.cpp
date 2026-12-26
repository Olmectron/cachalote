#include "store.h"

#include <algorithm>
#include <cstdio>

void Blocks::resize(u32 n) {
    at.resize((n + SIZE - 1) / SIZE);
    if (const u32 in = n % SIZE; n < bytes && in && at.back()) {
        auto p = std::make_shared<Piece>(*at.back());
        memset(p->data() + in, 0, SIZE - in), at.back() = std::move(p);
    }
    bytes = n;
}
void Blocks::read(u32 from, void *to, u32 n) const {
    for (u8 *t = (u8 *)to; n;) {
        const u32 in = from % SIZE, k = std::min(n, SIZE - in);
        if (const auto &p = at[from / SIZE]) memcpy(t, p->data() + in, k);
        else memset(t, 0, k);
        t += k, from += k, n -= k;
    }
}
bool Blocks::zeros(const u8 *p, u32 n) { return !n || (!*p && !memcmp(p, p + 1, n - 1)); }
void Blocks::write(u32 to, const void *from, u32 n) {
    if (to + n > bytes) resize(to + n);
    for (const u8 *f = (const u8 *)from; n;) {
        const u32 in = to % SIZE, k = std::min(n, SIZE - in);
        auto &p = at[to / SIZE];
        if (p ? memcmp(p->data() + in, f, k) : !zeros(f, k)) {
            // (somebody who's writing a copy to the card may have it too: then it's another from now on. Nobody else makes copies of ours)
            if (p.use_count() != 1) p = p ? std::make_shared<Piece>(*p) : std::make_shared<Piece>();
            std::atomic_thread_fence(std::memory_order_acquire);
            memcpy(const_cast<u8 *>(p->data()) + in, f, k);
        }
        f += k, to += k, n -= k;
    }
}
bool Blocks::same(const std::shared_ptr<const Piece> &a, const std::shared_ptr<const Piece> &b) {
    if (a == b) return true;
    if (a && b) return *a == *b;
    return zeros((a ? a : b)->data(), SIZE);
}

u64 sum_of(const u8 *p, size_t n) {
    u64 h = 0x9E3779B97F4A7C15ull ^ n;
    for (; n >= 8; p += 8, n -= 8) { u64 x; memcpy(&x, p, 8), h = (h ^ x) * 0xFF51AFD7ED558CCDull, h ^= h >> 32; }
    for (; n; p++, n--) h = (h ^ *p) * 0x100000001B3ull;
    return h ^ h >> 29;
}

constexpr u32 PLACE = 0x2000;
static const char k_next[] = "TGWNEXT1";  // then how many, 4 bytes each: which; their sum; their bytes
static bool put_in_place(const std::string &path, const std::vector<u32> &which, const u8 *bytes) {  // `bytes`: one after the other
    FILE *f = fopen(path.c_str(), "r+b");
    if (!f) return false;
    bool ok = true;
    for (size_t k = 0; k < which.size() && ok; k++) ok = !fseek(f, which[k] * PLACE, SEEK_SET) && fwrite(bytes + k * PLACE, 1, PLACE, f) == PLACE;
    return !fclose(f) && ok;
}
bool InPlace::open(std::vector<u8> &out) {
    const std::string next = path + ".next";
    if (FILE *f = fopen(next.c_str(), "rb")) {  // (turned off in the middle, or just before)
        char h[8];
        u32 n = 0;
        u64 sum = 0;
        std::vector<u32> which;
        std::vector<u8> d;
        const bool whole = fread(h, 1, 8, f) == 8 && !memcmp(h, k_next, 8) && fread(&n, 4, 1, f) == 1 && n && n <= 1 << 11 && (which.resize(n), fread(which.data(), 4, n, f) == n) && fread(&sum, 8, 1, f) == 1
            && (d.resize(n * PLACE), fread(d.data(), 1, d.size(), f) == d.size()) && (sum_of(d.data(), d.size()) ^ sum_of((const u8 *)which.data(), 4 * n)) == sum;
        fclose(f);
        if (!whole || put_in_place(path, which, d.data())) remove(next.c_str());
        LOG("[card] %s: its last change was %s\n", path.c_str(), whole ? "written now" : "cut short, and isn't there");
    }
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    rewind(f);
    if (size >= 1 << 19 && size <= 1 << 24 && !(size & (size - 1))) out.resize(size);
    const bool whole = fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    if (whole && (long)out.size() == size) there = out;
    else LOG("[card] %s is cut short\n", path.c_str());
    return true;
}
bool InPlace::write(const std::vector<u8> &now) {
    std::vector<u32> which;
    std::vector<u8> d;
    if (there.size() == now.size())
        for (u32 k = 0; k < now.size() / PLACE; k++)
            if (memcmp(&there[k * PLACE], &now[k * PLACE], PLACE)) which.push_back(k), d.insert(d.end(), &now[k * PLACE], &now[k * PLACE] + PLACE);
    const std::string part = path + (which.empty() ? ".new" : ".next");
    if (there.size() == now.size() && which.empty()) return true;
    FILE *f = fopen(part.c_str(), "wb");
    if (!f) return LOG("[card] %s can't be written\n", part.c_str()), false;
    bool ok;
    if (which.empty()) ok = fwrite(now.data(), 1, now.size(), f) == now.size();
    else {
        const u32 n = which.size();
        const u64 sum = sum_of(d.data(), d.size()) ^ sum_of((const u8 *)which.data(), 4 * n);
        ok = fwrite(k_next, 1, 8, f) == 8 && fwrite(&n, 4, 1, f) == 1 && fwrite(which.data(), 4, n, f) == n && fwrite(&sum, 8, 1, f) == 1 && fwrite(d.data(), 1, d.size(), f) == d.size();
    }
    if (fclose(f) || !ok) return LOG("[card] %s wasn't written whole\n", part.c_str()), false;
    if (which.empty()) { if (remove(path.c_str()), rename(part.c_str(), path.c_str())) return false; }
    else if (!put_in_place(path, which, d.data())) return there.clear(), false;  // (all of it, the next time)
    else remove(part.c_str());
    return there = now, true;
}
