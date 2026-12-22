/*
 *  Copyright (C) 2026 the tm-slop authors
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU General Public License
 *  as published by the Free Software Foundation; either version 2
 *  of the License, or (at your option) any later version.
 *
 * DESCRIPTION:
 *      Maps the board's knob and two buttons to player commands.
 *
 *      Knob:         heading. It works like a steering wheel: the view follows
 *                    the knob, KNOB_DEGREES for its full travel. Held against
 *                    either end stop it keeps turning.
 *      Walk button:  walk forward. Tap and then hold to walk backwards.
 *      Fire button:  fire. Restarts the level when dead.
 *
 *      There is no button left for "use", so walking into something that stops
 *      the player uses it: doors open, switches get pressed.
 */

#include <stdlib.h>
#include <string.h>

#include "doomstat.h"
#include "doomdef.h"
#include "g_game.h"
#include "d_main.h"
#include "d_event.h"
#include "p_mobj.h"
#include "i_system_e32.h"
#include "board_input.h"

#include "global_data.h"

#define KNOB_DEGREES   450
#define KNOB_NOISE     12               // ADC counts the knob must move
#define KNOB_END       160              // this close to an end stop keeps turning
#define MAX_TURN       (8*182)          // 8 degrees per tic
#define END_TURN       (3*182)

#define DOUBLE_TAP     12               // tics between the two presses
#define BLOCKED_TICS   5
#define USE_PAUSE      70               // tics between automatic uses

#define UNITS_PER_COUNT ((KNOB_DEGREES * 65536 / 360) / 4096)

static int last_buttons;                // for BI_Poll

static int knob = -1;                   // filtered position
static int pending;                     // turn that is still to be made

static int walk_was_down;
static int since_walk = 1000;           // tics since the walk button was released
static int backwards;
static int blocked;
static int use_pause;

static void PostKey(evtype_t type, int key)
{
    event_t ev;

    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.data1 = key;
    D_PostEvent(&ev);
}

void BI_Poll(void)
{
    const int now = I_BoardButtons();
    const int pressed = now & ~last_buttons;

    last_buttons = now;

    if (!pressed)
        return;

    if (_g->menuactive)
    {
        // Walk moves down, fire selects
        const int key = (pressed & BOARD_WALK) ? key_menu_down : key_menu_enter;
        PostKey(ev_keydown, key);
        PostKey(ev_keyup, key);
    }
    else if (!_g->usergame && _g->gameaction == ga_nothing && _g->gametic > 3)
    {
        // Attract mode: any button starts a game
        G_DeferedInitNew(sk_easy, 1, 1);
    }
}

static int KnobTurn(void)
{
    const int raw = I_BoardKnob();

    if (raw < 0)
        return 0;

    if (knob < 0)
        knob = raw;             // first reading: wherever it is means straight on

    if (abs(raw - knob) > KNOB_NOISE)
    {
        // Leave a dead band of KNOB_NOISE behind, so noise never turns the view
        const int target = raw > knob ? raw - KNOB_NOISE : raw + KNOB_NOISE;
        pending -= (target - knob) * UNITS_PER_COUNT;
        knob = target;
    }

    int turn = pending > MAX_TURN ? MAX_TURN : pending < -MAX_TURN ? -MAX_TURN : pending;
    pending -= turn;

    if (raw < KNOB_END)
        turn += END_TURN;
    else if (raw > 4095 - KNOB_END)
        turn -= END_TURN;

    return turn;
}

void BI_AddToTiccmd(ticcmd_t* cmd)
{
    if (_g->gamestate != GS_LEVEL)
    {
        // Let fire skip through the intermission and texts
        if (I_BoardButtons() & BOARD_FIRE)
            cmd->buttons |= BT_ATTACK;
        return;
    }

    const int buttons = I_BoardButtons();
    const player_t* plr = &_g->player;
    const int walk = buttons & BOARD_WALK;

    cmd->angleturn += KnobTurn();

    if (buttons & BOARD_FIRE)
    {
        cmd->buttons |= BT_ATTACK;
        if (plr->playerstate == PST_DEAD)
            cmd->buttons |= BT_USE;
    }

    if (walk)
    {
        if (!walk_was_down)
            backwards = since_walk < DOUBLE_TAP;

        const int move = _g->alwaysRun ? 0x32 : 0x26;
        cmd->forwardmove = backwards ? -move : move;
        since_walk = 0;
    }
    else if (since_walk < 1000)
        since_walk++;

    walk_was_down = walk;

    if (use_pause)
        use_pause--;

    // Walking on, but hardly moving?
    if (walk && !backwards && plr->mo &&
            abs(plr->mo->momx) < 2*FRACUNIT && abs(plr->mo->momy) < 2*FRACUNIT)
    {
        if (++blocked >= BLOCKED_TICS && !use_pause)
        {
            cmd->buttons |= BT_USE;
            use_pause = USE_PAUSE;
            blocked = 0;
        }
    }
    else
        blocked = 0;
}
