#include "X1EAdrenoPreempt.h"
#include "X1ESurfaceFence.h"
#include <cassert>
#include <cstdio>

using namespace x1e_gpu;

static void checkTable()
{
    SurfaceFenceTable table;
    X1ESurfaceFenceReply reply{};
    const uint64_t desktop = 0x1000;
    const uint64_t background = 0x8000;
    table.recordSubmit(&desktop, 1, true, 1, 0);
    table.recordSubmit(&background, 1, true, 2, 1);
    table.query(desktop, &reply);
    assert(reply.matched && reply.ringFence[0] == 1 && !reply.ringFence[1]);
    table.query(0, &reply);
    assert(!reply.matched && reply.ringFence[0] == 1 && reply.ringFence[1] == 2);
    table.recordRecovery(1);
    table.recordSubmit(&background, 1, true, 3, 1);
    table.recordRecovery(1);
    table.query(desktop, &reply);
    assert(reply.unmanifestedFallback && reply.ringFence[1] == 2);
    table.recordRecovery(2);
    table.query(desktop, &reply);
    assert(reply.ringFence[1] == 3);
    const uint64_t missing = 0;
    table.recordSubmit(&missing, 1, true, 4, 0);
    table.recordSubmit(nullptr, 0, false, 5, 1);
    table.query(desktop, &reply);
    assert(reply.ringFence[0] == 4 && reply.ringFence[1] == 5);

    uint64_t lastWrite[1024][2]{};
    uint32_t random = 13;
    for (uint64_t fence = 6; fence < 100000; ++fence) {
        random = 1664525u * random + 1013904223u;
        const uint32_t index = random >> 22;
        const uint64_t page = (index + 1ULL) << 21;
        const uint32_t ring = random & 1u;
        lastWrite[index][ring] = fence;
        table.recordSubmit(&page, 1, true, fence, ring);
        table.query(page, &reply);
        assert(reply.matched && reply.targetFence == fence);
        assert(reply.ringFence[ring] == fence);
        assert(reply.ringFence[ring ^ 1u] >= lastWrite[index][ring ^ 1u]);
    }
    assert(table.overflowFence(0) && table.overflowFence(1));
}

static void checkDeadlines()
{
    X1ESurfaceFenceReply reply{};
    reply.ringFence[0] = 10;
    reply.ringFence[1] = 12;
    reply.globalFence = 12;
    uint64_t elapsed = 5;
    uint32_t calls = 0;
    auto now = [&]() { return elapsed; };
    auto wait = [&](uint64_t target, uint64_t remaining) {
        assert(remaining == 100 - elapsed);
        assert(target == (calls ? 12 : 10));
        ++calls;
        elapsed += 40;
        return true;
    };
    assert(waitForScanout(reply, 10, 100, now, wait));
    assert(calls == 2);
    calls = 0;
    elapsed = 60;
    assert(!waitForScanout(reply, 10, 100, now, wait));
    assert(calls == 1);
    elapsed = 0;
    calls = 0;
    auto failNewer = [&](uint64_t target, uint64_t) {
        ++calls;
        return target != 12;
    };
    assert(!waitForScanout(reply, 10, 100, now, failNewer) && calls == 2);
    reply.ringFence[0] = 0;
    calls = 0;
    assert(!waitForScanout(reply, 10, 100, now, failNewer) && calls == 1);
    reply = {};
    assert(!waitForScanout(reply, 12, 100, now, failNewer));
}

static void checkSlowFrames()
{
    X1ESurfaceFenceReply reply{};
    reply.ringFence[0] = 10;
    reply.globalFence = 12;
    uint64_t clock = 0, done = 0;
    uint32_t asked = 0, wantedFor = 1000;
    auto now = [&]() { return clock; };
    auto wait = [&](uint64_t, uint64_t remaining) { // the work is done at the time `done`
        const bool ok = done <= clock + remaining;
        clock = ok ? (done > clock ? done : clock) : clock + remaining;
        return ok;
    };
    auto wanted = [&]() { return ++asked <= wantedFor; };
    auto run = [&](uint64_t doneAt, uint64_t submitted = 10) {
        clock = asked = 0;
        done = doneAt;
        return waitForSlowScanout(reply, submitted, 50, 1000, now, wait, wanted);
    };
    assert(run(20) && clock == 20 && !asked);
    assert(run(275) && clock == 275 && asked == 5);
    assert(run(50) && clock == 50); // done just when the first budget ends: shown, not dropped
    assert(run(999) && clock == 999);
    assert(!run(5000) && clock == 1000 && asked == 19); // a hung GPU
    assert(!run(5000, 13) && clock == 50 && !asked); // a fence nobody submitted
    wantedFor = 2;
    assert(!run(5000) && clock == 150 && asked == 3); // the screen went off meanwhile
    assert(!waitForSlowScanout(reply, 10, 0, 1000, now, wait, wanted));
    wantedFor = 1000;
    uint32_t calls = 0;
    auto notReady = [&](uint64_t, uint64_t remaining) { // the GPU is being reset: every wait fails at once
        assert(remaining <= 50);
        ++calls;
        return false;
    };
    clock = asked = 0;
    assert(!waitForSlowScanout(reply, 10, 50, 1000, now, notReady, wanted) && calls == 20 && clock == 0);
}

int main()
{
    checkTable();
    checkDeadlines();
    checkSlowFrames();
    FenceRingMap mapping;
    uint32_t ring = 99;
    assert(!mapping.ringOf(0, &ring));
    mapping.record(0, 1);
    assert(mapping.ringOf(0, &ring) && ring == 1);
    mapping.record(FenceRingMap::kSize, 0);
    assert(!mapping.ringOf(0, &ring));
    assert(mapping.ringOf(FenceRingMap::kSize, &ring) && ring == 0);
    mapping.record(UINT32_MAX, 1);
    assert(mapping.ringOf(UINT32_MAX, &ring) && ring == 1);
    mapping.reset();
    assert(!mapping.ringOf(UINT32_MAX, &ring));
    puts("PASS dual ring deadlines, slot eviction, recovery epochs and fence rollover");
}
