/**
 * Tile covers in flash. See tile_store.h.
 */
#include "tile_store.h"
#include "cover_store.h"
#include "ui_common.h"
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include "driver/jpeg_encode.h"

using namespace cover_store;

#define TS_QUEUE     16            // covers waiting to be written, 12 KB of PSRAM each
#define TS_JPEG_MAX  (96 * 1024)   // room for the encoder's output; what is kept is ROOM at most

static const esp_partition_t* ts_part = nullptr;
static const uint8_t*         ts_map  = nullptr;   // set last: says that the rest is ready
static Entry*                 ts_index = nullptr;
static int                    ts_n = 0;
static QueueHandle_t          ts_queue = nullptr;
static volatile uint32_t      ts_epoch = 0;

void tileStoreOpen(uint32_t epoch) {
    ts_epoch = epoch;
    static bool tried = false;
    if (tried) return;
    tried = true;

    ts_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
    if (!ts_part || ts_part->size < SLOT) {
        Serial.println("[STORE] No flash area for covers");
        return;
    }
    const int n = (int)(ts_part->size / SLOT);
    ts_index = (Entry*)heap_caps_calloc(n, sizeof(Entry), MALLOC_CAP_SPIRAM);
    ts_queue = xQueueCreate(TS_QUEUE, sizeof(uint8_t*));
    const void* map = nullptr;
    esp_partition_mmap_handle_t handle;
    if (!ts_index || !ts_queue ||
        esp_partition_mmap(ts_part, 0, (size_t)n * SLOT, ESP_PARTITION_MMAP_DATA, &map, &handle) != ESP_OK) {
        Serial.println("[STORE] Covers cannot be kept: no memory or no mapping");
        return;
    }
    int used = 0;
    for (int i = 0; i < n; i++) {
        SlotHead s;
        memcpy(&s, (const uint8_t*)map + (size_t)i * SLOT, sizeof(s));
        if (!plausible(s)) continue;
        ts_index[i] = { s.key, s.seq };
        used++;
    }
    ts_n = n;
    __sync_synchronize();
    ts_map = (const uint8_t*)map;
    Serial.printf("[STORE] %d of %d places hold a cover\n", used, n);
}

uint64_t tileStoreKey(const char* what, bool folder) { return keyOf(what, folder, ts_epoch); }

bool tileStoreHas(uint64_t key, int px) {
    if (!ts_map) return false;
    const int at = find(ts_index, ts_n, key);
    return at >= 0 && ((const SlotHead*)(ts_map + (size_t)at * SLOT))->px == (uint32_t)px;
}

// The slot may be rewritten while this reads it. The copy is checked, not the
// flash, so the worst case is a cover fetched from the speaker again.
size_t tileStoreGet(uint64_t key, uint8_t* buf, size_t cap) {
    if (!ts_map) return 0;
    const int at = find(ts_index, ts_n, key);
    if (at < 0) return 0;
    const uint8_t* slot = ts_map + (size_t)at * SLOT;
    SlotHead s;
    memcpy(&s, slot, sizeof(s));
    if (plausible(s) && s.key == key && s.len <= cap) {
        memcpy(buf, slot + sizeof(s), s.len);
        if (sumOf(s, buf) == s.sum) return s.len;
    }
    Serial.printf("[STORE] Place %d is damaged, fetching that cover again\n", at);
    ts_index[at].key = 0;
    return 0;
}

// A slot's worth of PSRAM: head and JPEG, ready to write but for its number.
// swap: hand the encoder the two bytes of each pixel the other way round.
uint8_t* tileStoreEncode(uint64_t key, const uint16_t* pixels, int px, bool swap, const uint8_t** jpeg, size_t* len) {
    if (!ts_map || !uxQueueSpacesAvailable(ts_queue)) return nullptr;
    const int side = tileStoreSide(px);
    jpeg_encode_memory_alloc_cfg_t in_cfg  = { .buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER };
    jpeg_encode_memory_alloc_cfg_t out_cfg = { .buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER };
    size_t in_size = 0, out_size = 0;
    uint16_t* in  = (uint16_t*)jpeg_alloc_encoder_mem((size_t)side * side * 2, &in_cfg, &in_size);
    uint8_t*  out = (uint8_t*)jpeg_alloc_encoder_mem(TS_JPEG_MAX, &out_cfg, &out_size);
    uint8_t*  slot = (uint8_t*)heap_caps_calloc(1, SLOT, MALLOC_CAP_SPIRAM);
    // Made for this one picture: it holds internal DMA memory, and a cover is
    // encoded once in its life.
    jpeg_encoder_handle_t enc = nullptr;
    const jpeg_encode_engine_cfg_t eng = { .intr_priority = 0, .timeout_ms = 500 };
    uint32_t n = 0;
    if (in && out && slot && jpeg_new_encoder_engine(&eng, &enc) == ESP_OK) {
        for (int y = 0; y < side; y++) {
            const uint16_t* row = pixels + (size_t)min(y, px - 1) * px;   // the edge repeats into the padding
            for (int x = 0; x < side; x++) {
                const uint16_t p = row[min(x, px - 1)];
                in[(size_t)y * side + x] = swap ? (uint16_t)((p << 8) | (p >> 8)) : p;
            }
        }
        static const uint8_t QUALITY[] = { 85, 75, 60, 40 };   // the best that fits a slot
        for (uint8_t q : QUALITY) {
            jpeg_encode_cfg_t cfg = {};
            cfg.width         = side;
            cfg.height        = side;
            cfg.src_type      = JPEG_ENCODE_IN_FORMAT_RGB565;
            cfg.sub_sample    = JPEG_DOWN_SAMPLING_YUV422;
            cfg.image_quality = q;
            n = 0;
            const esp_err_t err = jpeg_encoder_process(enc, &cfg, (const uint8_t*)in, (size_t)side * side * 2,
                                                       out, out_size, &n);
            if (err != ESP_OK) {
                Serial.printf("[STORE] Encoding failed: %d\n", err);
                n = 0;
                break;
            }
            if (n <= ROOM) break;
            n = 0;
        }
    }
    if (enc) jpeg_del_encoder_engine(enc);
    if (n) {
        SlotHead s = {};
        s.magic = MAGIC;
        s.key   = key;
        s.len   = n;
        s.px    = (uint32_t)px;
        memcpy(slot, &s, sizeof(s));
        memcpy(slot + sizeof(s), out, n);
        *jpeg = slot + sizeof(s);
        *len  = n;
    } else if (slot) {
        heap_caps_free(slot);
        slot = nullptr;
    }
    if (in)  heap_caps_free(in);
    if (out) heap_caps_free(out);
    return slot;
}

void tileStoreDiscard(uint8_t* slot) { heap_caps_free(slot); }

void tileStoreQueue(uint8_t* slot) {
    if (xQueueSend(ts_queue, &slot, 0) != pdTRUE) heap_caps_free(slot);
}

// One cover takes a few calls, each one sector (some tens of ms with the caches
// off). The slot's first sector goes first when erasing and last when writing:
// a power cut in between leaves an empty slot, never half a cover.
void tileStoreTick(void) {
    static uint8_t* job = nullptr;
    static int      at = 0;
    static uint32_t step = 0;
    if (!ts_map) return;
    if (!job) {
        if (xQueueReceive(ts_queue, &job, 0) != pdTRUE) { job = nullptr; return; }
        SlotHead s;
        memcpy(&s, job, sizeof(s));
        at    = nextSlot(ts_index, ts_n, &s.seq);
        s.sum = sumOf(s, job + sizeof(s));
        memcpy(job, &s, sizeof(s));
        step = 0;
    }
    const SlotHead* s = (const SlotHead*)job;
    const uint32_t sectors = sectorsOf(s->len);
    const size_t   base = (size_t)at * SLOT;
    esp_err_t err;
    if (step == 0) {
        ts_index[at].key = 0;
        err = esp_partition_erase_range(ts_part, base, SECTOR);
    } else if (step < sectors) {
        const size_t off = (size_t)step * SECTOR;
        err = esp_partition_erase_range(ts_part, base + off, SECTOR);
        if (err == ESP_OK) err = esp_partition_write(ts_part, base + off, job + off, SECTOR);
    } else {
        err = esp_partition_write(ts_part, base, job, SECTOR);
        if (err == ESP_OK) {
            ts_index[at].seq = s->seq;
            __sync_synchronize();
            ts_index[at].key = s->key;
        }
    }
    if (err != ESP_OK) Serial.printf("[STORE] Writing place %d failed: %d\n", at, err);
    if (err != ESP_OK || step++ >= sectors) {
        heap_caps_free(job);
        job = nullptr;
    }
}
