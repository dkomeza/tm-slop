// Playing with one knob and two buttons.

#ifndef __BOARD_INPUT__
#define __BOARD_INPUT__

#include "d_ticcmd.h"

void BI_Poll(void);                     // menus and starting a game
void BI_AddToTiccmd(ticcmd_t* cmd);     // once per game tic while playing

#endif
