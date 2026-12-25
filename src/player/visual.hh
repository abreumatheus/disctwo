// Moving pictures to the music, on the now playing screen.
#pragma once
#include "player.hh"

namespace Visual {
#ifdef LITE                  // no room for it on a memory card of 64 KiB
constexpr int COUNT = 1;
inline const char* name(int) { return ""; }
inline void poll(int, const char*, const char*, u32, u32) {}
inline void turn() {}
inline void stop() {}
inline void settle() {}
#else
constexpr int COUNT = 4;     // 0 is none: the cover
const char* name(int scene);
// Call all the time: draws the next picture if it is time and the music can wait. at, all: seconds
void poll(int scene, const char* line1, const char* line2, u32 at, u32 all);
void turn();                 // the same again: for while something else is waited for, such as the next song
void stop();                 // give the screen back
void settle();               // wait until the graphics chip is free for others
#endif
}  // namespace Visual
