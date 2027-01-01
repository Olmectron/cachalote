#include "link.h"

#ifdef __SWITCH__
#include <switch.h>
#endif
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

#include "../hw/platform.h"
#include "jpeg_enc.h"

#ifdef __SWITCH__
static bool g_sockets;
static u32 g_asked;  // how many times they were
static std::mutex g_opening;
bool switch_sockets(u32 *mine) {
    const std::lock_guard l(g_opening);
    ++g_asked;
    if (g_sockets) return true;
    // (rooms large enough for games to come from the network: places/)
    SocketInitConfig c = *socketGetDefaultInitConfig();
    c.tcp_rx_buf_size = 0x40000, c.tcp_rx_buf_max_size = 0x200000, c.tcp_tx_buf_size = 0x20000, c.tcp_tx_buf_max_size = 0x80000;
    Result rc = socketInitialize(&c);
    if (R_FAILED(rc)) LOG("[net] the usual sockets: %08x\n", rc), rc = socketInitializeDefault();
    if (R_FAILED(rc)) return LOG("[net] no sockets: %08x\n", rc), false;
    if (mine) *mine = g_asked;
    return g_sockets = true;
}
bool switch_sockets() { return switch_sockets(nullptr); }
void switch_sockets_close(u32 mine) {
    const std::lock_guard l(g_opening);
    if (g_sockets && (!mine || mine == g_asked)) socketExit(), g_sockets = false;
}
#endif

namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
constexpr u16 PORT = 28300;
constexpr u32 HEAD = 5, CHUNK = 1200, SOUND = 160, SOUND_RATE = 32728;
u16 rd16(const u8 *p) { return p[0] | p[1] << 8; }
u32 rd32(const u8 *p) { return rd16(p) | (u32)rd16(p + 2) << 16; }
void wr16(u8 *p, u16 v) { p[0] = v, p[1] = v >> 8; }
void wr32(u8 *p, u32 v) { wr16(p, v), wr16(p + 2, v >> 16); }
void head(u8 *p, u8 type) { memcpy(p, "DKGS", 4), p[4] = type; }

struct Sender final : Link {
    const bool wireless;
    std::atomic<bool> on{true}, broken{false}, asked_menu{false};
    std::mutex mutex;
    std::condition_variable wake;
    // the other console (mutex)
    bool there = false, sound_wanted = false;
    sockaddr_in who{};
    Clock::time_point seen, input_at, asked_at;
    u8 quality = 70, most_fps = 30;
    // what's held there, and what was pressed a moment ago: a press that comes and goes between two looks of the program's isn't lost
    controls::Hand held;
    u32 number = 0;
    bool numbered = false, counted = false;
    u8 touches = 0;
    Clock::time_point pressed[16], touched;
    float touched_at[2]{};
    // the picture (mutex): asked for, given
    bool asked = false, given = false, given_up = false;
    std::vector<u8> picture;
    std::vector<s16> heard;
    std::string words;
    std::atomic<u32> newest{0}, whole{0};
    // an amiibo there (mutex): the one it read, not taken yet; and what's asked to be written, sent until it's answered
    Amiibo figure;
    bool figure_here = false;
    std::vector<u8> writing;
    u32 write_number = 0;
    int written = -1;
    std::condition_variable answered;
    // the sound, on its way to the other's rate
    float place = 0;
    s16 last[2]{};
    std::thread sender;

    explicit Sender(bool w) : wireless(w) {
        sender = std::thread([this] {
            plat_link_starts(false);
            while (on) {
                broken = false, session();
                for (u32 k = 0; k < 40 && on; k++) std::this_thread::sleep_for(milliseconds(50));  // (there may be no network yet)
            }
        });
    }
    ~Sender() override { on = false, wake.notify_all(), sender.join(); }

    bool wants(bool ahead) override {
        std::lock_guard<std::mutex> l(mutex);
        const auto now = Clock::now();
        if (!there || asked || (given && !ahead) || now - asked_at < std::chrono::microseconds(1000000 / most_fps - 4000)) return false;
        return asked_at = now, asked = true;
    }
    void give(const u8 *rgba, bool up) override {
        {
            std::lock_guard<std::mutex> l(mutex);
            asked = false;
            if (!rgba || !there) return;
            picture.assign(rgba, rgba + 4 * W * H), given = true, given_up = up;
        }
        wake.notify_one();
    }
    bool hand(controls::Hand &h) override {
        std::lock_guard<std::mutex> l(mutex);
        const auto now = Clock::now();
        if (!there || now - input_at > milliseconds(500)) return false;
        h = held;
        if (!h.touching && now - touched < milliseconds(70)) h.touching = true, h.touch[0] = touched_at[0], h.touch[1] = touched_at[1];
        for (u32 k = 0; k < 16; k++) if (now - pressed[k] < milliseconds(50)) h.buttons |= 1 << k;
        return true;
    }
    bool menu() override { return asked_menu.exchange(false); }
    std::string said() override { std::lock_guard<std::mutex> l(mutex); return std::exchange(words, ""); }
    void sound(const s16 *p, u32 n, u32 rate) override {
        std::lock_guard<std::mutex> l(mutex);
        if (!there || !sound_wanted) return heard.clear();
        const float step = rate / (float)SOUND_RATE;
        for (u32 k = 0; k < n; k++, p += 2) {
            for (; place < 1; place += step) for (u32 c = 0; c < 2; c++) heard.push_back(last[c] + (p[c] - last[c]) * place);
            place -= 1, last[0] = p[0], last[1] = p[1];
        }
        if (heard.size() > 2 * 48 * SOUND) heard.erase(heard.begin(), heard.end() - 2 * 24 * SOUND);  // (it isn't taken: the newest of it)
        if (heard.size() >= 2 * SOUND) wake.notify_one();
    }

    bool amiibo(Amiibo &a) override { std::lock_guard<std::mutex> l(mutex); return figure_here && (a = figure, figure_here = false, true); }
    int write_amiibo(bool create, u32 whose, const u8 *uid, const u8 *data, u32 n) override {
        std::unique_lock<std::mutex> l(mutex);
        if (!there || n > 0xD8) return -1;
        writing.assign(HEAD + 18 + n, 0), written = -1;
        u8 *p = writing.data(), *b = p + HEAD;
        head(p, 9), wr32(b, ++write_number), b[4] = create, wr32(b + 5, whose), memcpy(b + 9, uid, 7), wr16(b + 16, n), memcpy(b + 18, data, n);
        wake.notify_all();
        answered.wait_for(l, std::chrono::seconds(8), [&] { return writing.empty(); });  // (a figure takes a second or two, and it may have to be held there again)
        return writing.clear(), written;
    }

    // ---- what comes
    void forget() { held = {}, numbered = counted = false, touched = {}, input_at = {}; for (auto &t : pressed) t = {}; }
    void packet(int sock, const u8 *d, u32 size, const sockaddr_in &from) {
        if (size < HEAD || memcmp(d, "DKGS", 4)) return;
        const u8 type = d[4], *b = d + HEAD;
        const u32 n = size - HEAD;
        const auto now = Clock::now();
        std::lock_guard<std::mutex> l(mutex);
        const bool same = there && who.sin_addr.s_addr == from.sin_addr.s_addr;
        if (type == 1 && n >= 3) {
            if (!same || who.sin_port != from.sin_port) forget(), newest = whole = 0, there = true, who = from, words = "Toronja Link is here", LOG("[link] %s is here\n", inet_ntoa(from.sin_addr));
            quality = std::clamp<u8>(b[1], 30, 90), most_fps = std::clamp<u8>(b[2], 5, 60), sound_wanted = n >= 4 && b[3] & 1, seen = now;
            u8 r[HEAD + 5];
            head(r, 4), wr16(r + HEAD, W), wr16(r + HEAD + 2, H), r[HEAD + 4] = 3;
            sendto(sock, r, sizeof r, 0, (const sockaddr *)&from, sizeof from);
        } else if (type == 2 && n >= 17 && same) {
            // (they can arrive twice, or an older one after a newer. One far behind is somebody who started counting again)
            const u32 k = rd32(b);
            if (numbered && (s32)(k - number) <= 0 && number - k < 1000) return;
            numbered = true, number = k, seen = input_at = now;
            controls::Hand h;
            h.here = true, h.buttons = rd32(b + 4) & 0xFFFF;
            const auto stick = [&](u32 at) { return (s16)rd16(b + at) / 32767.0f; };
            const auto point = [&](u32 at, float *to) { to[0] = (rd16(b + at) + 0.5f) / 160 - 1, to[1] = 1 - (rd16(b + at + 2) + 0.5f) / 120; };
            h.stick[0][0] = stick(8), h.stick[0][1] = stick(10);
            if (n >= 21) h.stick[1][0] = stick(17), h.stick[1][1] = stick(19);
            if ((h.touching = b[12])) point(13, h.touch);
            if (n >= 50 && b[25]) h.motion.here = true, memcpy(h.motion.down, b + 26, 12), memcpy(h.motion.turn, b + 38, 12);
            for (u32 j = 0; j < 16; j++) if (h.buttons & ~held.buttons & 1 << j) pressed[j] = now;
            if (h.touching && !held.touching) touched = now;
            if (h.touching) touched_at[0] = h.touch[0], touched_at[1] = h.touch[1];
            if (n >= 57) {  // (it counts its touches: one that was never seen here was too short, or was lost)
                if (counted && b[52] != touches && !h.touching && !held.touching) touched = now, point(53, touched_at);
                counted = true, touches = b[52];
            }
            held = h;
            if (n >= 25) newest = rd32(b + 21);
            if (n >= 52) whole = rd16(b + 50);
        } else if (type == 5 && n >= 2 && same && b[0] == 3) asked_menu = true;
        else if (type == 8 && n >= sizeof figure.all + 14 && same) {
            const u8 *t = b + sizeof figure.all;
            memcpy(figure.all, b, sizeof figure.all), memcpy(figure.uid, t, 7), figure.character = rd16(t + 7), figure.variant = t[9], figure.type = t[10], figure.number = rd16(t + 11), figure.series = t[13];
            figure_here = true;
        } else if (type == 10 && n >= 5 && same && !writing.empty() && rd32(b) == write_number) written = b[4], writing.clear(), answered.notify_all();
    }
    void listen(int sock) {
        plat_link_starts(true);
        u8 in[1024];
        u32 bad = 0;
        while (on && !broken) {
            pollfd p{sock, POLLIN, 0};
            const int r = poll(&p, 1, 25);
            if (r < 0 || (r > 0 && !(p.revents & POLLIN))) {  // (the network is gone from under it: made again)
                if (++bad >= 40) broken = true;
                std::this_thread::sleep_for(milliseconds(25));
                continue;
            }
            bad = 0;
            for (u32 k = 0; r > 0 && k < 64; k++) {
                sockaddr_in from{};
                socklen_t z = sizeof from;
                const ssize_t got = recvfrom(sock, in, sizeof in, 0, (sockaddr *)&from, &z);
                if (got <= 0) break;
                packet(sock, in, got, from);
            }
        }
        wake.notify_all();
    }

    // ---- the network this console makes, as Toronja's receiver looks for it: both run over the same game
#ifdef __SWITCH__
    static bool make_network() {
        if (R_FAILED(ldnInitialize(LdnServiceType_User))) return false;
        if (LdnState st; R_SUCCEEDED(ldnGetState(&st)) && st != LdnState_Initialized) ldnDestroyNetwork(), ldnCloseAccessPoint(), ldnDisconnect(), ldnCloseStation();  // (left by a run that didn't end well)
        ldnSetProtocol(LdnProtocol_Unknown3);  // (a Switch and a Switch 2 together need it; refused elsewhere, without harm)
        Result rc = ldnOpenAccessPoint();
        if (R_SUCCEEDED(rc)) {
            static const u8 word[16] = {'D', 'e', 'k', 'o', 'p', 'o', 'n', 'G', 'a', 'm', 'e', 'S', 'h', 'a', 'r', 'e'};
            LdnSecurityConfig safe{};
            safe.security_mode = LdnSecurityMode_Product, safe.passphrase_size = sizeof word, memcpy(safe.passphrase, word, sizeof word);
            LdnUserConfig user{};
            strncpy(user.user_name, "Toronja", sizeof user.user_name - 1);
            LdnNetworkConfig net{};
            net.intent_id.local_communication_id = -1, net.intent_id.scene_id = 0x4453, net.node_count_max = 2;
            if (R_SUCCEEDED(rc = ldnCreateNetwork(&safe, &user, &net))) return true;
            ldnCloseAccessPoint();
        }
        return LOG("[link] no network of its own: %x\n", rc), ldnExit(), false;
    }
    static void end_network() { ldnDestroyNetwork(), ldnCloseAccessPoint(), ldnExit(); }
    static bool network_there() { LdnState st; return R_SUCCEEDED(ldnGetState(&st)) && st == LdnState_AccessPointCreated; }
#else
    static bool make_network() { return false; }
    static void end_network() {}
    static bool network_there() { return true; }
#endif

    // ---- what goes
    void session() {
#ifdef __SWITCH__
        if (!switch_sockets()) return;
#endif
        if (wireless && !make_network()) return;
        const int sock = socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET, a.sin_port = htons(PORT), a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (sock < 0 || bind(sock, (const sockaddr *)&a, sizeof a) < 0) {
            LOG("[link] no socket: %d\n", errno);
            if (sock >= 0) close(sock);
            if (wireless) end_network();
            return;
        }
        const int room = 128 * 1024;
        setsockopt(sock, SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
        fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
        LOG("[link] waiting for Toronja Link (%s)\n", wireless ? "a network of its own" : "the network");
        std::thread ear([this, sock] { listen(sock); });
        send(sock);
        broken = true, ear.join(), close(sock);
        if (wireless) end_network();
        std::lock_guard<std::mutex> l(mutex);
        there = asked = given = false;
    }
    void send(int sock) {
        std::vector<u8> rgba, jpeg, out(HEAD + 17 + CHUNK);
        std::vector<s16> pcm;
        u32 frame = 0, voice = 0, held_back = 0, coarse = 0, calm = 0, sent_before = 0, whole_before = 0, sent = 0;
        u64 encoding = 0, bytes = 0;
        auto said_at = Clock::now(), looked = said_at, last_sent = said_at, told = said_at, wrote = said_at;
        while (on && !broken) {
            bool have = false, up = false;
            sockaddr_in to{};
            u32 q = 0;
            {
                std::unique_lock<std::mutex> l(mutex);
                wake.wait_for(l, milliseconds(50), [&] { return given || heard.size() >= 2 * SOUND || !on || broken; });
                if (there && Clock::now() - seen > std::chrono::seconds(3)) there = given = asked = false, forget(), words = "Toronja Link went away", LOG("[link] nobody\n");
                if (!there) { given = false, heard.clear(); continue; }
                to = who, q = quality;
                if (!writing.empty() && Clock::now() - wrote > milliseconds(300)) wrote = Clock::now(), sendto(sock, writing.data(), writing.size(), 0, (const sockaddr *)&to, sizeof to);
                if (given) rgba.swap(picture), given = false, have = true, up = given_up;
                const u32 whole_parts = heard.size() / (2 * SOUND) * 2 * SOUND;
                pcm.assign(heard.begin(), heard.begin() + whole_parts), heard.erase(heard.begin(), heard.begin() + whole_parts);
            }
            for (u32 at = 0; at < pcm.size(); at += 2 * SOUND) {
                u8 p[HEAD + 6 + 4 * SOUND];
                head(p, 6), wr32(p + HEAD, ++voice), wr16(p + HEAD + 4, SOUND), memcpy(p + HEAD + 6, &pcm[at], 4 * SOUND);
                sendto(sock, p, sizeof p, 0, (const sockaddr *)&to, sizeof to);
            }
            const auto now = Clock::now();
            if (now - said_at > milliseconds(400)) {
                said_at = now;
                u8 p[HEAD + 3];
                head(p, 7), p[HEAD] = 8 | 16 | (amiibo_wanted ? 1 : 0) | (pcm.empty() ? 0 : 2) | (wide ? 32 : 0), p[HEAD + 1] = 0, p[HEAD + 2] = std::min<u32>(fps, 255);
                sendto(sock, p, sizeof p, 0, (const sockaddr *)&to, sizeof to);
                if (wireless && !network_there()) broken = true;
            }
            if (!have) continue;
            // The other says the newest picture it has seen, and how many came whole. With the link behind, pictures are held back, not
            // queued; and they get coarser until it keeps up
            if (newest && frame - newest > 3 && now - last_sent < milliseconds(250)) { held_back++; continue; }
            if (now - looked >= std::chrono::seconds(1)) {
                const u32 went = frame - sent_before, came = (u16)(whole - whole_before);
                if (held_back >= 4 || (whole && went >= 10 && came + 3 < went * 85 / 100)) coarse = std::min(coarse + 1, 3u), calm = 0;
                else if (coarse && ++calm >= 4) coarse--, calm = 0;
                looked = now, sent_before = frame, whole_before = whole, held_back = 0;
            }
            static const u8 less[4] = {0, 18, 32, 45};
            jpeg_enc::encode(rgba.data(), W, H, up, std::max<int>(25, q - less[coarse]), jpeg);
            encoding += std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - now).count(), bytes += jpeg.size(), sent++, frame++;
            const u32 parts = (jpeg.size() + CHUNK - 1) / CHUNK;
            const auto until = Clock::now() + milliseconds(33);
            for (u32 k = 0; k < parts; k++) {
                const u32 at = k * CHUNK, n = std::min<u32>(CHUNK, jpeg.size() - at);
                u8 *p = out.data(), *b = p + HEAD;
                head(p, 3), wr32(b, frame), wr16(b + 4, k), wr16(b + 6, parts), wr32(b + 8, jpeg.size()), wr16(b + 12, W), wr16(b + 14, H), b[16] = 3, memcpy(b + 17, &jpeg[at], n);
                bool gone = false;
                while (!(gone = sendto(sock, p, HEAD + 17 + n, 0, (const sockaddr *)&to, sizeof to) >= 0) && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOBUFS) && Clock::now() < until && on)
                    std::this_thread::sleep_for(milliseconds(1));
                if (!gone) { held_back++; break; }  // (it's lost with any of its parts)
            }
            last_sent = Clock::now();
            if (const double s = std::chrono::duration<double>(last_sent - told).count(); s >= 10) {
                LOG("[link] %.1f pictures a second, %.0f KB each, %.1f ms to pack one, coarser by %u\n", sent / s, bytes / 1024.0 / sent, encoding / 1000.0 / sent, less[coarse]);
                told = last_sent, sent = 0, encoding = bytes = 0;
            }
        }
    }
};
}  // namespace
Link *new_link(bool wireless) { return new Sender(wireless); }
