#ifndef LOONS_ASSETS_H
#define LOONS_ASSETS_H

#include "xbe.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct loons_game_check {
    loons_xbe_info    xbe;
    loons_xbe_verdict verdict;
    bool            has_data;
} loons_game_check;

/* Check that dir holds a usable copy of the game: a recognised default.xbe
 * and other game files. Fills check even on failure where it can. */
bool loons_assets_check_dir(const char *dir, loons_game_check *check, char *err, size_t err_len);

typedef void (*loons_progress_fn)(void *userdata, double fraction, const char *current_file);

/* Extract a disc image into dst_dir (replacing what was there). The XBE is
 * checked before anything else is written, so a wrong disc fails fast. */
bool loons_assets_import_iso(const char *iso_path, const char *dst_dir,
                           loons_progress_fn progress, void *userdata,
                           loons_game_check *check, char *err, size_t err_len);

/* Look for the game without asking: a usable "game" folder, or a disc image,
 * next to the executable or in the data folder. Lets players skip the system
 * file dialog, which may not appear in some environments (e.g. Steam Deck's
 * Gaming Mode). Returns true and fills out/is_iso when something is found. */
bool loons_assets_autodetect(char *out, size_t len, bool *is_iso);

/* Folder that imported disc images are extracted into. */
void loons_assets_default_import_dir(char *out, size_t len);

#endif
