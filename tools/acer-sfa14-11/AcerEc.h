// SPDX-License-Identifier: MIT
#pragma once

#include "X1EYogaEC.h"

namespace acer_ec {
// SFA14-11 PEP0 modern standby methods 7/8 call I2C6.FF02 with 1/0.
// FC23 is a byte-data transaction on QUP0 SE5, independent of display sleep.
struct Standby {
    bool pending = false;
    unsigned entries = 0, exits = 0;
    int lastEnter = 0, lastExit = 0;

    // The caller holds the same lock as the EC fan reader. If submission
    // timed out, the EC may still have received it. Always pair it on wake.
    bool notify(bool enter, volatile uint8_t *base, void (*delayUs)(uint32_t), void (*sleepMs)(uint32_t))
    {
        if (enter == pending) return false;
        uint32_t irq = 0;
        int &rc = enter ? lastEnter : lastExit;
        for (unsigned attempt = 0; attempt < 5; ++attempt) {
            if (attempt) sleepMs(50);
            rc = x1e_yoga_ec::writeByte(base, 0x23, enter ? 1 : 0, false, delayUs, irq);
            if (enter && rc == -4) pending = true;
            if (rc == 0) {
                pending = enter;
                ++(enter ? entries : exits);
                break;
            }
            if (rc == -1 || rc == -2) break;
        }
        return true;
    }
};
}
