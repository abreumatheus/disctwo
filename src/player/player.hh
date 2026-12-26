// Plays the entries of a folder one after the other: MP3, FLAC and WAV files and CD audio tracks.
#pragma once
#include "catalog.hh"

struct Track {
    char title[64], artist[64], album[64], format[40];
    Entry::Type type;
    u32 index;              // in Player::list
    u32 rate, seconds;      // seconds: length, 0 if unknown
    u32 start, base;        // Sound's sample number `start` is the track's sample number `base`
    u32 file, art, artSize; // sector of the file; where the cover is in it and its size in bytes, 0 if there is none
    u8 artKind;             // ART_JPEG, ART_PNG or ART_TIM
    bool artFront, artUnsync;       // marked as the front cover; has a 0 after each 255, which isn't part of it
    u32 artSum;             // ART_TIM: checksum, tells if the next song has the same one
};

namespace Player {
enum State { STOPPED, PLAYING, PAUSED };
extern List list;                       // the folder being played
enum Mode { ONCE, REPEAT_ONE, REPEAT_ALL, SHUFFLE };       // SHUFFLE goes on for ever, in a new order each time
Mode mode();
void nextMode();                        // what is playing goes on
State state();
const Track& now();                     // what is heard right now
u32 position();                         // seconds
void play(const List& l, int index);     // -1: whatever comes first
void stop();                            // leaves the drive idle
void pause();                           // pause or resume
void skip(int by);                      // +1 next, -1 back to the start or to the previous
void seek(int seconds);                 // relative
void poll();                            // call all the time
}  // namespace Player
