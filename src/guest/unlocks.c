/*
 * Cheats for Loons: The Fight for Fame (the menu's Cheats page;
 * unlock_levels and unlock_characters in loonsrecomp.ini).
 *
 * The player's progress is one object at 0x002F5F38, inside the profile
 * at 0x002F5CF0 (0x3A4 bytes, as the save keeps it, savegame.dat):
 *
 *   +0x00  byte per level: open (its poster in the level select). A new
 *          profile opens the first five (reset 0x00066D50); finishing
 *          level n opens level 5 + n (0x00066E00).
 *   +0x10  byte per group of levels (7): open (0x00066E70 reads it).
 *   +0x17  byte per group: finished (0x00066E80).
 *   +0x1E  byte per level: finished.
 *   +0x28  byte per special feature (7): unlocked (0x00066F00 reads it;
 *          the special features menu, 0x0007C950-0x0007D884).
 *   +0x38  dword per reward, ten per group (-1: none there).
 *
 * The answers are changed where the game reads them, never written into
 * the object: the profile is copied into the save as it is (0x000676A0,
 * then 0x001BC1D0), so the save is kept as earned. The level select reads
 * the level bytes inline, in its poster list (0x00085160: draws them open
 * or locked) and its input (0x00085D80: lets one be chosen); for those
 * two the bytes are opened for the call and put back after it.
 */

#include <string.h>

#include "recomp_types.h"
#include "config.h"

#define PROGRESS        0x002F5F38u
#define LEVELS_OPEN     (PROGRESS + 0x00u)
#define LEVELS_MAX      15u          /* +0x00 .. +0x0E: the level bytes */

static uint8_t saved[LEVELS_MAX];

static bool levels_on(void)
{
    return loons_settings_get()->unlock_levels;
}

static void levels_open(void)
{
    memcpy(saved, (const void *)XBOX_PTR(LEVELS_OPEN), LEVELS_MAX);
    memset((void *)XBOX_PTR(LEVELS_OPEN), 1, LEVELS_MAX);
}

static void levels_back(void)
{
    memcpy((void *)XBOX_PTR(LEVELS_OPEN), saved, LEVELS_MAX);
}

static void answer_yes(void)
{
    g_eax = (g_eax & ~0xFFu) | 1u;
}

/* Progress: is group i open (thiscall, i; `ret 4`; the answer in al). */
extern void sub_00066E70_gen(void);
void sub_00066E70(void)
{
    sub_00066E70_gen();
    if (levels_on())
        answer_yes();
}

/* Progress: is special feature i unlocked (thiscall, i; `ret 4`). */
extern void sub_00066F00_gen(void);
void sub_00066F00(void)
{
    sub_00066F00_gen();
    if (loons_settings_get()->unlock_characters)
        answer_yes();
}

/* The level select's poster list: which posters show as open. */
extern void sub_00085160_gen(void);
void sub_00085160(void)
{
    if (!levels_on()) {
        sub_00085160_gen();
        return;
    }
    levels_open();
    sub_00085160_gen();
    levels_back();
}

/* The level select's input: a poster can be chosen when its level is open. */
extern void sub_00085D80_gen(void);
void sub_00085D80(void)
{
    if (!levels_on()) {
        sub_00085D80_gen();
        return;
    }
    levels_open();
    sub_00085D80_gen();
    levels_back();
}
