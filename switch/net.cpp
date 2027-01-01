// Files from the internet, for the covers (icon/cover.h) and the newer versions of the program (net/update.h). As Toronja Loader has them.
#include <switch.h>

#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>

#include "../src/icon/cover.h"
#include "../src/input/link.h"

namespace {
constexpr u64 k_patience = 12000;  // ms with nothing coming

u64 now_ms() { return armTicksToNs(armGetSystemTick()) / 1000000; }
bool not_yet(Result r) { return R_MODULE(r) == 123 && R_DESCRIPTION(r) == 204; }  // (the ssl service's: it would have to wait)
std::string failed(const char *what, Result r) {
    char b[96];
    snprintf(b, sizeof b, "%s (error %04d-%04d)", what, 2000 + R_MODULE(r), R_DESCRIPTION(r));
    return b;
}

bool online() {  // (what the console says, at once)
    if (R_FAILED(nifmInitialize(NifmServiceType_User))) return false;
    NifmInternetConnectionType type;
    NifmInternetConnectionStatus status;
    u32 strength;
    const Result r = nifmGetInternetConnectionStatus(&type, &strength, &status);
    nifmExit();
    const bool is = R_SUCCEEDED(r) && status == NifmInternetConnectionStatus_Connected;
    if (R_FAILED(r)) LOG("[net] the console isn't on any network (%08x)\n", r);
    else LOG("[net] the console is on a network by %s, %s (%d)\n", type == NifmInternetConnectionType_WiFi ? "Wi-Fi" : "cable", is ? "connected" : "not connected yet", (int)status);
    return is;
}

// Files by https, by the console's own ssl service, which knows whom to trust
struct Https final : icon::Net {
    bool made = false, ssl = false, context = false, open = false;
    u32 sockets = 0;              // (they're closed again if nobody else has asked for them since)
    std::string host;
    int fd = -1;
    std::atomic<u32> looking{0};  // a name is being looked up: what cancels it
    SslContext ctx = {};
    SslConnection conn = {};

    // again while it isn't ready; false: it failed, it took too long, or nobody waits any more
    template <class Step> bool until(const char *what, Step step, std::string &why) {
        for (const u64 began = now_ms();;) {
            const Result r = step();
            if (R_SUCCEEDED(r)) return true;
            if (!not_yet(r)) return why = failed(what, r), false;
            if (stopped) return why = "stopped", false;
            if (now_ms() - began > k_patience) return why = std::string(what) + " (it took too long)", false;
            svcSleepThread(5000000);
        }
    }
    void close() {
        if (open) sslConnectionClose(&conn);
        if (fd >= 0) ::close(fd);
        open = false, fd = -1, host.clear();
    }
    bool reach(const std::string &name, std::string &why) {
        addrinfo hints = {}, *found = nullptr;
        hints.ai_family = AF_INET, hints.ai_socktype = SOCK_STREAM;
        looking = resolverGetCancelHandle();
        const int bad = !stopped ? getaddrinfo(name.c_str(), "443", &hints, &found) : -1;
        looking = 0;
        if (bad || !found) return why = "the address of " + name + " wasn't found", false;
        const sockaddr_in to = *(const sockaddr_in *)found->ai_addr;
        freeaddrinfo(found);
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return why = "no socket", false;
        const int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        if (connect(fd, (const sockaddr *)&to, sizeof to) && errno != EINPROGRESS) return why = name + " doesn't answer", false;
        for (const u64 began = now_ms();;) {
            pollfd p = {fd, POLLOUT, 0};
            if (poll(&p, 1, 50) > 0) break;
            if (stopped) return why = "stopped", false;
            if (now_ms() - began > k_patience) return why = name + " doesn't answer", false;
        }
        int error = 0;
        socklen_t n = sizeof error;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &n) || error) return why = name + " doesn't answer", false;
        fcntl(fd, F_SETFL, flags);
        return true;
    }
    bool start(const std::string &name, std::string &why) {
        close();
        if (!made) {
            made = true;
            if (!switch_sockets(&sockets)) return why = "there are no sockets", false;
            Result r = sslInitialize(2);
            if (R_FAILED(r)) return why = failed("no ssl", r), false;
            ssl = true;
            if (R_FAILED(r = sslCreateContext(&ctx, SslVersion_Auto))) return why = failed("no ssl", r), false;
            context = true;
        }
        if (!context) return why = "there is no ssl", false;
        if (!reach(name, why)) return false;
        Result r = sslContextCreateConnection(&ctx, &conn);
        if (R_FAILED(r)) return why = failed("no ssl connection", r), false;
        open = true;
        // (the socket stays ours: nothing comes back but "there is none", which isn't an error)
        if (R_FAILED(r = sslConnectionSetOption(&conn, SslOptionType_DoNotCloseSocket, true))) return why = failed("ssl's socket", r), false;
        if (socketSslConnectionSetSocketDescriptor(&conn, fd) < 0 && errno != ENOENT) return why = failed("ssl's socket", socketGetLastResult()), false;
        if (R_FAILED(r = sslConnectionSetHostName(&conn, name.c_str(), (u32)name.size() + 1))) return why = failed("ssl's name", r), false;
        if (R_FAILED(r = sslConnectionSetIoMode(&conn, SslIoMode_NonBlocking))) return why = failed("ssl's waiting", r), false;
        if (!until("no secure connection", [&] { return sslConnectionDoHandshake(&conn, nullptr, nullptr, nullptr, 0); }, why)) {
            const Result cert = sslConnectionGetVerifyCertError(&conn);
            LOG("[net] %s: %s, its certificate: %x\n", name.c_str(), why.c_str(), cert);
            return false;
        }
        host = name;
        return true;
    }
    bool ask(const std::string &path, icon::HttpAnswer &a, std::string &why) {
        std::string q = (as.empty() ? "GET " : "POST ") + path + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: Cachalote\r\nAccept: " + (as.empty() ? "*/*" : "application/json") + "\r\nConnection: keep-alive\r\n";
        if (up_to) q += "Range: bytes=" + std::to_string(from) + "-" + std::to_string(up_to - 1) + "\r\n";
        if (!pass.empty()) q += "Authorization: " + pass + "\r\n";
        if (!as.empty()) q += "Content-Type: " + as + "\r\nContent-Length: " + std::to_string(posts.size()) + "\r\n";
        q += "\r\n" + posts;
        for (size_t at = 0; at < q.size();) {
            u32 n = 0;
            if (!until("it couldn't be asked for", [&] { return sslConnectionWrite(&conn, q.data() + at, (u32)(q.size() - at), &n); }, why)) return false;
            at += n;
        }
        for (std::vector<char> b(32 << 10); !a.done && !a.bad;) {
            u32 n = 0;
            if (!until("it stopped coming", [&] { return sslConnectionRead(&conn, b.data(), (u32)b.size(), &n); }, why)) return false;
            n ? a.take(b.data(), n) : a.closed();
        }
        if (a.bad) why = "the answer makes no sense";
        return !a.bad;
    }
    ~Https() {
        close();
        if (context) sslContextClose(&ctx);
        if (ssl) sslExit();
        if (sockets) switch_sockets_close(sockets);
    }
    void stop() override {  // (a name being looked up doesn't ask)
        stopped = true;
        if (const u32 handle = looking) resolverCancel(handle);
    }
    // A server's files come over the same connection as long as it lets
    int get(const std::string &name, const std::string &path, std::string &body, std::string &why) override {
        const u64 began = now_ms();
        const std::string shown = path.substr(0, path.find('?'));  // (what comes after may be a pass)
        int is = 0;
        for (int again = 0; again < 2 && !is; again++) {
            const bool kept = host == name && as.empty();  // (what's sent is never sent twice)
            icon::HttpAnswer a;
            if ((kept || start(name, why)) && ask(path, a, why)) {
                LOG("[net] %d %s%s: %zu bytes, %d ms\n", a.status, name.c_str(), shown.c_str(), a.body.size(), (int)(now_ms() - began));
                if (!a.keep) close();
                body.swap(a.body), moved = a.moved, is = a.status;
                break;
            }
            close();
            if (!kept || stopped) break;  // (one that was kept may have been closed at the other end meanwhile: another, once)
        }
        if (!is) LOG("[net] %s%s: %s\n", name.c_str(), shown.c_str(), why.c_str());
        from = up_to = 0, posts.clear(), as.clear(), pass.clear();
        return is;
    }
};

}  // namespace

std::unique_ptr<icon::Net> icon::new_net() { return online() ? std::make_unique<Https>() : nullptr; }
