// The places games can be in: digests against their documents' own examples, addresses there and back, and, with a server (tests/places.py), a folder's list
// and a file read in every way, against the same file here.
// g++ -std=c++20 -O2 -pthread tests/places.cpp src/places/*.cpp && ./a.out [URL FOLDER FILE LOCAL [quick]]
#include <chrono>
#include <cstdarg>
#include <cstdlib>
#include <random>
#include <thread>

#include "../src/places/digest.h"
#include "../src/places/places.h"

using namespace places;
void log_line(const char *f, ...) { va_list a; va_start(a, f), vfprintf(stderr, f, a), va_end(a); }
static int bad, all;
static void is(bool ok, const char *what) { all++, bad += !ok; if (!ok) printf("BAD: %s\n", what); }
template <class T> static std::string hex(const T &v) { std::string s; char b[3]; for (const u8 c : v) snprintf(b, 3, "%02x", c), s += b; return s; }

int main(int n, char **v) {
    const auto p = [](const char *s) { return (const u8 *)s; };
    if (n < 5) {
        is(hex(digest::md4(p("abc"), 3)) == "a448017aaf21d8525fc10ae87aa6729d", "MD4");
        is(hex(digest::md5(p("abc"), 3)) == "900150983cd24fb0d6963f7d28e17f72", "MD5");
        is(hex(digest::md5(p("12345678901234567890123456789012345678901234567890123456789012345678901234567890"), 80)) == "57edf4a22be3c955ac49da2e2107b67a", "MD5, two pieces");
        is(hex(digest::sha256(p("abc"), 3)) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256");
        is(hex(digest::sha256(p("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"), 56)) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "SHA-256, two pieces");
        is(hex(digest::hmac(digest::sha256, p("Jefe"), 4, p("what do ya want for nothing?"), 28)) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", "HMAC-SHA-256");
        is(hex(digest::hmac(digest::md5, p("Jefe"), 4, p("what do ya want for nothing?"), 28)) == "750c783e6ab0b503eaa86e310a5db738", "HMAC-MD5");
        Where w;
        is(parse("smb://A%20B:p%40%3Aw@nas:1445/games/Wii%20U/", w) && w.kind == SMB && w.user == "A B" && w.password == "p@:w" && w.host == "nas" && w.port == 1445 && w.folder == "/games/Wii U", "an address");
        is(w.text() == "smb://A%20B:p%40%3Aw@nas:1445/games/Wii%20U" && w.text(false) == "smb://A%20B@nas:1445/games/Wii%20U", "and back, without its password too");
        is(parse("nxn://192.168.1.2", w) && w.kind == NXN && w.folder.empty() && !w.port && w.user.empty() && !parse("https://x/", w) && !parse("nas", w), "short ones, and what isn't one");
        std::vector<Where> o{{}};
        o[0].name = "NAS";
        is(good_name("nas", o) == "nas 2" && good_name(" a/b: ", o) == "ab" && good_name("..", o) == "Network", "names");
        return printf("%d of %d right\n", all - bad, all), bad;
    }
    Where w;
    if (!parse(v[1], w)) return puts("no such address"), 1;
    w.name = "test";
    open_book("/dev/null"), keep({w});
    {
        std::vector<Entry> l;
        std::string y;
        Entry e;
        is(!look(std::string("TEST/") + v[2], l, y) && !l.empty(), "its list, by its name");
        FILE *f = fopen(v[4], "rb");
        if (f) fseeko(f, 0, SEEK_END), is(!about(std::string("test") + v[3], e, y) && !e.dir && e.size == (u64)ftello(f), "a file, by its name"), fclose(f);
        is(about(std::string("test") + v[3] + "x", e, y) == NOT_THERE && about("other/a", e, y) == NOT_THERE && !about("test", e, y) && e.dir, "what isn't there");
        const auto t0 = std::chrono::steady_clock::now();
        for (int k = 0; k < 200 && !bad; k++) is(!!open(std::string("test") + v[3], y), "opened again and again");
        printf("200 times opened: %.0f ms\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() * 1e3);
    }
    auto at = make(w);
    std::vector<Entry> in;
    if (at->start() || at->list(v[2], in)) return printf("%s: %s\n", v[1], at->why.c_str()), 1;
    for (const Entry &e : in) printf("%s %12lld %s\n", e.dir ? "D" : "F", (long long)e.size, e.name.c_str());
    u64 none = 0;
    printf("one that isn't there: %d, %s\n", at->open(std::string(v[2]) + "/not there", none), at->why.c_str());
    std::string why;
    auto r = open_file(w, v[3], why);
    if (!r) return printf("%s\n", why.c_str()), 1;
    FILE *f = fopen(v[4], "rb");
    fseeko(f, 0, SEEK_END);
    is((u64)ftello(f) == r->size, "its size");
    std::vector<u8> a, b;
    const auto same = [&](u64 from, u32 size) {
        a.assign(size, 1), b.assign(size, 2);
        fseeko(f, from, SEEK_SET);
        return r->read(from, a.data(), size) && fread(b.data(), 1, size, f) == size && a == b;
    };
    std::mt19937_64 random(1);
    const u64 size = r->size;
    bool good = true;
    for (int k = 0; k < 300 && good; k++) { const u32 l = 1 + random() % (k % 3 ? 5000 : 700000); good = l <= size && same(random() % (size - l + 1), l); }
    is(good, "anywhere, any size");
    good = true;
    u64 x = 0, y = size / 2;  // two at once, in small steps
    for (int k = 0; k < 1500 && good; k++) { const u32 l = 1 + random() % 40000; if (x + l <= size) good = same(x, l), x += l; if (good && !(k & 3) && y + 4096 <= size) good = same(y, 4096), y += 4096; }
    is(good, "one after another, two ways at once");
    is(same(size - 1, 1) && !r->read(size, a.data(), 1), "its end");
    std::atomic<bool> fine{true};
    std::thread t([&] { std::vector<u8> c(100000), d(100000); FILE *g = fopen(v[4], "rb"); for (u64 q = 0; q + 100000 <= std::min<u64>(size, 20000000); q += 100000) { fseeko(g, q, SEEK_SET); if (!r->read(q, c.data(), 100000) || fread(d.data(), 1, 100000, g) != 100000 || c != d) fine = false; } fclose(g); });
    for (int k = 0; k < 100; k++) if (!same(random() % (size - 60000), 60000)) fine = false;
    t.join(), is(fine, "from two threads");
    for (const u32 step : {32u << 10, 1u << 20}) {
        r = open_file(w, v[3], why);
        const auto t0 = std::chrono::steady_clock::now();
        const u64 most = std::min<u64>(size, 200 << 20) / step * step;
        a.resize(step);
        for (u64 q = 0; q < most; q += step) if (!r->read(q, a.data(), step)) { is(false, "all of it"); break; }
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        printf("%u KB at a time: %.0f MB/s\n", step >> 10, most / 1e6 / s);
    }
    return printf("%s: %d of %d right\n", v[1], all - bad, all), bad;
}
