/* SPDX-License-Identifier: MIT */
#include "hid-keyboard.h"
#include <assert.h>
#include <string.h>

static unsigned transitions;
static void check_f14(void *ctx, uint32_t page, uint32_t usage, uint32_t down)
{
    (void)ctx;
    assert(page == HID_KBD_PAGE_KEYBOARD && usage == 0x69);
    assert(transitions < 2 && down == 1 - transitions);
    transitions++;
}

int main(void)
{
    /* Only the report ID and keyboard array items matter for this quirk. */
    uint8_t original[176] = {
        [6] = 0x85, 0x32,
        [48] = 0x95, 6, 0x75, 8, 0x15, 0, 0x25, 101,
        0x05, 7, 0x19, 0, 0x29, 221, 0x81, 0
    };
    uint8_t copy[sizeof(original)];
    memcpy(copy, original, sizeof(copy));
    hid_kbd_fix_ite_range(0x048d, 0x8987, copy, 55);
    hid_kbd_fix_ite_range(0x048d, 0x8988, copy, sizeof(copy));
    hid_kbd_fix_ite_range(0x36b6, 0x8987, copy, sizeof(copy));
    assert(!memcmp(copy, original, sizeof(copy)));
    for (unsigned i = 48; i < 64; i++) {
        copy[i] ^= 1;
        hid_kbd_fix_ite_range(0x048d, 0x8987, copy, sizeof(copy));
        copy[i] ^= 1;
        assert(!memcmp(copy, original, sizeof(copy)));
    }
    hid_kbd_fix_ite_range(0x048d, 0x8987, copy, sizeof(copy));
    hid_kbd_fix_ite_range(0x048d, 0x8987, copy, sizeof(copy));
    assert(copy[55] == 221);
    copy[55] = 101;
    assert(!memcmp(copy, original, sizeof(copy)));

    /* The fallback keyboard must emit one down/up even on repeat or reset. */
    struct hid_kbd_state state = {0};
    uint8_t keys[9] = {0x32, 0, 0, 0x69};
    for (unsigned i = 0; i < 2; i++)
        assert(hid_kbd_translate(&state, keys, sizeof(keys), check_f14, NULL) == HID_KBD_EVENTS);
    hid_kbd_release_all(&state, check_f14, NULL);
    hid_kbd_release_all(&state, check_f14, NULL);
    assert(transitions == 2);
    return 0;
}
