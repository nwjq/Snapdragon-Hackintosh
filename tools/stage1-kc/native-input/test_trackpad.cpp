#include <assert.h>
#include <initializer_list>
#include <stdio.h>

#define X1E_TRACKPAD_TEST 1
#include "X1ETrackpad.h"
#include "X1EClickpad.h"
#include "hid-mt2.h"

static void testSchedule()
{
    X1ETrackpadSchedule schedule;
    assert(!schedule.observe(0, false, false, false, false));
    assert(schedule.nextCheckUs == 250000);
    assert(schedule.observe(250000, true, false, false, false));
    assert(!schedule.observe(500000, true, false, false, false));
    assert(!schedule.observe(750000, true, true, true, false));
    assert(schedule.nextCheckUs == 1750000);
    assert(!schedule.observe(1750000, true, true, false, true));
    assert(schedule.nextCheckUs == 2000000);
    assert(!schedule.observe(2000000, true, false, false, true));
    assert(schedule.kicks == 1);
    for (uint32_t step = 0; step < 9; ++step)
        assert(schedule.observe(2250000 + 1000000 * step, true, false, false, false));
    assert(!schedule.observe(12000000, true, false, false, false));
    assert(!schedule.observe(5000000000ull, true, true, true, false));
    assert(schedule.nextCheckUs == 5001000000ull);
}

// Issue #23. A synthetic vendor collection followed by a minimal one-finger PTP.
static void testVendorFeature(uint8_t usage, uint16_t count)
{
    const uint8_t descriptor[] = {
        0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01, // Vendor application
        0x85, 0x0c, 0x09, usage, 0x75, 8,
        0x96, uint8_t(count), uint8_t(count >> 8), 0xb1, 2, 0xc0,

        0x05, 0x0d, 0x09, 0x05, 0xa1, 1, 0x85, 0x54, // Touch Pad
        0x09, 0x22, 0xa1, 2, 0x95, 1,               // Finger
        0x09, 0x42, 0x25, 1, 0x81, 2,               // Tip Switch
        0x05, 1, 0x75, 16, 0x26, 0xff, 0x0f,        // Desktop, 0..4095
        0x65, 0x11, 0x55, 0x0f,                     // SI linear, 0.1 cm
        0x09, 0x30, 0x46, 132, 0, 0x81, 2,          // X, 132 mm
        0x09, 0x31, 0x45, 77, 0x81, 2, 0xc0,        // Y, 77 mm
        0x06, 0x00, 0xff, 0x09, 0xc5, 0x85, 6,      // Certification blob
        0x75, 8, 0x96, 0, 1, 0xb1, 2, 0xc0,

        0x05, 0x0d, 0x09, 0x0e, 0xa1, 1,            // Device Configuration
        0x09, 0x52, 0x85, 3, 0x75, 16, 0x95, 1, 0xb1, 2, 0xc0, // Input Mode
    };
    struct hid_ptp_layout layout = {};
    assert(hid_ptp_layout(descriptor, sizeof(descriptor), &layout) == HID_PTP_OK);
    assert(layout.report_id == 0x54 && layout.fingers == 1);
    assert(layout.blob.report_id == 6 && layout.blob.report_bytes == 257);
    assert(layout.input_mode.report_id == 3 && layout.input_mode.report_bytes == 3);

    uint8_t mode = 0;
    const hid_ptp_io io = {
        &mode,
        [](void *ctx, uint8_t id, uint8_t *buf, uint32_t cap, uint32_t *got) {
            assert(id == 6 || id == 3); // Never request the vendor report.
            *got = id == 6 ? 257 : 3;
            assert(*got <= cap);
            buf[0] = id;
            buf[1] = *static_cast<uint8_t *>(ctx);
            buf[2] = 0;
            return 0;
        },
        [](void *ctx, const uint8_t *report, uint32_t len) {
            assert(len == 3 && report[0] == 3 && report[2] == 0);
            *static_cast<uint8_t *>(ctx) = report[1];
            return 0;
        },
    };
    uint8_t scratch[264] = {};
    hid_ptp_setup setup = {};
    assert(hid_ptp_enable(&layout, &io, scratch, sizeof(scratch), &setup) == HID_PTP_ENABLED);
    assert(setup.blob_read && setup.blob_bytes == 257 && setup.requests == 4);
    assert(setup.mode_before_read && !setup.mode_before && setup.mode_after == HID_PTP_MODE_TOUCHPAD);
}

static struct hid_ptp_layout makeLayout(bool acer)
{
    struct hid_ptp_layout layout = {};
    layout.report_id = 1;
    layout.report_bytes = acer ? 30 : 20;
    layout.width_um = acer ? 113000 : 133000;
    layout.height_um = acer ? 76000 : 78000;
    layout.x_max = acer ? 1807 : 13300;
    layout.y_max = acer ? 1215 : 7800;
    layout.fingers = acer ? 5 : 3;
    layout.has_confidence = 1;
    layout.buttons = acer ? 3 : 1;
    for (uint16_t slot = 0; slot < layout.fingers; ++slot) {
        const uint16_t start = 40 * slot;
        auto &fields = layout.finger[slot];
        fields.tip = {uint16_t(start + (acer ? 1 : 0)), 1, 0, 0, 1};
        fields.confidence = {uint16_t(start + (acer ? 0 : 1)), 1, 0, 0, 1};
        if (acer)
            fields.id = {uint16_t(start + 4), 4, 0, 0, 15};
        else
            fields.id = {uint16_t(start + 2), 6, 0, 0, 63};
        fields.x = {uint16_t(start + 8), 16, 0, 0, layout.x_max};
        fields.y = {uint16_t(start + 24), 16, 0, 0, layout.y_max};
    }
    layout.contact_count = {uint16_t(acer ? 216 : 120), 8, 0, 0, 5};
    layout.scan_time = {uint16_t(acer ? 200 : 128), 16, 0, 0, 65535};
    for (uint16_t i = 0; i < layout.buttons; ++i)
        layout.button[i] = {uint16_t((acer ? 224 : 144) + i), 1, 0, 0, 1};
    return layout;
}

static void testClickpad()
{
    const auto layout = makeLayout(true);
    X1EClickpad pad;
    const uint32_t expected[] = {1, 3, 2, 0, 4, 0, 2, 0};
    unsigned count = 0;
    auto emit = [&](uint32_t mask) {
        assert(count < sizeof(expected) / sizeof(expected[0]));
        assert(mask == expected[count++]);
    };
    // Acer report 1: primary, secondary and middle are independent bits.
    for (unsigned mask : {1u, 1u, 3u, 2u, 0u, 4u}) {
        uint8_t packet[30] = {1};
        packet[29] = mask;
        struct hid_ptp_frame frame = {};
        assert(hid_ptp_decode(&layout, packet, sizeof(packet), &frame) == HID_PTP_FRAME);
        assert(frame.buttons == mask);
        assert(!pad.frame(frame.buttons, 2, layout.buttons, true, emit));
    }
    pad.reset(emit); // Interrupted middle drag must release exactly once.
    pad.reset(emit);
    // Keep the chosen route through a drag. Single-button pads still infer right click.
    assert(!pad.frame(1, 2, 1, true, emit));
    assert(!pad.frame(1, 1, 1, false, emit));
    assert(!pad.frame(0, 0, 1, false, emit));
    assert(pad.frame(2, 1, 3, false, emit) == 2);
    assert(!pad.frame(0, 0, 3, true, emit));
    assert(count == sizeof(expected) / sizeof(expected[0]));
}

struct TestTrackpad {
    struct hid_mt2 sensor = {};
    uint8_t report[HID_MT2_MAX_REPORT] = {};
    uint64_t nowUs = 1000000u;
    uint32_t frames = 0;
    using Swipe = X1ETrackpadSwipe;
    Swipe::Gesture gesture = Swipe::Up;
    uint32_t fingers = 4;
    int32_t lastX = 0, lastY = 0, lastSpan = 0;
    unsigned begins = 0, ends = 0;
    unsigned length() const { return 12 + HID_MT2_CONTACT_BYTES * fingers; }

    static void scroll(void *context, int32_t v, int32_t h, uint32_t phase)
    {
        auto &pad = *static_cast<TestTrackpad *>(context);
        assert(pad.gesture == Swipe::ScrollUp || pad.gesture == Swipe::ScrollDown);
        assert(!h && (pad.gesture == Swipe::ScrollUp ? v >= 0 : v <= 0));
        if (phase == HID_PTP_SCROLL_PHASE_BEGAN) ++pad.begins;
        if (phase == HID_PTP_SCROLL_PHASE_ENDED) ++pad.ends;
    }

    void checkStage(uint32_t expected) const
    {
        assert(report[0] == HID_MT2_REPORT_ID);
        assert(report[8] == HID_MT2_FRAME_ID);
        assert(!(report[9] & HID_MT2_FLAG_BUTTON));
        for (unsigned finger = 0; finger < fingers; ++finger) {
            const auto *contact = report + 12 + HID_MT2_CONTACT_BYTES * finger;
            assert(contact[3] >> 5 == expected);
            assert((contact[8] & 15u) == finger + 1);
        }
    }

    static void decoded(void *context, const struct hid_ptp_contact *contacts, uint32_t count,
                        uint32_t buttons, uint32_t scan, int hasScan)
    {
        auto &pad = *static_cast<TestTrackpad *>(context);
        assert(count == pad.fingers && !buttons && hasScan);
        for (uint32_t finger = 0; finger < count; ++finger) {
            assert(contacts[finger].id == finger);
            assert(contacts[finger].tip == (pad.frames < X1ETrackpadSwipe::kLift));
            assert(contacts[finger].confident && contacts[finger].y == contacts[0].y);
        }
        const auto x = contacts[0].x, y = contacts[0].y, span = contacts[1].x - x;
        assert(span > 0);
        if (pad.frames) {
            const bool moving = pad.frames >= 4 && pad.frames <= 31;
            const int dx = x - pad.lastX, dy = y - pad.lastY, ds = span - pad.lastSpan;
            if (!moving) assert(!dx && !dy && !ds);
            else switch (pad.gesture) {
            case Swipe::Up:
            case Swipe::ScrollUp: assert(dy < 0 && !dx && !ds); break;
            case Swipe::ScrollDown: assert(dy > 0 && !dx && !ds); break;
            case Swipe::Left: assert(dx < 0 && !dy && ds >= -1 && ds <= 1); break;
            case Swipe::Right: assert(dx > 0 && !dy && ds >= -1 && ds <= 1); break;
            case Swipe::Spread:
            case Swipe::Pinch:
                assert(!dy && (pad.gesture == Swipe::Spread ? ds > 0 : ds < 0));
                assert(2 * dx + ds >= -1 && 2 * dx + ds <= 1);
                break;
            }
        }
        pad.lastX = x;
        pad.lastY = y;
        pad.lastSpan = span;
        assert(hid_mt2_frame(&pad.sensor, contacts, count, buttons, scan, hasScan, pad.nowUs,
                             pad.report, sizeof(pad.report)) == pad.length());
        pad.checkStage(!pad.frames ? HID_MT2_STAGE_MAKE :
                       pad.frames == X1ETrackpadSwipe::kLift ? HID_MT2_STAGE_BREAK : HID_MT2_STAGE_TOUCH);
        ++pad.frames;
    }
};

static void testGesture(bool interrupt, bool acer, X1ETrackpadSwipe::Gesture kind)
{
    using Swipe = X1ETrackpadSwipe;
    TestTrackpad pad;
    pad.gesture = kind;
    pad.fingers = kind >= Swipe::ScrollUp && kind <= Swipe::Pinch ? 2 : 4;
    struct hid_ptp_engine engine = {};
    struct hid_ptp_sink sink = {
        &pad,
        [](void *, int32_t, int32_t, uint32_t) { assert(false); },
        TestTrackpad::scroll,
        TestTrackpad::decoded
    };
    auto layout = makeLayout(acer);
    const uint16_t vendor = acer ? 0x36b6 : 0x0488, product = acer ? 0xc001 : 0x1054;
    assert(!X1ETrackpadSwipe::compatible(layout, vendor, product + 1));
    assert(X1ETrackpadSwipe::compatible(layout, vendor, product));
    hid_ptp_engine_init(&engine, &layout);
    assert(hid_mt2_init(&pad.sensor, &layout) == HID_MT2_OK);
    X1ETrackpadSwipe swipe;
    const auto request = Swipe::request(pad.nowUs, kind);
    assert((request & Swipe::pending) && Swipe::queuedAt(request) == pad.nowUs);
    swipe.gesture = Swipe::requested(request);
    swipe.startedUs = pad.nowUs;
    while (swipe.index <= X1ETrackpadSwipe::kLift) {
        assert(pad.nowUs >= swipe.nextFrameUs);
        swipe.issue(layout, pad.nowUs, [&](const uint8_t *packet, uint32_t length) {
            assert(hid_ptp_engine_report(&engine, packet, length, pad.nowUs, 0, &sink) == HID_PTP_FRAME);
        });
        assert(!engine.pending_want && pad.frames == swipe.index);
        if (interrupt && swipe.index == 10) {
            hid_mt2_reset(&pad.sensor);
            hid_ptp_engine_reset(&engine, pad.nowUs, &sink);
            pad.nowUs += 8000;
            assert(hid_mt2_tick(&pad.sensor, pad.nowUs, pad.report, sizeof(pad.report)) == pad.length());
            pad.checkStage(HID_MT2_STAGE_BREAK);
            break;
        }
        pad.nowUs += 8000;
    }
    if (!interrupt) {
        if (kind == Swipe::Up) assert(pad.lastY == layout.y_max / 4);
        const bool split = layout.fingers < pad.fingers;
        assert(engine.stats.reports == (split ? 68 : 34) && engine.stats.frames == 34);
        assert(engine.stats.hybrid_partial == (split ? 34 : 0) && !engine.stats.hybrid_dropped);
        assert(engine.stats.max_fingers == pad.fingers && !engine.stats.bad_length);
        assert(!engine.stats.taps && !engine.stats.pointer_events);
        assert(!pad.sensor.stats.dropped && !pad.sensor.stats.jumps);
        assert(!pad.sensor.stats.duplicate_ids && !pad.sensor.stats.vanished && pad.sensor.stats.lifts == pad.fingers);
    } else {
        pad.nowUs += 8000;
    }
    assert(hid_mt2_tick(&pad.sensor, pad.nowUs, pad.report, sizeof(pad.report)) == pad.length());
    pad.checkStage(HID_MT2_STAGE_OUT);
    assert(hid_mt2_tick(&pad.sensor, pad.nowUs + 8000, pad.report, sizeof(pad.report)) == 12);
    assert(!hid_mt2_busy(&pad.sensor));
    if (kind == Swipe::ScrollUp || kind == Swipe::ScrollDown) {
        assert(pad.begins == 1 && pad.ends == 1);
        if (interrupt) assert(!hid_ptp_engine_busy(&engine));
        else {
            assert(engine.stats.momentum == 1);
            for (unsigned i = 0; i < 400 && hid_ptp_engine_busy(&engine); ++i)
                hid_ptp_engine_tick(&engine, pad.nowUs += 8000, &sink);
            assert(engine.stats.momentum_events && !hid_ptp_engine_busy(&engine));
        }
    }
    layout.fingers = 2;
    assert(!X1ETrackpadSwipe::compatible(layout, vendor, product));
}

// Acer's 30-byte PTP report, including a lift which may be the first frame after a key-down.
static void testTypingAndPalms()
{
    const auto layout = makeLayout(true);
    struct hid_ptp_engine engine = {};
    hid_ptp_engine_init(&engine, &layout);
    TestTrackpad pad;
    assert(hid_mt2_init(&pad.sensor, &layout) == HID_MT2_OK);
    struct hid_ptp_sink sink = {
        &pad, [](void *, int32_t, int32_t, uint32_t) {}, nullptr,
        [](void *ctx, const struct hid_ptp_contact *c, uint32_t n, uint32_t buttons, uint32_t scan, int hasScan) {
            auto &p = *static_cast<TestTrackpad *>(ctx);
            assert(n == 1 && hasScan);
            assert(hid_mt2_frame(&p.sensor, c, n, buttons, scan, hasScan, p.nowUs,
                                 p.report, sizeof(p.report)) >= 12 + HID_MT2_CONTACT_BYTES);
        }
    };
    auto send = [&](uint8_t flags, uint64_t key, uint8_t button = 0) {
        uint8_t packet[30] = {1, flags, 200, 0, 200, 0};
        packet[26] = ++pad.frames;
        packet[28] = 1;
        packet[29] = button;
        assert(hid_ptp_engine_report(&engine, packet, sizeof(packet), pad.nowUs, key, &sink) == HID_PTP_FRAME);
        pad.nowUs += 10000;
    };
    const uint8_t touch = 3, palm = 2, lift = 1;
    send(touch, 0);
    send(lift, pad.nowUs - 1);
    assert(engine.stats.typing_blocked_taps == 1 && !engine.tap);
    const auto recent = pad.nowUs - HID_PTP_TYPING_US + 1;
    send(touch, recent);
    send(lift, recent);
    assert(engine.stats.typing_blocked_taps == 2 && !engine.tap);
    const auto expired = pad.nowUs - HID_PTP_TYPING_US;
    send(touch, expired);
    send(lift, expired);
    assert(engine.stats.taps == 1 && engine.tap == 1);
    send(touch, pad.nowUs, 2);
    assert(engine.mapped == 2 && !engine.tap);
    send(lift, pad.nowUs);
    assert(!engine.mapped && engine.stats.button_edges == 2 && engine.stats.typing_blocked_taps == 2);

    // A confidence drop must persist through the lift in both fallback and native MT frames.
    auto isPalm = [&](unsigned stage) {
        // The previous contact may still be sending OUT alongside a new MAKE.
        auto *contact = pad.report + HID_MT2_HEADER_BYTES + HID_MT2_FRAME_HEADER;
        if (contact[3] >> 5 == HID_MT2_STAGE_OUT)
            contact += HID_MT2_CONTACT_BYTES;
        assert(contact[3] >> 5 == stage);
        return ((contact[3] >> 2) & 7u) == HID_MT2_FINGER_PALM;
    };
    send(touch, 0);
    assert(!isPalm(HID_MT2_STAGE_MAKE) && engine.fingers == 1);
    send(palm, 0);
    assert(isPalm(HID_MT2_STAGE_TOUCH) && !engine.fingers);
    send(touch, 0);
    assert(isPalm(HID_MT2_STAGE_TOUCH) && !engine.fingers);
    send(lift, 0);
    assert(isPalm(HID_MT2_STAGE_BREAK) && engine.stats.palms == 1 && pad.sensor.stats.palms == 1 && !engine.tap);
    send(touch, 0);
    assert(!isPalm(HID_MT2_STAGE_MAKE) && engine.fingers == 1);
    send(lift, 0);
    assert(engine.stats.taps == 2);
}

// The timer may fire early or after a FIFO follow-up. Fractional ticks must
// neither keep the wheel moving at full speed nor prolong an active swipe.
static uint64_t momentumDuration(uint32_t periodUs)
{
    struct hid_ptp_engine engine = {};
    engine.momentum = 1;
    engine.mom_start = engine.mom_at = 1000573;
    engine.mom_v = 1200ll << 16;
    unsigned ends = 0;
    const struct hid_ptp_sink sink = {
        &ends, nullptr,
        [](void *ctx, int32_t v, int32_t h, uint32_t phase) {
            assert(!h && v >= 0);
            if (phase == HID_PTP_SCROLL_MOMENTUM_END) ++*static_cast<unsigned *>(ctx);
        }, nullptr
    };
    uint64_t elapsed = 0;
    while (hid_ptp_engine_busy(&engine) && elapsed < HID_PTP_MOMENTUM_MAX_US) {
        elapsed += periodUs;
        hid_ptp_engine_tick(&engine, engine.mom_start + elapsed, &sink);
    }
    assert(!hid_ptp_engine_busy(&engine) && ends == 1);
    return elapsed;
}

static void testMomentum()
{
    const auto reference = momentumDuration(1000);
    assert(reference > 1150000 && reference < 1250000);
    for (uint32_t step : {500u, 1250u, 1500u, 8000u}) {
        const auto elapsed = momentumDuration(step);
        assert(elapsed >= reference && elapsed < reference + step);
    }
}

int main()
{
    testMomentum();
    testSchedule();
    testVendorFeature(0xc6, 1280); // Unrelated oversized feature
    testVendorFeature(0xc5, 4);    // Same usage as the blob, outside Touch Pad
    testClickpad();
    testTypingAndPalms();
    using Swipe = X1ETrackpadSwipe;
    assert(!Swipe::request(1, 0) && !Swipe::request(1, 8));
    for (bool acer : {false, true})
        for (auto kind : {Swipe::Up, Swipe::ScrollUp, Swipe::ScrollDown, Swipe::Spread,
                          Swipe::Pinch, Swipe::Left, Swipe::Right})
            for (bool interrupt : {false, true})
                testGesture(interrupt, acer, kind);
    puts("trackpad PASS: PTP features, palm lifetime, typing guard, click routing, idle handover, bounded kicks, scroll, pinch, four-finger swipes, hybrid and single-packet, MT stages, interrupted release");
}
