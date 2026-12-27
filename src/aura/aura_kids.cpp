/**
 * Child mode: the audio plays are all there is, until a parent types the PIN.
 *
 * On when a PIN is saved. The panel then starts locked, with the audio plays as
 * its home. Unlocking gives the whole panel back until it restarts, the audio
 * plays are opened again, or nobody has touched it for KIDS_RELOCK_MS.
 *
 * The ways to the player (boot, leaving the clock) ask auraHome() where to go.
 * auraKidsTick() is the guard behind them: whatever else comes up on a locked
 * panel is replaced by the audio plays.
 */
#include "ui_common.h"
#include "ui_fonts.h"
#include "i18n.h"
#include "aura.h"
#include "aura_ui.h"
#include "config.h"
#include "clock_screen.h"
#include "kids_pin.h"

#define KIDS_RELOCK_MS   300000   // unlocked and untouched for this long: locked again
#define KIDS_PAD_IDLE_MS 20000    // an abandoned pad goes away

static bool s_loaded = false;
static int  s_pin = -1;           // -1 = child mode off
static bool s_locked = false;

static void padClose(bool ok);

// ============================================================================
// State
// ============================================================================
static void load(void) {
    if (s_loaded) return;
    s_loaded = true;
    s_pin    = wifiPrefs.getInt(NVS_KEY_KIDS_PIN, -1);
    s_locked = s_pin >= 0;
}

bool auraKidsOn(void) {
    load();
    return s_pin >= 0;
}

bool auraKidsLocked(void) { return auraKidsOn() && s_locked && auraPlaysOn(); }

void auraKidsLock(void) {
    if (auraKidsOn()) s_locked = true;
}

void auraKidsOff(void) {
    load();
    if (s_pin >= 0) wifiPrefs.remove(NVS_KEY_KIDS_PIN);
    s_pin    = -1;
    s_locked = false;
}

lv_obj_t* auraHome(void) { return auraKidsLocked() ? auraPlaysScreen() : scr_main; }

bool auraAtHome(void) {
    if (auraKidsLocked()) return auraPlaysShown();
    return scr_main && lv_screen_active() == scr_main;
}

// ============================================================================
// The PIN pad
// ============================================================================
enum PadMode { PAD_UNLOCK, PAD_NEW, PAD_REPEAT };

static lv_obj_t*       s_pad = nullptr;
static lv_obj_t*       s_pad_title = nullptr;
static lv_obj_t*       s_pad_sub = nullptr;
static lv_obj_t*       s_dot[kids_pin::DIGITS];
static PadMode         s_mode = PAD_UNLOCK;
static AuraKidsDone    s_done = nullptr;
static int             s_first = 0;          // the new PIN as typed the first time
static bool            s_was_waiting = false;
static kids_pin::Entry s_entry;
static kids_pin::Gate  s_gate;

static void padSay(const char* text, bool bad) {
    lv_label_set_text(s_pad_sub, text);
    auraSetInk(s_pad_sub, bad ? AU_ACCENT : AU_TEXT2);
}

static void padDots(void) {
    for (int i = 0; i < kids_pin::DIGITS; i++) auraSetFill(s_dot[i], i < s_entry.n ? AU_FILL_ACCENT : AU_FILL_LINE);
}

static void padMode(PadMode m) {
    s_mode = m;
    s_entry.clear();
    lv_label_set_text(s_pad_title, m == PAD_UNLOCK ? tr("For parents") : m == PAD_NEW ? tr("New PIN") : tr("Repeat the PIN"));
    padSay(m == PAD_UNLOCK ? tr("Enter the PIN") : tr("Four digits"), false);
    padDots();
}

static void padWaitText(uint32_t left) {
    char t[64];
    snprintf(t, sizeof(t), tr("Too many tries. Wait %d s"), (int)((left + 999) / 1000));
    if (strcmp(lv_label_get_text(s_pad_sub), t) != 0) padSay(t, true);
}

static void padComplete(void) {
    const int typed = s_entry.value;
    if (s_mode == PAD_NEW) {
        s_first = typed;
        padMode(PAD_REPEAT);
    } else if (s_mode == PAD_REPEAT) {
        if (typed != s_first) {
            padMode(PAD_NEW);
            padSay(tr("Not the same. Start again"), true);
            return;
        }
        s_pin    = typed;
        s_locked = false;   // the parent is still at it; auraKidsTick() or a restart locks
        wifiPrefs.putInt(NVS_KEY_KIDS_PIN, s_pin);
        padClose(true);
    } else if (s_gate.attempt(typed, s_pin, millis())) {
        padClose(true);
    } else {
        s_entry.clear();
        padDots();
        const uint32_t left = s_gate.left(millis());
        s_was_waiting = left > 0;
        if (left) padWaitText(left);
        else      padSay(tr("Wrong PIN"), true);
    }
}

static void padKey(lv_event_t* e) {
    const int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_pad || (s_mode == PAD_UNLOCK && s_gate.left(millis()))) return;
    if (k < 0) {
        s_entry.pop();
        padDots();
        return;
    }
    const bool full = s_entry.push(k);
    padDots();
    if (full) padComplete();
}

static void padCancel(lv_event_t*) { padClose(false); }
static void padDeleted(lv_event_t* e) {
    if (lv_event_get_target(e) == s_pad) s_pad = nullptr;
}

static void padClose(bool ok) {
    if (!s_pad) return;
    lv_obj_t* p = s_pad;
    s_pad = nullptr;
    lv_obj_set_hidden(p, true);
    lv_obj_delete_async(p);   // this can run inside a key's own CLICKED handler
    AuraKidsDone cb = s_done;
    s_done = nullptr;
    if (cb) cb(ok);
}

static void padOpen(PadMode m, AuraKidsDone done) {
    padClose(false);
    lv_obj_t* scrim = auraBox(lv_screen_active(), 0, 0, 800, 480, AU_FILL_BG, 0);
    lv_obj_set_style_bg_opa(scrim, 216, LV_PART_MAIN);
    lv_obj_set_clickable(scrim, true);   // nothing below takes a tap
    lv_obj_add_event_cb(scrim, padDeleted, LV_EVENT_DELETE, NULL);
    lv_obj_t* d = auraBox(scrim, 220, 20, 360, 440, AU_FILL_SURFACE, 24);
    lv_obj_add_style(d, &aura_st_border, LV_PART_MAIN);

    s_pad_title = auraLabel(d, &font_text_20, AU_TEXT, "", 250);
    lv_obj_set_pos(s_pad_title, SX(24), SY(18));
    s_pad_sub = auraLabel(d, &font_text_14, AU_TEXT2, "", 250);
    lv_obj_set_pos(s_pad_sub, SX(24), SY(48));
    auraIconBtn(d, 296, 16, 44, AU_FILL_RAISED, &font_aura_24, AU_TEXT2, AU_IC_X, padCancel, NULL);

    for (int i = 0; i < kids_pin::DIGITS; i++) s_dot[i] = auraBox(d, 118 + i * 36, 92, 16, 16, AU_FILL_LINE, 8);

    static const int KEYS[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, -2, 0, -1 };   // -2 = no key, -1 = delete
    for (int i = 0; i < 12; i++) {
        const int k = KEYS[i];
        if (k == -2) continue;
        lv_obj_t* b = auraTap(d, 24 + (i % 3) * 106, 132 + (i / 3) * 72, 100, 64, k < 0 ? AU_FILL_LINE : AU_FILL_RAISED,
                              14, padKey, (void*)(intptr_t)k);
        char t[2] = { (char)('0' + k), 0 };
        lv_obj_t* l = k < 0 ? auraIcon(b, &font_aura_24, AU_TEXT2, AU_IC_ARROW_L)
                            : auraLabel(b, &font_text_24, AU_TEXT, t, 0);
        lv_obj_center(l);
    }
    s_pad  = scrim;
    s_done = done;
    s_was_waiting = false;
    padMode(m);
}

void auraKidsSetPin(AuraKidsDone done) {
    load();
    padOpen(PAD_NEW, done);
}

static void unlocked(bool ok) {
    if (!ok) return;
    s_locked = false;
    if (scr_main) lv_screen_load(scr_main);
}
void auraKidsAskPin(void) { padOpen(PAD_UNLOCK, unlocked); }

// ============================================================================
// The guard
// ============================================================================
void auraKidsTick(void) {
    const uint32_t idle = lv_display_get_inactive_time(NULL);
    if (s_pad) {
        if (idle > KIDS_PAD_IDLE_MS) {
            padClose(false);
        } else if (s_mode == PAD_UNLOCK) {
            const uint32_t left = s_gate.left(millis());
            if (left) padWaitText(left);
            else if (s_was_waiting) padSay(tr("Enter the PIN"), false);
            s_was_waiting = left > 0;
        }
    }
    if (!auraKidsOn() || ota_in_progress) return;
    if (!s_locked && idle > KIDS_RELOCK_MS) s_locked = true;
    // The clock is allowed over it, and leaves to auraHome() by itself.
    if (!auraKidsLocked() || clock_state != CLOCK_IDLE || lv_display_get_screen_loading(NULL)) return;
    if (!auraPlaysShown()) lv_screen_load(auraPlaysScreen());
}
