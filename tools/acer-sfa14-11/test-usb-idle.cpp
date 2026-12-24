// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AcerUsbIdle.h"
#include <cassert>
#include <vector>
using namespace acer_usb;
int main()
{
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
