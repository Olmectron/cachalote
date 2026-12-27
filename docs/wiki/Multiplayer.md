# Multiplayer

| | Consoles | Which games |
|---|---|---|
| [Several players at one console](#several-players-at-one-console) | 1 | Any with more than one player |
| [One game on several consoles](#one-game-on-several-consoles) | 2 to 4 | Any with more than one player, GameCube or Wii |
| [A game's own LAN mode](#a-games-own-lan-mode) | 2 to 4 | The few GameCube ones that have it |
| [With Game Boy Advances](#with-game-boy-advances) | 1 to 5 | GameCube ones that use them |
| [Toronja Link](Toronja-Link.md) | 2 | Any: the second console is a screen and a controller |

There is no online play, and no server: the consoles are near each other, or on the same network.

## Several players at one console

Connect the controllers as for any game of the Switch. A player's number here is the console's: *Controls*, **Who is which player** opens its screen to put them in order. Up to four,
each with the [kind of controller](Controls.md) the game asks for: a single Joy-Con sideways is enough for many.

What isn't connected isn't there for the game, but for the first player's.

## One game on several consoles

**Together.** Each player has their console, with the whole game on its own screen, and the game believes that all are at one. It needn't know anything of it: any game for two to four
players is one for this.

### What all of them need

1. **The same game**: the same disc, in the same version and region. The file can be of another kind.
2. **The same version of Cachalote.**
3. The same **Connection**, chosen in the room's window.

### Step by step

1. Everybody: choose the game, and in its window **X, Together**.
2. *Connection*, the same on all:
   - **Console to console (LDN)**: up close, with no router. The Homebrew menu has to be open over the **same Switch game** on every console (or the game started from
     its [icon in the HOME menu](HOME-menu-icon.md) on every one)
   - **By the network**: all in the same router
3. *Players on this console*: how many of the four controllers are held here, if more than one.
4. One of them: **Make a room**. The others see it in the same window: **Go to** it.
5. Whoever made it: **Start the game**. All begin at once.

### While you play

- The game goes on from what **the room's console has saved**. The others get a copy, in `saves/<game>/others`; their own isn't touched
- The kind and the buttons of each player's controller are those of their own console, from its player 1 on
- **+ and −** on any console stops the game for all
- If one leaves, the rest go on. If the one who made the room does, each goes on alone
- *Delay* (the room's console chooses): the others' buttons take some hundredths of a second to arrive. **The same for all** makes everybody's wait as long, which is the fair one
  for a fight; with **Only the others'** yours are at once

All the consoles run all of the game, so all go at the pace of the slowest. If it isn't smooth by the network, try from console to console, or with a cable.

## A game's own LAN mode

A few GameCube games could join several consoles with a network adapter, one television each. Each console here has its own copy of the game and its own saves: in *Together*, **The game:
Each its own (network adapter)**, a room as above, and then, in the game, its LAN mode.

## With Game Boy Advances

Some GameCube games use a Game Boy Advance as a controller with a screen:

- [All on one console's screen](GBA-on-the-screen.md), up to four
- [Each in its player's hands](GBA-with-Toronja-Loader.md), on other consoles with Toronja Loader

## If the consoles don't find each other

| Look at | |
|---|---|
| *Connection* | The same on all |
| The version | The same `cachalote.nro` on all |
| Console to console | The Homebrew menu over the same Switch game on all, or all from the game's icon. Flight mode off |
| By the network | All in the same router, and not in its guest network; some routers keep their devices apart |
| "another game" | The room is another game's, or another version or region of it |
| Toronja Link | It uses the console's local wireless too: one of the two by the network |

> Both ways have been tried between programs on a PC, and **not yet between two consoles**.
