#include "sound.hh"

#include <string.h>

#include "common/hardware/counters.h"
#include "common/hardware/dma.h"
#include "common/hardware/spu.h"
#include "psyqo/kernel.hh"

namespace {
constexpr u32 SLOTS = 112, PLANE = SLOTS * OUT_PLANE, BASE = 0x1010;     // PSYQo keeps a silent sample at 0x1000
static_assert(BASE + 8 * PLANE <= 512 * 1024);
constexpr u32 START = 8;                                                 // batches to have ready before starting (0.18 s)

u32 s_queue[3 + OUT_UNIT + 3 + Sound::MAX_PUSH];                         // 3 samples of history, then s_have samples
u32 s_have, s_units, s_written, s_pushed;                                // s_written: samples in sound RAM
u32 s_staging[8 * OUT_PLANE / 4];
u32 s_rate, s_pitch, s_under;
bool s_running, s_paused, s_finish;
u32 s_played, s_cycles, s_fraction;                                      // position, and what is left over from converting time

// CPU cycles since the last call. The sound chip runs off the same clock: one sample at 44.1 kHz is 768 cycles, always.
// Timer 2 counts eighths of the clock but wraps every 15 ms; timer 1, which PSYQo has counting scanlines, tells how often.
u32 elapsed() {
    static u16 line, fine;
    const u16 l = COUNTERS[1].value, f = COUNTERS[2].value;
    u32 t = u16(f - fine), coarse = u16(l - line) * 269;
    while (t + 32768 < coarse) t += 65536;
    line = l, fine = f;
    return t * 8;
}
void clock() {
    const u32 e = elapsed();
    if (!s_running) return;
    s_cycles += e;
    const u32 n = s_cycles / 768;
    s_cycles -= n * 768;
    s_fraction += n * s_pitch;
    s_played += s_fraction >> 12;
    s_fraction &= 4095;
    if (s_played > s_written) s_played = s_written;
}

// One voice's share of a batch. Third-party: follows PSYQo's spu.cpp (MIT, Copyright (c) 2024 PCSX-Redux authors, see vendor/LICENSE.nugget).
void upload(u32 to, const u32* from) {
    psyqo::Kernel::fastEnterCriticalSection();                           // the CD handler changes bus timings that this depends on
    SPU_CTRL = SPU_CTRL & ~0x30;
    while (SPU_STATUS & 0x30);
    SPU_RAM_DTA = to / 8;
    SPU_CTRL = SPU_CTRL | 0x20;
    while ((SPU_STATUS & 0x30) != 0x20);
    DMA_CTRL[DMA_SPU].MADR = reinterpret_cast<uintptr_t>(from);
    DMA_CTRL[DMA_SPU].BCR = 16 | (OUT_PLANE / 64) << 16;
    psyqo::Kernel::dmaReleaseBarrier();
    DMA_CTRL[DMA_SPU].CHCR = 0x01000201;
    while (DMA_CTRL[DMA_SPU].CHCR & 0x01000000);
    // The last 64 bytes are still in the SPU's buffer. Status bit 7 rises when they are written (found by PSYQo's authors);
    // some emulators never set it, so give up after more time than it can take.
    for (unsigned i = 0; i < 64 && !(SPU_STATUS & 0x80); i++);
    psyqo::Kernel::fastLeaveCriticalSection();
}

// n bytes, a multiple of 64, from sound RAM. The bus timing is what Sony's library uses to read; the usual one loses data.
void download(u32 from, void* to, u32 n) {
    auto& delay = *reinterpret_cast<volatile u32*>(0x1f801014);
    psyqo::Kernel::fastEnterCriticalSection();
    SPU_CTRL = SPU_CTRL & ~0x30;
    for (unsigned i = 0; i < 4096 && (SPU_STATUS & 0x30); i++);
    SPU_RAM_DTA = from / 8;
    SPU_CTRL = SPU_CTRL | 0x30;
    for (unsigned i = 0; i < 4096 && (SPU_STATUS & 0x30) != 0x30; i++);
    const u32 before = delay;
    delay = (before & 0xf0ffffff) | 0x02000000;
    DMA_CTRL[DMA_SPU].MADR = reinterpret_cast<uintptr_t>(to);
    DMA_CTRL[DMA_SPU].BCR = 16 | (n / 64) << 16;
    psyqo::Kernel::dmaReleaseBarrier();
    DMA_CTRL[DMA_SPU].CHCR = 0x01000200;
    while (DMA_CTRL[DMA_SPU].CHCR & 0x01000000);
    delay = before;
    SPU_CTRL = SPU_CTRL & ~0x30;
    psyqo::Kernel::fastLeaveCriticalSection();
}

u32 freeSlots() { return SLOTS - 1 - (s_written / Sound::BATCH - s_played / Sound::BATCH); }

void convert() {
    u32 at = 0;
    while (s_have - at >= OUT_UNIT + 3 && (s_units || freeSlots())) {
        out_convert(s_queue + 3 + at, s_staging + s_units * (OUT_PLANE / 16));
        at += OUT_UNIT;
        if (++s_units < 4) continue;
        s_units = 0;
        const u32 slot = s_written / Sound::BATCH % SLOTS;
        for (u32 v = 0; v < 8; v++) {
            u16* plane = reinterpret_cast<u16*>(s_staging) + v * (OUT_PLANE / 2);
            if (slot == 0) plane[0] = 0x0400;                            // loop start
            if (slot == SLOTS - 1) plane[OUT_PLANE / 2 - 8] = 0x0300;    // loop end: go back to the start
            upload(BASE + v * PLANE + slot * OUT_PLANE, s_staging + v * (OUT_PLANE / 4));
        }
        s_written += Sound::BATCH;
    }
    if (at) memmove(s_queue, s_queue + at, (3 + (s_have -= at)) * 4);
}

void stopVoices() {
    SPU_KEY_OFF_LOW = 0xffff;                                            // fades out within 3 ms
    s_running = false;
    if (!s_finish || s_played < s_pushed) s_played -= s_played % 28;     // voices can only start at a block
    s_cycles = s_fraction = 0;
}
void startVoices() {
    // Volume registers hold half the volume. +1.0 does not fit but -1.0 does, so voices and main volume both invert.
    // Voices 8-15 play the same data as 0-7 at half the volume: 1.5 times the level (+3.5 dB), so that OUT_GAIN can leave
    // more room for treble peaks. A voice alone can't go above 1.0.
    static const u16 volume[8] = {0x7ffc, 0x7fc0, 0x7c00, 0x4000, 0x7ffe, 0x7fe0, 0x7e00, 0x6000};
    const u32 at = s_played / 28 % (SLOTS * 36) * 16;
    for (u32 i = 0; i < 16; i++) {
        auto& voice = SPU_VOICES[i];
        const u32 v = i % 8, level = volume[i / 8 * 4 + v % 4];
        voice.volumeLeft = v < 4 ? level : 0;
        voice.volumeRight = v < 4 ? 0 : level;
        voice.sampleRate = s_pitch;
        voice.sampleStartAddr = (BASE + v * PLANE + at) / 8;
        voice.adsrLo = 6 << 10 | 0xf;                                    // fade in within 3 ms, then stay at full level
        voice.adsrHi = 6;
        voice.sampleRepeatAddr = (BASE + v * PLANE) / 8;
    }
    elapsed();
    SPU_KEY_ON_LOW = 0xffff;                                             // one write, so all of them start on the same sample
    for (u32 i = 0; i < 16; i++) SPU_VOICES[i].sampleRepeatAddr = (BASE + i % 8 * PLANE) / 8;
    s_running = true;
}
}  // namespace

void Sound::init() {
    COUNTERS[2].mode = 0x200;
    SPU_VOL_MAIN_LEFT = SPU_VOL_MAIN_RIGHT = 0x4000;                     // -1.0, see startVoices
    DPCR = DPCR | 0x80000;
    reset(44100);
}
void Sound::reset(u32 rate) {
    if (s_running) stopVoices();
    s_have = s_units = s_written = s_pushed = s_played = 0;
    s_paused = s_finish = false;
    s_rate = rate;
    s_pitch = (rate * 4096 + 22050) / 44100;
    memset(s_queue, 0, 12);
}
void Sound::pause(bool on) {
    clock();
    if (on && s_running) stopVoices();
    s_paused = on;
}
void Sound::poll() {
    clock();
    // Too late: the voices are playing old data by now. See that before new data hides it.
    if (s_running && s_played == s_written && s_played < s_pushed) stopVoices(), s_under++;
    convert();
    const u32 ready = s_written - s_played;
    if (s_running) {
        if (ready >= BATCH) return;
        if (s_finish) { if (s_played >= s_pushed) stopVoices(), s_paused = true; return; }
        stopVoices();
        s_under++;
    } else if (!s_paused && (ready >= START * BATCH || (s_finish && ready))) startVoices();
}
u32* Sound::room() { return s_have < OUT_UNIT + 3 && !s_finish ? s_queue + 3 + s_have : nullptr; }
void Sound::push(u32 n) { s_have += n, s_pushed += n; }
void Sound::finish() {
    if (s_finish) return;
    // Fill up the last batch, plus one of silence, so that voices never run into old data.
    const u32 n = 2 * BATCH - (s_units * OUT_UNIT + s_have) % BATCH + 3;
    memset(s_queue + 3 + s_have, 0, n * 4);
    s_have += n, s_finish = true;
}
u32 Sound::pushed() { return s_pushed; }
u32 Sound::played() { return s_played < s_pushed ? s_played : s_pushed; }
bool Sound::running() { return s_running; }
bool Sound::finished() { return s_finish && !s_running && s_have < OUT_UNIT + 3 && s_played >= s_pushed; }
u32 Sound::ahead() { return s_written - s_played; }
u32 Sound::rate() { return s_rate; }
u32 Sound::underruns() { return s_under; }
void Sound::look(s16 (&out)[LOOK][2]) {
    static u32 raw[2][256];
    memset(out, 0, sizeof out);
    if (SPU_CTRL & 1) {                                                  // the chip keeps the latest 512 samples of a CD
        for (u32 ch = 0; ch < 2; ch++) {
            download(ch * 0x400, raw[0], 1024);
            const s16* p = reinterpret_cast<s16*>(raw[0]);
            for (auto& o : out) o[ch] = (p[0] + p[1] + p[2] + p[3]) >> 8, p += 4;
        }
    } else if (s_running) {                                              // the two upper digits of what the voices are playing, see startVoices
        constexpr u32 BLOCKS = 20;
        static s8 sums[256];                                             // of the two digits in a byte
        if (!sums[1]) for (int i = 0; i < 256; i++) sums[i] = (s8(i) >> 4) + (s8(i << 4) >> 4);
        u32 at = s_played / 28 % (SLOTS * 36);
        if (at > SLOTS * 36 - BLOCKS) at = SLOTS * 36 - BLOCKS;
        for (u32 ch = 0; ch < 2; ch++) {
            for (u32 v = 0; v < 2; v++) download(BASE + (ch * 4 + 2 + v) * PLANE + at * 16, raw[v], BLOCKS * 16);
            const u8 *low = reinterpret_cast<u8*>(raw[0]), *high = reinterpret_cast<u8*>(raw[1]);
            u32 b = 0;
            for (auto& o : out) {
                if (!(b & 15)) b += 2;                                   // a block's header
                o[ch] = (sums[high[b]] + sums[high[b + 1]]) * 16 + sums[low[b]] + sums[low[b + 1]];
                b += 2;
            }
        }
    }
}
void Sound::cdAudio(bool on) {
    SPU_VOL_CD_LEFT = SPU_VOL_CD_RIGHT = on ? 0x8000 : 0;                // -1.0 again
    SPU_CTRL = on ? SPU_CTRL | 1 : SPU_CTRL & ~1;
}
