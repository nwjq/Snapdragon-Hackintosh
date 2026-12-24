// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

// The camera sits alone on its own USB 2.0 controller and costs about 0.2 W while it is awake, used or not. A device with a
// transfer pending is never idle, and the system reads the status endpoint for as long as the camera is there. It is optional
// (UVC 1.5, 3.8.1) and here only reports a button the camera does not have.
namespace acer_usb {
// Renames the endpoint and its class descriptor to an unknown type, which readers skip. Lengths stay the same.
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
} // namespace acer_usb
