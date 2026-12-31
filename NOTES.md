# Sonic Adventure 2 on the Miyoo Mini Plus: feasibility test

Goal: City Escape drawing in miyoo-lab, then its speed on a real Mini Plus. Stop there if it is far too slow.
Neither the decompilation nor the PS2 port grants a license for its code: no game code, data or built program in git. `build.sh` does all of the below in order.

- Base: reshaped/sonic-adventure-2 at b57ac30a (`decomp/`, unchanged), compiled without `DREAMCAST`, with `NONMATCHING`.
- Disc: the US release in `disc/`. Its STG13.PRS is byte-identical to the Japanese one; 1ST_READ.BIN is not, but the generator took it.
- `tools/extract_disc.py` disc files; `tools/gen_image.sh IMAGE` data from the disc (a FAIL that says "offsets/... No such file"
  only means the file needs none); `tools/census.sh IMAGE` compiles; `tools/missing.sh` lists what is still undefined.

## State, 2026-12-28

In qemu and in miyoo-lab: logos, title, menus, saving, Hero story, its cutscenes, City Escape, by the game's own way. Music, voices and
effects play. Every one-player stage, boss, kart race and Chao World starts and runs for 20 seconds (`tools/sweep.sh`); only City Escape was played on.
On the user's Mini Plus (first build): plays well, 20 to 50 pictures a second in City Escape. Text was unreadable at 320x240 and the game ran a third too fast; both changed
since, not yet tried there. Missing: films (.SFD, .M1V), reverb and the voices' filter, modifier-volume shadows.
Not tried: the two-player stages, a stage played to its end; of the Chao races, Party Race and those after the beginners'.

## How it works

- Game C is compiled for ARM; SH-4 assembly goes through `tools/sh2c.py` (`tools/translate.sh`) into `build/trans`.
- The Dreamcast's memory is mapped at its own addresses (`port/hardware.c`); the stage's program sits at 0x8c500000.
  Not checked: whether the Miyoo's kernel lets a program map up to 0xa4000000 and beyond (it needs a 3G/1G split).
- Display lists are kept in RAM at 0x90000000 and drawn in software by `port/os/pvr.c`.
- Text, menus and the HUD: the see-through triangles that are flat on the screen and nearest are drawn at 640x480 over the doubled picture
  (`take_fine`, `draw_fine`; `fine_plain` is the quick path). `SA2_FINE_SHOTS=1` keeps pictures at that size and draws so without a screen.
- Steps a picture in the stages come from the clock (`port_steps` in `port/main.c`, patched into stage.c): the game's own reckoning takes the
  drawing to run beside the processor, and gave 83 steps a second on the device instead of 60. Menus take one step a picture.
- `SA2_STAGE=N SA2_CHARACTER=N` and `SA2_DEMO=1` go past the menus (`port/main.c`). 90 is Chao World.
- Menus, stages and Chao areas are programs of their own (`build/programs/*.elf`), linked against build/sa2 at fixed addresses: build all of it
  together (`tools/make.sh all`), and never relink build/sa2 while a run uses it.
- Sound: Sega's library and the disc's MANATEE.DRV on an emulated AICA and ARM7 (`port/os/aica.c`, `arm7.h`), streams in `adx.c`, SDL 1.2 out.
- Saves: `port/card.c`, a memory card in socket A1, kept in the folder `SA2_CARD`. The controller must say that a card is in it, too.
- Video memory is 16 MB, a size the library knows; stage 4 started on its own does not fit in 8.
- `port/disc_data.txt`: data the generator leaves out, taken from the disc's copy in memory.
- Some of the game's files are patched on the way (Makefile: loader, relocate, njSystem, stage, event's scene: the intro's logo shows its colors, where the disc's is chrome until the flash); `decomp/` stays unchanged.

## Tools

- `tools/make.sh` builds. `tools/try.sh SECONDS [NAME=VALUE...]` runs in qemu; pictures go to `build/shots`. `RUN=NAME` keeps runs apart.
- Variables: `SA2_KEYS=up:200-900,a:400-900/50` (by picture; /50 presses again every 50), `SA2_WAV=FILE`, `SA2_SILENT`, `SA2_DEMO`, `SA2_MOVES`, `SA2_FILES`, `SA2_STRIPS=N`, `SA2_EACH`, `SA2_PICTURES`.
- `tools/sweep.sh "13:0 90:0"` runs stages three at a time. `make SWAP=FILE -W decomp/FILE` builds a changed copy from build/probe.
- `tools/compare.sh` runs our functions and the disc's own code (`tools/sh4.py`) on the same inputs.
- `tools/probe.sh FILE` runs with a changed copy of one game file, from `build/probe/`.
- `tools/pack.sh` makes the app folder for the card, with the disc's SONIC2 folder but the films (870 MB). Never share that folder.

- `bench/bench.sh`: frames kept by `SA2_KEEP=60,150` go through the first renderer (`bench/pvr_ref.c`) and the port's (`PVR=FILE` another, `NEW_ONLY=1`, `COARSE=1` without the fine text); it compares
  pictures and counts instructions. `bench/hot.sh PICTURES PROGRAM` says which functions the instructions go to.

## Speed

The drawing is nearly all of the work; the game itself is about 2 million instructions a picture. On eight frames of the demo, on
the busiest core: first renderer 51.4 million a picture, now 11.8 (21 over both cores). The fine text adds about 12% in play and doubles the title and menus. Tried and no better: stepping values from row
to row in `fill`. Left to try: half-size texels (16 bits), less detail in heavy scenes. Compiler flags (-O3, unrolling, tuning) give 4% at most.
- In stages the other core draws while the game works out the next picture (`port_overlap`, `pvr_draw` begins, `pvr_finish` ends and shows). There are two
  `struct scene`s; textures are read when the lists are, and a dropped one is only freed once no picture can use it (`bury`). Menus and cutscenes end each picture at once.
- The pace (`even_steps`): a step every two sixtieths, on a beat; its picture goes on the screen a sixtieth after the next beat (`os_show_at`, `SA2_LATER` in
  hundredths), so the cores overlap. Shown on the beat itself, as before, the other core stood idle while the game thought: on the user's Miyoo each core worked 23 of the 33 ms
  and yet up to 45 of 60 pictures were late. The demo ride went from 25.3 to 29.7 a second. Whichever core ends the last band hands the picture on (`done` in pvr.c). Where the page
  is not free yet, bands are drawn first and shown after; both cores may then wait for it, so its end is a broadcast (a signal froze the game, on the device only).
  The old way (R + SELECT, "F") changed its step on 47% of the pictures of Sand Ocean in qemu, the even one on 1%.
- Steady 60 (`sixtieths`, `.speed` pace 2, `SA2_FAST=2`): a step each sixtieth where the cores' work a picture is under 14.8 ms, else two; four late ones in 24 pictures bring it down.
  It needed three things. The screen's third page (`turns` in linux.c): with two, drawing stood waiting for the turn. The game's own wait (`frame_wait`) off in stages, as it slid against our beat
  (`beat_wait`). And late only past 1.65 refreshes (`SA2_SLACK`): at 60 a step begins some 12.4 ms after the beat, picture for picture, and the bound of 12.5 took that for late.
  On the device at 1800 MHz: City Escape 36.5 a second (37% of pictures at 60), Metal Harbor 29.8 (8%), whose busier core is over 15 ms in more than half the ride. It is slow to climb back.
  `SA2_PACE=1` logs the last pictures' times at each fall. `SA2_PAGES=2` takes the third page away.
- `SA2_PROFILE=1` logs where both threads are every 3 ms or so of their time; `tools/profile.py LOG FOLDER stg13` in the container names the functions. The log's `cores:` line is each core's
  work a picture and the late ones. On the device solid triangles take 36 and 52% of the cores, spread evenly over the code: no slow-memory spot. NEON's reciprocal estimate was slower
  than the division, and 7% fewer instructions in `fill` gave 1% in time: measure there, not in qemu.
- Seen once on the device, with SA2_PROFILE=1: frozen before "game started". 72 starts after that were fine. A game that does not end within 4 s of SIGTERM now logs its stack.
- A scene's new textures cost 42 million instructions before, 11 now (rows at a time); over 20 MB only the longest unseen go, where all but the last pictures' did.
- SELECT: the counter, a graph of the last 64 pictures as they came on the screen, and the longest wait of the last half second. Kept in `saves/.speed`. `SA2_RATE=1`, `SA2_FAST=1` for tests.
- To test the pace as on a slower machine use `SA2_SLOW=N` (everything drawn N times) on two whole cores: docker's `--cpus` stops and starts the program, and
  long and short waits take turns that are not the game's. The log's `waits differ` is how much each wait differs from the one before; 1 to 3 ms is even.
qemu's milliseconds say little: vector instructions are slow there. On the device the app's `log.txt` has a speed line every 60 pictures.

## Traps

- After FSCHG the SH-4's FMOV.S moves a pair too. sh2c.py follows that mode through the branches; half of each vertex was lost before.
- The game asks `buStat` in a loop from its own thread: it may say "done" only once the callback has run (card.c).
- With the interrupt mask up (`set_imask`) the blank's thread stands still: nothing may wait for it then. `tools/starts.sh` starts the game forty times on a busy machine to find such freezes.
- Reads near address 0 are the console's ROM and harmless there, a crash here.

- gcc 12 takes `vcgeq_f32` and the like apart into single floats without -funsafe-math-optimizations: compare depths as whole numbers.
- `fminf`, `ceilf` are library calls on ARMv7.

- An undeclared function returns an integer: `_builtin_fabsf` made small speeds 0, so Sonic stood still. Now a compile error.
- The game's `malloc`, `free`, `rand`... are renamed `dc_*`, or Linux's libraries pick them up.
- Runs can stall for minutes when macOS itself is busy (`mediaanalysisd`). Compare the clock before blaming the port.

## Films, save states, longer tests (Dec 29)
- Films (.SFD, .M1V) are not played. `port/movie.c` is a player whose films are over at once, and the Makefile patches `event/fullscreen.c` to call a missing film shown: otherwise the story hangs (event 100, Dark) or goes back to the title (409, 411, 524...).
- `port/os/state.c`: the whole game to `SA2_STATE/state` and back. Linux's side (Makefile: HOST) has its data in `.hostdata/.hostbss`, which stay out. A state fits only its own build of sa2; it is renamed `state.used` before it is loaded. MENU: keep and leave, to the Switcher if `WRAPPER_SWITCHER` is set (Ports). POWER and SIGTERM: keep. SELECT+START: leave, state deleted.
- `port/disc_data.txt`: a program named there uses models of the disc's own copy, so its room for models must start behind it (`disc_data.py --end`). Sand Ocean crashed without.
- Tests: `tools/story.sh` (all cutscenes; `2:14` one step), `tools/long.sh "STAGE:CHAR..." SECONDS SEED` (random play, restarts; `build/log/pairs.txt` has the story's pairs), `SA2_STORY`, `SA2_EVENT`, `SA2_SKIP`, `SA2_KEEP_AT`, `SA2_PEEK`; `tools/where_crash.sh LOG`. Fifteen seconds a stage was too short to find Sand Ocean's crash.
- Asked for next: Chao stat panel as in the PC version (levels, ten boxes, grades; the PC files are not on this Mac), Chao races, Chao options off by default. Two-player is not wanted.

## The Chao panel (Dec 29)
- `port/chao_panel.c` (part of the program CHAO), its calls put into the garden's sources by `panel_patch` in the Makefile. Look and rules measured from pictures and tables of the PC version (chao-island.com, and the comments of OpenSA2's chao-stat-x5.c); no file of the PC game is in it. Lettering: `swift tools/panel_art.swift build/art/panel`, then `port/chao_panel_art.inc` (ARGB4444).
- Levels, bars, points and grades lie in `unk_34` and `unk_64` of a Chao's saved record, which no source names. The Dreamcast's points run on beneath, and races use those. A Chao from before gets levels from its points.
- Animal: twice the Dreamcast's number; Drive: three times (24). Garden fruit: 10 a bite. A guess: Chao fruit 60 each. First grades: evenly E to A.
- `tools/chao.sh KINDS...` tests it (letters in `test()`).
- Fixed on the way: a new Chao's colors went to the first one's palette (decompilation, `chao_create` under NONMATCHING), so it stayed black for a while.
- Not tried: real mating (the egg's grades were tried with a test's egg).
- `tools/open_save.py BASE OUT` makes a main save with everything open (180 emblems), for tests: `build/open/SONIC2___S02`, File 02 beside the user's File 01. Tried in the menus: story scenes, stage select, bosses, karts. The load box has CANCEL chosen first; START on a file is for deleting it.
- The cross (`cross()` in `port/hardware.c`): a slant holds 70 ms after one of its two ways lifts, or the player turns some 23 degrees on every release of a slant. `os_buttons` also asks the kernel which buttons are down (EVIOCGKEY), so that a release nobody told us of cannot leave one stuck; the lab has no such list and answers nothing.
- The game takes its dead zone (12) off a stick axis at exactly 0 as well, so "up" on the cross leaned 6 degrees to the left, and the camera made a curve of it. The Makefile's
  `pad.c` patch leaves 0 alone; the recorded demo still plays the same. `SA2_MOVES=1` also logs the camera's and the stick's angle.
- A Chao in a jewel is drawn with `chao_env_texlist` (10 textures) bound, and `chao_bind_palette` then took a hero shape's textures 38 to 52 of it: memory past its end, and a
  crash for a Hero Run on the Miyoo (Dec 30). The Makefile's `palette.c` patch sets palettes only with `chao_body_texlist` bound. The game never takes a jewel off, so
  `CHAO_SHAPE_JEWEL` outlived it in our editor: `rebuild` clears it. Test: `SA2_STAGE=90 SA2_CHAO_TEST=. SA2_CHAO_FORMS=1` (pictures each) goes through all 513 looks.
- Settings (`port/settings.inc`): the main loop stands in `settings_menu`, `pvr_again` draws the last scene anew with the panel over it, sound and game clock held. The Chao menu may
  take SELECT first, a step later, so `menu_asked` counts down. Clock: `cpuclock` by `vfork`, put back in `os_exit` (crashes too; not after a SIGKILL). `.speed` has `trying` set
  while a faster clock runs; still set at the start, it means the last run froze, and the usual clock returns. `SA2_CLOCK_TOOL` for tests. Linux still says 1200 above that: the log's `same work took` tells the truth.
- Anything of ours that draws must set its blending first: the jump ball leaves "add light" behind (the Chao panel turned white).

## Chao races and kindergarten (Dec 29)
- `tools/area.sh NAME AREA CARD KEYS PICTURES` goes straight to the races' hall (5) or the kindergarten (6). `SA2_CHAO_TEST=02` first makes the garden's Chao strong, `12` takes it along held; `SA2_KINDER=ADDRESS:ROOM` opens a room (address of `kinder_request_room` in decimal). `build/leaf` is a card with one Chao.
- The kindergarten's start calls the modem library through pointers to functions, so its stand-ins in `port/os/nothing.c` are pointers too (functions there crashed it). `ntInf*` give an error, not 0: 0 promises an internet account's data.
- After a race the game draws the crabs once more with textures it has let go. The Dreamcast can read address 0; here the Makefile's `njkm.c` patch gives an empty texture instead.
- The panel is not drawn in the kindergarten, where it lay over the menus.
- Test scripts move their last results to `build/old` and delete nothing.
- Compiled files can go stale when a patch or header changes: a clean copy of the project built by `build.sh` is the way to tell.

## Chao options (Dec 29)
- `port/chao_options.inc` (part of `chao_panel.c`): SELECT alone, in a garden. Settings in `saves/.chao` (4 bytes), which the game's card does not list. While it is open `port_pad_taken` keeps the buttons from the game, until all are up.
- Faster skills multiplies in `chao_add_skill` and the panel's `add()`; no old age stops `adult_age` and the lifespan's loss (children still grow up); both by `panel_patch` on `life.c`.
- The editor sets the panel's level and the Dreamcast's points (50 a level), and builds the body anew (`chao_change_form`) for a shape, color or jewel. Color names go by the Dreamcast's `body_palette`.
- No shiny Chao: the Dreamcast never makes their shine (`chao_append_shiny_pass` has no caller). Drawing one reads junk and crashes; calling it hangs on dark shapes, whose parts have no strips.
- Taking a `panel_patch` out of the Makefile leaves its compiled file behind, and it stays in the build: move that file in `build/arm` aside.
- The menu's pages are the table `pages` in `chao_options.inc`; rows are THINGS. Animal parts offer only what the kind has for a child or an adult (three kinds have none), and do not count as animals the Chao was given. "Grow up" sets the evolution to its threshold; the cocoon comes once the Chao rests. New eggs carry the color or jewel in both genes, so their young may inherit it; every egg looks the same until it hatches.
- Test letter `=` keeps the test's Chao before the camera; `chao hatched` in the log gives a newborn's color and jewel.

## Black Market and Chao karate (Dec 30)
- The Dreamcast has neither; both are ours, as pages of the SELECT menu: `port/chao_market.inc`, `port/chao_karate.inc`. No file of a later version is in them; prices, prizes and rules are our own.
- `saves/.chao` is now `struct chao_file` (16 bytes; the old 4 are still read). `port_bank_rings` (hardware.c), called by `save_record_stage`, adds a cleared stage's rings and changes the stock, which is drawn from the count `stock`.
- A fight: the opponent is a Chao without a place in the save, removed afterwards. Both have CHAO_RUNS_BEHAVIOR and CHAO_COLLIDES off and are placed each step; a camera mode of our own is pushed for it. It is held before the player, wherever that is (also in the pool).
- The player's way ahead is (cos, -sin) of ang.y + 0x4000 in the gardens.
- For tests: SA2_RINGS=N, SA2_CLEAR=STEP (wins the stage with 123 rings), and SA2_CHAO_TEST beginning with 2 to get to another garden (SA2_CHAO_AREA) with the Chao.
- The market also buys (half its price) what the player holds: fruit, seeds, hats, eggs; an egg leaves the save too (`chao_remove_resident`). It sells an animal and a Chaos Drive as well.
- Grades change only the points a level is worth; bars and levels do not go by them, nor do the races. Karate goes by the points (a level of grade C is about one).
- Faces: the defaults in the Chao's record; a dark Chao's eyes and a Chaos Chao's face go by the shape. Names: seven letters of the font's codes, the first 0 ends it.
- Smoothing (`doubled` in `port/os/pvr.c`; `SA2_SMOOTH=1` soft, `2` edges): 4 and 7% more instructions; the bands are then shown after all are drawn. Drawing at 400x300 would cost
  25% more, 480x360 63%.
- The Miyoo's screen call waits for the next refresh: a thread of its own turns the page (`turner`), and the beat keeps a third of a refresh ahead of the screen's (`even_steps`). On the
  user's Miyoo, before that, Iron Gate had waits of 50 and 17 ms in turn at an even 30 a second. `SA2_REFRESH=16720` imitates it, `SA2_LOOSE=1` leaves the beat alone.
