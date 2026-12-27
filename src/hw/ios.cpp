#include "ios.h"

#include <algorithm>
#include <cstdlib>

void System::Ipc::boot_state(System &s) {
    auto w = [&](u32 a, u32 v) { put32(s.ram(a), v); };
    regs[13] = 0x40000000;  // (its interrupts are on already)
    // what the system leaves in low memory for a program: both memories' sizes and free parts, its version, the clocks
    w(0x3100, 0x01800000), w(0x3104, 0x01800000), w(0x3108, 0x81800000), w(0x310C, 0), w(0x3110, 0x81800000), w(0x3114, 0xDEADBEEF);
    w(0x3118, 0x04000000), w(0x311C, 0x04000000), w(0x3120, 0x93600000), w(0x3124, 0x90000800), w(0x3128, 0x935E0000), w(0x312C, 0xDEADBEEF);
    w(0x3130, 0x935E0000), w(0x3134, 0x93600000), w(0x3138, 0x00000011), w(0x313C, 0xDEADBEEF);
    w(0x3140, 0x00500000 | 5663), w(0x3144, 0x00030310), w(0x3148, 0x93600000), w(0x314C, 0x93620000), w(0x3158, 0x0000FF16), w(0x3188, 0x00500000 | 5663);
}
u32 System::Ipc::read(System &, u32 r) {
    if (r == 0x24) return 0x02020000;  // (GPIO)
    return regs[r / 4];
}
void System::Ipc::write(System &s, u32 r, u32 v) {
    static const bool tell = getenv("IPC");
    if (tell) LOG("[ipc] %x = %08x (control %x, flags %x, mask %x) at %08x\n", r, v, regs[1], regs[12], regs[13], s.cpu.pc);
    u32 &control = regs[1], &flags = regs[12], &mask = regs[13];
    switch (r) {
        case 0x04: {
            // bits: 1 a request waits, 2 its answer was taken, 4 (answered) and 8 (request taken) clear when written, 16 and 32 their interrupts
            control = (control & 6 & ~(v & 6)) | (v & 0x30);
            if (v & 1) {
                const u32 addr = regs[0];
                control |= 2;  // taken
                request(s, addr);
            }
            if (v & 8 || !replies.empty()) s.schedule(E_IPC, s.hz() / 50000);
            break;
        }
        case 0x30: flags &= ~v; break;
        case 0x34: mask = v; break;
        default: regs[r / 4] = v; return;
    }
    const bool on = (control & 4 && control & 0x10) || (control & 2 && control & 0x20);
    if (on) flags |= 0x40000000;
    s.irq(INT_IPC, flags & mask);
}
void System::Ipc::event(System &s) {
    u32 &control = regs[1], &flags = regs[12];
    if (control & 4) return s.schedule(E_IPC, s.hz() / 20000);  // the last answer wasn't seen yet
    if (replies.empty()) return;
    regs[2] = replies.front(), replies.pop_front(), control |= 4;
    if (control & 0x10) flags |= 0x40000000;
    s.irq(INT_IPC, flags & regs[13]);
    if (!replies.empty()) s.schedule(E_IPC, s.hz() / 20000);
}
// (a drive's time, though a quick one's: the reading goes on meanwhile, and the program with it)
void System::Ipc::disc_next(System &s) { s.schedule(E_DISC, s.hz() / 5000 + (u64)reading.front().bytes * s.hz() / ((s.disc_when_read ? 96 : 24) << 20)); }
void System::Ipc::disc_event(System &s) {
    if (s.disc_when_read && !s.worker.ended(reading.front().job)) return s.schedule(E_DISC, s.hz() / 5000);
    const Reading r = reading.front();
    reading.pop_front();
    s.worker.wait(r.job);
    answer(s, r.request, *r.right ? 1 : 2);
    if (!reading.empty()) disc_next(s);
}
void System::Ipc::answer(System &s, u32 a, s32 result) {
    static const bool tell = getenv("IOS");
    if (tell) LOG("[ios] %08x: %d\n", a, result);
    u8 *m = s.ram(a);
    put32(m + 8, be32(m)), put32(m, 8), put32(m + 4, result);
    replies.push_back(a);
    s.schedule(E_IPC, s.hz() / 20000);
}
// ---- the system's devices. Results: 0 or more is right; -4 an argument, -6 not there, -101 and on the file system's
void System::Ipc::request(System &s, u32 a) {
    if (!s.is_ram(a, 32)) return;
    const u8 *m = s.ram(a);
    const u32 cmd = be32(m), fd = be32(m + 8), a0 = be32(m + 12), a1 = be32(m + 16), a2 = be32(m + 20), a3 = be32(m + 24), a4 = be32(m + 28);
    auto ram = [&](u32 p, u32 n) { static u8 none[64]; return s.is_ram(p, n) ? s.ram(p) : none; };
    if (cmd == 1) {
        const std::string name((const char *)ram(a0, 64), strnlen((const char *)ram(a0, 64), 64));
        static const char *known[] = {"/dev/es", "/dev/stm/immediate", "/dev/stm/eventhook", "/dev/di", "/dev/fs", "/dev/usb/oh1/57e/305", "/dev/net/kd/request", "/dev/net/kd/time", "/dev/net/ncd/manage"};
        u32 n = 0;
        while (devices.count(n)) n++;
        for (const char *k : known) if (name == k) return devices[n] = {name}, answer(s, a, n);
        const s32 r = name.compare(0, 5, "/dev/") ? fs_open(n, name, a1) : -6;
        if (r < 0 && missing.insert(name).second) LOG("[ios] %s isn't here\n", name.c_str());  // (some ask for the same one all the time)
        return answer(s, a, r);
    }
    const auto it = devices.find(fd);
    static const bool tell = getenv("IOS");
    if (tell) LOG("[ios] %08x, field %u: %s: %u, %x %x %x %x %x\n", a, s.frames, it == devices.end() ? "?" : it->second.name.c_str(), cmd, a0, a1, a2, a3, a4);
    if (it == devices.end()) return answer(s, a, -4);
    const std::string &d = it->second.name;
    if (cmd == 2) return devices.erase(it), answer(s, a, 0);
    if (it->second.file) return answer(s, a, fs_file(s, it->second, cmd, a0, a1, a3, a4));
    if (cmd == 7) {  // vectors: a1 in, a2 out, at a3: address and length each
        auto vec = [&](u32 k) { const u8 *v = ram(a3 + 8 * k, 8); return std::pair<u32, u32>{be32(v), be32(v + 4)}; };
        if (d == "/dev/es") return answer(s, a, es(s, a0, a1, a2, vec));
        if (d == "/dev/di" && a0 == 0x8B) { memset(ram(vec(3).first, 0x20), 0, 0x20); return answer(s, a, 1); }  // (the partition's open already)
        if (d == "/dev/fs") return answer(s, a, fs_vectors(s, a0, a1, a2, vec));
        if (d == "/dev/net/ncd/manage") {  // the network's settings: there are none, and nothing's plugged in
            for (u32 k = 0; k < a2; k++) if (const auto [to, n] = vec(a1 + k); n && s.is_ram(to, n)) memset(s.ram(to), 0, n);
            return answer(s, a, 0);
        }
        if (d[5] == 'u') {
            s32 result;
            if (bt_request(s, a, a0, a1, a2, vec, result)) answer(s, a, result);
            return;
        }
    } else if (cmd == 6) {  // in: a1, a2 bytes; out: a3, a4 bytes
        if (d == "/dev/stm/eventhook" && a0 == 0x1000) return;  // (answered when the console's buttons are pressed: never)
        if (d == "/dev/stm/immediate") {
            if (a0 == 0x2001 || a0 == 0x2003) s.quit = true, s.end_slice();
            return answer(s, a, 0);
        }
        if (d == "/dev/di" && (a0 == 0x71 || a0 == 0x8D) && s.disc && a4 && s.is_ram(a3, a4) && s.is_ram(a1, 32)) {
            const u8 *in = s.ram(a1);
            const u32 n = std::min(be32(in + 4), a4);
            const u64 from = (u64)be32(in + 8) << 2;
            auto right = std::make_shared<std::atomic<bool>>(false);
            u8 *to = s.ram(a3);
            Disc *disc = s.disc;
            reading.push_back({a, s.worker.post([=] { *right = disc->read(from, to, n); }), n, right});
            if (reading.size() == 1) disc_next(s);
            return;
        }
        if (d == "/dev/di") return answer(s, a, drive(s, a0, a1, a3, a4));
        if (d == "/dev/fs") return answer(s, a, fs(s, a0, a1, a2, a3, a4));
        // The messages between consoles: it's there and does nothing. The first word of what it says is how it went. (A game that couldn't open it asked again for ten
        // seconds, and took it for a broken memory)
        if (d.compare(0, 12, "/dev/net/kd/") == 0) {
            u8 *o = a4 >= 12 && s.is_ram(a3, a4) ? s.ram(a3) : nullptr;
            if (o) memset(o, 0, a4);
            if (o && d == "/dev/net/kd/time" && a0 == 0x14) put32(o + 8, s.now_1970());  // the time there, in seconds since 1970 (0x18: how far the clock's from it, none)
            return answer(s, a, 0);
        }
    }
    LOG("[ios] %s: request %u, %x\n", d.c_str(), cmd, a0);
    answer(s, a, 0);
}

s32 System::Ipc::es(System &s, u32 what, u32 ins, u32, const std::function<std::pair<u32, u32>(u32)> &vec) {
    const u32 title[2] = {0x00010000, s.disc ? be32((const u8 *)s.disc->id) : 0x48414F41};
    auto out = [&](u32 k, u32 v) { const u32 p = vec(k).first; if (s.is_ram(p, 4)) put32(s.ram(p), v); };
    switch (what) {
        case 0x07: out(0, 0x02000001); return 0;                        // the console's number: a made up one
        case 0x08: s.quit = true, s.end_slice(); return 0;              // another program is started
        case 0x20: out(0, title[0]); if (s.is_ram(vec(0).first + 4, 4)) put32(s.ram(vec(0).first + 4), title[1]); return 0;
        case 0x1D: { const u32 p = vec(1).first; if (s.is_ram(p, 32)) snprintf((char *)s.ram(p), 32, "/title/%08x/%08x/data", title[0], title[1]); return 0; }
        case 0x0C: out(1, 0); return 0;
        case 0x0E: out(0, 0); return 0;
        case 0x16: out(2, 0); return 0;                                 // how often a title was played
        case 0x1B: { const auto [p, n] = vec(ins); if (n >= 0x18 && s.is_ram(p, n)) memset(s.ram(p), 0, n), put32(s.ram(p) + 0x10, title[0]), put32(s.ram(p) + 0x14, title[1]); return 0; }
    }
    LOG("[ios] /dev/es: %x\n", what);
    return 0;
}

s32 System::Ipc::drive(System &s, u32 what, u32 in, u32 out, u32 room) {
    const u8 *m = s.is_ram(in, 32) ? s.ram(in) : nullptr;
    u8 *o = room && s.is_ram(out, room) ? s.ram(out) : nullptr;
    switch (what) {
        case 0x12: if (o && room >= 32) memset(o, 0, 32), put32(o + 4, 0x20060526), put32(o + 8, 0x41000000); return 1;
        case 0x70: s.worker.finish(); return o && s.disc && s.disc->read(0, o, std::min(room, 32u)) ? 1 : 2;
        case 0x71: case 0x8D: {
            const u32 n = m ? std::min(be32(m + 4), room) : 0;
            s.worker.finish();
            return o && s.disc && s.disc->read((u64)be32(m + 8) << 2, o, n) ? 1 : 2;
        }
        case 0x88: case 0x7A: if (o && room >= 4) put32(o, what == 0x88 ? s.disc ? 2 : 1 : s.disc ? 0 : 1); return 1;
        case 0xE0: if (o && room >= 4) put32(o, 0); return 1;
        case 0x8A: case 0x86: case 0x8C: case 0xAB: case 0xE3: case 0x79: return 1;
    }
    LOG("[ios] /dev/di: %x\n", what);
    return 1;
}
