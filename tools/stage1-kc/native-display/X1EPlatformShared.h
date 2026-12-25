// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1EPlatformShared.h: Clean-room cross-kext shared platform bridge published on
// IOService::getPlatform() ("X1EPlatformSharedPtr") so independent MH_FILESET kexts
// (X1EGopDisplay, X1EI2CHID, X1EAdrenoProbe, future Audio/Iris/CDSP) share:
//   - G-1: Global TrustZone SCM / PAS transaction mutex (X1EScmLockGuard)
//   - S1/M3: Lockless HID/cursor interaction timestamp, CPU gov wake callback,
//            and max CPU cluster utilization for DDR bandwidth floor voting.

#pragma once

#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <libkern/c++/OSNumber.h>
#include <stdint.h>
#include "X1EPowerPolicy.h"

static constexpr uint64_t kX1EPlatformSharedMagic = 0x5831455348524431ULL; // 'X1ESHRD1'

struct X1EPlatformShared {
    uint64_t magic;
    IOLock *scmLock;
    volatile uint32_t scmOwnerTag;
    volatile uint32_t powerMode; // former padding before scmCallCount
    volatile uint64_t scmCallCount;
    volatile uint64_t scmContendCount;
    volatile uint64_t lastUserInputAbs;
    volatile uint64_t lastGovWakeAbs;
    volatile uint32_t cpuMaxClusterUtil;
    volatile uint32_t inputBoostDisabled;
    void (*volatile wakeCpuGovFn)(void);

    // G-2b: System S2Idle coordination & clamshell telemetry across kexts
    volatile uint32_t systemSleeping;
    volatile uint32_t displayOff;
    volatile uint32_t lidOpen;
    volatile uint32_t vpuActiveCount; // Active VPU33 decode/encode sessions requesting DDR BW floor
    void (*volatile hidPreSleepFn)(void);
    void (*volatile hidPostWakeFn)(void);
    void (*volatile gpuPreSleepFn)(void);
    void (*volatile gpuPostWakeFn)(void);

    // Stage 5 AirDrop A3: 2.4 GHz Wi-Fi/AWDL <-> BLE scan duty-cycle coexistence
    volatile uint32_t wifiBtCoex2gActive;
    volatile uint32_t reservedCoex;
    void (*volatile wifiBtCoexNotifyFn)(uint32_t active);
    volatile int displayTouchMode;
    volatile uint32_t displayHubSeen;

    // Stage N (CDSP NPU): DDR bandwidth floor & shared RSC/RPMh serialization
    volatile uint32_t cdspActiveCount;
    // Protected by rpmhLock. Occupies the old padding before the pointer.
    uint32_t vpuMxcFloor;
    IOLock *rpmhLock;
    volatile uint32_t memoryVoteEpoch; // bumped by whoever else writes the SH0/MC0 votes, the CPU governor votes again
    volatile uint32_t gpuGovernorIdle; // set while the GPU governor waits on it with the GPU asleep, input and work wake it
    volatile uint32_t videoMpps;       // million pixels a second through the video block, ~0 before the first measurement
    volatile uint64_t videoFrameAbs;   // its last frame or opened session
    void (*volatile loaderBusFn)(bool on); // keeps the crypto engine's way to memory open, see X1EPasBus.h
    IOLock *smmuLock; // see X1ESmmuLockGuard
};

static inline X1EPlatformShared *x1ePlatformShared()
{
    static X1EPlatformShared *sCached = nullptr;
    X1EPlatformShared *p = __atomic_load_n(&sCached, __ATOMIC_ACQUIRE);
    if (p && p->magic == kX1EPlatformSharedMagic)
        return p;

    IOService *plat = reinterpret_cast<IOService *>(IOService::getPlatform());
    if (!plat)
        return nullptr;

    OSObject *obj = plat->copyProperty("X1EPlatformSharedPtr");
    OSNumber *num = OSDynamicCast(OSNumber, obj);
    if (num) {
        const uint64_t addr = num->unsigned64BitValue();
        if (addr) {
            X1EPlatformShared *cand = reinterpret_cast<X1EPlatformShared *>(static_cast<uintptr_t>(addr));
            if (cand->magic == kX1EPlatformSharedMagic) {
                __atomic_store_n(&sCached, cand, __ATOMIC_RELEASE);
                p = cand;
            }
        }
    }
    if (obj)
        obj->release();
    return p;
}

// Million pixels a second to provide memory for: 0 without video or with a paused one.
static inline uint32_t x1eVideoMpps(const X1EPlatformShared *shared)
{
    if (!shared) return 0;
    const uint64_t now = mach_absolute_time(), frame = __atomic_load_n(&shared->videoFrameAbs, __ATOMIC_RELAXED);
    uint64_t ns = 0;
    if (now > frame) absolutetime_to_nanoseconds(now - frame, &ns);
    return x1e_power::videoLoad(__atomic_load_n(&shared->vpuActiveCount, __ATOMIC_RELAXED),
                                __atomic_load_n(&shared->videoMpps, __ATOMIC_RELAXED), ns);
}

static inline void x1ePlatformSharedFree(X1EPlatformShared *p)
{
    if (p->scmLock) IOLockFree(p->scmLock);
    if (p->rpmhLock) IOLockFree(p->rpmhLock);
    if (p->smmuLock) IOLockFree(p->smmuLock);
    IOFree(p, sizeof(X1EPlatformShared));
}

static inline X1EPlatformShared *x1ePlatformSharedInit()
{
    if (X1EPlatformShared *existing = x1ePlatformShared())
        return existing;

    IOService *plat = reinterpret_cast<IOService *>(IOService::getPlatform());
    if (!plat)
        return nullptr;

    auto *p = static_cast<X1EPlatformShared *>(IOMallocZero(sizeof(X1EPlatformShared)));
    if (!p)
        return nullptr;
    p->scmLock = IOLockAlloc();
    p->rpmhLock = IOLockAlloc();
    p->smmuLock = IOLockAlloc();
    if (!p->scmLock || !p->rpmhLock || !p->smmuLock) {
        x1ePlatformSharedFree(p);
        return nullptr;
    }
    p->magic = kX1EPlatformSharedMagic;
    __asm__ volatile("dmb ish" ::: "memory");

    OSNumber *num = OSNumber::withNumber(static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(p)), 64u);
    if (!num) {
        x1ePlatformSharedFree(p);
        return nullptr;
    }
    // Four drivers call this as they start, in any order and at the same time. With two structures they would not share a lock.
    plat->lockForArbitration();
    const bool first = !x1ePlatformShared();
    if (first) plat->setProperty("X1EPlatformSharedPtr", num);
    plat->unlockForArbitration();
    num->release();
    if (!first) x1ePlatformSharedFree(p);
    return x1ePlatformShared();
}

static inline X1EPlatformShared *x1ePlatformSharedWait(uint32_t maxWaitMs)
{
    for (uint32_t waited = 0; waited <= maxWaitMs; waited += 10u) {
        if (X1EPlatformShared *p = x1ePlatformShared())
            return p;
        if (waited < maxWaitMs)
            IOSleep(10);
    }
    return x1ePlatformShared();
}

static inline void x1eNoteUserInteraction()
{
    X1EPlatformShared *s = x1ePlatformShared();
    if (!s || __atomic_load_n(&s->inputBoostDisabled, __ATOMIC_RELAXED) != 0u)
        return;
    const uint64_t now = mach_absolute_time();
    __atomic_store_n(&s->lastUserInputAbs, now, __ATOMIC_RELEASE);
    if (__atomic_load_n(&s->gpuGovernorIdle, __ATOMIC_SEQ_CST))
        thread_wakeup(reinterpret_cast<event_t>(const_cast<uint32_t *>(&s->gpuGovernorIdle)));
    void (*wakeFn)(void) = __atomic_load_n(&s->wakeCpuGovFn, __ATOMIC_ACQUIRE);
    if (wakeFn) {
        uint64_t prevWake = __atomic_load_n(&s->lastGovWakeAbs, __ATOMIC_RELAXED);
        uint64_t dtNs = 0;
        if (now > prevWake)
            absolutetime_to_nanoseconds(now - prevWake, &dtNs);
        if (prevWake == 0 || dtNs >= 4000000ULL) {
            if (__atomic_compare_exchange_n(&s->lastGovWakeAbs, &prevWake, now, true,
                                            __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
                wakeFn();
            }
        }
    }
}

struct X1EScmLockGuard {
    X1EPlatformShared *shared = nullptr;
    IOLock *locked = nullptr;
    void (*bus)(bool) = nullptr;

    // loader: a call that loads, checks, starts or stops the firmware of another processor
    explicit X1EScmLockGuard(uint32_t ownerTag, uint32_t waitMs = 300u, bool loader = true)
    {
        shared = x1ePlatformSharedWait(waitMs);
        if (shared && shared->scmLock) {
            if (!IOLockTryLock(shared->scmLock)) {
                __atomic_add_fetch(&shared->scmContendCount, 1ULL, __ATOMIC_RELAXED);
                IOLockLock(shared->scmLock);
            }
            locked = shared->scmLock;
            __atomic_store_n(&shared->scmOwnerTag, ownerTag, __ATOMIC_RELEASE);
            __atomic_add_fetch(&shared->scmCallCount, 1ULL, __ATOMIC_RELAXED);
            if (loader && (bus = __atomic_load_n(&shared->loaderBusFn, __ATOMIC_ACQUIRE))) bus(true);
        }
    }

    ~X1EScmLockGuard()
    {
        if (locked) {
            if (bus) bus(false);
            if (shared)
                __atomic_store_n(&shared->scmOwnerTag, 0u, __ATOMIC_RELEASE);
            IOLockUnlock(locked);
        }
    }

    X1EScmLockGuard(const X1EScmLockGuard &) = delete;
    X1EScmLockGuard &operator=(const X1EScmLockGuard &) = delete;
};

template <IOLock *X1EPlatformShared::*Which> struct X1ESharedLockGuard {
    X1EPlatformShared *shared = nullptr;
    IOLock *locked = nullptr;

    explicit X1ESharedLockGuard(uint32_t waitMs = 300u)
    {
        shared = x1ePlatformSharedWait(waitMs);
        if (shared && shared->*Which) {
            IOLockLock(shared->*Which);
            locked = shared->*Which;
        }
    }

    ~X1ESharedLockGuard()
    {
        if (locked)
            IOLockUnlock(locked);
    }

    X1ESharedLockGuard(const X1ESharedLockGuard &) = delete;
    X1ESharedLockGuard &operator=(const X1ESharedLockGuard &) = delete;
};
using X1ERpmhLockGuard = X1ESharedLockGuard<&X1EPlatformShared::rpmhLock>;
// Taken by every driver while it claims or gives back a context bank and stream slots of the apps SMMU. They find free ones by
// reading the registers. Two at a time could pick the same, and then one device uses the page tables of the other.
using X1ESmmuLockGuard = X1ESharedLockGuard<&X1EPlatformShared::smmuLock>;
