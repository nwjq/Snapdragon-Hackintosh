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
// RPMh has valid all-zero rows before the first platform collapse.
// Missing or unstable rows must remain distinguishable from zero residency.
template<class Read>
static inline Sample rpmSample(Read read, unsigned row, uint64_t now)
{
    constexpr uint32_t tags[] = {0x64736f61, 0x64737863, 0x20726464}; // aosd, cxsd, ddr
    if (row >= 3 || !now) return {};
    const unsigned base = 0x48 + row * 32;
    if (read(base) != tags[row]) return {};
    auto ticks = [&](unsigned off) {
        const uint64_t hi = read(base + off + 4);
        return (hi << 32) | read(base + off);
    };
    auto snapshot = [&]() -> Raw {
        return {read(base + 4), ticks(8), ticks(16), ticks(24)};
    };
    const auto r = snapshot();
    if (!r.same(snapshot())) return {};
    if (!r.count && !r.entered && !r.exited && !r.accumulated) return {now, 0, 0};
    return sample(r, now);
}
static inline Interval interval(Sample a, Sample b, uint64_t hz)
{
    if (!hz || !a.now || b.now <= a.now || b.count < a.count || b.total < a.total) return {};
    const uint64_t span = b.now - a.now, sleep = b.total - a.total;
    if (sleep > span || span > UINT64_MAX / 1000u) return {};
    return {span * 1000u / hz, sleep * 1000u / hz, b.count - a.count};
}

#ifndef ACER_DSP_HOST_TEST
// X1E80100 APPS RSC DRV-2 has three active, two sleep and two wake TCSes.
// Read enable masks only. Old command data in disabled slots is not a vote.
static void platformSleep(bool enter)
{
    using namespace x1e_adsp_pas;
    static Window stats;
    static Sample start[3];
    static uint32_t masks[4], config;
    static bool armed;
    if (enter) {
        armed = false;
        if (!stats.open(0x0c3f0000ULL, 0x400)) return;
        X1ERpmhLockGuard guard(0);
        config = 0;
        for (auto &mask : masks) mask = UINT32_MAX;
        if (guard.locked && gRscW.va) {
            const auto layout = qcom_rsc_layout(gRscW.rd32(0));
            config = gRscW.rd32(0x0c);
            if (((config >> 12) & 63u) >= 7 && (config >> 27)) {
                for (unsigned i = 0; i < 4; ++i)
                    masks[i] = gRscW.rd32(kRscTcsOff + (3 + i) * layout.tcs_stride + layout.cmd_enable);
            }
        }
    } else if (!armed) return;
    const auto read = [](unsigned off) { return stats.rd32(off); };
    const uint64_t now = __builtin_arm_rsr64("CNTVCT_EL0");
    const uint64_t hz = __builtin_arm_rsr64("CNTFRQ_EL0");
    Interval d[3]{};
    unsigned valid = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const auto current = rpmSample(read, i, now);
        if (enter) start[i] = current;
        else {
            d[i] = interval(start[i], current, hz);
            if (d[i].windowMs) valid |= 1u << i;
        }
    }
    armed = enter;
    if (enter) return;
    char line[280];
    snprintf(line, sizeof(line),
             "valid=%#x ms=%llu aosd_ms=%llu cxsd_ms=%llu ddr_ms=%llu entries=%u/%u/%u "
             "cfg=%#x sleep_en=%#x/%#x wake_en=%#x/%#x",
             valid, d[0].windowMs, d[0].idleMs, d[1].idleMs, d[2].idleMs,
             d[0].entries, d[1].entries, d[2].entries, config, masks[0], masks[1], masks[2], masks[3]);
    gX1EDisplay->setProperty("AcerPlatformSleep", line);
}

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
        if (before.same(snapshot())) {
            // A subsystem that has never gone down publishes zeros. That is a valid start of an interval.
            if (!before.count && !before.entered && !before.exited && !before.accumulated) return {now, 0, 0};
            return sample(before, now);
        }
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

// Sleep can lower the bus votes of the CPU subsystem (debug.x1e_sleep_rpmh_mask). The wake set then restores the votes of the
// boot chain, and the governor votes only when its clock or the epoch changes. Repeat its last vote before anything needs it.
static void acerMemoryVoteAgain()
{
    auto *shared = x1ePlatformShared();
    const uint32_t mhz = __atomic_load_n(&x1e_memory_vote::gVotedMhz, __ATOMIC_RELAXED);
    if (!shared || !mhz) return;
    __atomic_fetch_add(&shared->memoryVoteEpoch, 1u, __ATOMIC_ACQ_REL);
    x1e_memory_vote::set(mhz);
}

static void acerDspStandby(bool enter)
{
    static acer_dsp::Sample adsp{}, cdsp{}, apss{};
    if (!enter) acerMemoryVoteAgain();
    if (!gX1EBattSmemMap || !gX1EDisplay || !gX1EDisplay->getProperty("AcerPanel")) return;
    acer_dsp::platformSleep(enter);
    QcomSmem smem{reinterpret_cast<volatile uint8_t *>(gX1EBattSmemMap->getVirtualAddress()),
                  x1e_adsp_survey::kSmemSize};
    // Qualcomm SMEM sleep stats, ADSP (2,606) and CDSP (5,607).
    const auto audio = acer_dsp::read(smem, 2, 606);
    const auto compute = acer_dsp::read(smem, 5, 607);
    // The CPU complex itself (any host, 631). Zero entries mean the system state was never reached.
    const auto cores = acer_dsp::read(smem, QCOM_SMEM_HOST_GLOBAL, 631);
    if (enter) {
        adsp = audio;
        cdsp = compute;
        apss = cores;
        return;
    }
    const uint64_t hz = __builtin_arm_rsr64("CNTFRQ_EL0");
    const auto a = acer_dsp::interval(adsp, audio, hz);
    const auto c = acer_dsp::interval(cdsp, compute, hz);
    const auto p = acer_dsp::interval(apss, cores, hz);
    adsp = cdsp = apss = {};
    char line[280];
    snprintf(line, sizeof(line),
             "adsp_ms=%llu adsp_idle_ms=%llu adsp_entries=%u cdsp_ms=%llu cdsp_idle_ms=%llu cdsp_entries=%u "
             "apss_ms=%llu apss_idle_ms=%llu apss_entries=%u apss_total=%u",
             a.windowMs, a.idleMs, a.entries, c.windowMs, c.idleMs, c.entries, p.windowMs, p.idleMs, p.entries, cores.count);
    gX1EDisplay->setProperty("AcerDspSleep", line);
}
#endif
