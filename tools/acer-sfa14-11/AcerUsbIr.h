#pragma once

// Dedicated USB2 host. The capability register and the runtime register
// layout here belong only to the camera, never to the external USB ports.
static struct {
    bool enabled;
    void *controller;
    uintptr_t start;
    uint32_t runtime, doorbell, logical;
    uint32_t shadow[16];
    uint32_t physicalPort, status, resets;
    uint32_t caps, reads, writes, irq, rings, io, command;
} acerIR;

extern "C" vm_offset_t ml_static_ptovirt(vm_offset_t);
extern "C" boolean_t pmap_valid_page(ppnum_t);

// DMA for this controller is identity mapped by setupUsbSmmuCoherency.
// Only consume the ERST and context pointers supplied by the USB host.
static volatile XhciTrb *cameraTrb(uint64_t pa)
{
    if (!pa || (pa & 15) || pa >= (1ULL << 36) || !pmap_valid_page(static_cast<ppnum_t>(pa >> PAGE_SHIFT))) return nullptr;
    return reinterpret_cast<volatile XhciTrb *>(ml_static_ptovirt(pa));
}

struct CameraQueue {
    uint64_t table;
    unsigned index, phase, entries;
    void reset(uint64_t phys) {
        index = 0;
        phase = 1;
        entries = 0;
        table = phys & ~63ULL;
    }
    volatile XhciTrb *entry() {
        auto *desc = cameraTrb(table);
        if (!desc) return nullptr;
        const unsigned n = desc->status & 0xffffu;
        if (n < 16 || n > 4096 || index >= n || !desc->param || (desc->param & 63)) return nullptr;
        entries = n;
        return cameraTrb(desc->param + index * 16);
    }
    void advance() {
        if (++index == entries) { index = 0; phase ^= 1; }
    }
};

static CameraQueue hardwareQueue;
// The fixed camera can append control and video transfers independently.
// Keep each link and its cycle only for the lifetime of the running ring.
static uint64_t controlTail, videoTail;
static void resetCameraTail()
{
    __atomic_store_n(&controlTail, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&videoTail, 0, __ATOMIC_RELEASE);
}

#ifndef ACER_USB_IR_TEST
// Use one private hardware ring. Relaying directly from the system's IR0
// exposes every transfer to both the command and the transfer handlers.
static IOBufferMemoryDescriptor *cameraEvents;
static uint64_t cameraTable;
static uint64_t primaryReg[2];

static bool prepareCameraEvents()
{
    cameraEvents = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, static_cast<IOOptionBits>(kIODirectionInOut) | kIOMemoryPhysicallyContiguous,
        32768, 0x0000000FFFFFC000ULL);
    if (!cameraEvents) return false;
    cameraTable = cameraEvents->getPhysicalAddress() + 16384;
    return (cameraTable & 16383) == 0;
}

static void resetCameraEvents()
{
    resetCameraTail();
    bzero(cameraEvents->getBytesNoCopy(), 32768);
    auto *table = cameraTrb(cameraTable);
    table->param = cameraTable - 16384;
    table->status = 1024;
    hardwareQueue.reset(cameraTable);
    __asm__ volatile("dsb sy" ::: "memory");
}

#endif
static CameraQueue irQueue[3];
// CSS saves the physical producer position. While macOS replays the
// logical registers before CRS, keep the corresponding consumers too.
static bool cameraSaved;
static bool cameraRestoreTable(unsigned ir, uint64_t value)
{
    return cameraSaved && value && (value & ~63ULL) == irQueue[ir].table;
}

static uint64_t cameraDequeue(uint64_t ring)
{
    return ring + (cameraSaved ? hardwareQueue.index * sizeof(XhciTrb) : 0);
}

static unsigned irWrap;
static uint32_t cameraCommand(uint32_t command)
{
    constexpr uint32_t run = 1u, reset = 2u, save = 1u << 8;
    if (command & (run | reset)) cameraSaved = false;
    else if (command & save) cameraSaved = true;
    constexpr uint32_t stopInU3 = 1u << 11;
    return command & ~stopInU3;
}
static unsigned irDispatch[3], irAck[3];
static unsigned isochTarget[3], isochCode[4], isochED;
static unsigned irCount[3], irMissed, irNormalized, irLast;
static uint32_t irPackets[3];

static unsigned acerRoute()
{
    unsigned mask = 0;
    CameraQueue &source = hardwareQueue;
    for (unsigned limit = 0; limit < 256; ++limit) {
        volatile XhciTrb *event = source.entry();
        if (!event) break;
        uint32_t flags = event->control;
        if ((flags & 1u) != source.phase) break;
        __asm__ volatile("dmb oshld" ::: "memory");
        const unsigned type = (flags >> 10) & 63u;
        // A command completion or port change can invalidate the endpoint.
        if (type == 33u || type == 34u) resetCameraTail();
        if (type == 39u) ++irWrap;
        const unsigned dci = (flags >> 16) & 31u;
        const unsigned route = type != 32u ? 0u : dci == 3u ? 2u : 1u;
        if (type == 32u) {
            irLast = event->status >> 24;
            if (dci == 1 && irLast != 1 && irLast != 13)
                __atomic_store_n(&controlTail, 0, __ATOMIC_RELEASE);
            if (dci == 3) {
                ++isochCode[irLast == 1 ? 0 : irLast == 13 ? 1 : irLast == 23 ? 2 : 3];
                if (flags & 4) ++isochED;
                if (irLast != 1 && irLast != 13) __atomic_store_n(&videoTail, 0, __ATOMIC_RELEASE);
            }
        }
        CameraQueue &q = irQueue[route];
        auto *dest = q.entry();
        if (dest) {
            dest->param = event->param;
            dest->status = event->status;
            __asm__ volatile("dmb oshst" ::: "memory");
            dest->control = (flags & ~1u) | q.phase;
            q.advance();
            ++irCount[route];
            mask |= 1u << route;
        } else ++irMissed;
        source.advance();
    }
    __asm__ volatile("dsb sy" ::: "memory");
    return mask;
}

// Fold the two logical transfer targets onto IR0 before ringing a doorbell.
static void cameraDoorbell(volatile uint32_t *base, unsigned slot, unsigned dci)
{
    if (!slot || slot > 64 || !dci || dci > 31) return;
    uint64_t dcbaa = (uint64_t(base[0x54/4]) << 32) | base[0x50/4];
    if (!(dcbaa & ~63ULL)) return;
    auto *entry = cameraTrb((dcbaa & ~63ULL) + (slot & ~1u) * 8);
    if (!entry) return;
    uint64_t device = reinterpret_cast<volatile uint64_t *>(entry)[slot & 1u];
    if (!device || (device & 63)) return;
    unsigned stride = base[4] & 4u ? 64u : 32u;
    auto *ctx = cameraTrb(device + dci * stride);
    if (!ctx) return;
    uint64_t ptr = reinterpret_cast<volatile uint64_t *>(ctx)[1];
    // The running endpoint context can still refer to the first batch.
    // AppleUSBXHCI recycles those segments. On append, continue at the
    // link that just changed ownership, before DWC3 reaches the new TDs.
    auto *cursor = dci == 1 ? &controlTail : dci == 3 ? &videoTail : nullptr;
    if (cursor) {
        const uint64_t tail = __atomic_exchange_n(cursor, 0, __ATOMIC_ACQ_REL);
        if ((tail >> 56) == slot) {
            auto *link = cameraTrb(tail & 0x0000000ffffffff0ULL);
            if (link) {
                const uint32_t flags = link->control;
                if (((flags >> 10) & 63u) == 6 && (flags & 1) == (tail & 1))
                    ptr = tail & 0xfffffffffULL;
            }
        }
    }
    unsigned phase = ptr & 1;
    ptr &= ~15ULL;
    for (unsigned j = 0; j < 4096; ++j) {
        auto *td = cameraTrb(ptr);
        if (!td) break;
        uint32_t flags = td->control;
        const unsigned type = (flags >> 10) & 63u;
        if ((flags & 1) != phase) {
            if (cursor && type == 6)
                __atomic_store_n(cursor, (uint64_t(slot) << 56) | ptr | phase, __ATOMIC_RELEASE);
            break;
        }
        if (type == 6) {
            // DWC3 can stop on a link as well as a data TRB.
            if ((dci == 3 && (td->status >> 22) == 2) || (dci == 1 && (td->status >> 22) == 1))
                td->status = td->status & 0x3fffffu;
            phase ^= (flags >> 1) & 1;
            ptr = td->param & ~15ULL;
            continue;
        }
        if (!type || type > 8) break;
        const unsigned target = td->status >> 22;
        if (dci == 3 && target < 3) ++isochTarget[target];
        if (target == 1 || target == 2) {
            ++irNormalized;
            td->status = td->status & 0x3fffffu;
        }
        ++irPackets[dci == 3 ? 2 : 1];
        ptr += 16;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static int acerIRStatus(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "rt=%x db=%x virt=%x caps=%u reads=%u writes=%u irq=%u rings=%x io=%u cmd=%u",
        acerIR.runtime, acerIR.doorbell, acerIR.logical, acerIR.caps, acerIR.reads, acerIR.writes,
        acerIR.irq, acerIR.rings, acerIR.io, acerIR.command);
    n += snprintf(buf+n, sizeof(buf)-n, " hw=%x port=%x resets=%u", acerIR.status, acerIR.physicalPort, acerIR.resets);
    n += snprintf(buf+n, sizeof(buf)-n, " events=%u/%u/%u miss=%u cc=%u td=%u/%u fix=%u n=%u/%u/%u",
        irCount[0], irCount[1], irCount[2], irMissed, irLast, irPackets[1], irPackets[2], irNormalized,
        irQueue[0].entries, irQueue[1].entries, irQueue[2].entries);
    snprintf(buf+n, sizeof(buf)-n, " iso=%u/%u/%u codes=%u/%u/%u/%u ed=%u erdp=%x/%x im=%x/%x sz=%x/%x fire=%u/%u ack=%u/%u wraps=%u",
        isochTarget[0], isochTarget[1], isochTarget[2], isochCode[0], isochCode[1], isochCode[2], isochCode[3], isochED,
        acerIR.shadow[6] & 0x3fff, acerIR.shadow[14] & 0x3fff,
        acerIR.shadow[0], acerIR.shadow[8], acerIR.shadow[2], acerIR.shadow[10],
        irDispatch[1], irDispatch[2], irAck[1], irAck[2], irWrap);
    return SYSCTL_OUT(req, buf, strlen(buf) + 1);
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, acer_usb_ir, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
                  nullptr, 0, acerIRStatus, "A", "Acer USB2 interrupter diagnostics");

// IR0 stays on the DWC3. Keep all writes to the two software register
// banks out of the physical MMIO window, which may contain the doorbells.
static inline volatile uint32_t *acerRuntime(void *controller, uintptr_t addr, bool write)
{
    if (controller != acerIR.controller) return nullptr;
    const uintptr_t off = addr - acerIR.start;
    const uintptr_t rel = off - acerIR.logical;
    if (write) {
        acerIR.writes++;
        if (off == acerIR.doorbell) ++acerIR.command;
        if (off > acerIR.doorbell && off <= acerIR.doorbell + 256u && rel >= 0x80u) ++acerIR.io;
        if (rel >= 32 && rel < 128 && (rel & 31u) == 16u) acerIR.rings |= 1u << ((rel / 32) - 1);
    } else acerIR.reads++;
    if (rel >= 0x80u) return nullptr;
    if (rel < 0x40u) return reinterpret_cast<volatile uint32_t *>(acerIR.start + acerIR.runtime + rel);
    return &acerIR.shadow[(rel - 0x40u) / 4u];
}
