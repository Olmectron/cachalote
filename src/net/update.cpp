#include "update.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <strings.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#include "../../wiiu/inflate.h"
#include "../icon/cover.h"
#include "../places/digest.h"
#include "json.h"

namespace update {
namespace {
const char k_host[] = "api.github.com", k_list[] = "/repos/Olmectron/cachalote/releases?per_page=20", k_program[] = "/cachalote.nro";
constexpr u32 PIECE = 1 << 20, TRIES = 6;

u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
u32 le32(const u8 *p) { return le16(p) | (u32)le16(p + 2) << 16; }
u32 crc(const u8 *p, size_t n) {
    u32 table[256];
    for (u32 k = 0; k < 256; k++) {
        table[k] = k;
        for (int j = 0; j < 8; j++) table[k] = table[k] & 1 ? 0xEDB88320 ^ table[k] >> 1 : table[k] >> 1;
    }
    u32 c = ~0u;
    while (n--) c = table[(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}
bool ends(const std::string &s, const std::string &e) { return s.size() >= e.size() && !strcasecmp(s.c_str() + s.size() - e.size(), e.c_str()); }
bool read_file(const std::string &path, std::vector<u8> &to) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    setvbuf(f, nullptr, _IONBF, 0), fseek(f, 0, SEEK_END), to.resize((size_t)std::max(0l, ftell(f))), rewind(f);
    const bool good = fread(to.data(), 1, to.size(), f) == to.size();
    return fclose(f), good;
}
std::string line_of(const std::string &path) {
    char t[64] = "";
    if (FILE *f = fopen(path.c_str(), "r")) t[fread(t, 1, 63, f)] = 0, fclose(f);
    t[strcspn(t, "\r\n")] = 0;
    return t;
}
void write_line(const std::string &path, const std::string &line) { if (FILE *f = fopen(path.c_str(), "w")) fprintf(f, "%s\n", line.c_str()), fclose(f); }
void pause(icon::Net &net, u32 tenths) { for (u32 k = 0; k < tenths && !net.stopped; k++) std::this_thread::sleep_for(std::chrono::milliseconds(100)); }
}  // namespace

std::string folder;
void tell(const char *f, ...) {
    char t[600];
    va_list a;
    va_start(a, f), vsnprintf(t, sizeof t, f, a), va_end(a);
    LOG("[update] %s\n", t);
    static std::mutex mutex;
    const std::lock_guard l(mutex);
    if (folder.empty()) return;
    const std::string path = folder + "/log.txt";
    static bool looked;
    if (!std::exchange(looked, true)) {  // (its first half goes, once it's long)
        struct stat s;
        std::vector<u8> all;
        if (!stat(path.c_str(), &s) && s.st_size > 96 << 10 && read_file(path, all)) {
            const auto from = std::find(all.begin() + all.size() / 2, all.end(), '\n');
            if (FILE *o = fopen(path.c_str(), "wb")) fwrite(&*from, 1, all.end() - from, o), fclose(o);
        }
    }
    const time_t now = time(nullptr);
    char when[32] = "";
    if (const tm *const c = gmtime(&now)) strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S UTC", c);
    if (FILE *o = fopen(path.c_str(), "a")) fprintf(o, "%s  %s\n", when, t), fclose(o);
}

int compare(const std::string &a, const std::string &b) {
    const char *p = a.c_str(), *q = b.c_str();
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    while (*p || *q) {
        if (digit(*p) || digit(*q)) {
            if (!digit(*p) || !digit(*q)) return digit(*p) ? (*q == '-' || !*q ? 1 : -1) : (*p == '-' || !*p ? -1 : 1);
            char *e, *g;
            const unsigned long m = strtoul(p, &e, 10), n = strtoul(q, &g, 10);
            if (m != n) return m > n ? 1 : -1;
            p = e, q = g;
            continue;
        }
        if (*p == *q) { p++, q++; continue; }
        // (what's after a "-" comes before the same one without it; one more number, after it)
        const auto place = [](char c) { return c == '-' ? 0 : !c ? 1 : c == '.' ? 2 : 3; };
        return place(*p) != place(*q) ? place(*p) - place(*q) : *p > *q ? 1 : -1;
    }
    return 0;
}
bool split(const std::string &url, std::string &host, std::string &path) {
    if (strncasecmp(url.c_str(), "https://", 8)) return false;
    const size_t slash = std::min(url.find('/', 8), url.size());
    host = url.substr(8, slash - 8), path = slash < url.size() ? url.substr(slash) : "/";
    return !host.empty() && host.find_first_of("@: \r\n") == host.npos && path.find_first_of(" \r\n") == path.npos;
}

std::vector<Release> read(const std::string &json, const std::string &console) {
    std::vector<Release> all;
    for (const Json &j : Json::read(json).list) {
        Release r;
        r.version = j["tag_name"].text, r.title = j["name"].text, r.notes = j["body"].text, r.day = j["published_at"].text.substr(0, 10), r.early = j["prerelease"].is();
        if (!r.version.empty() && (r.version[0] | 32) == 'v') r.version.erase(0, 1);
        if (r.version.empty() || j["draft"].is()) continue;
        for (const Json &a : j["assets"].list) {
            if (!ends(a["name"].text, "-" + console + ".zip") || !split(a["browser_download_url"].text, r.host, r.path)) continue;
            r.size = a["size"].number();
            if (const std::string &d = a["digest"].text; !d.rfind("sha256:", 0)) r.sum = d.substr(7);
            break;
        }
        if (r.size) all.push_back(std::move(r));
    }
    std::stable_sort(all.begin(), all.end(), [](const Release &a, const Release &b) { return compare(a.version, b.version) > 0; });
    return all;
}
bool look(icon::Net &net, const std::string &console, std::vector<Release> &to, std::string &why) {
    std::string body;
    int is = 0;
    for (u32 k = 0; k < 3 && !net.stopped; k++) {
        if (k) pause(net, 10 * k);
        if ((is = net.get(k_host, k_list, body, why))) break;
    }
    if (is != 200) {
        if (is == 403 || is == 429) why = "GitHub has been asked too many times from this network: in an hour it will answer again";
        else if (is) why = "GitHub answered " + std::to_string(is);
        return tell("the list of versions couldn't be read: %s", why.c_str()), false;
    }
    to = read(body, console);
    std::string names;
    for (const Release &r : to) names += " " + r.version + (r.early ? " (early)" : "");
    tell("the list: %zu bytes, %zu versions for %s:%s", body.size(), to.size(), console.c_str(), names.c_str());
    return !to.empty() || (why = "no version for this console was found", false);
}

bool program_in(const std::vector<u8> &zip, std::vector<u8> &program, std::string &why) {
    size_t end = zip.size() < 22 ? 0 : zip.size() - 22;
    while (end && le32(&zip[end]) != 0x06054B50) end--;
    if (!end) return why = "what came isn't a whole .zip file", false;
    const u32 n = le16(&zip[end + 10]);
    size_t p = le32(&zip[end + 16]);
    for (u32 k = 0; k < n && p + 46 <= end && le32(&zip[p]) == 0x02014B50; k++) {
        const u8 *const e = &zip[p];
        const size_t name = le16(e + 28), at = le32(e + 42);
        const u32 packed = le32(e + 20), whole = le32(e + 24), how = le16(e + 10);
        if (p + 46 + name > end) break;
        p += 46 + name + le16(e + 30) + le16(e + 32);
        if (!ends(std::string((const char *)e + 46, name), k_program)) continue;
        if (at + 30 > end) break;
        const size_t from = at + 30 + le16(&zip[at + 26]) + le16(&zip[at + 28]);
        if (from + packed > end || whole < 0x1000 || whole > 200u << 20 || (how ? how != 8 : packed != whole)) break;
        program.assign(whole, 0);
        if (!how) memcpy(program.data(), &zip[from], whole);
        else if (Inflate z{&zip[from], &zip[from] + packed, program.data(), program.data(), program.data() + whole}; !z.run()) break;
        if (crc(program.data(), whole) != le32(e + 16)) break;
        if (memcmp(&program[0x10], "NRO0", 4) || le32(&program[0x18]) > whole) return why = "what's in it isn't a program for the console", false;
        return true;
    }
    return program.clear(), why = "the program in it is damaged, or isn't there", false;
}

bool bring(icon::Net &net, const Release &r, std::atomic<u64> &have, std::vector<u8> &program, std::string &why) {
    tell("bringing %s: %llu bytes, sum %s, from %s%s", r.version.c_str(), (unsigned long long)r.size, r.sum.empty() ? "none" : r.sum.c_str(), r.host.c_str(), r.path.c_str());
    if (r.size < 1000 || r.size > 200u << 20) return why = "its size makes no sense", tell("%s", why.c_str()), false;
    std::vector<u8> zip;
    zip.reserve(r.size);
    std::string host = r.host, path = r.path, body;
    const auto began = std::chrono::steady_clock::now();
    const auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
    u32 tenth = 1;
    for (u32 failed = 0, moves = 0; zip.size() < r.size;) {
        if (net.stopped) return why = "stopped", tell("stopped, with %zu bytes", zip.size()), false;
        net.from = zip.size(), net.up_to = std::min<u64>(r.size, zip.size() + PIECE);
        const u64 want = net.up_to - net.from;
        const int is = net.get(host, path, body, why);
        if (is / 100 == 3 && moves++ < 8 && split(net.moved, host, path)) {  // (GitHub keeps them in another place, whose address is good for a while)
            tell("it's at %s (%d)", host.c_str(), is);
            continue;
        }
        if (is == 206 && body.size() == want) zip.insert(zip.end(), body.begin(), body.end()), failed = moves = 0;
        else if (is == 200 && body.size() == r.size) zip.assign(body.begin(), body.end());  // (all at once: it doesn't know of parts)
        else {
            if (is) why = host + " answered " + std::to_string(is) + ", with " + std::to_string(body.size()) + " bytes";
            tell("%s; at %zu of %llu bytes, %.1f s, time %u", why.c_str(), zip.size(), (unsigned long long)r.size, seconds(), failed + 1);
            if (++failed >= TRIES) return false;
            host = r.host, path = r.path, moves = 0, pause(net, 10 * failed);
            continue;
        }
        have = zip.size();
        for (; tenth <= 10 && zip.size() * 10 >= r.size * tenth; tenth++) if (zip.size() * 10 < r.size * (tenth + 1) || tenth == 10) tell("%u%%: %zu bytes, %.1f s, %.0f KB/s", tenth * 10, zip.size(), seconds(), (double)zip.size() / 1024 / std::max(0.001, seconds()));
    }
    const auto sum = digest::sha256(zip.data(), zip.size());
    std::string is;
    for (const u8 b : sum) { char t[3]; snprintf(t, sizeof t, "%02x", b), is += t; }
    if (!r.sum.empty() && strcasecmp(is.c_str(), r.sum.c_str())) return why = "what came isn't what was published", tell("its sum is %s: %s", is.c_str(), why.c_str()), false;
    if (!program_in(zip, program, why)) return tell("%s", why.c_str()), false;
    return tell("all of it came, and its sum is right: a program of %zu bytes", program.size()), true;
}

std::string before(const std::string &folder) {
    struct stat s;
    return stat((folder + "/before.nro").c_str(), &s) ? "" : line_of(folder + "/before.txt");
}
bool put(const std::string &self, const std::string &folder, const std::vector<u8> &program, const std::string &was, std::string &why) {
    const std::string next = self + ".new", kept = folder + "/before.nro";
    const auto failed = [&](const char *what) { return why = std::string(what) + " (" + strerror(errno) + ")", tell("%s", why.c_str()), remove(next.c_str()), false; };
    FILE *f = fopen(next.c_str(), "wb");
    if (!f) return failed("the card can't be written");
    setvbuf(f, nullptr, _IONBF, 0);
    bool good = true;
    for (size_t at = 0, n; good && at < program.size(); at += n) n = std::min<size_t>(1 << 20, program.size() - at), good = fwrite(&program[at], 1, n, f) == n;
    good &= !fsync(fileno(f)), good &= !fclose(f);
    if (!good) return failed("it couldn't be written whole: is the card full?");
    {
        std::vector<u8> again;
        if (!read_file(next, again) || again != program) return failed("the card doesn't give back what was written");
    }
    remove(kept.c_str()), remove((folder + "/before.txt").c_str());
    if (rename(self.c_str(), kept.c_str())) return failed("the program's file can't be moved");
    if (rename(next.c_str(), self.c_str())) { const int is = errno; rename(kept.c_str(), self.c_str()), errno = is; return failed("the new one can't be put in its place"); }
    write_line(folder + "/before.txt", was);
    return tell("it's in %s; the one there was, %s, is kept in %s", self.c_str(), was.c_str(), kept.c_str()), true;
}
bool put_back(const std::string &self, const std::string &folder, const std::string &is, std::string &why) {
    const std::string kept = folder + "/before.nro", mean = folder + "/now.nro", was = before(folder);
    const auto failed = [&](const char *what) { return why = std::string(what) + " (" + strerror(errno) + ")", tell("%s", why.c_str()), false; };
    remove(mean.c_str());
    if (rename(self.c_str(), mean.c_str())) return failed("the program's file can't be moved");
    if (rename(kept.c_str(), self.c_str())) { const int e = errno; rename(mean.c_str(), self.c_str()), errno = e; return failed("the earlier one can't be put in its place"); }
    rename(mean.c_str(), kept.c_str()), write_line(folder + "/before.txt", is);
    return tell("back to %s; %s is kept", was.c_str(), is.c_str()), true;
}

void Ways::load(const std::string &folder) {
    FILE *f = fopen((folder + "/settings.txt").c_str(), "r");
    if (!f) return;
    for (char t[128]; fgets(t, sizeof t, f);) {
        t[strcspn(t, "\r\n")] = 0;
        char *const v = strchr(t, '=');
        if (!v) continue;
        *v = 0;
        const std::string is = t, to = v + 1;
        if (is == "by-itself") by_itself = atoi(v + 1);
        else if (is == "early") early = atoi(v + 1);
        else if (is == "passed") passed = to;
        else if (is == "looked") looked = atoll(v + 1);
        else if (is == "later") later = atoll(v + 1);
    }
    fclose(f);
}
void Ways::save(const std::string &folder) const {
    if (FILE *f = fopen((folder + "/settings.txt").c_str(), "w")) {
        fprintf(f, "by-itself=%d\nearly=%d\npassed=%s\nlooked=%lld\nlater=%lld\n", by_itself, early, passed.c_str(), (long long)looked, (long long)later), fclose(f);
    }
}
const Release *Ways::news(const std::vector<Release> &all, const std::string &is) const {
    for (const Release &r : all) if (early || !r.early) return compare(r.version, is) > 0 && r.version != passed ? &r : nullptr;
    return nullptr;
}
}  // namespace update
