// tm-slop: ESP32-S3-WROOM driving a 64x32 HUB75 LED matrix.
//
// Bring-up sketch: solid red, green, blue (checks colour wiring), then a
// plasma with a white pixel at (0,0) (checks orientation and row scanning).

#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

#include "config.h"

static MatrixPanel_I2S_DMA *matrix = nullptr;
static uint8_t sinLut[256];

static void showFrame() {
  matrix->flipDMABuffer();
}

static void fill(uint8_t r, uint8_t g, uint8_t b) {
  matrix->fillScreenRGB888(r, g, b);
  showFrame();
}

static void drawPlasma(uint32_t t) {
  for (int y = 0; y < PANEL_HEIGHT; y++) {
    for (int x = 0; x < PANEL_WIDTH; x++) {
      uint8_t v = sinLut[(uint8_t)(x * 6 + t)] / 3
                + sinLut[(uint8_t)(y * 9 - t * 2)] / 3
                + sinLut[(uint8_t)((x + y) * 4 + t / 2)] / 3;
      uint8_t hue = v + t / 4;
      matrix->drawPixelRGB888(x, y, sinLut[hue], sinLut[(uint8_t)(hue + 85)],
                              sinLut[(uint8_t)(hue + 170)]);
    }
  }
  matrix->drawPixelRGB888(0, 0, 255, 255, 255);
}

void setup() {
  Serial.begin(115200);

  for (int i = 0; i < 256; i++) {
    sinLut[i] = (uint8_t)(127.5f + 127.5f * sinf(i * 2.0f * PI / 256.0f));
  }

  HUB75_I2S_CFG::i2s_pins pins = {PIN_R1, PIN_G1, PIN_B1, PIN_R2, PIN_G2,
                                  PIN_B2, PIN_A,  PIN_B,  PIN_C,  PIN_D,
                                  PIN_E,  PIN_LAT, PIN_OE, PIN_CLK};
  HUB75_I2S_CFG config(PANEL_WIDTH, PANEL_HEIGHT, PANEL_CHAIN, pins);
  config.double_buff = true; // draw off-screen, flip once per frame

  matrix = new MatrixPanel_I2S_DMA(config);
  if (!matrix->begin()) {
    Serial.println("Matrix init failed (not enough DMA memory?)");
    while (true) delay(1000);
  }
  matrix->setBrightness8(PANEL_BRIGHTNESS);

  fill(255, 0, 0);
  delay(500);
  fill(0, 255, 0);
  delay(500);
  fill(0, 0, 255);
  delay(500);
}

void loop() {
  drawPlasma(millis() / 16);
  showFrame();
}
