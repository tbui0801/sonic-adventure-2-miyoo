# How it works

An emulator pretends to be a Dreamcast and runs the disc's program one instruction at a time. The Miyoo is too slow for that with this game.

This port takes another way. The [decompilation](https://github.com/reshaped/sonic-adventure-2) is the game's program written out again as C code. That code is compiled for the Miyoo's own processor, so the game runs directly. This repository is the part that stands in for the console around it.

```mermaid
flowchart LR
    D[Your disc] --> B[build.sh]
    C[Decompiled game code] --> B
    P[This repository] --> B
    B --> G[A program for the Miyoo]
```

## What stands in for what

| On the Dreamcast | Here | Where |
|---|---|---|
| Graphics chip | A renderer in software | `port/os/pvr.c` |
| Sound chip and its small processor | Both imitated in software | `port/os/aica.c`, `port/os/arm7.h` |
| Music streams | A decoder | `port/os/adx.c` |
| Memory card | A folder on the SD card | `port/card.c` |
| Controller and memory layout | The Miyoo's buttons, and memory at the same addresses | `port/hardware.c` |
| Screen | The Miyoo's screen | `port/os/linux.c` |
| Nothing | Save states | `port/os/state.c` |
| Nothing | Chao panel, market, karate, editor | `port/chao_*` |

## Drawing without a graphics chip

The Miyoo has two processor cores and no 3D hardware, so every pixel is worked out by the processor.

- The 3D is drawn at 320x240 and doubled. Text and the numbers on screen are drawn at the full 640x480, so they stay readable.
- In the stages, one core draws a picture while the other works out the next one.
- Drawing one picture took 51 million instructions on the busier core at first. It now takes about 12 million.

| Doubled 3D, sharp text | A busy scene |
|---|---|
| ![Dry Lagoon](images/dry-lagoon.png) | ![City Escape](images/city-escape-2.png) |

## Keeping it even

An uneven 30 looks worse than a steady one. The game first moved by however much time had passed, which made the steps jump about. Now each picture moves the game by the same two sixtieths of a second, on a fixed beat, and only takes a longer step when it falls behind.

In a test of Sand Ocean in the emulator, the step size changed on 47% of pictures before and 1% after.

Each picture is also shown one screen refresh (17 ms) later than it could be. Before that, one core often had nothing to do while the other worked out the next step, and a picture that took slightly too long missed its turn. Now there is always work for both, and time to spare. On a real Mini Plus, over the same City Escape ride:

| | Before | After |
|---|---|---|
| Average | 25.3 a second | 29.7 |
| Slowest second | 17.8 | 26.0 |

## Finding your way around

| Folder | What is in it |
|---|---|
| `port/` | The stand-in console, and the Chao additions |
| `tools/` | Reading the disc, building, packing, testing |
| `bench/` | Comparing and measuring the renderer |
| `art/` | The icon and the picture for Ports, our own; `tools/art.swift` draws them |
| `external/` | The MP3 decoder; the build puts SH4ZAM here too |
| `docs/` | These pages and their pictures |

The build also makes `disc/`, `decomp/` and `build/`, which are never committed.

For the details and the traps, read the [developer notes](../NOTES.md).
