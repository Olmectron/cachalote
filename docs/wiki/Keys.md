# Keys: which files, where, and what for

Most games need none. A key is needed when the image of a disc is still **encrypted**, as it is on the disc, and to make an icon in the HOME menu.

> [!IMPORTANT]
> There isn't any key in Cachalote, and it can't get one: they come from **your own consoles**. They are read when they're needed and go nowhere else: they
> aren't copied, sent, or written to the log. Don't share yours.

## Does my game need one?

| Your file | Console | Needs |
|---|---|---|
| `.iso`, `.gcm`, `.ciso`, `.rvz` | GameCube | Nothing |
| `.rvz`, `.wia` | Wii | Nothing: they're kept without the encryption |
| `.nkit.iso`, or any other kept in clear | Wii | Nothing |
| `.iso`, `.ciso`, `.wbfs` | Wii | The [Wii's common key](#1-the-wiis-common-key) |
| `.wad` | What the Wii's shop sold | The same one, unless it's kept in clear |
| `.wua`, or a folder with `code`, `content` and `meta` | Wii U | Nothing: they're decrypted already |
| `.wux`, `.wud` | Wii U | The [disc's own key and the Wii U's common key](#2-the-wii-us-keys): both |
| `.dol`, `.elf` | GameCube, Wii | Nothing |
| Any of them, for its icon in the Switch's HOME menu | | [`prod.keys`](#3-the-switchs-keys), of the Switch |

## All the files that are read

All of them are on the Switch's card.

| File | What's in it | What for |
|---|---|---|
| `/cachalote/common.key` ([or another name](#names-and-folders-that-work-too)) | The **Wii's** common key: 16 bytes, or 32 digits | Encrypted Wii discs, and what its shop sold (`.wad`, WiiWare and Virtual Console) |
| `<image's name>.key`, beside the image | That disc's key: 16 bytes, or a text with 32 digits | That Wii U disc |
| `common.key`, beside the image | The **Wii U's** common key: 16 bytes, or 32 digits | The Wii U discs in that folder |
| `/cachalote/wiiu-keys.txt` | Text, a key in each line: the Wii U's common key and those of any number of discs | Every Wii U disc |
| `/cachalote/keys.txt` | The same, with the name Cemu gives it | Every Wii U disc |
| `/switch/prod.keys` | The Switch's own keys. Only two lines are used: `header_key` and `key_area_key_application_00` | Making an icon in the HOME menu |

Only one way of giving a key is needed. For the Wii U all those there are get tried, in that order, and which is which doesn't have to be said: the right one is known
because it opens the disc.

> [!WARNING]
> Two files are called `common.key` and they aren't the same one. In `/cachalote` it's the **Wii's**; beside a `.wud` or `.wux`, the **Wii U's**.

## 1. The Wii's common key

One for all the discs, and for the shop's titles. It goes in the card's folder `cachalote`, beside `games`:

```
/cachalote/common.key
/cachalote/games/...
```

It's a file with its 16 bytes, or a text with their 32 digits. The `common-key.bin` that ShowMiiWads and other programs for `.wad` files have is that file: it works as
it is, with its own name.

### Names and folders that work too

- **Names:** `common.key`, `common-key.bin`, or any other with *common* and *key* in it (also when Windows hides that it's called `common.key.bin`). `ckey.bin`,
  `key.bin`, `keys.txt`. The copies of a console's keys too, whole: `otp.bin` and BootMii's `keys.bin`
- **Folders:** `/cachalote`, `/cachalote/keys`, `/cachalote/games`, the card's own folder, `/switch`, `/switch/cachalote`, and the one the game is in

If there are several files, all of them are tried: the right one is known because it opens the game.

**Where it comes from:** a Wii of yours with the Homebrew Channel. Either of these programs copies the console's keys to its card:

| Program | What it leaves | Where the common key is in it |
|---|---|---|
| [xyzzy](https://gamebrew.org/wiki/Xyzzy_Wii) | `/xyzzy/<console>/otp.bin`, and `keys.txt` with each key written | `otp.bin`: 16 bytes from 0x14 |
| [BootMii](https://wiibrew.org/wiki/BootMii), when it makes a copy of the console's memory | `keys.bin` | 16 bytes from 0x114 (it's the same table, after 256 bytes of text) |

Any of those files can be copied to `/cachalote` as it is. To have the key alone, on a PC, with PowerShell open in the folder that has `otp.bin`:

```powershell
$b = [IO.File]::ReadAllBytes("$PWD\otp.bin"); [IO.File]::WriteAllBytes("$PWD\common.key", [byte[]]$b[0x14..0x23])
```

With BootMii's `keys.bin`:

```powershell
$b = [IO.File]::ReadAllBytes("$PWD\keys.bin"); [IO.File]::WriteAllBytes("$PWD\common.key", [byte[]]$b[0x114..0x123])
```

**Without it:** make an `.rvz` of the disc with Dolphin (*Convert file*). It needs no key here, and takes less of the card. For a `.wad` there's no such way: it needs the key.

Discs sold in Korea may be made with another common key, the Korean one. It goes in a file of its own, `korean.key` (or `kor-key.bin`), beside the other.

## 2. The Wii U's keys

Two are needed for each disc: **its own**, different for each game, region and revision, and the **common** one, the same for all.

### If you made the image from your disc

| Program, on your Wii U | What it leaves |
|---|---|
| [wudump](https://github.com/FIX94/wudump) | A folder `wudump` on the card or the USB drive, with the `.wud`, its `game.key` and the `common.key` |
| [WUDD](https://github.com/wiiu-env/wudd) | `/wudump/<disc>/`, with a `.wud` or a `.wux`, and the game's key |
| [Dumpling](https://github.com/dumpling-app/dumpling) | The game's files, decrypted already. **It needs no key** |

The simplest is to copy that folder as it is into `/cachalote/games`:

```
/cachalote/games/my game/game.wud
/cachalote/games/my game/game.key
/cachalote/games/my game/common.key
```

If the image has another name, its key has to have it too: `my game.wux` with `my game.key`.

- On a FAT32 card both programs cut the image into parts, and they have to be joined first. On the PC, for a `.wux`: `copy /b game.wux.part01 + game.wux.part02 game.wux`, with all there are
- A `.wud` always takes 23.3 GB: it needs a card in exFAT. A `.wux` is the same without what's repeated, and much smaller

### If you have several, or you use Cemu

All of them in one file, `/cachalote/wiiu-keys.txt`: one in each line, 32 digits, with the common key among them. The order doesn't matter, what comes after the digits is
ignored, and so are the lines that don't begin with a key:

```
00112233445566778899aabbccddeeff   # the common one (this isn't it: it's an example)
ffeeddccbbaa99887766554433221100   # one game
```

It's the form of the `keys.txt` that [Cemu](https://cemu.info) has in its folder. That file works as it is, in `/cachalote`, with either of the two names.

### The common key alone

`wudump` leaves it as `common.key`. It's also in a copy of the console's OTP, `otp.bin`: 16 bytes from 0xE0 ([the table](https://wiiubrew.org/wiki/Hardware/OTP)). To add it to the list:

```powershell
$b = [IO.File]::ReadAllBytes("$PWD\otp.bin"); ($b[0xE0..0xEF] | ForEach-Object { $_.ToString("x2") }) -join "" | Add-Content "$PWD\wiiu-keys.txt"
```

That one is of a **Wii U**: a Wii's `otp.bin` is shorter and doesn't have it.

### Without them

A game that Cemu opens can be made a `.wua` there. It has everything decrypted, and needs no key here.

## 3. The Switch's keys

Only for an icon in the HOME menu: no game needs them. `/switch/prod.keys` is made by **Lockpick_RCM**, started from the Switch's own boot menu (hekate, *Payloads*). It
leaves the file in that place, and there's nothing to move.

If it's there for another program, it's the same one.

## What each message means

| It says | It's that |
|---|---|
| *Wii discs are encrypted: a 16-byte file with your console's common key is needed* | There's no `/cachalote/common.key`, nor [any other that works](#names-and-folders-that-work-too), or it's neither the 16 bytes nor a text with their 32 digits |
| *What the Wii's shop sold is encrypted...* | The same file, for a `.wad` |
| *The common key given doesn't open this disc*, *this one* | The file has another key: the Wii U's, for example, or the disc is a Korean one |
| *Wii U discs are encrypted: this one's own key is needed* | No key there opens this disc. The one of another region or revision of the same game doesn't |
| *The Wii U's common key is needed too* | The disc's is right, and the common one is missing |
| *This image isn't whole* | It isn't about keys: the copy was cut, or it's only one of its parts |
| *The console's own keys aren't in the card's switch/prod.keys* | For the icon: the file is missing, or it lacks one of the two lines |

A game that couldn't be opened is tried again the next time the program starts: once the file is there, there's nothing else to do.
