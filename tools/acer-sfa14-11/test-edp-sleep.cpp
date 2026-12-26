// SPDX-License-Identifier: BSD-2-Clause-Patent
#define ACER_EDP_TEST
#include "AcerEdpSleep.h"
#include <cassert>
#include <cstring>

using namespace acer_edp;

struct PanelIo {
    uint32_t cmd = sendVideo, ctrl = 0x2000001, events = 0x2d, pwr = d0;
    unsigned waits = 0, changes = 0, d0tries = 0;
    bool noIdle = false, noAck = false, badLanes = false, different = false;
    unsigned dropWake = 0;
    // Panel supply. Without a known supply pin only the soft sleep is used.
    bool hasSupply = false, fed = true, noHpd = false;
    unsigned supplies = 0, failTrain = 0;
    uint64_t clock = 1000, cutTime = 0, onTime = 0;
    uint8_t regs[configBytes] = {0x14, 0x84, 0, 9, 9, 9, 9, 0x10, 1, 0, 1};
    const uint8_t firmware[configBytes] = {0x14, 0x84, 0, 9, 9, 9, 9, 0x10, 1, 0, 1};
    uint32_t lanes = 0x17777;

    uint64_t now() const { return clock; }
    bool supplied() const { return hasSupply && fed; }
    bool answers() const { return fed && !noHpd && clock - onTime >= 120; }
    // The early pulse seen on the real panel, before AUX works.
    bool present() const { return answers() || (fed && !noHpd && clock - onTime >= 19 && clock - onTime < 30); }
    void supply(bool on)
    {
        assert(hasSupply);
        ++supplies;
        if (on && !fed) { assert(clock - cutTime >= minOffMs); onTime = clock; }
        if (!on && fed) cutTime = clock;
        fed = on;
        if (!on) { memset(regs, 0, sizeof(regs)); lanes = 0; pwr = 0; }
    }
    bool get(uint32_t a, uint8_t *d, unsigned n)
    {
        assert(a == linkConfig && n == configBytes);
        memcpy(d, regs, n);
        return fed;
    }
    bool put(uint32_t a, const uint8_t *d, unsigned n)
    {
        assert(a >= linkConfig && a + n <= linkConfig + configBytes);
        if (!answers()) return false;
        memcpy(regs + (a - linkConfig), d, n);
        if (a != pattern || n != 5) return true;
        // The sink locks only to the pattern the source is really sending,
        // at the firmware's drive levels and link configuration.
        const bool same = !memcmp(regs, firmware, 2) && !memcmp(regs + 3, firmware + 3, 8);
        if (d[0] == 0x21) { assert(cmd == tps1); lanes = same && !failTrain ? 0x1111 : 0; if (failTrain) --failTrain; }
        else { assert(d[0] == 0x23 && cmd == tps3); if (lanes == 0x1111) lanes = trained; }
        return true;
    }

    uint32_t read(uint32_t r)
    {
        if (r == hw) return 0x10040001;
        if (r == ready && (cmd == tps1 || cmd == tps3)) return cmd << 3;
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
        clock += ms;
        if (cmd == pushIdle && !noIdle) events |= idleSent;
    }
    uint32_t dpcd(uint32_t r, unsigned count)
    {
        if (r == 0 && count == 4) return different ? 0xc1c41413 : 0xc1c41414;
        if (r == 0x100 && count == 2) return 0x8414;
        if (r == power && count == 1) return pwr;
        assert(r == laneStatus && count == 3);
        if (badLanes) return UINT32_MAX;
        return pwr == d0 ? 0x800000 | lanes : 0x800000;
    }
    bool setPower(uint8_t v)
    {
        ++changes;
        if (hasSupply && !answers()) return false;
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

    // Cut the supply, then restore the forgotten link by training it again.
    PanelIo cold;
    cold.hasSupply = true;
    Sleep c;
    for (unsigned n = 1; n <= 5; ++n) {
        assert(c.suspend(cold) && c.off && c.cut && !cold.fed && c.cuts == n);
        cold.clock += n == 1 ? 0 : 100000;
        assert(c.wake(cold) && !c.off && !c.cut && cold.fed && c.exits == n);
        assert(!memcmp(cold.regs, cold.firmware, configBytes) && cold.cmd == sendVideo);
        assert(cold.supplies == 2 * n && !c.errors && !c.retries && c.answerMs >= 120 && c.answerMs < 130);
        assert(c.wakeMs < (n == 1 ? 700 : 200));
    }
    // One failed training: a full power cycle, honouring the off time again.
    cold.failTrain = 1;
    assert(c.suspend(cold) && c.wake(cold) && c.retries == 1 && !c.errors);
    // No panel: give up after three cycles, stay retryable.
    assert(c.suspend(cold));
    cold.noHpd = true;
    assert(!c.wake(cold) && c.off && c.cut && c.errors == 1);
    cold.noHpd = false;
    assert(c.wake(cold) && !c.off);

    // Something records when the panel goes dark: the supply stays, and goes when the recording ends.
    PanelIo mic;
    mic.hasSupply = true;
    Sleep m;
    assert(!m.recording(mic, true) && m.suspend(mic) && m.off && !m.cut && mic.fed);
    assert(m.wake(mic) && !m.off && mic.fed && !mic.supplies);          // still recording: an ordinary wake, no training
    assert(m.suspend(mic) && !m.recording(mic, false) && m.cut && !mic.fed && m.cuts == 1);
    assert(m.wake(mic) && mic.fed && !m.cut && !memcmp(mic.regs, mic.firmware, configBytes));
    // A recording begins with the panel dark: power comes back after the off time, the link only at the next wake.
    assert(m.suspend(mic) && !mic.fed);
    assert(m.recording(mic, true) && mic.fed && m.off && m.cut && mic.clock - mic.cutTime >= minOffMs);
    assert(!m.recording(mic, true));                                    // asked again: nothing was off
    assert(!m.recording(mic, false) && !mic.fed && m.cut);
    assert(m.recording(mic, true));
    mic.clock += 5000;
    assert(m.wake(mic) && !m.off && !m.cut && mic.fed && m.answerMs <= 10); // the panel has long been up
    assert(!memcmp(mic.regs, mic.firmware, configBytes) && mic.cmd == sendVideo && !m.errors && !m.retries);
    assert(!m.recording(mic, false) && mic.fed);                        // the screen is on: nothing to switch
    assert(m.suspend(mic) && !mic.fed && m.wake(mic));
}
