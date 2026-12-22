#include <stdio.h>
#include <string.h>

#include "doomstat.h"
#include "doomdef.h"
#include "d_main.h"
#include "d_event.h"
#include "z_zone.h"
#include "doom_iwad.h"
#include "engine_api.h"

#include "global_data.h"

void InitGlobals(void);

_Static_assert(DOOM_KEY_USE == KEYD_A && DOOM_KEY_FIRE == KEYD_B && DOOM_KEY_STRAFE_LEFT == KEYD_L &&
               DOOM_KEY_STRAFE_RIGHT == KEYD_R && DOOM_KEY_UP == KEYD_UP && DOOM_KEY_DOWN == KEYD_DOWN &&
               DOOM_KEY_LEFT == KEYD_LEFT && DOOM_KEY_RIGHT == KEYD_RIGHT && DOOM_KEY_MENU == KEYD_START &&
               DOOM_KEY_MAP == KEYD_SELECT, "key numbers");

int D_HaveGameData(void)
{
    return doom_iwad_len > 0;
}

void D_RunGame(void)
{
    Z_Init();
    InitGlobals();
    D_DoomMain();
}

void D_PostKey(int key, int down)
{
    event_t ev;

    memset(&ev, 0, sizeof(ev));
    ev.type = down ? ev_keydown : ev_keyup;
    ev.data1 = key;
    D_PostEvent(&ev);
}

const char* D_Status(void)
{
    static char text[16];

    if (_g->gamestate == GS_DEMOSCREEN)
        return "title";

    snprintf(text, sizeof(text), "E%dM%d%s", _g->gameepisode, _g->gamemap, _g->demoplayback ? " demo" : "");
    return text;
}
