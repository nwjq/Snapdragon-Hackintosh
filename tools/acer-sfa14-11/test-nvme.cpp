// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AcerNvme.h"
#include <cassert>

int main()
{
    using namespace acer_nvme;
    const char *model = "KINGSTON OM8PGP41024Q-A0";
    uint8_t id[4096] = {};
    id[263] = 4;
    id[265] = 1;
    id[2048 + 32 * 3 + 3] = id[2048 + 32 * 4 + 3] = 3;
    assert(supported(0x501b2646, model, id));
    assert(!supported(0x501a2646, model, id));
    assert(!supported(0x501b2646, "OTHER SSD", id));
    id[265] = 0;
    assert(!supported(0x501b2646, model, id));
    id[265] = 1;
    id[2048 + 32 * 4 + 3] = 1;
    assert(!supported(0x501b2646, model, id));

    for (unsigned mode = 0; mode < 8; ++mode) {
        uint64_t table[states] = {};
        unsigned n = 0;
        auto result = enable(table, [&](bool set, uint32_t &v) {
            ++n;
            if (set) {
                assert(n == 2 && expected(table));
                return mode == 4 ? 3 : 0;
            }
            assert(n == 1 || n == 3);
            table[0] = table[1] = table[2] = 0x12c18;
            table[3] = 0x138820;
            if (mode == 2 || (mode == 6 && n == 3)) table[1] = 0;
            v = mode == 1 || (n == 3 && mode != 7);
            return (mode == 3 || (mode == 5 && n == 3)) ? 1 : 0;
        });
        assert(n == (mode == 4 ? 2u : (mode >= 1 && mode <= 3) ? 1u : 3u));
        assert(result.configured == (n == 3));
        assert(result.enabled == (mode == 0 || mode == 1 || mode == 6));
        assert(result.known == (mode != 2 && mode != 3 && mode != 5 && mode != 6));
        assert((result.status != 0) == (mode == 3 || mode == 4 || mode == 5));
    }
}
