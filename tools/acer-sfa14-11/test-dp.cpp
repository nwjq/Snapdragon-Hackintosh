// SPDX-License-Identifier: MIT
#include "AcerDp.h"
#include <cassert>
#include <initializer_list>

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

static void testExtendedDesktop() {
    using namespace x1e_typec_dp;
    constexpr uint32_t dual = kDesktopOptions | kMirOptDualFetch;
    static uint32_t mdp[0x80000 / 4];
    for (auto width : {1920u, 2560u}) {
        for (auto height : {width * 9 / 16, width * 5 / 8}) {
            const uint32_t srcW = 3840, srcH = srcW * height / width;
            assert(dpuExternalGeometry(mdp, dual, srcW, srcH, width, height));
            assert(mdp[(kMdpVig2 + kSsppOutSize) / 4] == ((height << 16) | width / 2));
            assert(mdp[(kMdpVig3 + kSsppOutXy) / 4] == width / 2);
            assert(mdp[(kMdpVig3 + kSsppSrcXy) / 4] == srcW / 2);
            assert(mdp[(kMdpVig3 + kSsppOutSize) / 4] == ((height << 16) | width / 2));
            assert(!dpuExternalGeometry(mdp, dual, srcW, srcH - 1, width, height));
            assert(dpuExternalGeometry(mdp, dual, width, height, width, height));
            assert(mdp[(kMdpVig2 + 0xa04) / 4] == (1u << 14));
        }
    }
    assert(!externalSurface(UINT64_MAX, 1, 1920, 1080));
    assert(!externalSurface(1280, 720, 3840, 2160));

    // A different monitor on the same head must replace, then clear, the previous identity.
    uint8_t edid[128] = {0,255,255,255,255,255,255,0, 0x04,0x43,0x34,0x12};
    edid[16] = 21;
    edid[17] = 35;
    edid[21] = 52;
    edid[22] = 29;
    uint8_t dtd[] = {0x02,0x3a,0x80,0x18,0x71,0x38,0x2d,0x40,88,44,0x45,0, 0xfd,0x1e,0x11,0,0,0x1e};
    memcpy(edid + 54, dtd, sizeof(dtd));
    auto checksum = [&]() {
        edid[127] = 0;
        for (int i = 0; i < 127; ++i) edid[127] -= edid[i];
    };
    checksum();
    ExternalTimings timings{};
    timings.build({}, edid, sizeof(edid), 0, 4);
    const auto &id = timings.identity;
    assert(id.valid && id.widthMm == 509 && id.heightMm == 286);
    assert(!strcmp(id.mfg, "ABC") && id.product == 0x1234 && id.modelId == 0x04431234);
    assert(id.year == 2025 && id.week == 21);
    memset(edid + 54 + 12, 0, 3);
    edid[10]++;
    checksum();
    timings.build({}, edid, sizeof(edid), 2700, 4);
    assert(id.valid && id.widthMm == 520 && id.heightMm == 290 && id.product == 0x1235);
    timings.build({}, edid, 40, 2700, 4);
    assert(!id.valid && !id.widthMm && !id.modelId);
}

static void testDesktopFallback() {
    using namespace x1e_typec_dp;
    // 3840x2160p60 preferred, 1080p only as a secondary timing.
    uint8_t edid[256] = {0,255,255,255,255,255,255,0,0x04,0x43,0x34,0x12};
    const uint8_t uhd[18] = {8,232,0,48,242,112,90,128,176,88,0x8a,0,0,0,0,0,0,0x1e};
    const uint8_t fhd[18] = {2,58,128,24,113,56,45,64,88,44,0x45,0,0,0,0,0,0,0x1e};
    const uint8_t qhd[18] = {86,94,0,160,160,160,41,80,48,32,0x35,0,0,0,0,0,0,0x1a};
    auto checksum = [](uint8_t *p) {
        p[127] = 0;
        for (unsigned i = 0; i < 127; ++i) p[127] -= p[i];
    };
    memcpy(edid + 54, uhd, 18);
    memcpy(edid + 72, fhd, 18);
    memcpy(edid + 90, qhd, 18);
    edid[126] = 1;
    checksum(edid);
    EdidSummary s{};
    auto select = [&](unsigned len, unsigned lanes, unsigned width) {
        selectDesktopTiming(edid, len, 2700, lanes, s);
        assert(s.hActive == width && s.modelId == 0x04431234);
    };
    select(128, 4, 2560);
    select(128, 2, 1920);
    select(128, 1, 3840); // Neither secondary timing fits. No stale selection.
    memset(edid + 72, 0, 36);
    checksum(edid);
    auto *cta = edid + 128;
    cta[0] = 2; cta[1] = 3; cta[2] = 6; cta[4] = 0x41; cta[5] = 16;
    checksum(cta);
    select(255, 4, 3840);
    select(256, 4, 1920);
    VideoMode m{};
    assert(videoModeFromEdid(s,m) && m.htotal == 2200 && m.vtotal == 1125 &&
           !m.hNeg && !m.vNeg && modeMilliHz(m) == 60000);
    cta[5] = 144;
    select(256, 4, 3840); // Bad checksum.
    checksum(cta);
    select(256, 4, 1920);
    cta[4] = 0x42; checksum(cta);
    select(256, 4, 3840); // Data block crosses into detailed timings.
    cta[4] = 0x21; checksum(cta);
    select(256, 4, 3840); // An audio descriptor is not a video format.
    memcpy(cta + 6, fhd, 18); checksum(cta);
    select(256, 4, 1920);
    cta[6 + 17] |= 0x80; checksum(cta);
    select(256, 4, 3840); // Interlaced.
    memcpy(edid + 54, fhd, 18); memcpy(edid + 72, qhd, 18); checksum(edid);
    select(256, 4, 1920); // Preserve a supported preferred mode.
}

int main() {
    testDesktopFallback();
    testMirror();
    testExtendedDesktop();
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
