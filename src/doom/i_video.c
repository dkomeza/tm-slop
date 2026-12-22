/* Emacs style mode select   -*- C++ -*-
 *-----------------------------------------------------------------------------
 *
 *
 *  PrBoom: a Doom port merged with LxDoom and LSDLDoom
 *  based on BOOM, a modified and improved DOOM engine
 *  Copyright (C) 1999 by
 *  id Software, Chi Hoang, Lee Killough, Jim Flynn, Rand Phares, Ty Halderman
 *  Copyright (C) 1999-2006 by
 *  Jess Haas, Nicolas Kalkhof, Colin Phipps, Florian Schulze
 *  Copyright 2005, 2006 by
 *  Florian Schulze, Colin Phipps, Neil Stevens, Andrey Budko
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU General Public License
 *  as published by the Free Software Foundation; either version 2
 *  of the License, or (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
 *  02111-1307, USA.
 *
 * DESCRIPTION:
 *  Frame buffer and palette handling, HUB75 panel version
 *
 *-----------------------------------------------------------------------------
 */

#include "doomstat.h"
#include "doomdef.h"
#include "v_video.h"
#include "r_draw.h"
#include "d_main.h"
#include "i_video.h"
#include "w_wad.h"
#include "lprintf.h"
#include "i_system_e32.h"
#include "panel_view.h"
#include "board_input.h"

#include "global_data.h"

#define NO_PALETTE_CHANGE 1000

// 8 bit pixels, stored twice so that a column is one 16 bit write.
static unsigned short framebuffer[SCREENWIDTH*SCREENHEIGHT];

void I_StartTic (void)
{
    I_ProcessKeyEvents();
    BI_Poll();
}

void I_StartFrame (void)
{
}

boolean I_StartDisplay(void)
{
    _g->screens[0].data = framebuffer;
    drawvars.byte_topleft = framebuffer;

    return true;
}

void I_EndDisplay(void)
{
}

void I_FinishUpdate (void)
{
    if (_g->newpal != NO_PALETTE_CHANGE)
    {
        if(!_g->pallete_lump)
            _g->pallete_lump = W_CacheLumpName("PLAYPAL");

        _g->current_pallete = &_g->pallete_lump[_g->newpal*256*3];
        _g->newpal = NO_PALETTE_CHANGE;

        PV_SetPalette(_g->current_pallete);
    }

    I_ShowPanel(PV_Compose(framebuffer));
}

void I_SetPalette (int pal)
{
    _g->newpal = pal;
}

void I_InitGraphics(void)
{
    _g->screens[0].width = SCREENWIDTH;
    _g->screens[0].height = SCREENHEIGHT;
    _g->screens[0].data = framebuffer;

    lprintf(LO_INFO, "I_InitGraphics: %dx%d", SCREENWIDTH, SCREENHEIGHT);

    R_InitBuffer();
}
