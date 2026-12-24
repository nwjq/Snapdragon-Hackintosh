// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang -c ../stage1-kc/native-video/X1EVpu33Hfi.c -o /tmp/hfi.o
// clang++ -std=c++17 test-video-sleep.cpp /tmp/hfi.o -o /tmp/video && /tmp/video
#include "../stage1-kc/native-video/X1EVpu33Hfi.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

namespace x1e_vpu33 {
constexpr int kMaxSessions = 2, kMaxDecSessions = 2;
struct Session { bool active, inFlight, quarantined; };
Session *gDecSess[kMaxDecSessions];
struct EngineState {
    Session sess[kMaxSessions];
    X1EHfiQueueCtx qctx;
    bool sysReady, fwAuthed, fwBooted, ctrlInited, ucMapped, clocksUp, systemSuspended, idleOff;
    int sysErrCode, stage, lastErr;
    unsigned hdrId, pktId, mvs0Mhz;
    char detail[64];
    bool *lock;
    struct {
        unsigned ctrl, wfi;
        bool va;
        unsigned rd32(unsigned reg) { return reg == X1E_VPU_CTRL_STATUS ? ctrl : wfi; }
    } vpu;
} engine, *gVpuPtr = &engine;

std::string steps;
char fail;
int sendHfiMsgLocked(uint8_t *buf, unsigned n)
{
    steps += 'p';
    X1EHfiMsgHeader h;
    X1EHfiPacket pkt;
    assert(n == sizeof(h) + sizeof(pkt));
    memcpy(&h, buf, sizeof(h));
    memcpy(&pkt, buf + sizeof(h), sizeof(pkt));
    assert(!h.session_id && h.num_packets == 1 && pkt.type == X1E_HFI_CMD_POWER_COLLAPSE);
    if (fail != 'p') engine.vpu.ctrl = X1E_VPU_CTRL_PC_READY | 1;
    return 0;
}
bool powerOffVpuLocked(unsigned *, unsigned *) { steps += 'o'; return fail != 'o'; }
bool bringUpClocksWithFallback() {
    if (!engine.clocksUp) steps += 'c';
    return engine.clocksUp = fail != 'c';
}
bool voteRpmhVideoRails(bool on) { assert(on && *engine.lock); steps += 'v'; return true; }
int triggerCtrlInitLocked() { steps += 'i'; return fail == 'i' ? -110 : 0; }
bool reloadFails;
int resetVpuHardwareLocked(bool force)
{
    assert(force && engine.clocksUp && *engine.lock);
    steps += 'R';
    engine.sysReady = engine.fwAuthed = engine.fwBooted = engine.ctrlInited = engine.clocksUp = !reloadFails;
    return reloadFails ? -5 : 0;
}
int (*gIdleResume)(EngineState &);
void (*gIdleNote)();
unsigned gVideoIdleMs = 3000;
}

using namespace x1e_vpu33;
enum { QCOM_SCM_VAL };
unsigned qcom_scm_args(int, int, int, int) { return 2; }
struct Result { int x0, x1; };
Result scmCall4(int service, int call, int args, int on, int id, int, int) {
    assert(service == 1 && call == 10 && args == 2 && id == 0);
    steps += on ? 'r' : 's';
    return {0, steps.back() == fail ? -2 : 0};
}
bool x1e_sleep_enabled() { return true; }
void IODelay(unsigned) {}
void IOLog(const char *, ...) {}
struct Display {
    bool getProperty(const char *) { return true; }
    void setProperty(const char *, const char *) { assert(!*engine.lock || fail == 'q'); }
} display, *gX1EDisplay = &display;
struct Shared { unsigned systemSleeping; } shared;
bool IOLockTryLock(bool *p) { if (*p) return false; *p = true; return true; }
void IOLockLock(bool *p) { assert(!*p && (engine.systemSuspended || shared.systemSleeping)); *p = true; }
void IOLockUnlock(bool *p) { assert(*p); *p = false; }
Shared *x1ePlatformShared() { return &shared; }
using thread_call_param_t = void *;
using thread_call_t = void (*)(void *, void *);
enum { kMillisecondScale };
unsigned armed;
thread_call_t thread_call_allocate(thread_call_t f, void *) { return f; }
void thread_call_enter_delayed(thread_call_t, uint64_t) { ++armed; }
void thread_call_cancel_wait(thread_call_t) { armed = 0; }
void clock_interval_to_deadline(unsigned, int, uint64_t *t) { *t = 1; }
void clock_get_uptime(uint64_t *t) { *t = 1; }
void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t; }
#include "AcerVideoSleep.h"

static void testIdle()
{
    auto &s = acer_video::stats;
    X1EHfiQueueTable q = {};
    Session dec = {};
    bool held = false;
    auto fresh = [&] {
        engine = {};
        engine.lock = &held;
        engine.qctx.base_va = reinterpret_cast<uint8_t *>(&q);
        engine.sysReady = engine.fwAuthed = engine.fwBooted = engine.ctrlInited = true;
        engine.ucMapped = engine.clocksUp = true;
        engine.vpu = {X1E_VPU_CTRL_IDLE_MSG | 1, 1, true};
        s = {};
        steps.clear();
        fail = 0;
        gDecSess[1] = &dec;
        gIdleNote();
        assert(armed);
        armed = 0;
    };
    fresh();
    dec.active = true;
    acer_video::idleOff(nullptr, nullptr);
    assert(!engine.idleOff && !armed && steps.empty()); // a playing video is left alone
    dec.active = false;
    held = true;
    acer_video::idleOff(nullptr, nullptr);
    assert(armed && steps.empty());
    held = false;
    shared.systemSleeping = 1;
    acer_video::idleOff(nullptr, nullptr);
    assert(steps.empty());
    shared.systemSleeping = 0;
    acer_video::idleOff(nullptr, nullptr);
    assert(engine.idleOff && engine.systemSuspended && steps == "pso" && !held);
    acer_video::idleOff(nullptr, nullptr);
    acerVideoStandby(true);  // system sleep and wake leave it off
    acerVideoStandby(false);
    assert(engine.idleOff && steps == "pso");
    shared.systemSleeping = 1;
    assert(gIdleResume(engine) && steps == "pso");
    shared.systemSleeping = 0;
    fail = 'c'; // no clocks: the next session tries again
    assert(gIdleResume(engine) && engine.idleOff && s.errors == 1);
    fail = 'i'; // no answer: the firmware is loaded again, and the session goes on
    held = true;
    assert(!gIdleResume(engine) && !engine.idleOff && engine.sysReady && !engine.systemSuspended && s.errors == 1);
    held = false;
    assert(steps == "psoccriR" && s.exits == 1 && s.reloads == 1);
    fail = 0;
    engine.vpu.ctrl = X1E_VPU_CTRL_IDLE_MSG | 1;
    acer_video::idleOff(nullptr, nullptr); // and may go off again
    assert(engine.idleOff && steps == "psoccriRpso");
    fail = 'i';
    reloadFails = held = true; // not even that: the next session starts the block from nothing
    assert(gIdleResume(engine) && !engine.idleOff && !engine.sysReady && !engine.systemSuspended && s.errors == 2);
    reloadFails = held = false;
    fresh();
    fail = 'o'; // could not switch off: back in service at once
    acer_video::idleOff(nullptr, nullptr);
    assert(!engine.idleOff && engine.sysReady && s.errors == 1 && steps == "psocri");
    fresh();
    dec.active = true; // a paused video keeps the block up, its bus vote is repeated once
    acerVideoStandby(true);
    shared.systemSleeping = 1;
    acerVideoStandby(false);
    assert(steps == "v" && !held);
    engine.clocksUp = false;
    acerVideoStandby(false);
    shared.systemSleeping = 0;
    acerVideoStandby(false);
    assert(steps == "v" && !held);
    dec.active = false;
    fresh();
    gVideoIdleMs = 0;
    acer_video::idleOff(nullptr, nullptr);
    gIdleNote();
    assert(!armed && steps.empty());
    gVideoIdleMs = 3000;
}

int main()
{
    testIdle();
    auto &s = acer_video::stats;
    for (char scenario : std::string("0abdefghklmnqpsocri")) {
        X1EHfiQueueTable q = {};
        Session dec = {};
        bool held = false;
        engine = {};
        engine.lock = &held;
        engine.qctx.base_va = reinterpret_cast<uint8_t *>(&q);
        engine.sysReady = engine.fwAuthed = engine.fwBooted = engine.ctrlInited = true;
        engine.ucMapped = engine.clocksUp = true;
        engine.vpu = {X1E_VPU_CTRL_IDLE_MSG | 1, 1, true};
        s = {};
        steps.clear();
        fail = scenario;
        gDecSess[1] = &dec;
        switch (scenario) {
            case 'a': engine.sess[1].active = true; break;
            case 'b': engine.sess[0].inFlight = true; break;
            case 'd': dec.active = true; break;
            case 'e': dec.quarantined = true; break;
            case 'f': q.q_hdr[0].write_idx = 2; break;
            case 'g': q.q_hdr[1].read_idx = 1; break;
            case 'h': engine.sysReady = false; break;
            case 'k': engine.vpu.wfi = 0; break;
            case 'l': engine.vpu.ctrl |= 2; break;
            case 'm': engine.qctx.base_va = nullptr; break;
            case 'n': engine.sess[0].quarantined = true; break;
            case 'q': held = true; break;
        }
        acerVideoStandby(false);
        acerVideoStandby(true);
        if (held) { assert(scenario == 'q'); held = false; }
        if (s.entries) {
            assert(engine.systemSuspended && !engine.sysReady && steps == "pso");
            acerVideoStandby(true);
            acerVideoStandby(false);
            if (scenario == '0') assert(!s.errors && steps == "psocri");
            else {
                if (scenario == 'c') assert(s.errors == 1 && engine.systemSuspended && !s.exits);
                else assert(!s.errors && !engine.systemSuspended && s.reloads == 1);
                fail = 0;
                acerVideoStandby(false);
                if (scenario == 'c') assert(steps == "psoccri");
                if (scenario == 'r') assert(steps == "psocrR");
                if (scenario == 'i') assert(steps == "psocriR");
            }
            assert(engine.sysReady && s.entries == 1 && s.exits == 1);
        } else if (scenario == 's' || scenario == 'o') {
            assert(s.errors == 1 && !s.busy && !s.exits);
            assert(steps == (scenario == 's' ? "ps" : "psocri"));
        } else {
            assert(!s.errors && s.busy == 1 && steps == (scenario == 'p' ? "p" : ""));
        }
        assert(!held && !engine.systemSuspended);
        const auto before = steps;
        acerVideoStandby(false);
        assert(steps == before);
    }
}
