#include "stream.hh"

#include <string.h>

#include "app.hh"
#include "drive.hh"
#include "sound.hh"

namespace {
// The drive may do something else until only FEW sectors are ahead, counting the sound that is decoded already: 1.2 s of FLAC. It starts
// at ENOUGH or more, depending on how much there is to read, as every change costs a seek. Meanwhile only MUSIC sectors are read ahead: every sector takes processor time.
constexpr u32 FEW = 75, ENOUGH = 100, MUSIC = 160;
using Stream::SECTORS;
constexpr u32 GUARD = 12, RING = SECTORS * 2048;
alignas(4) u8 s_mem[(GUARD + SECTORS) * 2048];
u8* const s_ring = s_mem + GUARD * 2048;            // sector n of the file goes to s_ring + n % SECTORS * 2048

u32 s_lba, s_size;                                  // size 0: no file
u32 s_from, s_have, s_want;                         // sectors [from, have) are in memory; the reader is at `want`
u32 s_guardFrom, s_guardTo;                         // part of the file that is repeated in front of the ring
u32 s_tries, s_lost;
u32 s_base, s_count;                                // the read in progress
enum { NONE, READ, STALE, STATUS, SIDE } s_job;     // STALE: a read whose data is no longer wanted. SIDE: for spare()
// spare(): sectors [sideFrom, sideHave) of the file are here, more are wanted up to sideEnd (0: none). In the ring they are where sector
// n + sideShift would go: as far ahead of the music as possible. So the music has to stop at sideFrom + sideShift for now.
u32 s_sideFrom, s_sideHave, s_sideEnd, s_sideShift, s_sideBase, s_sideTries;
bool s_lend, s_spare;                               // spare: someone is calling spare()
u32 s_trouble;                                      // failures since a read went well. One can be chance; from the second on, try single speed.
                                                    // Not sooner: that is too slow for a WAV.
bool s_hold, s_filling, s_failed, s_lid = true;     // the lid: open until the drive says otherwise
u32 s_looked = -1000;

void seek(u32 sector) {
    if (s_job == READ) Drive::cancel(), s_job = STALE;
    if (s_job == SIDE) Drive::cancel(), s_job = STALE;                      // music first
    s_sideHave = s_sideFrom;                        // sectors now go elsewhere in the ring
    s_from = s_have = s_want = sector;
    s_filling = true;
}
u32 sectors() { return (s_size + 2047) / 2048; }

void readFailed() {
    s_trouble++;
    if (Drive::done()) s_tries = 0;                 // got further than last time
    else if (++s_tries == 4) {                      // a scratch: play silence or a glitch there, but go on
        memset(s_ring + s_have++ % SECTORS * 2048, 0, 2048);
        s_tries = 3;                                // if the next sector is bad as well, don't wait as long
        if (++s_lost == 5) s_failed = true;
    }
    s_looked = frames() - 1000;                     // was it the lid?
}
}  // namespace

void Stream::open(u32 lba, u32 size) {
    seek(0);
    spareStop();
    s_lba = lba, s_size = size, s_guardFrom = s_guardTo = s_tries = s_lost = 0, s_failed = false;
}
void Stream::close() { open(0, 0); }
u8* Stream::memory() { return s_ring; }
void Stream::hold(bool on) {
    s_hold = on;
    if (!on) s_looked = frames() - 1000;            // the lid may have been opened meanwhile
    if (on && (s_job == READ || s_job == SIDE)) Drive::cancel();
}
void Stream::spareStop() {
    if (s_job == SIDE) Drive::cancel(), s_job = STALE;
    s_sideFrom = s_sideHave = s_sideEnd = s_sideTries = 0, s_spare = false;
}
bool Stream::spareFailed() { return s_sideTries >= 4; }
const u8* Stream::spare(u32 lba, u32 pos, u32 end, u32& avail) {
    avail = 0;
    if (lba != s_lba || pos >= end || end > s_size) return nullptr;
    const u32 sector = pos / 2048;
    u32 have = s_have, shift = 0;
    if (sector < s_from || sector >= s_have) {      // or else it was read on the way to the music
        if (!s_sideEnd || sector < s_sideFrom || sector > s_sideHave) spareStop(), s_sideHave = sector;
        s_sideFrom = sector, s_sideEnd = (end + 2047) / 2048;
        have = s_sideHave, shift = s_sideShift;
    }
    s_spare = true;
    if (sector >= have) return nullptr;
    const u32 at = (sector + shift) % SECTORS * 2048 + pos % 2048, here = (have < (end + 2047) / 2048 ? have * 2048 : end) - pos;
    avail = here < RING - at ? here : RING - at;
    return s_ring + at;
}
bool Stream::held() { return s_hold; }
bool Stream::failed() { return s_failed || s_lid; }
bool Stream::lidOpen() { return s_lid; }

void Stream::poll() {
    const bool idle = Drive::idle();
    if (s_job == READ) s_have = s_base + Drive::done();
    if (COVERS && s_job == SIDE) s_sideHave = s_sideBase + Drive::done();
    // Something for spare() to read, and a place for it?
    const u32 more = COVERS && s_sideEnd > s_sideHave && !spareFailed() ? s_sideEnd - s_sideHave : 0;
    const bool here = s_sideHave > s_sideFrom || s_job == SIDE;
    const int behind = s_want + SECTORS - (s_sideHave + s_sideShift);           // negative after a jump back within the memory
    const u32 fits = !here ? SECTORS - MUSIC : behind > 0 ? behind : 0;
    const u32 safe = s_have - s_want + Sound::ahead() / (Sound::rate() / 60), visit = more * 2 / 5;
    if (!s_filling || safe >= ENOUGH + (visit < 45 ? visit : 45)) s_lend = true;
    else if (safe < FEW) s_lend = false;
    if (s_job == SIDE && !s_lend) Drive::cancel();
    const bool lend = more && s_lend && fits >= (more < 16 ? more : 16);
    if (!idle) {
        if (lend && s_job == READ) Drive::cancel();
        return;
    }
    if (s_job == READ) {
        if (!Drive::ok()) readFailed();
        else if (s_count) {
            s_lost = 0;
            if (Drive::done() == s_count) s_trouble = 0;
        }
    }
    if (COVERS && s_job == SIDE) {
        if (Drive::done()) s_sideTries = 0;
        if (!Drive::ok()) s_sideTries++, s_looked = frames() - 1000;
    }
    if (s_job == STATUS) s_lid = !Drive::ok() || (Drive::reply[0] & 0x10);
    s_job = NONE;
    if (s_hold) return;
    if (frames() - s_looked > 45) {
        s_looked = frames(), s_job = STATUS;
        return Drive::command(psyqo::Hardware::CDRom::CDL::NOP);
    }
    if (!s_size || failed()) return;
    // Fill up, then rest until half of it is used: fewer seeks, and quieter.
    const u32 most = here ? s_sideFrom + s_sideShift - s_want : s_spare ? MUSIC : SECTORS, ahead = s_have - s_want;
    const u32 room = ahead < most ? most - ahead : 0, left = sectors() - s_have;
    if (ahead <= most / 2) s_filling = true;
    if (!room || !left) s_filling = false;
    if (lend) {
        const u32 count = more < fits ? more : fits;
        if (!here) {                                // at the far end, giving up music that would take long to get there
            if (ahead > MUSIC) s_have = s_want + MUSIC;
            s_sideShift = s_want + SECTORS - count - s_sideHave;
        }
        const u32 to = s_sideHave + s_sideShift;
        if (s_from + SECTORS < to + count) s_from = to + count - SECTORS;
        s_sideBase = s_sideHave, s_job = SIDE;
        return Drive::read(s_lba + s_sideBase, count, s_ring + to % SECTORS * 2048, 120, s_ring, SECTORS);      // give up early: the music has to go on
    }
    if (!s_filling || !room) return;
    s_count = SECTORS - s_have % SECTORS;
    if (s_count > room) s_count = room;
    if (s_count > left) s_count = left;
    s_base = s_have, s_job = READ;
    if (s_base + s_count > s_from + SECTORS) s_from = s_base + s_count - SECTORS;
    // A drive that has lost its way can stay silent for good: ask again after 3 s, then wait longer each time.
    Drive::read(s_lba + s_base, s_count, s_ring + s_base % SECTORS * 2048, 180 + 120 * s_tries, nullptr, 0, s_trouble > 1);
}

const u8* Stream::get(u32 pos, u32& avail) {
    avail = 0;
    const u32 sector = pos / 2048;
    if (pos >= s_size) return nullptr;
    if (sector < s_from || sector > s_have + 60) seek(sector);      // reading 60 sectors takes as long as a seek
    s_want = sector < s_have ? sector : s_have;
    const u32 end = s_have * 2048 < s_size ? s_have * 2048 : s_size;
    if (pos >= end) return nullptr;
    avail = end - pos;
    const u32 at = pos % RING, tail = RING - at;
    if (avail <= tail) return s_ring + at;
    if (tail > GUARD * 2048) return avail = tail, s_ring + at;
    if (pos < s_guardFrom || pos >= s_guardTo) {                    // near the end of the ring: repeat that part before its start
        memcpy(s_ring - tail, s_ring + at, tail);
        s_guardFrom = pos, s_guardTo = pos + tail;
    }
    return s_ring - tail;
}
