#pragma once
/**
 * Stored covers - the layout of one, and which place the next one takes.
 *
 * The flash area is a ring of equal slots, each holding one small JPEG behind a
 * SlotHead. A new cover goes into the slot after the newest, so the oldest goes
 * first and every sector wears the same.
 *
 * Free of Arduino, FreeRTOS and LVGL on purpose, so `pio test -e native`
 * covers it (test/test_cover_store). Nothing here allocates.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace cover_store {

static const uint32_t SECTOR = 4096;
static const uint32_t SLOT   = 3 * SECTOR;
static const uint32_t MAGIC  = 0x31564F43;   // "COV1"

struct SlotHead {
    uint32_t magic;
    uint32_t seq;     // counts up with every cover stored
    uint64_t key;
    uint64_t sum;     // over the fields above and below, and the JPEG
    uint32_t len;     // of the JPEG that follows
    uint32_t px;      // side of the picture
};
static_assert(sizeof(SlotHead) == 32, "SlotHead is a flash format");
static const uint32_t ROOM = SLOT - sizeof(SlotHead);

// FNV-1a, 64 bit.
static const uint64_t HASH_START = 0xcbf29ce484222325ULL;
inline uint64_t hash(uint64_t h, const void* data, size_t n) {
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ULL;
    return h;
}

// Names a cover. The speaker ends a file's cover address with "&v=<number>",
// which can change when it indexes the share again: left out, or every stored
// cover would be lost then. A new `epoch` makes all stored covers unknown.
// Never 0, which stands for an empty slot.
inline uint64_t keyOf(const char* what, bool folder, uint32_t epoch) {
    const size_t n = strlen(what);
    size_t cut = n, after = n;
    for (size_t i = 1; !folder && i + 2 < n; i++) {
        if (what[i] != 'v' || what[i + 1] != '=' || (what[i - 1] != '&' && what[i - 1] != ';')) continue;
        cut = after = i;
        while (after < n && what[after] != '&') after++;
        break;
    }
    const uint8_t kind = folder ? 1 : 0;
    uint64_t h = hash(HASH_START, &epoch, sizeof(epoch));
    h = hash(h, &kind, 1);
    h = hash(h, what, cut);
    h = hash(h, what + after, n - after);
    return h ? h : 1;
}

inline uint64_t sumOf(const SlotHead& s, const uint8_t* jpeg) {
    uint64_t h = hash(HASH_START, &s.seq, sizeof(s.seq));
    h = hash(h, &s.key, sizeof(s.key));
    h = hash(h, &s.len, sizeof(s.len));
    h = hash(h, &s.px, sizeof(s.px));
    return hash(h, jpeg, s.len);
}

// The head can be one of ours. Whether the picture is whole, only sumOf() tells.
inline bool plausible(const SlotHead& s) {
    return s.magic == MAGIC && s.key != 0 && s.len > 0 && s.len <= ROOM;
}

inline uint32_t sectorsOf(uint32_t jpeg_len) {
    return (uint32_t)((sizeof(SlotHead) + jpeg_len + SECTOR - 1) / SECTOR);
}

struct Entry {
    uint64_t key;   // 0 = empty
    uint32_t seq;
};

// The newest slot holding `key`, or -1.
inline int find(const Entry* e, int n, uint64_t key) {
    int at = -1;
    for (int i = 0; i < n; i++)
        if (e[i].key == key && (at < 0 || e[i].seq > e[at].seq)) at = i;
    return key ? at : -1;
}

// The slot after the newest one, and the number the next cover gets.
inline int nextSlot(const Entry* e, int n, uint32_t* seq) {
    int newest = -1;
    for (int i = 0; i < n; i++)
        if (e[i].key && (newest < 0 || e[i].seq > e[newest].seq)) newest = i;
    *seq = newest < 0 ? 1 : e[newest].seq + 1;
    return newest < 0 ? 0 : (newest + 1) % n;
}

}  // namespace cover_store
