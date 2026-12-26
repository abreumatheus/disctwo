// Loads the cover of the track that is playing, while the music has the drive and the processor to spare.
#pragma once
#include "player.hh"

namespace Cover {
enum State { NONE, LOADING, READY };
#ifdef LITE                  // a player without covers, to fit a memory card of 64 KiB together with MP3
inline void show(const Track*) {}
inline void now(const Track&) {}
inline void poll() {}
inline bool busy() { return false; }
inline State state() { return NONE; }
inline u32 progress() { return 0; }
inline u32 light() { return 0; }
inline u32 look() { return 0; }
inline void size(u32&, u32&) {}
#else
void show(const Track* t);      // call all the time; null: nothing is playing
void now(const Track& t);       // before the music starts: a TIM is ready in no time
void poll();                    // the same: works for a few ms if the music can wait
bool busy();                    // it can wait now, and there is work: don't decode music
State state();
u32 progress();                 // LOADING: 0 to 100
u32 light();                    // READY: brightness, up to 128, as it fades in
u32 look();                     // changes when the cover should be drawn again
void size(u32& w, u32& h);
#endif
}  // namespace Cover
