#include "deck.h"

#include <algorithm>
#include <cmath>

#include "../src/gx/gx.h"
#include "../src/gx/render.h"
#include "../src/input/feel.h"
#include "gb.h"
#include "gfx.h"

namespace n64 {

bool Deck::start(Rom &&rom, const std::string &saves) {
    m.host.sound = [this](const s16 *p, u32 n, u32 rate) { if (s.host.sound) s.host.sound(p, n, rate); };
    m.host.pad = [this](int port, n64::Pad &to) {
        ::Pad p;
        if (s.host.pad) s.host.pad(port, p);
        if (!(to.connected = p.connected)) return;
        static constexpr std::pair<u16, u16> same[] = {{::Pad::A, n64::Pad::A}, {::Pad::B, n64::Pad::B}, {::Pad::START, n64::Pad::START}, {::Pad::UP, n64::Pad::UP}, {::Pad::DOWN, n64::Pad::DOWN}, {::Pad::LEFT, n64::Pad::LEFT},
            {::Pad::RIGHT, n64::Pad::RIGHT}, {::Pad::L, n64::Pad::Z}, {::Pad::R, n64::Pad::R}, {::Pad::Z, n64::Pad::L}, {::Pad::X, n64::Pad::C_RIGHT}, {::Pad::Y, n64::Pad::C_LEFT}};
        for (auto [from, k] : same) if (p.buttons & from) to.buttons |= k;
        const auto lean = [](u8 v) { return std::clamp((int)std::lround((v - 128) * 0.82f), -82, 82); };  // (its stick goes less far than the other's)
        to.x = lean(p.x), to.y = lean(p.y);
        static constexpr u16 yellow[4] = {n64::Pad::C_UP, n64::Pad::C_DOWN, n64::Pad::C_LEFT, n64::Pad::C_RIGHT};
        for (u32 k = 0; k < 4; k++) if (p.c >> k & 1) to.buttons |= yellow[k];
        if (p.cx > 176) to.buttons |= n64::Pad::C_RIGHT;
        if (p.cx < 80) to.buttons |= n64::Pad::C_LEFT;
        if (p.cy > 176) to.buttons |= n64::Pad::C_UP;
        if (p.cy < 80) to.buttons |= n64::Pad::C_DOWN;
    };
    m.host.rumble = [this](int port, bool on) {
        if (static u32 told; on && !(told >> port & 1)) told |= 1 << port, LOG("[pak] %d: its motor is used\n", port + 1);
        if (!s.host.feel) return;
        Feel f;
        if (on) f.motor(1);
        s.host.feel(port, f);
    };
    m.host.present = [this](const Frame &f) {
        s.frames++;
        Picture p;
        if (s.gx->render) { s.gx->render->brighter = f.status >> 3 & 1, s.gx->render->margin = 24; const Gfx::Shown o = m.gfx->shown(f); p = {o.addr, o.stride, o.width, o.height, o.on}; }
        if (s.host.present) s.host.present(p);
    };
    m.host.later = [this](std::function<void()> f) { s.keeper.post(std::move(f)); };
    m.host.saves = saves;
    if (!m.start(std::move(rom))) return false;
    if (s.gx->render) m.gfx->attach(s);
    return true;
}
Deck::~Deck() { m.write_saves(true); }
void Deck::plug(u32 k, Pak pak, const std::string &game, const std::string &save, const std::string &before) {
    auto &is = plugged[k];
    if (is.pak == pak && is.game == game && is.save == save) return;
    is = {pak, game, save};
    std::unique_ptr<GbCart> g;
    if (pak == Pak::TRANSFER && !game.empty()) {
        m.write_saves(true), s.keeper.finish();  // (it may be the same save)
        g = std::make_unique<GbCart>();
        if (std::string why; !GbCart::load(game, save, *g, why)) LOG("[pak] %u: %s\n", k + 1, why.c_str()), g = nullptr;
        else LOG("[pak] %u: %s, %u KB, a save of %u\n", k + 1, g->name().c_str(), (u32)g->rom.size() >> 10, (u32)g->ram.size()), g->before = before.empty() ? "" : before + save.substr(save.rfind('/'));
    }
    m.plug(k, pak, std::move(g));
}
void Deck::field() {
    m.run_field();
    if (m.lost || m.quit) s.quit = true;
}

}  // namespace n64
