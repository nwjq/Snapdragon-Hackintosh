// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Memory clock votes. The firmware of this family can refuse the CPUCP memory governor (SCMI protocol 0x80), and nothing else
// lowers what the boot chain and the NPU loader asked for, so the memory ran at its top clock for good. The CPU governor
// votes the two bus clock managers in front of the memory instead: SH0 (system cache) and MC0 (memory controller).
// Encoding as in Linux bcm-voter.c: peak kB/s * width / bus width * 1000 / unit, both from the command database.
namespace x1e_memory_vote {
static QcomRpmhResource gSh0, gMc0;
static struct Unit { uint32_t unit, width; } gUnit[2];
static int gState; // 0 not looked up, 1 usable, -1 missing
static uint32_t gFixedMhz, gVotedMhz, gEpoch, gVotes, gFailed;
static uint64_t gRetryAt; // the last vote got no answer, so the memory may still run at another clock

static bool lookup()
{
    using namespace x1e_adsp_pas;
    if (gState) return gState > 0;
    Window db{};
    if (!gRscW.open(kRscDrv2Phys, kRscSize) || !db.open(kCmdDbPhys, kCmdDbSize)) return false;
    uint8_t *copy = static_cast<uint8_t *>(IOMalloc(kCmdDbSize));
    if (copy) {
        for (uint64_t i = 0; i < kCmdDbSize; i += 4u) {
            const uint32_t w = db.rd32(i);
            memcpy(copy + i, &w, 4u);
        }
        bool ok = qcom_cmd_db_find(copy, kCmdDbSize, "SH0", &gSh0) == 0 &&
                  qcom_cmd_db_find(copy, kCmdDbSize, "MC0", &gMc0) == 0;
        const QcomRpmhResource *r[2] = { &gSh0, &gMc0 };
        for (unsigned i = 0; ok && i < 2u; ++i) { // auxiliary data: le32 unit, le16 width, u8 clock domain
            gUnit[i] = { r[i]->levels[0] | static_cast<uint32_t>(r[i]->levels[1]) << 16, r[i]->levels[2] };
            ok = r[i]->level_count >= 3u && gUnit[i].unit && gUnit[i].width;
        }
        gState = ok ? 1 : -1;
        IOFree(copy, kCmdDbSize);
    }
    db.close();
    return gState > 0;
}

static uint32_t encode(uint32_t mhz, unsigned which)
{
    const uint64_t bus = which ? 4u : 16u;                          // bytes per clock of the node
    const uint64_t y = (static_cast<uint64_t>(mhz) * 4000000u * gUnit[which].width) / bus / gUnit[which].unit;
    const uint32_t vote = y > 0x3fffu ? 0x3fffu : static_cast<uint32_t>(y ? y : 1u);
    // The firmware adds up the averages of all voters and takes the highest peak. This vote is a clock, so it goes into the
    // peak only: as an average it came on top of the GPU's and drove the memory one or two operating points too high.
    return 1u << 30 | 1u << 29 | vote;
}

// Thread context. Returns without waiting for the memory controller beyond the two milliseconds of a normal switch.
static void set(uint32_t mhz)
{
    using namespace x1e_adsp_pas;
    if (!lookup()) return;
    X1ERpmhLockGuard guard(0);
    if (!guard.locked) return;
    const uint32_t epoch = __atomic_load_n(&guard.shared->memoryVoteEpoch, __ATOMIC_ACQUIRE);
    if (gRetryAt ? mach_absolute_time() < gRetryAt : mhz == gVotedMhz && epoch == gEpoch) return;
    const uint32_t addrs[2] = { gSh0.address, gMc0.address }, vals[2] = { encode(mhz, 0u), encode(mhz, 1u) };
    const QcomRscLayout layout = qcom_rsc_layout(gRscW.rd32(0));
    constexpr unsigned kTcs = 1u;
    constexpr uint32_t bit = 1u << kTcs;
    QcomRpmhWrite writes[16]{};
    const unsigned n = qcom_rpmh_active_request(&layout, kTcs, addrs, vals, 2u, writes, 16u);
    const uint32_t enabled = gRscW.rd32(kRscTcsOff);
    if (!(enabled & bit)) gRscW.wr32(kRscTcsOff, enabled | bit);
    gRscW.wr32(kRscTcsOff + layout.irq_clear, bit);
    for (unsigned i = 0; i < n; ++i) gRscW.wr32(kRscTcsOff + writes[i].offset, writes[i].value);
    bool done = false;
    for (unsigned t = 0; t < 400u && !done; ++t) {
        done = gRscW.rd32(kRscTcsOff + layout.irq_status) & bit;
        if (!done) IODelay(5);
    }
    const unsigned m = qcom_rpmh_finish(&layout, kTcs, writes, 16u);
    for (unsigned i = 0; i < m; ++i) gRscW.wr32(kRscTcsOff + writes[i].offset, writes[i].value);
    ++gVotes;
    if (!done) {
        if (++gFailed <= 20u) IOLog("[x1e-power] no answer to the vote for %u MHz of memory clock, %u of %u\n", mhz, gFailed, gVotes);
        clock_interval_to_deadline(100, NSEC_PER_MSEC, &gRetryAt);
    } else {
        gRetryAt = 0;
    }
    gVotedMhz = mhz;
    gEpoch = epoch;
}

static int sysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
    int value = static_cast<int>(gVotedMhz);
    const int error = sysctl_handle_int(oidp, &value, 0, req);
    if (error || !req->newptr) return error;
    if (value < 0 || value > 4224) return EINVAL;
    __atomic_store_n(&gFixedMhz, static_cast<uint32_t>(value), __ATOMIC_RELAXED);
    return 0;
}
} // namespace x1e_memory_vote
SYSCTL_OID_MANUAL(_debug, OID_AUTO, x1e_memory_mhz, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0,
                  x1e_memory_vote::sysctl, "I", "Memory clock the CPU asks for in MHz. Write 0 for automatic, else a fixed value");
