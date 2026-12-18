/*
 * Skip logos (skip_logos in loonsrecomp.ini, the menu's Gameplay page).
 *
 * At boot the game steps through its movies in a state machine run every
 * frame (0x00069240, this +0x290 the step): video\infogrames.bik,
 * video\wb.bik, video\warthog.bik (the logos, names at 0x0028C9D8,
 * 0x0028C9C8, 0x0028C9B4), then the intro in the console's language
 * (video\intro E.bik and the others). Each frame it asks the movie whether
 * it is still playing (0x001BDED0, thiscall, from 0x00069580) and, once it
 * is not, closes it and goes on to the next step. A press does not skip
 * these logos on the console (its pad poll, 0x000685F0, plays no part).
 *
 * With the setting on, a logo answers "finished" at that one call site, so
 * the game closes it on its first frame and goes on by its own path. The
 * intro, and every other movie, plays as before.
 */

#include "recomp_types.h"
#include "config.h"
#include "gfx/renderer.h"
#include "guest/guest.h"

#include <SDL3/SDL.h>

static bool logo_open;      /* the last movie opened is a boot logo */

static bool path_ends(const char *s, const char *end)
{
    size_t n = SDL_strlen(s), m = SDL_strlen(end);
    return n >= m && SDL_strcasecmp(s + n - m, end) == 0;
}

/* Every file the game opens (guest.c's path hook). */
void loons_guest_note_movie(const char *xbox_path)
{
    if (!path_ends(xbox_path, ".bik"))
        return;
    SDL_Log("movie: %s at frame %llu, %.1f s", xbox_path, (unsigned long long)loons_gfx_frame_count(),
            SDL_GetTicks() / 1000.0);
    logo_open = path_ends(xbox_path, "\\video\\infogrames.bik") || path_ends(xbox_path, "\\video\\wb.bik") ||
                path_ends(xbox_path, "\\video\\warthog.bik");
}

/* The movie's "still playing?" (this in ecx; returns non-zero while it
 * plays, `ret`). */
extern void sub_001BDED0_gen(void);
void sub_001BDED0(void)
{
    if (logo_open && MEM32(g_esp) == 0x00069585u && loons_settings_get()->skip_logos) {
        logo_open = false;
        g_eax = 0;
        g_esp += 4;
        return;
    }
    sub_001BDED0_gen();
}
