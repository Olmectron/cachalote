# Nintendo 64 games: the controller, the paks, a Game Boy's game in a Transfer Pak

> [!NOTE]
> Nintendo 64 games are new in Cachalote: expect faults.

Put your own dumps in the card's `cachalote/games`: `.z64`, `.v64` or `.n64`, as they are or in a `.zip`. No key is needed. They're in the same list as the rest, each with
[the last picture you saw of it](The-list.md), and have the same menu: **+** and **−** together.

*Resolution*, *16:9, more at the sides*, [*Frames in between*](Frames-in-between.md) and the filters are the same as in a GameCube's game.

## The controller

| Nintendo 64 | Yours | A single Joy-Con |
|---|---|---|
| Control Stick | Left stick | Its stick |
| A, B | A, B | A, B |
| Z | **ZL** or **ZR** | L |
| L, R | L, R | Pressing the stick, R |
| Start | + | + |
| C buttons | **Right stick**; X is C up, and Y is C left | X and Y |
| Control Pad | The directional buttons | |

Any of them can be another, in *Buttons*.

## The paks

Each controller has a pak, in *Controls*:

| Its pak | |
|---|---|
| **Rumble and Controller Pak** | What everybody has unless told otherwise: the motor and the memory at once, each for the games that look for it |
| **Rumble Pak**, **Controller Pak** | One of them alone, for a game that is confused by both |
| **Transfer Pak** | A Game Boy's game, for those that read it |
| **Nothing** | |

Some games only look at their start: change it before, or leave the game and start it again.

## A Game Boy's game in a Transfer Pak

Choose *Transfer Pak*, and then *Its Game Boy game*. There are up to three places to take it from:

- **Toronja Loader**: if it's on this same card, the Game Boy games of its list, each with its saves
- **Folders**: any `.gb` or `.gbc`, or in a `.zip`. It begins in `cachalote/transfer`, and you can go to any other folder
- **Another console**: the games another console lends, by local wireless or by the network. It needs there a Toronja Loader that lends them

Then its save: the ones that are found for that game, another file, or a new one.

> [!IMPORTANT]
> Games may **change** the save: some take things out of it. Each time you play, before it's touched, there's a copy of it as it was in `cachalote/transfer/before`.

With a save from another console, what changes goes back to it. If the game was played there meanwhile, yours doesn't take its place: it's left beside it, with another name.

## Saves

In `cachalote/N64`, with the name of the game's file: `.eep`, `.sra` or `.fla`, as most programs have them, and `.mp1` to `.mp4` for each player's Controller Pak, which are
`.mpk` files with another ending.

## What isn't there

- Cheats, texture packs and other languages
- The 64DD and its disks, and what few games used: a microphone, a fishing rod, a keyboard
