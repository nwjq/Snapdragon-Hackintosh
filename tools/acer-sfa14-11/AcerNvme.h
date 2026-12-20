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
} // namespace acer_nvme
