// SPDX-License-Identifier: MIT
#pragma once
#include "X1ETypecDp.h"

namespace acer_dp {
constexpr uint32_t cursorSpace = (1600u << 16) | 2560u;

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

// Mirror the active 16:10 viewport, not the full 3600x2250 allocation.
// Both mixers consume equal halves and paint the margins using the black border.
constexpr uint32_t fit(uint32_t w, uint32_t h) {
    return ((w == 1920 && (h == 1080 || h == 1200)) ||
            (w == 2560 && (h == 1440 || h == 1600))) ? h * 8 / 5 : 0;
}

inline void resizeMirror(volatile uint32_t *mdp, uint32_t options, uint32_t w, uint32_t h) {
    using namespace x1e_typec_dp;
    if ((options & 0x7fffffffu) != (kDesktopOptions | kMirOptDualFetch)) return;
    const uint32_t mixer = mdp[(kMdpLm2 + kLmOutSize) / 4u];
    const uint32_t width = (mixer & 0xffffu) * 2u;
    const uint32_t height = mixer >> 16;
    const uint32_t fitted = fit(width, height);
    if (!fitted) return;
    for (unsigned i = 0; i < 2; ++i)
        dpuMirrorRect(mdp, i ? kMdpVig3 : kMdpVig2, (h << 16) | (w / 2u), (h << 16) | w,
                      i * (w / 2u), (height << 16) | (fitted / 2u), (width - fitted) / 2u + i * (fitted / 2u));
    dpuMirrorSyncFetch(mdp, options);
}
}
