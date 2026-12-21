// clang++ -std=c++17 test_dec_slots.cpp -o /tmp/dec-slots && /tmp/dec-slots
#include "X1EDecSlots.h"
#include <cassert>
#include <cstdio>
#include <random>
using namespace x1e_vpu33;

int main() {
    DecPlace p[8]{};
    uint8_t u[kMaxDecSessions]{};
    // 壁纸和一段网页视频共用一个窗口，4K 还能再开一路。
    assert(decPlaceSession(u, 1920, 1088, p[0]) && p[0].slot == 0); u[0] = 1;
    assert(decPlaceSession(u, 1920, 1088, p[1]) && p[1].slot == 2 && p[1].base == p[0].end); u[2] = 1;
    assert(decPlaceSession(u, 3840, 2160, p[2]) && p[2].slot == 1); u[1] = 2;
    assert(p[2].base == kDecWinBase[1] && p[2].end == kDecWinEnd[1]);
    assert(!decPlaceSession(u, 640, 360, p[3]));
    u[0] = 0;   // 低半窗空出后可重用，不能给 4K。
    assert(!decPlaceSession(u, 3840, 2160, p[3]));
    assert(decPlaceSession(u, 1920, 1088, p[3]) && p[3].slot == 0 && p[3].end == p[1].base);

    // 随机开关，所有在用的地址范围不得重叠。
    std::mt19937 rng(168);
    uint8_t v[kMaxDecSessions]{}; DecPlace live[kMaxDecSessions]{};
    unsigned opened = 0;
    for (int n = 0; n < 200000; ++n) {
        const uint32_t i = rng() % kMaxDecSessions;
        if (v[i]) { v[i] = 0; continue; }
        const bool big = rng() % 3 == 0;
        DecPlace q{};
        if (!decPlaceSession(v, big ? 3840 : 1920, big ? 2176 : 1088, q)) continue;
        assert(q.slot < kMaxDecSessions && !v[q.slot] && q.base < q.end);
        for (uint32_t k = 0; k < kMaxDecSessions; ++k)
            if (v[k]) assert(q.end <= live[k].base || live[k].end <= q.base);
        assert(q.end - q.base >= (big ? 860u : 430u) << 20);
        v[q.slot] = big ? 2 : 1; live[q.slot] = q; ++opened;
    }
    printf("decoder placement: %u sessions, no overlap\n", opened);
}
