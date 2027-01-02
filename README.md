# BattleTech 64bit

A project to play *BattleTech* as a native 64-bit Windows program, and as a native program of the PS Vita, by recompiling the
original game.

**Version 1.5.** Every campaign starts and the ending is reached in scripted tests; a complete playthrough by hand has not been
reported yet, so reports are welcome.

| Made from | Checked by | SHA-1 |
|---|---|---|
| Genesis, USA | the cartridge image, 2097152 bytes | `ee22ae12053928b652f9b9f513499181b01c8429` |

**You need your own copy of the game.** This repository contains scripts and the project's own code only, no
game files and no code generated from them: on Windows your build is made from your own file, on your own computer. The
packages for the PS Vita on the release page hold the recompiled program, but no game files: they play nothing without your copy.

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

## PS Vita

For a console that runs homebrew (HENkaku or later), with VitaShell. The picture is 960x544, the screen's own size, 60 pictures a second.

1. Download the package from the [release page](../../releases/latest) and install it with VitaShell.
2. Copy your game file into the folder of the table, with any file name. The program makes the folder when it is started, and
   goes on by itself as soon as the file is there.

| Package | Folder | File |
|---|---|---|
| `BattleTech-v1.5-PSVita-nodata.vpk` | `ux0:data/BattleTech` | the cartridge image (`.bin`, `.md` or `.gen`) |

The panel with the settings and the buttons, which can all be changed, is on Select. More: [`docs/30-vita.md`](docs/30-vita.md).
The packages were tested on a console with scripted runs; nobody has reported a complete playthrough by hand yet.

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
| F5, F11 | quick save and quick load: the game goes on from that very moment, also after a new start. Five slots, chosen in the F1 panel (first two rows; with a controller and on the PS Vita both are done there). The files are `*.quick` beside the program; they contain parts of the game, so keep them to yourself. A new version of the program may refuse older ones |
| F6, F7 | widescreen; smooth motion between the game's ticks |
| mouse wheel, Ctrl with + - 0 | zoom |
| F8 | CRT filter: off, scanlines, full tube |
| F9, F10 | television or square pixel shape; integer scaling |
| Console slowdown | in the F1 panel: on, the game becomes slower with many enemies, as on a real Genesis; off (from the start), it keeps its speed |
| Two sticks | in the F1 panel, page Controls, "Directions also by": both sticks; the left one walks, the right one turns the torso to where it points, and RT, LT, RB (PS Vita: R, L) fire, too. For one player, with a controller |
| Mixed sounds | in the F1 panel: on (from the start), a voice no longer silences the other sounds, and a sound that a newer one cuts off plays to its end. Off: as on the console, which plays one sample at a time |
| Far enemies | in the F1 panel: with widescreen or zoom you see enemies that the console's screen did not show. Stand by (from the start): they wait until you are as near as on the console. Attack: they fight as soon as they are in the picture, which makes the game harder |
| Your mech | in the F1 panel: the game's own Madcat, or an enemy's: Wasp, Stormcrow, Wolverine, Marauder, Uller or Thunder, each with its own size and speed, and with your weapons and armour. For one player, from the next mission or after "Restart the game" |
| Restart the game | in the F1 panel, asked twice: the game begins anew without leaving the program. What is not saved is lost |
| About | version and licences: in the menu of the window's icon (Alt+Space), or the last row of the F1 panel |

## Documents

* The widescreen picture and smooth motion: [`docs/10-scene.md`](docs/10-scene.md)
* Quicksaves: [`docs/40-quicksaves.md`](docs/40-quicksaves.md)
* The PS Vita version: [`docs/30-vita.md`](docs/30-vita.md)

## Licence

The project's own work is under the GNU General Public License v3.0 or later ([`LICENSE`](LICENSE)). Code in
`third_party/` keeps its own licences.
The game is the property of its rights holders; this project is not affiliated with them.
