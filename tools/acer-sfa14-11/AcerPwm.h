// SPDX-License-Identifier: MIT
// SFA14-11 BOE panel. Bus 0, PM8550 SID 1, LPG channel 3 on GPIO8.
// Only the board build includes this file. All accesses use gX1EEdpAuxLock.
#pragma once

namespace acer_pwm {
constexpr uint16_t kMax = 2047; // Same units as the display service and key steps.
constexpr uint16_t kStart = 512;

// Inverted PWM at 511/512 still leaves the desktop faintly visible.
// Select constant low only for display power off. Keep the slider usable.
constexpr uint8_t sourceForPower(bool awake)
{
    return awake ? 0x82 : 0x00;
}

constexpr uint16_t duty(uint16_t raw, bool awake)
{
    return !awake ? 511 : raw >= kMax ? 0 : (uint16_t)(((kMax - raw) * 499u + kMax / 2u) / kMax);
}

// Inverted PWM, ten steps from black. Do not change the user's slider.
constexpr uint16_t rampDuty(uint16_t raw, unsigned step)
{
    const unsigned end = duty(raw, true);
    if (step >= 10) return end;
    const unsigned weight = step * step * (30u - 2u * step);
    return (uint16_t)(511u - ((511u - end) * weight + 500u) / 1000u);
}

constexpr bool matches(uint32_t mapping, uint32_t owner, uint16_t peripheral)
{
    return ((mapping >> 8) & 0xfffu) == peripheral && !(owner & 7u);
}

#ifndef ACER_PWM_TEST
static bool requested;
static bool ready;
static bool restoreSource;
static unsigned pwm, pin;

struct Region {
    IOMemoryMap *map;
    volatile uint32_t *words;

    Region(uint64_t address, size_t size) : map(nullptr), words(nullptr)
    {
        auto *mem = IODeviceMemory::withRange(address, size);
        if (!mem) return;
        map = mem->map(kIOMapAnywhere | kIOMapInhibitCache);
        mem->release();
        if (map) words = reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
    }
    ~Region() { if (map) map->release(); }
    Region(const Region &) = delete;
    Region &operator=(const Region &) = delete;
};

// X1E SPMI arbiter v7, application execution environment 0. Resolve APIDs
// at boot. The owner table is relative to the first APID on bus 0.
static bool discover()
{
    Region core(0xc400000, 0x3000), owner(0xc42d000, 0x1000);
    if (!core.words || !owner.words) return false;
    const unsigned version = core.words[0], count = core.words[1] & 0x7ff;
    IOLog("AcerPWM: arb=%#x bus0=%u\n", version, count);
    if ((version >> 28) != 7 || count > 1024) return false;
    pin = pwm = count;
    for (unsigned i = 0; i < count; i++) {
        const unsigned entry = core.words[0x2000/4 + i];
        if (matches(entry, owner.words[i], 0x1eb)) pwm = i;
        if (matches(entry, owner.words[i], 0x18f)) pin = i;
    }
    IOLog("AcerPWM: pwm=%u gpio8=%u\n", pwm, pin);
    return pin < count && pwm < count;
}

// One or two consecutive bytes, little endian. Use the observer for reads.
static bool transfer(unsigned apid, uint8_t reg, unsigned bytes, bool write, uint16_t &value)
{
    Region ch(write ? 0xc500000u + apid * 4096u : 0xc440000u + apid * 32u, 32);
    volatile uint32_t *r = ch.words;
    if (!r) return false;
    if (write) r[4] = value;
    __asm__ volatile("dsb sy" ::: "memory");
    r[0] = (write ? 0u : 1u << 27) | ((unsigned)reg << 4) | (bytes - 1u);
    __asm__ volatile("dsb sy" ::: "memory");
    for (unsigned i = 0; i < 1000; i++) {
        unsigned status = r[2];
        if (status & 1) {
            if (status & 14) return false;
            if (!write) value = r[6] & (bytes == 2 ? 0xffffu : 0xffu);
            return true;
        }
        IODelay(1);
    }
    return false;
}

static bool put(unsigned id, uint8_t reg, uint16_t data, unsigned len = 1)
{
    return transfer(id, reg, len, true, data);
}

static bool get(unsigned id, uint8_t reg, uint16_t &data, unsigned len = 1)
{
    return transfer(id, reg, len, false, data);
}

static bool setDuty(uint16_t target)
{
    uint16_t actual = 0;
    return put(pwm, 0x44, target, 2) && put(pwm, 0x47, 1) &&
           get(pwm, 0x44, actual, 2) && actual == target;
}

static bool initialize()
{
    if (!discover()) return false;
    uint16_t type, gpio, mode, source, enable, clock, control, old;
    if (!get(pwm, 4, type, 2) || !get(pin, 4, gpio, 2) ||
        !get(pin, 0x40, mode) || !get(pin, 0x44, source) || !get(pin, 0x46, enable) ||
        !get(pwm, 0x41, clock, 2) || !get(pwm, 0x46, control) || !get(pwm, 0x44, old, 2))
        return false;
    IOLog("AcerPWM: type=%x gpio=%x mode=%x src=%x en=%x clk=%x ctrl=%x duty=%u\n",
          type, gpio, mode, source, enable, clock, control, old);
    if (type != 0xb13 || gpio != 0x1310 || mode != 1 || !(enable & 0x80)) return false;

    // Reproduce the measured 851667 ns period. Select the pin only after
    // loading a visible duty. Leave regulators and backlight enable alone.
    if (clock != 0x0507 && !put(pwm, 0x41, 0x0507, 2)) return false;
    if (!setDuty(duty(kStart, true))) return false;
    if (!(control & 0x80) && !put(pwm, 0x46, 0x80)) return false;
    if (source != sourceForPower(true) && !put(pin, 0x44, sourceForPower(true))) return false;
    return true;
}

static bool programLocked(uint16_t target, bool awake)
{
    bool ok = setDuty(target);
    if (!awake || (restoreSource && ok)) {
        uint16_t actual = 0;
        const uint8_t source = sourceForPower(awake);
        bool switched = put(pin, 0x44, source) && get(pin, 0x44, actual) && actual == source;
        restoreSource = !awake || !switched;
        ok = ok && switched;
    }
    return ok;
}

static void ramp(uint16_t raw, unsigned step)
{
    if (!ready || !gX1EEdpAuxLock) return;
    IOLockLock(gX1EEdpAuxLock);
    (void)programLocked(rampDuty(raw, step), true);
    IOLockUnlock(gX1EEdpAuxLock);
}

static int apply(XnuDisplay *display, uint16_t raw, bool awake)
{
    if (!ready || !gX1EEdpAuxLock) return ENODEV;
    if (raw > kMax) raw = kMax;
    const unsigned pct = (raw * 100u + kMax / 2u) / kMax;
    const uint16_t target = duty(raw, awake);
    IOLockLock(gX1EEdpAuxLock);
    bool ok = programLocked(target, awake);
    if (ok) {
        gX1EBrightnessRaw = raw;
        __atomic_store_n(&gX1EBrightnessPct, (int)pct, __ATOMIC_RELEASE);
        if (awake && raw) gX1EBrightnessSavedRaw = raw;
    }
    IOLockUnlock(gX1EEdpAuxLock);
    char info[112];
    snprintf(info, sizeof(info), "pct=%u raw=%u/%u duty=%u/511 verified=%u source=%#x",
             pct, raw, kMax, target, ok, sourceForPower(awake));
    display->setProperty("AcerBacklight", info);
    return ok ? 0 : EIO;
}

static void start(XnuDisplay *display)
{
    uint32_t flag = 0;
    requested = PE_parse_boot_argn("acer-pwm", &flag, sizeof(flag)) && flag == 1;
    if (!requested) return;
    if (!gX1EEdpAuxLock) gX1EEdpAuxLock = IOLockAlloc();
    if (!gX1EEdpAuxLock) return;
    IOLockLock(gX1EEdpAuxLock);
    ready = initialize();
    gX1EBrightnessMaxRaw = kMax;
    gX1EBrightnessInited = true; // Never substitute DPCD for a failed PMIC probe.
    IOLockUnlock(gX1EEdpAuxLock);
    if (apply(display, kStart, true)) display->setProperty("AcerBacklight", "probe failed");
}
#endif
} // namespace acer_pwm
