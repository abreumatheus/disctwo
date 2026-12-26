#include "drive.hh"
#include "drive-unlock.hh"

#include <EASTL/atomic.h>

#include "app.hh"
#include "common/hardware/dma.h"
#include "psyqo/hardware/sbus.hh"
#include "psyqo/kernel.hh"
#include "psyqo/msf.hh"

namespace CD = psyqo::Hardware::CDRom;
using psyqo::btoi, psyqo::itob;

psyqo::CDRomDevice Drive::cd;
u8 Drive::reply[16];

namespace {
bool s_ok;
void finished(bool ok) { s_ok = ok; }

enum class ReadState : uint8_t { IDLE, SETLOC, SETMODE, READ, DATA, PAUSE, PAUSE_ACK };

// PSYQo's readSectors expects PlayStation-style (Mode 2) sectors. Computers burn Mode 1, whose data starts 8 bytes earlier. So
// ask the drive for whole sectors, look at each header, and transfer the data from where it really is. The header also
// holds the sector's address, which shows when one was missed.
class RawRead final : public psyqo::CDRomDevice::Action<ReadState> {
  public:
    RawRead() : Action("RawRead") {}
    volatile u32 m_done = 0;
    volatile bool m_cancel = false;
    void start(u32 lba, u32 count, void* dst, u32 patience, u8* ring, u32 size, bool slow) {
        registerMe(&Drive::cd);
        setCallback(finished);
        setState(ReadState::SETLOC);
        m_end = ring ? ring + size * 2048 : nullptr, m_size = size * 2048, m_patience = patience, m_slow = slow, m_lba = lba, m_count = count, m_dst = static_cast<u8*>(dst), m_done = 0, m_cancel = m_bad = m_waiting = false;
        eastl::atomic_signal_fence(eastl::memory_order_release);
        psyqo::MSF msf(lba + 150);
        CD::Command.send(CD::CDL::SETLOC, itob(msf.m), itob(msf.s), itob(msf.f));
    }

    // A real drive can go silent, for example while it looks for data on an audio CD. Stop it if nothing arrives for a long time.
    void watch() {
        if (!m_waiting) return;
        // Look at the clock last, or a sector that arrives in between seems to come from the future, and that looks like forever.
        const u32 since = m_since;
        if (frames() - since < m_patience) return;
        psyqo::Kernel::fastEnterCriticalSection();
        if (m_waiting) m_bad = true, pause();
        psyqo::Kernel::fastLeaveCriticalSection();
    }

  private:
    volatile bool m_waiting = false;
    volatile u32 m_since;
    u32 m_lba, m_count, m_patience;
    u8 *m_dst, *m_end;
    u32 m_size;
    bool m_bad, m_slow;
    bool dataReady(const psyqo::CDRomDevice::Response&) override {
        CD::Ctrl.throwAway();
        CD::DataRequest = 0;  // drops what is left of the previous sector
        CD::InterruptControl.throwAway();
        if (getState() != ReadState::DATA) return false;  // a sector that was already on its way when we paused
        m_since = frames();
        CD::DataRequest = 0x80;
        for (unsigned i = 0; i < 1000 && !(CD::Ctrl.access() & 0x40); i++);
        u8 h[4];
        for (auto& b : h) b = CD::Fifo;
        const u32 at = (btoi(h[0]) * 60 + btoi(h[1])) * 75 + btoi(h[2]) - 150, want = m_lba + m_done;
        if (at < want) return false;  // the head can start a little early
        if (at > want) {
            m_bad = true;
            return pause();
        }
        if (h[3] == 2) for (unsigned i = 0; i < 8; i++) CD::Fifo.throwAway();
        u8* to = m_dst + m_done * 2048;
        if (m_end && to >= m_end) to -= m_size;
        // Third-party: the transfer is that of PSYQo's cdrom-device-readsectors.cpp (MIT, Copyright (c) 2022 PCSX-Redux authors,
        // see vendor/LICENSE.nugget): faster bus timing while the CPU waits for it.
        psyqo::Hardware::SBus::Dev5Ctrl = 0x20943;
        psyqo::Hardware::SBus::ComCtrl = 0x1323;
        DMA_CTRL[DMA_CDROM].MADR = reinterpret_cast<uintptr_t>(to);
        DMA_CTRL[DMA_CDROM].BCR = 512 | 0x10000;
        psyqo::Kernel::dmaReleaseBarrier();
        DMA_CTRL[DMA_CDROM].CHCR = 0x11000000;
        while (DMA_CTRL[DMA_CDROM].CHCR & 0x01000000);
        psyqo::Hardware::SBus::ComCtrl = 0x132c;
        psyqo::Kernel::dmaAcquireBarrier();
        m_done = m_done + 1;
        return m_done == m_count || m_cancel ? pause() : false;
    }
    void error(const psyqo::CDRomDevice::Response&) override { m_waiting = false; }
    bool pause() {
        m_waiting = false;
        setState(ReadState::PAUSE);
        CD::Command.send(CD::CDL::PAUSE);
        return false;
    }
    bool complete(const psyqo::CDRomDevice::Response&) override {
        setSuccess(!m_bad);
        return true;
    }
    bool acknowledge(const psyqo::CDRomDevice::Response&) override {
        switch (getState()) {
            case ReadState::SETLOC:
                setState(ReadState::SETMODE);
                CD::Command.send(CD::CDL::SETMODE, m_slow ? 0x20 : 0xa0);  // single or double speed, whole sectors
                break;
            case ReadState::SETMODE:
                setState(ReadState::READ);
                CD::Command.send(CD::CDL::READN);
                break;
            case ReadState::READ:
                setState(ReadState::DATA);
                m_since = frames(), m_waiting = true;
                break;
            case ReadState::PAUSE:
                setState(ReadState::PAUSE_ACK);
                break;
            default:
                break;
        }
        return false;
    }
} s_read;

enum class CommandState : uint8_t { IDLE, SENT };
class Single final : public psyqo::CDRomDevice::Action<CommandState> {
  public:
    Single() : Action("Single") {}
    void start(CD::CDL cmd, const CD::CDRomCommandBuffer& args) {
        m_two = cmd == CD::CDL::GETID;
        registerMe(&Drive::cd);
        setCallback(finished);
        setState(CommandState::SENT);
        eastl::atomic_signal_fence(eastl::memory_order_release);
        CD::Command.send(cmd, args);
    }

  private:
    bool m_two;  // the answer comes after the acknowledgement
    void error(const psyqo::CDRomDevice::Response& r) override {
        for (unsigned i = 0; i < sizeof Drive::reply; i++) Drive::reply[i] = i < r.size() ? r[i] : 0;
    }
    bool acknowledge(const psyqo::CDRomDevice::Response& r) override { return m_two ? false : complete(r); }
    bool complete(const psyqo::CDRomDevice::Response& r) override {
        error(r);
        setSuccess(true);
        return true;
    }
} s_single;
}  // namespace

bool Drive::idle() { s_read.watch(); return cd.isIdle(); }
void Drive::read(u32 lba, u32 count, void* dst, u32 patience, u8* ring, u32 size, bool slow) { s_read.start(lba, count, dst, patience, ring, size, slow); }
u32 Drive::done() { return s_read.m_done; }
bool Drive::ok() { return s_ok; }
void Drive::cancel() { s_read.m_cancel = true; }
void Drive::command(CD::CDL cmd, int arg) {
    CD::CDRomCommandBuffer args;
    if (arg >= 0) args.set(uint8_t(arg));
    s_single.start(cmd, args);
}

void Drive::tryUnlock(void (*wait)()) {
    // Opening the lid and PSYQo's Init (0Ah) preserve the setting.
    static bool sent = false;
    if (sent) return;
    sent = requestUnlock(reply, [wait](u8 cmd, const char* params) {
        CD::CDRomCommandBuffer args;
        while (*params) {
            if (args.size == sizeof args.buffer) return false;
            args.buffer[args.size++] = *params++;
        }
        s_single.start(static_cast<CD::CDL>(cmd), args);
        wait();
        // A drive that rejects the command can leave its parameters queued.
        CD::Cause = 0x40;  // CLRPRM only, without acknowledging any interrupts
        return ok();
    });
}

void Drive::reset() { cd.reset(finished); }
