// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AcerUsbIdle.h"
#include <cassert>
#include <vector>
using namespace acer_usb;
struct Fake {
    uint32_t status = 0x0e000e03;
    uint64_t ms = 1000;
    std::vector<std::pair<uint64_t, uint32_t>> links;
    uint32_t read() { return status; }
    void write(uint32_t v)
    {
        assert((v >> 16 & 1) && !(v & 2)); // link write strobe, never clears PED
        const uint32_t link = v >> 5 & 15;
        links.push_back({ms, link});
        status = (status & ~(15u << 5)) | link << 5;
    }
    uint64_t now() { return ms; }
    void wait(unsigned n) { ms += n; }
};
int main()
{
    Fake port; IdlePort idle;
    idle.use(port);
    port.ms += 60000; assert(!idle.tick(port, false, true, false) && port.links.empty()); // an endpoint runs
    idle.use(port);
    port.ms += 4999; assert(!idle.tick(port, false, true, true) && port.links.empty());
    port.ms += 1; assert(!idle.tick(port, true, true, true) && !idle.tick(port, false, false, true) && port.links.empty());
    assert(idle.tick(port, false, true, true) && linkState(port.status) == 3);
    port.ms += 500; assert(idle.tick(port, false, true, true) && port.links.size() == 1);
    // resume: 20 ms or more of signaling, then U0 and 10 ms or more of recovery
    const uint64_t before = port.ms; idle.use(port);
    assert(port.links.size() == 3 && port.links[1].second == 15 && port.links[2].second == 0);
    assert(port.links[2].first - port.links[1].first >= 20 && port.ms - port.links[2].first >= 10 && port.ms - before < 60);
    assert(linkState(port.status) == 0 && !idle.tick(port, false, true, true));
    // a request right after the suspend waits until the device has noticed it
    port.ms += 6000; assert(idle.tick(port, false, true, true)); const uint64_t down = port.ms; idle.use(port);
    assert(port.links[port.links.size() - 2].first - down >= 10);
    // unplugged or reset while down: nothing to resume
    port.ms += 6000; assert(idle.tick(port, false, true, true)); port.status = 0x0e0002a0; const auto n = port.links.size();
    assert(!idle.tick(port, false, true, true)); idle.use(port); assert(port.links.size() == n);
    // never touches a port that is empty, disabled or not in U0
    port.ms += 9000; for (uint32_t s : {0x0e0002a0u, 0x0e000e01u, 0x0e000e43u}) { port.status = s; assert(!idle.tick(port, false, true, true)); }
    assert(port.links.size() == n && idle.naps == 3);

    // configuration, control interface with its status endpoint, streaming interface with a video endpoint
    const std::vector<uint8_t> original = {
        9, 2, 46, 0, 2, 1, 0, 0x80, 250,
        9, 4, 0, 0, 1, 0x0e, 1, 0, 0,  7, 5, 0x87, 3, 16, 0, 7,  5, 0x25, 3, 16, 0,
        9, 4, 1, 1, 1, 0x0e, 2, 0, 0,  7, 5, 0x81, 5, 128, 0, 1};
    auto config = original;
    assert(hideStatus(config.data(), config.size()));
    auto expected = original; expected[13] = 0; expected[19] = expected[26] = 0xff;
    assert(config == expected && !hideStatus(config.data(), config.size()) && config == expected);
    config = original; assert(!hideStatus(config.data(), 9) && config == original); // the header alone, read first
    config[18] = 0; assert(!hideStatus(config.data(), config.size()));              // malformed: stops
}
