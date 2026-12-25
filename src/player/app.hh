// What the main program offers to the other parts.
#pragma once
extern "C" {
#include "rt.h"
}
#ifdef LITE
constexpr bool COVERS = false;
#else
constexpr bool COVERS = true;
#endif
void turn();                   // one round of housekeeping: call this in every loop that waits for something
u32 frames();                  // clock, 50 or 60 per second
void note(const char* text);   // show a message for a few seconds
constexpr int FONT_X = 960, FONT_Y = 256, COLOURS_Y = 504;      // the small font in video memory, and its colours below it
u32 screen();                  // the picture buffer that is on screen: 0 or 256
void picture(u32 y, const u16* pixels, u32 w);      // store a row of the cover in video memory; w is even
