# Settings

Each game has its own. **X** in the list, **Y** in the game's window, or **+ and − together** while it plays, and then **+**: all of it can be changed there and seen at once, but for what says otherwise. Under
the options is what the chosen one does; the right stick moves that text when it's long.

They're kept in `/cachalote/settings`, a file for each game. A Wii U game has fewer: its *Screens* and *Controls* are [its own](Wii-U.md), and it has no *Graphics* and no *Cheats*, and in *Advanced options* only the vertical sync.

Over a game, **+ and −** together show first [your controls](Controls.md#what-am-i-to-press), and either of the two goes on to the settings, which open where you left them. **+ and −** together, or B, close both.

## General

| | |
|---|---|
| Show FPS | How many pictures a second. Many games draw 30 and that's all of them; if the game itself goes slower than it should, its speed is beside |
| Show resolution, Show clocks and load | Under it: the size it's drawn at, and how busy the processor, the graphics chip and the memory are |
| **Volume** | 100% is the game's own, and some are low beside a Switch's. 150, 200 and 300% make them louder without breaking what already was. [More](Sound-and-vibration.md#volume) |
| **Language** | The one the game finds its console in. *Auto* is this console's: [Language](#language) |
| Icon in the HOME menu | [Switch only](HOME-menu-icon.md) |
| Use these for every game | This game's options are those of every game that has none of its own. Wii U games have theirs apart |
| Restore default options | As it was. Saves aren't touched |

Some options only count from the game's next start, because that's when it looks at them. Change one while you play and **Start it again** appears under the sections, at the left: press **A**
twice there and the game starts from the beginning with it. What you haven't saved in the game is lost. While you [play together](Multiplayer.md#one-game-on-several-consoles) it isn't there.

### Language

A game asks its console for the language as it starts, and speaks that one. Here it's told your console's own, so with nothing to choose most games are in it. When that game's console couldn't be put
in yours, it's told the nearest one, and if there's none, English:

| Sold in | GameCube | Wii | Wii U |
|---|---|---|---|
| America | English | English, French, Spanish | English, French, Spanish, Portuguese |
| Europe | English, French, German, Italian, Spanish, Dutch | the same | the same, Portuguese, Russian |
| Japan | Japanese | Japanese | Japanese |
| Korea | | Korean | |

- The Spanish of Spain and of Latin America are one for these consoles, and so are the French of France and of Canada, and the Portuguese of Portugal and of Brazil. Which of the two a game has
  depends on where it was sold.
- To have another in one game, choose it in **Language**. Where there's only one there's nothing to choose, and the option isn't there.
- A game that hasn't got the language it's told decides by itself: nearly always English.
- Some games never ask, and have a menu of their own for it. They're put in another there.
- When you play together, all of them are told the one of whoever made the room.

## Graphics

What each one does, seen from nearer: [The picture](Picture.md).

| | | What it costs the graphics chip |
|---|---|---|
| **Resolution (handheld)**, **(docked)** | 1x to 4x of the console's 640x480, with [some in between](Picture.md#how-large-its-drawn), one for each. *Auto* is 1.5x in the hands and 2x in the dock | The most of all. On a Switch: 1.5x or 2x in the hands, 2x to 3x in the dock |
| **Dynamic resolution** | When the chip can't keep up, scenes are drawn smaller, down to 75% or 50%, and the game keeps its speed | Nothing |
| **Picture filter** | A television's tube, scanlines, a portable's screen, a sharper picture... [All of them](Picture.md#filters) | From half a millisecond to 12, of the 16.7 there are |
| **Frames in between** (experimental) | *Off*, *To 60* or *Up to 120*: [pictures made between the game's own](Frames-in-between.md), and in place of the ones it loses. Smoother, seen a little later, and some made ones have glitches | As much as the game's own, for each |
| **50 Hz games at 60** | In European games: one that only shows 50 pictures a second makes 60. [When, and when not](Frames-in-between.md#european-games-of-50) | A fifth more work for all |
| **Anisotropic filter** | Floors and roads stay sharp further away | 1 ms |
| **Texture pack** | Others in place of the game's textures, larger ones as a rule: [how](Cheats-and-textures.md#other-textures) | Little; memory, and reading them |

## Screens

| | |
|---|---|
| **Picture shape** | A Wii game is told that its television is 16:9, or 4:3 if you choose so: it counts from the game's next start. A GameCube game is 4:3; **16:9, more at the sides** draws its scenes wider, and the score and the menus keep their form (what only the sides would show may appear late); **stretched** is for games with a wide picture of their own, chosen in them |
| **Around the picture** | A picture of yours, from `/cachalote/pictures` (PNG, JPEG, BMP). If it has a hole, or a large rectangle of one colour, the game goes there; if not, it's seen at the sides |
| **Dynamic resolution** | In a Wii U game, which is drawn at the size it asks for: smaller when the chip can't keep up, down to 75% or 50%. The others have it in *Graphics* |
| **Screen layout** and the rest | With [Game Boy Advances](GBA-on-the-screen.md#where-the-screens-go) or [a Wii U game](Wii-U.md#the-two-screens) |

## Controls, Buttons, Motion

[Controls](Controls.md) tells of the three, and [The Wii Remote](Wii-Remote.md) of pointing and moving.

Three more are in *Controls*, with a page of their own, [Sound, vibration and the microphone](Sound-and-vibration.md):

| | |
|---|---|
| **Sound of the Wii Remotes** | *Heard and felt*, *Heard*, *Felt* or *Off*: what a remote's speaker plays, with the game's sound, in the hand, or both |
| **Vibration** | Controllers vibrate when the game's do |
| **Microphone** | *Auto*, *A USB one*, *The headset's*, *The console's own* or *None*, for the games that listen |

## Cheats

Those there are for the game, one by one, and a search of its memory to make another: [Cheats, patches and other textures](Cheats-and-textures.md).

## Multiplayer

| | |
|---|---|
| **Share screens** | [Toronja Link](Toronja-Link.md): off, by the Wi-Fi network, or by local wireless |
| **Game Boy Advances** | How [those of other consoles](GBA-with-Toronja-Loader.md) come |

To play with others in one game: [**X, Together**](Multiplayer.md#one-game-on-several-consoles), in the game's window.

## Advanced options

| | |
|---|---|
| **Vertical sync** | On: each picture gets its turn on the screen, and the game keeps in step with it. Off: the screen shows the last one there is, without waiting for turns. The answer to the buttons can be a little quicker, and the motion less even. *Frames in between* needs it on. For Wii U games too |
| **Save the game's textures** | For who [makes a pack](Cheats-and-textures.md#make-a-pack): each one that's seen goes to the card |
| **Leave pictures out when late** | When the console can't keep up, a picture isn't drawn now and then, and the game doesn't slow down |
| **Wait for new effects** | An effect takes a moment to be made the first time it's seen. Off, the game goes on and it's missing for that moment; on, the game stops until it's there |
| **Exact colors** | Colours are rounded at each step, as the console's chip does, and not only where it could be seen. Much more work. It counts from the game's next start |
| **Keep its log** | For when something's wrong and the game goes on: what the program has done until then stays on the card, [to be shared](Logs.md) |

## Filters

Twelve come with the program, and more can be added: [each one, and what it takes](Picture.md#filters). **If a game slows down, the first thing to look at is its filter.**

## The program's own

**Y** in the list: the view, looking for games again, other folders, **Make or change Miis**, nine themes, and your own colours: [the list, and how it looks](The-list.md). Also newer versions of the program, in [*Updates*](Updates.md), and [*Logs*](Logs.md), to share what went wrong.
