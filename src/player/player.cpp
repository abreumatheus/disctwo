#include "player.hh"

#include <EASTL/utility.h>
#include <string.h>

#include "app.hh"
#include "cover.hh"
#include "drive.hh"
#include "psyqo/msf.hh"
#include "psyqo/xprintf.h"
#include "sound.hh"
#include "stream.hh"
#include "text.hh"
extern "C" {
#include "art.h"
#include "gmp3.h"
}

List Player::list;

namespace {
Player::State s_state;
Track s_tracks[2], *s_t = s_tracks;                 // *s_t is being decoded; the other one may still be heard
bool s_draining;                                    // nothing left to decode, but still playing
bool s_waiting;                                     // *s_t is ready, but can only start when the other one has finished

// ---- the file being decoded
u32 s_size, s_pos, s_audio;                         // file size, position, where the sound data starts
u32 s_skip, s_left;                                 // samples still to drop, then to play
u32 s_bad;                                          // damaged frames in a row
bool s_resync;                                      // FLAC: just jumped somewhere, look for the next frame
u32 s_block, s_channels;                            // FLAC: samples per frame. WAV: channels
gflac s_flac;
union {
    gmp3 mp3;
    u8 heap[2 * (12 + GFLAC_MAX_BLOCK + 9) * 4 + 16];
} s_mem;
u32 s_heap;

u32 le32(const u8* p) { return p[0] | p[1] << 8 | p[2] << 16 | u32(p[3]) << 24; }
u32 be32(const u8* p) { return u32(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
u32 sync32(const u8* p) { return (p[0] & 127) << 21 | (p[1] & 127) << 14 | (p[2] & 127) << 7 | (p[3] & 127); }

// n bytes (up to 24 KB) of the file at pos, waiting for the disc if necessary. Null: beyond the end, or unreadable.
const u8* need(u32 pos, u32 n) {
    if (pos >= s_size || s_size - pos < n) return nullptr;
    while (!Stream::failed()) {
        u32 avail;
        const u8* p = Stream::get(pos, avail);
        if (avail >= n) return p;
        turn();
    }
    return nullptr;
}

// ---- opening files. These return null, or what is wrong.
char* tagField(const u8* id, u32 n) {
    static const char ids[3][3][7] = {{"TIT2", "TT2", "TITLE"}, {"TPE1", "TP1", "ARTIST"}, {"TALB", "TAL", "ALBUM"}};
    char* const fields[3] = {s_t->title, s_t->artist, s_t->album};
    for (int f = 0; f < 3; f++)
        for (auto& s : ids[f]) {
            u32 i = 0;
            while (i < n && s[i] && (s[i] == id[i] || (s[i] | 32) == id[i])) i++;
            if (i == n && !s[i]) return fields[f];
        }
    return nullptr;
}

// There is a picture somewhere in the n bytes at pos, after a header of up to 512 bytes. Remember it if it is the best one so far.
void foundArt(u32 pos, u32 n, bool front, bool unsync) {
    if (!COVERS || (s_t->artSize && (s_t->artFront || !front))) return;
    const u32 look = n < 512 ? n : 512;
    const u8* p = need(pos, look);
    // Look for its first bytes: that is simpler than the texts in front of it, which come in four encodings.
    for (u32 i = 0; p && i + 4 <= look; i++) {
        const bool jpeg = p[i] == 0xff && p[i + 1] == 0xd8 && p[i + 2] == 0xff;
        const bool tim = i + 8 <= look && !memcmp(p + i, "\x10\0\0", 4) && p[i + 4] < 16 && !p[i + 5] && !p[i + 6] && !p[i + 7];
        if (!jpeg && !tim && memcmp(p + i, "\x89PNG", 4)) continue;
        s_t->art = pos + i, s_t->artSize = n - i < s_size - pos - i ? n - i : s_size - pos - i, s_t->artKind = jpeg ? ART_JPEG : tim ? ART_TIM : ART_PNG, s_t->artFront = front, s_t->artUnsync = unsync;
        // TIMs all have the same size and can start with the same rows, so look at all of it. It comes before the music anyway.
        const u32 all = !tim ? 0 : s_t->artSize < 65536 ? s_t->artSize : 65536;
        for (u32 at = 0, m; at < all && (p = need(s_t->art + at, m = all - at < 2048 ? all - at : 2048)); at += m)
            for (u32 k = 0; k < m; k++) s_t->artSum = s_t->artSum * 31 + p[k];
        return;
    }
}

// Returns where the tag ends.
u32 readId3() {
    const u8* p = need(0, 10);
    if (!p || memcmp(p, "ID3", 3)) return 0;
    const u32 version = p[3], end = 10 + sync32(p + 6), footer = p[5] & 0x10 ? 10 : 0, head = version == 2 ? 6 : 10;
    const bool unsync = version < 4 && (p[5] & 0x80);
    int found = 0;
    for (u32 at = 10; (found < 3 || (COVERS && !s_t->artFront)) && at + head < end;) {
        if (!(p = need(at, head)) || p[0] < 'A') break;
        const u32 len = version == 2 ? be32(p + 2) & 0xffffff : version == 4 ? sync32(p + 4) : be32(p + 4);
        char* field = tagField(p, version == 2 ? 3 : 4);
        const u8 flags = version == 2 ? 0 : p[9];
        if (len > end - at - head) break;
        if (COVERS && !memcmp(p, version == 2 ? "PIC" : "APIC", version == 2 ? 3 : 4) && !(flags & (version == 4 ? 0x0c : 0xc0))) {      // not compressed or encrypted
            const u32 n = unsync ? end - at - head : len, m = n < 64 ? n : 64;       // then len doesn't count the extra zeros
            if ((p = need(at + head, m))) {
                u32 i = version == 2 ? 4 : 1 + (version == 4 && (flags & 1) ? 4 : 0);    // the kind of picture comes after the text encoding and format
                if (version != 2) { while (i < m && p[i]) i++; i++; }
                foundArt(at + head, n, i < m && p[i] == 3, unsync || (version == 4 && (flags & 2)));
            }
            if (unsync) break;                      // where the next frame starts is anyone's guess
        }
        const u32 n = len < 192 ? len : 192;
        if (field && n > 1 && (p = need(at + head, n))) {
            Text t(field, sizeof s_t->title);
            const bool bom = p[0] == 1 && n > 3;
            if (p[0] == 0) t.latin1(p + 1, n - 1);
            else if (p[0] == 3) t.utf8(p + 1, n - 1);
            else t.utf16(p + (bom ? 3 : 1), n - (bom ? 3 : 1), !bom || p[1] == 0xfe);
            found++;
        }
        at += head + len;
    }
    return end + footer;
}

const char* openMp3() {
    static const u16 rates[3] = {44100, 48000, 32000}, all[2][15] = {{0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160}, {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320}};
    const u32 from = readId3();
    const u8* p;
    for (s_pos = from;; s_pos++) {
        if (s_pos > from + 65536 || !(p = need(s_pos, 4))) return "Not a playable MP3 file";
        if (p[0] == 0xff && (p[1] & 0xe6) == 0xe2 && (p[1] & 0x18) != 8 && (p[2] >> 4) % 15 && (p[2] & 12) != 12) break;
    }
    const bool mpeg1 = p[1] & 8, mono = p[3] >> 6 == 3;              // the others, MPEG-2 and 2.5, have half and a quarter of its sample rates
    const u16* const kbps = all[mpeg1];
    const u32 size = mpeg1 ? 1152 : 576, tag = 4 + (mpeg1 ? mono ? 17 : 32 : mono ? 9 : 17);
    s_t->rate = rates[p[2] >> 2 & 3] >> (mpeg1 ? 0 : p[1] & 16 ? 1 : 2);
    u32 rate = kbps[p[2] >> 4], samples = 0;
    const u32 frame = size * 125 * rate / s_t->rate + (p[2] >> 1 & 1);
    s_audio = s_pos;
    // The first frame often holds no sound but information about the file, which includes how many samples the encoder added.
    if ((p = need(s_pos, 192)) && (!memcmp(p += tag, "Xing", 4) || !memcmp(p, "Info", 4))) {
        const u8* q = p + 8;
        const bool vbr = *p == 'X';
        const u8 has = p[7];
        if (has & 1) samples = be32(q) * size, q += 4;
        if (has & 2) q += 4;
        if (has & 4) q += 100;
        if (has & 8) q += 4;
        const u32 before = q[21] << 4 | q[22] >> 4, after = (q[22] & 15) << 8 | q[23];
        if (samples && q[0] == 'L' && samples > before + after) s_skip = before + 529, s_left = samples -= before + after;
        s_pos = s_audio += frame;
        if (!vbr && (p = need(s_pos, 4))) rate = kbps[(p[2] >> 4) % 15];
        if (samples && vbr) rate = (s_size - s_audio) / (samples / (s_t->rate / 100) + 1) * 8 / 10;
    }
    s_t->seconds = samples ? samples / s_t->rate : (s_size - s_audio) / (rate * 125);
    gmp3_init(&s_mem.mp3);
    snprintf(s_t->format, sizeof s_t->format, "MP3 %d kbps", int(rate));
    return nullptr;
}

const char* openFlac() {
    static u8 head[42] = {'f', 'L', 'a', 'C', 0x80, 0, 0, 34};
    s_pos = readId3();
    const u8* p = need(s_pos, 4);
    if (!p || memcmp(p, "fLaC", 4)) return "Not a FLAC file";
    s_pos += 4;
    for (bool last = false, info = false; !last;) {
        if (!(p = need(s_pos, 4))) return "Damaged FLAC file";
        const u32 type = p[0] & 127, len = be32(p) & 0xffffff;
        last = p[0] >> 7, s_pos += 4;
        if (type == 0 && len == 34 && (p = need(s_pos, 34))) memcpy(head + 8, p, 34), info = true;
        if (type == 4 && (p = need(s_pos, 4))) {                    // tags
            u32 at = 4 + le32(p);
            if (at + 4 <= len && (p = need(s_pos + at, 4)))
                for (u32 n = le32(p), i = (at += 4, 0); i < n && at + 4 <= len && (p = need(s_pos + at, 4)); i++) {
                    const u32 size = le32(p);
                    at += 4;
                    if (size > len - at) break;
                    const u32 m = size < 192 ? size : 192;
                    if (!m || !(p = need(s_pos + at, m))) { at += size; continue; }
                    u32 eq = 0;
                    while (eq < m && p[eq] != '=') eq++;
                    char* field = tagField(p, eq);
                    if (field && !*field && eq + 1 < m) Text(field, sizeof s_t->title).utf8(p + eq + 1, m - eq - 1);
                    at += size;
                }
        }
        if (COVERS && type == 6 && len > 32 && len <= s_size - s_pos && (p = need(s_pos, 4))) foundArt(s_pos, len, be32(p) == 3, false);
        s_pos += len;
        if (last && !info) return "Damaged FLAC file";
    }
    s_heap = 0;
    if (gflac_open(&s_flac, head, 42) < 0) return s_flac.bps > 16 ? "24-bit FLACs can't be played" : "This kind of FLAC can't be played";
    if (s_flac.rate < 8000 || s_flac.rate > 48000) return "Sample rate too high";
    s_audio = s_pos, s_block = head[8] << 8 | head[9];
    s_t->rate = s_flac.rate;
    const u32 samples = head[21] & 15 ? 0 : be32(head + 22);
    if (samples) s_left = samples, s_t->seconds = samples / s_t->rate;
    const u32 rate = s_t->seconds ? (s_size - s_audio) / s_t->seconds / 125 : 0;
    snprintf(s_t->format, sizeof s_t->format, "FLAC %d kbps", int(rate));
    return nullptr;
}

const char* openWav() {
    const u8* p = need(0, 12);
    if (!p || memcmp(p, "RIFF", 4) || memcmp(p + 8, "WAVE", 4)) return "Not a WAV file";
    s_channels = 0;
    for (s_pos = 12; (p = need(s_pos, 8));) {
        const u32 len = le32(p + 4);
        const bool data = !memcmp(p, "data", 4), fmt = !memcmp(p, "fmt ", 4);
        s_pos += 8;
        if (fmt && (p = need(s_pos, 16))) {
            const u32 kind = p[0] | p[1] << 8;
            s_channels = p[2], s_t->rate = le32(p + 4);
            if ((kind != 1 && kind != 0xfffe) || p[14] != 16 || s_channels < 1 || s_channels > 2 || s_t->rate < 8000 || s_t->rate > 48000)
                return "Only 16-bit WAVs can be played";
        }
        if (data && s_channels) {
            s_audio = s_pos;
            const u32 bytes = len < s_size - s_pos ? len : s_size - s_pos;
            s_left = bytes / (2 * s_channels), s_t->seconds = s_left / s_t->rate;
            copy(s_t->format, "WAV");
            return nullptr;
        }
        if (len > s_size - s_pos) break;
        s_pos += len + (len & 1);
    }
    return "Damaged WAV file";
}

// ---- decoding: these write samples to `out` and return how many
constexpr int WAIT = -1, END = -2;

int decodeMp3(u32* out) {
    u32 avail;
    const u32 left = s_size - s_pos;
    const u8* p = Stream::get(s_pos, avail);
    if (avail < 4096 && avail < left) return WAIT;
    int used;
    const int r = p ? gmp3_frame(&s_mem.mp3, p, avail, reinterpret_cast<s16*>(out), &used) : GMP3_END;
    if (r == GMP3_END) {
        if (avail == left) return END;
        s_pos += avail - 2048;                      // no frame in all of that
        return WAIT;
    }
    if (!used) return END;
    s_pos += used;
    if (r == GMP3_OK) return s_bad = 0, s_mem.mp3.samples;
    if (r == GMP3_SKIP) return 0;                   // needs data from before the point we started at
    return ++s_bad > 100 ? END : 0;
}

u32 flacSample(const u8* p) {                       // the sample number a frame starts at
    u32 v = p[4], more = 0;
    if (v >= 0xc0) { while (v & (0x40 >> more)) more++; v &= 0x3f >> more; }
    for (u32 i = 0; i < more; i++) v = v << 6 | (p[5 + i] & 0x3f);
    return p[1] & 1 ? v : v * s_block;
}
int decodeFlac(u32* out) {
    u32 avail;
    const u32 left = s_size - s_pos;
    const u8* p = Stream::get(s_pos, avail);
    if (avail < 20480 && avail < left) return WAIT;
    if (left < 10 || !p) return END;
    int used;
    const int r = gflac_frame(&s_flac, p, avail, reinterpret_cast<s16*>(out), &used);
    if (r > 0) {
        if (s_resync) {
            s_resync = false;
            const u32 at = flacSample(p);
            if (s_left != ~0u) s_left = s_left + s_t->base > at ? s_left + s_t->base - at : 0;
            s_t->base = at;
        }
        s_pos += used, s_bad = 0;
        return r;
    }
    if (r == GFLAC_UNSUPPORTED && !s_resync) return END;
    u32 i = 1;                                      // damaged, or we jumped into the middle of a frame: find the next one
    while (i + 1 < avail && !(p[i] == 0xff && (p[i + 1] & 0xfe) == 0xf8)) i++;
    s_pos += i;
    return !s_resync && ++s_bad > 100 ? END : 0;
}

int decodeWav(u32* out) {
    const u32 size = 2 * s_channels, n = s_left < 1152 ? s_left : 1152;
    if (!n) return END;
    u32 avail;
    const u8* p = Stream::get(s_pos, avail);
    if (avail < n * size) return WAIT;
    if (s_channels == 2) memcpy(out, p, n * 4);
    else for (u32 i = 0; i < n; i++, p += 2) out[i] = (p[0] | p[1] << 8) * 0x10001u;
    s_pos += n * size;
    return n;
}

// ---- the order of the songs
Player::Mode s_mode;
u16 s_order[sizeof Player::list.e / sizeof *Player::list.e];       // indexes into Player::list
u32 s_random;

int place(u32 index) {
    int at = 0;
    while (s_order[at] != index) at++;
    return at;
}
void arrange(int first) {                           // -1: any
    for (u32 i = 0; i < Player::list.count; i++) s_order[i] = i;
    if (s_mode != Player::SHUFFLE) return;
    s_random += frames();
    for (u32 i = Player::list.count; i > 1; i--) {
        s_random = s_random * 1664525 + 1013904223;
        eastl::swap(s_order[i - 1], s_order[(s_random >> 16) % i]);
    }
    if (first >= 0) eastl::swap(s_order[0], s_order[place(first)]);
}

// ---- CD audio
enum { OFF, STARTING, RUNNING } s_cd;
bool s_cdAsked;                                     // waiting for the drive to say where it is
bool s_cdEnded, s_cdFailed;
u32 s_cdSecond, s_cdLooked;

void own() {                                        // get the drive for ourselves
    Stream::hold(true);
    while (s_cdAsked || s_cd == STARTING) turn();
    if (s_cd == RUNNING) Drive::cd.pauseCDDA();
    do turn(); while (!Drive::idle());
    Stream::poll();                                 // see how that ended before someone else uses the drive
}
void cdChanged(bool ok) { s_cdFailed = !ok, s_cd = ok && s_cd == STARTING ? RUNNING : OFF; }     // called when it starts and when it stops
void cdPosition(psyqo::CDRomDevice::PlaybackLocation* l) {
    s_cdAsked = false;
    if (!l) return;
    s_cdSecond = l->index ? l->relative.m * 60 + l->relative.s : 0;            // index 0 is the gap before a track
    const u32 at = (l->absolute.m * 60 + l->absolute.s) * 75 + l->absolute.f - 150;
    // It would go on with the next track on the disc. Shuffled or repeated, leave a little early instead: we only look every 1/4 s.
    const Entry& now = Player::list.e[s_t->index];
    if ((s_mode == Player::SHUFFLE || s_mode == Player::REPEAT_ONE) && at + 20 >= now.lba + now.size) return void(s_cdEnded = true);
    for (u32 i = 0; i < Player::list.count; i++) {                             // the drive goes on to the next track by itself
        const Entry& e = Player::list.e[i];
        if (e.type != Entry::TRACK || at < e.lba || at >= e.lba + e.size || i == s_t->index) continue;
        s_t->index = i, s_t->seconds = e.size / 75;
        copy(s_t->title, Player::list.name(i));
    }
}
void playCd(u32 second) {
    own();
    Sound::cdAudio(true);
    s_cdSecond = second, s_cd = STARTING, s_cdEnded = false;
    Drive::cd.playCDDADisc(psyqo::MSF(Player::list.e[s_t->index].lba + 150 + second * 75), cdChanged);
    Stream::hold(false);
}

// ---- moving between tracks
void begin() {
    const bool cd = s_t->type == Entry::TRACK;
    if (cd || s_t->rate != Sound::rate()) Sound::reset(s_t->rate);
    s_waiting = s_draining = false, s_state = Player::PLAYING;
    s_t->start = Sound::pushed();
    if (cd) playCd(0);
}
bool open(u32 index) {
    const Entry& e = Player::list.e[index];
    Track* old = s_t;
    s_t = s_tracks + (s_t == s_tracks);
    memset(s_t, 0, sizeof *s_t);
    s_t->start = ~0u;                               // until begin(), the other one is what is heard and shown
    s_t->type = e.type, s_t->index = index, s_t->rate = 44100, s_t->file = e.lba;
    s_skip = s_bad = 0, s_left = ~0u, s_resync = false;
    s_size = e.type == Entry::TRACK ? 0 : e.size;
    Stream::open(e.lba, s_size);
    const char* problem = e.type == Entry::MP3 ? openMp3() : e.type == Entry::FLAC ? openFlac() : e.type == Entry::WAV ? openWav() : nullptr;
    if (problem || Stream::failed()) {
        note(Stream::failed() ? "Can't read this file" : problem);
        s_t = old;
        return false;
    }
    if (!s_t->title[0]) copy(s_t->title, Player::list.name(index));
    if (e.type == Entry::TRACK) s_t->seconds = e.size / 75, copy(s_t->format, "CD audio");
    if (s_state == Player::STOPPED) Cover::now(*s_t);
    if (s_state != Player::STOPPED && (e.type == Entry::TRACK || s_t->rate != Sound::rate())) {
        Sound::finish();                            // can't follow the previous track without a break
        s_t->start = ~0u, s_waiting = true;
    } else begin();
    return true;
}
bool openFrom(int at, int step) {                   // the first one that works, from this place in the order
    const int count = Player::list.count;
    for (int tries = 0; tries < count; tries++, at += step) {
        if (at < 0 || at >= count) {
            if (s_mode < Player::REPEAT_ALL) return false;
            if (at < 0) at = count - 1;
            else {
                const u32 last = s_t->index;
                at = 0, arrange(-1);
                if (s_mode == Player::SHUFFLE && s_order[0] == last) eastl::swap(s_order[0], s_order[count - 1]);       // not twice in a row
            }
        }
        const u32 index = s_order[at];
        if (Player::list.e[index].type != Entry::FOLDER && (open(index) || Stream::lidOpen())) return true;
    }
    return false;
}
// ponytail: chosen while the last 2 seconds of a song play, a mode takes effect one song later, as the next one is decoded already
int following() { return place(s_t->index) + (s_mode != Player::REPEAT_ONE); }
}  // namespace

extern "C" void heap_reset(void) { s_heap = 0; }
extern "C" void* rt_malloc(unsigned long n) {       // for gflac_open, which takes what s_mem.heap was made for
    void* p = s_mem.heap + s_heap;
    s_heap += (n + 7) & ~7;
    return p;
}

Player::State Player::state() { return s_state; }
const Track& Player::now() {
    if (s_state != STOPPED && Sound::played() < s_t->start) return s_tracks[s_t == s_tracks];
    return *s_t;
}
u32 Player::position() {
    const Track& t = now();
    if (t.type == Entry::TRACK) return s_cdSecond;
    return (t.base + Sound::played() - t.start) / t.rate;
}

void Player::stop() {
    own();
    Stream::close();
    Sound::cdAudio(false);
    Sound::reset(Sound::rate());
    s_state = STOPPED, s_waiting = false;
    Stream::hold(false);
}
Player::Mode Player::mode() { return s_mode; }
void Player::nextMode() {
    s_mode = Mode((s_mode + 1) % 4);
    if (s_state != STOPPED) arrange(s_t->index);
}
void Player::play(const List& l, int index) {
    stop();
    if (&l != &list) memcpy(&list, &l, sizeof list);
    arrange(index);
    if (!openFrom(index < 0 ? 0 : place(index), 1)) stop();
}
void Player::pause() {
    if (s_state == STOPPED) return;
    const bool on = s_state == PLAYING;
    if (now().type == Entry::TRACK) {
        own();
        if (!on) {
            s_cd = STARTING;
            Drive::cd.resumeCDDA(cdChanged);
        }
        Stream::hold(false);
    } else Sound::pause(on);
    s_state = on ? PAUSED : PLAYING;
}
void Player::skip(int by) {
    if (s_state == STOPPED) return;
    const int from = place(now().index);
    const bool restart = by < 0 && position() >= 3;
    stop();
    if (!openFrom(restart ? from : from + by, by ? by : 1) && !(by < 0 && openFrom(from, 1))) stop();
}

void Player::seek(int seconds) {
    if (s_state == STOPPED || !now().seconds) return;
    const bool paused = s_state == PAUSED;
    int to = int(position()) + seconds;
    if (to < 0) to = 0;
    if (to >= int(now().seconds)) return skip(s_mode != REPEAT_ONE);     // 0: the same again
    if (&now() != s_t) return;                      // the last seconds of a track whose successor is already being decoded
    if (s_t->type == Entry::TRACK) {
        playCd(to);
        if (paused) own(), Stream::hold(false);
        return;
    }
    const u32 decoded = s_t->base + Sound::pushed() - s_t->start, total = s_left == ~0u ? ~0u : decoded + s_left;
    // ponytail: jumps by the file's average data rate, so a variable-rate file lands a little off: FLAC frames then tell the
    // real time, VBR MP3s show a time that is slightly wrong. Seek tables would fix that.
    if (s_t->type == Entry::WAV) s_pos = s_audio + to * s_t->rate * 2 * s_channels;
    else {
        const int by = (to * 100 - int(decoded / s_t->rate * 100 + decoded % s_t->rate * 100 / s_t->rate)) * int((s_size - s_audio) / s_t->seconds / 100);     // in 1/100 s
        s_pos = by < 0 && s_pos - s_audio < u32(-by) ? s_audio : s_pos + by;
    }
    if (s_t->type == Entry::MP3) gmp3_init(&s_mem.mp3);
    s_resync = s_t->type == Entry::FLAC;
    Sound::reset(s_t->rate);
    s_t->start = 0, s_t->base = to * s_t->rate, s_skip = s_bad = 0, s_draining = false;
    if (total != ~0u) s_left = total > s_t->base ? total - s_t->base : 0;
    if (paused) Sound::pause(true);
}

void Player::poll() {
    if (s_state != PLAYING) return;
    if (s_waiting) {
        if (Sound::finished() && !Stream::held()) begin();
        return;
    }
    if (s_t->type == Entry::TRACK) {
        if (s_cd == OFF || s_cdEnded) {             // end of the disc or of what we want from it, or an error
            const int next = following();
            stop();
            if (s_cdFailed || !openFrom(next, 1)) stop();
            return;
        }
        if (s_cd != RUNNING || s_cdAsked || frames() - s_cdLooked < 15) return;
        s_cdLooked = frames(), s_cdAsked = true;
        return Drive::cd.getPlaybackLocation(cdPosition);
    }
    if (s_draining) {
        if (Sound::finished() && !Stream::held()) stop();
        return;
    }
    if (Stream::failed()) {
        if (Stream::lidOpen()) return;              // the main program takes care of that
        note("Can't read this part of the disc");
        if (!openFrom(place(s_t->index) + 1, 1)) stop();
        return;
    }
    u32* out = Sound::room();
    if (!out) return;
    const int n = s_left ? s_t->type == Entry::MP3 ? decodeMp3(out) : s_t->type == Entry::FLAC ? decodeFlac(out) : decodeWav(out) : END;
    if (n > 0) {
        u32 drop = s_skip < u32(n) ? s_skip : n, keep = n - drop;
        if (drop) s_skip -= drop, memmove(out, out + drop, keep * 4);
        if (keep > s_left) keep = s_left;
        if (s_left != ~0u) s_left -= keep;
        Sound::push(keep);
    } else if (n == END && !Stream::held() && !openFrom(following(), 1)) Sound::finish(), s_draining = true;
}
