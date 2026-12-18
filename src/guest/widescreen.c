/*
 * Widescreen for Loons: The Fight for Fame.
 *
 * The game has no 16:9 mode of its own. Its 3D views come from one camera
 * class whose recompute, 0x001ABF30 (thiscall), works from the viewport
 * (ints +0, +4, +8, +0xC: x0, y0, x1, y1), near +0x1C, far +0x24 and a
 * mode +0x18 (1: the width +0x10 given, the height +0x14 made from it at
 * the viewport's shape; 2: the other way). It builds the projection at
 * +0x48 with 0x001BAE90 (out, fov, aspect, near, far; cdecl; m[0] =
 * aspect * cot(fov/2), m[5] = cot(fov/2)), the aspect being the viewport's
 * height over its width, from 0x001AC09E, and hands it on (0x001ACB80). It
 * also keeps the pixels per unit across, +0x118 (viewport width * near /
 * width), and 2 * near / width, +0x144, for its own screen work.
 *
 * With the Aspect setting at 16:9 or 21:9 the game still renders its
 * 640x480 frame, which the window pass shows at that shape (renderer.c,
 * loons_widescreen_ratio): each recompute's aspect, +0x118 and +0x144 are
 * scaled by 4:3 over the ratio, so the view keeps its height and sees more
 * at the sides (Hor+). The inputs are left as they are, so recomputes do
 * not add up, and the change shows from the next recompute (each frame in
 * a level). The other projections (0x000EDEBA, 0x001B25DB: views drawn
 * into textures) keep their shapes. The 2D is squeezed back to its own
 * proportions by d3d_hle.c (hud_squeeze_of).
 */

#include <SDL3/SDL.h>
#include <string.h>

#include "recomp_types.h"
#include "config.h"
#include "guest.h"

#define CAM_PIX_X   0x118u   /* viewport width * near / width */
#define CAM_SCALE_X 0x144u   /* 2 * near / width */
#define RECOMPUTE_BUILD_RET 0x001AC0A3u   /* after 0x001AC09E: call 0x001BAE90 */

static int made_for = LOONS_ASPECT_4_3;   /* the aspect of the last recompute (logged) */
static bool built;                        /* this recompute built its projection */
static bool in_level;                     /* loons_guest_in_level */

static float ratio_of(int aspect)
{
    return aspect == LOONS_ASPECT_21_9 ? 64.0f / 27.0f : aspect == LOONS_ASPECT_16_9 ? 16.0f / 9.0f : 4.0f / 3.0f;
}

/* The window's shape follows the setting at once: the 2D (the title, the
 * menus) has no camera, and a view's next recompute is at most a frame
 * away. */
bool loons_widescreen_active(void)
{
    return loons_settings_get()->aspect != LOONS_ASPECT_4_3;
}

float loons_widescreen_ratio(void)
{
    return ratio_of(loons_settings_get()->aspect);
}

bool loons_widescreen_needs_restart(void)
{
    return false;   /* each recompute takes the setting as it is */
}

/* The projection builder: from the camera's recompute, the aspect scaled. */
extern void sub_001BAE90_gen(void);
void sub_001BAE90(void)
{
    int want = loons_settings_get()->aspect;

    if (MEM32(g_esp) == RECOMPUTE_BUILD_RET) {
        built = true;
        if (want != LOONS_ASPECT_4_3)
            MEMF(g_esp + 12) = MEMF(g_esp + 12) * (4.0f / 3.0f) / ratio_of(want);
    }
    sub_001BAE90_gen();
}

/* The camera's recompute: its screen scales across follow the projection. */
extern void sub_001ABF30_gen(void);
void sub_001ABF30(void)
{
    uint32_t cam = g_ecx;
    int want = loons_settings_get()->aspect;

    built = false;
    sub_001ABF30_gen();
    if (!built)
        return;
    /* The front end's camera is 400 wide at 10 near, recomputed each
     * frame; a level's about 12, recomputed when it changes. */
    in_level = MEMF(cam + 0x10) < 100.0f;
    if (want != LOONS_ASPECT_4_3) {
        float k = (4.0f / 3.0f) / ratio_of(want);
        MEMF(cam + CAM_PIX_X) = MEMF(cam + CAM_PIX_X) * k;
        MEMF(cam + CAM_SCALE_X) = MEMF(cam + CAM_SCALE_X) * k;
    }
    if (made_for != want)
        SDL_Log("widescreen: views at %s", want == LOONS_ASPECT_21_9 ? "21:9" : want == LOONS_ASPECT_16_9 ? "16:9" : "4:3");
    made_for = want;
}


bool loons_guest_in_level(void)
{
    return in_level;
}
