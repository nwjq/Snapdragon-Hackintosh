// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EFrameHold.h"
#include <cassert>
#include <cstdio>

using x1e_gpu::FrameHoldTable;

int main()
{
    FrameHoldTable t;
    assert(!t.mark() && !t.pending(0) && !t.pending(5) && !t.open(0));
    const uint64_t a = t.open(7), b = t.open(7);
    assert(a == 1 && b == 2 && t.mark() == b);
    // The next frame's ticket never delays this one.
    const uint32_t swapB = t.mark();
    const uint64_t c = t.open(7);
    assert(t.pending(swapB));
    assert(t.close(7, b) && t.pending(swapB));      // a still open
    assert(!t.close(8, a) && t.pending(swapB));     // not its owner
    assert(t.close(7, a) && !t.pending(swapB));
    assert(!t.close(7, a) && !t.close(7, 0) && !t.close(7, 99));
    assert(t.pending(t.mark()) && t.close(7, c) && !t.mark());
    // Every slot taken: refuse instead of overwriting, and recover once the oldest closes.
    uint64_t first = 0, last = 0;
    for (uint32_t i = 0; i < FrameHoldTable::kSlots; i++) {
        last = t.open(i & 1 ? 9 : 7);
        assert(last);
        if (!first) first = last;
    }
    assert(!t.open(7) && t.pending(last) && t.pending(first) && !t.pending(first - 1));
    assert(t.close(7, first) && t.open(7) == last + 1 && !t.close(7, first));
    // A client's exit clears its own tickets only.
    assert(t.closeAll(7) == 32 && t.mark() == last + 1 && t.pending(t.mark()));
    assert(t.closeAll(9) == 32 && !t.mark() && !t.pending(last + 1));
    // The low half wraps without producing the empty mark, and older marks still compare.
    FrameHoldTable w(0xFFFFFFFEull);
    const uint64_t x = w.open(7);
    const uint32_t markX = w.mark();
    const uint64_t y = w.open(7);
    assert(x == 0xFFFFFFFFull && markX == 0xFFFFFFFFu && y == 0x100000001ull && w.mark() == 1);
    assert(w.close(7, y) && w.pending(markX) && w.pending(1) && w.close(7, x) && !w.pending(markX));
    assert(w.open(7) && !w.pending(markX));
    std::printf("test_frame_hold: ALL PASSED\n");
}
