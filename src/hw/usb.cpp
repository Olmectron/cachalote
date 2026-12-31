// The Wii's USB, as its system hands it to programs: who's plugged in, who's to be told when that changes, and what goes to and fro. Two ways of asking: the
// first systems', where a device is a file (/dev/usb/oh0/VENDOR/PRODUCT), and that of those since 2009, where all go through one with their numbers
// (/dev/usb/ven). Devices answer at once; what makes a program wait is only what waits for something: a change, or sound that has yet to be heard.
#include "usb.h"

#include <algorithm>
#include <cstdlib>

#include "ios.h"

enum : s32 { NOT_THERE = -6, WRONG = -4, CANCELLED = -7022 };
static const char k_first[] = "/dev/usb/oh0", k_later[] = "/dev/usb/ven";

// ---- which device: by its file's name, or by its number, that has which of its interfaces is meant
static std::string file_of(const UsbDevice &d) { char t[40]; snprintf(t, sizeof t, "%s/%x/%x", k_first, d.vendor, d.product); return t; }
static u32 number_of(u32 thing, u32 interface) { return 0x80010000 + (thing << 16 | interface << 8); }
bool System::Ipc::usb_opens(const std::string &name) {
    if (usb.things.empty()) for (UsbDevice *d : {new_wii_speak(), new_usb_microphone()}) usb.things.emplace_back().is.reset(d);
    if (name == k_first || name == k_later) return true;
    for (auto &t : usb.things) if (t.here && name == file_of(*t.is)) return t.is->reset(), LOG("[usb] %s is opened\n", name.c_str()), true;
    return false;
}
void System::Ipc::usb_closed(System &s, const std::string &name) {
    for (u32 k = 0; k < usb.things.size(); k++) if (name == file_of(*usb.things[k].is)) usb_ends(s, k, -1), usb.things[k].is->reset();
    if (name == k_later) usb.told = false, usb_answers(s, CANCELLED, [](const Usb::Wait &w) { return w.why == Usb::CHANGE; });
}
void System::Ipc::usb_ends(System &s, u32 thing, int end) {  // what goes through one of its ends, or all of them, won't any more
    std::vector<Usb::Flow> over;
    std::erase_if(usb.flows, [&](const Usb::Flow &f) { return f.thing == thing && (end < 0 || f.end == end) && (over.push_back(f), true); });
    for (const Usb::Flow &f : over) answer(s, f.request, CANCELLED);
}
void System::Ipc::usb_answers(System &s, s32 with, const std::function<bool(const Usb::Wait &)> &which) {
    std::vector<u32> now;
    std::erase_if(usb.waits, [&](const Usb::Wait &w) { return which(w) && (now.push_back(w.request), true); });
    for (u32 r : now) answer(s, r, with);
}
// What the player has said may have changed. All the consoles that play the same have it, and hear nothing
void System::Ipc::usb_look(System &s) {
    const bool here = s.microphones || s.same;
    usb_opens("");
    bool changed = false;
    for (u32 k = 0; k < usb.things.size(); k++) {
        Usb::Thing &t = usb.things[k];
        t.is->silent = s.same;
        if (std::exchange(t.here, here) == here) continue;
        changed = true;
        if (here) usb_answers(s, 0, [&](const Usb::Wait &w) { return (w.why == Usb::COMES && w.vendor == t.is->vendor && w.product == t.is->product) || (w.why == Usb::ANY && w.product == t.is->kind); });
        else usb_ends(s, k, -1), t.is->reset(), usb_answers(s, 0, [&](const Usb::Wait &w) { return w.why == Usb::GOES && w.thing == k; });
    }
    if (changed) usb_list(s);
}
// For the later way: all there are, by their interfaces. The first who asks is told at once, and then each time that it's another list
void System::Ipc::usb_list(System &s) {
    const auto w = std::find_if(usb.waits.begin(), usb.waits.end(), [](const Usb::Wait &x) { return x.why == Usb::CHANGE; });
    if (w == usb.waits.end()) return;
    const u32 request = w->request, to = w->to, room = w->room;
    u32 n = 0;
    for (u32 k = 0; k < usb.things.size(); k++) if (usb.things[k].here) {
        u32 all = 0;
        const u8 *const d = usb.things[k].is->about(all);
        for (u32 at = 18; at + 9 <= all && d[at]; at += d[at]) if (d[at + 1] == 4) {
            if (d[at + 3]) { if (n) s.ram(to)[12 * n - 1]++; continue; }  // (another way for the one before)
            if (12 * n + 12 > room) break;
            u8 *const o = s.ram(to) + 12 * n++;
            put32(o, number_of(k, d[at + 2])), put16(o + 4, usb.things[k].is->vendor), put16(o + 6, usb.things[k].is->product), put16(o + 8, k + 1), o[10] = d[at + 2], o[11] = 1;
        }
    }
    usb.waits.erase(w), usb.told = true, answer(s, request, n);
}
// What a device says of itself, as the later systems give it: numbers with their high byte first, each part at a multiple of four, one interface's only
static void tell_of(const UsbDevice &is, u32 number, u32 alternate, u8 *o, u32 room) {
    u32 all = 0, to = 20;
    const u8 *const d = is.about(all);
    const auto part = [&](const u8 *p, std::initializer_list<u32> words) {
        const u32 n = p[1] == 5 ? 7 : p[0];  // (those of sound are longer: what's more isn't told)
        if (to + ((n + 3) & ~3) > room) return;
        memcpy(o + to, p, n);
        for (u32 w : words) std::swap(o[to + w], o[to + w + 1]);
        to += (n + 3) & ~3;
    };
    put32(o, number), put32(o + 4, 1), part(d, {2, 8, 10, 12}), part(d + 18, {2});
    bool in = false;
    for (u32 at = 27; at < all && d[at]; at += d[at]) {
        if (d[at + 1] == 4) in = d[at + 2] == (number >> 8 & 255) && d[at + 3] == alternate;
        if (in && d[at + 1] == 4) part(d + at, {});
        if (in && d[at + 1] == 5) part(d + at, {4});
    }
}

void System::Ipc::usb_flows(System &s, Usb::Flow f) {  // each end takes one behind another
    u64 from = s.time();
    for (const Usb::Flow &o : usb.flows) if (o.thing == f.thing && o.end == f.end) from = std::max(from, o.over);
    f.over = from + (u64)f.pieces * s.hz() / 1000;
    usb.flows.push_back(f), usb_next(s);
}
void System::Ipc::usb_next(System &s) {
    u64 first = ~0ull;
    for (const Usb::Flow &f : usb.flows) first = std::min(first, f.over);
    if (~first) s.schedule(E_USB, first > s.time() ? first - s.time() : 1);
}
void System::Ipc::usb_event(System &s) {
    std::vector<Usb::Flow> now;
    std::erase_if(usb.flows, [&](const Usb::Flow &f) { return f.over <= s.time() && (now.push_back(f), true); });
    for (const Usb::Flow &f : now) usb.things[f.thing].is->stream(f.end, s.ram(f.sizes), f.pieces, s.ram(f.data)), answer(s, f.request, 0);
    usb_next(s);
}

// Whether it's answered now, with `result`; otherwise it will be
bool System::Ipc::usb_request(System &s, const std::string &name, u32 request, const u8 *m, s32 &result) {
    const u32 cmd = be32(m), what = be32(m + 12), a1 = be32(m + 16), a2 = be32(m + 20), a3 = be32(m + 24), a4 = be32(m + 28);
    static u8 none[64];
    const auto ram = [&](u32 p, u32 n) { return n && s.is_ram(p, n) ? s.ram(p) : nullptr; };
    const auto vec = [&](u32 k) { const u8 *const v = ram(a3 + 8 * k, 8); return v ? std::pair<u32, u32>{be32(v), be32(v + 4)} : std::pair<u32, u32>{}; };
    const auto in = [&](u32 k, u32 n) -> const u8 * { const u8 *const p = ram(vec(k).first, n); return p ? p : none; };
    const auto stream = [&](u32 thing, u8 end, u32 pieces, u32 sizes, u32 data) {
        u32 all = 0;
        const u8 *const each = ram(sizes, 2 * pieces);
        for (u32 k = 0; each && k < pieces; k++) all += be16(each + 2 * k);
        if (!each || !ram(data, all)) return result = WRONG, true;
        return usb_flows(s, {request, thing, end, pieces, sizes, data, 0}), false;
    };
    result = 0;
    if (name == k_first) {
        if (cmd == 7 && what == 12) {  // which there are, of a class (0: of any)
            const u8 kind = *in(1, 1);
            const auto [count, one] = vec(a1);
            const auto [to, room] = vec(a1 + 1);
            u32 n = 0;
            for (const auto &t : usb.things) if (u8 *const o = ram(to + 8 * n, 8); t.here && (!kind || kind == t.is->kind) && o && 8 * n + 8 <= room) put32(o, 0), put16(o + 4, t.is->vendor), put16(o + 6, t.is->product), n++;
            if (u8 *const o = ram(count, 1); o && one) *o = n;
            return true;
        }
        if (cmd == 7 && (what == 27 || what == 28)) {  // when this one comes: now, if it's here. When any of a class does: the next one
            const u16 vendor = be16(in(0, 2)), product = what == 27 ? be16(in(1, 2)) : *in(0, 1);
            for (const auto &t : usb.things) if (what == 27 && t.here && t.is->vendor == vendor && t.is->product == product) return true;
            return usb.waits.push_back({request, what == 27 ? Usb::COMES : Usb::ANY, vendor, product, 0, 0, 0}), false;
        }
    } else if (name == k_later) {
        const u8 *const i = cmd == 6 ? ram(a1, 32) : ram(vec(0).first, 64);
        const u32 number = i ? be32(i) : 0, thing = (number - number_of(0, 0)) >> 16;
        if (cmd == 6 && what == 0) return ram(a3, 4) ? put32(ram(a3, 4), 0x00050001) : void(), true;
        if (cmd == 6 && what == 1) {
            if (!ram(a3, a4)) return result = WRONG, true;
            return usb.waits.push_back({request, Usb::CHANGE, 0, 0, 0, a3, a4}), usb.told ? void() : usb_list(s), false;
        }
        if (cmd == 6 && what == 6) return true;  // (the list has been seen)
        if (!i || thing >= usb.things.size() || !usb.things[thing].here) return result = i ? NOT_THERE : WRONG, true;
        UsbDevice &d = *usb.things[thing].is;
        const u32 data = be32(i + 8);
        if (cmd == 6) switch (what) {
            case 2: usb.waits.push_back({request, Usb::GOES, 0, 0, thing, 0, 0}); return false;
            case 3: if (u8 *const o = ram(a3, a4)) memset(o, 0, a4), a4 >= 20 ? tell_of(d, number, i[8] | i[11], o, a4) : void(); else result = WRONG; return true;
            case 7: { u8 nothing[4]; result = d.control(1, 11, i[8] | i[11], number >> 8 & 255, nothing, 0); return true; }
            case 17: usb_ends(s, thing, i[8]); return true;
            case 4: case 5: case 16: return true;  // attached, let go, woken
        }
        if (cmd == 7 && what == 18) {
            const u32 n = be16(i + 14);
            u8 *const o = ram(be32(i + 16), n);
            return result = n && !o ? WRONG : d.control(i[8], i[9], be16(i + 10), be16(i + 12), o ? o : none, n), true;
        }
        if (cmd == 7 && (what == 19 || what == 21)) { u8 *const o = ram(data, be16(i + 12)); return result = o ? d.bulk(i[what == 19 ? 14 : 18], o, be16(i + 12)) : (s32)WRONG, true; }
        if (cmd == 7 && what == 20) return stream(thing, i[17], i[16], be32(i + 12), data);
    } else for (u32 k = 0; k < usb.things.size(); k++) if (UsbDevice &d = *usb.things[k].is; name == file_of(d)) {
        if (!usb.things[k].here) return result = NOT_THERE, true;
        if (cmd == 7 && what == 0) {  // (these numbers go as they do through the wire: the low byte first)
            const auto low = [&](u32 v) { const u8 *const p = in(v, 2); return (u16)(p[0] | p[1] << 8); };
            const u16 n = low(4);
            u8 *const o = ram(vec(6).first, n);
            return result = n && !o ? WRONG : d.control(*in(0, 1), *in(1, 1), low(2), low(3), o ? o : none, n), true;
        }
        if (cmd == 7 && (what == 1 || what == 2)) { const u16 n = be16(in(1, 2)); u8 *const o = ram(vec(2).first, n); return result = o ? d.bulk(*in(0, 1), o, n) : (s32)WRONG, true; }
        if (cmd == 7 && what == 9) return stream(k, *in(0, 1), *in(2, 1), vec(3).first, vec(4).first);
        if (cmd == 6 && what == 26) return usb.waits.push_back({request, Usb::GOES, 0, 0, k, 0, 0}), false;
        if (cmd == 6 && what == 29) return usb_answers(s, CANCELLED, [&](const Usb::Wait &w) { return w.why == Usb::GOES && w.thing == k; }), true;
        if (cmd == 6 && (what == 5 || what == 6)) return true;  // asleep, awake
    }
    LOG("[usb] %s: request %u, %u of %x bytes\n", name.c_str(), cmd, what, a2);
    return true;
}
