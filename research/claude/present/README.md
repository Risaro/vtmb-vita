# 180 pictures a second in Vita3K

`BL_WARP=<n>` shows pictures between the game's frames. The render thread keeps the last finished frame and, while it
waits for the game, shows it again `n` times a second, turned as the camera turns. The simulation is not faster.

* View: the view-projection in vertex constants c8-c11 of the first world draw (`warp_view`). The turn between the last two
  frames is continued for up to 1.25 frames (`d3d9_warp.h`, test `tests/warp.c`). Cuts and zooms are not continued.
* Interface: the world is copied just before the interface is painted (`d3d_world_done`). Pixels that differ between that
  copy and the finished frame are interface and stay in place.
* The render thread never waits for the display queue: no free buffer, no picture.

## Results (Vita3K 0.2.1, i5-6300HQ, GTX 950M, camera turning all the time, one run each, frames 300-660)

| Scene | On screen a second | Lowest 2 s window | New game frames a second | Game frame, BL_WARP on / off |
|---|---:|---:|---:|---:|
| CITY | 185.6 | 155.3 | 20.0 | 49.4 / 50.4 ms |
| BEACH | 184.8 | 164.1 | 15.2 | 64.6 / 61.4 ms |

"On screen" counts calls of the display callback, as the emulator's counter does. A 60 Hz monitor shows 60 of them.
Showing one picture takes the render thread 0.06-0.08 ms.
Guest modules are those of CPU46; the register pass (`X87_REGS`) is not in this build.

## Walking

The depth of the world is copied before the interface (`depth_copy`, half size) and the picture is shifted by it; `BL_WARP_DEPTH=0` leaves
turning only. `BL_WARP_TEST=<frame>` and `compare.py` measure against the game's next frame, in the part without the interface (CITY, walking and
turning, eight frames, rms of 255): the old frame 16.3, predicted 10.0, with the movement that really happened 7.0.

## On a console

`WARP_DEVICE=1 X87_OUT=guest46 sh tools/vita_benchmark/build.sh <label>` makes a bubble of its own (VTMB00471, Russian VTMB00472): data in
`ux0:data/vtmb/warp`, BL_WARP=60, waits for the vertical blank. Held while it starts: L turns BL_WARP off, R turns depth off.
In Vita3K this package shows 60.0 pictures a second on CITY. Not run on a console yet.

## Presentation decides

`present.c` shows empty scenes. X11 on Xvfb: about 170 a second (the emulator sends each picture with xcb_put_image).
X11 on the desktop: about 130 (Fifo). Wayland with `v-sync: false`: 7000-8900 (Mailbox).

## Limits

* Turning and walking are continued; animation and physics move at the game's rate; with a still camera the extra pictures are repeats.
* What a near object uncovers is not in the picture: its surroundings are doubled there until the next frame.
  At the edge that turns into view the last column is stretched.
* The weapon is told from the world by its depth range and should stay in place; not looked at with a weapon in hand yet.
* The turn is predicted: when it stops, the picture can overshoot for one game frame.
* 10 MB more CDRAM. The game already ran out for one 4 MB texture on CITY; with BL_WARP it does so more often.
* Breaking a scene in the middle costs a tile store and load there, so it is off by default.

## Run

`sh research/claude/present/play.sh` (own profile, Wayland desktop). `game.sh` measures; `KWIN=1` uses an invisible compositor.
Integration: commits after 6f07a9e on research/claude-arch touch `runtime/d3d9/*`, `runtime/bl_hud.c`, `runtime/plat/input.c`.

## The scene drawn again (BL_REPLAY, on by default with BL_WARP)

Shifting the last picture stretched its edges and left people stepping at the game's rate. Now the render thread keeps a list of the last
frame's draws and draws them again between frames: the camera, skinned models (bones c48..) and moving brushes stand between the frame before
and the last one (`d3d9_pose.h`, `tests/pose.c`). Nothing is guessed, so nothing stretches; the price is one game frame of extra delay.
`BL_REPLAY=0` (hold R at start in the console package) is the old shifted picture, `BL_WARP=0` (hold L) neither.

Check: `BL_WARP_TEST=<frame>` with surface sync and `compare_replay.py`. At the end of the interval the scene drawn again is the game's frame bit
for bit; at its start 0 to 0.4 % of the pixels differ in BEACH (rain), up to 1.1 % in CITY (glows, and a strip at the edge the camera turns
away from: the game has already culled it). CITY 300..405 was measured before the last fixes. `BL_REPLAY_PIXEL=<frame>:<x>:<y>` names the draws behind a pixel.

Vita3K, CITY, camera turning, BL_WARP=180, build before the last fixes: 143 to 162 pictures a second, 15 to 26 of them new game frames.
Console, old shifted picture: about 60 a second, 11 to 12 new in the first dialogue but only 4 to 7 in the streets of sm_hub_1. The scene drawn
again has not been measured on a console yet; its GPU time there is unknown.

Still at the game's rate: faces that talk (vertices from the CPU), particles, sprites, shadow textures, the interface.

Dialogue answers: the game never sets the time of the last answer (CHudDialog+0x5a80); with an unlucky heap it refused every answer. Fixed in
`bl_dialog_Row()`; builds without this fix can have it too.
