// clang++ -std=c++17 test_dec_slots.cpp -o /tmp/dec-slots && /tmp/dec-slots
#include "X1EDecSlots.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>
using namespace x1e_vpu33;

static constexpr uint32_t MiB = 1u << 20;

int main() {
    // 三路 4K（HEVC 约 493 MiB），剩下的地方还放得下几路 1080p。
    std::vector<DecSpan> u;
    auto open = [&](uint32_t bytes) {
        const uint32_t at = decFindRoom(u.data(), uint32_t(u.size()), bytes);
        if (at) u.push_back({at, at + bytes});
        return at;
    };
    assert(open(493 * MiB) == kDecWinBase[0] && open(493 * MiB) == kDecWinBase[0] + 493 * MiB);
    assert(open(493 * MiB) == kDecWinBase[1] && !open(493 * MiB));
    assert(open(130 * MiB) && open(130 * MiB) && !open(130 * MiB) && open(100 * MiB));
    u.erase(u.begin());                                                 // 关掉最早的一路，原处可再用
    assert(open(493 * MiB) == kDecWinBase[0]);
    u.clear();
    for (unsigned i = 0; i < kMaxDecSessions; ++i) assert(open(165 * MiB));   // 八路 1080p
    u.clear();
    assert(!open(993 * MiB) && open(992 * MiB) && !open(0));

    // 随机开关：在用的范围不重叠，也不出窗口；说没有空位时确实没有。
    std::mt19937 rng(168);
    std::vector<DecSpan> live;
    unsigned opened = 0, refused = 0;
    for (int n = 0; n < 200000; ++n) {
        if (live.size() == 2 * kMaxDecSessions || (!live.empty() && rng() % 2)) { live.erase(live.begin() + rng() % live.size()); continue; }
        const uint32_t bytes = (1u + rng() % 600u) * MiB, at = decFindRoom(live.data(), uint32_t(live.size()), bytes);
        auto clear = [&](uint64_t a) {
            for (const DecSpan &s : live) if (s.base < a + bytes && a < s.end) return false;
            return true;
        };
        if (!at) {
            ++refused;
            for (uint32_t w = 0; w < kDecWindows; ++w)
                for (uint64_t a = kDecWinBase[w]; a + bytes <= kDecWinEnd[w]; a += MiB) assert(!clear(a));
            continue;
        }
        assert(clear(at) && ((at >= kDecWinBase[0] && at + bytes <= kDecWinEnd[0]) || (at >= kDecWinBase[1] && at + bytes <= kDecWinEnd[1])));
        live.push_back({at, at + bytes}); ++opened;
    }
    printf("decoder placement: %u sessions, no overlap, %u refused for want of room\n", opened, refused);
}
