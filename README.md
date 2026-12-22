<img src="assets/icon.svg" width="64" height="64" alt="">

# tm-slop: Doom on a 64x32 LED matrix

Created in [T3 Code](https://t3.codes).

Doom (the real engine, first episode) on an ESP32-S3-DevKitC with a 64x32 HUB75
panel. Without PSRAM, without an SD card. It starts with the title and the
original demos; press a button to play. There is no sound.

The game data is not in this repository. You need your own `DOOM1.WAD`, the
shareware version of Doom 1.9 (4,196,020 bytes, MD5
`f0cefca49926d00903cf57551d901abe`).

## Install

1. **Get the branch**: `git switch doom` and `git pull`. The folder must be
   called `tm-slop`.
2. **Convert the game data.** Copy `DOOM1.WAD` into this folder, then run

   ```
   python3 tools/make_wad.py
   ```

   (Windows: `py tools\make_wad.py`.) This writes `src/doom/doom_wad_data.c`,
   which is compiled into the sketch. Once is enough. Git ignores both files.
3. **Open `tm-slop.ino`** in Arduino IDE. If it was open during step 2, close
   and reopen it.
4. **Install** in Boards Manager and Library Manager:

   | | Version on the owner's machine | Also compiles with |
   |---|---|---|
   | esp32 by Espressif Systems | 3.3.3 | 4.0.0 |
   | ESP32 HUB75 LED MATRIX PANEL DMA Display | 3.0.13 | 3.1.3 |
   | Adafruit GFX Library | 1.12.6 | 2.0.1 |
   | Adafruit BusIO | 1.17.4 | 1.17.4 |

5. **Set the Tools menu.** Select the board **ESP32S3 Dev Module**, which resets
   the menu to its defaults. Then change one entry:

   | Entry | Value |
   |---|---|
   | **Partition Scheme** | **Custom** (last in the list) |
   | PSRAM | Disabled (default; must stay so, the panel uses its pins) |
   | Flash Size | 4MB (default) is enough. 8MB or 16MB also work if the module has it |
   | USB CDC On Boot | Disabled (default) |
   | CPU Frequency, Flash Mode, the rest | default (240MHz, QIO 80MHz) |

   "Custom" makes the IDE use `partitions.csv` from this folder. With any other
   scheme the build stops with "text section exceeds available space in board".
6. **Upload.** The sketch is 3.9 MB, so this takes a minute or two.

## What you should see

The title picture for a few seconds, then it melts away into the first demo.
Health is at the bottom left, ammunition at the bottom right. The demos and the
title repeat until somebody presses a button.

`NO GAME DATA` on the panel means that step 2 was skipped. Other errors are
shown on the panel too, and repeated on the serial port every 5 seconds.

## Controls

On the board, any button starts a new game (E1M1, second easiest skill):

| Control | Does |
|---|---|
| Knob | Turn, like a steering wheel. At either end stop it keeps turning |
| Encoder push | Walk forward. Tap, then hold: walk backwards |
| SW1 | Fire. When dead: restart the level. Skips the score screens |
| Walk into it | Opens doors and presses switches |

If the view turns on its own, JP2 is probably not fitted: set `USE_KNOB` to 0 in
`config.h`. If it turns the wrong way, set `KNOB_REVERSED` to 1.

For everything else open a serial terminal at 115200 baud on either USB socket.
Keys must be sent as they are typed, so use PuTTY, `screen` or
`python3 -m serial.tools.miniterm`; the IDE's Serial Monitor sends only after
Enter.

| Key | Does |
|---|---|
| `w` `s` or cursor up/down | Walk, move in menus |
| `a` `d` or cursor left/right | Turn |
| `q` `e` | Step sideways |
| `f` | Fire; back in menus |
| Space or Enter | Use, open; select in menus |
| `m` | Menu: new game with skill, options, load, save |
| `t` or Tab | Map |

A terminal does not report when a key is released, so a key counts as held for a
moment after its last repeat.

## Reporting a problem

Open the serial port at 115200, press RST and copy everything from the first
`[boot]` line to the second `[stat]` line. A `[stat]` line comes every 10
seconds:

```
[stat] E1M5 demo fps 30.0 zone 118000 peak 122000 heap 60000 min 58000 largest 30000 stack 7000
```

(The numbers here are only an example.) `fps` is the frame rate, `zone` and
`peak` the game's own memory out of 196608 bytes, `heap` what is left for
everything else, and `stack` the unused part of the game's stack.

## How it works

- `tm-slop.ino`: panel, buttons, knob, serial port, saves (in NVS).
- `config.h`: pins, brightness, knob settings. Keep `PANEL_BRIGHTNESS` low
  unless the panel has its own 5 V supply.
- `src/doom/`: the engine. It draws 128x64 pixels, `panel_view.c` averages them
  down to 64x32 and draws menus, texts and status in a 3x5 font. Level data stays
  in flash; everything else lives in one 192 KB block.
- `tools/host/`: runs the same engine on a Linux PC and writes the panel frames
  to a PNG. See the top of `main.c`.

A gamepad page over Wi-Fi was left out: Wi-Fi does not fit into the memory that
the game leaves free.

## Licence

`src/doom` is free software under the GNU General Public License, version 2 or
later, see [src/doom/LICENSE](src/doom/LICENSE). As the engine is compiled into
the sketch, the program as a whole can only be passed on under that licence.

It comes from Doom by id Software, by way of PrBoom (its authors are named in the
source files), [GBADoom](https://github.com/doomhack/GBADoom) by doomhack, and
the ESP32 version of it in [cyd-doom](https://github.com/HenrysCat/cyd-doom)
(commit 1c58bf4). `tools/make_wad.py` follows GbaWadUtil from GBADoom.

Doom's levels and graphics belong to id Software and are not covered by the GPL.
Do not publish `DOOM1.WAD`, `doom_wad_data.c` or a compiled sketch from this
repository.
