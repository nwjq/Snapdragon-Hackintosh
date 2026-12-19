// SPDX-License-Identifier: MIT
#include "AcerDp.h"
#include <cassert>

#define ACER_PANEL_TEST
static void IOSleep(unsigned) {}
#include "AcerPanel.h"

static void testMirror() {
    using namespace x1e_typec_dp;
    static uint32_t mdp[0x80000 / 4];
    constexpr VideoMode modes[] = {
        {148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125},
        {154000, 1920, 1968, 2000, 2080, 1200, 1203, 1209, 1235},
        {241500, 2560, 2608, 2640, 2720, 1440, 1443, 1448, 1481},
        {267800, 2560, 2608, 2640, 2720, 1600, 1603, 1609, 1641}
    };
    constexpr uint32_t dual = kDesktopOptions | kMirOptDualFetch;
    assert(!acer_dp::fit(3840, 2160) && !acer_dp::fit(1366, 768));
    for (const auto &mode : modes) {
        const uint32_t w = mode.hdisplay, h = mode.vdisplay;
        const uint32_t fitted = acer_dp::fit(w, h);
        const uint32_t left = (w - fitted) / 2;
        assert(fitted && fitted * 5 == h * 8);
        assert(left == (h == 1080 ? 96u : h == 1440 ? 128u : 0u));
        for (const auto &src : acer_panel::presets) {
            const uint32_t half = (src.h << 16) | (src.w / 2);
            mdp[(kMdpVig0 + kSsppSrcSize) / 4] = half;
            mdp[(kMdpVig0 + kSsppImgSize) / 4] = (2250u << 16) | 3600u;
            mdp[(kMdpVig0 + 0x24) / 4] = 14400;
            MirrorReport rep{};
            dpuMirrorEnable(mdp, nullptr, mode, dual, rep, kDpPorts[2], fitted);
            assert(rep.w == src.w && rep.h == src.h && !rep.sx && !rep.sy);
            assert(mdp[(kMdpVig3 + kSsppSrcSize) / 4] == half);
            assert(mdp[(kMdpVig2 + kSsppOutXy) / 4] == left);
            assert(mdp[(kMdpVig3 + kSsppOutXy) / 4] == w / 2);
            assert(mdp[(kMdpVig3 + kSsppOutSize) / 4] == ((h << 16) | fitted / 2));
            assert(mdp[(kMdpVig3 + 0xa10) / 4] == mdp[(kMdpVig3 + 0xa14) / 4]);
            assert(mdp[(kMdpVig3 + 0x24) / 4] == 14400);
            mdp[(kMdpCtl0 + kCtlFetchActive) / 4] = 1;
            mdp[(0x24000 + kSsppOutSize) / 4] = 0x00200020;
            mdp[(0x24000 + kSsppOutXy) / 4] = (800u << 16) | 1280;
            dpuMirrorCursor(mdp, dual, acer_dp::cursorSpace);
            assert(mdp[(kMdpDma1 + kSsppOutXy) / 4] == ((h / 2 << 16) | w / 2));
            mdp[(0x24000 + kSsppOutXy) / 4] = (1599u << 16) | 2559;
            dpuMirrorCursor(mdp, dual, acer_dp::cursorSpace);
            assert(mdp[(kMdpDma1 + kSsppOutXy) / 4] == (((h - 1) << 16) | (w - left - 1)));
            assert(mdp[(kMdpDma1 + kSsppOutSize) / 4] == 0x10001);
            for (const auto &next : acer_panel::presets) {
                acer_dp::resizeMirror(mdp, dual | 0x80000000u, next.w, next.h);
                assert(mdp[(kMdpVig3 + kSsppSrcXy) / 4] == next.w / 2);
                assert(mdp[(kMdpVig2 + kSsppSrcSize) / 4] == ((next.h << 16) | next.w / 2));
                assert(mdp[(kMdpVig2 + kSsppOutXy) / 4] == left);
                assert(mdp[(kMdpVig0 + kSsppSrcSize) / 4] == half);
                acer_dp::resizeMirror(mdp, dual | kIndependentFetch, 1, 1);
                assert(mdp[(kMdpVig3 + kSsppSrcXy) / 4] == next.w / 2);
            }
        }
    }
}

int main() {
    testMirror();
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
