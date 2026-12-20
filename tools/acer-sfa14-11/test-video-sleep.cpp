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
    bool sysReady, fwAuthed, fwBooted, ctrlInited, ucMapped, clocksUp, systemSuspended;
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
int triggerCtrlInitLocked() { steps += 'i'; return fail == 'i' ? -110 : 0; }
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
struct Display {
    bool getProperty(const char *) { return true; }
    void setProperty(const char *, const char *) { assert(!*engine.lock || fail == 'q'); }
} display, *gX1EDisplay = &display;
bool IOLockTryLock(bool *p) { if (*p) return false; *p = true; return true; }
void IOLockLock(bool *p) { assert(!*p && engine.systemSuspended); *p = true; }
void IOLockUnlock(bool *p) { assert(*p); *p = false; }
#include "AcerVideoSleep.h"

int main()
{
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
                assert(s.errors == 1 && engine.systemSuspended && !s.exits);
                fail = 0;
                acerVideoStandby(false);
                if (scenario == 'c') assert(steps == "psoccri");
                if (scenario == 'r') assert(steps == "psocrri");
                if (scenario == 'i') assert(steps == "psocrii");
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
