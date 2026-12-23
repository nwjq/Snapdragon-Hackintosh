/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stdint.h>

// The physical pages of one NVMe command (Base Specification 2.0, 4.1.1): the first may start anywhere on a dword, the others start
// on a page, and only the last may end short of one.
struct X1ENVMePrp {
    static constexpr uint64_t kPage = 4096;
    uint64_t *list = nullptr;   // null to only check
    uint32_t room = 0;          // entries in the list
    uint32_t entries = 0;
    uint64_t first = 0;
    bool full = true;           // the last page so far is used to its end

    bool add(uint64_t pa, uint64_t len)
    {
        if (!len) return true;
        if (entries ? !full || (pa & (kPage - 1)) : (pa & 3) != 0) return false;
        while (len) {
            const uint64_t left = kPage - (pa & (kPage - 1)), n = left < len ? left : len;
            if (!entries) {
                first = pa;
            } else {
                if (entries > room) return false;
                if (list) list[entries - 1] = pa;
            }
            ++entries;
            full = n == left;
            pa += n;
            len -= n;
        }
        return true;
    }
    uint64_t second(uint64_t list_pa) const { return entries < 2 ? 0 : entries == 2 ? list[0] : list_pa; }
};
