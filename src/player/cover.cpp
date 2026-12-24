#include "cover.hh"

#include <EASTL/utility.h>

#include "app.hh"
#include "common/hardware/counters.h"
#include "sound.hh"
#include "stream.hh"
extern "C" {
#include "art.h"
}

namespace {
constexpr u32 PIECE = 16, HEAD = 2048;          // sectors per read; bytes that tell pictures apart
// Two pieces: one is being decoded while the next one is read. Used up when at == end.
struct Piece { alignas(4) u8 data[PIECE * 2048]; u32 at, end; } s_pieces[2], *s_now = s_pieces, *s_after = s_pieces + 1;

// CHECK: waiting for the first piece, to see if this is the picture we have already
enum { IDLE, CHECK, DECODE, SHOWN, FAILED } s_do;
u32 s_file, s_art, s_size, s_kind;              // the picture wanted
bool s_unsync, s_was255;
u32 s_next;                                     // first byte of it that wasn't read yet
u32 s_from;                                     // the read in progress starts at this byte of it
bool s_reading, s_stale;                        // stale: it was for another picture
int s_tries;

// The picture in video memory, or the one that turned out to be unusable
u32 s_haveSize, s_haveSum;
bool s_haveBad;
u32 s_since;                                    // it was finished at this time

bool same() { return s_haveSize && s_haveSize == s_size; }
void fail(const char* why) { s_do = FAILED, s_haveBad = true, note(why); }

void read() {
    const u32 pos = s_art + s_next, skip = pos % 2048, left = (skip + s_size - s_next + 2047) / 2048;
    s_stale = false, s_from = s_next;
    s_reading = Stream::side(s_file + pos / 2048, left < PIECE ? left : PIECE, s_after->data);
}

// A read has finished: prepare its bytes for the decoder.
void arrived(u32 sectors, bool ok) {
    if (s_stale) return;
    if (!sectors) {
        if (!ok && ++s_tries == 4) fail("Can't read this cover"), s_haveSize = 0;     // the next track may have better luck
        return;
    }
    s_tries = 0;
    u8* const data = s_after->data;
    const u32 at = (s_art + s_from) % 2048, left = at + s_size - s_from;
    u32 end = sectors * 2048;
    if (end > left) end = left;
    s_next = s_from + end - at;
    if (s_do == CHECK) {
        u32 sum = s_kind;
        for (u32 i = at; i < end && i < at + HEAD; i++) sum = sum * 31 + data[i];
        if (same() && sum == s_haveSum) {
            s_do = s_haveBad ? FAILED : SHOWN;
            return;
        }
        s_haveSize = s_size, s_haveSum = sum, s_haveBad = true, s_was255 = false;      // bad until it is finished
        s_do = DECODE;
        art_open(s_kind, s_size);
    }
    if (s_unsync) {
        u32 to = at;
        for (u32 i = at; i < end; i++) {
            const u8 c = data[i];
            if (!s_was255 || c) data[to++] = c;
            s_was255 = c == 255;
        }
        end = to;
    }
    s_after->at = at, s_after->end = end;
}
}  // namespace

void Cover::show(const Track* t) {
    const bool any = t && t->artSize;
    if (any ? s_do != IDLE && s_file == t->file && s_art == t->art : s_do == IDLE) return;
    if (s_do == DECODE) s_haveSize = 0;         // video memory has half of it
    s_do = IDLE, s_stale = true;
    if (!any) return;
    s_file = t->file, s_art = t->art, s_size = t->artSize, s_kind = t->artKind, s_unsync = t->artUnsync;
    s_next = s_tries = 0;
    for (auto& p : s_pieces) p.at = p.end = 0;
    s_do = CHECK;
}

void Cover::poll() {
    if (s_reading) {
        bool ok;
        const int n = Stream::sideDone(ok);
        if (n >= 0) s_reading = false, arrived(n, ok);
    }
    if (!s_reading && (s_do == CHECK || (s_do == DECODE && s_next < s_size && s_after->at == s_after->end))) read();
    if (s_do != DECODE) return;
    if (Player::state() == Player::PLAYING && Sound::room()) return;       // the music isn't far enough ahead
    const u16 from = COUNTERS[1].value;
    while (u16(COUNTERS[1].value - from) < 80) {                            // lines of the screen: 5 ms
        switch (art_step()) {
            case ART_MORE: break;
            case ART_FEED:
                if (s_now->at < s_now->end) s_now->at += art_feed(s_now->data + s_now->at, s_now->end - s_now->at);
                else if (s_after->at < s_after->end) eastl::swap(s_now, s_after);
                else if (s_reading || s_next < s_size) return;
                else art_end();
                break;
            case ART_DONE: s_do = SHOWN, s_haveBad = false, s_since = frames(); return;
            case ART_BIG: return fail(s_kind == ART_PNG ? "Cover is larger than 1000x1000" : "Cover is larger than 1500x1500");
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
