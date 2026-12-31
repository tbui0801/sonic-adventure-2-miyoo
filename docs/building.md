# Building

## What you need

- [Docker](https://www.docker.com/), running. Everything else is set up inside it.
- About 10 GB of free space.
- An image of the **US** Dreamcast disc you own: `.gdi`, `.cue`, `.chd`, `.7z` or `.zip`. A `.cdi` will not do.

## Build

```sh
./build.sh "Sonic Adventure 2 (USA).chd"
```

Or put the image into a folder called `disc` and run `./build.sh`.

The script checks the disc, fetches the decompilation, takes the game's data off your disc, compiles everything, and packs it into `build/card`.

It took 38 minutes on the Mac it was tried on, with the container already made; the first time takes longer. Most of that is step 4 of 7, which counts to 68.

If it stops, run it again. It goes on where it was. `JOBS=2 ./build.sh` is easier on a small computer.

## Put it on the Miyoo

1. Put the Miyoo's SD card into your computer.
2. Copy everything inside `build/card` to the top level of the card. When updating, merge the folders, and do not delete `App/SonicAdventure2/saves`.
3. Eject the card, put it back, and start the game from **Ports**.

## If something goes wrong

| What you see | What to do |
|---|---|
| "Docker is not running" | Start Docker, then try again |
| "no usable disc image" | Check that it is the US disc and one of the formats above |
| It stops halfway | Run `./build.sh` again; the logs are in `build/log` |
| MENU or POWER did not bring your place back after an update | Expected: a kept place only fits its own build. Normal saves still load |

## Rights

- Not connected with SEGA. Sonic Adventure 2 belongs to SEGA.
- No game code or game data is in this repository. The screenshots show SEGA's game.
- The [decompilation](https://github.com/reshaped/sonic-adventure-2) gives no license for the game's code, only for its tools and engine (MIT). None of its files are in here; `build.sh` fetches them from its authors, along with [SH4ZAM](https://github.com/gyrovorbis/sh4zam).
- This port's own code is under the [MIT license](../LICENSE). That covers neither the game, nor the screenshots of it, nor the decompilation.
- `external/minimp3` is CC0.
- `build/card` contains your disc's files. Do not share it.
