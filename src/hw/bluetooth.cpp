// The Wii's Bluetooth controller, as the maker's library sees it: a USB device that hears commands and says events.
#include <algorithm>
#include <cstdlib>
#include <initializer_list>

#include "ios.h"

using Ipc = System::Ipc;
using Remote = Ipc::Remote;

static const u8 k_address[6] = {0x00, 0x02, 0x19, 0x79, 0x1B, 0x00};  // (the first number is each remote's, 0 to 3; last byte first)
Remote *Ipc::by_address(const u8 *a) { return a[0] < 4 && !memcmp(a + 1, k_address + 1, 5) ? &bt.remotes[a[0]] : nullptr; }
Remote *Ipc::by_handle(const u8 *a) { return a[1] == 1 && a[0] < 4 && bt.remotes[a[0]].state >= Remote::OPENING ? &bt.remotes[a[0]] : nullptr; }
u8 Ipc::handle_of(const Remote &r) const { return &r - bt.remotes; }  // (handles are 0x100 and on)
std::vector<u8> Ipc::address_of(const Remote &r, std::vector<u8> before, std::initializer_list<u8> after) {
    before.push_back(handle_of(r)), before.insert(before.end(), k_address + 1, k_address + 6), before.insert(before.end(), after);
    return before;
}

static void tell(System &s, const char *what, const u8 *p, u32 n) {
    static const bool on = getenv("BT");
    if (!on) return;
    LOG("[bt] field %u, %s:", s.frames, what);
    for (u32 k = 0; k < std::min(n, 40u); k++) LOG(" %02x", p[k]);
    LOG("\n");
}
void Ipc::bt_event(System &s, u8 code, const std::vector<u8> &v) {
    std::vector<u8> e{code, (u8)v.size()};
    e.insert(e.end(), v.begin(), v.end());
    tell(s, "event", e.data(), e.size()), bt.events.push_back(e), bt_feed(s);
}
void Ipc::bt_feed(System &s) {
    auto give = [&](std::deque<std::vector<u8>> &have, std::deque<Want> &want) {
        while (!have.empty() && !want.empty()) {
            const auto [request, to, room] = want.front();
            const u32 n = std::min<u32>(have.front().size(), room);
            if (s.is_ram(to, n)) memcpy(s.ram(to), have.front().data(), n);
            answer(s, request, n, 2), want.pop_front(), have.pop_front();
        }
    };
    give(bt.events, bt.want_events), give(bt.data, bt.want_data);
}
void Ipc::bt_command(System &s, const u8 *p, u32 n) {
    if (n < 3) return;
    const u16 op = p[0] | p[1] << 8;
    tell(s, "command", p, n);
    const u8 lo = p[0], hi = p[1];
    u8 args[16]{};  // (as many as commands read: none past what's given, and nothing beyond the memory there)
    memcpy(args, p + 3, std::min<u32>(n - 3, sizeof args));
    const u8 *const a = args;
    auto done = [&](std::initializer_list<int> more, u32 zeros = 0) {
        std::vector<u8> v{1, lo, hi, 0};
        for (int x : more) v.push_back(x);
        v.resize(v.size() + zeros), bt_event(s, 0x0E, v);
    };
    auto accepted = [&](u8 status = 0) { bt_event(s, 0x0F, {status, 1, lo, hi}); };
    switch (op) {
        case 0x1009: return done({0x11, 0x02, 0x19, 0x79, 0x00, 0xFF});                         // its address
        case 0x1001: return done({3, 0xA7, 0x40, 3, 15, 0, 0x0E, 0x43});                        // versions
        case 0x1003: return done({0xFF, 0xFF, 0x8D, 0xFE, 0x9B, 0xF9, 0x00, 0x80});             // what it can do
        case 0x1005: return done({0x53, 0x01, 64, 10, 0, 0, 0});                                // its buffers
        case 0x0C0D: {                                                                          // keys kept: the remotes'
            std::vector<u8> v{4};
            for (u32 k = 0; k < 4; k++) v.insert(v.end(), k_address, k_address + 6), v[1 + 22 * k] = k, v.insert(v.end(), 16, 0x5A + k);
            bt_event(s, 0x15, v);
            return done({0xFF, 0, 4, 0});
        }
        case 0x0C12: return done({0, 0});
        case 0x0C11: return done({n > 3 ? a[0] : 0});
        case 0x0C14: return done({}, 248);
        case 0x0C1A: bt.scan = n > 3 ? a[0] : 0; return done({});
        case 0x0C35: return;
        case 0x0401: accepted(); return bt_event(s, 0x01, {0});                                 // looking for new ones: nobody
        case 0x0409: {                                                                          // a remote that called is let in
            Remote *r = by_address(a);
            if (!r) return accepted(2);
            accepted();
            if (n > 9 && !a[6]) bt_event(s, 0x12, address_of(*r, {}, {0}));                     // (who leads changes)
            r->state = Remote::OPENING, r->wait = 8;
            return bt_event(s, 0x03, address_of(*r, {0, handle_of(*r), 1}, {1, 0}));
        }
        case 0x040A: accepted(); if (Remote *r = by_address(a)) r->state = Remote::AWAY, r->wait = 800; return;
        case 0x0406: {
            Remote *r = by_handle(a);
            accepted(r ? 0 : 2);
            if (r) bt_event(s, 0x05, {0, a[0], a[1], 0x16}), r->state = Remote::AWAY, r->wait = 800;
            return;
        }
        case 0x0411: {                                                                          // are they who they say: by the key
            Remote *r = by_handle(a);
            accepted(r ? 0 : 2);
            if (r) bt_event(s, 0x17, address_of(*r, {}, {}));
            return;
        }
        case 0x040B: case 0x040C: {
            Remote *r = by_address(a);
            bt_event(s, 0x0E, r ? address_of(*r, {1, lo, hi, 0}, {}) : std::vector<u8>{1, lo, hi, 2});
            if (r) bt_event(s, 0x06, {0, handle_of(*r), 1});
            return;
        }
        case 0x0413: accepted(); return bt_event(s, 0x08, {0, a[0], a[1], a[2]});
        case 0x040F: accepted(); return bt_event(s, 0x1D, {0, a[0], a[1], a[2], a[3]});
        case 0x041B: accepted(); return bt_event(s, 0x0B, {0, a[0], a[1], 0xBC, 0x02, 0x04, 0x38, 0x08, 0, 0, 0});
        case 0x041D: accepted(); return bt_event(s, 0x0C, {0, a[0], a[1], 2, 15, 0, 0x29, 0x02});
        case 0x041F: accepted(); return bt_event(s, 0x1C, {0, a[0], a[1], 0x18, 0x38});
        case 0x0803: accepted(); return bt_event(s, 0x14, {0, a[0], a[1], 2, a[2], a[3]});
        case 0x0804: accepted(); return bt_event(s, 0x14, {0, a[0], a[1], 0, 0, 0});
        case 0x0419: {
            Remote *r = by_address(a);
            accepted(r ? 0 : 2);
            if (!r) return;
            std::vector<u8> v = address_of(*r, {0}, {});
            for (const char *c = "Nintendo RVL-CNT-01"; *c; c++) v.push_back(*c);
            return v.resize(1 + 6 + 248), bt_event(s, 0x07, v);
        }
        case 0x080B: { Remote *r = by_address(a); accepted(r ? 0 : 2); if (r) bt_event(s, 0x12, address_of(*r, {0}, {a[6]})); return; }
        case 0x0405: return accepted(2);
        case 0x080D: case 0x0C37: case 0x0C28: return done({a[0], a[1]});
        case 0x0809: return done({a[0], a[1], 0});
        case 0x0C16: case 0x0C18: case 0x0C01: case 0x0C03: case 0x0C05: case 0x0C0A: case 0x0C13: case 0x0C24: case 0x0C33: case 0x0C45: case 0x0C47: case 0x0C43: case 0xFC4C: case 0xFC4F: case 0x0402: return done({});
    }
    LOG("[bluetooth] command %04x\n", op);
    done({});
}

// ---- data: L2CAP's channels over the link, with HID's two in them
static constexpr u32 k_control = 0x40, k_interrupt = 0x41, k_other = 0x42;  // this side's channels

void Ipc::bt_send(System &s, Remote &r, u32 channel, const std::vector<u8> &v) {
    const u32 n = v.size();
    std::vector<u8> p{handle_of(r), 0x21, (u8)(n + 4), (u8)((n + 4) >> 8), (u8)n, (u8)(n >> 8), (u8)channel, (u8)(channel >> 8)};
    p.insert(p.end(), v.begin(), v.end());
    tell(s, "from the remote", p.data(), p.size());
    if (bt.data.size() < 64) bt.data.push_back(p);
    bt_feed(s);
}
void Ipc::bt_signal(System &s, Remote &r, u8 code, u8 id, std::initializer_list<int> v) {
    std::vector<u8> p{code, id, (u8)v.size(), 0};
    for (int x : v) p.push_back(x);
    bt_send(s, r, 1, p);
}
void Ipc::bt_data(System &s, const u8 *p, u32 n) {
    if (n < 8) return;
    tell(s, "to the remote", p, n);
    const u8 h[2] = {p[0], (u8)(p[1] & 15)};
    Remote *r = by_handle(h);
    bt_event(s, 0x13, {1, h[0], h[1], 1, 0});  // (its buffer is free again)
    if (!r) return;
    const u32 len = std::min<u32>(p[4] | p[5] << 8, n - 8), channel = p[6] | p[7] << 8;
    p += 8;
    if (channel != 1) {
        if (len >= 2 && (p[0] == 0x52 || p[0] == 0xA2)) {
            if (channel == k_control && p[0] == 0x52) bt_send(s, *r, r->control, {0});  // heard
            remote_hears(s, *r, p + 1, len - 1);
        }
        return;
    }
    for (u32 at = 0; at + 4 <= len;) {
        const u8 *c = p + at, id = c[1];
        const u32 size = c[2] | c[3] << 8;
        if (at + 4 + size > len) return;
        const u32 a = size >= 2 ? c[4] | c[5] << 8 : 0, b = size >= 4 ? c[6] | c[7] << 8 : 0;
        switch (c[0]) {
            case 2: {  // the console opens a channel: a protocol, its end's number
                const u32 mine = a == 0x11 ? k_control : a == 0x13 ? k_interrupt : k_other;
                (a == 0x11 ? r->control : a == 0x13 ? r->interrupt : r->other) = b;
                bt_signal(s, *r, 3, id, {(int)mine, 0, c[6], c[7], 0, 0, 0, 0});
                bt_signal(s, *r, 4, ++r->id, {c[6], c[7], 0, 0, 1, 2, 185, 0});
                break;
            }
            case 3:  // it answers the remote's: the number, this one's, the result (1: wait)
                if (size >= 8 && !(c[8] | c[9] << 8)) {
                    (b == k_control ? r->control : r->interrupt) = a;
                    bt_signal(s, *r, 4, ++r->id, {c[4], c[5], 0, 0, 1, 2, 185, 0});
                }
                break;
            case 4: {  // how it wants a channel: fine
                const u32 to = a == k_control ? r->control : a == k_interrupt ? r->interrupt : r->other;
                std::vector<u8> v{5, id, (u8)(6 + size - 4), 0, (u8)to, (u8)(to >> 8), 0, 0, 0, 0};
                v.insert(v.end(), c + 8, c + 4 + size), bt_send(s, *r, 1, v);
                (a == k_control ? r->ready : a == k_interrupt ? r->ready : r->unused) |= a == k_control ? 1 : 2;
                break;
            }
            case 5: (a == k_control ? r->ready : a == k_interrupt ? r->ready : r->unused) |= a == k_control ? 4 : 8; break;
            case 6: bt_signal(s, *r, 7, id, {c[4], c[5], c[6], c[7]}); break;
            case 8: bt_signal(s, *r, 9, id, {}); break;
            case 10: bt_signal(s, *r, 11, id, {c[4], c[5], 1, 0}); break;  // (nothing more is known)
        }
        at += 4 + size;
    }
}

// 200 times a second, as the real ones do: remotes call when they can be heard, then send how they are. (The libraries count what comes: with half of it
// they take the signal for a bad one, and send no sound to the speaker)
void Ipc::bt_tick(System &s) {
    s.schedule(E_REMOTE, s.hz() / 200);
    for (u32 k = 0; k < 4; k++) {
        Remote &r = bt.remotes[k];
        WiiPad now;
        now.sensing = r.woken;
        if (s.host.wii_pad) s.host.wii_pad(k, now);
        if (r.wait) { r.wait--; continue; }
        switch (r.state) {
            case Remote::AWAY:
                if (!now.connected || !(bt.scan & 2)) break;
                r = {}, r.state = Remote::CALLING, r.wait = 400;
                bt_event(s, 0x04, address_of(r, {}, {0x04, 0x25, 0x00, 1}));
                return;
            case Remote::CALLING: r.state = Remote::AWAY; break;  // (nobody took it)
            case Remote::OPENING: r.state = Remote::FIRST, bt_signal(s, r, 2, ++r.id, {0x11, 0, k_control, 0}); break;
            case Remote::FIRST: if ((r.ready & 5) == 5) r.state = Remote::SECOND, bt_signal(s, r, 2, ++r.id, {0x13, 0, k_interrupt, 0}); break;
            case Remote::SECOND: if ((r.ready & 15) == 15) r.state = Remote::HERE; break;
            case Remote::HERE: remote_says(s, r, now); break;
        }
    }
}

// USB requests; false: it's answered later
bool Ipc::bt_request(System &s, u32 request, u32 what, u32 ins, u32 outs, const Vectors &vec, s32 &result) {
    result = 0;
    const auto [at, n] = vec(ins + outs - 1);
    if (what == 0) {  // to the controller: a command
        if (s.is_ram(at, n)) result = n, bt_command(s, s.ram(at), n);
        return true;
    }
    const u32 e = vec(0).first, endpoint = s.is_ram(e, 1) ? *s.ram(e) : 0;
    if (endpoint == 0x81) return bt.want_events.push_back({request, at, n}), bt_feed(s), false;
    if (endpoint == 0x82) return bt.want_data.push_back({request, at, n}), bt_feed(s), false;
    if (endpoint == 2 && s.is_ram(at, n)) bt_data(s, s.ram(at), n);
    result = n;
    return true;
}
