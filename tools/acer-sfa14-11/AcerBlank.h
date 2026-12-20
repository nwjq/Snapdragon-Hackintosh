// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The firmware keeps the internal eDP link running even with PWM off.
// Use the two linear VIG pipes' constant colour instead of fetching the
// desktop. SSPP offsets and SRC_FORMAT bit from drm/msm/dpu_hw_sspp.c.
namespace acer_blank {
constexpr uint32_t ctlFlush = 0x15018, pipes = 3, solid = 1u << 22;
constexpr uint32_t format = 0x30, color = 0x3c;
constexpr uint32_t vig(unsigned n) { return 0x4000 + 0x2000 * n; }

// The previous desktop can remain on the first few frames of the lock
// animation. Keep PWM off until the compositor has a replacement. A quiet
// desktop may not post any swap, so always release on the bounded deadline.
struct WakeLight {
    uint64_t sleepMs = 0, started = 0, submitted = 0;
    uint32_t firstMs = UINT32_MAX;
    uint16_t raw = 0;
    void off(uint64_t slept)
    {
        sleepMs = slept;
        raw = 0;
    }
    bool defer(uint64_t slept, uint64_t now, uint64_t count, uint16_t saved)
    {
        if (!saved || slept < sleepMs + 1000) return false;
        started = now;
        submitted = count;
        firstMs = UINT32_MAX;
        raw = saved;
        return true;
    }
    uint16_t tick(uint32_t elapsedMs, uint64_t count)
    {
        if (count != submitted && firstMs == UINT32_MAX) firstMs = elapsedMs;
        if (elapsedMs < 450 && (firstMs == UINT32_MAX || elapsedMs < firstMs + 180)) return 0;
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
    unsigned entries = 0, exits = 0, failures = 0;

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
                if (fmt != 0x237ff && fmt != 0x236ff) return false;
                saved[i] = io.read(vig(i) + color);
            }
            for (unsigned i = 0; i < 2; ++i) {
                io.write(vig(i) + color, 0xff000000);
                io.write(vig(i) + format, io.read(vig(i) + format) | solid);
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
            io.write(vig(i) + format, io.read(vig(i) + format) & ~solid);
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
