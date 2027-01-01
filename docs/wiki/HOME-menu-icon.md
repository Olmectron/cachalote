# An icon in the HOME menu

**Switch only.** A game can be started from the HOME menu, without the Homebrew menu, and with all of the console's memory.

## Making one

1. In the list, **X** on the game, *General*, **Icon in the HOME menu**.
2. Choose a picture. **X** changes the name and **Y** fills the icon with the picture.
3. **A** installs it. The same place takes it out.

It takes two keys of your own console, from `/switch/prod.keys`, which **Lockpick_RCM** makes: [Keys](Keys.md#3-the-switchs-keys). They're read at that moment and go nowhere else.

## The pictures

- The game's own: a disc's, a Wii channel's at several moments, a save's, a Wii U's icon
- The last one you saw of the game
- Its name, on a card
- **Yours**: PNG, JPEG or BMP files in `/cachalote/icons`. One named as the game's file goes first
- With the console on the internet, its covers, from [GameTDB](https://www.gametdb.com). They're only asked for while you look, and all that's sent is the game's code of six letters. A Nintendo 64 game's are [Libretro's](https://github.com/libretro-thumbnails), and what's sent is the name of its file

## Good to know

- The icon starts Cachalote with that file. If `cachalote.nro` is moved, it doesn't work any more; if the game is, it's looked for by its name
- When the game is left, the console goes back to the HOME menu
- The game, its saves and its settings are the ones on the card: taking the icon out touches none of them
- To [play together](Multiplayer.md#one-game-on-several-consoles) by local wireless, start the game in the same way on all the consoles, from its icon or from the Homebrew menu
