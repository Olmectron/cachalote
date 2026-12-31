#include "search.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>

const char *const Search::k_types[TYPES] = {"0 to 255 (1 byte)", "0 to 65535 (2 bytes)", "Larger (4 bytes)", "With decimals"};

bool Search::parse(Type t, const std::string &s, u32 &bits) {
    char *end = nullptr;
    if (t == FLOAT) {
        const float f = strtof(s.c_str(), &end);
        bits = std::bit_cast<u32>(f);
        return end != s.c_str() && !*end && std::isfinite(f);
    }
    const long long v = strtoll(s.c_str(), &end, 0), most = 1ll << 8 * size_of(t);
    bits = (u32)v & (u32)(most - 1);
    return end != s.c_str() && !*end && v < most && v >= -most / 2;
}
std::string Search::show(Type t, u32 bits) {
    char s[48];
    if (t == FLOAT) snprintf(s, sizeof s, "%.6g", std::bit_cast<float>(bits)); else snprintf(s, sizeof s, "%u", bits);
    return s;
}
u8 *Search::at(u32 a, u32 n) const {
    for (const Part &p : parts) if (a >= p.at && a + n <= p.at + p.n) return p.p + (a - p.at);
    return nullptr;
}
static u32 value_at(Search::Type t, const u8 *p) { return t == Search::BYTE ? *p : t == Search::HALF ? be16(p) : be32(p); }
u32 Search::read(Type t, u32 a) const { const u8 *const p = at(a, size_of(t)); return p ? value_at(t, p) : 0; }
void Search::write(Type t, u32 a, u32 bits) const {
    if (u8 *const p = at(a, size_of(t))) for (u32 k = 0, n = size_of(t); k < n; k++) p[k] = bits >> 8 * (n - 1 - k);
}
const Search::Held *Search::is_held(u32 a) const { for (const Held &h : held) if (h.at == a) return &h; return nullptr; }
void Search::hold(Type t, u32 a, u32 bits, bool yes) {
    std::erase_if(held, [&](const Held &h) { return h.at == a; });
    if (yes) held.push_back({a, bits, t});
}

void Search::begin(const u32 *value) {
    was.clear(), here.clear(), found = 0, on = true;
    const u32 n = size_of(type);
    for (const Part &p : parts) {
        was.emplace_back(p.p, p.p + p.n);
        const u32 places = p.n / n;
        here.emplace_back((places + 63) / 64, ~0ull);
        if (places % 64) here.back().back() = (1ull << places % 64) - 1;
        found += places;
    }
    if (value) keep(EQUAL, *value);
}
void Search::keep(Keep k, u32 value) {
    if (!on) return;
    const u32 n = size_of(type);
    const auto less = [&](u32 a, u32 b) { return type == FLOAT ? std::bit_cast<float>(a) < std::bit_cast<float>(b) : a < b; };
    // (as it's shown: nobody sees a number's last digits, and 2.5 is what's near enough to it)
    const float f = std::bit_cast<float>(value), near = std::max(std::fabs(f) * 1e-4f, 1e-4f);
    const auto equal = [&](u32 v) { return type != FLOAT ? v == value : std::fabs(std::bit_cast<float>(v) - f) <= near; };
    found = 0;
    for (size_t j = 0; j < parts.size() && j < here.size(); j++) {
        const u8 *const now = parts[j].p, *const old = was[j].data();
        std::vector<u64> &in = here[j];
        for (size_t w = 0; w < in.size(); w++) {
            u64 left = in[w], stays = 0;
            if (!left) continue;
            for (; left; left &= left - 1) {
                const u32 b = std::countr_zero(left);
                const u8 *const p = now + (w * 64 + b) * n;
                const u32 v = value_at(type, p);
                if (k == EQUAL ? equal(v) : [&] { const u32 o = value_at(type, old + (w * 64 + b) * n); return k == CHANGED ? v != o : k == SAME ? v == o : k == MORE ? less(o, v) : less(v, o); }()) stays |= 1ull << b;
            }
            in[w] = stays, found += std::popcount(stays);
        }
        memcpy(was[j].data(), now, parts[j].n);
    }
}
void Search::end() { on = false, found = 0, was = {}, here = {}; }
std::vector<u32> Search::places(size_t most) const {
    std::vector<u32> v;
    const u32 n = size_of(type);
    for (size_t j = 0; j < here.size() && v.size() < most; j++)
        for (size_t w = 0; w < here[j].size() && v.size() < most; w++)
            for (u64 left = here[j][w]; left && v.size() < most; left &= left - 1) v.push_back(parts[j].at + (u32)(w * 64 + std::countr_zero(left)) * n);
    return v;
}
