# Sonic Adventure 2 on the Miyoo Mini Plus

<p align="center"><img src="docs/images/city-escape-front.png" width="420" alt="City Escape on a Miyoo Mini Plus"></p>

The Dreamcast game, running directly on the Miyoo. It is not an emulator.

| | | |
|---|---|---|
| ![Metal Harbor](docs/images/metal-harbor.png) | ![Radical Highway](docs/images/radical-highway.png) | ![Sand Ocean](docs/images/sand-ocean.png) |
| ![King Boom Boo](docs/images/boss-king-boom-boo.png) | ![Kart race](docs/images/kart-rouge.png) | ![Chao race](docs/images/race-podium.png) |

## Get it running

You need a Miyoo Mini Plus with Onion, [Docker](https://www.docker.com/) on your computer, and **your own US disc** as an image file.

1. Run `./build.sh "Sonic Adventure 2 (USA).chd"`
2. Copy everything inside `build/card` to your Miyoo's SD card.
3. Start it from **Ports**.

Keep `build/card` to yourself: it has your disc's files in it.

## Read more

- [Playing](docs/playing.md): buttons, saves, frame rate, smoother edges
- [Chao World](docs/chao.md): stat panel, Black Market, karate, Chao editor
- [Screenshots](docs/screenshots.md): stages, bosses, karts, Chao
- [Building](docs/building.md): disc formats, and what to do if it stops
- [How it works](docs/how-it-works.md): how a Dreamcast game runs on a Miyoo
- [Testing](docs/testing.md): running it without a Miyoo
- [Developer notes](NOTES.md): the full technical log

Not connected with SEGA. Nothing of the game itself can be downloaded here, apart from the screenshots. [More on rights](docs/building.md#rights).
