<img src="assets/icon.svg" width="64" height="64" alt="">

# tm-slop

Created in [T3 Code](https://t3.codes).

An ESP32-S3-WROOM driving a 64x32 HUB75 LED matrix.

## Build

1. Open this folder in Arduino IDE (the sketch is `tm-slop.ino`).
2. Boards Manager: install **esp32** by Espressif, then select **ESP32S3 Dev Module**.
3. Library Manager: install **ESP32 HUB75 LED MATRIX PANEL DMA Display** and **Adafruit GFX Library**.
4. Set the pins in `config.h` to match the wiring, then upload.

The bring-up sketch shows red, green, blue, then a plasma with a white pixel in the top-left corner.
