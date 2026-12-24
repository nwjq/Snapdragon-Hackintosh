// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1EScanoutUbwc.h: Clean-room Sidecar UBWC 4.0 scanout binding table and geometry
// validator shared between X1EAdrenoService (GPU kext) and X1EGopDisplay (DPU kext).
// Host-testable with zero IOKit dependencies.

#ifndef X1E_SCANOUT_UBWC_H
#define X1E_SCANOUT_UBWC_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace x1e_gpu {

struct X1EScanoutUbwcLookup {
    void    *md;            // IOMemoryDescriptor* (caller receives +1 retain when matched)
    uint64_t firstPa;       // Physical address of page 0 (for per-ring X1ESurfaceFence & ScanWatch)
    uint64_t totalBytes;    // Total BO bytes (e.g. 21757952 = 0x14C0000)
    uint32_t iosurfaceId;
    uint32_t width;
    uint32_t height;
    uint32_t pixelOffset;   // 0x16000
    uint32_t pixelStride;   // 0x2E00
    uint32_t metaStride;    // 0xC0
    uint32_t format;        // 0 = BGRA8 (WZYX UBWC 4.0)
    uint64_t generation;    // Monotonic bind generation
    bool     matched;
};

struct X1EScanoutUbwcStats {
    uint32_t activeCount;
    uint64_t binds;
    uint64_t unbinds;
    uint64_t lookups;
    uint64_t hits;
};

// Validate UBWC 4.0 sidecar geometry against 32 MiB SMMU CB4 slot limit and macrotile/page rules.
inline bool validateScanoutUbwcGeom(uint32_t width, uint32_t height,
                                    uint32_t pixelOffset, uint32_t pixelStride,
                                    uint32_t metaStride, uint64_t boBytes)
{
    // The picture itself need not fill the last macrotile column or row, the buffer has to.
    if (width < 64u || height < 16u || width > 4096u || height > 4096u)
        return false;
    const uint32_t alignedWidth = (width + 63u) & ~63u, alignedHeight = (height + 15u) & ~15u;
    if ((pixelOffset & 0xFFFu) != 0u || pixelOffset < 4096u)
        return false;
    if (pixelStride < alignedWidth * 4u || (pixelStride & 0x3Fu) != 0u || pixelStride > 0xFFFFu)
        return false;
    if (metaStride < 64u || (metaStride & 0x3Fu) != 0u || metaStride > 0xFFFFu)
        return false;

    const uint64_t flagHeight = ((static_cast<uint64_t>(alignedHeight) / 4ULL) + 15ULL) & ~15ULL;
    const uint64_t flagMinBytes = (static_cast<uint64_t>(metaStride) * flagHeight + 4095ULL) & ~4095ULL;
    if (static_cast<uint64_t>(pixelOffset) < flagMinBytes)
        return false;

    const uint64_t needed = static_cast<uint64_t>(pixelOffset) +
                            static_cast<uint64_t>(pixelStride) * static_cast<uint64_t>(alignedHeight);
    static constexpr uint64_t kMaxSmmuSlotBytes = (32ULL << 20);
    if (boBytes < needed || boBytes > kMaxSmmuSlotBytes)
        return false;
    return true;
}

// The framebuffer sizes the built-in panel shows compressed, width << 16 | height: the whole framebuffer and, for a panel with
// several timings, theirs. An external display's pipes do not decode UBWC, so other sizes stay linear.
class ScanoutSizes {
public:
    static constexpr uint32_t kMax = 8u;

    void set(uint32_t whole, const uint32_t *timings, uint32_t count)
    {
        for (uint32_t i = 0; i < kMax; ++i)
            __atomic_store_n(&size_[i], i == 0u ? whole : timings && i <= count ? timings[i - 1u] : 0u, __ATOMIC_RELEASE);
    }
    bool has(uint32_t width, uint32_t height) const
    {
        if (!width || !height || width > 0xFFFFu || height > 0xFFFFu)
            return false;
        for (uint32_t i = 0; i < kMax; ++i)
            if (__atomic_load_n(&size_[i], __ATOMIC_ACQUIRE) == ((width << 16) | height))
                return true;
        return false;
    }

private:
    uint32_t size_[kMax] = {};
};

class ScanoutUbwcTable {
public:
    static constexpr uint32_t kSlots = 16u;

    struct Slot {
        uint64_t clientId = 0ULL;
        uint64_t boHandle = 0ULL;
        uint32_t iosurfaceId = 0u;
        bool     inUse = false;
        void    *md = nullptr;
        uint64_t firstPa = 0ULL;
        uint64_t totalBytes = 0ULL;
        uint32_t width = 0u;
        uint32_t height = 0u;
        uint32_t pixelOffset = 0u;
        uint32_t pixelStride = 0u;
        uint32_t metaStride = 0u;
        uint32_t format = 0u;
        uint64_t generation = 0ULL;
        uint64_t lastUsed = 0ULL;
    };

    void clear()
    {
        for (uint32_t i = 0; i < kSlots; ++i)
            slots_[i] = Slot{};
        clock_ = 0ULL;
        gen_ = 0ULL;
        stats_ = X1EScanoutUbwcStats{};
    }

    // Bind iosurfaceId -> md/boHandle. Caller provides +1 retained md.
    // If an existing entry is replaced or LRU-evicted, its old md is returned in *outReplacedMd
    // so the caller can release() it outside the lock.
    bool bind(uint64_t clientId, uint64_t boHandle, uint32_t iosurfaceId,
              void *md, uint64_t firstPa, uint64_t totalBytes,
              uint32_t width, uint32_t height,
              uint32_t pixelOffset, uint32_t pixelStride, uint32_t metaStride,
              uint32_t format, void **outReplacedMd)
    {
        if (outReplacedMd) *outReplacedMd = nullptr;
        if (!clientId || !boHandle || !iosurfaceId || !md || !firstPa)
            return false;
        if (!validateScanoutUbwcGeom(width, height, pixelOffset, pixelStride, metaStride, totalBytes))
            return false;

        int target = -1;
        for (uint32_t i = 0; i < kSlots; ++i) {
            if (slots_[i].inUse && slots_[i].iosurfaceId == iosurfaceId) {
                target = static_cast<int>(i);
                break;
            }
        }
        if (target < 0) {
            for (uint32_t i = 0; i < kSlots; ++i) {
                if (!slots_[i].inUse) {
                    target = static_cast<int>(i);
                    break;
                }
            }
        }
        if (target < 0) {
            uint64_t oldest = ~0ULL;
            for (uint32_t i = 0; i < kSlots; ++i) {
                if (slots_[i].lastUsed < oldest) {
                    oldest = slots_[i].lastUsed;
                    target = static_cast<int>(i);
                }
            }
        }
        if (target < 0)
            return false;

        Slot &s = slots_[target];
        if (s.inUse && s.md && outReplacedMd)
            *outReplacedMd = s.md;

        s.inUse       = true;
        s.clientId    = clientId;
        s.boHandle    = boHandle;
        s.iosurfaceId = iosurfaceId;
        s.md          = md;
        s.firstPa     = firstPa;
        s.totalBytes  = totalBytes;
        s.width       = width;
        s.height      = height;
        s.pixelOffset = pixelOffset;
        s.pixelStride = pixelStride;
        s.metaStride  = metaStride;
        s.format      = format;
        s.generation  = ++gen_;
        s.lastUsed    = ++clock_;
        stats_.binds++;
        recomputeActive();
        return true;
    }

    // Unbind by iosurfaceId (only permitted by the owning clientId).
    bool unbindBySurfaceId(uint64_t clientId, uint32_t iosurfaceId, void **outRemovedMd)
    {
        if (outRemovedMd) *outRemovedMd = nullptr;
        if (!clientId || !iosurfaceId)
            return false;
        for (uint32_t i = 0; i < kSlots; ++i) {
            Slot &s = slots_[i];
            if (s.inUse && s.iosurfaceId == iosurfaceId) {
                if (s.clientId != clientId)
                    return false;
                if (outRemovedMd) *outRemovedMd = s.md;
                s = Slot{};
                stats_.unbinds++;
                recomputeActive();
                return true;
            }
        }
        return false;
    }

    // Unbind all slots bound to (clientId, boHandle) (e.g. during BoFree).
    // Returns number of removed descriptors written into outRemovedMds[0..cap-1].
    uint32_t unbindByBoHandle(uint64_t clientId, uint64_t boHandle, void **outRemovedMds, uint32_t cap)
    {
        uint32_t removed = 0u;
        if (!clientId || !boHandle)
            return 0u;
        for (uint32_t i = 0; i < kSlots; ++i) {
            Slot &s = slots_[i];
            if (s.inUse && s.clientId == clientId && s.boHandle == boHandle) {
                if (outRemovedMds && removed < cap)
                    outRemovedMds[removed] = s.md;
                removed++;
                s = Slot{};
                stats_.unbinds++;
            }
        }
        if (removed)
            recomputeActive();
        return removed;
    }

    // Unbind all slots belonging to clientId (e.g. during clientClose).
    uint32_t unbindByClient(uint64_t clientId, void **outRemovedMds, uint32_t cap)
    {
        uint32_t removed = 0u;
        if (!clientId)
            return 0u;
        for (uint32_t i = 0; i < kSlots; ++i) {
            Slot &s = slots_[i];
            if (s.inUse && s.clientId == clientId) {
                if (outRemovedMds && removed < cap)
                    outRemovedMds[removed] = s.md;
                removed++;
                s = Slot{};
                stats_.unbinds++;
            }
        }
        if (removed)
            recomputeActive();
        return removed;
    }

    // Lookup by iosurfaceId. Caller must retain out->md under the same lock if matched.
    bool lookupBySurfaceId(uint32_t iosurfaceId, X1EScanoutUbwcLookup *out)
    {
        if (!out)
            return false;
        memset(out, 0, sizeof(*out));
        stats_.lookups++;
        if (!iosurfaceId)
            return false;
        for (uint32_t i = 0; i < kSlots; ++i) {
            Slot &s = slots_[i];
            if (s.inUse && s.iosurfaceId == iosurfaceId) {
                s.lastUsed       = ++clock_;
                out->md          = s.md;
                out->firstPa     = s.firstPa;
                out->totalBytes  = s.totalBytes;
                out->iosurfaceId = s.iosurfaceId;
                out->width       = s.width;
                out->height      = s.height;
                out->pixelOffset = s.pixelOffset;
                out->pixelStride = s.pixelStride;
                out->metaStride  = s.metaStride;
                out->format      = s.format;
                out->generation  = s.generation;
                out->matched     = true;
                stats_.hits++;
                return true;
            }
        }
        return false;
    }

    X1EScanoutUbwcStats stats() const { return stats_; }

    bool hasBindings() const { return __atomic_load_n(&stats_.activeCount, __ATOMIC_ACQUIRE) != 0; }

    uint32_t collectClientFirstPas(uint64_t clientId, uint64_t *outPas, uint32_t cap) const
    {
        if (!clientId || !outPas || !cap)
            return 0u;
        uint32_t n = 0u;
        for (uint32_t i = 0; i < kSlots && n < cap; ++i) {
            const Slot &s = slots_[i];
            if (!s.inUse || s.clientId != clientId || !s.firstPa)
                continue;
            bool dup = false;
            for (uint32_t j = 0; j < n; ++j) {
                if (outPas[j] == s.firstPa) {
                    dup = true;
                    break;
                }
            }
            if (!dup)
                outPas[n++] = s.firstPa;
        }
        return n;
    }

private:
    void recomputeActive()
    {
        uint32_t c = 0u;
        for (uint32_t i = 0; i < kSlots; ++i) {
            if (slots_[i].inUse) c++;
        }
        __atomic_store_n(&stats_.activeCount, c, __ATOMIC_RELEASE);
    }

    Slot slots_[kSlots]{};
    uint64_t clock_ = 0ULL;
    uint64_t gen_ = 0ULL;
    X1EScanoutUbwcStats stats_{};
};

} // namespace x1e_gpu

#endif // X1E_SCANOUT_UBWC_H
