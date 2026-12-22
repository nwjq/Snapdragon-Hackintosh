// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "AcerUsbResume.h"
#include <stddef.h>

// The camera sits alone on its own USB 2.0 controller and costs about half a watt as long as its port is up, used or not.
// The system never asks for it, so suspend the port here once no transfer was started for a while, and resume it before
// anything that needs the device reaches the controller. Only with every endpoint but the default one stopped or gone
// (xHCI 4.15.1.1): suspended with its status endpoint running, the camera delivers no video after the resume. The system
// would keep that endpoint running for good, so hideStatus() takes it out of the descriptors.
// Timing per USB 2.0 7.1.7.6 and 7.1.7.7, the same as acer_usb::Resume.
namespace acer_usb {
// The status endpoint of a video control interface is optional (UVC 1.5, 3.8.1) and here it only reports a button the
// camera does not have. Renames it and its class descriptor to an unknown type, which readers skip. Lengths stay the same.
static inline bool hideStatus(uint8_t *config, size_t size)
{
    bool control = false, hidden = false;
    for (size_t at = 0; at + 2 <= size && config[at] >= 2 && at + config[at] <= size; at += config[at]) {
        uint8_t *const d = config + at;
        if (d[1] == 4 && d[0] >= 9) {
            control = d[5] == 0x0e && d[6] == 1 && d[4] == 1;
            if (control) d[4] = 0;
        } else if (control && ((d[1] == 5 && d[0] >= 7) || d[1] == 0x25)) {
            d[1] = 0xff;
            hidden = true;
        }
    }
    return hidden;
}

class IdlePort {
public:
    static constexpr uint64_t idleMs = 5000;
    enum State : uint32_t { Up, Entering, Down, Leaving };

    // Hardware access: uint32_t read(); void write(uint32_t); uint64_t now(); void wait(unsigned ms).
    // One slow periodic caller. quiet: no endpoint but the default one runs. True when it owns the port and nobody else may resume it.
    template<class Port>
    bool tick(Port &port, bool sleeping, bool enabled, bool quiet)
    {
        const uint32_t current = load(state);
        if (current != Up) {
            // Reset, unplugged or resumed by the device: hand the port back.
            if (current == Down && (!attached(port.read()) || linkState(port.read()) != 3u)) swap(Down, Up);
            return load(state) != Up;
        }
        const uint32_t status = port.read();
        const uint64_t seen = __atomic_load_n(&used, __ATOMIC_ACQUIRE);
        if (!enabled || sleeping || !quiet || !attached(status) || linkState(status) != 0u || !(status & 2u) ||
            port.now() - seen < idleMs || !swap(Up, Entering)) return false;
        if (__atomic_load_n(&used, __ATOMIC_SEQ_CST) != seen) { store(Up); return false; }
        port.write(keep(status) | 1u << 16 | 3u << 5);
        since = port.now();
        ++naps;
        store(Down);
        return true;
    }

    // Before a doorbell, a port change or a controller command. May wait for about 45 ms.
    template<class Port>
    void use(Port &port)
    {
        __atomic_store_n(&used, port.now(), __ATOMIC_SEQ_CST);
        for (;;) {
            const uint32_t current = load(state);
            if (current == Up) return;
            if (current == Down && swap(Down, Leaving)) break;
            port.wait(1);
        }
        const uint32_t status = port.read();
        if (attached(status) && linkState(status) == 3u) {
            while (port.now() - since < Resume::quietMs) port.wait(1);
            port.write(keep(status) | 1u << 16 | 15u << 5);
            port.wait(Resume::signalMs);
            port.write(keep(status) | 1u << 16);
            for (unsigned i = 0; i < 10 && linkState(port.read()) != 0u; ++i) port.wait(1);
            port.wait(Resume::recoverMs);
        }
        __atomic_store_n(&used, port.now(), __ATOMIC_SEQ_CST);
        store(Up);
    }

    uint32_t naps = 0;

private:
    static uint32_t keep(uint32_t status) { return status & 0x0e000200u; } // power and wake bits, no W1C bit
    static uint32_t load(const uint32_t &v) { return __atomic_load_n(&v, __ATOMIC_SEQ_CST); }
    void store(uint32_t v) { __atomic_store_n(&state, v, __ATOMIC_SEQ_CST); }
    bool swap(uint32_t from, uint32_t to)
    {
        return __atomic_compare_exchange_n(&state, &from, to, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    }
    uint32_t state = Up;
    uint64_t used = 0, since = 0;
};
} // namespace acer_usb
