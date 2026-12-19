// SPDX-License-Identifier: MIT
#include "AcerDp.h"
#include <cassert>

int main() {
    using namespace x1e_typec_dp;
    acer_dp::Connectors ports{};
    const auto usb = packPort(1, 2, 3, 0xff01, true);
    const auto disconnect = packPort(1, 1, 0, 0xff00, false);
    assert(ports.hpd() == -1 && !ports.request());
    ports.pan(1, usb);
    ports.pan(2, usb);
    assert(!ports.request() && !ports.info(2).valid);
    ports.sample(0);
    ports.sample(0);
    assert(!ports.request() && !ports.changes() && ports.hpd() == 0);
    ports.sample(1);
    ports.sample(0xffffffffu);
    ports.sample(1);
    assert(!ports.request());
    ports.sample(1);
    auto hdmi = ports.info(2);
    assert(ports.request() == 5 && ports.changes() == 1 && ports.hpd() == 1);
    assert(desktopPort(hdmi) && hdmi.fixed && !hdmi.orientation && !hdmi.pinAssign && !hdmi.svid);
    ports.pan(2, disconnect);
    ports.sample(0);
    ports.sample(1);
    assert(ports.request() == 5 && ports.changes() == 1);
    ports.pan(0, usb);
    assert(ports.request() == 2 && !ports.info(0).fixed && ports.hpd() == 1);
    ports.pan(0, disconnect, true);
    ports.sample(1);
    assert(ports.request() == 2 && ports.changes() == 2);
    ports.pan(0, disconnect);
    assert(ports.request() == 5 && ports.changes() == 3);
    ports.sample(0);
    ports.sample(0);
    assert(!ports.request() && ports.changes() == 4 && !desktopPort(ports.info(2)));
    assert(ports.info(2).fixed);
    ports.pan(0, usb);
    ports.sample(1);
    ports.sample(1);
    assert(ports.request() == 5);
    ports.sample(0);
    ports.sample(0);
    assert(ports.request() == 2);
}
