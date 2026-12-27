# Settings

Each game has its own. **X** in the list, **Y** in the game's window, or **+ and − together** while it plays: all of it can be changed there and seen at once, but for what says otherwise. Under
the options is what the chosen one does; the right stick moves that text when it's long.

They're kept in `/cachalote/settings`, a file for each game.

## General

| | |
|---|---|
| Show FPS | How many pictures a second. Many games draw 30 and that's all of them; if the game itself goes slower than it should, its speed is beside |
| Show resolution, Show clocks and load | Under it: the size it's drawn at, and how busy the processor, the graphics chip and the memory are |
| Icon in the HOME menu | [Switch only](HOME-menu-icon.md) |
| Use these for every game | This game's options are those of every game that has none of its own |
| Restore default options | As it was. Saves aren't touched |

## Graphics

| | | What it costs the graphics chip |
|---|---|---|
| **Resolution (handheld)**, **(docked)** | 1x to 4x of the console's 640x480, one for each. *Auto* is 1x in the hands and 2x in the dock | The most of all. On a Switch: 1x or 2x in the hands, 2x or 3x in the dock |
| **Dynamic resolution** | When the chip can't keep up, scenes are drawn smaller, down to 75% or 50%, and the game keeps its speed | Nothing |
| **Picture filter** | A television's tube, scanlines, a portable's screen, a sharper picture... [below](#filters) | From half a millisecond to 12, of the 16.7 there are |
| **Frames in between** | For games that draw 30: another one is made between each two. Smoother, seen a little later, and some made ones have glitches | As much as the game's own |
| **Anisotropic filter** | Floors and roads stay sharp further away | 1 ms |

## Screens

| | |
|---|---|
| **Picture shape** | A Wii game is told that its television is 16:9, or 4:3 if you choose so: it counts from the next start. A GameCube game is 4:3; **16:9, more at the sides** draws its scenes wider, and the score and the menus keep their form (what only the sides would show may appear late); **stretched** is for games with a wide picture of their own, chosen in them |
| **Around the picture** | A picture of yours, from `/cachalote/pictures` (PNG, JPEG, BMP). If it has a hole, or a large rectangle of one colour, the game goes there; if not, it's seen at the sides |
| **Screen layout** and the rest | With [Game Boy Advances](GBA-on-the-screen.md#where-the-screens-go) or [a Wii U game](Wii-U.md#the-two-screens) |

## Controls, Buttons, Motion

[Controls](Controls.md) tells of the three.

## Multiplayer

| | |
|---|---|
| **Share screens** | [Toronja Link](Toronja-Link.md): off, by the Wi-Fi network, or by local wireless |
| **Game Boy Advances** | How [those of other consoles](GBA-with-Toronja-Loader.md) come |

To play with others in one game: [**X, Together**](Multiplayer.md#one-game-on-several-consoles), in the game's window.

## Advanced options

| | |
|---|---|
| **Leave pictures out when late** | When the console can't keep up, a picture isn't drawn now and then, and the game doesn't slow down |
| **Wait for new effects** | An effect takes a moment to be made the first time it's seen. Off, the game goes on and it's missing for that moment; on, the game stops until it's there |
| **Exact colors** | Colours are rounded at each step, as the console's chip does, and not only where it could be seen. Much more work. It counts from the next start |

## Filters

Twelve come with the program: smooth edges, CRT television, scanlines, portable's LCD, dot matrix, in the sun, in the shade, old TV cable, glow, painting, toy bricks, sharper.

On a Switch, for a whole screen: 12 ms the smooth edges, 7 to 9 the glow, in the sun and the painting, 4 to 5 the old cable, the sharper one and the tube, and less the others. The menu warns about those that
take long, and in a game it says how much the chosen one takes. **If a game slows down, the first thing to look at is its filter.**

More can be put in `/cachalote/filters` (`.glsl`); Toronja Loader's folder is looked in too.

## The program's own

**Y** in the list: the view, looking for games again, other folders, **Make or change Miis** (the Switch's own editor: the Wii's games find them), nine themes, and your own colours.
