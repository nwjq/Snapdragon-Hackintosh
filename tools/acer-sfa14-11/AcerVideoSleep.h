// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Use the existing Iris engine, queues and clock sequencing. Only the
// two video islands can be collapsed here. Display shares MXC/MMCX.
namespace acer_video {
using namespace x1e_vpu33;

struct Stats {
    unsigned entries, exits, busy, errors;
    uint32_t ctrl, wfi, codec, controller;
    // Only the system power callback changes phase. The general engine
    // checks systemSuspended under its own lock on every new session.
    enum Phase { Running, RemoteStopped, Off, Restarting } phase;
    const char *skip;
    int result;
};
static Stats stats;

static bool empty(EngineState &engine)
{
    for (unsigned i = 0; i < kMaxSessions; ++i) {
        auto &s = engine.sess[i];
        if (s.active || s.inFlight || s.quarantined) return false;
    }
    for (unsigned i = 0; i < kMaxDecSessions; ++i)
        if (gDecSess[i] && (gDecSess[i]->active || gDecSess[i]->quarantined)) return false;
    const auto *table = reinterpret_cast<volatile X1EHfiQueueTable *>(engine.qctx.base_va);
    if (!table) return false;
    for (unsigned i = X1E_HFI_Q_CMD; i <= X1E_HFI_Q_MSG; ++i)
        if (table->q_hdr[i].read_idx != table->q_hdr[i].write_idx) return false;
    return true;
}

static bool idle(EngineState &engine)
{
    stats.ctrl = engine.vpu.rd32(X1E_VPU_CTRL_STATUS);
    stats.wfi = engine.vpu.rd32(X1E_VPU_TZ_CPU_STATUS);
    return (stats.wfi & 1u) && !(stats.ctrl & X1E_VPU_CTRL_ERR_MASK);
}

static bool prepare(EngineState &engine)
{
    if (!idle(engine)) return false;
    if (stats.ctrl & X1E_VPU_CTRL_PC_READY) return true;
    if (!(stats.ctrl & X1E_VPU_CTRL_IDLE_MSG)) return false;

    uint8_t packet[128] = {};
    X1EHfiBuilder b;
    x1e_hfi_msg_begin(&b, packet, sizeof(packet), 0, engine.hdrId++);
    x1e_hfi_msg_add(&b, X1E_HFI_CMD_POWER_COLLAPSE, X1E_HFI_HOST_FLAG_NONE,
                    X1E_HFI_PAYLOAD_NONE, X1E_HFI_PORT_NONE, engine.pktId++, nullptr, 0);
    if (sendHfiMsgLocked(packet, x1e_hfi_msg_finish(&b))) return false;
    for (unsigned i = 0; i < 20; ++i) {
        IODelay(250);
        if (idle(engine) && (stats.ctrl & X1E_VPU_CTRL_PC_READY)) return true;
    }
    return false;
}

// SCM BOOT SET_REMOTE_STATE, remote 0 (video).
static int remote(bool resume)
{
    auto r = scmCall4(0x01u, 0x0au, qcom_scm_args(2, QCOM_SCM_VAL, QCOM_SCM_VAL, 0),
                      resume ? 1 : 0, 0, 0, 0);
    return r.x0 ? static_cast<int>(r.x0) : static_cast<int32_t>(r.x1);
}

static int restore(EngineState &engine)
{
    if (!bringUpClocksWithFallback()) return -5;
    if (stats.phase != Stats::Restarting) {
        const int rc = remote(true);
        if (rc) return rc;
        stats.phase = Stats::Restarting;
    }
    // The firmware retains the HFI rings. Reconnect, without a new SYS_INIT.
    const int err = triggerCtrlInitLocked();
    if (err) return err;
    engine.fwBooted = engine.sysReady = true;
    engine.lastErr = 0;
    engine.stage = 20;
    engine.systemSuspended = false;
    strlcpy(engine.detail, "READY after wake", sizeof(engine.detail));
    stats.phase = Stats::Running;
    if (stats.exits != stats.entries) ++stats.exits; // Exclude partial entry rollbacks.
    return 0;
}

static int suspend(EngineState &engine)
{
    if (stats.errors || !engine.sysReady || !engine.fwAuthed || !engine.fwBooted ||
        !engine.ctrlInited || !engine.ucMapped || !engine.clocksUp ||
        engine.sysErrCode || !engine.vpu.va) {
        stats.skip = "state";
        return 0;
    }
    if (!empty(engine)) {
        stats.skip = "session";
        return 0;
    }
    if (!prepare(engine)) {
        stats.skip = "firmware";
        return 0;
    }
    const int rc = remote(false);
    if (rc) return rc;
    stats.phase = Stats::RemoteStopped;
    engine.systemSuspended = true;
    engine.sysReady = false;
    const bool off = powerOffVpuLocked(&stats.controller, &stats.codec);
    engine.clocksUp = engine.ctrlInited = engine.fwBooted = false;
    engine.mvs0Mhz = 0;
    if (!off) {
        const int recover = restore(engine);
        return recover ? recover : -5;
    }
    stats.phase = Stats::Off;
    ++stats.entries;
    return 0;
}
}

static void acerVideoStandby(bool enter)
{
    auto &s = acer_video::stats;
    using Stats = acer_video::Stats;
    if (enter != (s.phase == Stats::Running)) return;
    if (enter && (!gX1EDisplay || !gX1EDisplay->getProperty("AcerPanel") || !x1e_sleep_enabled())) return;
    auto *p = __atomic_load_n(&x1e_vpu33::gVpuPtr, __ATOMIC_ACQUIRE);
    if (!p || !p->lock) return;
    s.skip = nullptr;
    if (enter) {
        s.ctrl = s.wfi = s.codec = s.controller = 0;
        s.result = 0;
        if (!IOLockTryLock(p->lock)) {
            s.skip = "lock";
        } else {
            s.result = acer_video::suspend(*p);
            IOLockUnlock(p->lock);
        }
    } else {
        IOLockLock(p->lock);
        s.result = acer_video::restore(*p);
        IOLockUnlock(p->lock);
    }
    if (s.skip) ++s.busy;
    if (s.result) ++s.errors;
    if (!gX1EDisplay) return;
    char buf[200];
    snprintf(buf, sizeof(buf),
             "pending=%u entries=%u exits=%u busy=%u errors=%u rc=%d skip=%s ctrl=%#x wfi=%#x codec=%#x controller=%#x",
             s.phase != Stats::Running, s.entries, s.exits, s.busy, s.errors, s.result,
             s.skip ? s.skip : "-", s.ctrl, s.wfi, s.codec, s.controller);
    gX1EDisplay->setProperty("AcerVideoSleep", buf);
}
