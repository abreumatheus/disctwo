#include "cover.hh"

#include <string.h>

#include "app.hh"
#include "common/hardware/counters.h"
#include "sound.hh"
#include "stream.hh"
extern "C" {
#include "art.h"
}

namespace {
u8 s_head[2048];                                // the start of the file: these bytes tell pictures apart

// CHECK: waiting for s_head, to see if this is the picture we have already
enum { IDLE, CHECK, DECODE, SHOWN, FAILED } s_do;
u32 s_file, s_art, s_size, s_kind;              // the picture wanted
bool s_unsync, s_was255;
u32 s_at, s_first;                              // the next byte of it to look at; how many of them are in s_head
bool s_dry;                                     // waiting for the drive

// The picture in video memory, or the one that turned out to be unusable
u32 s_haveSize, s_haveSum;
bool s_haveBad;
u32 s_since;                                    // it was finished at this time

bool same() { return s_haveSize && s_haveSize == s_size; }
void done(bool bad) { s_do = bad ? FAILED : SHOWN, s_haveBad = bad, Stream::spareStop(); }
void fail(const char* why) { done(true), note(why); }

const u8* get(u32& n) {
    const u8* p = Stream::spare(s_file, s_art + s_at, s_art + s_size, n);
    s_dry = !p;
    if (!p && Stream::spareFailed()) fail("Can't read this cover"), s_haveSize = 0;      // the next track may have better luck
    return p;
}

void start(u32 sum) {
    s_haveSize = s_size, s_haveSum = sum, s_haveBad = true, s_was255 = false;      // bad until it is finished
    s_do = DECODE, s_at = 0;
    art_open(s_kind, s_size);
}

// Collect s_head. Is it the picture we have?
void check() {
    s_first = s_size < sizeof s_head ? s_size : sizeof s_head;
    while (s_at < s_first) {
        u32 n;
        const u8* p = get(n);
        if (!p) return;
        if (n > s_first - s_at) n = s_first - s_at;
        memcpy(s_head + s_at, p, n);
        s_at += n;
    }
    u32 sum = s_kind;
    for (u32 i = 0; i < s_first; i++) sum = sum * 31 + s_head[i];
    if (same() && sum == s_haveSum) return done(s_haveBad);
    start(sum);
}

// Give the decoder some of the n bytes at p, without the zeros that unsynchronisation puts after each 255. Returns how many it took.
u32 feed(const u8* p, u32 n) {
    if (!s_unsync) return art_feed(p, n);
    u32 at = 0;
    while (at < n) {
        if (s_was255 && !p[at]) { at++, s_was255 = false; continue; }
        u32 to = at;
        while (to < n && p[to++] != 255);
        const u32 took = art_feed(p + at, to - at);
        if (took) s_was255 = p[at + took - 1] == 255;
        at += took;
        if (at < to) break;
    }
    return at;
}

// Less than half a second of sound left to play, and the music needs the time: old sound is heard if it runs out. More towards the end of
// a song, as finding the next one takes a while.
bool hurry() {
    if (Player::state() != Player::PLAYING) return false;
    const u32 total = Player::now().seconds;
    return Sound::ahead() < (total > 10 && Player::position() + 6 > total ? Sound::rate() * 3 / 2 : Sound::rate() / 2);
}
}  // namespace

void Cover::show(const Track* t) {
    const bool any = t && t->artSize;
    if (any ? s_do != IDLE && s_file == t->file && s_art == t->art : s_do == IDLE) return;
    if (s_do == DECODE) s_haveSize = 0;         // video memory has half of it
    s_do = IDLE;
    Stream::spareStop();
    if (!any) return;
    s_file = t->file, s_art = t->art, s_size = t->artSize, s_kind = t->artKind, s_unsync = t->artUnsync;
    s_at = s_first = 0;
    if (s_kind != ART_TIM) s_do = CHECK;
    else if (same() && s_haveSum == t->artSum) done(s_haveBad);
    else start(t->artSum);
}
void Cover::now(const Track& t) {
    if (!t.artSize || t.artKind != ART_TIM) return;
    show(&t);
    do poll(); while (s_do == DECODE && !s_dry);
}

bool Cover::busy() { return s_do == DECODE && !s_dry && Player::state() == Player::PLAYING && !hurry(); }

void Cover::poll() {
    if (s_do == CHECK) check();
    if (s_do != DECODE || hurry()) return;
    const u16 from = COUNTERS[1].value;
    while (u16(COUNTERS[1].value - from) < 80) {                            // lines of the screen: 5 ms
        switch (art_step()) {
            case ART_MORE: break;
            case ART_FEED:
                if (s_at == s_size) art_end();
                else if (s_at < s_first) s_at += feed(s_head + s_at, s_first - s_at);
                else {
                    u32 n;
                    const u8* p = get(n);
                    if (!p) return;
                    s_at += feed(p, n);
                }
                break;
            case ART_DONE: done(false), s_since = frames(); return;
            case ART_BIG: return fail(s_kind == ART_TIM ? "Cover is larger than 144x144" : s_kind == ART_PNG ? "Cover is larger than 1000x1000" : "Cover is larger than 1500x1500");
            default: return fail("Can't show this cover");
        }
    }
}

Cover::State Cover::state() {
    if (s_do == IDLE || s_do == FAILED || (s_do == CHECK && same() && s_haveBad)) return NONE;
    return s_do == SHOWN || (s_do == CHECK && same()) ? READY : LOADING;
}
u32 Cover::progress() { return s_do == DECODE ? art_progress() : 0; }
u32 Cover::light() {
    const u32 t = (frames() - s_since) / 2 * 8;                             // half a second
    return t < 128 ? t : 128;
}
u32 Cover::look() { return state() << 8 | (state() == LOADING ? progress() / 4 : state() == READY ? light() : 0); }
void Cover::size(u32& w, u32& h) { art_size(&w, &h); }

extern "C" void art_row(u32 y, const u16* pixels, u32 w) { picture(y, pixels, w); }
