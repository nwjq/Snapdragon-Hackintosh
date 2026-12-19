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
// The rate is unsigned. Respect either discharge flag before using its magnitude.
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
} // namespace acer_battery
