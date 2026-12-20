// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AcerAdspStandby.h"
#include <cassert>
#include <cstring>

static unsigned delays, received;
static void pauseTx(uint32_t us) { assert(us == 50); ++delays; }
static void receive(void *, QcomGlinkChannel *, const uint8_t *data, uint32_t length)
{
    const uint32_t expected[] = {24, 1, 1, received % 2 == 0 ? 1u : 0u, 0, 0};
    assert(length == sizeof(expected) && !memcmp(data, expected, length));
    ++received;
}

int main()
{
    QcomGlink host{}, dsp{};
    uint32_t ah = 0, at = 0, bh = 0, bt = 0;
    uint8_t a[512]{}, b[512]{}, rx[64]{};
    QcomGlinkFifo tx{&ah, &at, a, sizeof(a)}, back{&bh, &bt, b, sizeof(b)};
    qcom_glink_init(&host, tx, back, nullptr, nullptr);
    qcom_glink_init(&dsp, back, tx, nullptr, nullptr);
    auto pump = [&]() {
        for (int i = 0; i < 8; ++i) {
            assert(qcom_glink_poll(&dsp) >= 0);
            assert(qcom_glink_poll(&host) >= 0);
        }
    };
    acer_dsp::PowerLimits limits;
    limits.attach(host);
    pump();
    assert(limits.notify(host, true, pauseTx) && !limits.pending && !delays);
    assert(!limits.notify(host, false, pauseTx));
    const QcomGlinkClient peer = {nullptr, receive};
    assert(qcom_glink_channel(&dsp, "APPS_ADSP_PWR_LMTS_GLINK_PORT", sizeof(rx), 1,
                              rx, &peer, nullptr, 1));
    pump();
    assert(limits.notify(host, true, pauseTx) && limits.pending);
    assert(!limits.notify(host, true, pauseTx));
    // No buffer returned yet. The same exit can be retried without a
    // second entry request or waiting indefinitely in the sleep handler.
    assert(limits.notify(host, false, pauseTx) && limits.pending);
    assert(delays == 40 && limits.exitRc == QcomGlinkAgain);
    pump();
    assert(limits.notify(host, false, pauseTx) && !limits.pending);
    assert(!limits.notify(host, false, pauseTx));
    pump();
    for (unsigned i = 0; i < 32; ++i) {
        assert(limits.notify(host, true, pauseTx) && limits.pending);
        pump();
        assert(limits.notify(host, false, pauseTx) && !limits.pending);
        pump();
    }
    assert(received == 66 && limits.entries == 33 && limits.exits == 33);
}
