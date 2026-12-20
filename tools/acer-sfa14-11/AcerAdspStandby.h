// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "QcomGlink.h"

namespace acer_dsp {
// SFA14-11 advertises this service on both sides of the ADSP firmware
// handoff. Keep its channel on the existing, serialized battery GLINK.
struct PowerLimits {
    QcomGlinkChannel *channel = nullptr;
    uint8_t rx[128]{};
    unsigned entries = 0, exits = 0;
    int enterRc = 0, exitRc = 0;
    bool pending = false;

    void attach(QcomGlink &link)
    {
        // Only answer a remote OPEN. The state message has no reply.
        const QcomGlinkClient client = {
            nullptr, [](void *, QcomGlinkChannel *, const uint8_t *, uint32_t) {}
        };
        pending = false;
        channel = qcom_glink_channel(&link, "APPS_ADSP_PWR_LMTS_GLINK_PORT",
                                     sizeof(rx) / 2, 2, rx, &client, nullptr, 0);
    }

    bool notify(QcomGlink &link, bool enter, void (*delayUs)(uint32_t))
    {
        if (enter == pending) return false;
        int &rc = enter ? enterRc : exitRc;
        rc = QcomGlinkNotOpen;
        if (!channel || !channel->up) return true;
        // Modern Standby wire format on little-endian ARM64. One state,
        // followed by two reserved words. See the I04 protocol reference.
        const uint32_t words[6] = {24, 1, 1, enter ? 1u : 0u, 0, 0};
        // The first send can request a remote receive buffer. A missing
        // service must never hold up sleep. Retry a failed exit on power-on.
        for (unsigned attempt = 0; attempt < 41; ++attempt) {
            if (attempt) {
                delayUs(50);
                if (qcom_glink_poll(&link) < 0) { rc = QcomGlinkCorrupt; break; }
            }
            rc = qcom_glink_send(&link, channel, words, sizeof(words));
            if (rc != QcomGlinkAgain) break;
        }
        if (rc == QcomGlinkOk) {
            pending = enter;
            ++(enter ? entries : exits);
        }
        return true;
    }
};
}
