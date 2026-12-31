# Get started

> [!IMPORTANT]
> Use dumps of games you own, made by you. No game, key or console file is part of this project.

## 1. The program

Copy the zip's `switch` folder to the root of the card: the program ends up in `/switch/cachalote/cachalote.nro`. There's one zip for the Switch, which needs **Atmosphère**, and another for the
Switch 2, which needs [**kaiHEN**](Switch-2.md). Beside it there are two small programs: [Toronja Link](Toronja-Link.md), which shows a game on another console, and
[Toronja Transfer](Files-and-folders.md#sending-them-by-the-network), which takes files from a PC by the network.

## 2. Your games

Copy them to **`/cachalote/games/`**, or to folders inside it: with the card in the PC, or [by the network](Files-and-folders.md#sending-them-by-the-network). What to have, if you can choose:

| Console | The best | Others |
|---|---|---|
| GameCube | `.rvz` | `.iso`, `.gcm`, `.ciso` |
| Wii | `.rvz` | `.wbfs`, `.iso`, `.ciso`: with a [key](Keys.md), if they're encrypted |
| The Wii's shop | `.wad` | It nearly always needs the Wii's key |
| Wii U | `.wua`, or the game's folder | `.wux`, `.wud`: with their [keys](Keys.md) |

They can also stay where they are, on a **USB drive**, a PC or a NAS: [played from there](USB-and-network.md). If you have them in Dolphin or Cemu already, with their saves: [what goes where](From-Dolphin-or-Cemu.md).

An `.rvz` is made from the others by Dolphin (*Convert file*, with Zstandard as it comes). Larger than 4 GB on a FAT32 card: [in parts](Files-and-folders.md#files-of-more-than-4-gb).

## 3. Play

Open the Homebrew menu **with full memory**: hold R while you open any game, until the menu appears. From the album there isn't enough. Start Cachalote.

| In the list | |
|---|---|
| A | The game's window; A again starts it |
| X | Its settings |
| Y | The program's own: how the list looks, its colours, Miis |
| − | Other folders of the card |
| A stick, pressed | The next view: list, grid, small pictures, one in the middle, details |
| + | Leave |

In a game's window, X is [**Together**](Multiplayer.md#one-game-on-several-consoles), with other consoles. Everything can be touched too.

The first time a game shows something, its effect is made, a moment later than it should be seen; it's kept, and the next time it's there. The same for all the games' pictures in the list.

## 4. In the game

- **+ and −, together**: the game stops, and [the controller it sees](Controls.md#what-am-i-to-press) is drawn, with what you press for each of its buttons
- **+** or **−** there: the game's settings open over it. Everything can be changed there and seen at once
- **+ and −, held** for a second and a half: leave the game. The list comes back
- With a single Joy-Con, SL, SR and its + or −

**The controller.** A GameCube game has a GameCube controller. A Wii game doesn't say which way it wants its remote, so it begins with a Wii Remote and a Nunchuk. If it asks for
something else, change it in *Controls*, once: it's kept for that game. [Which one, and all the buttons](Controls.md).

**Saves** are the game's own, made in its menus: they're files like Dolphin's and Cemu's, in `/cachalote`. There are no saved states. [How to keep them safe](Saves.md).

## Next

- [Controls](Controls.md), and [several players](Multiplayer.md)
- [The picture](Picture.md): sharper, 16:9, filters, [smoother](Frames-in-between.md); and [every other option](Settings.md)
- [Sound, vibration and the microphone](Sound-and-vibration.md)
- [The list](The-list.md): its views, its colours, more folders
- [Questions](Questions.md), and [Problems](Problems.md): what each message means
