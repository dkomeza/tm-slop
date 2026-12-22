<img src="assets/icon.svg" width="64" height="64" alt="">

# tm-slop: Wi-Fi aquarium

Created in [T3 Code](https://t3.codes).

An ESP32-S3 driving a 64x32 HUB75 LED matrix as an aquarium whose creatures are the real 2.4 GHz Wi-Fi devices around it.

![Four simulated frames of the tank](assets/preview.png)

*Simulated frames, not a photo of the panel.*

| In the air | In the tank |
| --- | --- |
| A device (phone, laptop, bulb...) | A fish. Species, colours and pattern come from a hash of its address, so the same address is always the same fish. |
| Stronger signal | Bigger fish, further to the front |
| More traffic | Swims faster, blows more bubbles |
| Randomised (private) address | Translucent ghost fish |
| Goes quiet | Swims off after 90 s (25 s if only one to three frames were heard) |
| An access point | A coral, coloured by a hash of the network name, taller when near, tips light up with traffic |
| A deauthentication frame | A shark, at most one every 30 s |
| More than 18 devices | The nearest and busiest are fish, the rest drift by as plankton specks |

Phones change their private address now and then, and use fresh ones while scanning. Each new address is a new ghost, so the ghost count is not a head count.

## Build

1. Open this folder in Arduino IDE (the sketch is `tm-slop.ino`; keep the folder name `tm-slop`).
2. Boards Manager: install **esp32** by Espressif. Compiles with 3.3.3 and 4.0.0.
3. Library Manager: install **ESP32 HUB75 LED MATRIX PANEL DMA Display** (compiles with 3.0.13 and 3.1.3) and **Adafruit GFX Library** (1.12.6 or 2.0.1), accepting its dependency **Adafruit BusIO**. Wi-Fi support ships with the esp32 core.
4. Tools menu:

   | Setting | Value |
   | --- | --- |
   | Board | ESP32S3 Dev Module |
   | PSRAM | **Disabled** (the panel uses GPIO35-37) |
   | Partition Scheme | Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS) |
   | Flash Size | 4MB (32Mb), also fine on a module with more |
   | CPU Frequency | 240MHz (WiFi) |
   | Arduino Runs On | Core 1 |
   | Events Run On | Core 1 |
   | USB CDC On Boot | Disabled for serial output on the "UART" USB port, Enabled for the "USB" port |

   Everything else stays at its default.
5. Upload. The serial monitor runs at 115200 baud.

## Controls

| Control | Action |
| --- | --- |
| Potentiometer | Brightness |
| Encoder push | Next view: aquarium, radar, statistics. Needs a jumper on **JP6 pins 9-10** |
| SW1, short press | Feed the fish |
| SW1, two quick presses | Next view, like the encoder push |
| SW1, hold 1 s | Release the shark, without waiting for a real deauthentication frame |

The other switches and the encoder rotation share pins with the panel and do nothing.

## What you should see

- Right after power-up: blue water with light rays, and a bare sandy bottom.
- Within a few seconds: corals grow out of the sand and fish swim in from the sides. The radio needs about 2.5 s for one round of all 13 channels.
- Radar: the board is the white square, distance from it is signal strength, the direction means nothing. Dots are devices, crosses are networks. On the right are the fish, ghost and coral counts, and the traffic on channels 1 to 13.
- Statistics: the same counts, frames heard per second, and `SHARKS`, the number of deauthentication frames since power-up. Access points send some in normal operation, so a shark does not have to mean an attack.
- On serial: the panel refresh rate once, then every 10 s a line with frame rate, frame time and counts.

If something is off:

| Symptom | Try |
| --- | --- |
| Water but no creatures | Look for `Radio:` lines on serial; the statistics view shows whether any frames arrive |
| `RADIO FAILED` on the panel | The reason is on serial |
| Brightness wanders by itself | The potentiometer jumper JP2 is missing: fit it, or set `USE_POT` to 0 in `config.h` |
| Encoder push does nothing | Fit the jumper on JP6 pins 9-10, and only that one: the other four JP6 pairs must stay open for the panel. Serial prints `Encoder pushed` when the push arrives |
| Flicker | Set `PANEL_COLOR_DEPTH` to 8 in `config.h` |
| Want to rule out the radio | Set `AQUARIUM_DEMO` to 1 for an invented population |

A full white 64x32 panel draws about 4 A. The tank is mostly dark blue and stays far below that, and the potentiometer tops out at `PANEL_BRIGHTNESS_MAX` (140 of 255).

## Privacy

The radio only listens: it runs without a station or access point and never transmits. It uses frame headers and, in beacons, the network name. Both are hashed the moment a frame arrives (`src/frame.cpp`) and the originals are not kept, not even in RAM. The hashes live in RAM until a device is forgotten or the power goes. Nothing about devices is written to flash, and serial shows only totals.

## Code

- `tm-slop.ino`: panel setup, inputs and the 40 fps frame loop, on core 1.
- `src/radio`: receive-only sniffer and channel hopping, on core 0.
- `src/frame`, `src/devices`: header parsing and the device table.
- `src/aquarium`, `src/creatures`, `src/views`: everything that is drawn.
- `config.h`: pins and all settings.

Everything except the sketch and `src/radio` also runs on a desktop. `tools/sim/sim.sh` renders PNG contact sheets of each view into `build/sim`, and `tools/sim/test.sh` runs the checks. Both need g++; the first also needs python3.
