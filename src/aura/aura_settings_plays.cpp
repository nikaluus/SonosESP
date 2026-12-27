/**
 * Aura settings - the audio play folder (a card in System). Walks the folders
 * Sonos indexes (S:) in list dialogs, one per level, and hands the chosen one
 * to the audio plays screen (aura_plays.cpp).
 */
#include "aura_settings_int.h"
#include "i18n.h"
#include "ui_common.h"
#include "audio_play_title.h"

#define FD_MAX 60   // rows in one dialog

static lv_obj_t* s_value = nullptr;
static String    s_id[FD_MAX], s_name[FD_MAX];   // the folders on offer
static int       s_n = 0;
static lv_obj_t* s_kids = nullptr;       // the child mode switch
static lv_obj_t* s_kids_desc = nullptr;
static String    s_cur_id, s_cur_name;           // the level shown; "" = the shares

static void valueShow(void) {
    lv_label_set_text(s_value, auraPlaysOn() ? auraPlaysFolderName() : tr("Off"));
}

// ── child mode ──────────────────────────────────────────────────────────────
static void kidsShow(void) {
    lv_obj_set_state(s_kids, LV_STATE_CHECKED, auraKidsOn());
    lv_label_set_text(s_kids_desc, tr("Only audio plays, the rest needs a PIN"));
}

static void kidsPinDone(bool) { kidsShow(); }   // given up: the switch goes back

static void kidsClick(lv_event_t*) {
    if (!lv_obj_has_state(s_kids, LV_STATE_CHECKED)) {
        auraKidsOff();
    } else if (auraPlaysOn()) {
        auraKidsSetPin(kidsPinDone);
    } else {
        kidsShow();
        lv_label_set_text(s_kids_desc, tr("Choose a folder first"));
    }
}

static void listFree(void) {
    for (int i = 0; i < s_n; i++) { s_id[i] = ""; s_name[i] = ""; }
    s_n = 0;
}

// Row 0 is the action of the level: Off at the top, "Use this folder" below.
static void optText(int i, char* buf, size_t n) {
    if (i > 0)                  snprintf(buf, n, "%s", s_name[i - 1].c_str());
    else if (s_cur_id.length()) snprintf(buf, n, "%s", tr("Use this folder"));
    else                        snprintf(buf, n, "%s", tr("Off"));
}

static void levelShow(void);

static void picked(int i, void*) {
    if (i > 0) {
        s_cur_id   = s_id[i - 1];
        s_cur_name = s_name[i - 1];
        levelShow();
        return;
    }
    auraPlaysSetFolder(s_cur_id.c_str(), s_cur_name.c_str());
    if (!auraPlaysOn()) auraKidsOff();   // nothing left to show a child
    listFree();
    valueShow();
    kidsShow();
}

static void levelShow(void) {
    listFree();
    lv_label_set_text(s_value, tr("Loading"));
    lv_refr_now(NULL);
    const bool top = s_cur_id.length() == 0;
    String didl;
    if (sonos.getCurrentDevice()) didl = sonos.browseContent(top ? "S:" : s_cur_id.c_str(), 0, 100);

    int pos = 0;
    while (s_n < FD_MAX) {
        const int c = didl.indexOf("<container", pos);
        if (c < 0) break;
        const int end = didl.indexOf("</container>", c);
        if (end < 0) break;
        const String xml = didl.substring(c, end);
        pos = end + 12;
        const int at = xml.indexOf("id=\"");
        if (at < 0) continue;
        s_id[s_n]   = xml.substring(at + 4, xml.indexOf("\"", at + 4));
        s_name[s_n] = audio_play::leafName(sonos.decodeHTML(sonos.extractXML(xml, "dc:title")).c_str());
        s_n++;
    }
    valueShow();

    const char* sub = tr("Open a folder to choose it");
    if (!didl.length())  sub = tr("Could not load");
    else if (top && !s_n) sub = tr("No folder is shared with Sonos yet");
    if (top) asOptionDialog(tr("Audio play folder"), sub, s_n + 1, auraPlaysOn() ? -1 : 0, optText, picked, nullptr);
    else     asOptionDialog(s_cur_name.c_str(), nullptr, s_n + 1, -1, optText, picked, nullptr);
}

static void openPicker(lv_event_t*) {
    s_cur_id = s_cur_name = "";
    levelShow();
}

void asBuildPlaysCard(lv_obj_t* list) {
    lv_obj_t* card = asCard(list);
    s_value = asChoice(card, tr("Audio play folder"), tr("With one folder for each series"), "", openPicker, nullptr,
                       nullptr, nullptr);
    s_kids = asToggle(card, tr("Child mode"), tr("Only audio plays, the rest needs a PIN"), auraKidsOn(), kidsClick,
                      &s_kids_desc);
    valueShow();
}
