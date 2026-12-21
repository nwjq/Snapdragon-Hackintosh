// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <string.h>

// The SFA14-11 SSD supplies a transition table but leaves APSTE clear
// after controller reset. Reuse its table, without saving any settings.
namespace acer_nvme {
constexpr unsigned states = 32;

static inline bool supported(uint32_t pci, const char *model, const uint8_t *id)
{
    if (pci != 0x501b2646 || strcmp(model, "KINGSTON OM8PGP41024Q-A0") != 0 ||
        id[263] != 4 || !(id[265] & 1)) return false;
    for (unsigned i = 0; i <= 4; ++i) {
        const uint8_t *ps = id + 2048 + 32 * i;
        if (!!(ps[3] & 2u) != (i >= 3)) return false;
    }
    return true;
}

static inline bool expected(const uint64_t *table)
{
    const uint64_t to3 = (300u << 8) | (3u << 3);
    const uint64_t to4 = (5000u << 8) | (4u << 3);
    if (table[0] != to3 || table[1] != to3 || table[2] != to3 || table[3] != to4)
        return false;
    for (unsigned i = 4; i < states; ++i)
        if (table[i]) return false;
    return true;
}

struct Result {
    int status = 0;
    bool enabled = false, configured = false, known = false;
};

// A successful Set Features completion alone does not prove the controller
// accepted the table. Read back both APSTE and the data buffer.
template<class Request>
Result enable(uint64_t *table, Request request)
{
    Result r;
    uint32_t value = 0;
    r.status = request(false, value);
    if (r.status) return r;
    r.enabled = (value & 1u) != 0;
    r.known = expected(table);
    if (r.enabled || !r.known) return r;
    r.status = request(true, value);
    if (r.status) return r;
    r.configured = true;
    r.status = request(false, value);
    r.enabled = !r.status && (value & 1u);
    r.known = !r.status && expected(table);
    return r;
}

struct Link {
    uint32_t root = 0, card = 0; // Link Control before the change
    bool enabled = false;
};

// Firmware sets up the L1 substates of this link but leaves ASPM off, so the
// SSD's PHYs stay in L0 for good, in use and asleep. Root is the port's
// configuration space and Card the SSD's. PCIe r4.0 5.4.1.3: turn L1 on
// upstream first, off downstream first.
template<class Root, class Card>
Link enableL1(Root &root, Card &card)
{
    Link link;
    if (root.r32(0) != 0x011117cb || card.r32(0) != 0x501b2646 || (root.r32(0x70) & 255) != 0x10 ||
        (card.r32(0x80) & 255) != 0x10 || !(root.r32(0x80) & 0x20000000u)) return link;
    const uint32_t rootCap = root.r32(0x7c), cardCap = card.r32(0x8c);
    const unsigned limit = (card.r32(0x84) >> 9) & 7;
    if (!(rootCap & cardCap & (1u << 11)) || ((rootCap >> 15) & 7) > limit ||
        ((cardCap >> 15) & 7) > limit) return link;
    // Write the low half only, the upper half is Link Status with W1C bits.
    link.root = root.r32(0x80) & 0xffff;
    link.card = card.r32(0x90) & 0xffff;
    if ((link.root | link.card) & 3) return link;
    root.w32(0x80, link.root | 2);
    if ((root.r32(0x80) & 0xffff) != (link.root | 2)) {
        root.w32(0x80, link.root);
        return link;
    }
    card.w32(0x90, link.card | 2);
    if ((card.r32(0x90) & 0xffff) != (link.card | 2)) {
        card.w32(0x90, link.card);
        root.w32(0x80, link.root);
        return link;
    }
    link.enabled = true;
    return link;
}
} // namespace acer_nvme
