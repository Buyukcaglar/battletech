# BattleTech 64bit

A project to play *BattleTech* as a native 64-bit Windows program, by recompiling the original game.

**Version 1.0.** Every campaign starts and the ending is reached in scripted tests; a complete playthrough by hand has not been
reported yet, so reports are welcome.

| Made from | Checked by | SHA-1 |
|---|---|---|
| Genesis, USA | the cartridge image, 2097152 bytes | `ee22ae12053928b652f9b9f513499181b01c8429` |

**You need your own copy of the game.** This repository contains scripts and the project's own code only. It has no
game files and no code generated from them, and never will: the scripts here make your build from your own file, on
your own computer.

## Installing (Windows 10 or 11, 64-bit)

1. Download [`BattleTech-Setup.exe`](../../releases/latest/download/BattleTech-Setup.exe) and start it.
2. Show it your copy of the game: the cartridge image (`.bin`, `.md` or `.gen`). It can also search a folder or a CD for it.
3. Wait some minutes, then press "Play now". The game is on the desktop and in the Start menu.

No administrator rights and no other programs are needed. The installer contains nothing of the game: it downloads a
compiler (about 210 MB in all, removed afterwards; 2.5 GB must be free meanwhile), builds the game from your file on your
computer, and puts it into `%LOCALAPPDATA%\Programs\BattleTech 64bit`. Remove it in Windows' settings under Apps.

The installer has no paid signature, so Windows may say that it "protected your PC". The release page gives its SHA-256 for
checking the download; "More info", "Run anyway" starts it. If you would rather not, build it yourself as below.

The releases also hold a `.zip` with a portable program, for launchers and for playing without installing: it builds the game at
the first start into a folder `data` beside itself.

## Building it yourself

1. Install [Python](https://www.python.org/downloads/) 3.11 or later, with "Add to PATH".
2. Download this repository and put your game file into a folder `games` in it, with any file name: the cartridge image (`.bin`, `.md` or `.gen`).
3. Start `build.cmd`. The first time it downloads a compiler and other parts that it needs (about 200 MB), then it
   recompiles your game.
4. Start `build\bin\battletech.exe`. If it does not know yet where your copy of the game is, it asks for the file,
   or for a folder to search. Settings and controls are in the game: F1. The program contains code made from your copy
   of the game: keep it to yourself.

To play on another computer copy the whole folder `build\bin`, and your game file with it; there, the game asks once
where its file is.

| Key | |
|---|---|
| Arrows; Z, X, C; A, S, D; Enter | direction pad; A, B, C; X, Y, Z; Start (defaults, can be changed) |
| Game controller | direction pad or left stick; X, A, B are A, B, C; LB, Y, RB are X, Y, Z; Menu is Start (can be changed) |
| Alt+Enter, P | full screen, pause |
| F1, or View on a controller | panel: settings, and on its second page (Tab) the keys and buttons; the game waits meanwhile |
| F6, F7 | widescreen; smooth motion between the game's ticks |
| mouse wheel, Ctrl with + - 0 | zoom |
| F8 | CRT filter: off, scanlines, full tube |
| F9, F10 | television or square pixel shape; integer scaling |
| About | version and licences: in the menu of the window's icon (Alt+Space), or the last row of the F1 panel |

## Documents

* The widescreen picture and smooth motion: [`docs/10-scene.md`](docs/10-scene.md)

## Licence

The project's own work is under the GNU General Public License v3.0 or later ([`LICENSE`](LICENSE)). Code in
`third_party/` keeps its own licences.
The game is the property of its rights holders; this project is not affiliated with them.
