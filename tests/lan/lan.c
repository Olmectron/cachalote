// Two GameCubes with the network adapter: one asks who's there, the other answers, then 400 datagrams come at once and 64 KB
// go and come back. Which is which: their numbers.
// What each says goes to the serial console. (Drawn with nothing: it's for the PC's runner, tests/lan/run.sh)
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define ALL (64 << 10)
#define MANY 400  // datagrams, one after another
static u8 g_out[1400], g_in[1400];
// (the library's own way asks for a developers' console)
static int say(const char *f, ...) {
    static char t[256] ATTRIBUTE_ALIGN(32);
    u32 to = 0xA0010000;
    va_list a;
    va_start(a, f), vsnprintf(t, sizeof t, f, a), va_end(a);
    while (!EXI_Lock(EXI_CHANNEL_0, EXI_DEVICE_1, NULL)) usleep(100);
    EXI_Select(EXI_CHANNEL_0, EXI_DEVICE_1, EXI_SPEED8MHZ);
    EXI_Imm(EXI_CHANNEL_0, &to, 4, EXI_WRITE, NULL), EXI_Sync(EXI_CHANNEL_0);
    for (int k = 0, n = strlen(t); k < n; k += 4) EXI_Imm(EXI_CHANNEL_0, t + k, n - k < 4 ? n - k : 4, EXI_WRITE, NULL), EXI_Sync(EXI_CHANNEL_0);
    EXI_Deselect(EXI_CHANNEL_0), EXI_Unlock(EXI_CHANNEL_0);
    return 0;
}
static u8 piece(u32 at) { return at * 7 + (at >> 8) * 13; }
static u32 since(u64 t) { return ticks_to_millisecs(gettime() - t); }

int main(void) {
    VIDEO_Init();
    GXRModeObj *m = VIDEO_GetPreferredMode(NULL);
    VIDEO_Configure(m), VIDEO_SetNextFramebuffer(MEM_K0_TO_K1(SYS_AllocateFramebuffer(m))), VIDEO_SetBlack(FALSE), VIDEO_Flush(), VIDEO_WaitVSync();
    char ip[16] = "192.168.7.2", mask[16] = "255.255.255.0", way[16] = "192.168.7.1";
    s32 r;
    // (its address, by the chip's own registers: the library starts once it's told the program's)
    u32 mac[2] ATTRIBUTE_ALIGN(32) = {0}, ask = 0x80002000;
    EXI_Lock(EXI_CHANNEL_0, EXI_DEVICE_2, NULL), EXI_Select(EXI_CHANNEL_0, EXI_DEVICE_2, EXI_SPEED32MHZ);
    EXI_Imm(EXI_CHANNEL_0, &ask, 4, EXI_WRITE, NULL), EXI_Sync(EXI_CHANNEL_0);
    EXI_Imm(EXI_CHANNEL_0, &mac[0], 4, EXI_READ, NULL), EXI_Sync(EXI_CHANNEL_0), EXI_Imm(EXI_CHANNEL_0, &mac[1], 2, EXI_READ, NULL), EXI_Sync(EXI_CHANNEL_0);
    EXI_Deselect(EXI_CHANNEL_0), EXI_Unlock(EXI_CHANNEL_0);
    const int me = ((u8 *)mac)[5];
    sprintf(ip, "192.168.7.%d", me);
    say("number %d\n", me);
    r = if_config(ip, mask, way, false, 20);
    say("address: %d, %s\n", (int)r, ip);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    if (me == 1) {
        s32 u = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP), t = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        a.sin_port = htons(4001), a.sin_addr.s_addr = INADDR_ANY;
        say("sockets %d %d, bound %d", (int)u, (int)t, (int)net_bind(u, (struct sockaddr *)&a, sizeof a));
        a.sin_port = htons(4000);
        say(" %d", (int)net_bind(t, (struct sockaddr *)&a, sizeof a)), say(", listens %d\n", (int)net_listen(t, 2));
        struct sockaddr_in who;
        socklen_t n = sizeof who;
        r = net_recvfrom(u, g_in, sizeof g_in, 0, (struct sockaddr *)&who, &n);
        say("asked: %.*s, by %s\n", (int)r, g_in, inet_ntoa(who.sin_addr));
        net_sendto(u, "here", 4, 0, (struct sockaddr *)&who, n);
        n = sizeof who;
        // (many at once: none may be missing, nor come out of its place)
        for (u32 k = 0; k < MANY; k++) {
            for (u32 q = 0; q < sizeof g_out; q++) g_out[q] = piece(k * 31 + q);
            g_out[0] = k >> 8, g_out[1] = k;
            if ((r = net_sendto(u, g_out, sizeof g_out, 0, (struct sockaddr *)&who, n)) < 0) say("datagram %u: %d\n", (unsigned)k, (int)r);
            if (k % 8 == 7) usleep(4000);
        }
        s32 yes = 1;
        const s32 c = net_accept(t, (struct sockaddr *)&who, &n);
        net_setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
        u32 all = 0;
        while ((r = net_recv(c, g_in, sizeof g_in, 0)) > 0) {
            for (s32 k = 0, w; k < r; k += w) if ((w = net_send(c, g_in + k, r - k, 0)) <= 0) return say("sending: %d\n", (int)w), 1;
            if ((all += r) == ALL) break;
        }
        say("gave back %u\n", (unsigned)all);
    } else {
        s32 u = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP), t = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP), yes = 1;
        net_setsockopt(u, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
        struct sockaddr_in who;
        for (int n = 0;; n++) {
            a.sin_port = htons(4001), a.sin_addr.s_addr = 0xFFFFFFFF;
            r = net_sendto(u, "who", 3, 0, (struct sockaddr *)&a, sizeof a);
            fd_set f;
            FD_ZERO(&f); FD_SET(u, &f);
            struct timeval w = {0, 300000};
            if (net_select(u + 1, &f, NULL, NULL, &w) > 0) break;
            if (n % 10 == 0) say("nobody yet (%d)\n", (int)r);
        }
        socklen_t n = sizeof who;
        r = net_recvfrom(u, g_in, sizeof g_in, 0, (struct sockaddr *)&who, &n);
        say("answered: %.*s, by %s\n", (int)r, g_in, inet_ntoa(who.sin_addr));
        u32 came = 0, bad = 0, late = 0;
        const u64 t1 = gettime();
        for (u32 next = 0; next < MANY;) {
            fd_set f;
            FD_ZERO(&f);
            FD_SET(u, &f);
            struct timeval w = {1, 0};
            if (net_select(u + 1, &f, NULL, NULL, &w) <= 0) break;
            r = net_recvfrom(u, g_in, sizeof g_in, 0, (struct sockaddr *)&who, &n);
            if (r != sizeof g_in) continue;  // (another answer)
            const u32 k = g_in[0] << 8 | g_in[1];
            late += k != next, next = k + 1, came++;
            for (u32 q = 2; q < sizeof g_in; q++) if (g_in[q] != piece(k * 31 + q)) { bad++; break; }
        }
        say("%u datagrams of %u came, %u out of place, %u wrong, in %u ms\n", (unsigned)came, MANY, (unsigned)late, (unsigned)bad, (unsigned)since(t1));
        who.sin_port = htons(4000), net_setsockopt(t, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
        say("connected: %d\n", (int)net_connect(t, (struct sockaddr *)&who, sizeof who));
        const u64 t0 = gettime();
        u32 sent = 0, back = 0, wrong = 0;
        while (back < ALL) {
            const u32 k = ALL - sent < sizeof g_out ? ALL - sent : sizeof g_out;
            if (k && sent - back < 8 * sizeof g_out) {
                for (u32 q = 0; q < k; q++) g_out[q] = piece(sent + q);
                if ((r = net_send(t, g_out, k, 0)) <= 0) return say("sending: %d\n", (int)r), 1;
                sent += r;
                continue;
            }
            if ((r = net_recv(t, g_in, sizeof g_in, 0)) <= 0) return say("receiving: %d\n", (int)r), 1;
            for (s32 q = 0; q < r; q++) wrong += g_in[q] != piece(back + q);
            back += r;
        }
        say("%u came back, %u wrong, in %u ms\n", (unsigned)back, (unsigned)wrong, (unsigned)since(t0));
    }
    say("done\n");
    for (;;) VIDEO_WaitVSync();
}
