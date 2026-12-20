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
    uint8_t copy[HID_KBD_ITE_DESC_BYTES];
    assert(!hid_kbd_fix_ite_range(0x048d, 0x8987, original, 55, copy));
    assert(!hid_kbd_fix_ite_range(0x048d, 0x8988, original, sizeof(original), copy));
    assert(!hid_kbd_fix_ite_range(0x36b6, 0x8987, original, sizeof(original), copy));
    for (unsigned i = 48; i < 64; i++) {
        original[i] ^= 1;
        assert(!hid_kbd_fix_ite_range(0x048d, 0x8987, original, sizeof(original), copy));
        original[i] ^= 1;
    }
    assert(hid_kbd_fix_ite_range(0x048d, 0x8987, original, sizeof(original), copy) == sizeof(copy));
    assert(original[55] == 101 && !memcmp(copy, original, 54));
    assert(copy[54] == 0x26 && copy[55] == 221 && copy[56] == 0);
    assert(!memcmp(copy + 57, original + 56, sizeof(original) - 56));

    /* The fallback keyboard must emit one down/up even on repeat or reset. */
    struct hid_kbd_state state = {0};
    uint8_t keys[9] = {0x32, 0, 0, 0x69};
    for (unsigned i = 0; i < 2; i++)
        assert(hid_kbd_translate(&state, keys, sizeof(keys), check_f14, NULL) == HID_KBD_EVENTS);
    hid_kbd_release_all(&state, check_f14, NULL);
    hid_kbd_release_all(&state, check_f14, NULL);
    /* Input boost follows transitions, even when the system dispatches the reports. */
    struct hid_kbd_activity a = {0};
    uint8_t chord[9] = {HID_KBD_REPORT_KEYS};
    for (unsigned i = 0; i < 1914; i++)
        assert(!hid_kbd_observe(&a, chord, sizeof(chord)));
    assert(a.key_reports == 1914 && !a.transitions);
    chord[1] = 2;
    assert(hid_kbd_observe(&a, chord, sizeof(chord)) && a.modifiers == 1 && !a.downs);
    chord[3] = 4;
    assert(!hid_kbd_observe(&a, chord, 8));
    assert(hid_kbd_observe(&a, chord, sizeof(chord)) && a.downs == 1);
    for (unsigned i = 0; i < 1914; i++)
        assert(!hid_kbd_observe(&a, chord, sizeof(chord)));
    assert(a.downs == 1 && a.transitions == 2);
    chord[4] = 5;
    assert(hid_kbd_observe(&a, chord, sizeof(chord)) && a.downs == 2);
    chord[3] = HID_KBD_ROLLOVER;
    assert(!hid_kbd_observe(&a, chord, sizeof(chord)) && a.rollovers == 1);
    chord[3] = 5;
    chord[4] = 4;
    assert(!hid_kbd_observe(&a, chord, sizeof(chord)));
    chord[4] = 0;
    assert(hid_kbd_observe(&a, chord, sizeof(chord)) && a.downs == 2);
    chord[1] = chord[3] = 0;
    assert(hid_kbd_observe(&a, chord, sizeof(chord)) && a.transitions == 6);
    uint8_t consumer[3] = {HID_KBD_REPORT_CONSUMER, 0x70};
    assert(hid_kbd_observe(&a, consumer, sizeof(consumer)));
    assert(!hid_kbd_observe(&a, consumer, sizeof(consumer)));
    consumer[1] = 0;
    assert(hid_kbd_observe(&a, consumer, sizeof(consumer)));
    assert(a.consumers == 1 && a.downs == 2 && a.transitions == 8);
    uint8_t other[] = {0x34, 0};
    assert(!hid_kbd_observe(&a, other, sizeof(other)));
    other[1] = 1;
    assert(hid_kbd_observe(&a, other, sizeof(other)));
    assert(hid_kbd_observe(&a, other, sizeof(other))); /* relative */
    other[0] = 0x35;
    assert(hid_kbd_observe(&a, other, sizeof(other)));
    assert(!hid_kbd_observe(&a, other, sizeof(other))); /* absolute */
    other[1] = 0;
    assert(hid_kbd_observe(&a, other, sizeof(other)));
    other[0] = 0x90;
    assert(hid_kbd_observe(&a, other, sizeof(other))); /* unknown */
    assert(a.other_reports == 7 && a.consumer_reports == 3);
    assert(transitions == 2);
    return 0;
}
