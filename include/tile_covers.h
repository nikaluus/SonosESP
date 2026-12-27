#pragma once
/**
 * Small covers for a screen of tiles (the audio plays screen).
 *
 * The art task fetches them, one at a time, while it has no player cover to
 * fetch: one decoder, one set of radio and memory gates, and the player always
 * goes first. A folder has no cover of its own, so it shows that of the first
 * audio file in it. Finished covers stay in PSRAM, so turning back is instant.
 *
 * All calls are for the LVGL thread. Implemented in ui_album_art.cpp.
 */
#include "lvgl.h"
#include "ui_scale.h"

#define TILE_COVER_PX SMIN(208)   // square, in panel px

// The tiles in view changed: covers asked for before this call are no longer
// waited for, and the oldest may be reused. Hide those of tiles that left, then
// ask again for every tile in view, the most wanted first: they are fetched in
// that order.
void tileCoversNewPage(void);
// Asks for a cover. `what` is a folder's browse id (as Browse returns it, still
// XML-escaped) or, with folder = false, a file's cover address. Returns a
// handle, or -1.
int tileCoverWant(const char* what, bool folder);
// The picture once it has arrived, else nullptr. Valid until the tile leaves.
const lv_image_dsc_t* tileCoverGet(int handle);
