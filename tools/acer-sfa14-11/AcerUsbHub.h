// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "AcerUsbResume.h"

// The laptop has a USB hub chip of its own, with a USB 2.0 and a USB 3 side, for one Type-A socket and the fingerprint
// reader. As long as either side has a live link it costs about 0.8 W, used or not. The system believes that both root
// ports are suspended already, and the guardian keeps them up for the devices behind them, so nobody ever saves that.
// Park the whole chip here once nothing but the hub itself and an unused reader is left: the system pauses its devices,
// then both links go to U3. A device plugged in later makes the hub signal resume (USB 2.0 11.9, USB 3.2 10.8).
// Bus timing as in acer_usb::Resume.
namespace acer_usb {
class HubIdle {
public:
    static constexpr uint64_t idleMs = 10000, retryMs = 60000;
    static constexpr unsigned superSpeedMs = 100, resumeRetryMs = 250, resumeTries = 20;
    static constexpr unsigned failLimit = 3, sure = 5, laterMs = 2000, laterTries = 30;

    // Hub: uint32_t read(bool usb3); void write(bool usb3, uint32_t); uint64_t now(); void wait(unsigned ms);
    //      bool unused(); bool pause(bool on) asks the system to stop or restart all traffic to the chip.
    // One slow periodic caller that may block. Returns true while the ports belong to this class.
    template<class Hub>
    bool tick(Hub &hub, bool sleeping, bool enabled)
    {
        const uint32_t two = hub.read(false), three = hub.read(true);
        if (parked()) {
            if (sleeping) { slept = true; return true; }
            const bool still = linkState(two) == 3u && attached(two) && (!hasThree || (linkState(three) == 3u && attached(three)));
            if (enabled && still && !slept && !__atomic_load_n(&wanted, __ATOMIC_SEQ_CST)) return true;
            if (!still) ++calls;
            leave(hub);
            return false;
        }
        const uint64_t now = hub.now();
        if (resuming) { // devices the system has not taken back yet are of no use, so go on asking
            if (sleeping || now - since < laterMs) return false;
            since = now;
            resuming = hub.pause(false) ? 0u : resuming - 1u;
            return false;
        }
        const uint32_t ports = (two & 0x1ebu) * 31u + (three & 0x1ebu);
        if (ports != seen || sleeping || !enabled || __atomic_exchange_n(&wanted, 0u, __ATOMIC_SEQ_CST)) {
            seen = ports;
            since = now;
            clear = 0;
        }
        if (now - since < (fails ? retryMs : idleMs) || fails >= failLimit) return false;
        hasThree = attached(three);
        if (!attached(two) || linkState(two) || (hasThree && linkState(three)) || !hub.unused()) {
            since = now;
            clear = 0;
            return false;
        }
        if (++clear < sure) return false; // a device being reset is gone for a moment
        clear = 0;
        enter(hub, two, three);
        return parked();
    }

    // Any context. The next tick wakes the chip, the caller waits until asleep() is false.
    void want() { __atomic_store_n(&wanted, 1u, __ATOMIC_SEQ_CST); }
    // parked: nobody else may resume the ports. asleep: they are down for good, requests have to wait. The system's own
    // requests while it stops or restarts the devices come in between.
    bool parked() const { return __atomic_load_n(&down, __ATOMIC_SEQ_CST) != 0u; }
    bool asleep() const { return __atomic_load_n(&down, __ATOMIC_SEQ_CST) == 2u; }

    uint32_t naps = 0, calls = 0, fails = 0; // fails: in a row

private:
    static uint32_t link(uint32_t status, uint32_t state) { return (status & 0x0e000200u) | 1u << 16 | state << 5; }

    template<class Hub>
    void enter(Hub &hub, uint32_t two, uint32_t three)
    {
        __atomic_store_n(&down, 1u, __ATOMIC_SEQ_CST); // from here on the guardian leaves the ports alone
        bool ok = hub.pause(true);
        if (ok) {
            if (hasThree) hub.write(true, link(three, 3u));
            hub.write(false, link(two, 3u));
            for (unsigned i = 0; i < 20u; ++i) {
                hub.wait(1);
                ok = linkState(hub.read(false)) == 3u && (!hasThree || linkState(hub.read(true)) == 3u);
                if (ok) break;
            }
        }
        parkedAt = hub.now();
        if (ok) { ++naps; __atomic_store_n(&down, 2u, __ATOMIC_SEQ_CST); return; }
        ++fails;
        const uint32_t failed = fails;
        leave(hub);
        fails = failed;
    }

    template<class Hub>
    void leave(Hub &hub)
    {
        __atomic_store_n(&down, 1u, __ATOMIC_SEQ_CST);
        while (hub.now() - parkedAt < Resume::quietMs) hub.wait(1);
        const uint32_t two = hub.read(false);
        if (attached(two) && (linkState(two) == 3u || linkState(two) == 15u)) {
            if (linkState(two) == 3u) hub.write(false, link(two, 15u));
            hub.wait(Resume::signalMs);
            if (linkState(hub.read(false)) == 15u) hub.write(false, link(two, 0u));
        }
        if (hasThree) {
            const uint32_t three = hub.read(true);
            if (attached(three) && (linkState(three) == 3u || linkState(three) == 15u)) hub.write(true, link(three, 0u));
            for (unsigned i = 0; i < superSpeedMs && attached(hub.read(true)) && linkState(hub.read(true)); ++i) hub.wait(1);
        }
        hub.wait(Resume::recoverMs);
        slept = false;
        // Right after system sleep the controller has just been restarted and the devices are not back yet.
        bool ok = hub.pause(false);
        for (unsigned i = 0; !ok && i < resumeTries; ++i) {
            hub.wait(resumeRetryMs);
            ok = hub.pause(false);
        }
        fails = ok ? 0u : fails + 1u;
        resuming = ok ? 0u : laterTries;
        since = hub.now();
        __atomic_store_n(&wanted, 0u, __ATOMIC_SEQ_CST);
        __atomic_store_n(&down, 0u, __ATOMIC_SEQ_CST);
    }

    uint32_t down = 0, wanted = 0, seen = 0, clear = 0, resuming = 0;
    uint64_t since = 0, parkedAt = 0;
    bool hasThree = false, slept = false;
};
} // namespace acer_usb
