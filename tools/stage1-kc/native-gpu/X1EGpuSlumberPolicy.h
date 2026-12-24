// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1EGpuSlumberPolicy.h: Clean-room GMU Slumber entry/wake policy & timestamp
// interpolation helpers for Adreno X1-85 (shared with host unit tests).

#ifndef X1E_GPU_SLUMBER_POLICY_H
#define X1E_GPU_SLUMBER_POLICY_H

#include <stdint.h>

namespace x1e_slumber {

struct X1EGpuSlumberConfig {
    uint32_t mode;            // 0 = disabled, 1 = auto, 3 = display off only
    uint32_t idleThresholdMs; // minimum GPU idle duration before runtime slumber
};

struct X1EGpuSlumberInput {
    bool     slumberEnabled;
    bool     currentlySlumbering;
    bool     systemSleeping;
    bool     displayOff;
    bool     ringBusy;
    bool     submitPending;
    bool     inputActive;
    bool     swapActive;
    bool     computeActive;
    int32_t  oppLock;             // >= 0 locks a fixed OPP (blocks runtime slumber)
    uint32_t ddrBwFloorIdx;       // >= 6 requests GMU DDR bandwidth vote, avoid slumber
    uint64_t idleDurationMs;
    uint32_t consecutiveFailures;
};

enum class X1EGpuSlumberAction : uint32_t {
    kNone  = 0u,
    kEnter = 1u,
    kWake  = 2u,
};

static constexpr uint32_t kDefaultIdleThresholdMs = 500u;
static constexpr uint32_t kMinIdleThresholdMs     = 100u;
static constexpr uint32_t kMaxIdleThresholdMs     = 10000u;
static constexpr uint32_t kMaxConsecutiveFailures = 3u;
static constexpr uint32_t kDdrBwFloorBlockIdx     = 6u;
static constexpr uint32_t kBetweenFrames          = 2u;     // x1e-gpu-slumber=2: as 1, and the core also powers off between two frames
static constexpr uint32_t kDisplayOffOnly         = 3u;

// A single busy CPU sample can wake an idle GX just to request more DDR
// bandwidth. Input, rendering, video and DSP work bypass this delay.
struct CpuFloor {
    uint64_t sinceNs;
    bool request(bool filter, bool busy, uint64_t nowNs, uint64_t delayNs = 200000000ULL)
    {
        if (!filter || !busy) {
            sinceNs = 0;
            return busy;
        }
        if (!sinceNs || nowNs < sinceNs)
            sinceNs = nowNs;
        return nowNs - sinceNs >= delayNs;
    }
};

static inline uint32_t sanitizeIdleThresholdMs(uint32_t ms)
{
    if (ms < kMinIdleThresholdMs)
        return kMinIdleThresholdMs;
    if (ms > kMaxIdleThresholdMs)
        return kMaxIdleThresholdMs;
    return ms;
}

static inline X1EGpuSlumberAction evaluateSlumberAction(const X1EGpuSlumberConfig &rawCfg,
                                                        const X1EGpuSlumberInput &in)
{
    const uint32_t thresholdMs = sanitizeIdleThresholdMs(rawCfg.idleThresholdMs);

    if (in.systemSleeping) {
        return in.currentlySlumbering ? X1EGpuSlumberAction::kNone
                                      : X1EGpuSlumberAction::kEnter;
    }

    const bool runtimeAllowed = in.slumberEnabled &&
                                (rawCfg.mode != 0u) &&
                                (rawCfg.mode != kDisplayOffOnly || in.displayOff) &&
                                (in.oppLock < 0) &&
                                (in.consecutiveFailures < kMaxConsecutiveFailures);
    if (!runtimeAllowed) {
        return in.currentlySlumbering ? X1EGpuSlumberAction::kWake
                                      : X1EGpuSlumberAction::kNone;
    }

    const bool urgentWork = in.submitPending ||
                            in.inputActive ||
                            in.swapActive ||
                            in.computeActive ||
                            (in.ddrBwFloorIdx >= kDdrBwFloorBlockIdx);

    if (in.currentlySlumbering) {
        return urgentWork ? X1EGpuSlumberAction::kWake
                          : X1EGpuSlumberAction::kNone;
    }

    if (in.ringBusy || urgentWork)
        return X1EGpuSlumberAction::kNone;

    if ((in.displayOff && rawCfg.mode != kDisplayOffOnly) || in.idleDurationMs >= thresholdMs)
        return X1EGpuSlumberAction::kEnter;

    return X1EGpuSlumberAction::kNone;
}

// Adreno CP_ALWAYS_ON_COUNTER runs off the 19.2 MHz XO clock shared with ARM CNTVCT_EL0.
// When GX is power-collapsed in Slumber, interpolate monotonically without reading GX MMIO.
static inline uint64_t interpolateAlwaysOnCounter(uint64_t savedGpuTicks,
                                                  uint64_t enterCntvct,
                                                  uint64_t nowCntvct)
{
    const uint64_t delta = (nowCntvct > enterCntvct) ? (nowCntvct - enterCntvct) : 0ULL;
    return savedGpuTicks + delta;
}

} // namespace x1e_slumber

#endif // X1E_GPU_SLUMBER_POLICY_H
