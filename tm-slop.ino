// Wi-Fi aquarium: a tank on a 64x32 HUB75 panel whose creatures are the real
// 2.4 GHz devices nearby. See README.md for the controls and IDE settings.
//
// Core 0 listens (src/radio), core 1 draws (everything else, from loop()).

#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#include "config.h"
#include "src/aquarium.h"
#include "src/radio.h"
#include "src/views.h"

static constexpr uint32_t FRAME_MS = 25; // 40 fps
static constexpr uint32_t SNAPSHOT_MS = 100;
static constexpr uint32_t LONG_PRESS_MS = 1000;
static constexpr uint32_t DOUBLE_PRESS_MS = 500;
static constexpr uint32_t SHARK_COOLDOWN_MS = 30000;
static constexpr float FADE_SECONDS = 0.18f;

enum View { VIEW_TANK, VIEW_RADAR, VIEW_STATS, VIEW_COUNT };

static MatrixPanel_I2S_DMA *matrix = nullptr;
static Aquarium tank;
static World world;
static Canvas canvas;

static int view = VIEW_TANK, nextView = VIEW_TANK;
static float fade = 0; // 0 = black, 1 = fully shown

// ---- inputs ----------------------------------------------------------------

struct Button {
  uint8_t pin;
  bool down = false;
  bool longFired = false;
  uint32_t changed = 0;

  enum Event { NONE, DOWN, SHORT_PRESS, LONG_PRESS };

  explicit Button(uint8_t p) : pin(p) {}

  // DOWN fires at once, then either LONG_PRESS while held or SHORT_PRESS on
  // release.
  Event poll(uint32_t now) {
    bool pressed = digitalRead(pin) == LOW;
    if (pressed != down && now - changed > 30) {
      down = pressed;
      changed = now;
      if (down) {
        longFired = false;
        return DOWN;
      }
      if (!longFired) return SHORT_PRESS;
    } else if (down && !longFired && now - changed >= LONG_PRESS_MS) {
      longFired = true;
      return LONG_PRESS;
    }
    return NONE;
  }
};

static Button encoderButton(PIN_ENC_PUSH);
static Button sw1(PIN_SW1);

static void updateBrightness() {
#if USE_POT
  static float smooth = -1;
  static float applied = -1000;
  float raw = analogRead(PIN_POT);
  smooth = smooth < 0 ? raw : smooth + (raw - smooth) * 0.15f;
  // Ignore ADC noise; rewriting the brightness costs time.
  if (fabsf(smooth - applied) < 25) return;
  applied = smooth;
  float k = clampf(smooth / 4000.0f, 0, 1);
  // Squared, as the eye is more sensitive at the dark end.
  matrix->setBrightness8(PANEL_BRIGHTNESS_MIN +
                         (PANEL_BRIGHTNESS_MAX - PANEL_BRIGHTNESS_MIN) * k * k);
#endif
}

static void handleInputs(uint32_t now) {
  if (encoderButton.poll(now) == Button::DOWN) {
    nextView = (nextView + 1) % VIEW_COUNT;
    Serial.println("Encoder pushed");
  }

  // SW1 feeds the fish or, held, calls the shark; both are only visible in
  // the tank, so it goes there. A second press soon after changes the view
  // instead, for boards where the encoder jumper is not fitted.
  static uint32_t lastPress = 0;
  static int viewBefore = VIEW_TANK;
  switch (sw1.poll(now)) {
    case Button::SHORT_PRESS:
      if (lastPress != 0 && now - lastPress < DOUBLE_PRESS_MS) {
        lastPress = 0;
        nextView = (viewBefore + 1) % VIEW_COUNT;
        Serial.println("SW1 pressed twice");
      } else {
        lastPress = now;
        viewBefore = nextView;
        nextView = VIEW_TANK;
        tank.feed();
        Serial.println("SW1 pressed");
      }
      break;
    case Button::LONG_PRESS:
      nextView = VIEW_TANK;
      tank.summonShark();
      Serial.println("SW1 held");
      break;
    default: break;
  }
}

// ---- frame -----------------------------------------------------------------

static void updateWorld(uint32_t now) {
  static uint32_t lastSnapshot = 0, lastShark = 0, knownDeauths = 0;
  if (now - lastSnapshot < SNAPSHOT_MS || !radioSnapshot(world)) return;
  lastSnapshot = now;
  tank.populate(world);
  if (world.deauths != knownDeauths) {
    knownDeauths = world.deauths;
    // They come in bursts, and one shark at a time is enough.
    if (lastShark == 0 || now - lastShark > SHARK_COOLDOWN_MS) {
      lastShark = now;
      tank.summonShark();
    }
  }
}

static void drawView(float dt, uint32_t now) {
  if (view != nextView) {
    fade -= dt / FADE_SECONDS;
    if (fade <= 0) view = nextView;
  } else {
    fade += dt / FADE_SECONDS;
  }
  fade = clampf(fade, 0, 1);

  const float seconds = (now % 3600000) / 1000.0f;
  switch (view) {
    case VIEW_RADAR: drawRadar(canvas, world, seconds); break;
    case VIEW_STATS: drawStats(canvas, world, seconds); break;
    default: tank.draw(canvas); break;
  }
  if (!world.radioOk) canvas.text(6, 13, "RADIO FAILED", {255, 60, 40});
}

static void showCanvas() {
  const uint16_t level = fade * 256;
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      const Rgb &p = canvas.px[y][x];
      matrix->drawPixelRGB888(x, y, p.r * level >> 8, p.g * level >> 8, p.b * level >> 8);
    }
  }
  matrix->flipDMABuffer();
}

static void report(uint32_t now, uint32_t busyUs) {
#if SERIAL_STATS
  static uint32_t since = 0, frames = 0, total = 0, worst = 0;
  frames++;
  total += busyUs;
  if (busyUs > worst) worst = busyUs;
  if (now - since < 10000) return;
  // Counts only: nothing here identifies a device or a network.
  Serial.printf("%.1f fps, frame %lu us avg %lu us max | %d fish %d ghosts %d corals | "
                "%.0f frames/s, %lu dropped, %lu deauth | heap %lu\n",
                frames * 1000.0f / (now - since), (unsigned long)(total / frames),
                (unsigned long)worst, world.fish, world.ghosts, world.corals,
                world.framesPerSecond, (unsigned long)radioDropped(),
                (unsigned long)world.deauths, (unsigned long)ESP.getFreeHeap());
  since = now;
  frames = total = worst = 0;
#endif
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_SW1, INPUT_PULLUP);
  pinMode(PIN_ENC_PUSH, INPUT_PULLUP);

  // The panel first: it needs large contiguous DMA buffers.
  HUB75_I2S_CFG::i2s_pins pins = {PIN_R1, PIN_G1, PIN_B1, PIN_R2, PIN_G2,
                                  PIN_B2, PIN_A,  PIN_B,  PIN_C,  PIN_D,
                                  PIN_E,  PIN_LAT, PIN_OE, PIN_CLK};
  HUB75_I2S_CFG config(PANEL_WIDTH, PANEL_HEIGHT, PANEL_CHAIN, pins);
  config.double_buff = true; // draw off-screen, flip once per frame
  config.setPixelColorDepthBits(PANEL_COLOR_DEPTH);
  config.min_refresh_rate = 120;

  matrix = new MatrixPanel_I2S_DMA(config);
  if (!matrix->begin()) {
    Serial.println("Matrix init failed (not enough DMA memory?)");
    while (true) delay(1000);
  }
  matrix->setBrightness8(PANEL_BRIGHTNESS);
  Serial.printf("Panel refresh: %d Hz\n", matrix->calculated_refresh_rate);

  radioBegin();
}

void loop() {
  static TickType_t wake = xTaskGetTickCount();
  static uint32_t last = micros();

  const uint32_t start = micros();
  const uint32_t now = millis();
  const float dt = (start - last) / 1e6f;
  last = start;

  handleInputs(now);
  updateBrightness();
  updateWorld(now);
  tank.update(dt);
  drawView(dt, now);
  showCanvas();
  report(now, micros() - start);

  // Steady pace. The pause also gives the DMA time to finish the frame it was
  // on before its buffer is drawn into again. After an overrun, start afresh
  // instead of rushing to catch up.
  if (xTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS)) == pdFALSE) {
    vTaskDelay(1);
    wake = xTaskGetTickCount();
  }
}
