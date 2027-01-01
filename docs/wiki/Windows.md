# On Windows

The same program for a PC: GameCube, Wii and Nintendo 64 games, translated to the computer's own code before they start. Experimental: expect faults.

## What it needs

- Windows 10 or 11, 64 bits
- A processor with AVX2 (Intel's since 2013, AMD's since 2015) and a graphics card with OpenGL 4.3, with its maker's driver

## The first game

1. Put `cachalote.exe` in a folder of its own, one of yours: saves, settings and what's kept of each game go beside it.
2. Put your games in the `games` folder, beside it: `.rvz`, `.iso`, `.gcm`, `.ciso`, `.wbfs` or `.wad`. Or choose with **−** any other folder of any drive.
3. Open it and choose a game. A game's file can be dropped on the program, too.

F11, or Alt and Enter, is the whole screen. Escape, in a game, shows its controls, drawn, with the keys that are each button; Enter there opens its [settings](Settings.md), and Escape goes back
to the game. Held for a second and a half, it goes back to the list. On a controller, + and − together do the same.

## The controls

A controller made for Windows works as it's connected, up to four of them, with its vibration. The first one, the keyboard and the mouse are the first player's.

| Button | Key | Button | Key |
|---|---|---|---|
| A | X | The stick | The arrows |
| B | Z | The other stick | I, J, K, L |
| X | C | The cross | T, F, G, H |
| Y | S | + | Enter |
| ZL (a GameCube's L) | Q | − | Backspace |
| ZR (a GameCube's R) | W | Pressing the sticks | V, B |
| R (a GameCube's Z) | D | Shaking the remote | Space |
| L | E | | |

In a Nintendo 64 game, Z is Q or W, and its C buttons are the other stick.

`keys.txt`, beside the program, changes them. In the list and the settings, keys are what they're called there: A or Enter, B or Escape, X, Y, + and −.

**The mouse points** in the Wii's games: its left button is the remote's A and the right one its B. Left still for three seconds, it lets a stick point.

**The microphone**, for the games that listen to one, is the one Windows has chosen. It's open only while a game listens, and *Microphone: None*, in Controls, leaves it closed.

## What you already have

The folders are those of the console's card, so what's in one goes to the other: `GC`, `Wii`, `saves`, `settings`, `Load`, `GameSettings`. Saves are
[Dolphin's own files](From-Dolphin-or-Cemu.md).

## What it doesn't have

Wii U games, frames in between, Game Boy Advances, playing with other consoles, Toronja Link, updates by itself, places on the network (a network drive that has a letter in Windows is one more drive) and icons for the HOME menu.
