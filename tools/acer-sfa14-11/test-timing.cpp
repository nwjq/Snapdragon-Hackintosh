// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EDpuTiming.h"
#include <cassert>
#include <map>

using namespace x1e_dpu;
static constexpr uint32_t i = kDpuIntf5Off;
static constexpr uint32_t l = kEdpLinkOff;
static std::map<uint32_t, uint32_t> mdp, edp;
static uint64_t ns;
static unsigned writes;
static bool stuck60;

static uint32_t readMdp(void *, uint32_t off) {
    if (off == i + kIntfFrameCnt || off == i + kIntfLineCnt) {
        uint32_t lines = stuck60 ? 3300 : mdp[i + kIntfVsyncPerF0] / 1360;
        uint64_t line = ns * 198000 / 1000000000;
        return off == i + kIntfFrameCnt ? line / lines : line % lines;
    }
    return mdp[off];
}

int main() {
    // Raw 60 Hz values from the SFA14-11 GOP, independent of boeTiming().
    mdp = {{i + kIntfTeEn, 1}, {i + kIntfCfg, 0x800000},
           {i + kIntfHsyncCtl, 0x5500010}, {i + kIntfVsyncPwF0, 0x1a90},
           {i + kIntfVsyncPerF0, 0x447b40}, {i + kIntfDispVStartF0, 0x234790},
           {i + kIntfDispVEndF0, 0x447b3f}};
    edp = {{kEdpHwVerOff, 0x10040001}, {l + kEdpLinkActiveHvOff, 0x6400a00},
           {l + kEdpLinkTotalHvOff, 0xce40aa0}, {l + kEdpLinkStartHvOff, 0x2f0070}};
    X1EDpuTimingOps ops = {
        nullptr, readMdp,
        [](void *, uint32_t reg, uint32_t v) {
            ++writes;
            if (reg != kDpuCtl0Off + kCtlFlushOff) mdp[reg] = v;
        },
        [](void *, uint32_t reg) { return edp[reg]; },
        [](void *, uint32_t reg, uint32_t v) { ++writes; edp[reg] = v; },
        [](void *) { return ns; },
        [](void *, uint32_t us) { ns += 1000ULL * us; },
        [](void *, uint32_t ms) { ns += 1000000ULL * ms; },
        [](void *) {}, [](void *) {}, nullptr, nullptr
    };
    uint32_t rates[2] = {};
    assert(x1eBuildPanelTimings(60, false, false, 60, rates, 2) == 1);
    assert(x1eBuildPanelTimings(60, true, false, 60, rates, 2) == 2);
    assert(rates[0] == 60 && rates[1] == 120);
    auto change = [&](bool high) {
        return x1eSwitchDpuEdpTiming(ops, i, high, 119500, 120500);
    };
    edp[l + kEdpLinkActiveHvOff]++;
    assert(!change(true).ok && writes == 0);
    edp[l + kEdpLinkActiveHvOff]--;
    assert(change(true).ok);
    assert(mdp[i + kIntfVsyncPerF0] == 1360 * 1650);
    assert(edp[l + kEdpLinkTotalHvOff] == ((1650u << 16) | 2720u));
    assert(change(false).ok && x1eReadTiming5(ops, i) == kTiming60);
    stuck60 = true;
    auto rollback = change(true);
    assert(!rollback.ok && rollback.reverted && rollback.revertOk);
    assert(x1eReadTiming5(ops, i) == kTiming60);
}
