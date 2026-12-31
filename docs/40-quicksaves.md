# 40 - Quicksaves

The whole state of the machine in one file: F5 saves, F11 loads, five slots, chosen in the F1 panel. They are
`GAME-1.quick` to `GAME-5.quick` beside the program (PS Vita: in the game's folder).

## How it is made

- `src/host/state.c` writes and reads the file. Each part of a machine has one function that names what it consists of
  (`gen_state`, `vdp_state`, `snd_state`, `scene_state`; `pc_state`, `vga_state`, `files_state`, `synth_state`), and the
  same function saves and loads, so the two cannot differ. Pieces of zeros take one byte: a Genesis file has about
  0.1 MB, a DOS one 1 to 2 MB.
- Between two frames only. On the PS Vita the main loop asks and the game's own thread does it.
- A file is read to its end first, and its sum compared: one that is damaged, of another game, of the other system or of
  another version changes nothing, and the program says why. A new save is written beside the old one, which goes only
  when the new one is complete.
- **When any of these functions, or a structure they save, changes, `GEN_LAYOUT` or `PC_LAYOUT` must become another number.**
  Older files are refused then.
- Threads that make sound (PS Vita) are held while the state is saved: all that was wanted of them is made first.
- The recompiled code has no state of its own. After a load all pages count as written, so that code the game changed is
  looked at again, and the scenes that were kept are dropped.
- Files a DOS game has open are opened again by name, at the same place.
- BattleTech, an enemy's mech for the player: a mission's memory points to the tables written behind the cartridge. Each
  mech has its own place there, so the choice may change in a mission, and a load makes the tables its file needs.
- Roland music: the inside of a synthesizer cannot be saved. `synth.cpp` keeps the last message for each thing that was
  set; a load resets the synthesizer and sends them again, as fast as the real cable would. Notes held at that moment are missing.

A `.quick` file holds the memory of the game, and with it parts of the game: do not hand it on.

## Checks

`GAME_headless ... --state FRAME:FILE` saves, `--load FRAME:FILE` loads and goes on counting from the frame of the file. The run
that loads, in a new process and at another moment, must have the same `--hash` states and the same sound as the one that was
never interrupted. 2026-12-25:

| | Windows | ARM (`qemu-arm`, sound threads) |
|---|---|---|
| BattleTech, Desert, Jungle, Urban Strike (Genesis) | two places each (a menu, a mission): all states and all sound equal | one place each, the same |
| Desert, Jungle Strike (DOS) | two places each: the same | one place each, the same |

- Saving itself changes nothing in the run that saves.
- BattleTech with an enemy's mech and two sticks: equal; saved with mech 1, 3 or 5 and loaded by a program with none or another
  chosen: equal.
- Roland music (`--midi`), both games, both synthesizers: what is set after a load is what was set in the uninterrupted run, and
  the game's messages from there on are the same.
- In the window: all six programs, freshly started, go from their first picture to the saved one. A damaged file, one of another
  game and an empty slot are refused, and the game goes on. Saved during a film of Jungle Strike, the game goes on behind it.
- Real PS Vita, by the panel: BattleTech saves in 46 ms and loads in 86 ms, also after a new start, Desert Strike (DOS, a menu)
  0.2 and 0.5 s; 60 pictures a second before and after.
- Without a quicksave nothing is different from the version before: states, pictures and sound of all six games.
  (BattleTech with enemy mechs 2 to 5: pictures and sound; the tables lie elsewhere, so the states name other addresses.)
