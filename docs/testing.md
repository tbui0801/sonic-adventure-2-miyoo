# Testing without a Miyoo

After `build.sh` has run once, the game also runs on a computer, in Docker, through an emulator of the Miyoo's processor.

## Quick runs

```sh
tools/make.sh all                                    # compile after a change
tools/try.sh 30 SA2_STAGE=13 SA2_CHARACTER=0          # City Escape as Sonic; pictures in build/shots
tools/sweep.sh "13:0 11:7 90:0"                       # several stages, three at a time
sh tools/story.sh                                    # every cutscene
```

These scripts are written for a Mac (they use `caffeinate` to keep it awake). Do not compile while a test is running.

`bench/bench.sh` compares the renderer with its first version and counts instructions. It also needs the `miyoo-lab` container, a separate project, and scenes kept with `SA2_KEEP`; the [developer notes](../NOTES.md) explain it.

## Useful settings

| Setting | What it does |
|---|---|
| `SA2_STAGE=N` | Go straight to a stage |
| `SA2_CHARACTER=N` | 0 Sonic, 1 Shadow, 4 Knuckles, 5 Rouge, 6 Tails, 7 Eggman |
| `SA2_KEYS=up:200-900,a:400-900/50` | Press buttons, counted in pictures; `/50` presses again every 50 |
| `SA2_FINE_SHOTS=1` | Keep screenshots at 640x480 |
| `SA2_RATE=1` | Show the frame rate graph |
| `SA2_SMOOTH=1` or `2` | Smoothing: soft, or edges |
| `SA2_SLOW=N` | Draw everything N times, to act like a slower machine |

Some stage numbers: 13 City Escape, 10 Metal Harbor, 11 Iron Gate, 21 Sand Ocean, 14 Radical Highway, 50 Big Foot, 70 and 71 karts, 90 Chao World. A stage needs a character who belongs in it; the wrong one can crash.

## What the emulator can and cannot tell

- It shows whether the picture is right and whether the game crashes.
- Its speed says little about the Miyoo's. Count instructions with `bench/bench.sh` instead, or use a real one.
- On the Miyoo, the app's `log.txt` gets a line about speed every 60 pictures.

What has been tested and what has not is in the [developer notes](../NOTES.md).
