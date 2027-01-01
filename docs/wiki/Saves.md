# Saves: where they are, how to keep them, how to move them

A game saves here as on its own console, in its own menus: a GameCube game on a memory card, a Wii one in the console's storage, a Wii U one in its account. There are no saved states: **+ and −**, held, leave a
game at once, and what it hadn't saved is lost.

They're kept as **Dolphin** and **Cemu** keep them, in folders of the same names with the same files. To take one from there to here, or back, copy it: there's nothing to convert.

## Where

| On the card, in `/cachalote` | | In the PC's program |
|---|---|---|
| `GC/USA/Card A/`, `GC/EUR/Card A/`, `GC/JAP/Card A/` | GameCube: a `.gci` file for each save, by the region of the disc | Dolphin's `GC` folder, the same |
| `Wii/title/00010000/<game>/data/` | Wii: what each game keeps. `<game>` is its four letters written in hexadecimal | Dolphin's `Wii` folder, the same |
| `wiiu/mlc01/usr/save/00050000/<game>/user/` | Wii U: `80000001` is the player's, `common` is for all | Cemu's `mlc01` folder, the same |
| `saves/gba/` | What a [Game Boy Advance](GBA-on-the-screen.md)'s cartridge saves, `.sav` | |
| `saves/<game>/` | What isn't a save: a Wii game's own settings of its console and its messages (`wii.nand`), and the game's effects (`.bin`), which are made again if they aren't there | |

A disc from Korea goes with Japan's.

**The memory card** a GameCube game finds is made as it starts, from that folder: its own saves first, and those of other games while there's plenty of room, for the ones that look at them. So it's
never full of others', and each save stays a file of its own.

## From Dolphin or Cemu to here

| | On the PC | To the card |
|---|---|---|
| GameCube | In Dolphin, with *GCI Folder* as the memory card (it's the usual one): *User folder*, `GC` | `/cachalote/GC` |
| | With a whole card (`.raw`): *Tools, Memory Card Manager*, choose the save, *Export*, as `.gci` | `/cachalote/GC/<region>/Card A` |
| Wii | *User folder*, `Wii`, `title`, `00010000`; or right button on the game, *Open Wii Save Folder* | The same place in `/cachalote/Wii` |
| | A `data.bin`, from a Wii's SD card: *Tools, Import Wii Save* in Dolphin first | |
| Wii U | Right button on the game in Cemu, *Save directory* | The same place in `/cachalote/wiiu/mlc01` |
| Nintendo 64 | `.eep`, `.sra` or `.fla`, as most programs have them | `/cachalote/N64`, with the name of the game's file |

The whole `GC`, `Wii` or `mlc01/usr/save` folder can go at once: here each game takes its own.

**Back to the PC**, the same the other way round. Do it with the game closed on both sides.

**From a real console:** what makes a `.gci` of a memory card, or the folders of a Wii U (as SaveMii does), makes what goes here. A Wii's `data.bin` goes through Dolphin, as above.

## Those of an earlier version

They were `saves/<game>/card-a.raw`, `wii.nand` and `wiiu/saves`. The first time a game starts, its own go to the new folders by themselves. The old file stays beside, with `.old` at the end of its
name: when you've seen that all is there, it can be deleted. An earlier version of the program doesn't know the new folders: to go back to one, take the `.old` off.

## Keep them safe

- **Copy `/cachalote/GC`, `/cachalote/Wii`, `/cachalote/N64`, `/cachalote/wiiu/mlc01/usr/save` and `/cachalote/saves` to a PC now and then.** Cards for these consoles wear out, and this is all that can't be made again
- Leave the game with **+ and −**, or by its own menu, before you turn the console off. What it saved goes to the card at once, and is written so that a cut leaves it as it was or as it should be; but a
  game that says *don't turn off the power* means it here too
- A save that's deleted in a GameCube game stays in its folder, with `.deleted` at the end of its name. Take that off and it's back
- Taking the program away, or putting another version in its place, touches none of this

## Move them

**To another console, or from a Switch to a Switch 2:** copy those folders to the same place on the other card. They're the same on both.

**To another region's disc of the same game:** they don't go. It's another game to the console, and it was so then.

**Between two of your cards:** the file that's copied takes the place of the one there. To know which is newer, look at the files' dates.

**When several play in one game** ([Together](Multiplayer.md)), it goes on from what the room's console has saved, and it's there that it's saved again. The others' own saves aren't touched.

## If a game says...

| It says | What to do |
|---|---|
| That there's no memory card, or no room | See that the SD card has room, and `/cachalote/log.txt` |
| That the card or the save is damaged | Put your copy back. Without one, take that save out of its folder: the others aren't touched |
| Nothing, but the save you brought isn't there | Is it of the same region as the disc? A `.gci`'s name begins with its maker and its game's four letters: they have to be the disc's |

> [!TIP]
> Before trying something you're not sure of, a changed game above all, copy its save with another name to another folder. That's your way back.
