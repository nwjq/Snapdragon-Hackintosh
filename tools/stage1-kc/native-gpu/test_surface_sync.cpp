// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1ESurfaceSync.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace x1e_gpu;

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); std::exit(1); } } while (0)

static const void *at(uintptr_t n) { return reinterpret_cast<const void *>(0xfffffe2000000000ULL + n * 0x70); }

int main()
{
    // One write per ring is remembered, the newest one; naming a surface twice in a submission is no news.
    SurfaceSyncTable table{};
    SurfaceWrites a{}, b{};
    CHECK(!table.find(at(1)));
    CHECK(!table.findOrAdd(at(1), nullptr));
    CHECK(table.findOrAdd(at(1), &a) == &a && table.find(at(1)) == &a);
    CHECK(!a.fence[0] && !a.fence[1]);
    CHECK(a.record(0, 7) && !a.record(0, 7) && !a.record(0, 5) && a.record(1, 6) && a.record(0, 9));
    CHECK(a.fence[0] == 9 && a.fence[1] == 6);

    // A second client binding the same surface shares the entry and does not lose what is outstanding.
    CHECK(table.findOrAdd(at(1), &b) == &a && a.fence[0] == 9);

    // The surface is gone; the same address may come back for another one, with nothing outstanding.
    CHECK(table.remove(at(1)) == &a && !table.find(at(1)) && !table.remove(at(1)));
    CHECK(table.findOrAdd(at(1), &a) == &a && !a.fence[0] && !a.fence[1]);
    CHECK(table.remove(at(1)) == &a);

    // Far more surfaces than buckets, taken out in another order.
    constexpr uint32_t kMany = 5000;
    std::vector<SurfaceWrites> many(kMany);
    for (uint32_t i = 0; i < kMany; i++) {
        CHECK(table.findOrAdd(at(i), &many[i]) == &many[i]);
        CHECK(many[i].record(i & 1, i + 1));
    }
    for (uint32_t i = 0; i < kMany; i++)
        CHECK(table.find(at(i)) == &many[i] && many[i].fence[i & 1] == i + 1 && !many[i].fence[~i & 1]);
    for (uint32_t i = 0; i < kMany; i++) {
        const uint32_t k = (i * 2503u) % kMany;     // 2503 and 5000 have no common divisor
        CHECK(table.remove(at(k)) == &many[k] && !table.find(at(k)));
    }
    std::puts("ok");
}
