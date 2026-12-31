# Playing

![Title](images/title.png)

Start the game from **Ports**. Onion's Game Switcher only knows games that were started there.

## Buttons

| Button | What it does |
|---|---|
| D-pad | Move |
| A | Jump |
| B | Action |
| X, Y | The Dreamcast's X and Y |
| L, R | Turn the camera |
| START | Pause |
| MENU | Keep your place and leave |
| POWER | Keep your place and sleep |
| SELECT | Open the [settings](#settings). In a Chao garden: open the [Chao menu](chao.md) |
| R + SELECT | Change the pace: steady 30, steady 60, or fast |
| L + SELECT | Open the settings, in a Chao garden too |
| SELECT + START, held for a second | Leave **without** keeping your place |

## Settings

The game stands still while they are open, and most changes show at once behind them. Up and down choose, left and right change, B closes. Your choices are remembered.

![The settings](images/settings.png)

| Setting | What it does |
|---|---|
| Frame rate | Shows or hides the [graph](#frame-rate) |
| Smoothing | [Smoother edges](#smoother-edges): off, edges, soft |
| Pace | [Steady 30, steady 60, or fast](#pace) |
| Clock speed | 1200 MHz is normal. Up to 1800 is overclocking: more heat, less battery, and not every Miyoo is stable there. Go up a step at a time. It takes effect when you close the settings |
| Temperature | The processor's, only to read |

The clock goes back to normal when you leave the game. If a run with a faster clock freezes or crashes, the next start uses the normal one again. It needs Onion's own `cpuclock` tool.

## Saves

- Normal saves are in `App/SonicAdventure2/saves` on the card. They carry over when you install a newer build.
- A place kept with MENU or POWER only opens in the build that made it. Save normally before you update.
- Want everything unlocked? With a copy of your save on the computer, `python3 tools/open_save.py SONIC2___S01 SONIC2___S02` makes a second save file with every stage open.

## Frame rate

The settings can show a small graph in the corner. Both of these were taken on a real Mini Plus:

| City Escape | Iron Gate |
|---|---|
| ![City Escape with the graph](images/real-city-escape.png) | ![Iron Gate with the graph](images/real-iron-gate.png) |

- The top number is frames a second. The bottom one is the longest wait for a frame, in milliseconds.
- Green is 26 or more, yellow is in between, red is under 20. The line marks 30.
- **F** marks the fast pace.

### Pace

| | What it does |
|---|---|
| Steady 30 | An even 30. The usual one |
| Steady 60 | An even 60 where the scene is light enough, an even 30 where it is not. Made for a clock speed of 1800 MHz |
| Fast | As many as it can, but less evenly |

Steady 60 does not mean 60 everywhere. On a real Mini Plus at 1800 MHz, a City Escape ride ran at 60 for about a quarter of the time and averaged 36.5. Metal Harbor stayed at 30 nearly throughout. Fast averaged 45 in City Escape, going up and down between 33 and 55.

At the normal clock and Steady 30, City Escape, Sand Ocean and Iron Gate hold 30 nearly all the time. The slowest second in a full City Escape ride was 26.

## Smoother edges

The 3D is drawn at 320x240 and doubled to fill the screen. Smoothing, in the settings, softens the steps that leaves. It is off at first, and your choice is remembered.

From left to right: off, soft, edges.

![Sonic, three ways](images/smoothing-sonic.png)
![Eggman, three ways](images/smoothing-eggman.png)

On a real Mini Plus, City Escape still held 30 with edges on, though both cores worked about 14% more. Soft has not been measured there.

## What works

| Works | Missing | Not tried yet |
|---|---|---|
| Menus, saving, all three stories and their cutscenes | Films (they are skipped) | Two-player |
| Every one-player stage, boss and kart race starts and runs | Reverb | Party Race and the later Chao races |
| Chao gardens, kindergarten, the four beginner races | Some shadows | Every stage played to its end |
| Music, voices and sound effects | The kindergarten's online board | |
