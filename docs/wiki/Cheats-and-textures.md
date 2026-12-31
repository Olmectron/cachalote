# Cheats, patches and other textures

What's made for **Dolphin** is used here as it is, in folders of the same names: its files of cheats and patches, and its packs of textures. For GameCube and Wii games.

A game is named here by what its disc calls itself, six letters and numbers: a file `GAMEID.ini` below is `GABE01.ini` for the one of that name. It's the name of its folder in `/cachalote/saves`, and Dolphin shows it in its list.

## Cheats and patches

| On the card, in `/cachalote` | |
|---|---|
| `GameSettings/GAMEID.ini` | Dolphin's own file of the game: its `[OnFrame]` patches, `[ActionReplay]` and `[Gecko]` codes, and which are on. With three letters, for all the game's editions, as there |
| `codes/GAMEID.txt` | A list of Gecko codes, as sites give them: a name, its lines, an empty one |
| `codes/GAMEID.gct` | The same as a Wii takes it. It has no names in it, so it's one cheat with all of them |

Each one is a line in the game's settings, in **Cheats**, and is put on and off there, also while you play. What the text under it says is whose it is and what its maker wrote about it.

- **Cheats**, the first line, is for all of them at once
- One that says *Can't be* has something that isn't done here, or is badly written, and says which
- They're translated with the rest of the game, not looked at while it plays: a patch of the game's code costs nothing
- When you play [together](Multiplayer.md#one-game-on-several-consoles) none is done: all the consoles have to do the same
- They change the game's memory, and a bad one can hang it, or spoil what it saves next. [Keep your save](Saves.md#keep-them-safe) before trying one

**Action Replay codes as its box has them**, scrambled in three groups with dashes, aren't read: add the code in Dolphin, which writes it the other way, and take its file.

### Make one

**Cheats, Search the memory**, while you play, finds where the game keeps a number:

1. Choose the **Kind of number** (what it's likely to be is said there), write the **Value** you see, as the lives you have, and **Search for it**
2. Back in the game, make it change. Open it again and say what it is now, or only that it has gone up, or down
3. When a few are left, they're there with what they have. **A** writes another number, **X** holds it, whatever the game does, and **Y** makes a cheat of it, in the game's own file, for always

If you don't know the number, as in a bar of energy, begin with **Search without knowing it** and go on with *it has gone up*, *it has gone down* and *it's the same*.

## Other textures

A pack goes in `/cachalote/Load/Textures/GAMEID`, or in a folder with only the first three letters, for all the game's editions. Its files can be in folders inside. Then, in the game's settings, **Graphics, Texture pack**.

- PNG, and DDS in BC1, BC2, BC3, BC7 or with no compression. **DDS is better here**: it takes a quarter of the memory or less, and is ready sooner
- They're read while you play. The first time each one is seen, the game's own is there for a moment
- A console has much less memory than a PC. What's four times the game's own, or a little more, goes well; packs made for 4K are better made smaller
- Files with `_arb` in their name are used as the rest

### Make a pack

**Advanced options, Save the game's textures** writes each one that's seen to `/cachalote/Dump/Textures/GAMEID`, a PNG with the name the pack has to give it. Change it as you like, larger too, and put it in `Load` with that name. Put the
option off when you have them: writing them takes time.
