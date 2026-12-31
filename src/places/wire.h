// A connection to a server, and the numbers sent over it.
#pragma once
#include <string>
#include <vector>

#include "../common.h"

namespace places {
struct Wire {
    int fd = -1;
    std::string why;
    ~Wire() { shut(); }
    // Numbers or a name. patience: ms, for it to answer at all; after that, k_wait for each piece
    bool dial(const std::string &host, u16 port, int patience = 4000);
    bool dial_as_root(const std::string &host, u16 port);  // from a port under 1024, as NFS's servers like it; any other if there's none
    bool put(const void *p, size_t n);
    bool put(const std::vector<u8> &v) { return put(v.data(), v.size()); }
    bool take(void *p, size_t n);       // all of it
    int some(void *p, size_t most);     // what there is; 0: the other end closed; under 0: it broke
    bool line(std::string &to);         // up to a \n, without it
    void shut();
    void cut();   // the same in the middle of what the other side sends: it's told at once
    explicit operator bool() const { return fd >= 0; }

private:
    std::string kept;  // what came after a line
    bool lost(const char *what);
    bool dial(const std::string &host, u16 port, int patience, bool root);
};

struct Bytes : std::vector<u8> {  // what's sent, little or big endian
    void b(u8 v) { push_back(v); }
    void h(u16 v) { b(v), b(v >> 8); }
    void w(u32 v) { h(v), h(v >> 16); }
    void d(u64 v) { w(v), w(v >> 32); }
    void bw(u32 v) { b(v >> 24), b(v >> 16), b(v >> 8), b(v); }
    void bd(u64 v) { bw(v >> 32), bw(v); }
    void raw(const void *p, size_t n) { insert(end(), (const u8 *)p, (const u8 *)p + n); }
    void fill(size_t to, u8 with = 0) { if (size() < to) resize(to, with); }
};
struct Bits {  // what came: out of it, everything is 0, and `bad`
    const u8 *p, *e;
    bool bad = false;
    Bits(const u8 *from, size_t n) : p(from), e(from + n) {}
    explicit Bits(const std::vector<u8> &v) : Bits(v.data(), v.size()) {}
    const u8 *skip(size_t n) { if ((size_t)(e - p) < n) return bad = true, p = e, nullptr; const u8 *q = p; return p += n, q; }
    u8 b() { const u8 *q = skip(1); return q ? *q : 0; }
    u16 h() { const u8 *q = skip(2); return q ? q[0] | q[1] << 8 : 0; }
    u32 w() { const u8 *q = skip(4); return q ? q[0] | q[1] << 8 | q[2] << 16 | (u32)q[3] << 24 : 0; }
    u64 d() { const u64 l = w(); return l | (u64)w() << 32; }
    u32 bw() { const u8 *q = skip(4); return q ? (u32)q[0] << 24 | q[1] << 16 | q[2] << 8 | q[3] : 0; }
    u64 bd() { const u64 l = bw(); return l << 32 | bw(); }
};
std::u16string wide(const std::string &utf8);
std::string narrow(const u8 *utf16, size_t bytes);
std::string unescape(const std::string &s);            // %20 and so on
std::string escape(const std::string &s, bool path);   // path: its / stay
}  // namespace places
