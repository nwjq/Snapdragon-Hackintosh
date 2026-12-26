// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace x1e_audio {

// The speaker amplifiers run on the SoundWire clock. When it is cut in the middle of a frame, the pair on that bus can lose
// it for good, and nothing reports that: writes go nowhere, and every read returns the same byte (0x21 on 2026-12-26).
// So announce the stop, and let the link come to rest before the clock goes. The order is the one of swrm_runtime_suspend
// and swrm_runtime_resume in Linux (drivers/soundwire/qcom.c).
// Bus has read(offset), write(offset, value), delay(us) and readReg(device, register, &value).

// The clock may be taken away once this returned. False: the link was still running after 5 ms.
template <class Bus>
bool stopSoundWire(Bus &bus)
{
    if (!(bus.read(0x5064u) & 1u))
        return true;                    // not running: the command would wait there and stop the next start
    for (unsigned i = 0; i < 100 && ((bus.read(0x5050u) >> 8) & 0x1fu); ++i)
        bus.delay(20);                  // commands still queued
    bus.write(0x5020u, 0x02ff0044u);    // to all devices: SCP_CTRL = ClockStopNow
    for (unsigned i = 0; i < 250 && (bus.read(0x5064u) & 1u); ++i)
        bus.delay(20);
    return !(bus.read(0x5064u) & 1u);
}

// The clock is back. The devices kept their numbers and registers. False: the link was not running after 5 ms.
template <class Bus>
bool startSoundWire(Bus &bus)
{
    bus.write(0x018u, 1u);              // this processor runs the link
    bus.write(0x5060u, 1u);             // clock start
    bus.write(0x5008u, 1u << 3);        // forget a bus clash seen on the way
    for (unsigned i = 0; i < 50; ++i) {
        bus.delay(100);
        if (bus.read(0x5064u) & 1u)
            return true;
    }
    return false;
}

// Do devices 1 and 2 answer, and are they still set up? Reads the sample interval and the slot of their first data port,
// which setSwrPortsForPlayback() writes. A device that fell off the bus and came back has zeros there. With no device to
// answer, both reads return the same byte, and no byte is right for both.
template <class Bus>
bool amplifiersAnswer(Bus &bus)
{
    if (!(bus.read(0x5064u) & 1u))
        return false;
    const uint16_t bank = (bus.read(0x104cu) & 1u) ? 0x10u : 0u;
    for (uint8_t dev = 1; dev <= 2; ++dev) {
        uint8_t interval = 0, slot = 0;
        if (!bus.readReg(dev, (uint16_t)(0x122u + bank), &interval) || interval != 7u ||
            !bus.readReg(dev, (uint16_t)(0x124u + bank), &slot) || slot != dev)
            return false;
    }
    return true;
}

}
