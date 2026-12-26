// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// The secure firmware checks an image with the crypto engine, and leaves it to the caller to keep the engine's way to
// memory open. A busy machine keeps it open by itself. On a quiet one the call fails or never returns, and takes the CPU
// it runs on with it. Linux holds a vote on that path around the same calls (qcom_scm_bw_enable).
// The memory at its end has a vote of its own all the time, see X1EMemoryVote.h.
namespace x1e_pas_bus {
struct Vote { const char *name; uint32_t on, off; };
// Encoding as in Linux bcm-voter.c: commit, valid, average << 14, peak. ACV takes bits instead of a bandwidth: 8 turns it on, 2 asks
// for its performance mode. Windows always holds both. Without the mode the CPUs get half of what the memory can do at its two
// highest clocks: reads by 12 threads 49 GB/s and with it 100, at 1555 and 2092 MHz the same with and without.
static constexpr uint32_t kFull = 0x60003fffu, kNone = 0x40000000u, kLeast = 0x60004001u, kFast = 0x6000000au;
static constexpr Vote kPath[] = {
    { "CE0", kFull, kNone },        // the engine
    { "SN3", kFull, kNone },        // second aggregate bus
    { "SN0", kFull, kLeast },       // system bus, which Linux never lets go of altogether
    { "ACV", kFast, kFast },
};
static constexpr unsigned kVotes = sizeof(kPath) / sizeof(kPath[0]); // one request takes four
static uint32_t gAddress[kVotes];
static uint32_t gFailed; // under the lock

static void hold(bool on)
{
    using namespace x1e_adsp_pas;
    uint32_t values[kVotes];
    for (unsigned i = 0; i < kVotes; ++i) values[i] = on ? kPath[i].on : kPath[i].off;
    X1ERpmhLockGuard guard(0);
    if (!guard.locked) return;
    const QcomRscLayout layout = qcom_rsc_layout(gRscW.rd32(0));
    constexpr unsigned kTcs = 1u;
    constexpr uint32_t bit = 1u << kTcs;
    QcomRpmhWrite writes[24]{};
    const unsigned n = qcom_rpmh_active_request(&layout, kTcs, gAddress, values, kVotes, writes, 24u);
    const uint32_t enabled = gRscW.rd32(kRscTcsOff);
    if (!(enabled & bit)) gRscW.wr32(kRscTcsOff, enabled | bit);
    gRscW.wr32(kRscTcsOff + layout.irq_clear, bit);
    for (unsigned i = 0; i < n; ++i) gRscW.wr32(kRscTcsOff + writes[i].offset, writes[i].value);
    bool done = false;
    for (unsigned t = 0; t < 2000u && !done; ++t) {
        done = gRscW.rd32(kRscTcsOff + layout.irq_status) & bit;
        if (!done) IODelay(5);
    }
    const unsigned m = qcom_rpmh_finish(&layout, kTcs, writes, 24u);
    for (unsigned i = 0; i < m; ++i) gRscW.wr32(kRscTcsOff + writes[i].offset, writes[i].value);
    if (!done) IOLog("[x1e-pas-bus] vote %s not answered (%u)\n", on ? "on" : "off", ++gFailed);
}

static void start(X1EPlatformShared *shared)
{
    using namespace x1e_adsp_pas;
    Window db{};
    if (!gRscW.open(kRscDrv2Phys, kRscSize) || !db.open(kCmdDbPhys, kCmdDbSize)) return;
    bool ok = false;
    if (uint8_t *copy = static_cast<uint8_t *>(IOMalloc(kCmdDbSize))) {
        for (uint64_t i = 0; i < kCmdDbSize; i += 4u) {
            const uint32_t w = db.rd32(i);
            memcpy(copy + i, &w, 4u);
        }
        ok = true;
        for (unsigned i = 0; i < kVotes; ++i) {
            QcomRpmhResource r{};
            ok = ok && qcom_cmd_db_find(copy, kCmdDbSize, kPath[i].name, &r) == 0;
            gAddress[i] = r.address;
        }
        IOFree(copy, kCmdDbSize);
    }
    db.close();
    if (ok) __atomic_store_n(&shared->loaderBusFn, hold, __ATOMIC_RELEASE);
    else IOLog("[x1e-pas-bus] crypto path not in the command database\n");
}
} // namespace x1e_pas_bus
