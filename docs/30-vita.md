# 30 - PS Vita

The same programs as on Windows, compiled for the console: the game's code recompiled to C, the same machines around it
(`src/genesis`, `src/dos`), the same scenes for widescreen, zoom and smooth motion. Only the outermost layer is the console's
own (`src/vita`). The picture is 960x544, the screen's own size, never an enlarged smaller one.

## For players

You need a console that runs homebrew (HENkaku or later), VitaShell, and your own copy of the game.

1. Install the `.vpk` with VitaShell. It holds nothing of the game's data and does not start a game by itself.
2. Copy your game file into the folder of the table (the program makes the folder when it is started, shows its name, and goes on by
   itself as soon as the file is there). Any file name will do; the program knows the file by its contents.

| Package | Folder | File |
|---|---|---|
| `DesertStrike.vpk` | `ux0:data/DesertStrike` | the image of the DOS CD (`.bin` or `.iso`), or all files of that CD |
| `DesertStrikeGenesis.vpk` | `ux0:data/DesertStrikeGenesis` | the cartridge image, 1 MB |
| `JungleStrike.vpk` | `ux0:data/JungleStrike` | the image of the DOS CD, or all files of that CD |
| `JungleStrikeGenesis.vpk` | `ux0:data/JungleStrikeGenesis` | the cartridge image, 2 MB |
| `UrbanStrike.vpk` | `ux0:data/UrbanStrike` | the cartridge image, 2 MB |
| `BattleTech.vpk` | `ux0:data/BattleTech` | the cartridge image, 2 MB |

Settings, passwords and options the games write are kept in the same folder, so a new version of the package keeps them.

| Button | |
|---|---|
| direction pad, left stick | directions |
| Square, Cross, Circle | A, B, C (hellfires, hydras, guns) |
| L, Triangle, R | X, Y, Z (DOS versions: jink, map, mission status) |
| Start | Start (DOS versions: skip, leave the map) |
| right stick to the right | DOS versions: the game's options (Esc) |
| right stick up and down | zoom |
| Select | the panel: settings; R turns to the buttons, which can all be changed. The touch screen works there, too |

Quicksaves: the first two rows of the panel. Left and right choose one of five slots, Cross saves or loads.

What is in the panel on Windows is there: widescreen, smooth motion, CRT filter (scanlines, full tube), picture shape, integer
scaling, zoom, who plays the Sound Canvas, About. Full screen is not, as there is no window. A second controller (PlayStation TV)
is the second player's. Roland music: put the ROMs or a SoundFont into the folder `roms` in the game's folder.

## How it is made

* `tools/build_vita.py` (Linux or WSL, VitaSDK with SDL3) recompiles from the user's own files as `tools/build.py` does and makes
  the packages. A package holds code made from the game, but none of its sounds, texts or maps, and no picture but the title
  screen of the icon and the LiveArea (see below): without the file it only asks for it.
* **Picture** (`src/vita/video.c`): GXM. The CPU draws the world into memory the GPU reads; the shaders (`shaders.h`) enlarge it
  with even edges, lay the texts over it and make the CRT filter. The filter has steps, as one for all took 37 ms: the tube's
  rows, as wide as the screen and as high as there are lines, with the texts on them; the glow, a small picture, across and down;
  then the screen, two rows a pixel, each a beam worked out in closed form. All of it stays within a blank of the screen (60 a second). As on a PC window of this size, the tube has no colour mask:
  it needs three screen lines for each of the game's.
  The shaders are compiled once with Sony's compiler (`--shaders`, needs `libshacccg.suprx`) and kept as `src/vita/shaders/*.gxp`,
  so players need no such file.
* **Cores**: the game has the first for itself, with its own clock (`game_thread` in `main.c`); the sound chips are on the second;
  the main loop is on the third and draws a picture at every blank of the screen, 60 a second, whether the game's next tick
  is ready or late: the motion between two ticks goes by the time they were due. The second core helps with the drawing
  (`src/host/par.h`: lines in 16 shares, taken by whoever is free). Thread priorities more than 32 from the default are refused.
* **Memory is the narrow place.** The world is drawn as numbers of colours, a byte a pixel, and the GPU looks them up (`VIEW_INDEXED`
  in `view.h`); while it is shown, lines of the Genesis' own picture are not drawn at all (`vdp_only_over`).
* **Genesis sound**: a core of the console is too slow for Nuked-OPN2 (measured), which works clock by clock. So `sound.c` splits the chip: the part
  the games can read (timers, busy) stays exact beside the game (`opn2_split.c`), and what is written goes, with its time, to a
  thread that makes the sound with ymfm (`fm_fast.cpp`).
* **Sound device**: the console opens it at 48,000 Hz at most and refuses the Genesis' 53,267 (0x80260008), so SDL converts. Versions up to 1.0
  (BattleTech 1.2) were silent for that reason; the count of gaps did not show it, as it counts the queue only. `log.txt` now has a line
  `sound: ... played at ...` or `NO SOUND`: look at it in every test.
* **DOS**: what made it seven times as fast is in the shared code, so Windows has it, too; see "Speed" in `20-dos.md`. The AdLib
  has a thread, as the Genesis' chip (`fm_thread` in `src/dos/sound.c`). So has Roland music, below the drawing: the game never
  waits for it. The game must not wait for `LOCK_DRAW` in every frame, as drawing holds it for a third of the time.
* **Speed on a real console**, 2026-12-25, in flight or in a fight, 72 to 122 seconds each: every game shows 60 pictures a second, and all of
  the game's own frames come in time. DOS (a frame every 14.3 ms): Desert 8 to 12 ms, Jungle 11 to 12.5 ms. Genesis (16.7 ms): Desert 8 to
  12.5 ms, Jungle 10 to 12.5 ms, Urban 7 to 12 ms, BattleTech 10 to 14 ms with many enemies. Single frames take up to 45 ms, when a new piece of the
  map comes; the queue of pictures and sound covers that. An MT-32 takes 40% of its core. No gap in the sound (Jungle for DOS: not counted). The one slower place known: the first
  seconds of Desert Strike's first mission (Genesis), 109 of 120 frames, while the ship sails before the start.
* A measurement counts only with a picture of the flight beside it: the briefings and the parked helicopter are easier to draw, and were once
  taken for a flight.

## Checks

* Every speedup against the program before all of them, Desert and Jungle (DOS), 5,000 frames with a flight: the state (`--hash`)
  is the same at every 250th frame, 44 pictures of each are the same, `--view`: 2,414 ticks, no pixel differs.
* The split sound chip with Nuked-OPN2 on both sides against the whole one, 1,500 frames of Urban Strike: every sample the same.
  With ymfm: the same game state, loudness within 1%, and spectra within a few tenths of a dB but for quiet high parts.
* `python3 tools/build_vita.py GAME --linux-arm` makes the headless program for `qemu-arm`; `SAMPLE=FILE` and `tools/samples.py`
  tell where its time goes.
* Code of a Genesis game that the recompiler has not found is interpreted, and three times as slow: `--misses FILE` of the headless
  program lists it for `tools/m68k/seeds`. It moves the moments of interrupts a little, so the state may differ; the pictures do not.
* `tools/vita_run.py` runs a package in Vita3K, `tools/vita_console.py` on a real console; tests are written as in
  `src/host/main.c`, in `args.txt` of the data folder; the word `stats` there puts times into `log.txt`, and `where90` a list of
  the blocks a DOS game's thread was found in, eight seconds long from second 90 on (a mark holds until the next: what comes
  after a block counts to it).

## Icon and LiveArea

`tools/vita_titles.py` runs each game up to its title screen and makes the icon, the LiveArea background and the gate picture from
it (`assets/titles/GAME`). They are the games' own pictures: `tools/public_tree.py` leaves them out, and a build without them takes
`assets/vita/GAME`, made from this project's icon.
