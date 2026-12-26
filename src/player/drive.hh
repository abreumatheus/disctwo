// The CD drive: raw sector reads that work on any data disc, plus single commands. Audio playback is PSYQo's own.
#pragma once
#include "psyqo/cdrom-device.hh"
#include "psyqo/hardware/cdrom.hh"
extern "C" {
#include "rt.h"
}

namespace Drive {
extern psyqo::CDRomDevice cd;
bool idle();
// Start reading `count` sectors to dst. They arrive one by one: done() says how many are there already.
// Fails when nothing arrives for `patience` frames. With `ring`, sectors that don't fit into its `size` sectors go to its start.
// slow: at single speed, 75 sectors per second, which a weak laser or a bad burn may need.
void read(u32 lba, u32 count, void* dst, u32 patience = 480, u8* ring = nullptr, u32 size = 0, bool slow = false);
u32 done();
bool ok();       // did the last finished command or read succeed?
void cancel();   // stop reading after the current sector
// Send a command with a single answer; the answer is in reply once the drive is idle again.
extern u8 reply[16];
void command(psyqo::Hardware::CDRom::CDL cmd, int arg = -1);
// Request data CD-R access while the stream is on hold and the drive is idle.
void tryUnlock(void (*wait)());
void reset();
}  // namespace Drive
