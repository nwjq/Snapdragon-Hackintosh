/*
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 * Clean-room DPU 9.2 INTF_5 & eDP 0x0AEA0000 60 <-> 90 Hz timing switcher
 * for Lenovo Yoga Slim 7x (Snapdragon X Elite X1E80100, Samsung ATNA45DC02-0).
 *
 * Register offsets and bitmasks follow the public Linux drm/msm DPU / DP
 * documentation as a hardware specification only, cross-checked against live
 * target dumps in research/2026-12-06-gpu-g5-0-linux/ and g5-1-macos/.
 */

#ifndef X1E_DPU_TIMING_H
#define X1E_DPU_TIMING_H

#include <stddef.h>
#include <stdint.h>

namespace x1e_dpu {

// DPU MDP (0x0AE01000) offsets
static constexpr uint32_t kDpuIntf5Off        = 0x39000u;
static constexpr uint32_t kIntfTeEn           = 0x000u;
static constexpr uint32_t kIntfCfg            = 0x004u;
static constexpr uint32_t kIntfHsyncCtl       = 0x008u;
static constexpr uint32_t kIntfVsyncPerF0     = 0x00Cu;
static constexpr uint32_t kIntfVsyncPwF0      = 0x014u;
static constexpr uint32_t kIntfDispVStartF0   = 0x01Cu;
static constexpr uint32_t kIntfDispVEndF0     = 0x024u;
static constexpr uint32_t kIntfFrameCnt       = 0x0ACu;
static constexpr uint32_t kIntfLineCnt        = 0x0B0u;
static constexpr uint32_t kIntfProgFetchStart = 0x170u;

static constexpr uint32_t kDpuCtl0Off         = 0x15000u;
static constexpr uint32_t kCtlFlushOff        = 0x018u;
static constexpr uint32_t kCtlIntfFlushOff    = 0x110u;
static constexpr uint32_t kCtlIntf5Mask       = (1u << 5);
static constexpr uint32_t kCtlFlushIntfBit    = (1u << 31);

// MDP_SSPP_TOP0_INTR registers (offsets from 0x0AE01000)
static constexpr uint32_t kMdpIntrEnOff       = 0x010u;
static constexpr uint32_t kMdpIntrStatOff     = 0x014u;
static constexpr uint32_t kMdpIntrClrOff      = 0x018u;
static constexpr uint32_t kIntf5UnderrunBit   = (1u << 22);
static constexpr uint32_t kIntf5VsyncBit      = (1u << 23);

// eDP controller (0x0AEA0000) offsets
static constexpr uint64_t kEdpPhysBase        = 0x0AEA0000ULL;
static constexpr uint64_t kEdpPhysSize        = 0x2000ULL;
static constexpr uint32_t kEdpHwVerOff        = 0x000u;
static constexpr uint32_t kEdpLinkOff         = 0x400u;
static constexpr uint32_t kEdpLinkTotalHvOff  = 0x01Cu;
static constexpr uint32_t kEdpLinkStartHvOff  = 0x020u;
static constexpr uint32_t kEdpLinkActiveHvOff = 0x028u;

// G5-1 verified panel invariants on Samsung ATNA45DC02-0 (2944x1840)
static constexpr uint32_t kExpectedHsyncCtl   = 0x05e80010u; // htotal/2=1512, hpw/2=16
static constexpr uint32_t kExpectedVpw        = 0x00002f40u; // 1512 * 8
static constexpr uint32_t kExpectedEdpHwVer   = 0x10040001u;
static constexpr uint32_t kExpectedDpActiveHv = 0x07300b80u; // 1840 << 16 | 2944

struct X1EDpuTiming5 {
    uint32_t intfVsyncPer;
    uint32_t intfDispVStart;
    uint32_t intfDispVEnd;
    uint32_t dpTotalHv;
    uint32_t dpStartHv;

    bool operator==(const X1EDpuTiming5 &o) const
    {
        return intfVsyncPer == o.intfVsyncPer &&
               intfDispVStart == o.intfDispVStart &&
               intfDispVEnd == o.intfDispVEnd &&
               dpTotalHv == o.dpTotalHv &&
               dpStartHv == o.dpStartHv;
    }
    bool operator!=(const X1EDpuTiming5 &o) const { return !(*this == o); }
};

static constexpr X1EDpuTiming5 kTiming60 = {
    0x00427200u, // INTF_5 +0x0C: 1512 * 2880
    0x0017fea8u, // INTF_5 +0x1C: 1512 * 1040 + 40
    0x004271ffu, // INTF_5 +0x24: VSYNC_PERIOD_F0 - 1
    0x0b400bd0u, // dp_link +0x1C: 2880 << 16 | 3024
    0x04080048u  // dp_link +0x20: 1032 << 16 | 72
};

static constexpr X1EDpuTiming5 kTiming90 = {
    0x002c4c00u, // INTF_5 +0x0C: 1512 * 1920
    0x0001d8a8u, // INTF_5 +0x1C: 1512 * 80 + 40
    0x002c4bffu, // INTF_5 +0x24: VSYNC_PERIOD_F0 - 1
    0x07800bd0u, // dp_link +0x1C: 1920 << 16 | 3024
    0x00480048u  // dp_link +0x20: 72 << 16 | 72
};

// G5-2: Build TimingElements refresh list without fake 120 / 110 Hz modes.
static inline uint32_t x1eBuildPanelTimings(uint32_t bootHz,
                                            uint32_t dpu90HzMode,
                                            bool isVirtioGpu,
                                            uint32_t hostMaxHz,
                                            uint32_t *outHz,
                                            uint32_t maxOut)
{
    if (!outHz || maxOut == 0u)
        return 0u;

    uint32_t count = 0u;
    auto pushUnique = [&](uint32_t hz) {
        if (hz < 30u || hz > 240u)
            return;
        for (uint32_t i = 0u; i < count; i++) {
            if (outHz[i] == hz)
                return;
        }
        if (count < maxOut)
            outHz[count++] = hz;
    };

    if (!isVirtioGpu && dpu90HzMode == 0u) {
        // SFA14-11: publish a single nominal cadence. Do not advertise timing changes.
        pushUnique(bootHz);
        return count;
    }
    if (!isVirtioGpu) {
        // Bare-metal Samsung ATNA45DC02-0 EDID only supports 60 and 90 Hz.
        if (dpu90HzMode >= 2u || bootHz >= 90u) {
            pushUnique(90u);
            pushUnique(60u);
        } else if (dpu90HzMode == 1u) {
            pushUnique(60u);
            pushUnique(90u);
        } else {
            pushUnique(60u);
        }
        return count;
    }

    // virtio-gpu fallback path: avoid fake modes beyond hostMaxHz
    const uint32_t maxAllowed = (hostMaxHz >= 30u && hostMaxHz <= 240u) ? hostMaxHz : bootHz;
    if (bootHz <= maxAllowed)
        pushUnique(bootHz);
    if (90u <= maxAllowed)
        pushUnique(90u);
    if (60u <= maxAllowed)
        pushUnique(60u);
    if (count == 0u)
        pushUnique(60u);
    return count;
}

static inline uint32_t x1eComputeMilliHz(uint32_t deltaFrames, uint64_t deltaNs)
{
    if (deltaFrames == 0u || deltaNs == 0ULL)
        return 0u;
    const uint64_t df = static_cast<uint64_t>(deltaFrames);
    // Avoid __udivti3 in kernel kext: df <= 18,000,000 (~55 hours at 90 Hz) fits in uint64_t * 1e12.
    if (df <= 18000000ULL)
        return static_cast<uint32_t>((df * 1000000000000ULL + (deltaNs / 2ULL)) / deltaNs);
    const uint64_t deltaUs = deltaNs / 1000ULL;
    if (deltaUs == 0ULL)
        return 0u;
    return static_cast<uint32_t>((df * 1000000000ULL + (deltaUs / 2ULL)) / deltaUs);
}

struct X1EDpuTimingOps {
    void *ctx;
    uint32_t (*rdMdp)(void *ctx, uint32_t off);
    void (*wrMdp)(void *ctx, uint32_t off, uint32_t val);
    uint32_t (*rdEdp)(void *ctx, uint32_t off);
    void (*wrEdp)(void *ctx, uint32_t off, uint32_t val);
    uint64_t (*nowNs)(void *ctx);
    void (*delayUs)(void *ctx, uint32_t us);
    void (*sleepMs)(void *ctx, uint32_t ms);
    void (*lockCtl)(void *ctx);
    void (*unlockCtl)(void *ctx);
    uint64_t (*irqCount)(void *ctx);
    bool (*irqActive)(void *ctx);
};

struct X1EDpuSwitchResult {
    bool ok;
    bool reverted;
    bool revertOk;
    const char *reason;
    uint32_t measuredMilliHz;
    uint32_t revertMilliHz;
    uint32_t latchUs;
    uint32_t underrunMask;
    uint64_t irqDelta;
    uint32_t progFetch;
    X1EDpuTiming5 before;
    X1EDpuTiming5 after;
};

static inline X1EDpuTiming5 x1eReadTiming5(const X1EDpuTimingOps &ops, uint32_t intfOff)
{
    X1EDpuTiming5 t = {};
    t.intfVsyncPer   = ops.rdMdp(ops.ctx, intfOff + kIntfVsyncPerF0);
    t.intfDispVStart = ops.rdMdp(ops.ctx, intfOff + kIntfDispVStartF0);
    t.intfDispVEnd   = ops.rdMdp(ops.ctx, intfOff + kIntfDispVEndF0);
    t.dpTotalHv      = ops.rdEdp(ops.ctx, kEdpLinkOff + kEdpLinkTotalHvOff);
    t.dpStartHv      = ops.rdEdp(ops.ctx, kEdpLinkOff + kEdpLinkStartHvOff);
    return t;
}

static inline bool x1eMeasureEdgeAlignedRate(const X1EDpuTimingOps &ops,
                                             uint32_t intfOff,
                                             uint32_t windowMs,
                                             uint32_t minFrames,
                                             uint32_t *outMilliHz)
{
    if (outMilliHz)
        *outMilliHz = 0u;
    const uint32_t fInit = ops.rdMdp(ops.ctx, intfOff + kIntfFrameCnt);
    const uint64_t edgeWaitStart = ops.nowNs(ops.ctx);
    uint32_t f0 = fInit;
    uint64_t t0 = 0ULL;
    bool gotStartEdge = false;
    while (ops.nowNs(ops.ctx) - edgeWaitStart < 100000000ULL) { // up to 100 ms
        const uint32_t fNow = ops.rdMdp(ops.ctx, intfOff + kIntfFrameCnt);
        if (fNow != fInit) {
            f0 = fNow;
            t0 = ops.nowNs(ops.ctx);
            gotStartEdge = true;
            break;
        }
        ops.delayUs(ops.ctx, 20u);
    }
    if (!gotStartEdge)
        return false;

    if (windowMs > 20u)
        ops.sleepMs(ops.ctx, windowMs - 20u);
    else if (windowMs > 0u)
        ops.sleepMs(ops.ctx, windowMs);

    const uint64_t targetEndNs = t0 + static_cast<uint64_t>(windowMs) * 1000000ULL;
    const uint64_t hardEndNs = targetEndNs + 250000000ULL; // +250 ms ceiling
    uint32_t fPrev = ops.rdMdp(ops.ctx, intfOff + kIntfFrameCnt);
    while (ops.nowNs(ops.ctx) < hardEndNs) {
        const uint32_t fNow = ops.rdMdp(ops.ctx, intfOff + kIntfFrameCnt);
        const uint64_t tNow = ops.nowNs(ops.ctx);
        if (fNow != fPrev) {
            fPrev = fNow;
            const uint32_t df = fNow - f0;
            if (df >= minFrames && tNow >= targetEndNs) {
                if (outMilliHz)
                    *outMilliHz = x1eComputeMilliHz(df, tNow - t0);
                return true;
            }
        }
        ops.delayUs(ops.ctx, 20u);
    }
    return false;
}

static inline bool x1eWriteTimingAtVblankEdge(const X1EDpuTimingOps &ops,
                                              uint32_t intfOff,
                                              const X1EDpuTiming5 &target,
                                              bool allowForce,
                                              uint32_t *outLatchUs,
                                              bool *outReadbackOk,
                                              uint32_t *outUnderrun)
{
    if (outLatchUs) *outLatchUs = 0u;
    if (outReadbackOk) *outReadbackOk = false;
    if (outUnderrun) *outUnderrun = 0u;

    // Clear sticky INTF_5 underrun bit before programming
    ops.wrMdp(ops.ctx, kMdpIntrClrOff, kIntf5UnderrunBit);

    ops.lockCtl(ops.ctx);

    // 1. Wait for CTL_0 FLUSH == 0 (up to 25 ms)
    bool ctlIdle = false;
    const uint64_t ctlWaitBegin = ops.nowNs(ops.ctx);
    while (ops.nowNs(ops.ctx) - ctlWaitBegin < 25000000ULL) {
        if (ops.rdMdp(ops.ctx, kDpuCtl0Off + kCtlFlushOff) == 0u) {
            ctlIdle = true;
            break;
        }
        ops.delayUs(ops.ctx, 50u);
    }
    if (!ctlIdle && !allowForce) {
        ops.unlockCtl(ops.ctx);
        return false;
    }

    // 2. Catch frame boundary (INTF_FRAME_COUNT increment and line < 60, up to 35 ms)
    bool atBoundary = false;
    const uint32_t fStart = ops.rdMdp(ops.ctx, intfOff + kIntfFrameCnt);
    const uint64_t edgeBegin = ops.nowNs(ops.ctx);
    while (ops.nowNs(ops.ctx) - edgeBegin < 35000000ULL) {
        const uint32_t fCur = ops.rdMdp(ops.ctx, intfOff + kIntfFrameCnt);
        const uint32_t lineCur = ops.rdMdp(ops.ctx, intfOff + kIntfLineCnt);
        if (fCur != fStart && lineCur < 60u) {
            atBoundary = true;
            break;
        }
        ops.delayUs(ops.ctx, 20u);
    }
    if (!atBoundary && !allowForce) {
        ops.unlockCtl(ops.ctx);
        return false;
    }

    // 3. Write the 5 vertical timing registers + CTL_INTF_FLUSH + CTL_FLUSH
    ops.wrMdp(ops.ctx, intfOff + kIntfVsyncPerF0, target.intfVsyncPer);
    ops.wrMdp(ops.ctx, intfOff + kIntfDispVStartF0, target.intfDispVStart);
    ops.wrMdp(ops.ctx, intfOff + kIntfDispVEndF0, target.intfDispVEnd);
    ops.wrEdp(ops.ctx, kEdpLinkOff + kEdpLinkTotalHvOff, target.dpTotalHv);
    ops.wrEdp(ops.ctx, kEdpLinkOff + kEdpLinkStartHvOff, target.dpStartHv);
    __asm__ volatile("dsb sy" ::: "memory");
    ops.wrMdp(ops.ctx, kDpuCtl0Off + kCtlIntfFlushOff, kCtlIntf5Mask);
    __asm__ volatile("dsb sy" ::: "memory");
    ops.wrMdp(ops.ctx, kDpuCtl0Off + kCtlFlushOff, kCtlFlushIntfBit);
    __asm__ volatile("dsb sy" ::: "memory");

    ops.unlockCtl(ops.ctx);

    // 4. Wait for CTL_FLUSH bit 31 to clear (<= 60 ms)
    const uint64_t latchStart = ops.nowNs(ops.ctx);
    bool latched = false;
    for (uint32_t ms = 0u; ms < 60u; ms++) {
        if ((ops.rdMdp(ops.ctx, kDpuCtl0Off + kCtlFlushOff) & kCtlFlushIntfBit) == 0u) {
            latched = true;
            break;
        }
        ops.sleepMs(ops.ctx, 1u);
    }
    const uint64_t latchEnd = ops.nowNs(ops.ctx);
    if (outLatchUs)
        *outLatchUs = static_cast<uint32_t>((latchEnd > latchStart ? (latchEnd - latchStart) : 0ULL) / 1000ULL);

    // 5. Read back all 5 registers
    const X1EDpuTiming5 rb = x1eReadTiming5(ops, intfOff);
    if (outReadbackOk)
        *outReadbackOk = (rb == target);

    // 6. Check underrun sticky status
    if (outUnderrun)
        *outUnderrun = ops.rdMdp(ops.ctx, kMdpIntrStatOff) & kIntf5UnderrunBit;

    return latched;
}

static inline X1EDpuSwitchResult x1eSwitchDpuEdpTiming(const X1EDpuTimingOps &ops,
                                                       uint32_t intfOff,
                                                       bool target90,
                                                       uint32_t minMilliHz,
                                                       uint32_t maxMilliHz)
{
    X1EDpuSwitchResult res = {};
    res.reason = "ok";

    if (!ops.rdMdp || !ops.wrMdp || !ops.rdEdp || !ops.wrEdp || !ops.nowNs ||
        !ops.delayUs || !ops.sleepMs || !ops.lockCtl || !ops.unlockCtl) {
        res.reason = "invalid-ops";
        return res;
    }
    if (intfOff != kDpuIntf5Off) {
        res.reason = "unexpected-intf";
        return res;
    }

    // Fail-closed pre-flight checks (zero MMIO writes)
    const uint32_t te = ops.rdMdp(ops.ctx, intfOff + kIntfTeEn);
    const uint32_t cfg = ops.rdMdp(ops.ctx, intfOff + kIntfCfg);
    const uint32_t hctl = ops.rdMdp(ops.ctx, intfOff + kIntfHsyncCtl);
    const uint32_t vpw = ops.rdMdp(ops.ctx, intfOff + kIntfVsyncPwF0);
    const uint32_t progFetch = ops.rdMdp(ops.ctx, intfOff + kIntfProgFetchStart);
    const uint32_t edpVer = ops.rdEdp(ops.ctx, kEdpHwVerOff);
    const uint32_t dpAct = ops.rdEdp(ops.ctx, kEdpLinkOff + kEdpLinkActiveHvOff);
    res.progFetch = progFetch;
    res.before = x1eReadTiming5(ops, intfOff);
    res.after = res.before;

    if ((te & 1u) == 0u) {
        res.reason = "intf-te-disabled";
        return res;
    }
    if (hctl != kExpectedHsyncCtl || vpw != kExpectedVpw) {
        res.reason = "intf-fingerprint-mismatch";
        return res;
    }
    if ((cfg & (1u << 31)) != 0u || progFetch != 0u) {
        res.reason = "prog-fetch-nonzero";
        return res;
    }
    if (edpVer != kExpectedEdpHwVer || dpAct != kExpectedDpActiveHv) {
        res.reason = "edp-fingerprint-mismatch";
        return res;
    }

    const X1EDpuTiming5 &target = target90 ? kTiming90 : kTiming60;
    const X1EDpuTiming5 &expectedCurrent = target90 ? kTiming60 : kTiming90;
    if (res.before == target) {
        res.ok = true;
        res.reason = "already-at-target";
        return res;
    }
    if (res.before != expectedCurrent) {
        res.reason = "unexpected-current-timing";
        return res;
    }

    bool rbOk = false;
    uint32_t underrun = 0u;
    const bool latched = x1eWriteTimingAtVblankEdge(ops, intfOff, target, false, &res.latchUs, &rbOk, &underrun);
    res.after = x1eReadTiming5(ops, intfOff);
    res.underrunMask |= underrun;

    if (!latched && res.latchUs == 0u && !rbOk) {
        res.reason = "vblank-window-timeout";
        return res;
    }

    if (!target90) {
        // Switching back to 60 Hz: verify latch, readback, and 300 ms cadence
        uint32_t m60 = 0u;
        ops.sleepMs(ops.ctx, 35u);
        res.underrunMask |= ops.rdMdp(ops.ctx, kMdpIntrStatOff) & kIntf5UnderrunBit;
        const bool measOk = x1eMeasureEdgeAlignedRate(ops, intfOff, 300u, 15u, &m60);
        res.measuredMilliHz = m60;
        res.underrunMask |= ops.rdMdp(ops.ctx, kMdpIntrStatOff) & kIntf5UnderrunBit;
        if (latched && rbOk && res.underrunMask == 0u && measOk && m60 >= 55000u && m60 <= 62000u) {
            res.ok = true;
            res.reason = "ok";
        } else if (!latched) {
            res.reason = "latch-timeout";
        } else if (!rbOk) {
            res.reason = "readback-mismatch";
        } else if (res.underrunMask != 0u) {
            res.reason = "underrun";
        } else {
            res.reason = "rate-out-of-range";
        }
        return res;
    }

    // 90 Hz verification: skip 2 transition frames, then measure 1 s edge-aligned rate
    const char *failReason = nullptr;
    if (!latched)
        failReason = "latch-timeout";
    else if (!rbOk)
        failReason = "readback-mismatch";
    else if (res.underrunMask != 0u)
        failReason = "underrun";

    if (!failReason) {
        ops.sleepMs(ops.ctx, 30u);
        res.underrunMask |= ops.rdMdp(ops.ctx, kMdpIntrStatOff) & kIntf5UnderrunBit;
        if (res.underrunMask != 0u) {
            failReason = "underrun";
        } else {
            const uint64_t irq0 = ops.irqCount ? ops.irqCount(ops.ctx) : 0ULL;
            const bool irqWasActive = ops.irqActive ? ops.irqActive(ops.ctx) : false;
            const bool measOk = x1eMeasureEdgeAlignedRate(ops, intfOff, 1000u, 85u, &res.measuredMilliHz);
            const uint64_t irq1 = ops.irqCount ? ops.irqCount(ops.ctx) : 0ULL;
            res.irqDelta = (irq1 >= irq0) ? (irq1 - irq0) : 0ULL;
            res.underrunMask |= ops.rdMdp(ops.ctx, kMdpIntrStatOff) & kIntf5UnderrunBit;

            if (res.underrunMask != 0u) {
                failReason = "underrun";
            } else if (irqWasActive && res.irqDelta < 70ULL) {
                failReason = "vsync-irq-stalled";
            } else if (!measOk || res.measuredMilliHz < minMilliHz || res.measuredMilliHz > maxMilliHz) {
                failReason = "rate-out-of-range";
            }
        }
    }

    if (!failReason) {
        res.ok = true;
        res.reason = "ok";
        return res;
    }

    // Auto-revert immediately in the same call back to the original 60 Hz timing
    res.reason = failReason;
    res.reverted = true;
    uint32_t revLatchUs = 0u;
    bool revRbOk = false;
    uint32_t revUnderrun = 0u;
    const bool revLatched = x1eWriteTimingAtVblankEdge(ops, intfOff, res.before, true, &revLatchUs, &revRbOk, &revUnderrun);
    res.after = x1eReadTiming5(ops, intfOff);
    ops.sleepMs(ops.ctx, 35u);
    uint32_t revMilliHz = 0u;
    const bool revMeasOk = x1eMeasureEdgeAlignedRate(ops, intfOff, 300u, 15u, &revMilliHz);
    res.revertMilliHz = revMilliHz;
    res.revertOk = revLatched && revRbOk && revMeasOk && (revMilliHz >= 55000u && revMilliHz <= 62000u);
    return res;
}

} // namespace x1e_dpu

#endif // X1E_DPU_TIMING_H
