// What the board code needs from the engine. Unlike the engine's own headers
// this one can be included from C++.

#ifndef ENGINE_API_H
#define ENGINE_API_H

#ifdef __cplusplus
extern "C" {
#endif

// Same numbers as KEYD_* in doomdef.h
enum
{
    DOOM_KEY_USE = 1,       // also: select in menus
    DOOM_KEY_FIRE = 2,      // also: back in menus
    DOOM_KEY_STRAFE_LEFT = 3,
    DOOM_KEY_STRAFE_RIGHT = 4,
    DOOM_KEY_UP = 5,
    DOOM_KEY_DOWN = 6,
    DOOM_KEY_LEFT = 7,
    DOOM_KEY_RIGHT = 8,
    DOOM_KEY_MENU = 9,
    DOOM_KEY_MAP = 10
};

int D_HaveGameData(void);
void D_RunGame(void);                   // never returns
void D_PostKey(int key, int down);
const char* D_Status(void);             // e.g. "E1M5 demo"

void Z_Usage(int* used, int* peak);

#ifdef __cplusplus
}
#endif

#endif
