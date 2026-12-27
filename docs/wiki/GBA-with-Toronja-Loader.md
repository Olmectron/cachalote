# Game Boy Advances on other consoles, with Toronja Loader

The GameCube's game on one console, on the television, and a Game Boy Advance in each player's hands, on theirs: up to four, as with the real cables.

- **Cachalote** runs the GameCube's game
- **[Toronja Loader](https://github.com/Olmectron/toronja-loader)** is the Game Boy Advance, on each of the other consoles

To have them all on one screen, with no other console: [on the screen](GBA-on-the-screen.md).

> [!NOTE]
> It needs a Toronja Loader that plays Game Boy Advance games. Its releases up to 0.3.1 don't: it comes with the next one.

## What you need

| Console | Program | Files |
|---|---|---|
| One, with the television | Cachalote | The GameCube's game |
| One for each Advance | Toronja Loader | None for most games. For a few, the Advance's own game (`.gba`) |

## Step by step

**1. In Cachalote**, with the game running, **+ and − together**:

- *Controls*, the player who'll have the Advance: **Game Boy Advance, another console**
- *Multiplayer*, **Game Boy Advances**: how they come, **Local wireless (LDN)** or **Local network**

**2. In Toronja Loader**, on each of the other consoles:

- **With no cartridge**, which is what most games want: in the list, **Y** Settings, *Games list*, **Wait for the link cable**
- **With an Advance's game** that is linked to the GameCube's: start it, and choose its link option, as with the real cable

**3. In the GameCube's game**, go where it asks for the Advance. It sends its program, which begins on the other console's screen, and that console's buttons play it.

## How they meet

Both sides need **the same way**:

| | In Cachalote | In Toronja Loader |
|---|---|---|
| **Local wireless (LDN)** | *Multiplayer, Game Boy Advances* | The menu (+ and −), *Multiplayer, Local play* |
| **Local network** | The same row | The same row |

- By **local wireless**, with no router, the Homebrew menu has to be open over the **same Switch game** on every console
- By the **network**, all in the same router. It's the way when [Toronja Link](Toronja-Link.md) is using the local wireless
- An Advance with no cartridge goes by itself to the port that asks for one. If it doesn't: in Toronja Loader, *Multiplayer*, **Look for rooms**, where it's called **GameCube**
- One player for each console
- If it's cut, it goes back in by itself when the consoles see each other again
- The cartridge's file goes by itself, once, to the console with the GameCube's game, if it hasn't got it. It isn't written on its card

Some players can have theirs built in and others on another console, at the same time.

## If it doesn't connect

| Look at | |
|---|---|
| The versions | Update both programs together: the Advance's side has to be of the same time in both |
| The way | The same in both, local wireless or network |
| The port | In Cachalote, *Controls*: that player has to be **Game Boy Advance, another console** |
| The game | It has to be asking for one: many only look for it at one moment |

> Tried by the network between a Switch and Toronja Loader on a PC, a quarter of an hour. **Not yet** between two consoles, by local wireless, nor with a game that wants a cartridge.
