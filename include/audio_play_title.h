#pragma once
/**
 * Audio plays - the text rules for a tile.
 *
 * The screen shows folders and files as they are named on the server:
 *
 *     "001 Der Zoo"     "Folge 12 - Das Schloss"     "03_Im Wald.mp3"
 *
 * A child who cannot read yet finds an episode by its number, so splitTitle()
 * takes the number off the front for the tile to show large, and leaves the
 * name. Series are not split: "3 Freunde" is a name, not episode 3.
 *
 * Free of Arduino, FreeRTOS and LVGL on purpose, so `pio test -e native`
 * covers it (test/test_audio_play_title). Nothing here allocates.
 */
#include <stddef.h>

namespace audio_play {

struct Title {
    int         number;   // the episode number, or -1
    const char* name;     // points into the input; not terminated at len
    size_t      len;      // 0 when the title is only a number
};

inline char lowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
inline bool isDigitCh(char c) { return c >= '0' && c <= '9'; }
inline bool isSep(char c) { return c == ' ' || c == '-' || c == '_' || c == '.' || c == ':' || c == ')'; }

// s[0..n) starts with `lit` (lower case), ignoring ASCII case. Its length, or 0.
inline size_t startsWith(const char* s, size_t n, const char* lit) {
    size_t i = 0;
    for (; lit[i]; i++)
        if (i >= n || lowerAscii(s[i]) != lit[i]) return 0;
    return i;
}

// The length of s without an audio file's extension.
inline size_t withoutExtension(const char* s, size_t n) {
    static const char* const EXT[] = { ".mp3", ".m4a", ".m4b", ".mp4", ".aac", ".flac",
                                       ".ogg", ".wma", ".wav", ".aif", ".aiff" };
    for (const char* e : EXT) {
        size_t en = 0;
        while (e[en]) en++;
        if (n > en && startsWith(s + n - en, en, e) == en) return n - en;
    }
    return n;
}

inline Title splitTitle(const char* s, size_t n) {
    Title whole = { -1, s, n };
    size_t i = 0;
    static const char* const WORDS[] = { "folge ", "episode ", "teil " };
    for (const char* w : WORDS) {
        const size_t k = startsWith(s, n, w);
        if (k) { i = k; break; }
    }
    const size_t first = i;
    int number = 0;
    while (i < n && isDigitCh(s[i])) {
        if (i - first >= 4) return whole;   // a date or a catalogue number
        number = number * 10 + (s[i] - '0');
        i++;
    }
    if (i == first) return whole;
    if (i < n && !isSep(s[i])) return whole;   // "3D", "1st"
    while (i < n && isSep(s[i])) i++;
    return { number, s + i, n - i };
}

// The first character of a name (UTF-8, up to 4 bytes) into out[5].
inline void firstLetter(const char* s, size_t n, char* out) {
    size_t k = 0;
    if (n) {
        const unsigned char c = (unsigned char)s[0];
        k = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (k > n) k = n;
        for (size_t i = 0; i < k; i++) out[i] = s[i];
        if (k == 1 && out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 'a' + 'A');
    }
    out[k] = '\0';
}

// Sonos titles a share by its whole address, "//server/Hoerspiele". The part
// after the last slash of either kind, or all of it when there is none.
inline const char* leafName(const char* s) {
    const char* leaf = s;
    for (const char* p = s; *p; p++)
        if ((*p == '/' || *p == '\\') && p[1]) leaf = p + 1;
    return leaf;
}

// A stable colour index for a name, so a series keeps its colour.
inline unsigned colourIndex(const char* s, size_t n, unsigned count) {
    unsigned h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 16777619u;
    return count ? (h ^ (h >> 16)) % count : 0;
}

}  // namespace audio_play
