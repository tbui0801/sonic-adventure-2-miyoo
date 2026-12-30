# Sonic Adventure 2 on the Miyoo Mini Plus

Runs the Dreamcast version of Sonic Adventure 2 on a Miyoo Mini Plus with Onion, as a program of its own and not in an emulator. **Bring your own disc**: nothing of the game is in here.

It works by compiling the [decompilation](https://github.com/reshaped/sonic-adventure-2) for the Miyoo's ARM processor. What this repository adds is the console around it: the graphics chip drawn in software, the sound chip, the memory card, buttons, save states, and the PC version's Chao stat panel.

## Build it

You need [Docker](https://www.docker.com/), about 10 GB of free space, and an image of the **US** disc you own (`.gdi`, `.cue`, `.chd`, `.7z` or `.zip`; not `.cdi`).

```sh
./build.sh "Sonic Adventure 2 (USA).chd"
```

Or put the image into the folder `disc/` and run `./build.sh`. It checks the disc, fetches the decompilation and SH4ZAM, takes the game's data off the disc, and compiles. If it stops, run it again: it goes on where it was.

Then copy what is in `build/card` onto the root of the Miyoo's card. That folder has your disc's files in it, so keep it to yourself.

## Play

Start it from **Ports**; Onion's Game Switcher only knows games started there.

| Button | |
|---|---|
| D-pad | move |
| A | jump |
| B | action |
| X, Y | the console's X and Y |
| L, R | turn the camera |
| MENU | keep your place and leave |
| POWER | keep your place and sleep |
| SELECT, in a Chao garden | The Black Market (its rings come from cleared stages), Chao karate, and the Chao options: faster skills, no old age, a Chao editor (L and R turn its pages: skills, grades, name, looks and face, animal parts, new eggs). All off at first |
| SELECT + START, held for a second | leave without keeping your place |

Your saves are in `App/SonicAdventure2/saves`. A place kept with MENU or POWER only loads in the build it was made with; normal saves carry over.

`python3 tools/open_save.py SONIC2___S01 SONIC2___S02` makes a second save file with everything unlocked.

## What works

Menus, all three stories, every one-player stage, bosses, karts and Chao World start and run, at about 25 to 50 pictures a second. Missing: the films (they are skipped), reverb, shadows. The four beginner Chao races and the kindergarten's rooms work; its online board stays closed. Not tried: two-player, a Party Race, the later Chao races.

How it is made, and how to test it: [NOTES.md](NOTES.md).

## Rights

Not connected with SEGA. Sonic Adventure 2 is SEGA's. The decompilation has no license, so its code is not in here; `build.sh` fetches it from its authors. `external/minimp3` is CC0.

## Smoother edges

L + SELECT smooths the 3D: along edges only, softly all over, or not at all, which is the usual. It costs some speed.

## Frame rate

SELECT shows or hides the frame rate, a graph of the last frames (green at 26 or more, yellow, red under 20; the line is 30) and the longest wait for one (in Chao World, SELECT opens the Chao options instead). R + SELECT switches between
a steady 30 frames a second, which is the usual, and as many as the Miyoo manages, marked F.
