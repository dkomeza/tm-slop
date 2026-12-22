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
 *  Intermission screens.
 *
 *-----------------------------------------------------------------------------
 */

#include "doomstat.h"
#include "m_random.h"
#include "w_wad.h"
#include "g_game.h"
#include "r_main.h"
#include "v_video.h"
#include "wi_stuff.h"
#include "s_sound.h"
#include "sounds.h"
#include "lprintf.h"  // jff 08/03/98 - declaration of lprintf
#include "r_draw.h"

#include "global_data.h"

// in seconds
#define SHOWNEXTLOCDELAY  4

#define FB 0

static void WI_slamBackground(void)
{
  char  name[9];  // limited to 8 characters

  if (_g->gamemode == commercial || (_g->gamemode == retail && _g->wbs->epsd == 3))
    strcpy(name, "INTERPIC");
  else
    sprintf(name, "WIMAP%d", _g->wbs->epsd);

  // background
  V_DrawNamePatch(0, 0, FB, name, CR_DEFAULT, VPT_STRETCH);
}


// ====================================================================
// WI_End
// Purpose: Unloads data structures (inverse of WI_Start)
// Args:    none
// Returns: void
//
void WI_End(void)
{
    _g->cnt_kills = -1;
    _g->cnt_secret = -1;
    _g->cnt_items = -1;
}


// ====================================================================
// WI_initNoState
// Purpose: Clear state, ready for end of level activity
// Args:    none
// Returns: void
//
void WI_initNoState(void)
{
  _g->state = NoState;
  _g->acceleratestage = 0;
  _g->cnt = 10;
}



// ====================================================================
// WI_updateNoState
// Purpose: Cycle until end of level activity is done
// Args:    none
// Returns: void
//
void WI_updateNoState(void)
{


  if (!--_g->cnt)
    G_WorldDone();
}

// ====================================================================
// WI_initShowNextLoc
// Purpose: Prepare to show the next level's location
// Args:    none
// Returns: void
//
void WI_initShowNextLoc(void)
{
  if ((_g->gamemode != commercial) && (_g->gamemap == 8)) {
    G_WorldDone();
    return;
  }

  _g->state = ShowNextLoc;
  _g->acceleratestage = 0;
  
  // e6y: That was pretty easy - only a HEX editor and luck
  // There is no more desync on ddt-tas.zip\e4tux231.lmp
  // --------- tasdoom.idb ---------
  // .text:00031194 loc_31194:      ; CODE XREF: WI_updateStats+3A9j
  // .text:00031194                 mov     ds:state, 1
  // .text:0003119E                 mov     ds:acceleratestage, 0
  // .text:000311A8                 mov     ds:cnt, 3Ch
  // nowhere no hide
    _g->cnt = SHOWNEXTLOCDELAY * TICRATE;

}


// ====================================================================
// WI_updateShowNextLoc
// Purpose: Prepare to show the next level's location
// Args:    none
// Returns: void
//
void WI_updateShowNextLoc(void)
{

  if (!--_g->cnt || _g->acceleratestage)
    WI_initNoState();
  else
    _g->snl_pointeron = (_g->cnt & 31) < 20;
}




// ====================================================================
// WI_initStats
// Purpose: Get ready for single player stats
// Args:    none
// Returns: void
// Comment: Seems like we could do all these stats in a more generic
//          set of routines that weren't duplicated for dm, coop, sp
//



void WI_initStats(void)
{
  _g->state = StatCount;
  _g->acceleratestage = 0;
  _g->sp_state = 1;

  _g->cnt_kills = -1;
  _g->cnt_secret = -1;
  _g->cnt_items = -1;

  _g->cnt_time = _g->cnt_par = _g->cnt_total_time = -1;
  _g->cnt_pause = TICRATE;

}

// ====================================================================
// WI_updateStats
// Purpose: Calculate solo stats
// Args:    none
// Returns: void
//
void WI_updateStats(void)
{

  if (_g->acceleratestage && _g->sp_state != 10)
  {
    _g->acceleratestage = 0;
    _g->cnt_kills = (_g->plrs[0].skills * 100) / _g->wbs->maxkills;
    _g->cnt_items = (_g->plrs[0].sitems * 100) / _g->wbs->maxitems;

    // killough 2/22/98: Make secrets = 100% if maxsecret = 0:
    _g->cnt_secret = (_g->wbs->maxsecret ?
      (_g->plrs[0].ssecret * 100) / _g->wbs->maxsecret : 100);

    _g->cnt_total_time = _g->wbs->totaltimes / TICRATE;
    _g->cnt_time = _g->plrs[0].stime / TICRATE;
    _g->cnt_par = _g->wbs->partime / TICRATE;
    S_StartSound(0, sfx_barexp);
    _g->sp_state = 10;
  }

  if (_g->sp_state == 2)
  {
    _g->cnt_kills += 2;

    if (!(_g->bcnt&3))
      S_StartSound(0, sfx_pistol);

    if (_g->cnt_kills >= (_g->plrs[0].skills * 100) / _g->wbs->maxkills)
    {
      _g->cnt_kills = (_g->plrs[0].skills * 100) / _g->wbs->maxkills;
      S_StartSound(0, sfx_barexp);
      _g->sp_state++;
    }
  }
  else if (_g->sp_state == 4)
  {
    _g->cnt_items += 2;

    if (!(_g->bcnt&3))
      S_StartSound(0, sfx_pistol);

    if (_g->cnt_items >= (_g->plrs[0].sitems * 100) / _g->wbs->maxitems)
    {
      _g->cnt_items = (_g->plrs[0].sitems * 100) / _g->wbs->maxitems;
      S_StartSound(0, sfx_barexp);
      _g->sp_state++;
    }
  }
  else if (_g->sp_state == 6)
  {
    _g->cnt_secret += 2;

    if (!(_g->bcnt&3))
      S_StartSound(0, sfx_pistol);

    // killough 2/22/98: Make secrets = 100% if maxsecret = 0:
    if (_g->cnt_secret >= (_g->wbs->maxsecret ? (_g->plrs[0].ssecret * 100) / _g->wbs->maxsecret : 100))
    {
      _g->cnt_secret = (_g->wbs->maxsecret ?
        (_g->plrs[0].ssecret * 100) / _g->wbs->maxsecret : 100);
      S_StartSound(0, sfx_barexp);
      _g->sp_state++;
    }
  }
  else if (_g->sp_state == 8)
  {
    if (!(_g->bcnt&3))
      S_StartSound(0, sfx_pistol);

    _g->cnt_time += 3;

    if (_g->cnt_time >= _g->plrs[0].stime / TICRATE)
      _g->cnt_time = _g->plrs[0].stime / TICRATE;

    _g->cnt_total_time += 3;

    if (_g->cnt_total_time >= _g->wbs->totaltimes / TICRATE)
      _g->cnt_total_time = _g->wbs->totaltimes / TICRATE;

    _g->cnt_par += 3;

    if (_g->cnt_par >= _g->wbs->partime / TICRATE)
    {
      _g->cnt_par = _g->wbs->partime / TICRATE;

      if ((_g->cnt_time >= _g->plrs[0].stime / TICRATE) && (_g->cnt_total_time >= _g->wbs->totaltimes / TICRATE))
      {
        S_StartSound(0, sfx_barexp);
        _g->sp_state++;
      }
    }
  }
  else if (_g->sp_state == 10)
  {
    if (_g->acceleratestage)
    {
      S_StartSound(0, sfx_sgcock);

      if (_g->gamemode == commercial)
        WI_initNoState();
      else
        WI_initShowNextLoc();
    }
  }
  else if (_g->sp_state & 1)
  {
    if (!--_g->cnt_pause)
    {
      _g->sp_state++;
      _g->cnt_pause = TICRATE;
    }
  }
}


// ====================================================================
// WI_checkForAccelerate
// Purpose: See if the player has hit either the attack or use key
//          or mouse button.  If so we set acceleratestage to 1 and
//          all those display routines above jump right to the end.
// Args:    none
// Returns: void
//
void WI_checkForAccelerate(void)
{
  player_t  *player = &_g->player;

    if (_g->playeringame)
    {
      if (player->cmd.buttons & BT_ATTACK)
      {
        if (!player->attackdown)
          _g->acceleratestage = 1;
        player->attackdown = true;
      }
      else
        player->attackdown = false;

      if (player->cmd.buttons & BT_USE)
      {
        if (!player->usedown)
          _g->acceleratestage = 1;
        player->usedown = true;
      }
      else
        player->usedown = false;
    }
}

// ====================================================================
// WI_Ticker
// Purpose: Do various updates every gametic, for stats, animation,
//          checking that intermission music is running, etc.
// Args:    none
// Returns: void
//
void WI_Ticker(void)
{
  // counter for general background animation
  _g->bcnt++;

  if (_g->bcnt == 1)
  {
    // intermission music
    if ( _g->gamemode == commercial )
      S_ChangeMusic(mus_dm2int, true);
    else
      S_ChangeMusic(mus_inter, true);
  }

  WI_checkForAccelerate();

  switch (_g->state)
  {
    case StatCount:
         WI_updateStats();
         break;

    case ShowNextLoc:
         WI_updateShowNextLoc();
         break;

    case NoState:
         WI_updateNoState();
         break;
  }
}



// ====================================================================
// WI_Drawer
// Purpose: Call the appropriate stats drawing routine depending on
//          what kind of game is being played (DM, coop, solo)
// Args:    none
// Returns: void
//
void WI_Drawer (void)
{
    // HUB75 port: only the background goes through the frame buffer. The
    // numbers are drawn at panel resolution by panel_view.c.
    WI_slamBackground();
}


// ====================================================================
// WI_initVariables
// Purpose: Initialize the intermission information structure
//          Note: wbstartstruct_t is defined in d_player.h
// Args:    wbstartstruct -- pointer to the structure with the data
// Returns: void
//
void WI_initVariables(wbstartstruct_t* wbstartstruct)
{

  _g->wbs = wbstartstruct;

  _g->acceleratestage = 0;
  _g->cnt = _g->bcnt = 0;
  _g->plrs = _g->wbs->plyr;

  if (!_g->wbs->maxkills)
    _g->wbs->maxkills = 1;  // probably only useful in MAP30

  if (!_g->wbs->maxitems)
    _g->wbs->maxitems = 1;

  if ( _g->gamemode != retail )
    if (_g->wbs->epsd > 2)
      _g->wbs->epsd -= 3;
}

// ====================================================================
// WI_Start
// Purpose: Call the various init routines
//          Note: wbstartstruct_t is defined in d_player.h
// Args:    wbstartstruct -- pointer to the structure with the
//          intermission data
// Returns: void
//
void WI_Start(wbstartstruct_t* wbstartstruct)
{
  WI_initVariables(wbstartstruct);

    WI_initStats();
}
