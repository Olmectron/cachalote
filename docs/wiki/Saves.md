# Saves: where they are, how to keep them, how to move them

A game saves here as on its own console, in its own menus: a GameCube game on a memory card, a Wii one in the console's storage, a Wii U one in its account. There are no saved states: **+ and −**, held, leave a
game at once, and what it hadn't saved is lost.

## Where

Each game has a folder of its own, with what the disc calls itself: six letters and numbers, that say the region too.

| On the card | |
|---|---|
| `/cachalote/saves/<game>/card-a.raw`, `card-b.raw` | A GameCube game's two memory cards, of 251 blocks each. It's there from the first time, already formatted, and only that game's: none fills another one's |
| `/cachalote/saves/<game>/wii.nand` | A Wii game's storage: its saves, and the messages and Miis it kept there |
| `/cachalote/saves/gba/` | What a [Game Boy Advance](GBA-on-the-screen.md)'s cartridge saves |
| `/cachalote/wiiu/saves/` | The Wii U games', each in its folder, and `shared`, what they keep for one another |

The `.bin` files beside them are the game's effects: a copy can do without them, for they're made again. The game's options are in `/cachalote/settings`.

## Keep them safe

- **Copy `/cachalote/saves` and `/cachalote/wiiu/saves` to a PC now and then.** Cards for these consoles wear out, and this is all that can't be made again
- Leave the game with **+ and −**, or by its own menu, before you turn the console off. What it saved goes to the card at once, and is written so that a cut leaves it as it was or as it should be; but a
  game that says *don't turn off the power* means it here too
- Taking the program away, or putting another version in its place, touches none of this

## Move them

**To another console, or from a Switch to a Switch 2:** copy those folders to the same place on the other card. They're the same on both.

**To another region's disc of the same game:** they don't go. It's another game to the console, and it was so then.

**Between two of your cards:** the folder that's copied takes the place of the one there. To know which is newer, look at the files' dates.

**When several play in one game** ([Together](Multiplayer.md)), it goes on from what the room's console has saved, and it's there that it's saved again. The others' own saves aren't touched.

**From a real console, or from Dolphin:** not yet. A memory card here has the serial number of its own console, as any had, and a program doesn't take one with another's; and a Wii game's storage has a form of its own.

## If a game says...

| It says | What to do |
|---|---|
| That there's no memory card, or no room | It's rare: each game has a card to itself. See that the SD card has room, and `/cachalote/log.txt` |
| That the card or the save is damaged | Put your copy back. Without one, let the game format it: only that game's is lost |
| That the save is another console's | It was brought from elsewhere: see above |

> [!TIP]
> Before trying something you're not sure of, a changed game above all, copy its folder in `saves` with another name beside it. That's your way back.
