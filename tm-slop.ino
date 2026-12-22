// tm-slop: a pocket universe on a 64x32 HUB75 panel (ESP32-S3).
//
// Core 0 advances the simulation; core 1 (loop) draws it, reads the controls
// and trickles checkpoints to flash. Once per frame the two meet: loop() copies
// what it needs from the finished step, then releases core 0 to compute the
// next one while it draws. The simulation itself is in src/ and knows nothing
// about the hardware.

#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <esp_timer.h>

#include "config.h"
#include "src/checkpoint.h"
#include "src/panel_curve.h"
#include "src/renderer.h"
#include "src/universe.h"

// ---------------------------------------------------------------------------
// Tuning
// ---------------------------------------------------------------------------
static const int64_t FRAME_US = 1000000 / TICKS_PER_SECOND;
static const uint32_t SAVE_EVERY_S = 600;  // routine checkpoint cadence
static const uint32_t SAVE_MIN_GAP_S = 60; // between any two checkpoints
static const int64_t FLASH_OP_GAP_US = 100000; // one small flash operation at a time
// Bits, best first; deep blacks need more than 8. The next one is only used if
// memory for the one before is missing.
static const int COLOR_DEPTHS[] = {10, 8, 6};
static const size_t HEAP_RESERVE = 20 * 1024; // left over for task stacks and drivers
static const int REFRESH_HZ = 120;
static const uint8_t MIN_BRIGHTNESS = 6, MAX_BRIGHTNESS = 160;
// Cap on mean LED drive times brightness. A panel at full white draws ~4 A, so
// 0.35 is about 1.4 A. The world normally sits far below this.
static const float MAX_LOAD = 0.35f;

static const int64_t LONG_PRESS_US = 700000;
static const int64_t BANG_HOLD_US = 4000000;
static const int64_t CONFIRM_US = 8000000;

// ---------------------------------------------------------------------------
// Flash
// ---------------------------------------------------------------------------
class PartitionFlash : public FlashDevice {
public:
  // Uses the file system partition of whatever scheme was picked, raw. This
  // sketch has no file system, so nothing else wants it.
  bool open() {
    static const esp_partition_subtype_t kinds[] = {
      ESP_PARTITION_SUBTYPE_DATA_SPIFFS, ESP_PARTITION_SUBTYPE_DATA_LITTLEFS, ESP_PARTITION_SUBTYPE_DATA_FAT};
    for (esp_partition_subtype_t k : kinds) {
      part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, k, nullptr);
      if (part) return true;
    }
    return false;
  }
  size_t size() override { return part ? part->size : 0; }
  bool read(size_t at, void *out, size_t len) override { return esp_partition_read(part, at, out, len) == ESP_OK; }
  bool eraseSector(size_t at) override { return esp_partition_erase_range(part, at, CheckpointStore::SECTOR) == ESP_OK; }
  bool write(size_t at, const void *in, size_t len) override { return esp_partition_write(part, at, in, len) == ESP_OK; }

private:
  const esp_partition_t *part = nullptr;
};

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
static MatrixPanel_I2S_DMA *matrix = nullptr;
static Universe universe;
static Renderer renderer;
static PartitionFlash flash;
static CheckpointStore store;
static uint8_t saveBuffer[CheckpointStore::PAYLOAD_MAX] __attribute__((aligned(4)));
static bool haveStore = false;

static TaskHandle_t loopHandle, simHandle;
static volatile uint32_t simMicros = 0;

static uint32_t lastSaveSecond = 0, lastEra = 0;
static bool saveWanted = false;
static float brightness = -1; // smoothed pot, 0..1
static int appliedBrightness = -1;
static PanelTiming timing;
static uint8_t panelCurve[256];

static void simTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    int64_t t = esp_timer_get_time();
    universe.step();
    simMicros = (uint32_t)(esp_timer_get_time() - t);
    xTaskNotifyGive(loopHandle);
  }
}

// ---------------------------------------------------------------------------
// Checkpoints. Only call these while the simulation task is parked.
// ---------------------------------------------------------------------------
static bool restore() {
  uint32_t seq = ~0u;
  while (size_t len = store.loadBefore(seq, saveBuffer, &seq)) {
    if (universe.load(saveBuffer, len)) {
      Serial.printf("Resumed universe %lu, age %lu s, checkpoint %lu\n", (unsigned long)universe.number,
                    (unsigned long)universe.seconds(), (unsigned long)seq);
      return true;
    }
    Serial.printf("Checkpoint %lu is from an incompatible version, trying an older one\n", (unsigned long)seq);
  }
  return false;
}

static void newUniverse(uint32_t number) {
  uint64_t seed = ((uint64_t)esp_random() << 32) | esp_random();
  universe.bigBang(seed, number);
  renderer.bang();
  lastEra = 0;
  lastSaveSecond = 0;
  saveWanted = true;
  Serial.printf("Big bang: universe %lu\n", (unsigned long)number);
}

static void considerSaving() {
  if (!haveStore || store.busy()) return;
  uint32_t now = universe.seconds();
  if (universe.eraIndex != lastEra) { lastEra = universe.eraIndex; saveWanted = true; }
  uint32_t since = now - lastSaveSecond;
  if (since < SAVE_EVERY_S && !(saveWanted && since >= SAVE_MIN_GAP_S)) return;
  size_t len = universe.save(saveBuffer, sizeof saveBuffer);
  if (len && store.startSave(saveBuffer, len)) {
    lastSaveSecond = now;
    saveWanted = false;
  }
}

static void pumpFlash(int64_t now) {
  static int64_t lastOp = 0;
  if (!store.busy() || now - lastOp < FLASH_OP_GAP_US) return;
  lastOp = now;
  if (!store.pump()) {
    Serial.println("Flash write failed, will retry in the next slot");
    saveWanted = true;
  } else if (!store.busy()) {
    Serial.printf("Checkpoint %lu written\n", (unsigned long)store.sequence());
  }
}

// ---------------------------------------------------------------------------
// Controls
// ---------------------------------------------------------------------------
struct Button {
  uint8_t pin;
  bool down = false, raw = false;
  bool armed = false; // a button already held at boot is ignored until released
  int64_t changed = 0, since = 0;
  enum Edge { STEADY, PRESSED, RELEASED };

  explicit Button(uint8_t p) : pin(p) {}
  Edge poll(int64_t now) {
    bool r = digitalRead(pin) == LOW;
    if (r != raw) { raw = r; changed = now; }
    if (!raw && now - changed > 25000) armed = true;
    if (raw == down || !armed || now - changed < 25000) return STEADY;
    down = raw;
    if (down) since = now;
    return down ? PRESSED : RELEASED;
  }
  int64_t held(int64_t now) const { return down ? now - since : 0; }
};

static Button sw1(PIN_SW1), knob(PIN_ENC_PUSH);

static BangPrompt pollControls(int64_t now) {
  static int64_t confirmUntil = 0;
  static bool spent = false; // this press already did its job
  Button::Edge a = sw1.poll(now), k = knob.poll(now);
  BangPrompt p = {0, false, 0};

  if (confirmUntil) {
    if (k == Button::PRESSED) {
      confirmUntil = 0;
      renderer.setView(VIEW_WORLD);
      newUniverse(universe.number + 1);
    } else if (now > confirmUntil || a == Button::PRESSED) {
      confirmUntil = 0;
      spent = true; // cancelling with SW1 must not also throw a meteor
    } else {
      p.confirm = true;
      p.timeLeft = (float)(confirmUntil - now) / CONFIRM_US;
    }
    return p;
  }

  if (k == Button::PRESSED) renderer.setView((View)((renderer.view() + 1) % VIEW_COUNT));

  if (a == Button::PRESSED) spent = false;
  if (a == Button::RELEASED && !spent && now - sw1.since < LONG_PRESS_US) universe.throwMeteor();
  int64_t held = sw1.held(now);
  if (!spent && held > LONG_PRESS_US) {
    p.hold = (float)(held - LONG_PRESS_US) / (BANG_HOLD_US - LONG_PRESS_US);
    if (p.hold >= 1) {
      p.hold = 0;
      spent = true;
      confirmUntil = now + CONFIRM_US;
    }
  }
  return p;
}

static void updateBrightness() {
  float v = analogReadMilliVolts(PIN_POT) / 3100.0f;
  if (v > 1) v = 1;
  brightness = brightness < 0 ? v : brightness + (v - brightness) * 0.08f;
  float level = MIN_BRIGHTNESS + (MAX_BRIGHTNESS - MIN_BRIGHTNESS) * brightness * brightness;
  // Back off if the frame is so bright that the supply would suffer.
  float load = renderer.lightLoad * level / 255.0f;
  if (load > MAX_LOAD) level *= MAX_LOAD / load;
  int b = (int)(level + 0.5f);
  int d = b - appliedBrightness;
  // Ignore one-step ADC jitter: changing brightness rewrites both buffers.
  if (appliedBrightness < 0 || d > 1 || d < -1 || (d && b <= MIN_BRIGHTNESS)) {
    matrix->setBrightness8(b);
    buildPanelCurve(timing, b, panelCurve);
    appliedBrightness = b;
  }
}

// ---------------------------------------------------------------------------
// Start-up
// ---------------------------------------------------------------------------
static void printHeap(const char *when) {
  Serial.printf("Heap %s: %u bytes free for DMA, largest block %u\n", when,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
}

// HUB75 library 3.0.13 crashes inside begin() if its second descriptor list
// does not fit, so make the same allocations first and give them back.
static bool panelFits(const PanelTiming &t) {
  const int rows = PANEL_HEIGHT / 2, blocks = 2 * rows + 3;
  const size_t rowBytes = PANEL_WIDTH * PANEL_CHAIN * t.depth * sizeof(uint16_t);
  const size_t listBytes = descriptorListBytes(t, rows);
  void *held[2 * (PANEL_HEIGHT / 2) + 3];
  bool ok = true;
  for (int i = 0; i < blocks; i++) {
    size_t n = i < 2 * rows ? rowBytes + 64 : i < 2 * rows + 2 ? listBytes : HEAP_RESERVE; // 64: row bookkeeping
    held[i] = heap_caps_malloc(n, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!held[i]) ok = false;
  }
  for (int i = 0; i < blocks; i++) heap_caps_free(held[i]);
  Serial.printf("Panel at %d bits needs %u bytes, two blocks of %u among them: %s\n", t.depth,
                (unsigned)(2 * rows * rowBytes + 2 * listBytes), (unsigned)listBytes, ok ? "fits" : "DOES NOT FIT");
  return ok;
}

static void halt(const char *why) {
  for (;;) {
    Serial.println(why);
    delay(2000);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_SW1, INPUT_PULLUP);
  pinMode(PIN_ENC_PUSH, INPUT_PULLUP);

  HUB75_I2S_CFG::i2s_pins pins = {PIN_R1, PIN_G1, PIN_B1, PIN_R2, PIN_G2,
                                  PIN_B2, PIN_A,  PIN_B,  PIN_C,  PIN_D,
                                  PIN_E,  PIN_LAT, PIN_OE, PIN_CLK};
  HUB75_I2S_CFG config(PANEL_WIDTH, PANEL_HEIGHT, PANEL_CHAIN, pins);
  config.double_buff = true;
  config.min_refresh_rate = REFRESH_HZ;
  timing.minRefresh = REFRESH_HZ;
  timing.clock = (uint32_t)config.i2sspeed;
  timing.blanking = config.latch_blanking;
  // The library has no version macro. 3.0.x kept this field in a byte; 3.1
  // widened it in the same rewrite that corrected the bitplane timing.
  timing.singlePlanePasses = sizeof(config.min_refresh_rate) == 1;

  printHeap("before panel");
  bool fits = false;
  for (int depth : COLOR_DEPTHS) {
    timing.depth = depth;
    if ((fits = panelFits(timing))) break;
  }
  if (!fits) halt("Not enough memory for the panel at any colour depth; panel not started");
  config.setPixelColorDepthBits(timing.depth);
  matrix = new MatrixPanel_I2S_DMA(config);
  if (!matrix->begin()) halt("Panel init failed");
  printHeap("after panel");

  renderer.begin();
  haveStore = flash.open() && store.begin(&flash);
  if (!haveStore) Serial.println("No usable data partition: this universe will not survive a power cut");
  renderer.setWarning(!haveStore);
  if (haveStore && restore()) {
    lastEra = universe.eraIndex;
    lastSaveSecond = universe.seconds();
    char age[24];
    snprintf(age, sizeof age, "DAY %lu", (unsigned long)(universe.seconds() / 86400 + 1));
    renderer.say("LIFE GOES ON", age, 5 * 60);
  } else {
    newUniverse(1);
  }

  loopHandle = xTaskGetCurrentTaskHandle();
  xTaskCreatePinnedToCore(simTask, "universe", 8192, nullptr, 2, &simHandle, 0);
  xTaskNotifyGive(simHandle);
  printHeap("when running");
}

void loop() {
  static int64_t nextFrame = esp_timer_get_time(), flipped = 0, reportAt = 0;
  static uint32_t drawnFrames = 0, simPeak = 0, drawPeak = 0;

  ulTaskNotifyTake(pdTRUE, portMAX_DELAY); // the step is done; core 0 is parked
  int64_t now = esp_timer_get_time();
  if (simMicros > simPeak) simPeak = simMicros;
  BangPrompt prompt = pollControls(now);
  considerSaving();
  renderer.capture(universe);
  uint32_t age = universe.seconds();
  int population = universe.count;
  xTaskNotifyGive(simHandle); // from here on `universe` belongs to core 0

  renderer.draw(prompt);
  uint32_t drawTime = (uint32_t)(esp_timer_get_time() - now);
  if (drawTime > drawPeak) drawPeak = drawTime;
  if ((drawnFrames & 3) == 0 || appliedBrightness < 0) updateBrightness();
  pumpFlash(now);

  // Pace, and never touch a buffer the panel may still be scanning out: the
  // flip takes effect at the end of a refresh.
  int64_t wait = nextFrame - esp_timer_get_time();
  if (wait > 1000) vTaskDelay(pdMS_TO_TICKS(wait / 1000));
  while (esp_timer_get_time() < nextFrame || esp_timer_get_time() - flipped < 2000000 / REFRESH_HZ - 2000) {}
  nextFrame += FRAME_US;
  if (nextFrame < esp_timer_get_time()) nextFrame = esp_timer_get_time(); // fell behind; do not rush

  for (int y = 0; y < PANEL_HEIGHT; y++)
    for (int x = 0; x < PANEL_WIDTH; x++) {
      const uint8_t *c = renderer.frame[y][x];
      matrix->drawPixelRGB888(x, y, panelCurve[c[0]], panelCurve[c[1]], panelCurve[c[2]]);
    }
  matrix->flipDMABuffer();
  flipped = esp_timer_get_time();

  drawnFrames++;
  if (flipped > reportAt) {
    if (reportAt)
      Serial.printf("age %lu s, %d cells, %.1f fps, step max %lu us, draw max %lu us, brightness %d, heap %lu\n",
                    (unsigned long)age, population, drawnFrames / 10.0f, (unsigned long)simPeak,
                    (unsigned long)drawPeak, appliedBrightness, (unsigned long)ESP.getFreeHeap());
    reportAt = flipped + 10000000;
    drawnFrames = simPeak = drawPeak = 0;
  }
}
