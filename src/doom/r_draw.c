/* Emacs style mode select   -*- C++ -*-
 *-----------------------------------------------------------------------------
 *
 *
 *  PrBoom: a Doom port merged with LxDoom and LSDLDoom
 *  based on BOOM, a modified and improved DOOM engine
 *  Copyright (C) 1999 by
 *  id Software, Chi Hoang, Lee Killough, Jim Flynn, Rand Phares, Ty Halderman
 *  Copyright (C) 1999-2000 by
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
 *      The actual span/column drawing functions.
 *      Here find the main potential for optimization,
 *       e.g. inline assembly, different algorithms.
 *
 *-----------------------------------------------------------------------------*/

#include "doomstat.h"
#include "w_wad.h"
#include "r_main.h"
#include "r_draw.h"
#include "v_video.h"
#include "st_stuff.h"
#include "g_game.h"
#include "am_map.h"
#include "lprintf.h"

#include "gba_functions.h"

extern const fixed_t projectiony;

#include "global_data.h"

//
// All drawing to the view buffer is accomplished in this file.
// The other refresh files only know about ccordinates,
//  not the architecture of the frame buffer.
// Conveniently, the frame buffer is a linear one,
//  and we need only the base address,
//  and the total size == width*height*depth/8.,
//


//
// Spectre/Invisibility.
//




void R_SetDefaultDrawColumnVars(draw_column_vars_t *dcvars)
{
    dcvars->x = dcvars->yl = dcvars->yh = 0;
	dcvars->iscale = dcvars->texturemid = 0;
	dcvars->source = NULL;
    dcvars->colormap = colormaps;
	dcvars->translation = NULL;
}

//
// R_InitBuffer
// Creats lookup tables that avoid
//  multiplies and other hazzles
//  for getting the framebuffer address
//  of a pixel to draw.
//

void R_InitBuffer()
{
	// Same with base row offset.
    drawvars.byte_topleft = _g->screens[0].data;


    //Build the projection tables. This is R_InitTextureMapping() from the
    //original source; GBADoom shipped the results as tables for 120 columns.
    const fixed_t focallength = FixedDiv((SCREENWIDTH/2)<<FRACBITS, finetangent[FINEANGLES/4 + 2048/2]);
    int i, x;

    for(i = 0; i < FINEANGLES/2; i++)
    {
        int t;

        if(finetangent[i] > FRACUNIT*2)
            t = -1;
        else if(finetangent[i] < -FRACUNIT*2)
            t = SCREENWIDTH+1;
        else
        {
            t = FixedMul(finetangent[i], focallength);
            t = (((SCREENWIDTH/2)<<FRACBITS) - t + FRACUNIT - 1) >> FRACBITS;

            if(t < -1)
                t = -1;
            else if(t > SCREENWIDTH+1)
                t = SCREENWIDTH+1;
        }

        viewangletox[i] = t + 1;    //biased so that it fits in a byte.
    }

    for(x = 0; x <= SCREENWIDTH; x++)
    {
        for(i = 0; viewangletox[i] - 1 > x; i++)
            ;
        xtoviewangle[x] = (i << ANGLETOFINESHIFT) - ANG90;
    }

    //Take out the fencepost cases and the bias.
    for(i = 0; i < FINEANGLES/2; i++)
    {
        const int t = viewangletox[i] - 1;
        viewangletox[i] = (t < 0) ? 0 : (t > SCREENWIDTH) ? SCREENWIDTH : t;
    }

    for(i = 0; i < SCREENHEIGHT; i++)
    {
        const fixed_t dy = D_abs(((i - SCREENHEIGHT/2) << FRACBITS) + FRACUNIT/2);
        yslope[i] = FixedDiv(projectiony, dy);
    }

    for(i = 0; i < SCREENWIDTH; i++)
    {
        const fixed_t cosadj = D_abs(finecosine[xtoviewangle[i] >> ANGLETOFINESHIFT]);
        distscale[i] = FixedDiv(FRACUNIT, cosadj);

        negonearray[i] = -1;
        screenheightarray[i] = SCREENHEIGHT;
    }
}
