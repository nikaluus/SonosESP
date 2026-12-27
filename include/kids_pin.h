#pragma once
/**
 * Child mode - the rules for typing the PIN.
 *
 * Four digits, judged as soon as the fourth is in. After five wrong ones in a
 * row the pad pauses, longer each time, so trying them all is no game.
 *
 * Free of Arduino, FreeRTOS and LVGL on purpose, so `pio test -e native`
 * covers it (test/test_kids_pin).
 */
#include <stdint.h>

namespace kids_pin {

static const int      DIGITS   = 4;
static const int      TRIES    = 5;
static const uint32_t PAUSE_MS = 30000;
static const int      PAUSES   = 10;   // the pause stops growing here: 5 minutes

struct Entry {
    int value = 0;
    int n     = 0;
    void clear() { value = n = 0; }
    // True when this digit completed the PIN.
    bool push(int digit) {
        if (n >= DIGITS || digit < 0 || digit > 9) return false;
        value = value * 10 + digit;
        return ++n == DIGITS;
    }
    void pop() { if (n) { value /= 10; n--; } }
};

struct Gate {
    int      fails   = 0;
    bool     waiting = false;
    uint32_t from = 0, pause = 0;

    // Milliseconds until the next try, 0 = now. `now` may wrap.
    uint32_t left(uint32_t now) {
        if (!waiting) return 0;
        const uint32_t gone = now - from;
        if (gone < pause) return pause - gone;
        waiting = false;
        return 0;
    }
    bool attempt(int typed, int pin, uint32_t now) {
        if (left(now)) return false;
        if (typed == pin) { fails = 0; return true; }
        if (++fails % TRIES == 0) {
            const int k = fails / TRIES;
            waiting = true;
            from    = now;
            pause   = PAUSE_MS * (uint32_t)(k < PAUSES ? k : PAUSES);
        }
        return false;
    }
};

}  // namespace kids_pin
