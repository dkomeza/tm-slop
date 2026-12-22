// Runs the engine on a PC with the same memory limit, input code and downscaler
// as the board, without a window. For testing; not part of the sketch.
//
// See tools/host/build.sh for how to build it.
//
//   doom-host [options]
//     --frames N        stop after N panel frames (default 2000)
//     --tics N          game tics that pass per frame (default 1, i.e. 35 fps)
//     --zone KB         zone size (default DOOM_ZONE_KB)
//     --every N         put every Nth frame into the contact sheet (default 50)
//     --from N          first frame of the contact sheet
//     --out FILE        contact sheet, PNG
//     --map N           start E1MN instead of the title
//     --bot             walk around and shoot with the board's knob and buttons
//     --give            invulnerable, with all weapons and keys
//     --exit N          leave the level after N frames
//     --keys STRING     press engine keys, one per 20 frames: m menu, u up,
//                       d down, l left, r right, e enter, b back, t map, . none
//     --panel           simulate the panel's brightness curve
//     --trace           print the player's position and the random index per tic,
//                       to compare demo playback with another engine
//     --error           draw the missing data screen and quit

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomstat.h"
#include "doomdef.h"
#include "d_main.h"
#include "d_event.h"
#include "g_game.h"
#include "z_zone.h"
#include "i_system_e32.h"
#include "panel_view.h"
#include "engine_api.h"
#include "global_data.h"

#ifndef DOOM_ZONE_KB
#define DOOM_ZONE_KB 160
#endif

static int opt_frames = 2000, opt_tics = 1, opt_zone = DOOM_ZONE_KB, opt_every = 50, opt_from;
static int opt_trace, opt_map, opt_bot, opt_give, opt_exit, opt_panel;
static const char *opt_out, *opt_keys;

static int now, frame;
static int buttons, knob = 2048;
static unsigned char sram[4096];

// ---- PNG contact sheet: every LED is a 4x4 square, 8 frames per row

#define LED 4
#define COLS 6
#define MAXSHOTS 120

static unsigned char shots[MAXSHOTS][PANEL_W*PANEL_H*3];
static int numshots;

static uint32_t crc_table[256];

static void put32(unsigned char* p, uint32_t v)
{
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void chunk(FILE* f, const char* type, const unsigned char* data, uint32_t len)
{
    unsigned char b[8];
    uint32_t crc = 0xffffffff;

    put32(b, len);
    memcpy(b + 4, type, 4);
    fwrite(b, 1, 8, f);
    fwrite(data, 1, len, f);
    for (int i = 0; i < 4; i++)
        crc = crc_table[(crc ^ b[4+i]) & 0xff] ^ (crc >> 8);
    for (uint32_t i = 0; i < len; i++)
        crc = crc_table[(crc ^ data[i]) & 0xff] ^ (crc >> 8);
    put32(b, ~crc);
    fwrite(b, 1, 4, f);
}

static void write_png(const char* name, const unsigned char* rgb, int w, int h)
{
    for (uint32_t i = 0; i < 256; i++)
    {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xedb88320 ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }

    FILE* f = fopen(name, "wb");
    if (!f)
        return;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);

    unsigned char hdr[13] = {0};
    put32(hdr, w); put32(hdr + 4, h);
    hdr[8] = 8; hdr[9] = 2;
    chunk(f, "IHDR", hdr, 13);

    const int line = w*3 + 1;       // stored deflate blocks, one per line
    unsigned char* z = malloc(2 + h*(line + 5) + 4);
    unsigned char* p = z;
    uint32_t a = 1, b = 0;
    *p++ = 0x78; *p++ = 1;
    for (int y = 0; y < h; y++)
    {
        *p++ = y == h-1;
        *p++ = line; *p++ = line >> 8; *p++ = ~line; *p++ = ~line >> 8;
        *p = 0;
        memcpy(p + 1, rgb + y*w*3, w*3);
        for (int i = 0; i < line; i++)
            a = (a + p[i]) % 65521, b = (b + a) % 65521;
        p += line;
    }
    put32(p, b << 16 | a);
    chunk(f, "IDAT", z, p + 4 - z);
    chunk(f, "IEND", NULL, 0);
    free(z);
    fclose(f);
}

static void finish(int code)
{
    if (opt_out && numshots)
    {
        const int rows = (numshots + COLS-1) / COLS;
        const int w = COLS*(PANEL_W*LED + 8), h = rows*(PANEL_H*LED + 8);
        unsigned char* img = malloc(w*h*3);
        memset(img, 60, w*h*3);
        for (int s = 0; s < numshots; s++)
            for (int y = 0; y < PANEL_H*LED; y++)
                for (int x = 0; x < PANEL_W*LED; x++)
                    memcpy(&img[((s/COLS*(PANEL_H*LED + 8) + y)*w + s%COLS*(PANEL_W*LED + 8) + x)*3],
                           &shots[s][(y/LED*PANEL_W + x/LED)*3], 3);
        write_png(opt_out, img, w, h);
        printf("%s: %d frames\n", opt_out, numshots);
    }
    fflush(stdout);
    exit(code);
}

// ---- Platform interface

void I_Print(const char* line) { puts(line); }

void* I_ZoneBase(unsigned int* size)
{
    *size = opt_zone * 1024;
    return calloc(1, *size);
}

int I_GetTime_e32(void) { return now; }

void I_Yield(void) { now++; }

int I_BoardButtons(void) { return buttons; }

int I_BoardKnob(void) { return knob; }

void SramRead(unsigned char* dst, unsigned int size, unsigned int offset)
{
    memcpy(dst, sram + offset, size);
}

void SramWrite(const unsigned char* src, unsigned int size, unsigned int offset)
{
    memcpy(sram + offset, src, size);
}

void I_Error(const char* error, ...)
{
    va_list v;
    va_start(v, error);
    printf("I_Error at frame %d: ", frame);
    vprintf(error, v);
    printf("\n");
    finish(1);
    abort();
}

void I_ProcessKeyEvents(void)
{
    static int last = -1;
    static int held;

    if (!opt_keys || frame == last)
        return;
    last = frame;

    if (frame % 20 == 5 && frame / 20 < (int)strlen(opt_keys))
    {
        switch (opt_keys[frame / 20])
        {
            case 'm': held = KEYD_START; break;
            case 'u': held = KEYD_UP; break;
            case 'd': held = KEYD_DOWN; break;
            case 'l': held = KEYD_LEFT; break;
            case 'r': held = KEYD_RIGHT; break;
            case 'e': held = KEYD_A; break;
            case 'b': held = KEYD_B; break;
            case 't': held = KEYD_SELECT; break;
            default: held = 0;
        }
        if (held)
        {
            D_PostKey(held, 1);
        }
    }
    else if (frame % 20 == 15 && held)
    {
        D_PostKey(held, 0);
        held = 0;
    }
}

static void report(void)
{
    static int last_state = -1, last_map = -1, last_demo = -1;
    int used, peak;

    if (_g->gamestate == last_state && _g->gamemap == last_map && _g->demoplayback == last_demo && frame % 1000)
        return;
    last_state = _g->gamestate;
    last_map = _g->gamemap;
    last_demo = _g->demoplayback;

    Z_Usage(&used, &peak);
    printf("frame %5d state %d map %d%s hp %d kills %d/%d pos %d,%d zone %d peak %d\n", frame, last_state, last_map,
           last_demo ? " demo" : "", _g->player.health, _g->player.killcount, _g->totalkills,
           _g->player.mo ? _g->player.mo->x >> 16 : 0, _g->player.mo ? _g->player.mo->y >> 16 : 0, used, peak);
}

static void give(void)
{
    player_t* p = &_g->player;

    p->cheats |= CF_GODMODE;
    for (int i = 0; i < NUMCARDS; i++)
        p->cards[i] = true;
    p->weaponowned[wp_shotgun] = p->weaponowned[wp_chaingun] = p->weaponowned[wp_missile] = true;
    for (int i = 0; i < NUMAMMO; i++)
        p->ammo[i] = p->maxammo[i];
}

static void bot(void)
{
    // Walk most of the time, sweep the knob, shoot in bursts
    buttons = (frame % 100 < 85 ? BOARD_WALK : 0) | (frame % 60 < 20 ? BOARD_FIRE : 0);
    if (frame % 40 == 0)
        knob += rand() % 1601 - 800;
    knob = knob < 0 ? 0 : knob > 4095 ? 4095 : knob;
}

void I_ShowPanel(const unsigned char* rgb)
{
    if (frame >= opt_from && (frame - opt_from) % opt_every == 0 && numshots < MAXSHOTS)
    {
        unsigned char* s = shots[numshots++];
        for (int i = 0; i < PANEL_W*PANEL_H*3; i++)
        {
            // The panel driver maps values to PWM duty along the CIE L* curve;
            // show that duty the way an sRGB monitor would display the light.
            if (opt_panel)
            {
                const double l = rgb[i] * 100.0 / 255;
                const double y = l > 8 ? pow((l + 16) / 116, 3) : l / 903.3;
                const int steps = 1 << PANEL_COLOR_BITS;
                const double q = floor(y * (steps - 0.001)) / (steps - 1);
                s[i] = 255 * pow(q, 1/2.2) + 0.5;
            }
            else
                s[i] = rgb[i];
        }
    }

    if (frame == 0 && opt_map)
        G_DeferedInitNew(sk_hard, 1, opt_map);
    if (opt_give && _g->gamestate == GS_LEVEL && _g->leveltime == 10)
        give();
    if (opt_exit && frame && frame % opt_exit == 0 && _g->gamestate == GS_LEVEL)
        G_ExitLevel();
    if (opt_bot && frame > 10)
        bot();

    if (opt_trace && _g->gamestate == GS_LEVEL && _g->player.mo)
        printf("T %d %d %d %d %u %d %d\n", _g->gamemap, _g->leveltime, _g->player.mo->x, _g->player.mo->y,
               _g->player.mo->angle, _g->prndindex, _g->player.health);

    report();
    now += opt_tics;
    if (++frame >= opt_frames)
        finish(0);
}

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; i++)
    {
        const char* a = argv[i];
        const char* v = i + 1 < argc ? argv[i+1] : "";

        if (!strcmp(a, "--bot")) opt_bot = 1;
        else if (!strcmp(a, "--give")) opt_give = 1;
        else if (!strcmp(a, "--trace")) opt_trace = 1;
        else if (!strcmp(a, "--panel")) opt_panel = 1;
        else if (!strcmp(a, "--error"))
        {
            PV_ErrorScreen(shots[numshots++], "NO GAME DATA", "RUN MAKE_WAD.PY\nON THE COMPUTER,\nTHEN UPLOAD\nAGAIN");
            opt_out = "error.png";
            finish(0);
        }
        else if (!strcmp(a, "--frames")) opt_frames = atoi(v), i++;
        else if (!strcmp(a, "--tics")) opt_tics = atoi(v), i++;
        else if (!strcmp(a, "--zone")) opt_zone = atoi(v), i++;
        else if (!strcmp(a, "--every")) opt_every = atoi(v), i++;
        else if (!strcmp(a, "--from")) opt_from = atoi(v), i++;
        else if (!strcmp(a, "--map")) opt_map = atoi(v), i++;
        else if (!strcmp(a, "--exit")) opt_exit = atoi(v), i++;
        else if (!strcmp(a, "--out")) opt_out = v, i++;
        else if (!strcmp(a, "--keys")) opt_keys = v, i++;
        else return printf("unknown option %s\n", a), 2;
    }

    if (!D_HaveGameData())
        return printf("no game data, run tools/make_wad.py first\n"), 2;

    D_RunGame();
    return 0;
}
