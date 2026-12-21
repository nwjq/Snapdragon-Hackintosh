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

    struct Space {
        uint32_t reg[64]{};
        int stuck = -1;
        unsigned writes = 0;
        uint32_t r32(uint32_t o) const { return reg[o / 4]; }
        void w32(uint32_t o, uint32_t v)
        {
            assert(!(v >> 16)); // never touch Link Status
            ++writes;
            if (stuck != (int)o) reg[o / 4] = (reg[o / 4] & 0xffff0000u) | v;
        }
    };
    auto pair = [](Space &rp, Space &ep) {
        rp.reg[0] = 0x011117cb; rp.reg[0x70/4] = 0x10; rp.reg[0x7c/4] = 1u << 11 | 4u << 15; rp.reg[0x80/4] = 0x20000040;
        ep.reg[0] = 0x501b2646; ep.reg[0x80/4] = 0x10; ep.reg[0x84/4] = 6u << 9;
        ep.reg[0x8c/4] = 1u << 11 | 6u << 15; ep.reg[0x90/4] = 0x40;
    };
    for (unsigned mode = 0; mode < 8; ++mode) {
        Space rp, ep;
        pair(rp, ep);
        if (mode == 1) ep.reg[0] = 0x501a2646;
        if (mode == 2) rp.reg[0x80/4] = 0x40;           // link down
        if (mode == 3) ep.reg[0x84/4] = 5u << 9;        // exit latency over the SSD's limit
        if (mode == 4) rp.reg[0x80/4] |= 1;             // firmware already chose ASPM
        if (mode == 5) rp.stuck = 0x80;
        if (mode == 6) ep.stuck = 0x90;
        if (mode == 7) ep.reg[0x8c/4] &= ~(1u << 11);
        const uint32_t before = rp.reg[0x80/4], card = ep.reg[0x90/4];
        const auto link = enableL1(rp, ep);
        assert(link.enabled == (mode == 0));
        assert(rp.reg[0x80/4] == (mode ? before : before | 2));
        assert(ep.reg[0x90/4] == (mode ? card : card | 2));
        assert((rp.writes + ep.writes != 0) == (mode == 0 || mode == 5 || mode == 6));
    }
}
