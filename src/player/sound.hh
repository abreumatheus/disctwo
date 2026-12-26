// Plays a stream of 16-bit stereo samples through the SPU: a queue in main RAM, then 2.5 seconds of sound RAM that eight
// voices play in a loop (see src/spu/out.h for how they add up to 16 bits).
#pragma once
extern "C" {
#include "gflac.h"
#include "out.h"
}

namespace Sound {
constexpr u32 BATCH = 4 * OUT_UNIT;          // samples per upload
constexpr u32 MAX_PUSH = GFLAC_MAX_BLOCK;    // most samples one push may add

void init();
void reset(u32 rate);        // stop and empty; the next sample pushed is number 0
void pause(bool on);
// Call often, at least once a second: keeps time, moves queued samples to the SPU, starts and stops the voices.
void poll();
u32* room();                 // where to write up to MAX_PUSH samples, or null while the queue is full
void push(u32 n);            // n samples were written there
void finish();               // nothing more is coming: play what is left, then stop
u32 pushed();                // samples pushed since reset
u32 played();                // samples heard since reset
bool running();              // something is being heard
bool finished();             // everything has been played
u32 ahead();                 // samples in sound RAM that are still to be heard, up to 2.5 seconds
u32 rate();
u32 underruns();             // how often the decoder was too late
constexpr u32 LOOK = 128;
void look(s16 (&out)[LOOK][2]);      // what is heard about now, left and right: sums of 4 samples of 8 bits each
void cdAudio(bool on);       // route the drive's own audio output to the speakers
}  // namespace Sound
