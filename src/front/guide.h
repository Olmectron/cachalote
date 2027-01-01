// What + and - show first over a game: the controller it believes a player has, drawn, with what that player presses for each of its buttons and how each
// of its movements is made, as their settings are now. What they press lights up. Either of the two by itself goes on to the settings (settings.h).
#pragma once
#include "../input/options.h"
#include "canvas.h"
#include "host.h"

struct Guide {
    enum Asked { STAY, BACK, SETTINGS };
    Guide(const Options &o, bool wii, bool cafe, const Holder &h, const std::string &game, bool cartridge = false);
    Asked keys(const Input &in);    // sixty times a second
    const u32 *picture(u32 held);   // 1280x720, as it is now; held: what the player holds, as the controls have it
    controls::Kind kind() const { return is; }
    bool same = false;              // the last picture is as the one before

private:
    struct Token { enum { WORD, BUTTON, STICK } what; std::string word; u32 bits = 0; };  // of how something's done; STICK: its directions, as buttons
    struct Move { int picture; std::string name; std::vector<Token> how; int x = 0, y = 0; };
    // way: up, down, left and right of a cross; px, py: where its picture has it
    struct Card { std::string key; u32 bits = 0, action = 0, way[4]{}; int x, y, w, h, side; float px, py, r; };
    const controls::Settings &s;
    const Holder holder;
    controls::Kind is;
    bool cafe;
    std::string game;
    std::vector<Card> cards;
    std::vector<Move> moves;
    std::vector<u32> still, px;     // what doesn't move, and all of it
    int time = 0;
    u32 was_held = ~0u, was_lit = ~0u;  // + or - are down, by themselves; what the last picture shows as held
    float ox = 640, oy = 0, scale = 1;
    void lay(), draw();
    void line(ui::Canvas &c, const Card &k, float kx, u32 colour) const;
    int glyph(ui::Canvas *c, int x, int y, u32 bit) const;  // the player's own button, from x on and y its middle: how wide it is
    int stick(ui::Canvas *c, int x, int y, u32 ways) const;
    int buttons(ui::Canvas *c, int x, int y, const Card &k) const;
    void flow(ui::Canvas &c, const Move &m, int x, int y, int w) const;
    u32 theirs(u32 bits) const;     // of the buttons something has, those there are on what they hold
    std::vector<Token> pressed(u32 action) const;
    void ways();
};
// Until it's closed. True: on to the settings. False with `ends`: the program must end
bool show_guide(const FrontHost &host, const Options &o, bool wii, bool cafe, const std::string &game, const std::function<void(const u32 *)> &show, bool &ends, bool cartridge = false);
