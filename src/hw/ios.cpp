#include "ios.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

void System::Ipc::boot_state(System &s) {
    auto w = [&](u32 a, u32 v) { put32(s.ram(a), v); };
    regs[13] = 0x40000000;  // (its interrupts are on already)
    // what the system leaves in low memory for a program: both memories' sizes and free parts, its version, the clocks
    w(0x3100, 0x01800000), w(0x3104, 0x01800000), w(0x3108, 0x81800000), w(0x310C, 0), w(0x3110, 0x81800000), w(0x3114, 0xDEADBEEF);
    w(0x3118, 0x04000000), w(0x311C, 0x04000000), w(0x3120, 0x93600000), w(0x3124, 0x90000800), w(0x3128, 0x935E0000), w(0x312C, 0xDEADBEEF);
    w(0x3130, 0x935E0000), w(0x3134, 0x93600000), w(0x3138, 0x00000011), w(0x313C, 0xDEADBEEF);
    // (what the shop sold says which system it wants in its list, and stops if another one runs)
    const u32 version = (s.disc && s.disc->installed ? be32(&s.disc->installed->list[0x188]) & 0xFF : 80) << 16 | 5663;
    w(0x3140, version), w(0x3144, 0x00030310), w(0x3148, 0x93600000), w(0x314C, 0x93620000), w(0x3158, 0x0000FF16), w(0x3188, version);
    // (and which program it is, from a disc or installed: some see by it which region they're of)
    if (s.disc) w(0x3180, be32((const u8 *)s.disc->id)), w(0x3184, s.disc->installed ? 0x81000000 : 0x80000000);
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
std::vector<u8> System::Ipc::about(System &s, u64 from) {
    u8 w[8] = {};
    const auto word = [&](u32 k) { return be32(w + 4 * k); };
    if (!s.disc) return {};
    if (s.disc->installed) return s.disc->installed->list;
    s.worker.finish();
    if (!from && s.disc->whole(0x40000, w, 8)) {  // how many partitions, and where it's said which: where each one is, and what for (0: the game)
        const u64 list = (u64)word(1) << 2;
        for (u32 k = 0, n = std::min(word(0), 8u); k < n && !from; k++) if (s.disc->whole(list + 8 * k, w, 8) && !word(1)) from = (u64)word(0) << 2;
    }
    if (!from || !s.disc->whole(from + 0x2A4, w, 8) || word(0) > 0x49E4) return {};
    std::vector<u8> t(word(0));
    return s.disc->whole(from + ((u64)word(1) << 2), t.data(), t.size()) ? t : std::vector<u8>();
}
void System::Ipc::restart(System &s, u32 version) {
    LOG("[ios] the system starts again: %u\n", version);
    for (const Reading &r : reading) s.worker.wait(r.job);
    reading.clear(), replies.clear(), party_due.clear(), devices.clear(), contents.clear(), bt = {}, usb = {}, s.at[E_USB] = NEVER, usb_look(s);
    starting = version, s.schedule(E_IPC, s.hz() / 20);
}
void System::Ipc::event(System &s) {
    u32 &control = regs[1], &flags = regs[12];
    if (starting) {  // it says it's there as it does that it took a request
        put32(s.ram(0x3140), starting << 16 | (be32(s.ram(0x3140)) & 0xFFFF)), starting = 0;
        control |= 2, regs[13] |= 0x40000000;
        if (control & 0x20) flags |= 0x40000000;
        return s.irq(INT_IPC, flags & regs[13]);
    }
    if (control & 4) return s.schedule(E_IPC, s.hz() / 20000);  // the last answer wasn't seen yet
    if (replies.empty()) return;
    // Keep FIFO order if another device wakes IPC before a deferred reply is due.
    if (auto due = party_due.find(replies.front()); due != party_due.end()) {
        const u64 now = s.time();
        if (now < due->second) return s.schedule(E_IPC, due->second - now);
        party_due.erase(due);
    }
    regs[2] = replies.front(), replies.pop_front(), control |= 4;
    if (control & 0x10) flags |= 0x40000000;
    s.irq(INT_IPC, flags & regs[13]);
    if (!replies.empty()) s.schedule(E_IPC, s.hz() / 20000);
}
// (a drive's time, though a quick one's: the reading goes on meanwhile, and the program with it)
void System::Ipc::disc_next(System &s) { s.schedule(E_DISC, s.hz() / 5000 + (u64)reading.front().bytes * s.hz() / ((s.disc_when_read ? 96 : 24) << 20)); }
void System::Ipc::disc_event(System &s) {
    if (s.disc_when_read && !s.worker.ended(reading.front().job)) return s.drive_waits(reading.front().job);
    const Reading r = reading.front();
    reading.pop_front();
    s.worker.wait(r.job);
    answer(s, r.request, *r.right ? 1 : 2);
    if (!reading.empty()) disc_next(s);
}
void System::Ipc::answer(System &s, u32 a, s32 result, u32 us) {
    static const bool tell = getenv("IOS");
    if (tell) LOG("[ios] %08x: %d\n", a, result);
    u8 *m = s.ram(a);
    if (s.frames > 0 && s.frames < 12000 && party_fix(s)) {
        const u32 command = be32(m), op = be32(m + 12);
        const auto device = devices.find(be32(m + 8));
        const bool fs = command == 6 && device != devices.end() && device->second.name == "/dev/fs";
        const bool create = fs && (op == 3 || op == 9) && result == 0;
        if ((result == -106 && (command == 1 || fs)) || create)
            party_due[a] = s.time() + s.hz() / 500;
        // A successful rename commits the save. Delay only the reply, in emulated time.
        if (fs && op == 8 && result == 0) party_due[a] = s.time() + s.hz() / 40;
    }
    put32(m + 8, be32(m)), put32(m, 8), put32(m + 4, result);
    replies.push_back(a);
    s.schedule(E_IPC, s.hz() / 1000000 * us);
}
// ---- the system's devices. Results: 0 or more is right; -4 an argument, -6 not there, -101 and on the file system's
void System::Ipc::request(System &s, u32 a) {
    if (!s.is_ram(a, 32)) return;
    const u8 *m = s.ram(a);
    const u32 cmd = be32(m), fd = be32(m + 8), a0 = be32(m + 12), a1 = be32(m + 16), a2 = be32(m + 20), a3 = be32(m + 24), a4 = be32(m + 28);
    auto ram = [&](u32 p, u32 n) { static u8 none[64]; return s.is_ram(p, n) ? s.ram(p) : none; };
    if (cmd == 1) {
        const std::string name((const char *)ram(a0, 64), strnlen((const char *)ram(a0, 64), 64));
        static const char *known[] = {"/dev/es", "/dev/stm/immediate", "/dev/stm/eventhook", "/dev/di", "/dev/fs", "/dev/usb/oh1/57e/305", "/dev/net/kd/request", "/dev/net/kd/time", "/dev/net/ncd/manage",
                                      "/dev/sdio/slot1"};  // (where the wireless chip is: some programs look whether it's there, and nothing else)
        u32 n = 0;
        while (devices.count(n)) n++;
        for (const char *k : known) if (name == k) return devices[n] = {name}, answer(s, a, n);
        if (!name.compare(0, 12, "/dev/usb/oh0") || name == "/dev/usb/ven") if (usb_opens(name)) return devices[n] = {name}, answer(s, a, n);
        const s32 r = name.compare(0, 5, "/dev/") ? fs_open(n, name, a1) : -6;
        if (r < 0 && missing.insert(name).second) LOG("[ios] %s isn't here\n", name.c_str());  // (some ask for the same one all the time)
        return answer(s, a, r);
    }
    const auto it = devices.find(fd);
    static const bool tell = getenv("IOS");
    if (tell) LOG("[ios] %08x, field %u: %s: %u, %x %x %x %x %x\n", a, s.frames, it == devices.end() ? "?" : it->second.name.c_str(), cmd, a0, a1, a2, a3, a4);
    if (it == devices.end()) return answer(s, a, -4);
    const std::string &d = it->second.name;
    if (cmd == 2) {
        if (d.compare(0, 9, "/dev/usb/") == 0) usb_closed(s, d);
        return devices.erase(it), answer(s, a, 0);
    }
    if (it->second.file) return answer(s, a, fs_file(s, it->second, cmd, a0, a1, a3, a4));
    if (s32 result; !d.compare(0, 9, "/dev/usb/") && d != "/dev/usb/oh1/57e/305") {
        if (usb_request(s, d, a, m, result)) answer(s, a, result, 500);
        return;
    }
    if (cmd == 7) {  // vectors: a1 in, a2 out, at a3: address and length each
        auto vec = [&](u32 k) { const u8 *v = ram(a3 + 8 * k, 8); return std::pair<u32, u32>{be32(v), be32(v + 4)}; };
        // Another program is started. If it's another version of the system itself, this one goes on, without an answer but with everything it had open
        // closed. (A disc with several programs, when one starts another)
        if (const u32 t = vec(0).first; d == "/dev/es" && a0 == 0x08 && s.is_ram(t, 8) && be32(s.ram(t)) == 1 && be32(s.ram(t) + 4) > 2) return restart(s, be32(s.ram(t) + 4));
        if (d == "/dev/es") return answer(s, a, es(s, a0, a1, a2, vec));
        if (d == "/dev/di" && a0 == 0x8B) {  // the partition's open already. But what's said of it is looked at when one of the disc's programs starts another
            const auto [to, n] = vec(3);
            const std::vector<u8> t = about(s, (u64)be32(ram(vec(0).first, 32) + 4) << 2);
            if (s.is_ram(to, n)) memset(s.ram(to), 0, n), memcpy(s.ram(to), t.data(), std::min<size_t>(t.size(), n));
            return answer(s, a, 1);
        }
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
            if (a0 == 0x2001 || a0 == 0x2003) LOG("[ios] the console is to be %s\n", a0 == 0x2001 ? "started again" : "turned off"), s.quit = true, s.end_slice();
            return answer(s, a, 0);
        }
        // (libraries of its last years try one past the disc's end, that only the drive of a console changed to read others would do)
        if (d == "/dev/di" && a0 == 0x8D && s.is_ram(a1, 32) && be32(s.ram(a1) + 8) >= (s.ram(0x319C)[0] == 0x81 ? 0x7ED38000u : 0x46090000u)) return s.di_error = 0x00052100, answer(s, a, 2);
        if (d == "/dev/di" && (a0 == 0x71 || a0 == 0x8D) && s.disc && !s.disc->installed && a4 && s.is_ram(a3, a4) && s.is_ram(a1, 32)) {
            const u8 *in = s.ram(a1);
            const u32 n = std::min(be32(in + 4), a4);
            const u64 from = (u64)be32(in + 8) << 2;
            auto right = std::make_shared<std::atomic<bool>>(false);
            u8 *to = s.ram(a3);
            Disc *disc = s.disc;
            const bool whole = a0 == 0x8D;  // (the disc as it is, partitions and all)
            reading.push_back({a, s.worker.post([=] { *right = whole ? disc->whole(from, to, n) : disc->read(from, to, n); }), n, right});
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
    const Disc::Title *const own = s.disc ? s.disc->installed.get() : nullptr;
    const u32 title[2] = {own ? own->high : 0x00010000, own ? be32(&own->list[0x190]) : s.disc ? be32((const u8 *)s.disc->id) : 0x48414F41};
    const auto in = [&](u32 k) { const u32 p = vec(k).first; return s.is_ram(p, 4) ? be32(s.ram(p)) : 0; };
    const auto give = [&](u32 k, const std::vector<u8> &b) { const auto [p, n] = vec(k); if (s.is_ram(p, n)) memset(s.ram(p), 0, n), memcpy(s.ram(p), b.data(), std::min<size_t>(n, b.size())); return 0; };
    auto out = [&](u32 k, u32 v) { const u32 p = vec(k).first; if (s.is_ram(p, 4)) put32(s.ram(p), v); };
    switch (what) {
        case 0x07: out(0, 0x02000001); return 0;                        // the console's number: a made up one
        case 0x08: {                                                   // another program is started
            const u32 p = vec(0).first;
            if (s.is_ram(p, 8)) LOG("[ios] it starts %08x%08x\n", be32(s.ram(p)), be32(s.ram(p) + 4));
            s.quit = true, s.end_slice();
            return 0;
        }
        // its contents, for what's installed: opened by their number, or by which title's
        case 0x09: case 0x24: {
            const u32 index = in(what == 0x09 ? 0 : 2);
            if (!s.disc || (s.worker.finish(), !s.disc->content(index))) return -106;
            u32 n = 0;
            while (contents.count(n)) n++;
            return contents[n] = {index, 0}, n;
        }
        case 0x0B: return contents.erase(in(0)) ? 0 : -1017;
        case 0x0A: case 0x23: {
            const auto it = contents.find(in(0));
            const auto *b = it != contents.end() ? (s.worker.finish(), s.disc->content(it->second.index)) : nullptr;
            if (!b) return -1017;
            u32 &at = it->second.at;
            if (what == 0x23) {
                const s64 to = (s64)(s32)in(1) + (in(2) == 1 ? at : in(2) == 2 ? (u32)b->size() : 0);
                return to < 0 || to > (s64)b->size() ? -1017 : (s32)(at = (u32)to);
            }
            const auto [to, most] = vec(1);
            const u32 n = std::min<u32>(most, b->size() - at);
            if (!s.is_ram(to, n)) return -1017;
            memcpy(s.ram(to), b->data() + at, n), at += n;
            return n;
        }
        case 0x10: out(ins, own ? be16(&own->list[0x1DE]) : 0); return 0;
        case 0x11: if (own) for (u32 k = 0; k < std::min<u32>(in(1), be16(&own->list[0x1DE])); k++) if (const u32 p = vec(ins).first + 4 * k; s.is_ram(p, 4)) put32(s.ram(p), be32(&own->list[0x1E4 + 36 * k])); return 0;
        case 0x14: case 0x15: case 0x34: case 0x35: {                    // the list of them, or the short of it
            std::vector<u8> t = about(s, 0);
            if (t.size() < 0x1E4) return -106;
            if (what < 0x20) {
                std::vector<u8> v(t.begin() + 0x180, t.begin() + 0x1D8);
                v.insert(v.end(), t.begin() + 0x1DC, t.begin() + 0x1E0);
                for (size_t k = 0x1E4; k + 36 <= t.size(); k += 36) v.insert(v.end(), t.begin() + k, t.begin() + k + 16);
                t.swap(v);
            }
            if (!(what & 1)) return out(ins, t.size()), 0;
            return give(ins, t);
        }
        case 0x20: out(0, title[0]); if (s.is_ram(vec(0).first + 4, 4)) put32(s.ram(vec(0).first + 4), title[1]); return 0;
        case 0x1D: { const u32 p = vec(1).first; if (s.is_ram(p, 32)) snprintf((char *)s.ram(p), 32, "/title/%08x/%08x/data", title[0], title[1]); return 0; }
        case 0x0C: out(1, 0); return 0;
        case 0x12: out(1, 1); return 0;                                 // of any title, one ticket: what's asked for is there
        case 0x13: { const auto [p, n] = vec(2); const u32 t = vec(0).first; if (n >= 0x18 && s.is_ram(p, n) && s.is_ram(t, 8)) memset(s.ram(p), 0, n), memcpy(s.ram(p) + 0x10, s.ram(t), 8); if (own && n >= 0xD8 && s.is_ram(p, n) && s.is_ram(t, 8) && be32(s.ram(t)) == title[0] && be32(s.ram(t) + 4) == title[1]) memcpy(s.ram(p) + 4, &own->ticket[0x1D0], 0xD4); return 0; }
        case 0x0E: out(0, 0); return 0;
        case 0x39: out(ins, about(s, 0).size()); return 0;
        case 0x3A: { const std::vector<u8> t = about(s, 0); const auto [p, n] = vec(ins); if (s.is_ram(p, n)) memcpy(s.ram(p), t.data(), std::min<size_t>(n, t.size())); return 0; }
        case 0x16: out(2, 0); return 0;                                 // how often a title was played
        case 0x1B: { const auto [p, n] = vec(ins); if (n >= 0x18 && s.is_ram(p, n)) memset(s.ram(p), 0, n), put32(s.ram(p) + 0x10, title[0]), put32(s.ram(p) + 0x14, title[1]); return 0; }
    }
    LOG("[ios] /dev/es: %x\n", what);
    return 0;
}

s32 System::Ipc::drive(System &s, u32 what, u32 in, u32 out, u32 room) {
    const u8 *m = s.is_ram(in, 32) ? s.ram(in) : nullptr;
    u8 *o = room && s.is_ram(out, room) ? s.ram(out) : nullptr;
    const bool there = s.disc && !s.disc->installed;
    switch (what) {
        case 0x12: if (o && room >= 32) memset(o, 0, 32), put32(o + 4, 0x20060526), put32(o + 8, 0x41000000); return 1;
        case 0x70: s.worker.finish(); return o && there && s.disc->read(0, o, std::min(room, 32u)) ? 1 : 2;
        case 0x71: case 0x8D: {
            const u32 n = m ? std::min(be32(m + 4), room) : 0;
            s.worker.finish();
            const u64 from = m ? (u64)be32(m + 8) << 2 : 0;
            return o && there && (what == 0x8D ? s.disc->whole(from, o, n) : s.disc->read(from, o, n)) ? 1 : 2;
        }
        case 0x88: case 0x7A: if (o && room >= 4) put32(o, what == 0x88 ? there ? 2 : 1 : there ? 0 : 1); return 1;
        case 0xE0: if (o && room >= 4) put32(o, std::exchange(s.di_error, 0)); return 1;
        // What's burnt at the center of every disc from the factory: nothing, and a one. Programs from 2009 on read it when they start, and one that finds something else says
        // nothing then: it says that there was an error, and stops for good, from three to ten minutes later
        case 0xDA: if (o) for (u32 k = 0; k < room; k++) o[k] = k == 51; return 1;
        case 0xA4: return s.di_error = 0x00052000, 2;                   // (its films' key: a game's disc has none)
        case 0x8A: case 0x86: case 0x8C: case 0xAB: case 0xE3: case 0x79: return 1;
    }
    LOG("[ios] /dev/di: %x\n", what);
    return 1;
}
