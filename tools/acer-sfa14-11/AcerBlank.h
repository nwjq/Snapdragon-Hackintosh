// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The firmware keeps the internal eDP link running even with PWM off.
// Use the two linear VIG pipes' constant colour instead of fetching the
// desktop. SSPP offsets and SRC_FORMAT bit from drm/msm/dpu_hw_sspp.c.
namespace acer_blank {
constexpr uint32_t ctlFlush = 0x15018, pipes = 3, solid = 1u << 22;
constexpr uint32_t format = 0x30, opMode = 0x38, color = 0x3c;
constexpr uint32_t linear = 0x237ff, compressed = 0x800237ff, decode = 1; // SSPP_SRC_OP_MODE BWC_DEC_EN
constexpr uint32_t vig(unsigned n) { return 0x4000 + 0x2000 * n; }

// A short sleep can show the lock wallpaper dissolving into the desktop.
// Longer sleeps also animate the clock. Leave the panel dark for the
// transition, then ramp its PWM. A quiet desktop may not submit anything.
struct WakeLight {
    uint64_t sleepMs = 0, started = 0, submitted = 0;
    uint32_t firstMs = UINT32_MAX, settleMs = 0, rampMs = 0;
    uint16_t raw = 0;
    unsigned step = 0;
    bool wasOff = false;
    void off(uint64_t slept)
    {
        sleepMs = slept;
        wasOff = true;
        started = 0;
        raw = 0;
    }
    bool defer(uint64_t slept, uint64_t now, uint64_t count, uint16_t saved)
    {
        started = now;
        raw = 0;
        if (!wasOff || !saved || slept < sleepMs) return false;
        wasOff = false;
        // Even without system sleep the compositor replays an old surface,
        // a black frame and the wallpaper before the desktop is ready.
        const auto duration = slept - sleepMs;
        settleMs = duration >= 60000 ? 980 : duration >= 1000 ? 540 : 330;
        submitted = count;
        firstMs = UINT32_MAX;
        rampMs = step = 0;
        raw = saved;
        return true;
    }
    uint16_t tick(uint32_t elapsedMs, uint64_t count)
    {
        if (!raw) return 0;
        if (count != submitted && firstMs == UINT32_MAX) firstMs = elapsedMs;
        if (!rampMs) {
            if (elapsedMs < settleMs + 300 && (firstMs == UINT32_MAX || elapsedMs < firstMs + settleMs))
                return 0;
            rampMs = elapsedMs;
        }
        step = 1 + (elapsedMs - rampMs) / 16;
        if (step < 10) return 0;
        const auto restore = raw;
        raw = 0;
        return restore;
    }
};

// Called under the CTL lock, with VBL callbacks cancelled. Gate only the
// internal pipe after the sink and main link have both gone to sleep.
struct Timing {
    bool stopped = false;
    uint32_t stopFrame = 0, restartFrame = 0;
    unsigned stops = 0, starts = 0, faults = 0;
    template<class IO> void set(IO &io, bool stop)
    {
        if (stopped == stop) return;
        if (stop) {
            if (faults || !io.idle() || io.engine() != 1) return;
            io.engine(0);
            if (io.engine() != 0) {
                io.engine(1);
                ++faults;
                return;
            }
            stopped = true;
            ++stops;
            stopFrame = io.frame();
        } else {
            restartFrame = io.frame();
            io.engine(1);
            for (unsigned i = 0; i < 42 && io.frame() == restartFrame; ++i) io.pause();
            if (io.engine() != 1 || io.frame() == restartFrame) {
                ++faults;
                io.engine(1);
            } else {
                ++starts;
            }
            stopped = false;
        }
    }
};

struct State {
    bool active = false;
    uint32_t saved[2] = {};
    bool ubwc[2] = {};
    // The solid generator has no desktop pixels. A smaller source with
    // QSEED still upscaling can starve INTF_5 when the backlight goes off.
    static constexpr uint32_t geometry[] = {0, 8, 0x108, 0x118, 0x128, 0xa04};
    static constexpr unsigned count = sizeof(geometry) / sizeof(geometry[0]);
    uint32_t desktop[2][count] = {};
    unsigned entries = 0, exits = 0, failures = 0;

    // Start each pipe's fill at (0,0), covering its mixer at 1:1.
    template<class IO> void solidGeometry(IO &io, unsigned i, bool blank)
    {
        const auto pipe = vig(i);
        const auto size = io.read(pipe + 0xc);
        for (unsigned j = 0; j < count; ++j) {
            const auto offset = geometry[j];
            auto &old = desktop[i][j];
            if (blank) old = io.read(pipe + offset);
            uint32_t fill = size;
            if (offset == 8) fill = 0;
            if (offset == 0xa04) fill = 0x4000u | (old & 0x400u);
            io.write(pipe + offset, blank ? fill : old);
        }
    }

    template<class IO> bool flush(IO &io)
    {
        io.barrier();
        io.write(ctlFlush, pipes);
        io.barrier();
        for (unsigned i = 0; i < 24; ++i) {
            if (!(io.read(ctlFlush) & pipes)) return true;
            io.pause();
        }
        return !(io.read(ctlFlush) & pipes);
    }

    template<class IO> bool change(IO &io, bool blank)
    {
        if (blank == active) return true;
        if (blank) {
            // The last desktop flip may be waiting for the next vertical
            // blank. Let it drain, without consuming somebody else's flush.
            for (unsigned i = 0; i < 24 && io.read(ctlFlush); ++i) io.pause();
            if (io.read(ctlFlush)) return false;
            for (unsigned i = 0; i < 2; ++i) {
                const auto fmt = io.read(vig(i) + format);
                if (fmt != linear && fmt != 0x236ff && fmt != compressed) return false;
                saved[i] = io.read(vig(i) + color);
                ubwc[i] = fmt == compressed;
            }
            for (unsigned i = 0; i < 2; ++i) {
                solidGeometry(io, i, true);
                io.write(vig(i) + color, 0xff000000);
                // The colour generator does not read memory. Leave the decoder out of it.
                if (ubwc[i]) io.write(vig(i) + opMode, io.read(vig(i) + opMode) & ~decode);
                io.write(vig(i) + format, (ubwc[i] ? linear : io.read(vig(i) + format)) | solid);
            }
            if (flush(io) && (io.read(vig(0) + format) & io.read(vig(1) + format) & solid)) {
                active = true;
                ++entries;
                return true;
            }
            ++failures;
        }
        // Undo only our bit. A later flip may have selected a new format.
        for (unsigned i = 0; i < 2; ++i) {
            solidGeometry(io, i, false);
            const auto fmt = io.read(vig(i) + format);
            if (ubwc[i] && (fmt & solid)) {
                io.write(vig(i) + opMode, io.read(vig(i) + opMode) | decode);
                io.write(vig(i) + format, compressed);
            } else {
                io.write(vig(i) + format, fmt & ~solid);
            }
            io.write(vig(i) + color, saved[i]);
        }
        if (!flush(io) || ((io.read(vig(0) + format) | io.read(vig(1) + format)) & solid)) {
            ++failures;
            active = true; // retry at power on
            return false;
        }
        active = false;
        if (!blank) ++exits;
        return !blank;
    }
};
}
