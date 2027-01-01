# What works, and how fast

Cachalote is young: expect faults. If a game doesn't do what it should, [Problems](Problems.md) says what to look at and how to tell of it.

## What it plays

| | Switch | Switch 2 |
|---|---|---|
| GameCube and Wii discs, titles of the Wii's shop | Yes | Yes, experimental |
| Wii U games | In the making | In the making, experimental |
| Nintendo 64 cartridges | Yes, experimental | Yes, experimental |

Also games of several discs, discs with several games or a menu of their own, and games already changed, with other levels or a translation.

## How fast: Switch

With the system's own clocks, and nothing changed. Full speed is 60 pictures a second for most games, and there's room left when the work takes less than 16.6 ms. A European disc may go at 50, its own speed.

**In the hands** (processor at 1020 MHz, graphics at 307, memory at 1331), at 2x:

| | Pictures a second |
|---|---|
| Nearly all of the GameCube and the Wii | 60 |
| A race of thirty | 60; 55 for some seconds at the start |
| The heaviest on the Wii: fights among many effects, a skating park | 56 to 60 |
| An opening film drawn by the game itself | 52 to 57 while its busiest scenes last |
| Four players' fields | 60 |
| Four Game Boy Advances beside a game | 60; 56 to 59 at its busiest |
| The Wii's shop | 60; a match of frogs, 56 to 58 |

What goes slower: some seconds while a level loads. There are [sizes in between](Picture.md#how-large-its-drawn), each a bit more or less for the graphics chip.

**In its dock**, at 2x: 60 in the same games. At 3x a race takes the graphics chip 14 to 15.5 ms, and a fight 10 to 11; at 4x the race doesn't fit without *Dynamic resolution*.

**A Nintendo 64 game** goes at its own speed at 2x, with the processor working 2 to 10 ms of each 16.6.

**A Wii U game**, in the dock, at its own size, with the clocks of the hands:

| | Pictures a second |
|---|---|
| An adventure that draws 30 | 30 |
| Three that draw 60: platforms, making levels, drawing with the pen | 59 to 60; 55 while a map loads |
| A heavier one, all of wool | 54 to 59 |

What's new stops the picture for a moment the first time.

## How fast: Switch 2

In its dock, at 2x: GameCube and Wii games go at 60 pictures a second with 1 to 8 ms of work, where a Switch needs 3 to 15. The graphics chip hardly works: often less than
1 ms. What's below 60 is levels while they load, and effects seen for the first time, which stop the picture for longer than on a Switch.

With four players and an Advance for each: 56 to 60.

## What isn't there

- saved states
- in Nintendo 64 games: cheats, texture packs, the 64DD
- in Wii U games: cheats, texture packs, filters, other sizes and frames in between
- the Wii's network and its channels, SD cards in a Wii game, guitars, the Balance Board
- the Japanese letters of the console's own memory: a program that writes with them shows none
- the few programs that read single points of the picture, or use sound programs of their own (all but three families)
- `.gcz` images
- Wii U: what's bought apart from a game, and the network ([more](Wii-U.md#what-isnt-there))
