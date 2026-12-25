#ifndef LOONS_GFX_OVERLAY_H
#define LOONS_GFX_OVERLAY_H

/* The options overlay (F1, or Back+Start on a controller) and the frame
 * counter. Drawn on the CPU into a 640x480 RGBA image that the renderer lays
 * over the game picture. */

#include <SDL3/SDL.h>

#include <stdbool.h>

#define LOONS_OVERLAY_W 640
#define LOONS_OVERLAY_H 480

/* An event for the overlay: true when it took it (the menu is open, or the
 * key or buttons that open it). */
bool loons_overlay_event(const SDL_Event *ev);

/* The menu is open: the game waits. */
bool loons_overlay_open(void);
/* The Touch controls page is shown (in the game or the launcher): Android
 * shows its on-screen controls behind it as they are set. */
bool loons_overlay_on_touch_page(void);

/* Where the layer (LOONS_OVERLAY_W x LOONS_OVERLAY_H) is shown, in the window's
 * pixels: the game's renderer and the launcher say so each frame, so that a
 * click or a tap (SDL makes touches clicks) finds the line under it. again:
 * how far to the right it is shown a second time (3D side by side, for the
 * other eye), 0 once only. */
void loons_overlay_set_rect(float x, float y, float w, float h, float again);

/* Count a presented frame (for the frame counter). */
void loons_overlay_frame(void);

/* Anything to draw: the menu or the frame counter. */
bool loons_overlay_visible(void);

/* The overlay image, redrawn if it changed; *changed says whether it did.
 * NULL when nothing is visible. */
SDL_Surface *loons_overlay_image(bool *changed);
/* The menu's last drawn image to a BMP (headless tests: LOONS_INPUT_SCRIPT). */
void loons_overlay_save_bmp(const char *path);

/* Input for the game, from the input layer: true means hand the game an idle
 * pad. Blocks while the menu is open and, after it closes, until every key and
 * button the game reads is released, so the press that closed it does not
 * reach the game. any_pressed: the game's pad state has anything held. */
bool loons_overlay_blocks_input(int port, bool any_pressed);

/* The launcher (main.c, before the game starts): the same menu, with Start
 * game, the game files, graphics and fullscreen, and Exit; Close and F1 do
 * not close it. files: the game files to show (the folder), ok: usable. */
enum { LOONS_LAUNCH_NONE, LOONS_LAUNCH_START, LOONS_LAUNCH_PICK, LOONS_LAUNCH_EXIT };
void loons_launcher_begin(const char *files, bool ok);
int loons_launcher_poll(void);        /* what was chosen since the last poll (LOONS_LAUNCH_*) */
void loons_launcher_end(void);

#endif
