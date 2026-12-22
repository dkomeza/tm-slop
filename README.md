<img src="assets/icon.svg" width="64" height="64" alt="">

# tm-slop: pocket universe

An artificial-life world for an ESP32-S3 and a 64x32 HUB75 LED panel. It evolves on its own, has an age and a history, and carries on where it left off after a power cut.

## Flash it

1. Open this folder in Arduino IDE. The folder must be named `tm-slop`; the sketch is `tm-slop.ino`.
2. Boards Manager: **esp32** by Espressif.
3. Library Manager: **ESP32 HUB75 LED MATRIX PANEL DMA Display** and **Adafruit GFX Library** (say yes to its dependency, Adafruit BusIO).
4. Set the Tools menu as below, then upload.

| Tools menu | Value |
| --- | --- |
| Board | ESP32S3 Dev Module |
| CPU Frequency | 240MHz (WiFi) |
| Flash Mode | QIO 80MHz |
| Flash Size | 4MB (32Mb) |
| Partition Scheme | Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS) |
| PSRAM | **Disabled** (the panel uses GPIO35 to 37) |
| Arduino Runs On | Core 1 |
| Erase All Flash Before Sketch Upload | **Disabled**, or every upload destroys the universe |
| USB CDC On Boot | Disabled for the UART port, Enabled if you want the serial log on the native USB port |

Everything except the board is the default. The 4MB settings are fine on a module with more flash. Changing the partition scheme later moves the storage area, which loses the universe.

Compiled against two sets of versions:

| | Owner's machine | Newest |
| --- | --- | --- |
| esp32 core | 3.3.3 | 4.0.0 |
| HUB75 library | 3.0.13 | 3.1.3 |
| Adafruit GFX | 1.12.6 | 2.0.1 |
| Adafruit BusIO | 1.17.4 | 1.17.4 |

Pins and panel size are in `config.h`.

## Controls

| Control | Action |
| --- | --- |
| Potentiometer | Brightness |
| Encoder push | Next view. Info views return to the world after two minutes |
| SW1, short press | Throw a meteor: a crater, a shock wave, and a few mutants among the survivors |
| SW1, hold 4 seconds | The sky closes in, then asks `END THIS UNIVERSE?`. **Push the encoder** within 8 seconds to confirm. SW1 or waiting cancels |

Views, in order:

1. **World.**
2. **Chronicle:** universe number, age, era number and name, population, living species.
3. **Last hour:** population as a stream, one column a minute, each band a species in its own colour.
4. **All of time:** the same from the big bang to now. When it fills up, it halves its resolution.
5. **Species:** a spotlight on the five most common species in turn, with name, head count and diet (teal and violet: the two kinds of light, orange: dead matter, red: other cells).

A blinking red pixel in the top right corner means there is no storage partition, so nothing will survive a power cut.

## How the world works

It is particle life with genomes. Up to 600 cells live on a 64x32 torus, usually 100 to 250 of them. Cells attract and repel each other, but the rules are inherited:

- **Genome.** Each species has three kinds of cell. Every kind has a scent and a set of scents it is drawn to or flees. The pull need not be mutual, so chasers, orbiters, rings and self-propelled blobs appear. Genes also set diet, armour, size at division, colour and name.
- **Ecology.** Two colours of light fall in drifting islands and are eaten down by grazers. The dead become detritus, which feeds scavengers. Hunters bite cells that are not close kin. A cell touching the other kinds of its own species lives cheaper, so bodies pay off. Crowding costs energy.
- **Evolution.** About one division in 130 founds a new species with a mutated genome. A new species inherits a drifted colour and a slightly changed name (`LULU`, `LUNU`, `RUNU`). Nothing scores fitness; what divides more than it dies spreads.
- **Eras.** Each era has its own physics and climate: interaction range, friction, light, currents. An era lasts two to eight hours, then turns under an aurora while the laws blend over two minutes.

What keeps it from settling:

- Disease grows with a species' share of the population, so no winner lasts.
- Few cells means rich soil and poor hunting; many cells means worn soil.
- Comets arrive every 20 to 70 minutes, most carrying foreign life descended from the fossil record of past successful species.
- Ten minutes of dullness (nothing moving, one species above 72%, or no newcomer in an hour) ends the era early.
- Below 40 cells, comets come until life takes hold. Below 26, a new era begins.

## What to expect

- **First minute:** a white flash and shock rings, then ten random species fly outwards and sort themselves into swarms and clumps. Many starve; a dip in numbers here is normal.
- **First hour:** the survivors diversify. New colours appear every few minutes, a comet or two lands, and you may see the first hunters or an early change of era.
- **After days:** dozens of eras, thousands of species, and creatures unrelated in shape or colour to the first ones. Quiet, sparse periods and crashes are part of it.

## What the simulation runs showed

Five universes ran on a desktop for 4.0 to 4.6 simulated days each (21 days in total):

- None died out. Hourly mean population stayed between 73 and 269 cells (average 163 to 175); the lowest moment was 28.
- Three to four species of five or more cells coexist at a time. 1,400 to 2,000 new ones are founded per day, nearly all short-lived.
- The era changed 22 to 29 times per universe. About three in five ended of old age, nearly all the rest from stagnation.
- Hunting happened in 72 to 93% of hours. The world was nearly motionless in 0 to 4% of them.
- The average genome stayed well away from anything seen more than three hours earlier, right to the end. That distance rose over the run in three universes and fell in two; brief near-returns to an earlier state happened in two.

Killing every cell by hand was tested separately: life came back each time, with a new era. Months have not been simulated, and none of this has been confirmed on the panel yet.

## Persistence and flash wear

A checkpoint holds everything: cells, genomes, fields, charts, fossils, random generator. It is about 15 KB (18.4 KB at most).

- **When:** every 10 minutes, plus soon after a big bang or a new era, never less than a minute apart. A power cut costs at most about 10 minutes. Age counts time lived, not time switched off.
- **Where:** raw in the `spiffs` partition, as a ring of 70 slots of 20 KB. Each checkpoint takes the next slot, so wear is perfectly even.
- **Safety:** the slot is erased, written, read back and checked, and only then is its header written, with checksums. Whatever interrupts a write, the previous 69 checkpoints are untouched and the newest good one is loaded.
- **Budget:** 144 checkpoints a day, about 3 MB. Each sector is erased about twice a day, or 750 times a year. Flash is rated for about 100,000 erases, so the limit is over 100 years away. Era changes add a few percent.
- **Side effect:** flash operations pause both cores. They are spread out as one small operation every 0.1 seconds, so the five sector erases may each drop a few frames. The panel itself keeps refreshing.

Uploading a new build keeps the universe, unless `SAVE_VERSION` in `src/universe.cpp` changed; in that case a new universe starts.

## Memory at start-up

With HUB75 library 3.0.13, the panel at 10-bit colour takes 65,536 bytes: 32 rows of 1,280 and two descriptor lists of 12,288. The map file of the 3.3.3 build leaves 201 KB of heap in three regions (146, 22 and 33 KB), of which about 165 KB should still be free when the panel starts.

That release crashes inside `begin()` if its second list does not fit. The sketch therefore makes the same allocations first, with 20 KB to spare, frees them, and only then starts the panel. If they fail it tries 8 and then 6 bits. If nothing fits, it leaves the panel off and repeats the reason over serial. Heap is printed before and after the panel starts, and again once everything runs.

## Code

| File | Contents |
| --- | --- |
| `tm-slop.ino` | Hardware: panel, buttons, flash partition, the two cores |
| `src/universe.*` | The simulation, with save and load |
| `src/renderer.*` | Views, trails, glow, text |
| `src/checkpoint.*` | The flash ring |
| `src/panel_curve.h` | Corrects uneven brightness steps in HUB75 library 3.0.x |
| `host/` | Desktop tools; Arduino IDE ignores this folder |

Everything in `src/` is plain C++ and runs on a desktop:

```sh
SIM="src/universe.cpp src/renderer.cpp"
g++ -O2 -march=native host/sim.cpp $SIM -o /tmp/sim
mkdir -p /tmp/frames && /tmp/sim 1 2 60 /tmp/frames 180   # seed 1, 2 days, log hourly, a frame every 3 h
python3 host/report.py sim.log...   # summarise saved output of sim
python3 host/sheet.py /tmp/sheet.png 6 5 /tmp/frames/*.ppm

g++ -O2 host/views.cpp $SIM -o /tmp/views && /tmp/views 1 30 /tmp/frames
g++ -O2 host/test_checkpoint.cpp src/checkpoint.cpp src/universe.cpp -o /tmp/tc && /tmp/tc
g++ -O2 host/test_extinction.cpp src/universe.cpp -o /tmp/te && /tmp/te
g++ -O2 host/test_panel_curve.cpp -o /tmp/tp && /tmp/tp
```

Over serial (115200 baud) the board reports population, frame rate, step and draw times, brightness and free heap every 10 seconds.
