// clang++ -std=c++17 test_nvme_prp.cpp -o /tmp/nvme-prp && /tmp/nvme-prp
#include "X1ENVMePrp.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>

int main() {
    uint64_t list[512];
    auto fresh = [&](uint32_t room = 512) { X1ENVMePrp p; p.list = list; p.room = room; return p; };
    { auto p = fresh(); assert(p.add(0x1000, 512) && p.entries == 1 && p.first == 0x1000 && p.second(9) == 0); }
    { auto p = fresh(); assert(p.add(0x1e00, 512) && p.add(0x5000, 512) && p.second(9) == 0x5000); }            // 两页
    { auto p = fresh(); assert(p.add(0x1204, 0x3000) && p.entries == 4 && p.second(9) == 9 && list[2] == 0x4000); }
    { auto p = fresh(); assert(!p.add(0x1002, 512)); }                                                        // 没按 4 字节对齐
    { auto p = fresh(); assert(p.add(0x1000, 512) && !p.add(0x2000, 512)); }                                  // 前一段没到页尾
    { auto p = fresh(); assert(p.add(0x1000, 4096) && !p.add(0x2200, 512)); }                                 // 后一段不在页首
    { auto p = fresh(2); assert(p.add(0x1000, 3 * 4096) && !p.add(0x9000, 1)); }                              // 表满
    // 随机分页的缓冲，展开后逐字节还原。
    std::mt19937_64 rng(224);
    for (int n = 0; n < 20000; ++n) {
        const uint64_t off = (rng() % 1024) * 4, len = (1 + rng() % 2048) * 512;
        std::vector<uint64_t> pages((off + len + 4095) / 4096);
        for (auto &p : pages) p = (1 + rng() % 0xffffff) << 12;
        auto p = fresh(); auto check = X1ENVMePrp{}; check.room = 512;
        for (uint64_t at = 0; at < len;) {                                                                    // 相邻的物理页有时合成一段
            const uint64_t v = off + at; uint64_t seg = 4096 - v % 4096; uint64_t i = v / 4096;
            while (at + seg < len && i + 1 < pages.size() && pages[i + 1] == pages[i] + 4096) { seg += 4096; ++i; }
            if (seg > len - at) seg = len - at;
            assert(p.add(pages[v / 4096] + v % 4096, seg) && check.add(pages[v / 4096] + v % 4096, seg));
            at += seg;
        }
        assert(p.entries == pages.size() && check.entries == p.entries && p.first == pages[0] + off);
        for (size_t i = 1; i < pages.size(); ++i) assert(list[i - 1] == pages[i]);
    }
    puts("nvme prp: pass");
}
