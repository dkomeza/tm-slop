// tm-slop: room-scale party console.
//
// An ESP32-S3 drives a 64x32 HUB75 panel and opens its own Wi-Fi network.
// Phones that join it get a controller page (captive portal, no app, no
// internet) and play together on the panel: snake, a shared paint canvas
// and tron.
//
// This file is only the hardware glue. The console itself lives in src/:
//   src/core  games, lobby, players   (pure C++, also runs in tools/sim)
//   src/net   HTTP / WebSocket / DNS server over lwIP sockets
//   src/web   the controller page, gzipped into a header
//
// Core 0: Wi-Fi, lwIP and the network task.  Core 1: game loop and panel.

#include <WiFi.h>
#include <esp_netif.h>
#include <esp_heap_caps.h>
#include <esp_wifi.h>
#include <driver/rtc_io.h>

#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#include <mutex>

#include "config.h"
#include "src/core/app.h"
#include "src/net/server.h"
#include "src/web/page_gz.h"

SET_LOOP_TASK_STACK_SIZE(12 * 1024);

static MatrixPanel_I2S_DMA *matrix = nullptr;
static pc::App app;
static pc::Server server;
static pc::Frame frame;
static std::mutex consoleLock;  // guards app and server state

static bool potUsable = false;
static uint8_t appliedBrightness = 0;
static uint32_t framesDrawn = 0;
static uint32_t worstFrameMs = 0;

// ---- panel -------------------------------------------------------------------

static void showFrame() {
  for (int y = 0; y < pc::H; y++) {
    for (int x = 0; x < pc::W; x++) {
      const uint8_t *p = frame.px[y][x];
      matrix->drawPixelRGB888(x, y, p[0], p[1], p[2]);
    }
  }
  matrix->flipDMABuffer();
}

// ---- memory ---------------------------------------------------------------------
//
// No PSRAM on this board: the panel driver, Wi-Fi, lwIP and every task stack
// share about 258 KB of internal heap. The panel driver takes its share first
// (it needs DMA-capable memory in fairly large pieces, and library 3.0.13
// crashes instead of failing cleanly when the second descriptor list does
// not fit), so its needs are worked out and test-allocated before begin().

// Free heap at each start-up step, kept so the numbers can be repeated on
// Serial later (the first lines scroll by before a monitor is attached).
static uint32_t bootHeap[4];  // at start, panel running, Wi-Fi up, server running

static void heapLine(const char *when, int step = -1) {
  uint32_t freeNow = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  if (step >= 0 && step < 4) bootHeap[step] = freeNow;
  Serial.printf("[mem] %-22s free %6u  largest block %6u  min ever %6u  | DMA-capable: free %6u largest %6u\n",
                when, (unsigned)freeNow, (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
}

// What the HUB75 library is going to allocate. (Methods rather than free
// functions: the Arduino IDE hoists prototypes of free functions above this
// struct, where the type is not yet known.)
struct PanelNeed {
  uint32_t rowBytes;   // one block per pair of rows, per buffer
  int rowBlocks;
  uint32_t listBytes;  // one DMA descriptor list per buffer
  int listBlocks;
  uint32_t total;
  int refreshHz;

  // Mirrors MatrixPanel_I2S_DMA::setupDMA() of the HUB75 library (3.0.13 and
  // 3.1.3 agree): row buffers of width * depth 16-bit words, and a descriptor
  // list whose length depends on how many of the low bits are shown only
  // once per frame ("lsbMsbTransitionBit"), which the library picks to reach
  // its minimum refresh rate (60 Hz) at its default 8 MHz pixel clock.
  void work(int depth, bool doubleBuffer) {
    const int width = PANEL_WIDTH * PANEL_CHAIN;
    const int rowPairs = PANEL_HEIGHT / 2;
    const uint32_t nsPerLatch = (uint32_t)width * 125;  // 8 MHz: 125 ns per pixel
    int transition = 0, hz = 0;
    for (;;) {
      uint32_t nsPerRow = (uint32_t)depth * nsPerLatch;
      for (int i = transition + 1; i < depth; i++) nsPerRow += (1u << (i - transition - 1)) * nsPerLatch;
      hz = (int)(1000000000UL / (nsPerRow * (uint32_t)rowPairs));
      if (hz > 60 || transition >= depth - 1) break;
      transition++;
    }
    const int dmaMax = 4092;  // the library's DMA_MAX
    int perRow = (width * depth * 2 + dmaMax - 1) / dmaMax;
    for (int i = transition + 1; i < depth; i++) {
      perRow += (1 << (i - transition - 1)) * ((width * 2 + dmaMax - 1) / dmaMax);
    }
    rowBytes = (uint32_t)width * depth * 2;
    rowBlocks = rowPairs * (doubleBuffer ? 2 : 1);
    listBytes = (uint32_t)perRow * rowPairs * 12;  // sizeof(dma_descriptor_t)
    listBlocks = doubleBuffer ? 2 : 1;
    total = rowBytes * rowBlocks + listBytes * listBlocks;
    refreshHz = hz;
  }

  // Allocates what the library is about to, in the same order and with a
  // little slack, and frees it again. Nothing else is running yet, so if
  // this works, so will begin().
  bool fits() const {
    void *blocks[2 * (PANEL_HEIGHT / 2) + 2];
    int count = 0;
    bool ok = true;
    for (int i = 0; ok && i < rowBlocks; i++) {
      void *p = heap_caps_malloc(rowBytes + 64, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
      if (p) blocks[count++] = p; else ok = false;
    }
    for (int i = 0; ok && i < listBlocks; i++) {
      void *p = heap_caps_malloc(listBytes + listBytes / 8, MALLOC_CAP_DMA);
      if (p) blocks[count++] = p; else ok = false;
    }
    while (count) heap_caps_free(blocks[--count]);
    return ok;
  }
};

// Without a panel there is nothing to draw the message on: say it on Serial,
// keep saying it, and do not crash.
static void fatalNoPanel(const char *why) {
  for (;;) {
    Serial.printf("FATAL: %s\n", why);
    heapLine("at failure");
    delay(3000);
  }
}

// With the panel running: message on the panel and, repeated, on Serial.
static void fatal(const char *line1, const char *line2) {
  for (;;) {
    Serial.printf("FATAL: %s %s\n", line1, line2);
    heapLine("at failure");
    if (matrix) {
      frame.clear();
      frame.text5c(pc::W / 2, 6, line1, pc::RGB{255, 40, 40});
      frame.text3c(pc::W / 2, 20, line2, pc::RGB{200, 200, 200});
      showFrame();
    }
    delay(3000);
  }
}

// ---- brightness: potentiometer plus a current limit -------------------------------

static void detectPot() {
#if POT_BRIGHTNESS
  // A pot holds the pin wherever it is set; a floating pin follows the
  // internal pull resistors from rail to rail.
  analogRead(PIN_POT);  // sets the pin up for the ADC
  rtc_gpio_pullup_dis((gpio_num_t)PIN_POT);
  rtc_gpio_pulldown_en((gpio_num_t)PIN_POT);
  delay(5);
  int low = analogRead(PIN_POT);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_POT);
  rtc_gpio_pullup_en((gpio_num_t)PIN_POT);
  delay(5);
  int high = analogRead(PIN_POT);
  rtc_gpio_pullup_dis((gpio_num_t)PIN_POT);
  potUsable = (high - low) < 2500;
  Serial.printf("Potentiometer: pulled low %d, pulled high %d -> %s\n", low, high,
                potUsable ? "in use for brightness" : "pin is floating (JP2?), using PANEL_BRIGHTNESS");
#else
  potUsable = false;
#endif
}

static uint8_t wantedBrightness() {
  static float smooth = -1;
  static uint8_t held = PANEL_BRIGHTNESS;
  if (!potUsable) return PANEL_BRIGHTNESS;
  int raw = analogRead(PIN_POT);
  if (smooth < 0) smooth = raw;
  smooth += (raw - smooth) * 0.08f;
  int b = PANEL_BRIGHTNESS_MIN +
          (int)(smooth * (PANEL_BRIGHTNESS_MAX - PANEL_BRIGHTNESS_MIN) / 4095.0f + 0.5f);
  if (b < PANEL_BRIGHTNESS_MIN) b = PANEL_BRIGHTNESS_MIN;
  if (b > PANEL_BRIGHTNESS_MAX) b = PANEL_BRIGHTNESS_MAX;
  if (abs(b - held) >= 2) held = (uint8_t)b;  // hysteresis against ADC noise
  return held;
}

static void updateBrightness() {
  uint32_t sum = 0;
  const uint8_t *p = &frame.px[0][0][0];
  for (int i = 0; i < pc::CELLS * 3; i++) sum += p[i];
  uint32_t target = wantedBrightness();
  // Estimated current at full brightness, in mA.
  uint32_t fullMa = (uint32_t)((uint64_t)PANEL_FULL_WHITE_MA * sum / (pc::CELLS * 765u));
  if (fullMa > PANEL_MAX_MA) {
    uint32_t cap = 255u * PANEL_MAX_MA / fullMa;
    if (cap < target) target = cap;
  }
  if (target < 1) target = 1;
  // Dim at once, brighten gently, so the limiter never flickers.
  uint8_t next = appliedBrightness;
  if (target < next) {
    next = (uint8_t)target;
  } else if (target > next) {
    next = (uint8_t)(next + ((target - next > 4) ? 4 : (target - next)));
  }
  if (next != appliedBrightness) {
    appliedBrightness = next;
    matrix->setBrightness8(next);
  }
}

// ---- buttons ---------------------------------------------------------------------

// A method rather than a free function: the Arduino IDE hoists prototypes of
// free functions above this struct, where the type is not yet known.
struct Debounced {
  uint8_t pin;
  bool down;
  uint32_t changedAt;

  // True once per press.
  bool pressed(uint32_t now) {
    bool raw = digitalRead(pin) == LOW;
    if (raw != down && now - changedAt > 30) {
      down = raw;
      changedAt = now;
      return raw;
    }
    return false;
  }
};
static Debounced btnSw1 = {PIN_SW1, false, 0};
static Debounced btnEnc = {PIN_ENC_PUSH, false, 0};

// ---- network ----------------------------------------------------------------------

static void netTask(void *) {
  for (;;) server.poll(5, consoleLock);
}

static void startWifi() {
  IPAddress ip(PARTY_IP);
  IPAddress mask(255, 255, 255, 0);
  IPAddress leaseStart(ip[0], ip[1], ip[2], ip[3] + 1);

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  // Gateway and DNS are both the console, so every name a phone looks up
  // lands on us and its captive-portal check finds the controller page.
  if (!WiFi.softAPConfig(ip, ip, mask, leaseStart, ip)) fatal("WIFI", "AP CONFIG FAILED");
  if (!WiFi.softAP(PARTY_SSID, nullptr, PARTY_WIFI_CHANNEL, 0, PARTY_MAX_PHONES)) {
    fatal("WIFI", "AP START FAILED");
  }

  // Short DHCP leases: the DHCP server only remembers 8 phones, so the
  // lease of one that went home has to expire quickly to make room.
  esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (ap) {
    uint32_t leaseMinutes = 5;
    esp_netif_dhcps_stop(ap);
    esp_err_t err = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_IP_ADDRESS_LEASE_TIME,
                                           &leaseMinutes, sizeof(leaseMinutes));
    esp_err_t err2 = esp_netif_dhcps_start(ap);
    Serial.printf("DHCP lease time 5 min: %s, restart: %s\n", esp_err_to_name(err),
                  esp_err_to_name(err2));
  }
  // Forget a phone that has been silent for a minute, so it stops holding
  // one of the 8 Wi-Fi seats.
  esp_wifi_set_inactive_time(WIFI_IF_AP, 60);

  Serial.printf("Wi-Fi \"%s\" (open) on channel %d, console at http://%s/\n", PARTY_SSID,
                PARTY_WIFI_CHANNEL, WiFi.softAPIP().toString().c_str());
}

// ---- Arduino -----------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  pinMode(PIN_SW1, INPUT_PULLUP);
  pinMode(PIN_ENC_PUSH, INPUT_PULLUP);

  HUB75_I2S_CFG::i2s_pins pins = {PIN_R1, PIN_G1, PIN_B1, PIN_R2, PIN_G2,
                                  PIN_B2, PIN_A,  PIN_B,  PIN_C,  PIN_D,
                                  PIN_E,  PIN_LAT, PIN_OE, PIN_CLK};
  HUB75_I2S_CFG config(PANEL_WIDTH, PANEL_HEIGHT, PANEL_CHAIN, pins);
  config.double_buff = true;  // draw off-screen, flip once per frame

  // The panel goes first, while the heap is still in one piece. Pick the
  // deepest colour depth that fits and leaves room for the network.
  heapLine("at start", 0);
  int depth = PANEL_COLOR_DEPTH;
  if (depth > 8) depth = 8;  // the frame is 8 bits per channel; more only costs RAM
  PanelNeed need;
  for (;;) {
    need.work(depth, true);
    uint32_t freeNow = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    bool last = depth <= PANEL_COLOR_DEPTH_MIN;
    uint32_t keep = last ? (uint32_t)HEAP_MIN_AFTER_PANEL : (uint32_t)HEAP_RESERVE_AFTER_PANEL;
    if (freeNow >= need.total + keep && need.fits()) {
      if (freeNow < need.total + (uint32_t)HEAP_RESERVE_AFTER_PANEL) {
        Serial.println("[mem] WARNING: less memory left for the network than planned; expect trouble "
                       "with many phones. Please report the [mem] lines.");
      }
      break;
    }
    Serial.printf("[mem] %d-bit colour: panel needs %u bytes, want %u left for the network, %u free: %s\n",
                  depth, (unsigned)need.total, (unsigned)keep, (unsigned)freeNow,
                  last ? "giving up" : "trying one bit less");
    if (last) {
      fatalNoPanel("not enough free memory for the panel plus Wi-Fi. Check that Tools > PSRAM is "
                   "Disabled and that nothing was added to the sketch; see Memory in the README.");
    }
    depth--;
  }
  Serial.printf("[mem] panel: %d-bit colour, double buffered: %d x %u + %d x %u = %u bytes, about %d Hz refresh\n",
                depth, need.rowBlocks, (unsigned)need.rowBytes, need.listBlocks, (unsigned)need.listBytes,
                (unsigned)need.total, need.refreshHz);
  config.setPixelColorDepthBits((uint8_t)depth);

  matrix = new MatrixPanel_I2S_DMA(config);
  if (!matrix->begin()) {
    matrix = nullptr;
    fatalNoPanel("the HUB75 library could not start the panel (begin() failed)");
  }
  heapLine("panel running", 1);
  appliedBrightness = PANEL_BRIGHTNESS;
  matrix->setBrightness8(appliedBrightness);

  frame.clear();
  frame.text5c(pc::W / 2, 12, "PARTY", pc::RGB{255, 200, 0});
  showFrame();

  detectPot();
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < (uint32_t)HEAP_MIN_AFTER_PANEL) {
    fatal("MEMORY", "TOO LOW FOR WIFI");
  }
  startWifi();
  heapLine("wifi access point up", 2);

  pc::AppConfig appCfg;
  appCfg.ssid = PARTY_SSID;
  appCfg.maxPlayersPerIp = 1;
  appCfg.showQr = PARTY_SHOW_QR;
  app.begin(esp_random(), &server, appCfg);

  pc::ServerConfig srvCfg;
  srvCfg.ip = (uint32_t)WiFi.softAPIP();  // network byte order
  srvCfg.httpPort = 80;
  srvCfg.dnsPort = 53;
  srvCfg.maxWsPerIp = 2;
  srvCfg.page = pc::PAGE_GZ;
  srvCfg.pageLen = pc::PAGE_GZ_LEN;
  if (!server.begin(srvCfg, &app)) fatal("NET", "SERVER FAILED");

  if (xTaskCreatePinnedToCore(netTask, "party-net", 6144, nullptr, 3, nullptr, 0) != pdPASS) {
    fatal("NET", "TASK NO MEMORY");
  }
  heapLine("server running", 3);
  Serial.println("Party console ready.");
}

void loop() {
  static uint32_t nextFrame = millis();
  static uint32_t lastFrameAt = millis();
  static uint32_t lastReport = 0;

  uint32_t now = millis();
  if (now - lastFrameAt > worstFrameMs) worstFrameMs = now - lastFrameAt;
  lastFrameAt = now;

  bool sw1 = btnSw1.pressed(now);
  bool enc = btnEnc.pressed(now);
  {
    std::lock_guard<std::mutex> guard(consoleLock);
    if (sw1) app.button(pc::Button::Sw1);
    if (enc) app.button(pc::Button::Encoder);
    app.tick(now);
    app.render(frame);
  }
  showFrame();
  updateBrightness();
  framesDrawn++;

  if (now - lastReport >= 10000) {
    pc::ServerStats st;
    int online, sockets;
    {
      std::lock_guard<std::mutex> guard(consoleLock);
      st = server.stats();
      online = app.onlineCount();
      sockets = server.connCount();
    }
    uint32_t heapFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    Serial.printf("[%lus] phones on wifi %d, players %d, sockets %d | %.1f fps, worst frame %lu ms | "
                  "heap free %u, min ever %u, largest block %u%s | ws opened %lu closed %lu msgs %lu, "
                  "http %lu, dns %lu, errors %lu, flood kicks %lu, timeouts %lu | brightness %u\n",
                  (unsigned long)(now / 1000), WiFi.softAPgetStationNum(), online, sockets,
                  framesDrawn * 1000.0f / (float)(now - lastReport), (unsigned long)worstFrameMs,
                  (unsigned)heapFree, (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  heapFree < (uint32_t)HEAP_LOW_WATER ? " LOW MEMORY" : "",
                  (unsigned long)st.wsOpened, (unsigned long)st.wsClosed,
                  (unsigned long)st.wsMessages, (unsigned long)st.httpRequests,
                  (unsigned long)st.dnsQueries, (unsigned long)st.protocolErrors,
                  (unsigned long)st.rateKicks, (unsigned long)st.timeouts, appliedBrightness);
    static uint8_t reports = 0;
    if (reports++ % 6 == 0) {  // once a minute, for whoever opened the monitor late
      Serial.printf("[mem] free heap during start-up: %u at start, %u panel running, %u wifi up, "
                    "%u server running\n",
                    (unsigned)bootHeap[0], (unsigned)bootHeap[1], (unsigned)bootHeap[2],
                    (unsigned)bootHeap[3]);
    }
    lastReport = now;
    framesDrawn = 0;
    worstFrameMs = 0;
  }

  // 60 frames per second.
  nextFrame += 16;
  int32_t wait = (int32_t)(nextFrame - millis());
  if (wait > 0) {
    delay((uint32_t)wait);
  } else if (wait < -100) {
    nextFrame = millis();
  }
}
