#include "../src/front/settings.h"
#include <cassert>
#include <cstdio>
#include "../src/input/tempo.h"
#include "../switch/pace.h"

const bool k_gba = false;
void log_line(const char *, ...) {}

static int row(Menu &m, const char *name) {
    const auto &r = m.screen().rows;
    for (unsigned i = 0; i < r.size(); ++i) if (r[i].label == name) return (int)i;
    return -1;
}
static void toggle(Menu &m, const char *name, u32 button) {
    int i = row(m, name);
    assert(i >= 0);
    auto where=m.place(); where.item=i; where.in_rows=true; m.go(where);
    Input in;
    in.next(button, {});
    assert(m.keys(in) == Menu::STAY);
}
static void test_fast(bool wii, bool cartridge) {
    using namespace controls;
    Options o;
    Menu m(o,wii,true,false,false,{.cartridge=cartridge});
    const auto &sections=m.screen().sections;
    for(unsigned i=0;i<sections.size();i++) if(sections[i]=="Advanced options") { m.go({(int)i,0,true}); break; }
    assert(row(m,"Fast forward")>=0 && row(m,"Speed")==-1);
    m.go({m.place().section,row(m,"Fast forward"),true});
    const auto &screen=m.screen();
    assert(screen.rows[screen.item].submenu && screen.rows[screen.item].value.empty());
    assert(screen.about.front().text.find("Press A to open fast forward settings. Press B to return here.")!=std::string::npos);
    toggle(m,"Fast forward",A);
    assert(m.screen().rows.size()==5);
    assert(o.ff_percent()==200 && !o.ff_key && !o.ff_toggle);
    for(unsigned i=0;i<8;i++){
        assert(o.ff_percent()==150+50*((i+1)%8));
        toggle(m,"Speed",RIGHT);
    }
    toggle(m,"Speed",RIGHT);
    toggle(m,"Mode",RIGHT);
    assert(!o.ff_skip && !o.ff_audio);
    toggle(m,"Audio",RIGHT);
    toggle(m,"Frame skip",RIGHT);
    toggle(m,"Hotkey",A);
    Input in;
    for(u32 bits : {0u, (u32)L3, (u32)(L3|R3),0u}) {in.next(bits,{}); m.keys(in);}
    assert(o.ff_key==(L3|R3));
    o.save("ff.txt");
    Options check;
    assert(check.load("ff.txt") && check.ff_key==o.ff_key && check.ff_toggle && check.ff_percent()==250 && check.ff_skip && check.ff_audio==2);
    remove("ff.txt");
    toggle(m,"Hotkey",X);
    assert(!o.ff_key);
    toggle(m,"Audio",RIGHT);
    assert(o.ff_audio==1);
    toggle(m,"Audio",RIGHT);
    assert(o.ff_audio==0);
    toggle(m,"Audio",B);
    assert(row(m,"Fast forward")==m.place().item && row(m,"Speed")==-1);
    auto old=fopen("old.txt","w"); assert(old); fputs("fast.mute = 1\n",old); fclose(old);
    Options legacy; assert(legacy.load("old.txt") && legacy.ff_audio==1); remove("old.txt");
    FastForward ff;
    for(bool latch:{true,false}) {
        for(u32 i=1;i<4;i++) {
            u32 key=L3|R3; ff.sample(i,key,L3|R3,latch);
            assert(key==(L3|R3) && !ff.active && !ff.down);
        }
        u32 b=L3|R3; ff.sample(0,b,L3|R3,latch);
        assert(ff.active && !b);
        for(u32 i=1;i<4;i++) {
            u32 empty=0; ff.sample(i,empty,L3|R3,latch);
            assert(ff.active && ff.down);
        }
        ff={};
    }
    puts("OK: Fast forward submenu, 3 audio modes, legacy mute and P1-P4 isolation");
    auto press=[&](u32 v,bool toggle=true){ff.sample(0,v,L3|R3,toggle);return v;};
    assert(press(L3|R3|A)==A && ff.active);
    for(int i=0;i<100;i++) assert(!press(L3|R3) && ff.active);
    assert(!press(L3) && !press(0) && ff.active);
    assert(!press(L3|R3) && !ff.active);
    press(0);
    assert(!press(L3|R3,false) && ff.active);
    assert(!press(0,false) && !ff.active);
    assert(!can_be_held(PLUS|MINUS));
    puts("OK: 8 target speeds, hotkey capture, clear, hold, toggle, release, save/load");
}

int main() {
    test_fast(false, false);
    test_fast(true, false);
    test_fast(false, true);
    Options o;
    Menu cafe(o, true, true, false, true);
    cafe.go({int(cafe.screen().sections.size()) - 1, 0, true});
    assert(row(cafe, "Fast forward") == -1);

    Tempo tempo;
    for (unsigned rate : {32000u, 48000u}) {
        for (float speed : {1.5f, 2.f, 5.f}) {
            tempo.reset();
            std::vector<Tempo::Sample> audio(rate * 2);
            for (unsigned i = 0; i < rate; ++i) {
                audio[i*2] = int(i % 97) * 100 - 4800;
                audio[i*2+1] = -audio[i*2];
            }
            unsigned total = 0;
            tempo.feed(audio.data(), rate, rate, speed, [&](const auto *out, unsigned frames, unsigned hz) {
                assert(hz == rate);
                for (unsigned i = 0; i < frames; ++i) assert(out[2*i] == -out[2*i+1]);
                total += frames;
            });
            assert(std::abs(total * speed - rate) < 3000);
        }
    }
    Pace pace(60000000);
    for (u64 now = 1000000; now <= 100000000; now += 1000000) {
        pace.screen(now);
        pace.next(u32(now / 1000000), now);
    }
    pace.restart_timing();
    assert(pace.next(101, 101000000) == 0);
    puts("OK: stereo tempo, timing reset and platform menus");
}
