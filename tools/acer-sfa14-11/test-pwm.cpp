// SPDX-License-Identifier: MIT
// Build on the control Mac with clang++ -std=c++17.
#include <cassert>
#include <cstdint>
#define ACER_PWM_TEST 1
#include "AcerPwm.h"

int main()
{
    using namespace acer_pwm;
    assert(matches(0x101eb00, 0, 0x1eb));
    assert(!matches(0x101eb00, 1, 0x1eb));
    assert(!matches(0x100eb00, 0, 0x1eb));
    assert(sourceForPower(false) == 0 && sourceForPower(true) == 0x82);
    assert(duty(0, false) == 511 && duty(kMax, false) == 511);
    assert(duty(0, true) < 511 && duty(kMax, true) == 0);
    assert(duty(kStart, true) == 374);
    assert(duty(UINT16_MAX, true) == 0);
    for (unsigned i = 0; i <= kMax; ++i) {
        assert(rampDuty(i, 0) == 511 && rampDuty(i, 10) == duty(i, true));
        for (unsigned step = 1; step <= 10; ++step)
            assert(rampDuty(i, step - 1) >= rampDuty(i, step));
    }
    for (unsigned i = 1; i <= kMax; i++) {
        auto prev = duty(i-1, true);
        auto curr = duty(i, true);
        assert(prev >= curr && prev - curr <= 1);
    }
}
