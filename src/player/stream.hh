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
// Another part of the file at `lba`, for someone who can wait: `avail` bytes at `pos`, in one piece; null if none are here yet. Call it until
// `end`; it is read while there is enough music in memory, in a part of that memory. Gives up everything before pos.
const u8* spare(u32 lba, u32 pos, u32 end, u32& avail);
void spareStop();           // no more of it
bool spareFailed();         // it can't be read
bool failed();          // the disc can't be read any more
bool lidOpen();         // is or was open since the last look
}  // namespace Stream
