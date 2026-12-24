#include "stream.hh"

#include <string.h>

#include "app.hh"
#include "drive.hh"

namespace {
constexpr u32 ENOUGH = 120, FEW = 40;               // the drive may do something else from 120 sectors ahead (2 s of FLAC) down to 40. Every change costs a seek.
using Stream::SECTORS;
constexpr u32 GUARD = 12, RING = SECTORS * 2048;
alignas(4) u8 s_mem[(GUARD + SECTORS) * 2048];
u8* const s_ring = s_mem + GUARD * 2048;            // sector n of the file goes to s_ring + n % SECTORS * 2048

u32 s_lba, s_size;                                  // size 0: no file
u32 s_from, s_have, s_want;                         // sectors [from, have) are in memory; the reader is at `want`
u32 s_guardFrom, s_guardTo;                         // part of the file that is repeated in front of the ring
u32 s_tries, s_lost;
u32 s_base, s_count;                                // the read in progress
enum { NONE, READ, STALE, STATUS, SIDE } s_job;     // STALE: a read whose data is no longer wanted
enum { FREE, WANTED, READING } s_side;              // the request of someone else
u32 s_sideLba, s_sideCount, s_sideGot;
void* s_sideTo;
bool s_sideOk, s_lend;
u32 s_sideAt;                                       // when it last worked for someone else
bool s_hold, s_filling, s_failed, s_lid = true;     // the lid: open until the drive says otherwise
u32 s_looked = -1000;

void seek(u32 sector) {
    if (s_job == READ) Drive::cancel(), s_job = STALE;
    if (s_job == SIDE) Drive::cancel();             // music first
    s_from = s_have = s_want = sector;
    s_filling = true;
}
u32 sectors() { return (s_size + 2047) / 2048; }

void readFailed() {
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
    if (s_side == WANTED) s_side = FREE, s_sideGot = 0, s_sideOk = true;     // it may be about another disc
    s_lba = lba, s_size = size, s_guardFrom = s_guardTo = s_tries = s_lost = 0, s_failed = false;
}
void Stream::close() { open(0, 0); }
u8* Stream::memory() { return s_ring; }
void Stream::hold(bool on) {
    s_hold = on;
    if (!on) s_looked = frames() - 1000;            // the lid may have been opened meanwhile
    if (on && (s_job == READ || s_job == SIDE)) Drive::cancel();
}
bool Stream::side(u32 lba, u32 count, void* dst) {
    if (s_side != FREE) return false;
    s_sideLba = lba, s_sideCount = count, s_sideTo = dst, s_side = WANTED;
    return true;
}
int Stream::sideDone(bool& ok) { return ok = s_sideOk, s_side == FREE ? int(s_sideGot) : -1; }
bool Stream::held() { return s_hold; }
bool Stream::failed() { return s_failed || s_lid; }
bool Stream::lidOpen() { return s_lid; }

void Stream::poll() {
    const bool idle = Drive::idle();
    if (s_job == READ) s_have = s_base + Drive::done();
    if (!s_filling || s_have - s_want >= ENOUGH) s_lend = COVERS;
    else if (s_have - s_want < FEW) s_lend = false;
    const bool lend = COVERS && s_side == WANTED && s_lend;
    if (!idle) {
        if (lend && s_job == READ) Drive::cancel();
        return;
    }
    if (s_job == READ) {
        if (!Drive::ok()) readFailed();
        else if (s_count) s_lost = 0;
    }
    if (COVERS && s_job == SIDE) {
        s_side = FREE, s_sideGot = Drive::done(), s_sideOk = Drive::ok(), s_sideAt = frames();
        if (!s_sideOk) s_looked = frames() - 1000;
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
    const u32 room = SECTORS - (s_have - s_want), left = sectors() - s_have;
    if (room >= SECTORS / 2) s_filling = true;
    if (!room || !left) s_filling = false;
    if (lend) {
        s_side = READING, s_job = SIDE;
        return Drive::read(s_sideLba, s_sideCount, s_sideTo, 120);      // give up early: the music has to go on
    }
    if (!s_filling || (COVERS && s_lend && frames() - s_sideAt < 30)) return;         // the next request may come soon
    s_count = SECTORS - s_have % SECTORS;
    if (s_count > room) s_count = room;
    if (s_count > left) s_count = left;
    s_base = s_have, s_job = READ;
    if (s_base + s_count > s_from + SECTORS) s_from = s_base + s_count - SECTORS;
    Drive::read(s_lba + s_base, s_count, s_ring + s_base % SECTORS * 2048);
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
