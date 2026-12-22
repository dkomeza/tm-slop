// Turns the 8 bit frame buffer into a 64x32 RGB frame and draws everything that
// has to be legible at that size: HUD, messages, menus, intermission.

#ifndef __PANEL_VIEW__
#define __PANEL_VIEW__

#define PANEL_W 64
#define PANEL_H 32

#ifdef __cplusplus
extern "C" {
#endif

void PV_SetPalette(const unsigned char* pal);
void PV_StartWipe(void);
const unsigned char* PV_Compose(const unsigned short* fb);

// For use without a running game, e.g. error screens. rgb is PANEL_W*PANEL_H*3.
// Brightness steps of the panel per colour, in bits. The view is dithered to it.
#define PANEL_COLOR_BITS 6

void PV_ErrorScreen(unsigned char* rgb, const char* title, const char* text);

#ifdef __cplusplus
}
#endif

#endif
