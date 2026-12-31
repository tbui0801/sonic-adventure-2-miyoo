# Sonic Adventure 2 on the Miyoo Mini Plus

<p align="center"><img src="docs/images/city-escape-front.png" width="420" alt="City Escape on a Miyoo Mini Plus"></p>

The Dreamcast game, running directly on the Miyoo. It is not an emulator.

**This is a beta.** The stages, bosses and Chao World run, but nobody has played it from start to finish on this version yet. Films, reverb and some shadows are missing. Save normally and often.

| | | |
|---|---|---|
| ![Metal Harbor](docs/images/metal-harbor.png) | ![Radical Highway](docs/images/radical-highway.png) | ![Sand Ocean](docs/images/sand-ocean.png) |
| ![King Boom Boo](docs/images/boss-king-boom-boo.png) | ![Kart race](docs/images/kart-rouge.png) | ![Chao race](docs/images/race-podium.png) |

## Get it running

You need a Miyoo Mini Plus with Onion, [Docker](https://www.docker.com/) on your computer, and **your own US disc** as an image file.

1. Run `./build.sh "Sonic Adventure 2 (USA).chd"`. It takes a while: about 40 minutes on the Mac it was tried on, longer the first time.
2. Copy everything inside `build/card` to your Miyoo's SD card.
3. Start it from **Ports**.

Keep `build/card` to yourself: it has your disc's files in it.

## How it differs from the other versions

This is the **2001 Dreamcast game**, not the later *Battle* version that the GameCube and PC releases are built on. The stages, gardens and story are the Dreamcast's.

| | This port | Dreamcast (2001) | GameCube, *Battle* (2002) | PC (2012) |
|---|---|---|---|---|
| Picture | 3D at 320x240, text at 640x480 | 640x480 | Some sharper textures, brighter colours | HD and widescreen; some cutscenes stay 4:3 |
| Frame rate | A steady 30; 60 in lighter scenes, if you overclock | Made for 60 | Made for 60 | 60 |
| Controls | D-pad only | Analog stick | Analog stick | Analog stick or keyboard |
| Keep your place anywhere | Yes | No | No | No |
| Two-player | Not tested | Yes | Yes, with more maps and characters | Yes; the *Battle* extras are paid DLC |
| Chao stats on screen | Yes, added here | Only on the memory card's own screen (VMU) | Yes | Yes |
| Black Market | Added here, with our own stock and prices | Online only, now closed | In the kindergarten | In the kindergarten |
| Chao karate | Added here, with our own rules | No | Yes | Paid DLC |
| Chao editor | Yes, off at first | No | No | No, only with other tools |
| Chao on the go | No | VMU | Game Boy Advance | No |

**Still missing compared with the Dreamcast:** films (they are skipped), reverb, some shadows, and everything that needed the VMU or the internet.

**Changed from the Dreamcast:** straight on the d-pad is now really straight. The original leans about 6 degrees when a stick is at exactly zero, which a real stick almost never is.

Sources for the other versions: [Wikipedia](https://en.wikipedia.org/wiki/Sonic_Adventure_2), [Chao Island](https://chao-island.com/guides/sonic-adventure-2/version-differences/), [Steam](https://store.steampowered.com/app/213610/Sonic_Adventure_2).

## Read more

- [Playing](docs/playing.md): buttons, saves, frame rate, smoother edges
- [Chao World](docs/chao.md): stat panel, Black Market, karate, Chao editor
- [Screenshots](docs/screenshots.md): stages, bosses, karts, Chao
- [Building](docs/building.md): disc formats, and what to do if it stops
- [How it works](docs/how-it-works.md): how a Dreamcast game runs on a Miyoo
- [Testing](docs/testing.md): running it without a Miyoo
- [Developer notes](NOTES.md): the full technical log

The port's own code is under the [MIT license](LICENSE); the game and the screenshots of it are SEGA's. Not connected with SEGA. Nothing of the game itself can be downloaded here, apart from the screenshots. [More on rights](docs/building.md#rights).
