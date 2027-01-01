// The console's controllers, whichever they are, as what each player holds.
#pragma once
#include "../src/front/host.h"
#include "../src/input/controls.h"

namespace pads {
void start();
void sensors(bool on);  // the controllers' and the console's motion
void update();          // all are read now
void stop();
controls::Hand hand(u32 player, const controls::Settings &s, controls::Kind is);  // is: what it is for the program
bool here(u32 player);  // that player has a controller
u32 sides(u32 player, const controls::Settings &s, controls::Kind is);  // which of their two Joy-Cons is the program's controller: 1 the left one, 2 the right one, 3 both
u32 anybody();          // the buttons any of them holds, and the sticks as buttons: for lists
bool touched(int &x, int &y);  // the screen, of 1280x720
bool leaving();         // + and - held together, by one of them
// Which player does, or `nobody` if none, and what they hold. cafe: a Wii U's program
#ifdef DESKTOP
void played(bool on);  // the keys are the game's controller; or what the menus call them
#endif
Holder who(const controls::Settings &s, bool wii, bool cafe, int nobody);
u32 holding(const Holder &h, const controls::Settings &s, controls::Kind is);  // what that one holds
void arrange();         // the system's own screen, which says who is which player
// Toronja Link's, if it's there
extern bool (*linked)(controls::Hand &h);
// Where the game's picture is on the screen, of 1280x720: its left, its top, and its size
extern int place[4];
}  // namespace pads
