/**
 * Aura audio plays - a screen for children: large coloured tiles for the
 * series in one folder on the server, then for the episodes of a series.
 *
 * The folder is a share (or a folder in one) that Sonos already indexes, picked
 * in Settings > System. Everything comes from the speaker's S: tree, so the
 * panel needs no address or password of the server.
 *
 * Two levels, on purpose, so a tap always means the same thing:
 *   series    a folder opens, a loose file plays
 *   episodes  a folder plays from start to end with everything in it, a file
 *             plays by itself. "Play all" is for a series folder that holds the
 *             chapters directly.
 *
 * A folder's picture is that of the first audio file in it.
 *
 * One row, three tiles in view, swiped left and right; it comes to rest on a
 * whole tile. LVGL moves every child on every step of a scroll, so a series of
 * 200 is not 200 tiles: PL_POOL of them are reused as the row passes, and an
 * empty box at the far end gives the row its length. Further rows are read by
 * the art task before the swipe gets there.
 *
 * Browse and play block the LVGL thread, as in the Library: a status is painted
 * first. LVGL thread only.
 */
#include "ui_common.h"
#include "ui_fonts.h"
#include "i18n.h"
#include "aura.h"
#include "aura_ui.h"
#include "config.h"
#include "audio_play_title.h"
#include "tile_covers.h"
#include "tile_store.h"
#include <src/misc/cache/instance/lv_image_cache.h>   // not in lvgl.h since 9.6

// ── Geometry, 800x480 design px ─────────────────────────────────────────────
#define PL_VIEW      3         // tiles in view
#define PL_TILE_W    240
#define PL_TILE_H    284
#define PL_PITCH     256       // the next tile's edge peeks in: there is more
#define PL_MARGIN    24
#define PL_BODY_Y    84
#define PL_BODY_H    300
#define PL_COVER_Y   12
#define PL_BLOCK     30        // rows per Browse
#define PL_MAX       400       // rows in one list
#define PL_AHEAD     3         // tiles either side of the view that get their picture too
#define PL_SIDE      6         // tiles either side that exist: how far one flick can go
#define PL_POOL      (PL_VIEW + 2 * PL_SIDE)
#define PL_REFILL    15        // rows left past the view when the next block is asked for
#define PL_BAR_Y     388
#define PL_BAR_H     80
#define PL_VOL_STEP  3
// browseContent() builds its request in 512 bytes, ~190 of them its own.
#define PL_ID_MAX    300

// Tile colours: fixed, not from the cover, so a series is always "the green
// one". Dark enough for the white text (5:1 or better).
static const uint32_t PL_HEX_TILES[] = {
    0xB23A48, 0x9C4A1A, 0x2A7247, 0x1F6F8B, 0x3D5A9E, 0x6B4A9E, 0x9B3F7A, 0x5B6B1F,
};
#define PL_COLOURS (sizeof(PL_HEX_TILES) / sizeof(PL_HEX_TILES[0]))

// ── State ───────────────────────────────────────────────────────────────────
static bool   s_cfg_loaded = false;
static String s_root_id, s_root_name;          // the chosen folder; "" = off

static lv_obj_t*   s_scr      = nullptr;
static lv_obj_t*   s_title    = nullptr;
static lv_obj_t*   s_status   = nullptr;
static lv_obj_t*   s_all      = nullptr;       // "Play all"
static lv_obj_t*   s_body     = nullptr;
static lv_obj_t*   s_now      = nullptr;
static lv_obj_t*   s_now_sub  = nullptr;
static lv_obj_t*   s_play     = nullptr;
static lv_obj_t*   s_vol      = nullptr;
static lv_timer_t* s_timer    = nullptr;

static bool   s_in_series = false;
static String s_series_xml, s_series_id, s_series_name;
static int    s_root_first = 0;                // where the series list was left

// What a tile shows, read once from the DIDL. All in PSRAM: a long series is
// ~200 of these.
typedef struct {
    char* xml;
    char* title;
    char* cover;           // what tileCoverWant() takes
    bool  folder;
} PlayRow;
static PlayRow* s_rows  = nullptr;
static int      s_n     = 0;

// A tile. Row i is always shown by slot i % PL_POOL.
typedef struct {
    int       row;         // -1 = hidden
    int       want;        // cover handle waited for, or -1
    int       shown;       // cover handle on screen, or -1
    lv_obj_t* tile;
    lv_obj_t* place;       // where the picture goes
    lv_obj_t* letter;      // stands in for it
    lv_obj_t* img;
    lv_obj_t* name;
    lv_obj_t* badge;       // the episode number
    lv_obj_t* num;
} Slot;
static Slot      s_slot[PL_POOL];
static lv_obj_t* s_end = nullptr;              // the empty box that gives the row its length
static lv_obj_t* s_msg = nullptr;
static uint32_t  s_scroll_ms = 0;              // the last step of a scroll
static uint32_t  s_retry_ms  = 0;
static int      s_first = 0;                   // leftmost tile in view
static bool     s_more  = false;               // the folder has rows past s_n
static bool     s_files = false;               // ...and holds loose files
static int      s_vol_want = -1;               // what the volume buttons asked for...
static uint32_t s_vol_ms   = 0;                // ...and when; the poll lags behind taps

static void listShow(int first);
static lv_obj_t* s_back = nullptr;       // an arrow, or the lock of child mode
static bool      s_no_speaker = false;   // the list waits for a speaker

// ============================================================================
// The chosen folder
// ============================================================================
static void cfgLoad(void) {
    if (s_cfg_loaded) return;
    s_cfg_loaded = true;
    if (!wifiPrefs.isKey(NVS_KEY_PLAYS_DIR)) return;
    String s = wifiPrefs.getString(NVS_KEY_PLAYS_DIR, "");
    const int tab = s.indexOf('\t');
    if (tab <= 0) return;
    s_root_id   = s.substring(0, tab);
    s_root_name = s.substring(tab + 1);
}

const char* auraPlaysFolderName(void) {
    cfgLoad();
    return s_root_id.length() ? s_root_name.c_str() : "";
}

bool auraPlaysOn(void) {
    cfgLoad();
    return s_root_id.length() > 0;
}

void auraPlaysSetFolder(const char* id, const char* name) {
    s_cfg_loaded = true;
    s_root_id   = id;
    s_root_name = name;
    s_in_series = false;
    s_root_first = 0;
    if (s_root_id.length()) wifiPrefs.putString(NVS_KEY_PLAYS_DIR, s_root_id + "\t" + s_root_name);
    else                    wifiPrefs.remove(NVS_KEY_PLAYS_DIR);
    // Choosing a folder, also the same one again, fetches every cover anew:
    // the way to see one that was changed on the server.
    const uint32_t epoch = wifiPrefs.getUInt(NVS_KEY_PLAYS_COV, 0) + 1;
    wifiPrefs.putUInt(NVS_KEY_PLAYS_COV, epoch);
    tileStoreOpen(epoch);
    tileCoversForget();
}

// ============================================================================
// Helpers
// ============================================================================

// The tap that lights a dark screen at night must not also start something.
static bool wakeSwallow(void) {
    if (night_wake_ms && millis() - night_wake_ms < NIGHT_WAKE_GRACE_MS) {
        night_wake_ms = 0;
        return true;
    }
    return false;
}

static void setText(lv_obj_t* l, const char* s) {
    const char* cur = lv_label_get_text(l);
    if (!cur || strcmp(cur, s) != 0) lv_label_set_text(l, s);
}

// Still XML-escaped, which is how a Browse wants it back.
static String rowId(const String& xml) {
    const int at = xml.indexOf("id=\"");
    if (at < 0) return "";
    return xml.substring(at + 4, xml.indexOf("\"", at + 4));
}

static String rowTitle(const String& xml) {
    return sonos.decodeHTML(sonos.extractXML(xml, "dc:title"));
}

// ============================================================================
// Playing
// ============================================================================

// Queues a whole folder. The speaker walks it itself, in file name order.
static bool playFolder(const String& xml) {
    String uri = decodeHTMLEntities(sonos.extractXML(xml, "res"));
    if (!uri.startsWith("x-rincon-playlist:")) {
        // No address of its own: name the folder through this speaker's index.
        SonosDevice* d = sonos.getCurrentDevice();
        String rincon;
        if (d && sonos.getDeviceMutex() &&
            xSemaphoreTake(sonos.getDeviceMutex(), pdMS_TO_TICKS(150)) == pdTRUE) {
            rincon = d->rinconID;
            xSemaphoreGive(sonos.getDeviceMutex());
        }
        if (!rincon.length()) return false;
        uri = "x-rincon-playlist:" + rincon + "#" + decodeHTMLEntities(rowId(xml));
    }

    // The row inside a DIDL-Lite root, with the marker that says "local
    // library, no service account".
    String row = xml;
    if (row.indexOf("<desc") < 0)
        row.replace("</container>",
                    "<desc id=\"cdudn\" nameSpace=\"urn:schemas-rinconnetworks-com:metadata-1-0/\">"
                    "RINCON_AssociatedZPUDN</desc></container>");
    String meta = String("<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\""
                         " xmlns:dc=\"http://purl.org/dc/elements/1.1/\""
                         " xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\""
                         " xmlns:r=\"urn:schemas-rinconnetworks-com:metadata-1-0/\">")
                + row + "</DIDL-Lite>";
    // playContainer() takes its metadata escaped once, as favourites carry it.
    meta.replace("&", "&amp;");
    meta.replace("<", "&lt;");
    meta.replace(">", "&gt;");
    meta.replace("\"", "&quot;");
    Serial.printf("[PLAYS] Folder: %s\n", uri.c_str());
    return sonos.playContainer(uri.c_str(), meta.c_str());
}

static void playRow(const String& xml, bool folder) {
    lv_obj_set_hidden(s_all, true);
    setText(s_status, tr("Starting playback"));
    lv_refr_now(NULL);
    bool ok;
    if (folder) {
        ok = playFolder(xml);
        // A story in random order is no story. After the start, because only a
        // queue on the transport takes a play mode.
        SonosDevice* d = sonos.getCurrentDevice();
        if (ok && d && d->shuffleMode) sonos.setShuffle(false);
    } else {
        const String uri = decodeHTMLEntities(sonos.extractXML(xml, "res"));
        Serial.printf("[PLAYS] File: %s\n", uri.c_str());
        ok = uri.length() && sonos.playURI(uri.c_str(), xml.c_str());
    }
    setText(s_status, ok ? "" : tr("Could not start playback"));
}

// ============================================================================
// Tiles
// ============================================================================
static void openRoot(void) {
    s_in_series = false;
    listShow(s_root_first);
}

static void tileClick(lv_event_t* e) {
    const int i = s_slot[(int)(intptr_t)lv_event_get_user_data(e)].row;
    if (wakeSwallow() || i < 0 || i >= s_n) return;
    const String xml = s_rows[i].xml;   // a copy: listShow() frees the row
    if (s_rows[i].folder && !s_in_series) {
        s_root_first  = s_first;
        s_series_xml  = xml;
        s_series_id   = rowId(xml);
        s_series_name = rowTitle(xml);
        s_in_series   = true;
        listShow(0);
        return;
    }
    playRow(xml, s_rows[i].folder);
}

static void allClick(lv_event_t*) {
    if (!wakeSwallow() && s_in_series) playRow(s_series_xml, true);
}

static void backClick(lv_event_t*) {
    if (wakeSwallow()) return;
    if (s_in_series) openRoot();
    else if (auraKidsLocked()) auraKidsAskPin();
    else auraOpenLibrary();
}

static bool moving(void) { return s_scroll_ms && millis() - s_scroll_ms < 150; }
static Slot& slotOf(int row) { return s_slot[row % PL_POOL]; }

// Pictures that have arrived for the tiles near the view.
static void coversTick(void) {
    for (Slot& t : s_slot) {
        if (t.row < 0 || t.want < 0) continue;
        const lv_image_dsc_t* d = tileCoverGet(t.want);
        if (!d) continue;
        t.shown = t.want;
        t.want  = -1;
        lv_image_cache_drop(d);   // the entry may have held another picture
        lv_image_set_src(t.img, d);
        lv_obj_set_hidden(t.img, false);
        // Nothing left to draw under the picture.
        lv_obj_set_hidden(t.letter, true);
        lv_obj_set_style_bg_opa(t.place, LV_OPA_TRANSP, LV_PART_MAIN);
    }
}

static void coverHide(Slot& t) {
    t.want = t.shown = -1;
    if (lv_obj_is_hidden(t.img)) return;
    lv_obj_set_hidden(t.img, true);
    lv_obj_set_hidden(t.letter, false);
    lv_obj_set_style_bg_opa(t.place, LV_OPA_30, LV_PART_MAIN);
}

static void slotFill(Slot& t, int row) {
    const PlayRow& r = s_rows[row];
    coverHide(t);
    t.row = row;
    const char* s = r.title;
    size_t n = strlen(s);
    if (!r.folder) n = audio_play::withoutExtension(s, n);
    audio_play::Title p = { -1, s, n };
    if (s_in_series) p = audio_play::splitTitle(s, n);

    lv_obj_set_x(t.tile, SX(PL_PITCH) * row);
    lv_obj_set_style_bg_color(t.tile, lv_color_hex(PL_HEX_TILES[audio_play::colourIndex(s, n, PL_COLOURS)]),
                              LV_PART_MAIN);
    char letter[5];
    audio_play::firstLetter(p.name, p.len, letter);
    lv_label_set_text(t.letter, letter);
    lv_label_set_text_fmt(t.name, "%.*s", (int)p.len, p.name);
    lv_obj_set_hidden(t.badge, p.number < 0);
    if (p.number >= 0) lv_label_set_text_fmt(t.num, "%d", p.number);
    lv_obj_set_hidden(t.tile, false);
}

static void coverWant(int row) {
    if (row < 0 || row >= s_n) return;
    Slot& t = slotOf(row);
    const int h = tileCoverWant(s_rows[row].cover, s_rows[row].folder);
    if (h != t.shown) t.want = h;
}

// The view moved to s_first: give the tiles that fell behind to the rows coming
// up, let go of pictures out of reach and ask for those in it. What is in view
// goes first, then what a swipe on would show, then back.
static void viewMoved(void) {
    for (int row = s_first - PL_SIDE; row < s_first + PL_VIEW + PL_SIDE; row++) {
        if (row < 0 || row >= s_n) continue;
        Slot& t = slotOf(row);
        if (t.row != row) slotFill(t, row);
        else if (row < s_first - PL_AHEAD || row >= s_first + PL_VIEW + PL_AHEAD) coverHide(t);
    }
    tileCoversNewPage();
    for (int k = 0; k < PL_VIEW + PL_AHEAD; k++) coverWant(s_first + k);
    for (int k = 1; k <= PL_AHEAD; k++) coverWant(s_first - k);
    coversTick();
}

static char* psDup(const char* s, size_t n) {
    char* p = (char*)heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM);
    if (!p) return nullptr;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static void rowFree(PlayRow& r) {
    heap_caps_free(r.xml);
    heap_caps_free(r.title);
    heap_caps_free(r.cover);
    r = {};
}

static void rowsFree(void) {
    tileRowsCancel();
    for (int i = 0; i < s_n; i++) rowFree(s_rows[i]);
    s_n = 0;
    s_first = 0;
    s_more = s_files = false;
    s_retry_ms = 0;
    for (Slot& t : s_slot) {
        t.row = -1;
        if (!t.tile) continue;
        coverHide(t);
        lv_obj_set_hidden(t.tile, true);
    }
}

// Adds a Browse answer's rows to the list.
static void rowsAdd(const String& didl) {
    int got = 0, pos = 0;
    while (s_n < PL_MAX) {
        const int c = didl.indexOf("<container", pos);
        const int t = didl.indexOf("<item", pos);
        if (c < 0 && t < 0) break;
        const bool folder = c >= 0 && (t < 0 || c < t);
        const char* tail = folder ? "</container>" : "</item>";
        const int from = folder ? c : t;
        const int to = didl.indexOf(tail, from);
        if (to < 0) break;
        pos = to + strlen(tail);
        const String xml   = didl.substring(from, pos);
        const String title = rowTitle(xml);
        const String cover = folder ? rowId(xml) : sonos.extractXML(xml, "upnp:albumArtURI");
        PlayRow r = { psDup(xml.c_str(), xml.length()), psDup(title.c_str(), title.length()),
                      psDup(cover.c_str(), cover.length()), folder };
        if (!r.xml || !r.title || !r.cover) {
            rowFree(r);
            break;
        }
        if (!folder) s_files = true;
        s_rows[s_n++] = r;
        got++;
    }
    s_more = got == PL_BLOCK && s_n < PL_MAX;
    if (s_n) lv_obj_set_x(s_end, SX(PL_PITCH) * (s_n - 1));
    Serial.printf("[PLAYS] +%d, %d rows\n", got, s_n);
}

static const String& openId(void) { return s_in_series ? s_series_id : s_root_id; }

// The first rows of a list, waited for: there is nothing to show without them.
// False when the speaker did not answer.
static bool blockLoad(void) {
    if (openId().length() > PL_ID_MAX) {
        Serial.printf("[PLAYS] Folder address too long: %s\n", openId().c_str());
        return false;
    }
    if (!s_rows) s_rows = (PlayRow*)heap_caps_calloc(PL_MAX, sizeof(PlayRow), MALLOC_CAP_SPIRAM);
    if (!s_rows) return false;
    const String didl = sonos.browseContent(openId().c_str(), s_n, PL_BLOCK);
    if (!didl.length()) return false;
    rowsAdd(didl);
    return true;
}

// Every further block, in the background. Added at rest, never mid-swipe.
static void moreTick(void) {
    if (!s_more || moving()) return;
    const int st = tileRowsState();
    if (st == TILE_ROWS_READY) {
        char* didl = tileRowsTake();
        if (!didl) return;
        rowsAdd(String(didl));
        heap_caps_free(didl);
        viewMoved();
    } else if (st != TILE_ROWS_BUSY && s_first + PL_VIEW + PL_REFILL >= s_n) {
        if (st == TILE_ROWS_FAILED && millis() - s_retry_ms < 5000) return;
        s_retry_ms = millis();
        tileRowsWant(openId().c_str(), s_n, PL_BLOCK);
    }
}

static void onScroll(lv_event_t* e) {
    if (!s_n) return;
    if (lv_event_get_code(e) == LV_EVENT_SCROLL_END) {
        s_scroll_ms = 0;
        tileCoversPause(false);
        return;
    }
    s_scroll_ms = millis();
    tileCoversPause(true);
    int first = (lv_obj_get_scroll_x(s_body) + SX(PL_PITCH) / 2) / SX(PL_PITCH);
    if (first > s_n - 1) first = s_n - 1;
    if (first < 0) first = 0;
    if (first == s_first) return;
    s_first = first;
    viewMoved();
}

static void slotBuild(int i) {
    Slot& t = s_slot[i];
    t.row = t.want = t.shown = -1;
    t.tile = auraTap(s_body, 0, 0, PL_TILE_W, PL_TILE_H, AU_FILL_NONE, 24, tileClick, (void*)(intptr_t)i);
    lv_obj_set_style_bg_opa(t.tile, LV_OPA_COVER, LV_PART_MAIN);
    // Pressed dims the tile's own colour instead of turning it grey.
    lv_obj_remove_style(t.tile, &aura_st_pressed, (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_opa(t.tile, LV_OPA_70, (lv_style_selector_t)LV_PART_MAIN | LV_STATE_PRESSED);

    t.place = auraBox(t.tile, -1, -1, -1, -1, AU_FILL_BG, 0);
    lv_obj_set_size(t.place, TILE_COVER_PX, TILE_COVER_PX);
    lv_obj_align(t.place, LV_ALIGN_TOP_MID, 0, SY(PL_COVER_Y));
    lv_obj_set_style_bg_opa(t.place, LV_OPA_30, LV_PART_MAIN);
    t.letter = auraLabel(t.place, &font_text_48, AU_TEXT, "", 0);
    lv_obj_center(t.letter);
    t.img = lv_image_create(t.place);
    lv_obj_remove_flag(t.img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(t.img, TILE_COVER_PX, TILE_COVER_PX);
    lv_obj_set_hidden(t.img, true);

    t.name = auraLabel(t.tile, &font_text_20, AU_TEXT, "", PL_TILE_W - 24);
    // Two lines at most, then dots.
    lv_obj_set_height(t.name, 2 * lv_font_get_line_height(&font_text_20) +
                              lv_obj_get_style_text_line_space(t.name, LV_PART_MAIN));
    lv_obj_set_style_text_align(t.name, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(t.name, LV_ALIGN_TOP_MID, 0, SY(PL_COVER_Y) + TILE_COVER_PX + SY(8));

    // Over the picture's corner: an episode can be found without reading.
    t.badge = auraBox(t.tile, 8, 4, LV_SIZE_CONTENT, 48, AU_FILL_BG, 24);
    lv_obj_set_style_min_width(t.badge, SY(48), LV_PART_MAIN);
    lv_obj_set_style_pad_hor(t.badge, SX(12), LV_PART_MAIN);
    lv_obj_set_flex_flow(t.badge, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(t.badge, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    t.num = auraLabel(t.badge, &font_text_24, AU_TEXT, "", 0);
    lv_obj_set_hidden(t.tile, true);
}

static void rowBuild(void) {
    s_body = auraBox(s_scr, 0, PL_BODY_Y, 800, PL_BODY_H, AU_FILL_NONE, 0);
    lv_obj_set_style_pad_hor(s_body, SX(PL_MARGIN), LV_PART_MAIN);
    lv_obj_add_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_body, LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(s_body, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(s_body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_height(s_body, SMIN(5), LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(s_body, 3, LV_PART_SCROLLBAR);
    lv_obj_add_style(s_body, &aura_st_line_fill, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_hor(s_body, SX(PL_MARGIN), LV_PART_SCROLLBAR);
    lv_obj_add_event_cb(s_body, onScroll, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(s_body, onScroll, LV_EVENT_SCROLL_END, NULL);

    s_end = auraBox(s_body, 0, 0, PL_TILE_W, 1, AU_FILL_NONE, 0);
    lv_obj_remove_flag(s_end, LV_OBJ_FLAG_SNAPPABLE);
    for (int i = 0; i < PL_POOL; i++) slotBuild(i);
}

static void retryClick(lv_event_t*) { listShow(0); }

static void messageClear(void) {
    // Async: this can run inside the CLICKED handler of its own button.
    if (s_msg) {
        lv_obj_set_hidden(s_msg, true);
        lv_obj_delete_async(s_msg);
        s_msg = nullptr;
    }
}

static void message(const char* title, const char* why, bool retry) {
    messageClear();
    s_msg = auraBox(s_scr, 0, PL_BODY_Y, 800, PL_BODY_H, AU_FILL_NONE, 0);
    lv_obj_t* t = auraLabel(s_msg, &font_text_24, AU_TEXT, title, 0);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -SY(50));
    lv_obj_t* w = auraLabel(s_msg, &font_text_16, AU_TEXT2, why, 0);
    lv_obj_align(w, LV_ALIGN_CENTER, 0, -SY(12));
    if (retry) {
        lv_obj_t* b = auraIconBtn(s_msg, -1, -1, 64, AU_FILL_ACCENT, &font_aura_32, AU_ON_ACCENT,
                                  AU_IC_REFRESH, retryClick, NULL);
        lv_obj_align(b, LV_ALIGN_CENTER, 0, SY(50));
    }
}

// The series, or the open series' episodes, with row `first` at the left.
static void listShow(int first) {
    if (!s_scr) return;
    messageClear();
    rowsFree();
    lv_obj_set_hidden(s_body, true);
    setText(s_title, s_in_series ? s_series_name.c_str() : tr("Audio plays"));
    setText(lv_obj_get_child(s_back, 0), !s_in_series && auraKidsLocked() ? AU_IC_LOCK : AU_IC_ARROW_L);
    lv_obj_set_hidden(s_all, true);
    s_no_speaker = !sonos.getCurrentDevice();
    if (s_no_speaker) {
        setText(s_status, "");
        message(tr("No speaker selected"), tr("Choose a room on the player first."), false);
        return;
    }
    setText(s_status, tr("Loading"));
    lv_refr_now(NULL);

    bool ok = blockLoad();
    while (ok && s_more && s_n < first + PL_VIEW) ok = blockLoad();
    setText(s_status, "");
    if (!s_n) {
        if (ok) message(tr("No items found"), tr("This folder is empty."), false);
        else message(tr("Could not load"), tr("The speaker did not answer. Try again in a moment."), true);
        return;
    }
    lv_obj_set_hidden(s_body, false);
    lv_obj_update_layout(s_body);
    lv_obj_scroll_to_x(s_body, first * SX(PL_PITCH), LV_ANIM_OFF);   // bounded by LVGL; onScroll() follows
    lv_obj_set_hidden(s_all, !(s_in_series && s_files));
    viewMoved();
}

// ============================================================================
// The bar: what plays, transport, volume
// ============================================================================
static int volumeNow(void) {
    if (s_vol_want >= 0 && millis() - s_vol_ms < 2500) return s_vol_want;
    s_vol_want = -1;
    return ui_vol;
}

static void barWrite(void) {
    const bool have = ui_title.length() > 0;
    setText(s_now, have ? ui_title.c_str() : tr("Nothing playing"));
    setText(s_now_sub, have ? ui_artist.c_str() : "");
    setText(lv_obj_get_child(s_play, 0), ui_playing ? AU_IC_PAUSE : AU_IC_PLAY);
    char v[8];
    snprintf(v, sizeof(v), "%d", volumeNow());
    setText(s_vol, v);
}

static void barTick(lv_timer_t*) {
    if (lv_screen_active() != s_scr) return;
    if (moving()) return;
    // Child mode can be here before the speaker is, right after the start.
    if (s_no_speaker && sonos.getCurrentDevice()) listShow(0);
    tileCoversPause(false);   // also after a scroll that ended without saying so
    barWrite();
    coversTick();
    moreTick();
    // A flash write holds up everything for a moment: not under a finger, and
    // not while a cover is coming in.
    if (!ota_in_progress && !art_download_in_progress && lv_display_get_inactive_time(NULL) > 600) tileStoreTick();
}

static void onPlay(lv_event_t* e) { if (sonos.getCurrentDevice() && !wakeSwallow()) ev_play(e); }
static void onPrev(lv_event_t* e) { if (sonos.getCurrentDevice() && !wakeSwallow()) ev_prev(e); }
static void onNext(lv_event_t* e) { if (sonos.getCurrentDevice() && !wakeSwallow()) ev_next(e); }

static void onVol(lv_event_t* e) {
    if (!sonos.getCurrentDevice() || wakeSwallow()) return;
    const int v = volumeNow() + (int)(intptr_t)lv_event_get_user_data(e);
    s_vol_want = v < 0 ? 0 : v > 100 ? 100 : v;
    s_vol_ms   = millis();
    sonos.setVolume(s_vol_want);
    barWrite();
}

// ============================================================================
// Screen
// ============================================================================
static void loaded(lv_event_t*) {
    lv_obj_invalidate(s_scr);
    barWrite();
    if (!s_timer) s_timer = lv_timer_create(barTick, 250, NULL);
    listShow(s_root_first);
}

static void unloaded(lv_event_t*) {
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = nullptr;
    }
    tileCoversPause(false);
    tileCoversNewPage();   // stop fetching for a screen nobody sees
    rowsFree();
}

static void build(void) {
    s_scr = auraScreen();
    s_back = auraIconBtn(s_scr, 16, 10, 60, AU_FILL_SURFACE, &font_aura_32, AU_TEXT, AU_IC_ARROW_L, backClick, NULL);
    s_title = auraLabel(s_scr, &font_text_32, AU_TEXT, "", 450);
    lv_obj_set_pos(s_title, SX(92), SY(21));
    s_status = auraLabel(s_scr, &font_text_16, AU_TEXT2, "", 230);
    lv_obj_set_pos(s_status, SX(554), SY(30));
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);

    s_all = auraTap(s_scr, 564, 14, 220, 52, AU_FILL_ACCENT, 26, allClick, NULL);
    lv_obj_set_flex_flow(s_all, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_all, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_all, SX(8), LV_PART_MAIN);
    auraIcon(s_all, &font_aura_24, AU_ON_ACCENT, AU_IC_PLAY);
    auraLabel(s_all, &font_text_16, AU_ON_ACCENT, tr("Play all"), 0);

    rowBuild();

    lv_obj_t* bar = auraBox(s_scr, 16, PL_BAR_Y, 768, PL_BAR_H, AU_FILL_SURFACE, 24);
    s_now = auraLabel(bar, &font_text_20, AU_TEXT, "", 330);
    lv_obj_set_pos(s_now, SX(24), SY(14));
    s_now_sub = auraLabel(bar, &font_text_16, AU_TEXT2, "", 330);
    lv_obj_set_pos(s_now_sub, SX(24), SY(44));
    auraIconBtn(bar, 368, 12, 56, AU_FILL_NONE, &font_aura_32, AU_TEXT, AU_IC_PREV, onPrev, NULL);
    s_play = auraIconBtn(bar, 432, 8, 64, AU_FILL_ACCENT, &font_aura_40, AU_ON_ACCENT, AU_IC_PLAY, onPlay, NULL);
    auraIconBtn(bar, 504, 12, 56, AU_FILL_NONE, &font_aura_32, AU_TEXT, AU_IC_NEXT, onNext, NULL);
    auraIconBtn(bar, 592, 12, 56, AU_FILL_RAISED, &font_aura_32, AU_TEXT, AU_IC_VOL_LOW, onVol,
                (void*)(intptr_t)-PL_VOL_STEP);
    s_vol = auraLabel(bar, &font_text_16, AU_TEXT2, "", 40);
    lv_obj_set_style_text_align(s_vol, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_pos(s_vol, SX(652), SY(30));
    auraIconBtn(bar, 696, 12, 56, AU_FILL_RAISED, &font_aura_32, AU_TEXT, AU_IC_VOL, onVol,
                (void*)(intptr_t)PL_VOL_STEP);

    lv_obj_add_event_cb(s_scr, loaded, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s_scr, unloaded, LV_EVENT_SCREEN_UNLOADED, NULL);
}

bool auraPlaysShown(void) { return s_scr && lv_screen_active() == s_scr; }

lv_obj_t* auraPlaysScreen(void) {
    tileStoreOpen(wifiPrefs.getUInt(NVS_KEY_PLAYS_COV, 0));
    if (!s_scr) build();   // on first use; a panel without a folder never pays for it
    if (!auraPlaysShown()) {
        s_in_series = false;
        s_root_first = 0;
    }
    return s_scr;
}

void auraOpenPlays(void) {
    if (!auraPlaysOn() || auraPlaysShown()) return;
    auraKidsLock();   // a parent handing the panel back
    lv_screen_load(auraPlaysScreen());
}
