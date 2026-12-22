// tm-slop: Doom on an ESP32-S3 with a 64x32 HUB75 LED matrix.
//
// The game engine is in src/doom (GPL, see README.md). This file is the board
// side of it: panel, buttons, knob, serial port, clock, save games.
//
// The game data is not part of the repository. Run tools/make_wad.py first.

#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Preferences.h>
#if ARDUINO_USB_MODE
#include <HWCDC.h>
#endif
#include <esp_heap_caps.h>

#include "config.h"
#include "src/doom/i_system_e32.h"
#include "src/doom/panel_view.h"
#include "src/doom/engine_api.h"

#if CONFIG_IDF_TARGET_ESP32S3 == 0
#error "Select the board ESP32S3 Dev Module"
#endif

// The engine keeps everything it allocates in one block, the zone. The largest
// shareware level (E1M6) needs about 175 KB. The panel needs 40 KB more.
#define ZONE_KB 192
#define ZONE_MIN_KB 100

// The game runs in the Arduino loop task.
SET_LOOP_TASK_STACK_SIZE(12 * 1024);

static MatrixPanel_I2S_DMA *matrix = nullptr;
static Preferences prefs;
static void *zone = nullptr;
static size_t zoneSize = 0;

// ---------------------------------------------------------------- serial port

// The DevKitC has two USB sockets: "UART" and "USB". Log to both and take keys
// from both, so that it does not matter which one is connected.
#if ARDUINO_USB_MODE && !ARDUINO_USB_CDC_ON_BOOT
static HWCDC usbPort;
#define SECOND_PORT usbPort
#elif ARDUINO_USB_CDC_ON_BOOT
#define SECOND_PORT Serial0
#endif

extern "C" void I_Print(const char *line) {
  Serial.println(line);
#ifdef SECOND_PORT
  SECOND_PORT.println(line);
#endif
}

static void logf(const char *format, ...) {
  char line[160];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  I_Print(line);
}

static int readKey() {
  if (Serial.available()) return Serial.read();
#ifdef SECOND_PORT
  if (SECOND_PORT.available()) return SECOND_PORT.read();
#endif
  return -1;
}

// ---------------------------------------------------------------------- panel

static bool startPanel() {
  HUB75_I2S_CFG::i2s_pins pins = {PIN_R1, PIN_G1, PIN_B1, PIN_R2, PIN_G2,
                                  PIN_B2, PIN_A,  PIN_B,  PIN_C,  PIN_D,
                                  PIN_E,  PIN_LAT, PIN_OE, PIN_CLK};
  HUB75_I2S_CFG config(PANEL_WIDTH, PANEL_HEIGHT, PANEL_CHAIN, pins);
  config.double_buff = true; // draw off-screen, flip once per frame
  // Every bit doubles the library's DMA lists: 12 KB with 6 bits, 24 KB with 7.
  config.setPixelColorDepthBits(PANEL_COLOR_BITS);

  // The library crashes when it runs out of memory half way, so check before.
  const size_t dma = heap_caps_get_free_size(MALLOC_CAP_DMA);
  logf("[boot] panel memory: %u free, largest block %u", (unsigned)dma,
       (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
  if (dma < 44 * 1024) return false;

  matrix = new MatrixPanel_I2S_DMA(config);
  if (!matrix->begin()) {
    matrix = nullptr;
    return false;
  }
  matrix->setBrightness8(PANEL_BRIGHTNESS);
  return true;
}

static void showFrame(const uint8_t *rgb) {
  // After a flip the panel finishes showing the old buffer first, and not every
  // library version waits for that. Do not draw into it before then.
  static uint32_t flipped = 0;
  const uint32_t refresh = 1 + 1000 / max(30, (int)matrix->calculated_refresh_rate);
  while (millis() - flipped <= refresh) delay(1);

  for (int y = 0; y < PANEL_H; y++) {
    for (int x = 0; x < PANEL_W; x++, rgb += 3) {
      matrix->drawPixelRGB888(x, y, rgb[0], rgb[1], rgb[2]);
    }
  }
  matrix->flipDMABuffer();
  flipped = millis();
}

// Shows an error until the board is reset, on the panel and the serial port.
static void halt(const char *title, const char *panelText, const char *log) {
  // The game is over, so its memory is free to draw in.
  uint8_t *rgb = (uint8_t *)zone;
  if (rgb) PV_ErrorScreen(rgb, title, panelText);
  while (true) {
    if (matrix && rgb) showFrame(rgb);
    logf("[error] %s: %s", title, log);
    delay(5000);
  }
}

// Every 10 seconds: speed and memory. This is the line to send with a report.
static void printStats() {
  static uint32_t frames = 0, since = 0;
  frames++;
  const uint32_t now = millis();
  if (now - since < 10000) return;

  int used, peak;
  Z_Usage(&used, &peak);
  logf("[stat] %s fps %.1f zone %d peak %d heap %u min %u largest %u stack %u",
       D_Status(), frames * 1000.0f / (now - since), used, peak,
       (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
       (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
       (unsigned)uxTaskGetStackHighWaterMark(nullptr));
  frames = 0;
  since = now;
}

extern "C" void I_ShowPanel(const unsigned char *rgb) {
  showFrame(rgb);
  printStats();
}

// --------------------------------------------------------- memory, time, error

// Called before anything else allocates memory: the panel buffers and the rest
// fit into the smaller gaps, the zone needs one large block.
static void reserveZone() {
  const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  zoneSize = ZONE_KB * 1024;
  if (zoneSize > largest) zoneSize = largest & ~(size_t)1023;
  zone = heap_caps_malloc(zoneSize, MALLOC_CAP_8BIT);
  logf("[boot] largest block %u, zone %u, heap left %u", (unsigned)largest,
       (unsigned)zoneSize, (unsigned)ESP.getFreeHeap());
}

extern "C" void *I_ZoneBase(unsigned int *size) {
  if (!zone || zoneSize < ZONE_MIN_KB * 1024) {
    I_Error("Only %u KB of memory left", (unsigned)(zoneSize / 1024));
  }
  *size = zoneSize;
  return zone;
}

extern "C" int I_GetTime_e32() {
  return (int)(esp_timer_get_time() * 35 / 1000000);
}

extern "C" void I_Yield() { delay(1); }

extern "C" void I_Error(const char *format, ...) {
  char text[128];
  va_list args;
  va_start(args, format);
  vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  halt("ERROR", text, text);
  abort(); // not reached
}

// --------------------------------------------------------------------- inputs

static bool debounced(int pin, bool &state, uint32_t &changed) {
  const bool down = digitalRead(pin) == LOW;
  const uint32_t now = millis();
  if (down != state && now - changed > 30) {
    state = down;
    changed = now;
  }
  return state;
}

extern "C" int I_BoardButtons() {
  static bool fire, walk;
  static uint32_t fireChanged, walkChanged;
  return (debounced(PIN_SW1, fire, fireChanged) ? BOARD_FIRE : 0) |
         (debounced(PIN_ENC_PUSH, walk, walkChanged) ? BOARD_WALK : 0);
}

extern "C" int I_BoardKnob() {
#if USE_KNOB
  int sum = 0;
  for (int i = 0; i < 8; i++) sum += analogRead(PIN_POT);
  return KNOB_REVERSED ? 4095 - sum / 8 : sum / 8;
#else
  return -1;
#endif
}

// Terminals only send key presses, repeated while the key is held. A key counts
// as held until it has not been repeated for a while; the first repeat takes
// longer than the following ones.
struct SerialKey {
  char ascii;
  uint8_t key;
  bool down;
  uint32_t until;
};

static SerialKey serialKeys[] = {
    {'w', DOOM_KEY_UP},          {'s', DOOM_KEY_DOWN},
    {'a', DOOM_KEY_LEFT},        {'d', DOOM_KEY_RIGHT},
    {'q', DOOM_KEY_STRAFE_LEFT}, {'e', DOOM_KEY_STRAFE_RIGHT},
    {'f', DOOM_KEY_FIRE},        {' ', DOOM_KEY_USE},
    {'m', DOOM_KEY_MENU},        {'t', DOOM_KEY_MAP},
};

static void pressKey(char c) {
  if (c >= 'A' && c <= 'Z') c += 32;
  const uint32_t now = millis();
  for (SerialKey &k : serialKeys) {
    if (k.ascii != c) continue;
    const bool repeat = k.down;
    if (!k.down) D_PostKey(k.key, true);
    k.down = true;
    k.until = now + (repeat ? 150 : 300);
  }
}

extern "C" void I_ProcessKeyEvents() {
  static int escape = 0;

  for (int c = readKey(); c >= 0; c = readKey()) {
    // Cursor keys arrive as ESC [ A to D
    if (c == 27) {
      escape = 1;
    } else if (escape == 1 && c == '[') {
      escape = 2;
    } else if (escape == 2) {
      escape = 0;
      if (c >= 'A' && c <= 'D') pressKey("wsda"[c - 'A']);
    } else {
      escape = 0;
      if (c == '\r') c = ' ';
      if (c == '\t') c = 't';
      pressKey((char)c);
    }
  }

  const uint32_t now = millis();
  for (SerialKey &k : serialKeys) {
    if (k.down && (int32_t)(now - k.until) >= 0) {
      k.down = false;
      D_PostKey(k.key, false);
    }
  }
}

// ----------------------------------------------------------------- save games

static uint8_t saved[1024];

static void loadSaved() {
  prefs.begin("doom", false);
  if (prefs.getBytesLength("save") == sizeof(saved)) {
    prefs.getBytes("save", saved, sizeof(saved));
  }
}

extern "C" void SramRead(unsigned char *dst, unsigned int size,
                         unsigned int offset) {
  memset(dst, 0, size);
  if (offset + size <= sizeof(saved)) memcpy(dst, saved + offset, size);
}

extern "C" void SramWrite(const unsigned char *src, unsigned int size,
                          unsigned int offset) {
  if (offset + size > sizeof(saved)) return;
  if (!memcmp(saved + offset, src, size)) return;
  memcpy(saved + offset, src, size);
  prefs.putBytes("save", saved, sizeof(saved));
}

// ----------------------------------------------------------------------- main

void setup() {
  Serial.begin(115200);
#ifdef SECOND_PORT
  SECOND_PORT.begin(115200);
#if !ARDUINO_USB_CDC_ON_BOOT
  SECOND_PORT.setTxTimeoutMs(0); // do not wait when nothing is connected
#endif
#endif
  delay(300);

  logf("[boot] tm-slop Doom, built " __DATE__ " " __TIME__);
  logf("[boot] core %s, reset reason %d, flash %u MB, PSRAM %u, heap %u",
       ESP.getSdkVersion(), (int)esp_reset_reason(),
       (unsigned)(ESP.getFlashChipSize() >> 20), (unsigned)ESP.getPsramSize(),
       (unsigned)ESP.getFreeHeap());

  reserveZone();

  pinMode(PIN_SW1, INPUT_PULLUP);
  pinMode(PIN_ENC_PUSH, INPUT_PULLUP);

  if (!startPanel()) {
    halt("PANEL", "", "matrix init failed, not enough DMA memory");
  }
  logf("[boot] panel ready, refresh %d Hz, heap %u",
       (int)matrix->calculated_refresh_rate, (unsigned)ESP.getFreeHeap());

  if (!D_HaveGameData()) {
    halt("NO GAME DATA", "RUN MAKE_WAD.PY\nON THE COMPUTER,\nTHEN UPLOAD\nAGAIN",
         "run tools/make_wad.py with your DOOM1.WAD, then upload again");
  }

  loadSaved();
  logf("[boot] buttons %d, knob %d", I_BoardButtons(), I_BoardKnob());
}

void loop() { D_RunGame(); } // never returns
