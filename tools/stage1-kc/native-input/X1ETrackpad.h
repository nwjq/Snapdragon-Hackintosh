#pragma once
#include <stdint.h>

struct X1ETrackpadSchedule {
    uint64_t nextCheckUs = 0;
    uint64_t nextKickUs = 0;
    uint32_t kicks = 0;

    bool observe(uint64_t nowUs, bool driver, bool device, bool consumer, bool busy)
    {
        nextCheckUs = nowUs + (consumer ? 1000000u : 250000u);
        if (!driver || device || busy || kicks >= 10u || nowUs < nextKickUs)
            return false;
        nextKickUs = nowUs + 1000000u;
        kicks++;
        return true;
    }
};

#if X1E_TRACKPAD_TEST
#include "hid-ptp.h"

struct X1ETrackpadSwipe {
    enum Gesture : uint32_t { Up = 1, ScrollUp, ScrollDown, Spread, Pinch, Left, Right };
    Gesture gesture = Up;
    // One atomic request carries the gesture and its enqueue time. The top bit marks pending.
    static constexpr uint64_t pending = 1ull << 63;
    static constexpr uint64_t request(uint64_t now, uint32_t kind) {
        return kind >= Up && kind <= Right ? pending | (now << 3) | kind : 0;
    }
    static constexpr uint64_t queuedAt(uint64_t state) { return (state & ~pending) >> 3; }
    static constexpr Gesture requested(uint64_t state) { return Gesture(state & 7u); }

    static constexpr uint32_t kLift = 33;
    static constexpr uint32_t kMaxBytes = 30;
    uint64_t startedUs = 0;
    uint64_t nextFrameUs = 0;
    uint32_t index = 0;
    uint32_t failures = 0;

    static bool compatible(const struct hid_ptp_layout &layout, uint16_t vendor, uint16_t product)
    {
        const bool hybrid = vendor == 0x0488 && product == 0x1054 && layout.fingers == 3 && layout.report_bytes == 20;
        const bool acer = vendor == 0x36b6 && product == 0xc001 && layout.fingers == 5 && layout.report_bytes == 30;
        if ((!hybrid && !acer) || layout.contact_count.size < 3 ||
            layout.x_max <= layout.x_min || layout.y_max <= layout.y_min)
            return false;
        for (unsigned i = 0; i < layout.fingers && i < 4; ++i)
            if (layout.finger[i].id.size < 2)
                return false;
        return true;
    }

    template <typename Deliver>
    void issue(const struct hid_ptp_layout &layout, uint64_t nowUs, Deliver deliver)
    {
        if (!layout.fingers || !layout.report_bytes || layout.report_bytes > kMaxBytes)
            return;
        const uint32_t distance = index < 3 ? 0 : index > 31 ? 28 : index - 3;
        const int64_t width = int64_t(layout.x_max) - layout.x_min;
        const int64_t height = int64_t(layout.y_max) - layout.y_min;
        const bool horizontal = gesture == Left || gesture == Right;
        const bool zoom = gesture == Spread || gesture == Pinch;
        const unsigned count = gesture == Up || horizontal ? 4 : 2;
        const int32_t step = gesture == ScrollDown || gesture == Pinch || gesture == Left ?
                             28 - int32_t(distance) : int32_t(distance);
        for (uint32_t base = 0; base < count; base += layout.fingers) {
            uint8_t packet[kMaxBytes] = {};
            packet[0] = layout.report_id;
            auto put = [&](const struct hid_ptp_field &field, uint32_t value) {
                hid_ptp_put(packet + 1, layout.report_bytes - 1, &field, value);
            };
            put(layout.contact_count, base ? 0 : count);
            put(layout.scan_time, uint32_t((nowUs - startedUs) / 100u));
            for (uint32_t slot = 0; slot < layout.fingers && base + slot < count; ++slot) {
                const struct hid_ptp_finger &fields = layout.finger[slot];
                const uint32_t finger = slot + base;
                put(fields.id, finger);
                put(fields.tip, index != kLift);
                put(fields.confidence, 1);
                // Units are 1/2800 of the pad. Keep the pinch centre fixed.
                int32_t x = (35 + int32_t(finger) * 10) * 28;
                int32_t y = 72 * 28 - 47 * step;
                if (horizontal) {
                    x += 42 * (step - 14);
                    y = 1400;
                } else if (zoom) {
                    x = 1400 + (finger ? 1 : -1) * (252 + 16 * step);
                    y = 1400;
                } else if (count == 2) {
                    x = (finger ? 58 : 42) * 28;
                }
                put(fields.x, layout.x_min + width * x / 2800);
                put(fields.y, layout.y_min + height * y / 2800);
            }
            deliver(packet, layout.report_bytes);
        }
        ++index;
        nextFrameUs = nowUs + 7000u;
    }
};
#endif
