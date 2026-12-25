// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// USB-C socket 0 has a PS8830 retimer for its SuperSpeed and DisplayPort
// lanes. The firmware leaves it running, which costs about 0.35 W with
// nothing but a charger in the socket. Its supplies and reset are PMIC GPIOs
// (board device tree: PM8550 GPIO10/11, PM8550VE_9 GPIO8, PMC8380_5 GPIO8).
// USB 2, charging and the PD controller do not depend on it.
namespace acer_retimer {
// SPMI slave << 8 | peripheral. Output level is bit 7 of register 0x44.
constexpr uint16_t reset = 0x191, v33 = 0x192, v18 = 0x98f, v115 = 0x58f;
constexpr uint16_t pins[] = {reset, v33, v18, v115};
constexpr uint32_t railMs = 5, bootMs = 60, dischargeMs = 20;

struct Power {
    bool off = false, bad = false;
    unsigned offs = 0, ons = 0, retries = 0;

    template<class IO> bool rails(IO &io, bool on)
    {
        if (!on) {
            bool ok = io.set(reset, false);
            ok = io.set(v18, false) && ok;
            ok = io.set(v115, false) && ok;
            return io.set(v33, false) && ok;
        }
        bool ok = io.set(v33, true);
        io.pause(railMs);
        ok = io.set(v115, true) && ok;
        ok = io.set(v18, true) && ok;
        io.pause(railMs);
        ok = io.set(reset, true) && ok;
        io.pause(bootMs);
        return ok;
    }

    template<class IO> bool set(IO &io, bool on)
    {
        if (bad) return false;
        if (off == !on) return true;
        if (!on) {
            // Only cut what the firmware left running.
            for (auto pin : pins)
                if (!io.high(pin)) { bad = true; return false; }
            off = true;
            if (rails(io, false)) { ++offs; return true; }
        }
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            if (attempt) {
                ++retries;
                (void)rails(io, false);
                io.pause(dischargeMs);
            }
            if (rails(io, true) && io.configure()) {
                off = false;
                ++ons;
                return true;
            }
        }
        // Leave the supplies on and never touch them again.
        off = false;
        bad = true;
        return false;
    }
};

#ifndef ACER_RETIMER_TEST
static Power gPower;
static IOLock *gLock;
static uint16_t gApid[sizeof(pins) / sizeof(pins[0])];

struct IO {
    static unsigned apid(uint16_t pin)
    {
        for (unsigned i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i)
            if (pins[i] == pin) return gApid[i];
        return 0;
    }
    bool high(uint16_t pin)
    {
        uint16_t value = 0;
        return acer_pwm::get(apid(pin), 0x44, value) && value == 0x80;
    }
    bool set(uint16_t pin, bool on)
    {
        uint16_t value = 0;
        const uint16_t want = on ? 0x80 : 0;
        return acer_pwm::put(apid(pin), 0x44, want) && acer_pwm::get(apid(pin), 0x44, value) && value == want;
    }
    void pause(unsigned ms) { IOSleep(ms); }
    // USB 3, with the lanes the way the PHY has them. The DisplayPort path
    // programs its own mode afterwards.
    bool configure()
    {
        using namespace x1e_typec_dp;
        volatile uint8_t *gcc = nullptr, *i2c = nullptr;
        IOMemoryMap *clocks = mapPhys(kGccPhysBase, kGccPhysSize, &gcc);
        if (!clocks) return false;
        uint32_t a = 0, b = 0, c = 0;
        const bool on = enableRetimerClocks(gcc, kDpPorts[0], &a, &b, &c);
        clocks->release();
        if (!on) return false;
        IOMemoryMap *map = mapPhys(kDpPorts[0].i2cBase, kGeniPhysSize, &i2c);
        if (!map) return false;
        KernMmioCtx context{i2c};
        MmioOps io{&context, kernRd32, kernWr32, kernDelayUs};
        uint8_t want[3] = {}, got[3] = {}, first = 0;
        ps8830Encode(x1e_usb_phy::gPorts[0].swapped, 1, 0, 0, false, want);
        int rc = 0;
        for (uint8_t i = 0; i < 3u && !rc; ++i) {
            const uint8_t packet[2] = {i, want[i]};
            rc = geniI2cXfer(io, kPs8830I2cAddr, packet, 2u, nullptr, 0u);
        }
        if (!rc) rc = geniI2cXfer(io, kPs8830I2cAddr, &first, 1u, got, 3u);
        map->release();
        return !rc && !memcmp(want, got, sizeof(want));
    }
};

static void power(uint32_t port, bool on)
{
    if (port != 0 || !gLock) return;
    IOLockLock(gLock);
    const bool before = gPower.off, broken = gPower.bad;
    IO io;
    const bool ok = gPower.set(io, on);
    const Power now = gPower;
    IOLockUnlock(gLock);
    if (before == now.off && broken == now.bad) return;
    char info[96];
    snprintf(info, sizeof(info), "off=%u ok=%u offs=%u ons=%u retries=%u bad=%u",
             now.off, ok, now.offs, now.ons, now.retries, now.bad);
    if (gX1EDisplay) gX1EDisplay->setProperty("AcerRetimer", info);
    IOLog("AcerRetimer: %s\n", info);
}

static void install()
{
    acer_pwm::Region core(0xc400000, 0x3000), owner(0xc42d000, 0x1000);
    if (gLock || !core.words || !owner.words || (core.words[0] >> 28) != 7) return;
    unsigned found = 0;
    const unsigned count = core.words[1] & 0x7ff;
    // The mapping covers bus 0 only; the owner table starts at its first APID.
    for (unsigned i = 0; i < count && i < 1024; ++i)
        for (unsigned j = 0; j < sizeof(pins) / sizeof(pins[0]); ++j)
            if (acer_pwm::matches(core.words[0x2000 / 4 + i], owner.words[i], pins[j])) {
                gApid[j] = static_cast<uint16_t>(i);
                found |= 1u << j;
            }
    if (found != 15u) { IOLog("AcerRetimer: supply pins missing %#x\n", found); return; }
    gLock = IOLockAlloc();
    if (gLock) x1e_typec_dp::gRetimerPower = power;
}
#endif
} // namespace acer_retimer
