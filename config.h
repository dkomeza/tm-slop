// Hardware configuration for the "Super Cool Lab Setup" board (rev 0.1)
// with an ESP32-S3-DevKitC in MOD4. Everything board-specific lives here.
#pragma once

// Panel geometry: one 64 wide x 32 tall HUB75 panel on CON1.
#define PANEL_WIDTH 64
#define PANEL_HEIGHT 32
#define PANEL_CHAIN 1

// 0-255. A fully white 64x32 panel can pull ~4 A at 5 V, so start low
// and only raise this when the panel has its own 5 V supply. This is the
// brightness used when the potentiometer is not available.
#define PANEL_BRIGHTNESS 64

// Brightness range covered by the potentiometer (VR1).
#define PANEL_BRIGHTNESS_MIN 6
#define PANEL_BRIGHTNESS_MAX 255
// 1 = potentiometer sets the brightness (falls back to PANEL_BRIGHTNESS if
// the pin is found floating at boot, i.e. JP2 is not fitted). 0 = ignore it.
#define POT_BRIGHTNESS 1

// Software current limit. The firmware estimates the panel current of every
// frame and turns the brightness down when a frame would exceed PANEL_MAX_MA,
// so a canvas painted solid white cannot brown out the supply even with the
// potentiometer at maximum. Set PANEL_MAX_MA to what your 5 V supply can
// spare for the panel.
#define PANEL_FULL_WHITE_MA 4000
#define PANEL_MAX_MA 2000

// Colour depth of the panel driver in bits per channel (4-8). This is the
// main RAM knob: the HUB75 library keeps two frame buffers plus two DMA
// descriptor lists on the heap, and their size grows with the depth.
// For this 64x32 panel with double buffering (library 3.0.13 / 3.1.3):
//   8 bit: 57.3 KB, ~110 Hz refresh      6 bit: 36.9 KB, ~210 Hz refresh
//   7 bit: 53.2 KB, ~110 Hz refresh      5 bit: 26.6 KB, ~400 Hz refresh
// The games use flat, saturated colours, so 6 bit looks the same as 8 here,
// leaves 20 KB more for Wi-Fi and refreshes twice as often (kinder to phone
// cameras). At start-up the sketch checks the heap and steps the depth down
// by itself, to PANEL_COLOR_DEPTH_MIN at the lowest, if this does not fit.
#define PANEL_COLOR_DEPTH 6
#define PANEL_COLOR_DEPTH_MIN 4

// Heap that should still be free once the panel driver has its memory, for
// Wi-Fi, lwIP, the network task and the worst case of every socket's send
// buffer being full at once (see "Memory" in the README). The start-up check
// lowers the colour depth until this holds. If even PANEL_COLOR_DEPTH_MIN
// leaves less than HEAP_MIN_AFTER_PANEL, the sketch stops with a message on
// Serial instead of starting Wi-Fi with too little memory.
#define HEAP_RESERVE_AFTER_PANEL 150000
#define HEAP_MIN_AFTER_PANEL 90000
// The 10-second status line shouts when free heap drops below this.
#define HEAP_LOW_WATER 30000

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

// ---- Party console ---------------------------------------------------------

// Open Wi-Fi network the phones join. Keep it short: it is drawn on the
// panel in large letters (5 characters fit next to the QR code) and encoded
// in the join QR code (8 characters is the most that fits).
#define PARTY_SSID "PARTY"
#define PARTY_WIFI_CHANNEL 6

// Phones that may be on the network at once. 8 is the ceiling: the DHCP
// server built into the ESP32 Arduino core only keeps 8 leases
// (CONFIG_LWIP_DHCPS_MAX_STATION_NUM=8). See README.
#define PARTY_MAX_PHONES 8

// The console's address. A public-looking address rather than 192.168.4.1
// because some Android builds (notably Samsung) only raise the "sign in to
// network" prompt for those. It is also what players type into a normal
// browser.
#define PARTY_IP 4, 3, 2, 1

// 1 = show a "join this Wi-Fi" QR code in the lobby, 0 = large text only.
#define PARTY_SHOW_QR 1
