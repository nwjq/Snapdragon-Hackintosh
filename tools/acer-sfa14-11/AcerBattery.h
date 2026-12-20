// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace acer_battery {
struct Flow {
    bool external;
    bool discharging;
    bool charging;
    bool held;
};

// The SFA14-11 reports state 0/1 even while its USB-C supply charges the pack.
// Only a positive rate on the adapter can imply charging.
// The reported rate takes about a minute to settle after reaching the limit.
inline Flow flow(uint32_t battery, uint32_t power, uint32_t source, uint32_t rate,
                 int percent, uint32_t stop) {
    const bool external = source != 0 || (power & 1u);
    const bool discharging = (battery & 1u) || (power & 2u);
    const bool explicitCharge = (battery & 2u) || (power & 4u);
    const bool measured = source == 2 && (power & 1u) && rate > 0 && rate < 0x80000000u;
    const bool charging = !discharging && (explicitCharge || measured);
    const bool held = external && !charging && !discharging && rate == 0 &&
                      percent >= static_cast<int>(stop);
    return {external, discharging, charging, held};
}

// PMIC BAT_STATUS on the SFA14-11 uses two's complement when on battery.
// 0xffff8836 with powerUnit=0 and 11039 mV means -30666 mW, not "unknown".
inline uint32_t magnitude(uint32_t raw, bool draining)
{
    if (raw == 0xffffffffu) return 0;
    if (raw & 0x80000000u) {
        if (!draining) return 0;
        raw = 0u - raw;
    }
    return raw <= 150000u ? raw : 0;
}

inline int currentMa(uint32_t rate, uint32_t unit, uint32_t mv, bool draining)
{
    if (!unit && mv < 3000u) return 0;
    int ma = (int)(unit ? rate : rate * 1000u / mv);
    return draining ? -ma : ma;
}

// Use the same unit pair for both operands (mWh/mW or mAh/mA). Smooth
// the time estimate over about a minute, never the instantaneous reading.
struct Discharge {
    uint64_t last = 0;
    uint32_t mean = 0, span = 0;

    uint32_t sample(uint32_t capacity, uint32_t rate, uint64_t now)
    {
        if (!capacity || !rate) {
            *this = {};
            return 0;
        }
        if (!mean || now < last || now - last > 20) {
            span = 0;
            mean = rate;
            last = now;
            return 0;
        }
        const uint32_t dt = (uint32_t)(now - last);
        last = now;
        if (dt) {
            span = span + dt > 60u ? 60u : span + dt;
            mean = (mean * (span - dt) + rate * dt + span / 2) / span;
        }
        const uint64_t sec = 3600ULL * capacity / mean;
        return span >= 15 && sec <= 7 * 86400 ? (uint32_t)sec : 0;
    }
};
} // namespace acer_battery
