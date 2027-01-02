# The scene: widescreen, zoom and smooth motion

The Genesis draws 320x224 pixels. For more, `src/genesis/scene_GAME.c` borrows the game's own routines:

1. At the vertical blank, when the game's main loop has finished a tick and waits, the whole machine (processor, RAM,
   video memory and registers) is saved (`gen_borrow`).
2. The game's routines draw the 512x512 pixels of map around another place, and each object's sprites. From these come
   map pixels and loose sprites in world coordinates.
3. The machine is put back (`gen_return`). For the game this never happened: RAM and video memory are the same with and
   without it.

The views lie on a grid of 256 pixels. Their maps are kept until something in them changes (a building destroyed).
`view.c` chooses what is shown, and places camera and objects between the last two ticks; a thing that moved more than
40 pixels in a tick, or was not there, is shown at its new place at once. The helicopter keeps its place in the picture
at every zoom. Messages (the hardware's window plane) are a layer of their own and keep their size.

## The Strike games
All three are made with the same engine; `scene_strike.h` is the common code, `scene_GAME.c` names each game's routines
and variables. They were found with `tools/m68k/lst.py GAME` (a listing with
callers) and the headless program's `--trace FROM:TO:FILE` (calls and video transfers).

- Jungle and Desert make the hardware's sprites from each object's parts during the vertical blank; Urban has a list.
- Desert's objects keep their position six bytes further on, its planes lie at each other's addresses, and while the
  frigate sails plane A (the ship) moves against plane B (the sea).

What it does not do: the game itself is not changed, so shots still end 64 pixels beyond the original screen's edge and
enemies act as they always did. Zoomed out far, one can see both.

## BattleTech
Another engine, and simpler to read: `scene_battletech.c` calls only one of the game's routines, the one that decides which sprites stand
before the trees and walls (`ABOVE`). The map is two arrays of
bytes that name blocks of 32x32 pixels, and every object has records that name its picture, whose tiles are read from
the cartridge. The status display and the messages are the hardware's first sprites; they go to the layer of messages: the
first four, and the 8x8 letters right behind them, known by their tiles (`vdp_over_text`). The game's own count of letters is a tick ahead
of the picture, and once put a piece of the mech into that layer while a text ran through.
- The scene begins with the fade-in of a mission, before the main loop (`fades_in`); all of the world is there by then.
- **Enemies in all of the picture** (`scene_reach`, `scene_hook`). The game lets an enemy live within 32 pixels of its own screen and stores
  it away beyond 100. With a wider picture the same is done around what is shown: the game's own routine wakes them, the nearest first.
  It has 20 places for living enemies, and six stay free for its own; so at the widest zoom some of a crowded map still sleep.
  Those that rise out of the ground near the player do so as before. Not with two players. Without the wide view nothing changes:
  29 states of 2,900 frames are the same.
- **Far enemies stand by** (`scene_standby`, "Far enemies" in F1; on from the start). Awake in all of the picture, the enemies also
  fought from there, which made the missions harder than on the console (issue 7 of the public repository). The loop of the
  enemies' thinking (0x01ece0, for the 20 places) skips one whose word +80 is not 0: at its entry those further than 100 pixels
  beyond the console's screen get a mark there, and at its return (0x00ff12) the mark is taken away. So they are drawn and can
  be hit, but do not move or fire until the player is near. Measured on the first map: far enemies moved in 758 of 1,967 steps
  before, in 4 of 1,876 with it; near ones as before.
- **Shots in all of the picture.** The game ends a flying shot that is more than 96 pixels (128 below) beyond its screen
  (0x00369e, D0 x, D1 y, answer in D2), so in a wide picture missiles vanished in flight and turrets fired nothing visible.
  With a wider reach the answer is also "near" within 64 pixels of the shown part. Without the wide view the states are the same.
- **The end of a mission.** The loop of a mission is left at 0x00fb98 and the picture fades out until 0x00fc72, still with the
  world on it. `leaves()` keeps the scene through that, else the last second showed the console's small picture.
- **Mixed sounds** (`scene_voices` here and `snd_tails` in `sound.c`, "Mixed sounds" in F1; on from the start). All sounds are
  sequences of the GEMS driver (its program is loaded from 0x000484, the banks are named at 0x00e5b4), and the 20 voices and
  many effects in them are samples: the console plays one sample at a time, a new one ends the one before. So the game makes
  room for a voice (0x00e650): it stops everything (command 0x16, by 0x001f1c) and for a count at 0xffcb32, a second or more,
  drops every sound it would send (0x00e5f8). Here the stop is left out and the sending sees no count after a voice; another
  voice still waits. And `sound.c` plays the rest of a sample that a newer one cut off, beside the chip: the newest stays the
  chip's. A start is seen when the Z80 reads a sample's 12 bytes in the bank (0x1b51d2, 35 of them), the place by the bytes
  written to the chip since, the speed by their times (a byte every N output samples for rate N, slower when the Z80 is busy:
  6,200 to 7,600 a second were measured for rate 7), the level from the chip's arithmetic (a byte, 9 bits, times 3, in one of
  24 clocks: in a test the same sample had a peak of 5,587 here and 5,828 from the chip). Off, states and sound are those of
  the version before, bit for bit; on, a fight of 3,500 frames with a voice in it differed in one of 35 states (the count), and
  the second of the voice had a level of 2,374 against 1,945 (RMS), without clipping. Not saved in a quicksave: what still played on
  is silent after a load.
- **Slowdown.** A tick has two halves, each ended by a wait for the vertical blank: the picture (one frame) and the movement of
  all (two), so 20 ticks a second. With many enemies the console's processor needed a frame more, and the whole game became
  slower. `scene_working` tells when a half is in the last frame it may take; then the recompiled code gets four times the
  processor time while the clocks of video, sound and pads stand still (`gen_held` in `machine.c`). So a tick is never
  shorter than on the console. "Console slowdown" (F1) brings the old way back; that is bit for bit the program without all this.
  Scripted fights on all five maps: up to 5 (first map) and 8 (the other four) of 60 frames lost each second before, none after. The
  mission is a word at 0xffcb36 that has to be held from the start (`--hold 1:ffcb36:N`): written at frame 1300 it comes after
  the map was loaded, and a test once took one map for five.
- BattleTech, two sticks (`scene_twin`): the game's "dual start" gives the legs to pad 2 and the torso and the weapons to pad 1. The word
  +0x150 of the mech switches it, so one controller can fill both pads, in a mission only; menus see one pad as before.
- BattleTech, the enemies' mechs for the player (`scene_mech`): a mech is made from a list of fields in the cartridge, the same for the
  player and the enemies. The list and the tables of pictures are written anew behind the cartridge's end (2 MB of 4), because
  the player's mech has more frames and other colours; the player's list is led there. With the own mech nothing is changed.
  The game draws the player's body 4 pixels lower than an enemy's and moves only an enemy's legs with the sway; the copied pictures
  make up for both. The speed is the enemy's: measured for the first five, a copy goes 7, 4, 8, 3 and 6
  pixels in every tick, and the enemy twice that in every second one. The sixth (Thunder) is in no mission's table: the code at
  0x00b99a brings it into the last mission from the list at 0x08c822. Its tables are made again at every quick load, since the
  quicksave has a place for five. The panel names them as the SNES version of the game does, in the order of the missions;
  `mech=` in the ini file stays the number in the cartridge (1 Stormcrow, 2 Wasp, 3 Marauder, 4 Wolverine, 5 Uller, 6 Thunder).
- Restart (`gen_reset`, "Restart the game" in F1): processor, memory, video and sound as at the first start; a game restarted
  after 700 frames had the same 24 states as one started fresh.
- The game's own zoom (half size, when two players part) is handled in the code but was not seen in a test.

## Checks
- `GAME_headless ROM --input ... --wide WxH` takes the scene every tick and compares its middle with the game's own next
  picture. The rotor and other animations are one step ahead in the scene; everything else must be equal. Differences within 16 pixels of an object are only counted, as steps of an
  animation; `SCENE_NEAR=N` reports those of N pixels and more (the comparison once hid mechs drawn behind trees). First mission
  of Urban Strike, several scripted flights (about 8,500 pictures): equal but for one picture (375 pixels, at the moment
  a building collapses; the cause was not looked into).
- `--steps FRAME:DIR` writes the view at eighths between two ticks and measures the time.
- `--hash N` with and without `--steps` or `--wide` must print the same.
- Jungle Strike (Genesis), 2,800 frames of the first mission: 1,154 pictures, all equal but for animation steps.
  Desert Strike (Genesis), 4,000 frames: 2,951 pictures, the same.
- BattleTech, 3,300 frames of the first mission: 346 pictures, equal but for steps of animations. Two players, 3,900 frames: 730 pictures, all equal but for steps.
- Later campaigns: `--poke FRAME:ADDR:WORD` picks the campaign (Urban 0xff10c2, Desert 0xff109a, Jungle 0xff10b2, BattleTech
  0xffcb36), `--tour` moves the player over the map line by line and tells how much of it was in the picture. A player far outside the picture
  is no use as a test: the hardware wraps its sprites back into the picture. `SCENE_DIFF=DIR` writes the pictures
  that differ. Urban Strike, ten campaigns: equal but for animation steps and single pictures while a mission fades in.
  BattleTech, five missions: map animations (radar, plants) are a step ahead, which the comparison counts as different;
  with the camera still, each such pixel is one the game shows a tick before or after.
  Desert (four campaigns) and Jungle (nine), Genesis: equal but for animation steps, the helicopter that the tour itself moves,
  and Desert's bottom lines below a message, where the game leaves buildings out and the scene draws them.
- Endings: Urban 0xff12fe = 1 and 0xff12fc = 0x2e in the last campaign; BattleTech 0xffca6a = 0 and 0xffca68 = 1;
  Desert 0xff1a26 = 1, 0xff10e6 = 2, 0xff1a20 = 0x2a; Jungle 0xff12b8 = 1, 0xff10fe = 2, 0xff12b6 = 0x2e. All play.
