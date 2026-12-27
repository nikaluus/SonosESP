#pragma once
/**
 * Tile covers kept in flash, as small JPEGs, across restarts.
 *
 * They live in the "spiffs" partition of the partition table, which nothing
 * else in this firmware uses. The art task has its stack in PSRAM and must
 * never call into the flash driver, so it reads through a memory mapping and
 * leaves the writing to the LVGL thread. Layout: cover_store.h.
 */
#include <stddef.h>
#include <stdint.h>

// LVGL thread.
void tileStoreOpen(uint32_t epoch);   // first call: maps the area and reads what is there
void tileStoreTick(void);             // writes at most one sector; call while nothing moves

// Any task.
uint64_t tileStoreKey(const char* what, bool folder);
bool     tileStoreHas(uint64_t key, int px);

// Art task.
size_t   tileStoreGet(uint64_t key, uint8_t* buf, size_t cap);   // the JPEG's length, or 0
uint8_t* tileStoreEncode(uint64_t key, const uint16_t* pixels, int px, bool swap, const uint8_t** jpeg, size_t* len);
void     tileStoreQueue(uint8_t* slot);     // hands an encoded cover over to be written
void     tileStoreDiscard(uint8_t* slot);   // or drops it

// Side of the stored picture: whole 16 px blocks, as the JPEG hardware wants.
inline int tileStoreSide(int px) { return (px + 15) & ~15; }
