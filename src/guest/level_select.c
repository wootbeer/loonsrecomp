/*
 * LOONS_LEVEL=n[,n...]: the levels to start, whatever the game chose; one
 * per start (a match or an attract demo), then round again. For testing
 * every level unattended.
 *
 * The level id, 0x002E479C, is an index into the folder names at
 * 0x002E22D0 (docs/loons-facts.md). The level select sets it (0x00085F68)
 * and so does the attract demo (0x0006A465: a random one of the first
 * five); both then ask the front end for its state 8, the match, with
 * 0x0006D530(state, menu).
 */

#include <stdlib.h>

#include <SDL3/SDL.h>

#include "recomp_types.h"

#define LEVEL_ID        0x002E479Cu
#define STATE_MATCH     8u
#define LEVEL_NAMES     0x002E22D0u
#define LEVEL_COUNT     15u

void sub_0006D530_enter(void)
{
    static const char *list, *at;
    char *end;
    unsigned long level;

    if (MEM32(g_esp + 4) != STATE_MATCH)
        return;
    if (!list && !(list = getenv("LOONS_LEVEL")))
        return;
    if (!at || !*at)
        at = list;
    level = strtoul(at, &end, 10);
    if (end == at || level >= LEVEL_COUNT)
        return;
    at = *end == ',' ? end + 1 : end;
    MEM32(LEVEL_ID) = (uint32_t)level;
    SDL_Log("level: LOONS_LEVEL starts %lu, %s", level,
            (const char *)XBOX_PTR(MEM32(LEVEL_NAMES + 4u * (uint32_t)level)));
}

/*
 * LOONS_WIN=n: player 1 wins a match after n frames of play, for testing
 * what follows (the summary, the unlocks, the save). 0x00013CB0, the
 * match's check for a last one standing, runs each frame of play; on a win
 * it calls 0x00013760(winner), as we do here in its place.
 */

#define THE_GAME        0x002F3110u     /* -> +0xB8: -> the four players */
#define FRONT_PLAYER    (0x002F58F8u + 0x184u)  /* player 1's slot (0x00067E40) */
#define MATCH_RESULT    0x34u           /* 0 while in play */

extern void sub_00013760(void);         /* thiscall(winner), ret 4 */

void sub_00013CB0_enter(void)
{
    static int after = -1, frames;
    uint32_t match = g_ecx, winner;

    if (after < 0) {
        const char *e = getenv("LOONS_WIN");
        after = e ? atoi(e) : 0;
    }
    if (after <= 0)
        return;
    if (MEM32(match + MATCH_RESULT) != 0) {
        frames = 0;
        return;
    }
    if (++frames < after)
        return;
    frames = 0;
    winner = MEM32(MEM32(MEM32(THE_GAME) + 0xB8u) + 4u * MEM32(FRONT_PLAYER));
    if (!winner)
        return;
    SDL_Log("level: LOONS_WIN, player 1 wins level %u", MEM32(LEVEL_ID));
    PUSH32(g_esp, winner);
    PUSH32(g_esp, 0u);
    sub_00013760();
    g_ecx = match;
}
