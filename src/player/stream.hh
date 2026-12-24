// The file being played, read ahead into 1.2 MB of memory. Also watches the lid, as it is the one who uses the drive.
#pragma once
extern "C" {
#include "rt.h"
}

namespace Stream {
void open(u32 lba, u32 size);
void close();
// Data at `pos` in one piece: `avail` bytes, at least 24 KB if that much was read already; null if none. Gives up everything
// before pos, and moves the read-ahead there if it was elsewhere.
const u8* get(u32 pos, u32& avail);
constexpr u32 SECTORS = 572;
u8* memory();           // those SECTORS * 2048 bytes, for other uses while no file is open
void poll();
void hold(bool on);     // true: finish what the drive is doing and leave it alone; false: carry on
bool held();
// Lend the drive out while there is enough music in memory: read `count` sectors to dst. False if it is still busy with the last request.
bool side(u32 lba, u32 count, void* dst);
int sideDone(bool& ok);     // how many arrived, which can be fewer even if nothing is wrong; -1: not finished yet
bool failed();          // the disc can't be read any more
bool lidOpen();         // is or was open since the last look
}  // namespace Stream
