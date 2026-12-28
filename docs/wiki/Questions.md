# Questions

## Before starting

**Is it an emulator?** In part. The game's program isn't followed instruction by instruction: it's translated whole, before it starts, to the console's own, and that is what runs. What was around the processor in those
consoles, the graphics chip, the sound, the discs, the controllers, is done by Cachalote. [How](../design.md).

**Where are the games?** Yours, from your discs: there are none here, and nobody will tell you here where to download any. A Wii with the Homebrew Channel makes an image of a GameCube's or a Wii's disc with CleanRip, and a Wii U of
its own with [wudump](Keys.md#2-the-wii-us-keys).

**What does it need?** A Switch with Atmosphère, or [a Switch 2 with kaiHEN](Switch-2.md), its Homebrew menu, and room on the card: a GameCube's disc is 1.5 GB, a Wii's 4.7, and a few 8.5; as `.rvz`, often much less.

**Does it need a PC, or internet?** No. A PC is only for what has to be cut in parts, or made into another kind of file. The internet, if there is, is asked for covers when you make [an icon](HOME-menu-icon.md), and for nothing else.

**Does my game work?** Probably, if it's of the GameCube or the Wii: all those tried start and are played. It isn't a promise: [what has been tried](What-works.md). A game that isn't there can be tried with nothing to lose.

**Is it the same as Toronja Loader?** A sister: that one plays [3DS, DS](https://github.com/Olmectron/toronja-loader) and Game Boy games. They can be on the same card, and work together for the [Game Boy Advances](GBA-with-Toronja-Loader.md).

## Playing

**Which language do games speak?** The console they find says English. A game that has its own menu for it can be put in any that it has. One that only asks the console is in English for now.

**Can I save anywhere?** No, there are no saved states: the game's own [saves](Saves.md), as on its console.

**Can I bring my saves from Dolphin, or from my Wii?** [Not yet](Saves.md#move-them).

**Cheats, texture packs?** No. A game already changed, with other levels or a translation, is an image like any other.

**Can I play online?** No. With consoles near you, or in the same house: [Multiplayer](Multiplayer.md).

**Which resolution do I choose?** In the hands, 1x or 2x. In the dock, 2x or 3x. If a game gets slow, one down, or *Dynamic resolution*. [The picture](Picture.md), [Speed](Speed-and-response.md).

**Do I have to raise the clocks?** No. All the speeds here are with the system's own. Cachalote never changes them.

**Does it use a USB drive?** No, only the card.

**Why does it stop a moment now and then, at first?** An effect that's seen for the first time is being made. It's kept: the second time you go by it's there. *Wait for new effects* chooses between that stop and a moment without the effect.

## Files

**Which kind of file is the best?** `.rvz` for the GameCube and the Wii: the smallest, with no key. `.wua` for the Wii U. [All of them](Files-and-folders.md#what-it-opens).

**My card is FAT32 and the game is larger than 4 GB.** [It's cut in parts](Files-and-folders.md#files-of-more-than-4-gb), and the list shows one game.

**What do I copy to not lose anything?** `/cachalote/saves` and `/cachalote/wiiu/saves`. The settings too, if you've set buttons: `/cachalote/settings`.

**How is it updated?** Put the new `cachalote.nro` in the place of the old one. Games, saves and settings stay.

**How is it taken away?** Delete `/switch/cachalote` and, if you don't want your saves, `/cachalote`. Icons in the HOME menu are taken out where they were put: from each game's settings, before that.

## Something's wrong

**The buttons do nothing.** The game wants its remote in another way: [In a minute](Wii-Remote.md#in-a-minute).

**It says there isn't enough memory.** It was opened from the album. [Hold R while a game opens](Get-started.md#3-play).

**The rest**, by what it says or by what happens: [Problems](Problems.md).
