// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// What the GPU still has to finish before the CPU may look at an IOSurface. When a surface is locked for the CPU, IOSurface asks
// the driver that wrote it last and waits for the answer. Without one the reader gets whatever is drawn so far: WindowServer passes
// screen recording frames on as soon as their command buffer is submitted. IOSurface keeps a "device cache" object per surface and
// accelerator; behind each of them stands the last write of each ring. Pure logic, no IOKit: the GPU service holds the lock, owns
// the memory and does the waiting.

#ifndef X1E_SURFACE_SYNC_H
#define X1E_SURFACE_SYNC_H

#include <stdint.h>

namespace x1e_gpu {

struct SurfaceWrites {
    const void *cache;
    uint64_t fence[2];      // 0: this ring never wrote the surface
    SurfaceWrites *next;

    // Whether `fence` is news: a submission can name the same surface once per plane.
    bool record(uint32_t ring, uint64_t value)
    {
        uint64_t &last = fence[ring & 1u];
        if (value <= last)
            return false;
        last = value;
        return true;
    }
};

class SurfaceSyncTable {
public:
    static constexpr uint32_t kBuckets = 256;

    SurfaceWrites *find(const void *cache) const
    {
        SurfaceWrites *w = fBuckets[bucket(cache)];
        while (w && w->cache != cache)
            w = w->next;
        return w;
    }

    // The entry of `cache`: `fresh`, or the one another client has put in already.
    SurfaceWrites *findOrAdd(const void *cache, SurfaceWrites *fresh)
    {
        SurfaceWrites *known = find(cache);
        if (known || !fresh)
            return known;
        SurfaceWrites *&head = fBuckets[bucket(cache)];
        *fresh = {cache, {0, 0}, head};
        head = fresh;
        return fresh;
    }

    // Takes the entry out for the caller to free.
    SurfaceWrites *remove(const void *cache)
    {
        for (SurfaceWrites **link = &fBuckets[bucket(cache)]; *link; link = &(*link)->next) {
            SurfaceWrites *w = *link;
            if (w->cache != cache)
                continue;
            *link = w->next;
            w->next = nullptr;
            return w;
        }
        return nullptr;
    }

private:
    static uint32_t bucket(const void *cache)
    {
        const uint64_t key = reinterpret_cast<uintptr_t>(cache) >> 4;   // the allocator's alignment
        return static_cast<uint32_t>((key ^ key >> 8 ^ key >> 16) % kBuckets);
    }

    SurfaceWrites *fBuckets[kBuckets];
};

} // namespace x1e_gpu

#endif
