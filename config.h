// Hardware configuration for the "Super Cool Lab Setup" board (rev 0.1)
// with an ESP32-S3-DevKitC in MOD4. Everything board-specific lives here.
#pragma once

// Panel geometry: one 64 wide x 32 tall HUB75 panel on CON1.
#define PANEL_WIDTH 64
#define PANEL_HEIGHT 32
#define PANEL_CHAIN 1

// 0-255. A fully white 64x32 panel can pull ~4 A at 5 V, so start low
// and only raise this when the panel has its own 5 V supply.
#define PANEL_BRIGHTNESS 64

// HUB75 pins. The panel is driven through the two 74AHC245 buffers, which
// reuse the LCD, switch and encoder nets, so each pin is listed with the
// schematic net that carries it.
#define PIN_R1 13  // LCD_SDO
#define PIN_G1 47  // SW2
#define PIN_B1 12  // LCD_CLK
#define PIN_R2 11  // LCD_DIN
#define PIN_G2 35  // SW3
#define PIN_B2 38  // LCD_DC
#define PIN_A 42   // LCD_RST
#define PIN_B 16   // GPIO_A
#define PIN_C 10   // LCD_CS
#define PIN_D 15   // GPIO_B
#define PIN_E -1   // LCD_BL (GPIO14) via R4; only 64-row panels need it
#define PIN_CLK 48 // HUB_CLK_3
#define PIN_LAT 37 // ENC_A
#define PIN_OE 36  // ENC_B

// Inputs that stay free while the panel is running. SW2, SW3 and the
// encoder rotation share pins with the panel, so their JP6 jumpers must be
// removed; only these three remain usable.
#define PIN_SW1 5       // active low, 47k pull-up on the board
#define PIN_ENC_PUSH 21 // active low, 47k pull-up on the board (JP6 9-10)
#define PIN_POT 4       // VR1 on AIN, needs JP2 fitted

// Game controls. Set USE_KNOB to 0 if JP2 is not fitted or the view turns by
// itself, and flip KNOB_REVERSED if turning the knob right looks left.
#define USE_KNOB 1
#define KNOB_REVERSED 0
