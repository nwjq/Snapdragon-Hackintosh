// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// Tells IOSurface which surfaces the GPU has written, so that locking one for the CPU waits until it is drawn. IOSurface.kext keeps
// a "device cache" per surface and accelerator for this: a driver makes it the current one with every submission that writes the
// surface, and the next CPU lock takes it off again and has the driver wait. No SDK declares this part of the C++ interface. The
// names below are the exported ones, the operations are answered the way their callers in IOSurface.kext expect.
// Belongs to X1EAdrenoService.cpp, which includes it once.

#ifndef X1E_SURFACE_CACHE_H
#define X1E_SURFACE_CACHE_H

#include "X1EAdrenoCp.h"
#include "X1ESurfaceSync.h"

#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <sys/queue.h>

class IOSurface;
class IOSurfaceDeviceCache;
class IOSurfaceRoot;
class IOSurfaceSharedEvent;

namespace x1e_gpu {

typedef void (*SurfaceCacheControl)(void *accelerator, IOSurfaceDeviceCache *cache, uint32_t operation, uint64_t a, uint64_t b);

extern "C" {
IOSurfaceRoot *iosurfaceRoot() __asm("__ZN13IOSurfaceRoot4rootEv");
uint32_t iosurfaceNewAcceleratorId(IOSurfaceRoot *, void *accelerator) __asm("__ZN13IOSurfaceRoot27generateUniqueAcceleratorIDEPv");
IOSurface *iosurfaceLookup(IOSurfaceRoot *, uint32_t id, task_t task) __asm("__ZN13IOSurfaceRoot13lookupSurfaceEjP4task");
IOSurfaceDeviceCache *iosurfaceDeviceCache(IOSurface *, void *accelerator, uint32_t acceleratorId, uint32_t which)
    __asm("__ZN9IOSurface25deviceCacheForAcceleratorEPvjj");
void iosurfaceCacheSetControl(IOSurfaceDeviceCache *, void *target, SurfaceCacheControl)
    __asm("__ZN20IOSurfaceDeviceCache14setControlFuncEPvPFvS0_PS_jyyE");
void iosurfaceCacheSetCurrent(IOSurfaceDeviceCache *) __asm("__ZN20IOSurfaceDeviceCache10setCurrentEv");
void iosurfaceCacheMemoryValid(IOSurfaceDeviceCache *, bool flush) __asm("__ZN20IOSurfaceDeviceCache20processorDataUpdatedEb");
void iosurfaceEventSignal(IOSurfaceSharedEvent *, uint64_t value) __asm("__ZN20IOSurfaceSharedEvent15signalCompletedEy");
}

static inline OSObject *asObject(void *p) { return static_cast<OSObject *>(p); }   // the first and only base of IOSurface's classes

static volatile int32_t gX1ESurfaceSync = 1;    // debug.x1e_surface_sync. 0: the CPU reads surfaces as they are

// What the GPU was given for a surface so far, one fence for each of its rings.
struct SurfaceFences {
    uint64_t ring[2];

    bool done() const
    {
        for (const uint64_t fence : ring)
            if (fence && x1eGpuWaitFence(fence, 0) == kIOReturnTimeout)
                return false;
        return true;
    }

    // Returns the time it took. Does not wait for ever: a GPU that is stuck is reset long before.
    uint64_t wait() const
    {
        constexpr uint64_t kStepNs = 50000000ULL;       // a single wait of half a second would count as a hang and reset the GPU
        constexpr uint64_t kLimitNs = 5000000000ULL;
        const uint64_t begin = mach_absolute_time();
        uint64_t took = 0;
        for (const uint64_t fence : ring) {
            while (fence && took < kLimitNs && x1eGpuWaitFence(fence, kStepNs) == kIOReturnTimeout)
                absolutetime_to_nanoseconds(mach_absolute_time() - begin, &took);
            if (took >= kLimitNs) {
                static uint32_t times;
                const uint32_t n = __atomic_add_fetch(&times, 1u, __ATOMIC_RELAXED);
                if (n <= 8 || n % 64 == 0)
                    IOLog("[x1e-gpu] a surface is used before it is drawn: fence %llu still missing after %llu ms (%u times)\n",
                          fence, took / 1000000ULL, n);
                return took;
            }
        }
        absolutetime_to_nanoseconds(mach_absolute_time() - begin, &took);
        return took;
    }
};

// Signals events in the order they came, each when the drawing before it is done. The thread that presents does not wait.
class SurfaceSignals {
public:
    bool start()
    {
        STAILQ_INIT(&fPending);
        thread_t thread;
        if (!(fLock = IOLockAlloc()) || kernel_thread_start(run, this, &thread) != KERN_SUCCESS)
            return false;
        thread_deallocate(thread);
        return true;
    }

    // False if the caller can signal right away. It has to do that itself, after waiting, when memory is short as well.
    bool add(IOSurfaceSharedEvent *event, uint64_t value, const SurfaceFences &fences)
    {
        IOLockLock(fLock);
        const bool idle = STAILQ_EMPTY(&fPending);
        IOLockUnlock(fLock);
        if (idle && fences.done())
            return false;
        auto *signal = static_cast<Pending *>(IOMalloc(sizeof(Pending)));
        if (!signal)
            return false;
        signal->event = event;
        signal->value = value;
        signal->fences = fences;
        asObject(event)->retain();
        IOLockLock(fLock);
        STAILQ_INSERT_TAIL(&fPending, signal, link);
        if (STAILQ_FIRST(&fPending) == signal)
            IOLockWakeup(fLock, this, true);
        IOLockUnlock(fLock);
        return true;
    }

private:
    struct Pending {
        IOSurfaceSharedEvent *event;
        uint64_t value;
        SurfaceFences fences;
        STAILQ_ENTRY(Pending) link;
    };

    static void run(void *self, wait_result_t) { static_cast<SurfaceSignals *>(self)->run(); }
    void run()
    {
        thread_set_thread_name(current_thread(), "x1e-surface-signal");
        IOLockLock(fLock);
        for (;;) {
            while (STAILQ_EMPTY(&fPending))
                IOLockSleep(fLock, this, THREAD_UNINT);
            Pending *signal = STAILQ_FIRST(&fPending);      // stays there until it is done, for the ones behind it
            IOLockUnlock(fLock);
            signal->fences.wait();
            iosurfaceEventSignal(signal->event, signal->value);
            asObject(signal->event)->release();
            IOLockLock(fLock);
            STAILQ_REMOVE_HEAD(&fPending, link);
            IOFree(signal, sizeof(*signal));
        }
    }

    IOLock *fLock;
    STAILQ_HEAD(, Pending) fPending;
};

class SurfaceCaches {
public:
    struct Stats {
        uint32_t bound;             // surfaces a client can write now
        uint64_t writes, waits, waitNs, waitMaxNs, signals, deferred;
    };

    static bool start()
    {
        if (!sReady) {
            sTable = static_cast<SurfaceSyncTable *>(IOMallocZero(sizeof(SurfaceSyncTable)));
            sLock = IOSimpleLockAlloc();
            sReady = sTable && sLock && sSignals[0].start() && sSignals[1].start();
        }
        return sReady;
    }

    static bool ready() { return sReady; }

    // The write record of surface `id`, if `task` has access to it. Holds the surface until unbind().
    static SurfaceWrites *bind(IOService *accelerator, uint32_t id, task_t task)
    {
        IOSurfaceRoot *root = ready() ? iosurfaceRoot() : nullptr;
        IOSurface *surface = root ? iosurfaceLookup(root, id, task) : nullptr;
        if (!surface)
            return nullptr;
        // With 0 as its number a device cache counts as the CPU's own, and nobody waits for it.
        if (!__atomic_load_n(&sAcceleratorId, __ATOMIC_ACQUIRE)) {
            uint32_t none = 0;
            const uint32_t number = iosurfaceNewAcceleratorId(root, accelerator);
            __atomic_compare_exchange_n(&sAcceleratorId, &none, number, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
        }
        IOSurfaceDeviceCache *cache = iosurfaceDeviceCache(surface, accelerator, sAcceleratorId, 0);
        asObject(surface)->release();
        if (!cache)
            return nullptr;

        auto *fresh = static_cast<SurfaceWrites *>(IOMalloc(sizeof(SurfaceWrites)));
        IOSimpleLockLock(sLock);
        SurfaceWrites *writes = sTable->findOrAdd(cache, fresh);
        if (writes && writes == fresh)
            sStats.bound++;
        IOSimpleLockUnlock(sLock);
        if (fresh && writes != fresh)
            IOFree(fresh, sizeof(*fresh));
        if (!writes) {
            asObject(cache)->release();
            return nullptr;
        }
        iosurfaceCacheSetControl(cache, writes, control);
        return writes;
    }

    // May free the surface: not under a lock that somebody holds while locking surfaces.
    static void unbind(SurfaceWrites *writes) { asObject(cacheOf(writes))->release(); }

    // After the submission: whoever is handed the surface now finds its fence.
    static void written(SurfaceWrites *writes, uint32_t ring, uint64_t fence)
    {
        if (!__atomic_load_n(&gX1ESurfaceSync, __ATOMIC_RELAXED))
            return;
        IOSimpleLockLock(sLock);
        const bool news = writes->record(ring, fence);
        if (news)
            sStats.writes++;
        IOSimpleLockUnlock(sLock);
        if (!news)
            return;
        iosurfaceCacheSetCurrent(cacheOf(writes));
        // The GPU writes to memory, there is no other copy. Without this a surface that becomes purgeable is emptied at once.
        iosurfaceCacheMemoryValid(cacheOf(writes), false);
    }

    static Stats stats()
    {
        Stats s{};
        if (ready()) {
            IOSimpleLockLock(sLock);
            s = sStats;
            IOSimpleLockUnlock(sLock);
        }
        return s;
    }

private:
    enum : uint32_t { kWait = 2, kRelease = 3, kGone = 4, kSignal = 9 };    // the others are about memory of the accelerator's own

    struct Signal {
        uint64_t operation, value;
        IOSurfaceSharedEvent *event;
        uint32_t result;
    };

    static IOSurfaceDeviceCache *cacheOf(SurfaceWrites *writes)
    {
        return static_cast<IOSurfaceDeviceCache *>(const_cast<void *>(writes->cache));
    }

    // From the thread that wants to look at the surface, without the surface's lock except for kGone.
    static void control(void *, IOSurfaceDeviceCache *cache, uint32_t operation, uint64_t a, uint64_t)
    {
        switch (operation) {
        case kWait: {
            const SurfaceFences fences = fencesOf(cache);
            if (fences.done())
                break;
            const uint64_t took = fences.wait();
            IOSimpleLockLock(sLock);
            sStats.waits++;
            sStats.waitNs += took;
            if (took > sStats.waitMaxNs)
                sStats.waitMaxNs = took;
            IOSimpleLockUnlock(sLock);
            break;
        }
        case kRelease:      // the reference IOSurface took on the cache for the calls before
            asObject(cache)->release();
            break;
        case kGone: {
            IOSimpleLockLock(sLock);
            SurfaceWrites *writes = sTable->remove(cache);
            if (writes)
                sStats.bound--;
            IOSimpleLockUnlock(sLock);
            if (writes)
                IOFree(writes, sizeof(*writes));
            break;
        }
        case kSignal: {     // CAMetalLayer shows a drawable once this event says that it is drawn
            auto *signal = reinterpret_cast<Signal *>(a);
            if (signal->operation || !signal->event)
                break;
            const SurfaceFences fences = fencesOf(cache);
            // One queue for each ring, so that a slow job of an application does not hold up the window server.
            const bool deferred = sSignals[fences.ring[1] ? 1 : 0].add(signal->event, signal->value, fences);
            if (!deferred) {
                fences.wait();
                iosurfaceEventSignal(signal->event, signal->value);
            }
            signal->result = kIOReturnSuccess;
            IOSimpleLockLock(sLock);
            sStats.signals++;
            sStats.deferred += deferred;
            IOSimpleLockUnlock(sLock);
            break;
        }
        }
    }

    static SurfaceFences fencesOf(const void *cache)
    {
        SurfaceFences fences{};
        IOSimpleLockLock(sLock);
        if (const SurfaceWrites *writes = sTable->find(cache))
            fences = {{writes->fence[0], writes->fence[1]}};
        IOSimpleLockUnlock(sLock);
        return fences;
    }

    inline static bool sReady = false;
    inline static SurfaceSyncTable *sTable = nullptr;   // on the heap: the collection's __DATA has no room to spare
    inline static IOSimpleLock *sLock = nullptr;        // innermost, never held across a call into IOSurface
    inline static SurfaceSignals sSignals[2];
    inline static uint32_t sAcceleratorId = 0;
    inline static Stats sStats{};
};

} // namespace x1e_gpu

#endif
