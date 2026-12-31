# Wii U games: the screens, the controllers, amiibo and Toronja Link

> [!NOTE]
> Wii U games are the youngest part of Cachalote: expect faults. On a Switch one that draws 60 pictures a second may not reach them everywhere; the Switch 2 has more to
> spare.

Put your own dumps in the card's `cachalote/games`: `.wua`, a folder with `code`, `content` and `meta`, or `.wux` and `.wud` with [their keys](Keys.md). A game's **update** is used when it's
in the same `.wua`: [how to put them together](Files-and-folders.md#a-wii-u-game-with-its-update).

Each game has its own settings: **Y** in its window before it starts, or **+** and **−** together while you play, and then **+** again: first come [your controls, drawn](Controls.md#what-am-i-to-press). They're
kept in `cachalote/settings`, and the game waits while they're open.

## The two screens

A Wii U shows one picture on the television and another on the GamePad. Here they share one screen, and you choose how:

| Layout | |
|---|---|
| TV only, GamePad only | One of them, whole |
| Side by side, Stacked | Both, at the same size |
| Large TV | The GamePad's, small, beside it |
| Overlay | The GamePad's over a corner of the television's. There's a smaller one |

- **L3** and **R3** pressed together go to the next one. Held for a moment, the two pictures change places
- Touch the GamePad's picture and you touch its screen
- No touch screen at hand? Hold **L3**: the right stick moves a finger over the GamePad's picture, and **ZR** touches. L3 pressed and let go alone is the game's own

All of these buttons can be others, in *Screens* and *Buttons*.

**A screen that isn't shown isn't drawn**, so with *TV only* a game that hardly keeps up has more to spare. When both are shown and the graphics chip can't draw them in time, the smaller picture is
drawn every second time, or less, and the larger one keeps its speed. It does so by itself, and stops when there's time for both.

## The controllers

In *Controls* you say what the game believes each player has. Whatever they really hold plays it: Joy-Cons, one or two, a Pro Controller, or the console itself.

| The game sees | Good for |
|---|---|
| **Wii U GamePad** | Every game. There's one: if another player takes it, the first has it no more |
| **Wii U Pro Controller** | Games with several players, and those that prefer it. To a game that doesn't know it, it's a Classic Controller |
| **Wii Remote + Nunchuk**, pointing, or sideways | Games that ask for Wii Remotes: many of those for two to five players |
| **Classic Controller Pro** | Games from the Wii's time |

As it comes, the first player has the GamePad and the others Pro Controllers. A game for Wii Remotes says so on its screen: then give them to the players in *Controls*.

A Wii Remote points by the right stick, by touching the television's picture, or by a mouse; *Motion, pointer* has moving it too. A single Joy-Con is held sideways, or upright
for whoever has a remote that points.

*Buttons* has a list for each kind, to change any of them. The GamePad and the remotes feel how you move your controller, and yours [vibrates](Sound-and-vibration.md#vibration) when theirs does.

**The GamePad's microphone** is one of yours: a USB one, a headset's, or the console's own. For a game that only wants to be blown at, a button does it: *Buttons*, GamePad. [The microphone](Sound-and-vibration.md#the-microphone).

## Amiibo

**The Switch reads them itself**: no other console is needed, and nothing has to be chosen. When a game looks for an amiibo, the reader turns on and a note says so. Hold the figure to
it:

| | Where |
|---|---|
| Joy-Con | The right one's stick |
| Pro Controller | Its middle, over the logo |
| Another console with [Toronja Link](Toronja-Link.md), if there's one | The same places, there |

It goes off when the game stops looking. What the game reads and **writes** is the figure itself, as on a Wii U: hold it still until the game says it's done. No keys and no
other files are needed: it's the Switch that reads it. Files with copies of figures aren't read.

A figure without an owner is registered in the console's own amiibo screen, which opens when the game asks for it.

If nothing happens: flight mode turns the reader off, and the left Joy-Con has none.

## Another console as the GamePad

With **Toronja Link** on another Switch, that one can be the GamePad, in its player's hands, while this one is on the television. *Multiplayer > Share screens*:

- **Wi-Fi network**: both on the same one
- **Local wireless**: from console to console, with no router

Open Toronja Link there, and it finds this one. Then:

- it shows the GamePad's picture. *On Toronja Link*, in *Screens*, sends the television's instead, or both; there, L3 and R3 change it too
- its touch screen is the GamePad's, and its buttons, its sticks and how it's moved are those of the player *Toronja Link's controls* says: the first, as it comes
- it hears the GamePad's sound when that's the picture it has, and the television's otherwise
- its reader takes amiibo for the game
- here, *Here, with Toronja Link* is the layout while it's connected: as it comes, the television's picture alone

Pictures arrive some moments later than here, more by a busy network: for quick games, look at the television.

## What isn't there

Downloaded content of games, the network, the camera, the sound of the Wii Remotes' own speakers, and Miis' faces without the pieces from your own
console ([The Wii U](../wiiu.md)).
