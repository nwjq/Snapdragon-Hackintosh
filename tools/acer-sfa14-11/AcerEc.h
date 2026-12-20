// SPDX-License-Identifier: MIT
#pragma once

#include "X1EYogaEC.h"
#include "X1EPowerPolicy.h"

namespace acer_ec {
// SFA14-11 DSDT FECI maps the power preference and supply to FC24.
// Only select built-in profiles for fan 1. The EC owns all trip points.
inline int readProfile(volatile uint8_t *base, void (*delayUs)(uint32_t))
{
    using namespace x1e_yoga_ec;
    const auto reply = readFan(base, delayUs, FanQuery::profile);
    if (reply.rc) return reply.rc;
    const unsigned id = reply.reply[0] & 15u;
    return reply.reply[0] <= 0x17 && id >= 1 && id <= 7 ? (int)id : -7;
}

inline int requestProfile(volatile uint8_t *base, void (*delayUs)(uint32_t), unsigned id)
{
    if (id < 1 || id > 7) return -7;
    uint32_t irq = 0;
    return x1e_yoga_ec::writeByte(base, 0x24, (uint8_t)(0x10 | id), false, delayUs, irq);
}

// The EC can forget FC24 across standby. Recheck on wake, mode or supply
// changes, never on every battery update. Confirm writes on the next poll.
struct Cooling {
    unsigned target = 0;
    int actual = 0;
    unsigned attempts = 0;

    static unsigned profile(unsigned mode, bool ac)
    {
        if (mode == x1e_power::saver) return 1;
        if (mode == x1e_power::normal) return ac ? 2 : 3;
        return ac ? 6 : 7;
    }

    bool needed(unsigned id) const
    {
        return target != id || (actual != (int)id && attempts < 4);
    }

    void update(unsigned id, volatile uint8_t *base, void (*delayUs)(uint32_t))
    {
        if (!needed(id)) return;
        if (target != id) {
            target = id;
            attempts = 0;
        }
        ++attempts;
        actual = readProfile(base, delayUs);
        if (actual > 0 && actual != (int)id && attempts < 4)
            (void)requestProfile(base, delayUs, id);
    }
};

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
