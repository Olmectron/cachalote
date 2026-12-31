# Games on a USB drive or on the network

Games don't have to be on the card. They're played from a drive plugged into the console, or from a computer, a NAS or a server on your network, without copying anything. They're only read: saves, settings and pictures
go on being on the card, and a game that was on the card and now is on a drive finds its save.

- [A drive on USB](#a-drive-on-usb)
- [The network](#the-network)
- [From a PC](#from-a-pc)
- [From a NAS, or Linux](#from-a-nas-or-linux)
- [From nx2-flow's menu](#from-nx2-flows-menu)
- [Which is the quickest](#which-is-the-quickest)
- [If something goes wrong](#if-something-goes-wrong)

## A drive on USB

1. Plug it into one of the dock's sockets, or into the console with an adapter. A disk without a plug of its own may want more power than the console gives: use a hub that has one.
2. In the list, **−**, and **USB drive**.
3. Go to the folder with the games and press **X**: they're in the list from now on, whenever the drive is.

It has to be in **FAT32** or **exFAT**. NTFS isn't read: Windows formats a large drive as exFAT if you choose it. Wii U games in folders, `.wua`, `.wux`, `.rvz` and the rest are all the same there.

## The network

**−** in the list, *One more place on the network*. Then, row by row:

| | |
|---|---|
| **It speaks** | How the other side shares its files. Left and right change it |
| **Its name here** | As you like to call it: *NAS*, *Living room PC* |
| **Address** | In numbers, as `192.168.1.20`. If you write all of it in one go (`smb://name:password@192.168.1.20/games`), it's put in its rows |
| **Folder** | Where to begin in it. In a shared folder of Windows, the first part is its name: `games/wii` |
| **User, password** | If it asks for them. They're written in `/cachalote/places.txt`, on the card, **as they are**: make a user for this that can only read |

*Try it* asks it, and says what it has. *Add it* opens it: go to the folder with the games and press **X**, as with the card's.

What it can speak:

| | Who does |
|---|---|
| **nx2-flow's companion** | The program for the PC of [nx2-flow](https://github.com/Olmectron/nx2-flow-companion), in *Serve games*. It's found by itself |
| **Shared folder (SMB)** | Windows, Samba, nearly every NAS, a router with a disk |
| **NFS** | Linux, and many NAS |
| **Web server (HTTP, WebDAV)** | A NAS's WebDAV, `rclone serve webdav`, `python -m http.server`, any server that lists its folders. Without *https* |
| **FTP** | Phones, NAS, FileZilla Server |

Use a network of your own. None of them hides what goes through it.

## From a PC

**With nx2-flow's companion**: open it, *Serve games*, choose the folder. On the console, leave the address as *Whichever answers*.

**With a shared folder of Windows**: on the folder, *Properties*, *Sharing*, *Share*, and add who may read it. On the console, *Shared folder (SMB)*, the PC's address, the folder's shared name, and that user with its password. (Windows
doesn't let in who has no password.)

**With Python, in a moment**: in the folder, `python -m http.server 8000`. On the console, *Web server*, and `8000` in *Port*.

## From a NAS, or Linux

- **SMB** is what a NAS has on at first. It has to allow SMB 2, as all of them do since years ago
- **NFS**: the server's list has to let the console's address in, only to read. In Linux, a line in `/etc/exports`: `/games 192.168.1.0/24(ro,insecure,all_squash)`. The *insecure* is needed: it's how the server calls who asks from a port
  above 1024

## From nx2-flow's menu

[nx2-flow](https://github.com/Olmectron/nx2-flow) can show Cachalote's games among its own, those of a USB drive and of a PC too. A file for its plugins:

```ini
[PLUGIN]
name = GameCube, Wii and Wii U
nro = /switch/cachalote/cachalote.nro
folders = /cachalote/games
extensions = iso|gcm|rvz|wia|wbfs|ciso|wad|dol|elf|wua|wux|wud
arguments = "{path}"
usb = ums0:
pc = pc:
pc_arguments = --pc "{pc}"
read = disc
covers = wii
```

Add to `folders` the ones of the drive and of the PC, as `usb:/wii` and `pc:/wii`.

## Which is the quickest

What matters most is the cable: with the console in its dock and a network cable (a dock's own socket, or a USB adapter), any of them gives more than a GameCube or a Wii game ever asks for. By Wi-Fi it depends on where the router is: the 5 GHz one,
and near.

Some numbers, of a Switch by cable from the same PC, beside the card's:

| | In a row | To jump elsewhere |
|---|---|---|
| The console's card | 46 MB/s | 3 ms |
| The companion | 31 MB/s | 7 ms |
| Web server | 31 MB/s | 7 ms |
| NFS | 25 MB/s | 8 ms |
| Shared folder (SMB) | 26 MB/s | 9 ms |
| FTP | 34 MB/s | 18 ms |

A Wii's own drive gives some 8 MB/s, and takes over 100 ms to jump. **FTP** begins a transfer for each jump, and with some servers that takes much longer. A Wii U game is thousands of files if it's in folders: have it as a `.wua`.

Before a session on a bad network, the [card](Files-and-folders.md) is better.

## If something goes wrong

| It says, or happens | Look at |
|---|---|
| It isn't found, or doesn't answer | Both in the same network; the address; the PC's firewall, that may ask the first time |
| It doesn't let you in | The user and the password. For Windows it's the account's own password, not its PIN |
| A game stops, and it's said that a place is waited for | It went to sleep, or the Wi-Fi did. The game goes on from there when it's back, up to ten minutes later. **+** and **−** held leave it |
| The USB drive isn't found | FAT32 or exFAT; another socket; a hub with a plug |
| *It's in use by another program* | Another one took the drive before: close the Homebrew menu's game from HOME, and open it again |
| The games are in the list but don't start | [What each message means](Problems.md#it-says) |

To stop looking in a place: **−**, go into it, and **X** where the games are; or **Y** on its name, to forget all of it.
