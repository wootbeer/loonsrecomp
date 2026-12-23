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
