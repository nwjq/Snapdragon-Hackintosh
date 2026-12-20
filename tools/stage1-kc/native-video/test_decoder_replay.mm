// SPDX-License-Identifier: BSD-2-Clause-Patent
// macOS, no VPU or running daemon required. In this directory:
// clang++ -O1 -std=c++20 -fobjc-arc -framework Foundation -framework IOKit
//   -framework CoreMedia -framework CoreVideo -framework VideoToolbox
//   test_decoder_replay.mm -o /tmp/test-decoder && /tmp/test-decoder
#ifdef NDEBUG
#error This test requires assertions
#endif
#include <cassert>
#define main x1e_daemon_main
#include "daemon/x1e_vt_encoderd.mm"
#undef main
#include "X1EVpu33DecFixture.h"

namespace {
enum class Failure { Submit, Poll, Idle, Repeated, Late, Generic, Busy, Reopen, Invalidate };

struct Mock : x1e_vt_dec::IDecBridge {
    Failure failure;
    uint8_t uuid[16]{};
    x1e_vt_dec::DecoderSession session{7, 1, uuid, cc("avc1"), *this};
    X1EVtVpuDecOpenReq config{};
    uint32_t opens = 0, closes = 0, outputs = 0, cancels = 0, busy = 0;
    int32_t finish = 1;
    int replies[7]{};
    std::atomic<bool> ready{false}, done{false}, reopened{false};
    std::deque<uint64_t> submitted;
    std::vector<uint8_t> initial;
    explicit Mock(Failure f) : failure(f) {}

    void send(WireBuilder w) {
        WireHeader h{};
        assert(parseHeader(w.buf.data(), w.buf.size(), h));
        session.handleMessage(h, w.buf.data(), w.buf.size());
    }

    bool sendToGuest(uint32_t cid, const uint8_t *data, uint32_t n) override {
        WireHeader h{};
        assert(cid == 7 && parseHeader(data, n, h));
        WireParam p{};
        if (h.type == cc("dfrm")) {
            assert(h.request > 0 && h.request <= 6 && ++replies[h.request] == 1);
        } else if (h.type == cc("dfin")) {
            assert(findParam(data, n, cc(",err"), p));
            finish = int32_t(be32(p.value));
            done = true;
        } else if (h.type == cc("Dbuf") || h.type == cc("Demt")) {
            assert(findParam(data, n, cc(",frm"), p));
            const uint64_t token = be64(p.value);
            if (h.type == cc("Demt")) {
                assert(findParam(data, n, cc(",err"), p));
                if (be32(p.value)) ++cancels;
                else assert(token == ++outputs);
            }
            WireBuilder ack(h.type, kFlagReply, uuid, h.request);
            ack.s32(cc(",err"), 0);
            ack.uuid(cc(",uui"), uuid);
            uint32_t sid = 8;
            session.onGuestReply(h, ack.buf.data(), ack.buf.size(), &sid, 1);
        }
        return true;
    }

    bool decOpen(const X1EVtVpuDecOpenReq &req, uint32_t &slot) override {
        assert(opens == closes && opens < 2);
        if (++opens == 1) config = req;
        else {
            assert(memcmp(&config, &req, sizeof(req)) == 0);
            if (failure == Failure::Reopen) return false;
            reopened = true;
        }
        slot = opens;
        return true;
    }
    void decClose(uint32_t slot) override {
        assert(slot == ++closes && slot == opens);
        submitted.clear();
        if (failure == Failure::Invalidate && slot == 1)
            send(WireBuilder(cc("dinv"), 0, uuid, 22));
    }
    int decSubmit(uint32_t slot, const uint8_t *au, uint32_t len, uint64_t token) override {
        assert(slot == opens && len > 5);
        if (!ready) return 0;
        if (token == 1) {
            assert(au[4] == 0x67);
            if (initial.empty()) initial.assign(au, au + len);
            else assert(initial == std::vector<uint8_t>(au, au + len));
        }
        if (failure == Failure::Busy && !busy++) return 0;
        if (slot == 1 && failure == Failure::Submit && token == 2) return kDecSystemError;
        submitted.push_back(token);
        return 1;
    }
    int decPoll(uint32_t slot, X1EVtVpuDecPollResp &ev, uint32_t) override {
        if (failure == Failure::Idle && slot == 1 && !ready) return kDecSystemError;
        if (!ready || submitted.empty()) return 0;
        if (failure == Failure::Late && outputs) return kDecSystemError;
        if (failure == Failure::Repeated) return kDecSystemError;
        if (failure == Failure::Generic) return -1;
        if (slot == 1 && failure != Failure::Late && failure != Failure::Busy) {
            if (submitted.size() < 3) return 0;
            return kDecSystemError;
        }
        ev.token = submitted.front();
        submitted.pop_front();
        ev.raw_idx = 1;
        return 1;
    }
    bool decEmit(uint32_t, uint32_t surface, uint32_t, uint32_t) override { return surface == 8; }
    bool decDrain(uint32_t, bool) override { return true; }
    void run() {
        // Convert the existing Annex-B fixture to a format description and sample.
        const uint8_t *au = kX1EDecAvcAu;
        // The 320x240 fixture has SPS[4..26), PPS[30..35) and IDR[38..end).
        assert(au[4] == 0x67 && au[30] == 0x68 && au[38] == 0x65);
        std::vector<uint8_t> avc{1, au[5], au[6], au[7], 255, 225, 0, 22};
        avc.insert(avc.end(), au + 4, au + 26);
        avc.insert(avc.end(), {1, 0, 5});
        avc.insert(avc.end(), au + 30, au + 35);
        AtomVec fmt;
        fmt.begin(cc("avc1"));
        fmt.buf.resize(86);
        put32(fmt.buf.data() + 32, (X1E_DEC_FIX_WIDTH << 16) | X1E_DEC_FIX_HEIGHT);
        fmt.atom(cc("avcC"), avc.data(), avc.size());
        fmt.end(0);
        WireBuilder start(cc("dsta"), 0, uuid, 10);
        start.addPara(cc(",fds"), cc("=fds"), fmt.buf.data(), fmt.buf.size());
        send(start);
        auto wait = [](const std::atomic<bool> &flag) {
            for (int i = 0; i < 2000 && !flag; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            assert(flag);
        };
        if (failure == Failure::Idle) wait(reopened);
        std::vector<uint8_t> slice(4);
        slice.insert(slice.end(), au + 38, au + sizeof(kX1EDecAvcAu));
        put32(slice.data(), slice.size() - 4);
        AtomVec sample;
        sample.begin(cc("sbuf"));
        sample.atom(cc("sdat"), slice.data(), slice.size());
        sample.end(0);
        // Four immediate async replies, one waiting for credit, one synchronous.
        for (uint64_t token = 1; token <= 6; token++) {
            WireBuilder frame(cc("dfrm"), 0, uuid, token);
            frame.s64(cc(",frm"), token);
            frame.u32(cc(",dfl"), token == 6 ? 0 : 1);
            frame.sampleChunk(cc(",sbf"), sample.buf.data(), sample.buf.size());
            send(frame);
        }
        send(WireBuilder(cc("dfin"), 0, uuid, 11));
        ready = true;
        wait(done);
        session.stopSession();
        for (int i = 1; i <= 6; i++) assert(replies[i] == 1);
        bool ok = failure == Failure::Idle || failure == Failure::Poll ||
                  failure == Failure::Submit || failure == Failure::Busy;
        const bool retry = failure == Failure::Idle || failure == Failure::Submit ||
                           failure == Failure::Poll || failure == Failure::Reopen || failure == Failure::Repeated;
        assert(opens == (retry ? 2u : 1u));
        assert(closes == opens - (failure == Failure::Reopen));
        assert(outputs == (ok ? 6u : (failure == Failure::Late ? 1u : 0u)));
        if (ok) assert(!cancels && !finish);
        else assert(cancels && finish == x1e_vt_dec::kVtInvCancelled);
    }
};
}
int main() {
    @autoreleasepool {
        for (Failure f : {Failure::Submit, Failure::Poll, Failure::Idle, Failure::Repeated,
                          Failure::Late, Failure::Generic, Failure::Busy, Failure::Reopen, Failure::Invalidate}) {
            Mock(f).run();
        }
        puts("PASS replay, async credits, sync completion, cancellation, no retry after output");
    }
}
