// SPDX-License-Identifier: MIT
#include <assert.h>
#include <string.h>
#include "../stage1-kc/native-input/hid-ptp.h"

// Synthetic one-contact pad followed by an independent vendor collection.
// The SFA14-11 puts a 1026-byte feature on ID 12, unrelated to mode ID 7.
static const uint8_t pad[] = {
    0x05,13, 0x09,5, 0xa1,1, 0x85,1,
    0x09,0x22, 0xa1,2,
    0x15,0, 0x25,1, 0x75,8, 0x95,1, 0x09,0x42, 0x81,2,
    0x05,1, 0x26,0xff,3, 0x35,0, 0x45,10, 0x65,0x11,
    0x75,16, 0x95,2, 0x09,0x30, 0x09,0x31, 0x81,2,
    0xc0, 0xc0,
    0x05,13, 0x09,14, 0xa1,1, 0x85,7, 0x09,0x52,
    0x75,8, 0x95,1, 0x25,3, 0xb1,2, 0xc0
};

static int parse(uint8_t id, unsigned count, uint8_t item, struct hid_ptp_layout *layout)
{
    const uint8_t vendor[] = {
        0x06,1,0xff, 0x09,1, 0xa1,1, 0x85,id, 0x09,2,
        0x75,8, 0x96,(uint8_t)count,(uint8_t)(count>>8), item,2, 0xc0
    };
    uint8_t d[sizeof(pad) + sizeof(vendor)];
    memcpy(d, pad, sizeof(pad));
    memcpy(d + sizeof(pad), vendor, sizeof(vendor));
    return hid_ptp_layout(d, sizeof(d), layout);
}

int main(void)
{
    struct hid_ptp_layout l;
    assert(parse(12,1026,0xb1,&l) == HID_PTP_OK);
    assert(l.fingers == 1 && l.report_id == 1 && l.report_bytes == 6);
    assert(l.input_mode.report_id == 7 && l.input_mode.report_bytes == 2);
    // Additional fields on a selected ID count towards its existing limit.
    assert(parse(7,1023,0xb1,&l) == HID_PTP_OK && l.input_mode.report_bytes == 1025);
    assert(parse(7,1024,0xb1,&l) == HID_PTP_MALFORMED);
    assert(parse(12,513,0x81,&l) == HID_PTP_MALFORMED);
    assert(parse(12,4097,0xb1,&l) == HID_PTP_MALFORMED);
    return 0;
}
