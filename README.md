<img src="assets/icon.svg" width="64" height="64" alt="">

# tm-slop: party console

Created in [T3 Code](https://t3.codes).

An ESP32-S3 drives a 64x32 HUB75 LED panel and turns it into a games console
for a whole room. The board opens its own Wi-Fi network; anybody who joins it
gets a controller page on their phone (no app, no internet, no account) and
plays on the panel with everybody else:

1. **Snake** for up to 8 players at once. Wrap-around field, eat to grow,
   make the others crash into you. Two-minute rounds; bots keep it lively
   when only one or two people are playing.
2. **Paint**, a shared live canvas: everybody draws on the wall at the same
   time, with an ink limit so no single person can wipe it.
3. **Tron** light cycles, five quick rounds, last one alive wins the round.

People can join and leave at any time. Games are picked by voting from the
phones, or with the buttons on the board.

Everything is in the firmware: the controller page is embedded (gzipped) in
the sketch, there is no filesystem upload and nothing to configure.

> **Status: compiled and simulated, not yet run on the real board.** The
> firmware builds for the board, and the game logic, panel rendering, network
> server and controller page were tested on a PC (see [Development and
> tests](#development-and-tests)). Wi-Fi, the captive-portal pop-ups on real
> phones, the panel itself and the memory headroom have **not** been tried on
> hardware. See [Not tested on hardware](#not-tested-on-hardware) for what to
> check first.

## Build and upload (Arduino IDE)

1. Open this folder in the Arduino IDE. The sketch is `tm-slop.ino`; the rest
   of the code is in `src/` and is compiled automatically.
2. **Boards Manager:** install **esp32** by Espressif Systems.
3. **Library Manager:** install
   - **ESP32 HUB75 LED MATRIX PANEL DMA Display** (by mrcodetastic)
   - **Adafruit GFX Library** (it pulls in **Adafruit BusIO**)

   Nothing else is needed. The Wi-Fi access point, web server, WebSocket and
   DNS code use only what ships with the ESP32 core.
4. Set the **Tools** menu as below, pick the port, upload.

### Tested versions

| | ESP32 core | HUB75 library | Adafruit GFX | Adafruit BusIO | Result |
|---|---|---|---|---|---|
| Primary | **3.3.3** | **3.0.13** | **1.12.6** | **1.17.4** | compiles, 0 warnings in the sketch |
| Also | 4.0.0 | 3.1.3 | 2.0.1 | 1.17.4 | compiles |

Build size with the primary set: **1,015,991 bytes of flash (77 % of the
1.2 MB app partition), 109,384 bytes of static RAM.**

### Tools menu (as it appears with ESP32 core 3.3.3)

Only the first two differ from what you may have selected for other boards;
the rest are the defaults for this board entry.

| Setting | Value |
|---|---|
| Board | **ESP32S3 Dev Module** |
| PSRAM | **Disabled** |
| Partition Scheme | Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS) |
| Flash Size | 4MB (32Mb) (fine even though the module has more) |
| Flash Mode | QIO 80MHz |
| CPU Frequency | 240MHz (WiFi) |
| Arduino Runs On | Core 1 |
| Events Run On | Core 1 |
| USB CDC On Boot | Disabled |
| USB Mode | Hardware CDC and JTAG |
| Upload Mode | UART0 / Hardware CDC |
| Upload Speed | 921600 |
| Core Debug Level | None |
| Erase All Flash Before Sketch Upload | Disabled |
| USB Firmware MSC On Boot, USB DFU On Boot, JTAG Adapter, Zigbee Mode | Disabled |

With **USB CDC On Boot: Disabled** the status messages come out of the
DevKitC's **UART** USB port at **115200 baud**. "Arduino Runs On: Core 1"
matters: the game loop and panel run on core 1, Wi-Fi and the network task
on core 0, so they do not hold each other up.

Command line equivalent (this is the build that was checked):

```
arduino-cli compile -b esp32:esp32:esp32s3:PSRAM=disabled --warnings default .
```

## What you should see when it works

**On the panel**, within about two seconds of power-up: the word `PARTY` in
yellow, then the join screen: a QR code on the left, `JOIN WIFI PARTY` on the
right and a row of eight small seat markers along the bottom. While nobody is
connected the join screen alternates with a demo of four bot snakes (with
`WIFI: PARTY` along the bottom).

**On Serial** (115200 baud):

```
[mem] at start               free ......  largest block ......  min ever ......  | DMA-capable: ...
[mem] panel: 6-bit colour, double buffered: 32 x 768 + 2 x 6144 = 36864 bytes, about 211 Hz refresh
[mem] panel running          free ......
Potentiometer: pulled low ..., pulled high ... -> in use for brightness
DHCP lease time 5 min: ESP_OK, restart: ESP_OK
Wi-Fi "PARTY" (open) on channel 6, console at http://4.3.2.1/
[mem] wifi access point up   free ......
[mem] server running         free ......
Party console ready.
```

and then a status line every 10 seconds:

```
[20s] phones on wifi 3, players 3, sockets 3 | 62.5 fps, worst frame 17 ms | heap free ..., min ever ..., largest block ... | ws opened ... | brightness 64
```

Once a minute the free-heap figures from start-up are repeated, in case the
monitor was opened late. If something is wrong at start-up the board says so
instead of crashing: `FATAL: ...` repeated on Serial, and on the panel too
when the panel is running (`WIFI / AP START FAILED`, `MEMORY / TOO LOW FOR
WIFI`, ...).

## Joining

1. On the phone, open Wi-Fi settings and join **PARTY** (open network, no
   password). Or point the camera at the QR code on the panel: it is a
   standard "join this Wi-Fi" code.
2. The controller should pop up by itself after a second or two. If it does
   not, open a browser and go to **`http://4.3.2.1`**.
3. The top bar of the page shows your colour and its name (`YOU ARE RED`).
   The same colour is lit in the row of seat markers on the panel, and it is
   your snake, your light cycle and your score bar.

The network has no internet. Phones keep their mobile data, and should be
told to forget or leave the network afterwards.

### What to expect per platform

The page that pops up when you join a Wi-Fi network with a sign-in page is
not the normal browser. It is a small, restricted window that the phone
closes when it locks or when you switch away. The controller is built to work
inside it, and offers a way out of it:

| Platform | Expected behaviour (not yet confirmed on real devices) |
|---|---|
| **iPhone / iPad** | A sheet titled "Log In" slides up with the controller in it. You can play right there. It closes when the phone locks or when you press Cancel, and iOS may then leave the network. To stay: tap **?** then **Stay connected**; the button at the top right of the sheet turns into **Done**. Tap Done, open Safari and go to `4.3.2.1`. |
| **Android** | A notification "Sign in to Wi-Fi network" appears; on many phones the sign-in window opens by itself. You can play in it. To stay: tap **?** then **Stay connected**; the window normally closes by itself. If Android then asks whether to stay on a network without internet, say yes ("Stay connected" / "Use this network as is"). Open Chrome and go to `4.3.2.1`. |
| **Samsung** | As Android. The console uses a public-looking address (4.3.2.1) because some Samsung phones do not show the sign-in page for private addresses. |
| **Windows / macOS** | The sign-in window or default browser opens the controller. Arrow keys or WASD steer; the mouse draws. |

How it works: the board answers every DNS name with its own address and
redirects the operating systems' connectivity checks to the controller, which
is what makes the pop-up appear. **Stay connected** tells the board to answer
that one phone's checks with "you are online" from then on, so the phone
keeps the Wi-Fi and its real browser can be used. Opening
`http://4.3.2.1/captive` undoes it for that phone.

The page notices when it runs inside one of these pop-ups and shows a hint
at the bottom of the lobby. The seat is not lost when a pop-up closes: see
below.

### Sleep, drops and coming back

- The page keeps a live connection and pings the console every 2 seconds.
  The dot in the top bar is green when the link is good and red when it is
  slow or gone.
- If the connection drops (phone locked, walked out of range, pop-up closed)
  the page shows "Reconnecting..." and keeps trying; it reconnects
  immediately when the page becomes visible again.
- **Your seat, colour and score are kept for 5 minutes** after you drop. If
  the console is full and somebody is waiting, a dropped player's seat is
  given away after 20 seconds instead.
- Opening the controller a second time on the same phone (pop-up plus
  browser, or two tabs) moves you to the new one; the old one says "Playing
  somewhere else" with a button to take the seat back.
- Phone screens are not kept awake by the page. A locked phone is simply a
  dropped player that comes back when unlocked.

## Playing

**Lobby.** The panel shows the three games; each phone shows three big
buttons. Tap one to vote. After the first vote a 12-second countdown starts
(3 seconds once everybody has voted) and the game with the most votes
starts. If nobody votes for 45 seconds with players present, the next game
in turn starts by itself.

**Snake and Tron.** The whole screen below the top bar is the steering pad,
made to be used without looking:

- **swipe** anywhere, in the direction you want to go (you can keep your
  thumb down and keep swiping), or
- **tap** towards an edge of the pad (top = up, right = right, ...), or
- arrow keys / WASD on a keyboard.

The phone buzzes and beeps when you eat, crash or win (the **♪** button
mutes both). The top bar shows your points and rank. **End game** on the pad
is a vote: the game ends when more than half of the players have pressed it.

- *Snake:* +1 point per food, +3 when somebody crashes into you. You respawn
  a moment after crashing. The round lasts 2 minutes, then the panel shows
  the winner and the scores.
- *Tron:* five rounds. Walls and trails are deadly. Everybody still alive
  gets a point each time somebody crashes, and the last one alive gets 2
  more. Speed increases during a round.

**Paint.** Your phone shows the panel's picture, live. Pick one of 16
colours and draw with your finger; **Bigger** turns the canvas sideways so
it fills the phone. Each player has an ink tank of 120 pixels that refills
at 40 pixels per second (the bar above the canvas): plenty for drawing,
not enough to flood the wall. Black is the eraser. **Leave** is a vote to go
back to the lobby; Paint also ends after two minutes without anybody
drawing. The picture is kept until the board is reset.

## Controls on the board

| Control | In the lobby | During a game | On the results screen |
|---|---|---|---|
| **Encoder push** (GPIO21) | step the host's pick: Snake, Paint, Tron (shown on the panel) | switch straight to the next game | back to the lobby |
| **SW1** (GPIO5) | start now: the host's pick, else the game leading the vote, else the next in turn | end the game | back to the lobby |
| **Potentiometer VR1** (GPIO4) | panel brightness | panel brightness | panel brightness |

The potentiometer needs jumper **JP2**. At power-up the sketch checks whether
the pin is actually driven; if it is floating (JP2 not fitted) it says so on
Serial and uses the fixed `PANEL_BRIGHTNESS` from `config.h` (64 of 255).
Encoder rotation, SW2 and SW3 are not used: their pins drive the panel.

**Power:** a 64x32 panel can draw about 4 A when everything is white. The
sketch estimates the current of each frame and turns the brightness down by
itself when a frame would go over `PANEL_MAX_MA` (2000 mA by default), so a
canvas painted solid white cannot brown out the supply even with the
potentiometer at maximum. Set `PANEL_MAX_MA` in `config.h` to what your 5 V
supply can spare.

## Player limit: 8

**Eight phones** can be on the console at once, each with one player. This
is set deliberately, and the limit comes from the DHCP server rather than
from Wi-Fi or CPU:

- The ESP32 soft-AP could accept more Wi-Fi stations (the ESP32-S3 maximum
  is 15), **but the DHCP server built into the ESP32 core hands out only 8
  leases** (`CONFIG_LWIP_DHCPS_MAX_STATION_NUM=8`, the same in core 3.3.3 and
  4.0.0, and not changeable from a sketch). A ninth phone would join the
  Wi-Fi and never get an address. So the access point itself is limited to
  8 stations (`PARTY_MAX_PHONES`): a ninth phone is refused cleanly by Wi-Fi
  and can retry when somebody leaves.
- The core allows 16 open sockets. The console uses 1 for HTTP, 1 for DNS
  and up to 13 for phones, of which at most 10 are controllers. The 3 or
  more spare ones serve page loads and connectivity checks.
- To free places quickly the DHCP lease is shortened to 5 minutes and the
  access point drops a phone that has been silent for 60 seconds.

**When the console is full:** a ninth phone normally cannot join the Wi-Fi
at all (its Wi-Fi settings will say it could not connect). If a phone does
get on while all eight seats are taken (for example while a dropped player's
seat is still being held), its controller shows "Console full. You are
next" and it is given the first seat that frees up, without doing anything.

In the PC tests the server handled 8 controllers at 60 FPS with a median
ping below 1 ms and the worst frame at 23 ms; on the real board the radio
will dominate latency and this has not been measured.

## Memory

There is no PSRAM, so the panel driver, Wi-Fi and everything else share the
internal RAM. The budget below is for ESP32 core 3.3.3; the figures marked
"measured" come from the build's ELF and linker script, the ones marked
"calculated" from the library and core sources, and the estimates are
estimates. **The real numbers are printed by the board at start-up; please
report them.**

| | Bytes | Source |
|---|---|---|
| Heap available to the firmware | 258,232 (231,368 + 26,864 in two pieces), plus 8,152 of RTC memory that DMA cannot use | measured: `_heap_start` 0x3FCB0F48 up to 0x3FCF0000 |
| Static RAM already taken out of that | 109,384, of which the console's own tables are about 64,000 (server 32,060; snake 13,628; tron 6,816; frame 6,144; paint 4,920) | measured |
| Task stacks and start-up allocations before `setup()` | about 32,000 (loop task 12,288, timer task 8,192, others) | estimate |
| **Panel driver**, 6-bit colour, double buffered | **36,864** = 32 row buffers x 768 + 2 descriptor lists x 6,144 | calculated from the HUB75 library's `setupDMA()` |
| Wi-Fi soft-AP, lwIP, DHCP, event tasks | about 55,000 to 70,000 | estimate (8 static RX + 8 static TX buffers of 1.6 KB, driver, task stacks) |
| Network task stack | 6,144 | fixed |
| Sockets with 8 players in normal play | under 10,000 | estimate |
| Worst case, every one of the 13 sockets stalled with a full send buffer | up to about 81,000 (13 x 5,744 plus overhead) | calculated from `TCP_SND_BUF` |

Expected free heap: about 225 KB at start, about 188 KB with the panel
running, about 115 to 125 KB with Wi-Fi and the server up, so roughly 100 KB
of headroom in normal play and still some tens of KB in the worst case.

The panel's colour depth is the big knob (`PANEL_COLOR_DEPTH` in
`config.h`). With 8-bit colour the library needs 57.3 KB for this panel, in
larger pieces, and refreshes at about 110 Hz; with 6-bit it needs 36.9 KB
and refreshes at about 210 Hz. The games use flat saturated colours, so the
default is 6-bit.

At start-up the sketch

1. starts the panel first, while the heap is still in one piece;
2. works out what the library is about to allocate for the chosen depth and
   test-allocates exactly that. (Library 3.0.13 does not fail cleanly when
   its second descriptor list does not fit, it crashes, so this is checked
   before `begin()` is called);
3. steps the colour depth down a bit at a time, to 4 bits at the lowest,
   until the panel fits **and** `HEAP_RESERVE_AFTER_PANEL` (150,000 bytes)
   is left for the network, and says so on Serial if it had to;
4. stops with a clear message on Serial, without crashing, if less than
   `HEAP_MIN_AFTER_PANEL` (90,000 bytes) would be left;
5. prints free heap, largest free block and minimum-ever free heap before
   the panel, after the panel, after Wi-Fi and after the server start, and
   then free / minimum-ever / largest block every 10 seconds, with `LOW
   MEMORY` appended when free heap is below 30,000 bytes.

Nothing in the console allocates memory after start-up; what moves at run
time is Wi-Fi and lwIP buffers.

## Untrusted phones, and privacy

Anyone in range can join an open network, so everything a phone sends is
treated as hostile:

- HTTP requests are parsed in fixed buffers with hard limits on line and
  header size; anything else gets a short error or is dropped.
- WebSocket messages must be masked, single-frame, binary and at most 125
  bytes; every field is range-checked. A protocol violation closes that one
  connection.
- Each connection may send at most 120 messages and 6,000 bytes per second.
  A flooding client is disconnected and its address refused for 10 seconds.
- Connections that say nothing are timed out (5 s for a request, 12 s for a
  controller); a client that does not read what it is sent is dropped. When
  the connection table is full the oldest idle HTTP connection makes room,
  never another player's controller.
- All sockets are non-blocking and handled by one task on core 0; the game
  loop on core 1 never waits for the network.

The console stores **nothing** about players. A player is a seat number, a
colour, a score and a random number that lets the phone reclaim the seat
after a drop. The phone keeps that number (and the mute setting) in its own
browser storage; the board keeps it in RAM until the seat is freed. There are no names, no
accounts, no logs of devices, and nothing is written to flash.

## Settings (`config.h`)

| Define | Default | Meaning |
|---|---|---|
| `PARTY_SSID` | `"PARTY"` | network name, also shown on the panel and encoded in the QR code |
| `PARTY_WIFI_CHANNEL` | 6 | Wi-Fi channel (1, 6 or 11) |
| `PARTY_MAX_PHONES` | 8 | soft-AP station limit; more than 8 does not work (see above) |
| `PARTY_IP` | 4, 3, 2, 1 | the console's address |
| `PARTY_SHOW_QR` | 1 | 0 = no QR code, larger text instead |
| `PANEL_BRIGHTNESS` | 64 | brightness without the potentiometer |
| `POT_BRIGHTNESS` | 1 | 0 = ignore the potentiometer |
| `PANEL_MAX_MA` | 2000 | current limit, see above |
| `PANEL_COLOR_DEPTH` | 6 | panel colour depth, see Memory |

The pin map in `config.h` is the board's and should not need changing.

The QR code is 25x25 modules drawn one LED per module with a 3-LED margin,
which is the densest a 32-row panel allows. In simulation (the panel image
with LED dots, shrunk, blurred and bloomed like a phone photo) it decodes at
ordinary viewing sizes; it fails when the camera is so close and sharp that
it sees separate LEDs, so step back a little. Whether it scans off the real
panel is untested: if it does not, set `PARTY_SHOW_QR` to 0.

## Development and tests

Nothing here is needed to build or use the firmware.

```
src/core/     games, lobby, players, rendering: plain C++, no Arduino
src/net/      HTTP + WebSocket + DNS server on BSD sockets (lwIP or a PC)
src/web/      page_gz.h, generated from web/index.html
src/third_party/qrcodegen/   QR code generator by Project Nayuki (MIT)
web/index.html               the controller page (edit this one)
tools/embed_page.py          web/index.html -> src/web/page_gz.h
tools/sim/                   the console as a Linux program
tools/test/                  network and browser tests against it
```

After editing the page run `python3 tools/embed_page.py` (`--check` only
verifies that the header is up to date).

**Simulator.** `make -C tools/sim` builds `tools/sim/build/party_sim` with
AddressSanitizer and UBSan from the same sources as the firmware.

- `party_sim serve --port 8080` runs the console on the PC; open
  `http://localhost:8080` in a few browser tabs to play. Type `shot x.png`,
  `btn enc`, `btn sw1` or `stats` on its standard input.
- `make -C tools/sim shots` plays scripted games and writes the panel screens
  as PNG files to `tools/sim/build/shots/`. With `PANEL_BITS=6` in the
  environment the images include the panel driver's colour quantisation.
- `party_sim soak 60` feeds an hour of simulated time of random and hostile
  input straight into the console and checks its invariants.

**Network tests.** `node tools/test/protocol.mjs` (Node 22, no packages)
starts the simulator and attacks it over real sockets: malformed and
oversized HTTP, slow and silent clients, captive-portal probes, 8 seats and
the queue, reconnects with and without a token, all 8 phones dropping at
once, floods, protocol violations, random bytes, DNS, and 8 scripted players
for 15 seconds with latency measured.

**Browser tests.** `node tools/test/browser.mjs` drives the controller page
in headless Chromium with phone emulation (needs Playwright; set
`PLAYWRIGHT_MODULE` to its `index.mjs` if it is not installed locally) and
saves screenshots of every screen to `tools/sim/build/web-shots/`.

**QR check.** `python3 tools/test/qr_check.py <panel screenshot>` (needs
OpenCV) tries to decode the join code from a simulated photo of the panel.

## Not tested on hardware

All of this was written and tested without the board. Checked on a PC: the
game logic and rendering (screens looked at as PNG, including with 6-bit
quantisation), the server and wire protocol (18 network tests, hostile-input
soak), and the controller page in emulated phones (8 browser test groups, 21
screens looked at). Compiled for the board with both version sets.

**Not checked anywhere, because it needs the real thing:**

- that the panel shows the picture correctly with this pin map and at 6-bit
  depth, and that Wi-Fi traffic does not make it flicker;
- the Wi-Fi access point, the DHCP lease change and the 8-phone limit;
- the captive-portal pop-up on real iPhones and Android phones, and the
  **Stay connected** hand-over to the real browser. The table above
  describes what the code is designed for, not what was observed;
- actual free memory (the budget above is partly estimated);
- latency over the radio with 8 phones in a crowded room;
- the potentiometer detection and the buttons;
- whether a phone camera reads the QR code off the LEDs.

**First things to try, and what to report back:**

1. Flash, open the Serial monitor on the UART port at 115200 and copy the
   `[mem]` lines and the `Potentiometer:` and `DHCP lease` lines.
2. Does the panel show `PARTY`, then the join screen? Is the QR code clean?
3. Join with one iPhone and one Android phone. Does the controller pop up
   by itself? Does it show a colour, and does the same colour light up on
   the panel? If no pop-up: does `http://4.3.2.1` in the browser work?
4. Vote for Snake and steer. Does the snake follow the thumb without a
   noticeable delay?
5. Try **?** then **Stay connected** on each phone and say what happened.
6. Lock a phone for 10 seconds mid-game and unlock it: is the player back?
7. With as many phones as you can gather (up to 8, and a ninth to see it
   refused), copy a few of the 10-second status lines: `fps`, `worst frame`,
   `heap free` and `min ever` are the interesting numbers.
8. Turn the potentiometer, press the encoder and SW1 in the lobby and in a
   game.
9. Try scanning the QR code from about half a metre and from two metres.
