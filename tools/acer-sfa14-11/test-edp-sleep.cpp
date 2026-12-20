// SPDX-License-Identifier: BSD-2-Clause-Patent
#define ACER_EDP_TEST
#include "AcerEdpSleep.h"
#include <cassert>

using namespace acer_edp;

struct PanelIo {
    uint32_t cmd = sendVideo, ctrl = 0x2000001, events = 0x2d, pwr = d0;
    unsigned waits = 0, changes = 0, d0tries = 0;
    bool noIdle = false, noAck = false, badLanes = false, different = false;
    unsigned dropWake = 0;

    uint32_t read(uint32_t r)
    {
        if (r == hw) return 0x10040001;
        if (r == ready) return cmd == sendVideo && pwr == d0;
        if (r == acer_edp::main) return ctrl;
        assert(r == intr);
        return events;
    }
    void write(uint32_t r, uint32_t v)
    {
        if (r == intr) {
            assert(v == 0x34); // ack IDLE only, retain both interrupt masks
            events &= ~idleSent;
        } else if (r == acer_edp::main) {
            assert((v & ~enable) == 0x2000000);
            if (!(v & enable)) assert(!cmd && (events & idleSent));
            ctrl = v;
        } else {
            assert(r == state);
            cmd = v;
        }
    }
    void pause(unsigned ms)
    {
        waits += ms;
        if (cmd == pushIdle && !noIdle) events |= idleSent;
    }
    uint32_t dpcd(uint32_t r, unsigned count)
    {
        if (r == 0 && count == 4) return different ? 0xc1c41413 : 0xc1c41414;
        if (r == 0x100 && count == 2) return 0x8414;
        if (r == power && count == 1) return pwr;
        assert(r == laneStatus && count == 3);
        if (badLanes) return UINT32_MAX;
        return pwr == d0 ? 0x817777 : 0x800000;
    }
    bool setPower(uint8_t v)
    {
        ++changes;
        if (v == d0 && ++d0tries <= dropWake) return false;
        pwr = v;
        return !(noAck && v == d3);
    }
};

int main()
{
    PanelIo io;
    Sleep panel;
    io.different = true;
    assert(!panel.suspend(io) && !io.changes);
    io.different = false;
    for (unsigned n = 1; n <= 5; ++n) {
        assert(panel.suspend(io) && panel.off && panel.suspend(io));
        assert(io.ctrl == 0x2000000 && io.pwr == d3 && panel.entries == n);
        assert(panel.wake(io) && !panel.off && panel.wake(io));
        assert(io.ctrl == 0x2000001 && io.pwr == d0 && panel.exits == n);
        assert(io.changes == 2*n && !panel.errors);
    }
    for (int mode = 0; mode < 2; ++mode) {
        PanelIo failed;
        failed.noIdle = !mode;
        failed.noAck = mode;
        Sleep s;
        assert(!s.suspend(failed) && !s.off && s.errors == 1);
        assert(failed.ctrl & enable);
        assert(failed.pwr == d0 && failed.cmd == sendVideo && failed.waits <= 35);
        assert(!s.suspend(failed) && failed.changes == 2);
    }
    PanelIo retry;
    retry.dropWake = 1;
    assert(panel.suspend(retry) && panel.wake(retry) && retry.d0tries == 2);
    retry.badLanes = true;
    assert(panel.suspend(retry) && !panel.wake(retry));
    assert(panel.errors == 1 && (retry.ctrl & enable) && retry.pwr == d0);
    retry.badLanes = false;
    assert(panel.wake(retry) && !panel.off);
}
