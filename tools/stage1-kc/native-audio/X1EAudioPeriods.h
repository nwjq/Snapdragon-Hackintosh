#pragma once
#include <stdint.h>

namespace x1e_audio {

struct AudioProbes {
    uint64_t toneUntil = 0;
    uint64_t micUntil = 0;

    uint32_t demand(uint64_t now, uint32_t request, uint32_t hal)
    {
        if (request & 4u) {
            toneUntil = micUntil = 0;
            return 0;
        }
        if (request & 1u)
            toneUntil = now + 400;
        if (request & 2u)
            micUntil = now + 600;
        return hal | (now < toneUntil ? 1u : 0u) | (now < micUntil ? 2u : 0u);
    }
};

template <uint32_t Slots>
struct AudioPeriods {
    uint32_t tokens[Slots]{};
    uint32_t pending = 0;
    uint32_t count = 0;

    bool available(uint32_t token) const
    {
        return !(pending & (1u << (token % Slots)));
    }

    void submit(uint32_t token)
    {
        tokens[token % Slots] = token;
        pending |= 1u << (token % Slots);
        ++count;
    }

    bool finish(uint32_t token)
    {
        if (available(token) || tokens[token % Slots] != token)
            return false;
        pending &= ~(1u << (token % Slots));
        --count;
        return true;
    }
};

// The amplifiers take close to a watt even for digital silence, and a muted page streams that for as long as it is
// open. They go off after two seconds of it. A period is handed over four ahead of its time, which is long enough to
// have them up again before the first sound is due.
struct AudioQuiet {
    static constexpr uint32_t kPeriods = 200;
    uint32_t run = kPeriods;                    // silent periods in a row

    void start() { run = kPeriods; }            // a stream that opens with silence leaves them off
    void note(bool sound) { run = sound ? 0 : run < kPeriods ? run + 1 : kPeriods; }
    bool ampsWanted() const { return run < kPeriods; }
};

// Follows how far a stream is ahead of the host clock, in frames. An answer can be handled late, never early, so the
// largest lead of a window is the true one. A starved DSP, or a clock that runs off, moves it for good.
struct AudioLead {
    static constexpr uint32_t kWindow = 16;     // periods
    int64_t base = 0, best = 0;
    int64_t driftMin = 0, driftMax = 0;         // since boot
    uint32_t seen = 0, resyncs = 0;

    void start()
    {
        base = best = 0;
        seen = 0;
    }

    bool settled() const { return seen >= 2 * kWindow; }

    // Takes the lead found at one answer. Returns how far the stream has slipped once that exceeds the limit.
    int64_t note(int64_t lead, int64_t limit)
    {
        if (seen % kWindow == 0 || lead > best)
            best = lead;
        if (++seen % kWindow || seen == kWindow) // the DSP fills its queue during the first window
            return 0;
        if (seen == 2 * kWindow) {
            base = best;
            return 0;
        }
        const int64_t drift = best - base;
        if (drift < driftMin) driftMin = drift;
        if (drift > driftMax) driftMax = drift;
        if (drift <= limit && drift >= -limit)
            return 0;
        ++resyncs;
        return drift;
    }
};

}
