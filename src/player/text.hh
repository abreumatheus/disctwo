// Text from discs and tags, reduced to the Latin-1 characters the font has.
#pragma once
extern "C" {
#include "rt.h"
}

template <unsigned N>
void copy(char (&to)[N], const char* from) {  // cut to fit
    unsigned i = 0;
    for (; i < N - 1 && from[i]; i++) to[i] = from[i];
    to[i] = 0;
}

#define SHARED __attribute__((noinline))      // one copy of each, or lite is too large for its memory card
struct Text {
    char* out;
    int max, n = 0;  // max includes the terminator
    Text(char* o, int m) : out(o), max(m) { out[0] = 0; }
    void put(u32 c) {
        // Macs store accents as separate characters: letter, then U+0300 grave, 1 acute, 2 circumflex, 3 tilde, 8 diaeresis, A ring, 27 cedilla
        if (c >= 0x300 && c < 0x370) {
            // per letter: Latin-1 code of its first accented capital, then its distance for each mark (9 = none)
            static const char T[] = "A\xc0" "012345" "9" "E\xc8" "012939" "9" "I\xcc" "012939" "9" "N\xd1" "999099" "9" "O\xd2" "012349" "9" "U\xd9" "012939" "9" "Y\xdd" "909999" "9" "C\xc7" "999999" "0";
            const int mark = c == 0x327 ? 6 : c == 0x308 ? 4 : c == 0x30a ? 5 : c <= 0x303 ? int(c - 0x300) : -1;
            if (!n || mark < 0) return;
            char& last = out[n - 1];
            for (const char* e = T; *e; e += 9)
                if (*e == (last & ~0x20) && e[2 + mark] != '9') { last = char(e[1] + e[2 + mark] - '0' + (last & 0x20)); break; }
            return;
        }
        if (c >= 0x2018 && c <= 0x201b) c = '\'';
        else if (c >= 0x201c && c <= 0x201f) c = '"';
        else if (c >= 0x2010 && c <= 0x2015) c = '-';
        else if (c == 0x2026) c = '.';
        else if (c < 32 || (c > 126 && c < 160) || c > 255) c = '?';
        if (n < max - 1) out[n++] = char(c), out[n] = 0;
    }
    SHARED void latin1(const u8* p, u32 len) { while (len-- && *p) put(*p++); }
    SHARED void utf8(const u8* p, u32 len) {
        const u8* end = p + len;
        while (p < end && *p) {
            u32 c = *p++;
            int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
            if (more) c &= 0x3f >> more;
            while (more-- && p < end) c = c << 6 | (*p++ & 0x3f);
            put(c);
        }
    }
    SHARED void utf16(const u8* p, u32 len, bool big) {
        for (; len >= 2; p += 2, len -= 2) {
            u32 c = big ? p[0] << 8 | p[1] : p[1] << 8 | p[0];
            if (!c) break;
            if ((c & 0xfc00) == 0xdc00) continue;  // second half of a character we show as '?'
            put(c);
        }
    }
};
