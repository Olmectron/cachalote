// PAL60 menu, per-game options and SYSCONF. Synthetic disc IDs only, no game data.
#include "../src/front/settings.h"
#include "../src/hw/ios.h"
#include <cassert>
#include <cstdio>

struct TestDisc : Disc {
    explicit TestDisc(const char *code) { wii = true; std::memcpy(id, code, 7); }
    bool read(u64, void *, u32) override { return false; }
};
struct Shared : Same {
    void field(System &) override {}
    u32 peek(System &, u32) override { return 0; }
};

static int value(const std::vector<u8> &sc, const char *name) {
    assert(sc.size() == 0x4000 && !memcmp(sc.data(), "SCv0", 4) && !memcmp(&sc.at(0x3ffc), "SCed", 4));
    for (unsigned k = 0; k < be16(&sc.at(4)); ++k) {
        const unsigned p = be16(&sc.at(6 + k * 2)), length = (sc.at(p) & 31) + 1;
        if (length == strlen(name) && !memcmp(&sc.at(p + 1), name, length)) {
            assert((sc.at(p) >> 5) == 3);
            return sc.at(p + 1 + length);
        }
    }
    return -1;
}
static void check_boot(const char *code, const Options &o, int e60, int pgs, bool shared = false) {
    TestDisc disc(code);
    Shared group;
    auto s = std::make_unique<System>(true);
    s->disc = &disc;
    if (shared) s->same = &group;
    s->video_prefs = {o.wii_pal60 != 0, o.wii_progressive != 0};
    s->speak(language::SPANISH);
    s->boot_state();
    constexpr auto record = "/title/00000001/00000002/data/play_rec.dat";
    assert(!s->ipc->nodes.contains(record));
    const auto &data = s->ipc->nodes.at("/shared2/sys/SYSCONF").data;
    std::vector<u8> sc(data.size());
    data.read(0, sc.data(), data.size());
    assert(value(sc, "IPL.E60") == e60 && value(sc, "IPL.PGS") == pgs);
    assert(value(sc, "IPL.LNG") == 4 && value(sc, "IPL.AR") == 1);
    assert(value(sc, "IPL.SND") == 1);
}
static int row(Menu &m, const char *name) {
    const auto &r = m.screen().rows;
    for (unsigned i = 0; i < r.size(); ++i) if (r[i].label == name) return (int)i;
    return -1;
}
static void screens(Menu &m) {
    const auto &sections = m.screen().sections;
    for (unsigned k = 0; k < sections.size(); ++k)
        if (sections[k] == "Screens") { m.go({(int)k, 0, true}); return; }
    assert(false);
}
static void toggle(Menu &m, const char *name, u32 button) {
    int i = row(m, name);
    assert(i >= 0);
    auto where=m.place(); where.item=i; where.in_rows=true; m.go(where);
    Input in;
    in.next(button, {});
    assert(m.keys(in) == Menu::STAY);
}
static bool restart(Menu &m) {
    for (const auto &b : m.screen().buttons) if (b == "Start it again") return true;
    return false;
}
// Synthetic disc with a single idle loop, a BI2 header and a minimal FST. No game files.
struct BootDisc : TestDisc {
    std::vector<u8> image;
    BootDisc(const char *id, u32 region) : TestDisc(id), image(0x4000) {
        memcpy(image.data(), id, 6);
        put32(&image[0x420], 0x3000/4);
        put32(&image[0x424], 0x3500/4);
        put32(&image[0x428], 4);
        put32(&image[0x42c], 4);
        put32(&image[0x440+0x18], region);
        put32(&image[0x3000], 0x100);
        put32(&image[0x3048], 0x80008000);
        put32(&image[0x3090], 4);
        put32(&image[0x30e0], 0x80008000);
        put32(&image[0x3100], 0x48000000);
    }
    bool read(u64 at, void *to, u32 n) override {
        if (at > image.size() || n > image.size()-at) return false;
        memcpy(to, &image[at], n);
        return true;
    }
};
static void check_preset(const char *id, u32 bi2, bool e60, unsigned lines, unsigned tv,
                         bool shared = false, bool existing = false, unsigned mode = 0) {
    constexpr auto record = "/title/00000001/00000002/data/play_rec.dat";
    BootDisc disc(id, bi2);
    Shared group;
    auto s = std::make_unique<System>(true);
    s->disc = &disc;
    if (shared) s->same = &group;
    s->video_prefs = {e60, true, mode};
    auto &io = *s->ipc;
    if (existing) io.nodes[record].data = std::vector<u8>(128, 0x47);
    assert(s->boot_disc());
    assert(io.nodes.contains(record) == existing);
    if (existing) {
        u8 prior[128]{};
        assert(io.nodes.at(record).data.size() == 128);
        io.nodes.at(record).data.read(0, prior, 128);
        for (u8 b : prior) assert(b == 0x47);
    }
    assert(be32(s->ram(0xCC)) == tv);
    assert(s->cpu.pc == 0x80008000);
    if (!lines) {
        assert(!s->vi[0] && !s->vi[1] && !s->vi[0x18]);
        return;
    }
    assert(s->vi_line == 1);
    assert(s->vi_lines() == lines && s->vi[1] == (lines == 625 ? 0x101 : 1));
    assert(s->vi[3] == (lines == 625 ? 432 : 429));
    double rate = 1.0 / s->field_seconds();
    assert(lines == 625 ? rate > 49.99 && rate < 50.01 : rate > 59.93 && rate < 59.95);
    assert(!s->vi[0x0e] && !s->vi[0x0f]);
    u32 count = 0;
    bool seen = false;
    s->reference = true;
    s->host.present = [&](const Picture &p) {
        ++count;
        if (p.on) {
            assert(p.addr == 0x100000 && p.width == 640 && p.height == (lines==625 ? 574u : 480u));
            seen = true;
        }
    };
    for (int k = 0; k < 5; ++k) s->run_frame();
    assert(count >= 5 && s->frames == 5 && !seen);
    assert((s->vi[0x18] & 0x8000) && (s->vi[0x1a] & 0x8000));
    assert((s->pi_cause & INT_VI));
    s->write(0xCC002030, s->vi[0x18] & 0x7fff, 2);
    s->write(0xCC002034, s->vi[0x1a] & 0x7fff, 2);
    assert(!(s->pi_cause & INT_VI));
    // Once a guest really sets the framebuffer, it may appear. No dummy video.
    s->write(0xCC00201C, 0x0010, 2);
    s->run_frame();
    assert(seen);
}
static void test_ir() {
    Options o;
    Menu m(o,true,true,false,false,{.wii_region='P'});
    const auto &sections=m.screen().sections;
    for (unsigned k=0;k<sections.size();k++)
        if (sections[k]=="Motion, pointer") { m.go({(int)k,0,true}); break; }
    for (unsigned i=0;i<5;i++){
        assert(o.ir_side==i);
        for(int j=-100;j<=100;j++){
            float x=j/100.f, out=o.pointer_x(x,true);
            if (!i) assert(o.pointer_x(x,false)==x && out==1.5f*x);
            if (i==1) assert(out==x);
            assert(512-105-out*252>=0 && 512+105-out*252<1024);
            assert(!o.outside(x,x));
        }
        toggle(m,"IR side reach",controls::RIGHT);
    }
    assert(!o.ir_side);
    toggle(m,"IR off-screen",controls::RIGHT);
    assert(o.outside(-1,0) && o.outside(1,0) && o.outside(0,1) && o.outside(0,-1) && !o.outside(.98f,-.98f));
    toggle(m,"IR off-screen",controls::LEFT);
    assert(!o.ir_loss);
    assert(row(m,"IR top reach")>=0);
    for(unsigned mode=0;mode<6;mode++) {
        assert(o.ir_top==mode);
        float previous=-2;
        for(int i=-100;i<=100;i++){
            float y=i/100.f;
            const float out=o.pointer_y(y,true);
            if(!mode) assert(o.pointer_y(y,false)==y);
            if(mode==1) assert(out==y);
            assert(out>previous);
            previous=out;
            float sensor=384+105-out*250;
            assert(sensor>=0 && sensor<768);
            if(i==-100) assert(sensor==739);
            if(i==100 && !mode) assert(sensor>38 && sensor<40);
        }
        o.save("ir-test.txt");
        Options other;
        assert(other.load("ir-test.txt") && other.ir_top==mode);
        remove("ir-test.txt");
        toggle(m,"IR top reach",controls::RIGHT);
    }
    assert(!o.ir_top);
    puts("OK: 6 IR ranges, 201 positions each, menu, persistence, original fallback");
}
static void test_party(){
    auto s=std::make_unique<System>(true);
    auto &io=*s->ipc;
    TestDisc eu("SUPP01"), us("SUPE01"), other("RSPP01");
    Shared shared;
    s->disc=&us; assert(!io.party_fix(*s));
    s->disc=&other; assert(!io.party_fix(*s));
    s->disc=&eu; s->same=&shared; assert(!io.party_fix(*s));
    s->same=nullptr; assert(io.party_fix(*s));
    s->frames=435;
    const u32 a=0x5000,b=0x5100;
    put32(s->ram(a),1);
    io.answer(*s,a,-106);
    io.answer(*s,b,0);
    assert(io.party_due.count(a) && !io.party_due.count(b));
    io.event(*s);
    assert(io.replies.size()==2 && !(io.regs[1]&4));
    s->cpu.now+=s->hz()/500;
    io.event(*s);
    assert(io.replies.size()==1 && io.regs[2]==a && io.party_due.empty());
    assert((s32)be32(s->ram(a)+4)==-106);
    io.regs[1]=0;
    io.event(*s);
    assert(io.regs[2]==b && io.replies.empty());
    io.regs[1]=0;
    io.devices[4]={"/dev/fs"};
    put32(s->ram(a),6); put32(s->ram(a)+8,4); put32(s->ram(a)+12,8);
    io.answer(*s,a,0);
    assert(io.party_due.at(a)==s->time()+s->hz()/40);
    s->cpu.now+=s->hz()/50;
    io.event(*s);
    assert(!io.replies.empty());
    s->cpu.now+=s->hz()/200;
    io.event(*s);
    assert(io.replies.empty() && io.party_due.empty() && be32(s->ram(a)+4)==0);
    s->frames = 12000;
    put32(s->ram(a),1);
    io.answer(*s,a,-106);
    assert(io.party_due.empty());
    puts("OK: Wii Party timing, ordering and return codes");
}
int main() {
    test_party();
    test_ir();
    for (bool e60 : {true,false}) {
        unsigned lines = e60 ? 525u : 625u;
        check_preset("RSPP01",2,e60,lines,1,false,true);
        check_preset("R64P01",2,e60,lines,1);
        check_preset("RZTP01",2,e60,lines,1);
    }
    for (bool on : {true,false}) {
        check_preset("SUPP01",2,on,on?525:625,1);
        check_preset("R4QP01",2,on,on?525:0,1);
    }
    check_preset("R4QP01",2,false,625,1,false,false,1);
    check_preset("R4QP01",2,true,0,1,false,false,2);
    check_preset("RZDP01",2,true,525,1,false,false,1);
    check_preset("RZDP01",2,true,0,1,true,false,1);
    check_preset("SUPE01",1,false,525,0);
    check_preset("RSPP01",0,true,525,1);
    check_preset("RZTE01",1,false,525,0);
    check_preset("RZTJ01",0,false,525,0);
    check_preset("R64E01",1,true,525,0);
    check_preset("SC8P01",2,true,0,1);
    check_preset("RZDP01",2,true,0,1);
    check_preset("RZTP02",2,true,0,1);
    check_preset("RSPP01",2,true,0,1,true);
    puts("OK: synthetic boots, 525/625 lines, field rates, both interrupts, XFB, unchanged play record and controls");
    constexpr auto pal = "PAL60 (EuRGB60)", prog = "Progressive scan";
    Options o;
    assert(o.wii_pal60 && o.wii_progressive);
    check_boot("RSPP01", o, 1, 1);
    check_boot("RSPE01", o, 0, 1);
    check_boot("RSPJ01", o, 0, 1);
    check_boot("RZDP01", o, 1, 1);
    check_boot("R64P01", o, 1, 1);
    check_boot("R64P01", o, 1, 1, true);
    check_boot("R64P02", o, 1, 1);
    check_boot("R64E01", o, 0, 1);
    check_boot("R64K01", o, 0, 1);
    check_boot("R64J01", o, 0, 1);
    check_boot("SC8P01", o, 1, 1);
    check_boot("SC8E01", o, 0, 1);
    check_boot("SC8E01", o, 0, 1, true);
    Began began{.wii_region = 'P', .pal60 = 1, .progressive = 1, .wii_init = 0};
    Menu m(o, true, true, false, false, began);
    screens(m);
    assert(row(m, pal) >= 0 && row(m, prog) >= 0 && !restart(m));
    const char *boot = "Video at boot";
    assert(row(m, boot) >= 0 && !o.wii_init);
    toggle(m, boot, controls::RIGHT);
    assert(restart(m) && o.wii_init == 1);
    toggle(m, boot, controls::RIGHT);
    assert(restart(m) && o.wii_init == 2);
    o.save("mode.txt");
    Options saved;
    assert(saved.load("mode.txt") && saved.wii_init == 2);
    remove("mode.txt");
    toggle(m, boot, controls::RIGHT);
    assert(!restart(m) && !o.wii_init);
    toggle(m, prog, controls::LEFT);
    assert(restart(m) && !o.wii_progressive && o.wii_pal60);
    check_boot("RSPP01", o, 1, 0);
    toggle(m, pal, controls::A);
    assert(restart(m) && !o.wii_progressive && !o.wii_pal60);
    check_boot("RSPP01", o, 0, 0);
    check_boot("RSPP01", o, 1, 1, true);
    check_boot("RSPE01", o, 0, 1, true);
    o.save("video-test.txt");
    Options reloaded;
    assert(reloaded.load("video-test.txt") && !reloaded.wii_pal60 && !reloaded.wii_progressive);
    remove("video-test.txt");
    toggle(m, prog, controls::RIGHT);
    check_boot("RSPP01", o, 0, 1);
    toggle(m, pal, controls::RIGHT);
    assert(!restart(m));
    m.alike = true;
    assert(row(m, pal) < 0 && row(m, prog) < 0);
    Menu us(o, true, false, false, false, {.wii_region = 'E'});
    screens(us);
    assert(row(us, pal) < 0 && row(us, prog) >= 0);
    Menu uk(o, true, false, false, false, {.wii_region = 'P'});
    screens(uk);
    assert(row(uk, pal) >= 0 && row(uk, prog) >= 0);
    Menu gc(o, false, false, false, false, began), cafe(o, true, false, false, true, began);
    for (Menu *other : {&gc, &cafe}) {
        screens(*other);
        assert(row(*other, pal) < 0 && row(*other, prog) < 0);
    }
    puts("OK: Wii video preferences, boot, menu, persistence, regions, shared play, GC and Wii U");
}
