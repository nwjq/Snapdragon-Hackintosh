// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Qualcomm shared sleep statistics, two snapshots per sleep. Count an
// interval already in progress when an edge is sampled, even across a
// whole night with no new entries. All timestamps use the system counter.
namespace acer_dsp {
struct Raw {
    uint32_t count;
    uint64_t entered, exited, accumulated;
    bool same(const Raw &other) const {
        return count == other.count && entered == other.entered && exited == other.exited &&
               accumulated == other.accumulated;
    }
};

struct Sample {
    uint64_t now, total;
    uint32_t count;
};
static inline Sample sample(const Raw &raw, uint64_t now)
{
    if (!raw.count || !raw.entered || raw.entered > now || raw.exited > now) return {};
    uint64_t total = raw.accumulated;
    if (raw.entered > raw.exited) {
        const uint64_t open = now - raw.entered;
        if (UINT64_MAX - total < open) return {};
        total += open;
    }
    return {now, total, raw.count};
}

struct Interval {
    uint64_t windowMs, idleMs;
    uint32_t entries;
};
static inline Interval interval(Sample a, Sample b, uint64_t hz)
{
    if (!hz || !a.now || b.now <= a.now || b.count < a.count || b.total < a.total) return {};
    const uint64_t span = b.now - a.now, sleep = b.total - a.total;
    if (sleep > span || span > UINT64_MAX / 1000u) return {};
    return {span * 1000u / hz, sleep * 1000u / hz, b.count - a.count};
}

#ifndef ACER_DSP_HOST_TEST
static inline Sample read(const QcomSmem &smem, uint16_t host, uint16_t item)
{
    QcomSmemPartition part{};
    uint32_t off = 0, len = 0;
    if (qcom_smem_partition(&smem, QCOM_SMEM_HOST_APPS, host, &part) ||
        qcom_smem_find(&smem, &part, item, &off, &len)) {
        if (qcom_smem_partition(&smem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &part) ||
            qcom_smem_find(&smem, &part, item, &off, &len)) return {};
    }
    if (len < 32 || smem.size < 32 || off > smem.size - 32 || (off & 3u)) return {};
    // SMEM must be read as aligned 32-bit words on this mapping.
    auto ticks = [&](uint32_t pos) {
        const uint64_t hi = qcom_smem_read32(&smem, off + pos + 4u);
        return hi << 32u | qcom_smem_read32(&smem, off + pos);
    };
    auto snapshot = [&]() -> Raw {
        return {qcom_smem_read32(&smem, off + 4), ticks(8), ticks(16), ticks(24)};
    };
    for (unsigned n = 0; n < 3; ++n) {
        const auto before = snapshot();
        __asm__ volatile("isb" ::: "memory");
        const uint64_t now = __builtin_arm_rsr64("CNTVCT_EL0");
        if (before.same(snapshot())) return sample(before, now);
    }
    return {};
}
#endif
}

#ifndef ACER_DSP_HOST_TEST
static void acerAdspStandby(bool enter)
{
    if (!gX1EBattLock || !gX1EDisplay || !gX1EDisplay->getProperty("AcerPanel")) return;
    if (enter && !x1e_sleep_enabled()) return;
    auto &p = gAcerPowerLimits;
    char line[124]{};
    IOLockLock(gX1EBattLock);
    if (gX1EBattRunning && p.notify(gX1EGlink, enter, x1eAuxDelayUs))
        snprintf(line, sizeof(line), "entries=%u exits=%u enterRc=%d exitRc=%d pending=%u",
                 p.entries, p.exits, p.enterRc, p.exitRc, p.pending);
    IOLockUnlock(gX1EBattLock);
    if (line[0]) gX1EDisplay->setProperty("AcerAdspStandby", line);
}

static void acerDspStandby(bool enter)
{
    static acer_dsp::Sample adsp{}, cdsp{};
    if (!gX1EBattSmemMap || !gX1EDisplay || !gX1EDisplay->getProperty("AcerPanel")) return;
    QcomSmem smem{reinterpret_cast<volatile uint8_t *>(gX1EBattSmemMap->getVirtualAddress()),
                  x1e_adsp_survey::kSmemSize};
    // Qualcomm SMEM sleep stats, ADSP (2,606) and CDSP (5,607).
    const auto audio = acer_dsp::read(smem, 2, 606);
    const auto compute = acer_dsp::read(smem, 5, 607);
    if (enter) {
        adsp = audio;
        cdsp = compute;
        return;
    }
    const uint64_t hz = __builtin_arm_rsr64("CNTFRQ_EL0");
    const auto a = acer_dsp::interval(adsp, audio, hz);
    const auto c = acer_dsp::interval(cdsp, compute, hz);
    adsp = cdsp = {};
    char line[200];
    snprintf(line, sizeof(line),
             "adsp_ms=%llu adsp_idle_ms=%llu adsp_entries=%u cdsp_ms=%llu cdsp_idle_ms=%llu cdsp_entries=%u",
             a.windowMs, a.idleMs, a.entries, c.windowMs, c.idleMs, c.entries);
    gX1EDisplay->setProperty("AcerDspSleep", line);
}
#endif
