// SPDX-License-Identifier: MIT
#pragma once
#include "X1ETypecDp.h"

namespace acer_dp {

// SFA14-11 has one Type-C retimer (DP0). DP2 is wired straight to the CS5263.
// Its four QMP lanes [3,2,1,0] use normal orientation. ACPI routes GPIO126 to GPU0.
struct Connectors : x1e_typec_dp::DpConnectors {
    static constexpr uint32_t hdmi = 2;
    static constexpr uint64_t hpdBase = 0x0f100000ULL + 126 * 0x1000;
    int lastSample = -1;

    void pan(uint32_t port, uint32_t word, bool restarting = false) {
        if (port == 0) update(port, word, restarting);
    }

    // Called under the same battery work-loop lock as PAN. Ignore transient HPD pulses.
    void sample(uint32_t io) {
        const int level = io == 0xffffffffu ? -1 : int(io & 1u);
        if (level >= 0 && level == lastSample)
            update(hdmi, x1e_typec_dp::packFixedDp(level != 0));
        lastSample = level;
    }

    int hpd() const {
        const auto port = info(hdmi);
        return port.valid ? int(port.hpd) : -1;
    }
};
}
