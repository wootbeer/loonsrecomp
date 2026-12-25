#ifndef LOONS_SPATIAL_H
#define LOONS_SPATIAL_H

#include <stdbool.h>

/* Windows' spatial sound (Sonic, Dolby Atmos, DTS: whichever the player
 * picked in Windows): the 7.1 mix on its eight fixed speakers. SDL has no
 * way to it. Windows only (spatial.c). */

/* Starts it, `fill` giving frames of 8 interleaved floats at 48 kHz (SDL's
 * 7.1 order), at most LOONS_SPATIAL_BLOCK a call, on its own thread. False
 * if spatial sound is off in Windows or missing. */
#define LOONS_SPATIAL_BLOCK 96
bool loons_spatial_start(void (*fill)(float *buf, int frames));
void loons_spatial_stop(void);
/* It has stopped by itself: its device went, or another is the default. */
bool loons_spatial_ended(void);
/* The default device is another one than at the last start (main thread). */
bool loons_spatial_device_changed(void);

#endif
