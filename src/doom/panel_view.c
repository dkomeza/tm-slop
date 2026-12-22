/*
 *  Copyright (C) 2026 the tm-slop authors
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU General Public License
 *  as published by the Free Software Foundation; either version 2
 *  of the License, or (at your option) any later version.
 *
 * DESCRIPTION:
 *      Panel compositor: box filter from the rendered view to 64x32 LEDs, plus
 *      a HUD, menus and texts in a 3x5 pixel font.
 */

#include <math.h>
#include <string.h>

#include "doomstat.h"
#include "doomdef.h"
#include "hu_stuff.h"
#include "m_menu.h"
#include "m_random.h"
#include "p_pspr.h"
#include "d_items.h"
#include "am_map.h"
#include "wi_stuff.h"
#include "i_system.h"
#include "i_system_e32.h"
#include "panel_view.h"

#include "global_data.h"

#define XS (SCREENWIDTH / PANEL_W)
#define YS (SCREENHEIGHT / PANEL_H)

#define LIN_ONE   4095              // full scale of the linear light values
#define ENC_SHIFT 2

// The renderer's output is dark by LED standards: a lot of it lands in the
// lowest few steps of the panel. This is the light gain in percent for each
// step of the BRIGHT menu option.
static const unsigned short gain_percent[6] = {160, 200, 250, 320, 420, 560};

static unsigned char out[PANEL_H][PANEL_W][3];
static unsigned char wipe_old[PANEL_H][PANEL_W][3];
static short wipe_y[PANEL_W/2];
static boolean wiping;
static int wipe_tic;

static unsigned short linear[256][3];                       // palette, linear light
static unsigned char encode[(LIN_ONE >> ENC_SHIFT) + 1];    // linear to panel value
static const unsigned char* cur_pal;
static unsigned int cur_gamma;

typedef struct { unsigned char r, g, b; } rgb_t;

static const rgb_t white  = {255, 255, 255};
static const rgb_t grey   = {120, 120, 120};
static const rgb_t red    = {255, 40, 24};
static const rgb_t yellow = {255, 200, 40};
static const rgb_t green  = {60, 220, 60};
static const rgb_t blue   = {60, 90, 255};

//
// 3x5 font, one octal digit per row from the top, from ' ' to '_'
//
static const unsigned short font[64] =
{
    000000, 022202, 055000, 057575, 036236, 051245, 025253, 022000,
    012221, 042224, 005250, 002720, 000024, 000700, 000002, 011244,
    075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111,
    075757, 075717, 002020, 002024, 012421, 007070, 042124, 071202,
    075743, 025755, 065656, 034443, 065556, 074647, 074644, 034553,
    055755, 072227, 011152, 055655, 044447, 057755, 065555, 025552,
    065644, 025563, 065655, 034216, 072222, 055557, 055552, 055775,
    055255, 055222, 071247, 064446, 044211, 031113, 025000, 000007
};

static void DrawChar(unsigned char (*dst)[PANEL_W][3], int x, int y, int c, rgb_t col)
{
    if (c >= 'a' && c <= 'z')
        c -= 32;
    if (c < 32 || c > 95)
        return;

    const unsigned int bits = font[c - 32];

    for (int row = 0; row < 5; row++)
        for (int i = 0; i < 3; i++)
        {
            const int px = x + i, py = y + row;

            if (!(bits >> ((4-row)*3 + (2-i)) & 1))
                continue;
            if ((unsigned)px >= PANEL_W || (unsigned)py >= PANEL_H)
                continue;

            dst[py][px][0] = col.r;
            dst[py][px][1] = col.g;
            dst[py][px][2] = col.b;
        }
}

static void DrawText(unsigned char (*dst)[PANEL_W][3], int x, int y, const char* s, rgb_t col)
{
    for (; *s; s++, x += 4)
        DrawChar(dst, x, y, *s, col);
}

static void DrawCentered(int y, const char* s, rgb_t col)
{
    DrawText(out, (PANEL_W + 1 - (int)strlen(s)*4) / 2, y, s, col);
}

//
// Word wrapped text, 16 characters per line. Newlines are kept if hard is set,
// otherwise they count as spaces.
//
static void DrawWrapped(unsigned char (*dst)[PANEL_W][3], int y, const char* s, rgb_t col, boolean hard)
{
    int column = 0;

    while (*s && y < PANEL_H)
    {
        int len = 0;
        while (s[len] && s[len] != ' ' && s[len] != '\n')
            len++;

        if (column && column + len > 16)
        {
            column = 0;
            y += 6;
        }

        for (int i = 0; i < len; i++)
        {
            if (column == 16)
            {
                column = 0;
                y += 6;
            }
            DrawChar(dst, column++ * 4, y, s[i], col);
        }

        s += len;

        if (*s == '\n' && hard)
        {
            column = 0;
            y += 6;
            s++;
        }
        else if (*s)
        {
            if (column)
                column++;
            s++;
        }
    }
}

static void Dim(int x, int y, int w, int h, int shift)
{
    for (int j = y; j < y + h && j < PANEL_H; j++)
        for (int i = x; i < x + w && i < PANEL_W; i++)
        {
            out[j][i][0] >>= shift;
            out[j][i][1] >>= shift;
            out[j][i][2] >>= shift;
        }
}

static void Dot(int x, int y, rgb_t col)
{
    for (int j = y; j < y + 2; j++)
        for (int i = x; i < x + 2; i++)
        {
            out[j][i][0] = col.r;
            out[j][i][1] = col.g;
            out[j][i][2] = col.b;
        }
}

//
// Palette. Averaging happens in linear light, as the LEDs do it.
//
static void BuildTables(void)
{
    static boolean encode_ready = false;

    if (!encode_ready)
    {
        encode_ready = true;
        for (int i = 0; i <= (LIN_ONE >> ENC_SHIFT); i++)
            encode[i] = (unsigned char)(255.0f * powf((float)i / (LIN_ONE >> ENC_SHIFT), 1.0f/2.2f) + 0.5f);
    }

    cur_gamma = _g->gamma > 5 ? 5 : _g->gamma;
    const float gain = gain_percent[cur_gamma] / 100.0f;

    // powf only for the 256 possible component values
    static unsigned short curve[256];
    for (int i = 0; i < 256; i++)
    {
        // extended Reinhard: gain for the dark end, white stays white
        const float x = gain * powf(i / 255.0f, 2.2f);
        const float y = x * (1.0f + x / (gain * gain)) / (1.0f + x);
        curve[i] = (unsigned short)(y * LIN_ONE + 0.5f);
    }

    for (int i = 0; i < 256; i++)
        for (int c = 0; c < 3; c++)
            linear[i][c] = curve[cur_pal[i*3 + c]];
}

void PV_SetPalette(const unsigned char* pal)
{
    cur_pal = pal;
    BuildTables();
}

static void Downscale(const unsigned short* fb)
{
    for (int y = 0; y < PANEL_H; y++)
    {
        const unsigned short* row = &fb[y * YS * SCREENWIDTH];

        for (int x = 0; x < PANEL_W; x++)
        {
            unsigned int r = 0, g = 0, b = 0;

            for (int j = 0; j < YS; j++)
                for (int i = 0; i < XS; i++)
                {
                    // The two halves only differ in patches drawn at full width
                    const unsigned int p = row[j*SCREENWIDTH + x*XS + i];
                    const unsigned short* c0 = linear[p & 0xff];
                    const unsigned short* c1 = linear[p >> 8];
                    r += c0[0] + c1[0];
                    g += c0[1] + c1[1];
                    b += c0[2] + c1[2];
                }

            const unsigned int n = XS * YS * 2;
            // The panel rounds down to its few steps, so spread the remainder
            // over 2x2 LEDs; dark areas would lose their shading otherwise
            static const unsigned char order[2][2] = {{0, 2}, {3, 1}};
            const unsigned int d = order[y & 1][x & 1] * ((LIN_ONE + 1) >> (PANEL_COLOR_BITS + 2));

            r = r / n + d;
            g = g / n + d;
            b = b / n + d;
            out[y][x][0] = encode[(r > LIN_ONE ? LIN_ONE : r) >> ENC_SHIFT];
            out[y][x][1] = encode[(g > LIN_ONE ? LIN_ONE : g) >> ENC_SHIFT];
            out[y][x][2] = encode[(b > LIN_ONE ? LIN_ONE : b) >> ENC_SHIFT];
        }
    }
}

// Thin lines would fade away in an average, so the map keeps the brightest.
static void DownscaleMap(const unsigned short* fb)
{
    for (int y = 0; y < PANEL_H; y++)
        for (int x = 0; x < PANEL_W; x++)
        {
            const unsigned short* best = NULL;
            int bestsum = -1;

            for (int j = 0; j < YS; j++)
                for (int i = 0; i < XS; i++)
                {
                    const unsigned short* c = linear[fb[(y*YS + j)*SCREENWIDTH + x*XS + i] & 0xff];
                    const int sum = c[0] + c[1] + c[2];
                    if (sum > bestsum)
                        bestsum = sum, best = c;
                }

            for (int c = 0; c < 3; c++)
                out[y][x][c] = encode[best[c] >> ENC_SHIFT];
        }
}

//
// In game overlay: health bottom left, ammo bottom right, keys above the ammo.
//
static void DrawHud(void)
{
    const player_t* plr = &_g->player;
    char buf[12];

    if (!(_g->automapmode & am_active))
    {
        int len = sprintf(buf, "%d", plr->health < 0 ? 0 : plr->health);
        const boolean low = plr->health < 25 && (_g->leveltime & 16);
        Dim(0, PANEL_H-7, len*4 + 1, 7, 2);
        DrawText(out, 1, PANEL_H-6, buf, low ? white : red);

        const ammotype_t ammo = weaponinfo[plr->readyweapon].ammo;
        if (ammo != am_noammo)
        {
            len = sprintf(buf, "%d", plr->ammo[ammo]);
            Dim(PANEL_W - len*4 - 1, PANEL_H-7, len*4 + 1, 7, 2);
            DrawText(out, PANEL_W - len*4, PANEL_H-6, buf, yellow);
        }

        int x = PANEL_W - 3;
        if (plr->cards[it_redcard] || plr->cards[it_redskull])
            Dot(x, PANEL_H-10, red), x -= 3;
        if (plr->cards[it_yellowcard] || plr->cards[it_yellowskull])
            Dot(x, PANEL_H-10, yellow), x -= 3;
        if (plr->cards[it_bluecard] || plr->cards[it_blueskull])
            Dot(x, PANEL_H-10, blue);
    }

    if (_g->hu_message && _g->message_counter && !_g->demoplayback)
    {
        // Longer messages scroll through once while they are shown.
        const int excess = (int)strlen(_g->hu_message)*4 - PANEL_W;
        int scroll = 0;

        if (excess > 0)
        {
            scroll = (HU_MSGTIMEOUT - _g->message_counter - 25) * excess / (HU_MSGTIMEOUT - 50);
            scroll = scroll < 0 ? 0 : scroll > excess ? excess : scroll;
        }

        Dim(0, 0, PANEL_W, 7, 2);
        DrawText(out, 1 - scroll, 1, _g->hu_message, white);
    }
}

static void DrawMenu(void)
{
    const menu_t* menu = _g->currentMenu;
    const int rows = 4;
    char buf[20];

    Dim(0, 0, PANEL_W, PANEL_H, 3);
    DrawCentered(1, menu->title, red);

    int first = _g->itemOn - rows/2;
    if (first > menu->numitems - rows)
        first = menu->numitems - rows;
    if (first < 0)
        first = 0;

    for (int i = 0; i < rows && first + i < menu->numitems; i++)
    {
        const int item = first + i;
        const int y = 8 + i*6;
        const boolean on = item == _g->itemOn;
        const char* text = menu->menuitems[item].name;

        if (!text[0])
        {
            sprintf(buf, "%d %.8s", item + 1, _g->savegamestrings[item]);
            text = buf;
        }
        else if (!strcmp(text, "TEXT"))
        {
            sprintf(buf, "TEXT %s", _g->showMessages ? "ON" : "OFF");
            text = buf;
        }
        else if (!strcmp(text, "RUN"))
        {
            sprintf(buf, "RUN %s", _g->alwaysRun ? "ON" : "OFF");
            text = buf;
        }
        else if (!strcmp(text, "BRIGHT"))
        {
            sprintf(buf, "BRIGHT %d", _g->gamma);
            text = buf;
        }

        if (on)
            DrawChar(out, 3, y, '>', _g->whichSkull ? red : yellow);
        DrawText(out, 9, y, text, on ? white : grey);
    }
}

static void DrawStat(int y, const char* label, int percent)
{
    char buf[12];

    DrawText(out, 1, y, label, grey);
    if (percent >= 0)
    {
        const int len = sprintf(buf, "%d%%", percent);
        DrawText(out, PANEL_W - len*4, y, buf, white);
    }
}

static void DrawIntermission(void)
{
    char buf[24];

    Dim(0, 0, PANEL_W, PANEL_H, 2);

    if (_g->state == StatCount)
    {
        sprintf(buf, "E%dM%d DONE", _g->wbs->epsd + 1, _g->wbs->last + 1);
        DrawCentered(1, buf, red);
        DrawStat(7, "KILLS", _g->cnt_kills);
        DrawStat(13, "ITEMS", _g->cnt_items);
        DrawStat(19, "SECRETS", _g->cnt_secret);

        DrawText(out, 1, 25, "TIME", grey);
        if (_g->cnt_time >= 0)
        {
            const int len = sprintf(buf, "%d:%02d", _g->cnt_time / 60, _g->cnt_time % 60);
            DrawText(out, PANEL_W - len*4, 25, buf, yellow);
        }
    }
    else
    {
        DrawCentered(3, "ENTERING", red);
        DrawWrapped(out, 12, mapnames[_g->wbs->epsd*9 + _g->wbs->next], white, true);
    }
}

//
// Screen melt, in LEDs instead of pixels. The game keeps running underneath.
//
void PV_StartWipe(void)
{
    memcpy(wipe_old, out, sizeof(out));

    wipe_y[0] = -(M_Random() % 8);
    for (int i = 1; i < PANEL_W/2; i++)
    {
        int y = wipe_y[i-1] + (M_Random() % 3) - 1;
        wipe_y[i] = y > 0 ? 0 : y < -7 ? -7 : y;
    }

    wipe_tic = I_GetTime();
    wiping = true;
}

static void DrawWipe(void)
{
    // Loading a level may take a few tics, do not let the melt skip over it.
    int tics = I_GetTime() - wipe_tic;
    wipe_tic += tics;
    if (tics > 2)
        tics = 2;

    while (tics-- > 0)
        for (int i = 0; i < PANEL_W/2; i++)
            if (wipe_y[i] < PANEL_H)
                wipe_y[i]++;

    wiping = false;

    for (int x = 0; x < PANEL_W; x++)
    {
        const int top = wipe_y[x/2] < 0 ? 0 : wipe_y[x/2];

        for (int y = top; y < PANEL_H; y++)
        {
            memcpy(out[y][x], wipe_old[y - top][x], 3);
            wiping = true;
        }
    }
}

const unsigned char* PV_Compose(const unsigned short* fb)
{
    if (cur_gamma != _g->gamma)
        BuildTables();

    if (_g->gamestate == GS_LEVEL && (_g->automapmode & am_active))
        DownscaleMap(fb);
    else
        Downscale(fb);

    switch (_g->gamestate)
    {
        case GS_LEVEL:
            DrawHud();
            break;

        case GS_INTERMISSION:
            DrawIntermission();
            break;

        case GS_FINALE:
            if (!_g->finalestage)
            {
                Dim(0, 0, PANEL_W, PANEL_H, 2);
                DrawWrapped(out, PANEL_H - _g->finalecount/7, _g->finaletext, white, false);
            }
            break;

        default:
            break;
    }

    if (wiping)
        DrawWipe();

    if (_g->messageToPrint)
    {
        Dim(0, 0, PANEL_W, PANEL_H, 3);
        DrawWrapped(out, 4, _g->messageString, white, true);
    }
    else if (_g->menuactive)
        DrawMenu();

    return &out[0][0][0];
}

void PV_ErrorScreen(unsigned char* rgb, const char* title, const char* text)
{
    unsigned char (*dst)[PANEL_W][3] = (unsigned char (*)[PANEL_W][3])rgb;

    memset(rgb, 0, PANEL_W*PANEL_H*3);
    DrawText(dst, 1, 1, title, red);
    DrawWrapped(dst, 8, text, green, true);
}
