# Problems

## It says...

| Message | What it is |
|---|---|
| *There isn't enough memory here. Open the homebrew menu over a game...* | Cachalote was opened from the album. Hold **R** while you open any game, until the Homebrew menu appears |
| *No games were found* | They go in `/cachalote/games`, or add their folder with **−** |
| *Wii discs are encrypted...*, *What the Wii's shop sold is encrypted...* | It needs [the Wii's key](Keys.md#1-the-wiis-common-key), or the game as an `.rvz` |
| *The common key given doesn't open this disc* | [Keys](Keys.md#what-each-message-means) |
| *GCZ images aren't read* | Make it an `.rvz` with Dolphin |
| *This image's compression isn't read: only Zstandard is* | The `.rvz` was made with another one: convert it again, with Zstandard |
| *The image isn't whole*, *is damaged* | The copy was cut, or a part of it is missing: copy it again |
| *The game stopped by itself: its program went on where there's none* | A fault of Cachalote's. `/cachalote/log.txt` says where: [tell of it](#telling-of-a-problem) |
| *Made frames can show graphical glitches* | It's *Frames in between*: what can't be known isn't, now and then |

## It happens that...

**The buttons do nothing, or the game asks for another controller.** A Wii game wants its remote in one way, and doesn't say so to the program: **+ and −**, *Controls*, and [the one it asks
for](Wii-Remote.md). It's kept for that game.

**The pointer isn't where I touch, or moves by itself.** *Motion, pointer*: leave on only the way you use. *Moving points* needs the middle set now and then: the right stick, pressed.

**It goes slowly.** [Speed](Speed-and-response.md) has it all. In this order: the *Picture filter* to None, the *Resolution* down, *Frames in between* off. *Show clocks and load*, in *General*, says who can't keep up. If it's the processor, and
not the graphics chip, none of those helps: *Leave pictures out when late* does something. Cachalote never changes the console's clocks.

**It stops for an instant the first time something appears.** The effect is being made. It's kept: the second time it doesn't.

**An effect is missing for a moment.** The same: *Wait for new effects* shows it whole, and stops instead.

**The Joy-Con is taken for a mouse, or the other way around.** It's one only on its side on the table, and moving. *A mouse points* turns it off.

**The consoles don't find each other.** [The list of what to look at](Multiplayer.md#if-the-consoles-dont-find-each-other), and [the Advances' own](GBA-with-Toronja-Loader.md#if-it-doesnt-connect).

**The game froze.** + and −, held, leave it. If that doesn't either: HOME, and close the game the Homebrew menu was opened over.

**The icon in the HOME menu doesn't start the game.** `cachalote.nro` was moved, or the game's name was changed: take the icon out and make it again.

## Telling of a problem

In [the project's *Issues*](https://github.com/Olmectron/cachalote/issues), one for each problem: the game and its region, what you were doing, whether it happens again, and `/cachalote/log.txt` (a Wii U game's is `/cachalote/wiiu/log.txt`), copied **before** opening another game (`log-1.txt` and
`log-2.txt` are the two times before). There are no keys in it, but there are the names of your files. Don't send the game.
