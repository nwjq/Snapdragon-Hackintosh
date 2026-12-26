// Exercise the SFA14-11 USB2 event relay with identity-mapped DMA pages.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

using vm_offset_t = uintptr_t;
using ppnum_t = unsigned;
using boolean_t = int;
struct XhciTrb { uint64_t param; uint32_t status, control; };
static XhciTrb page[1280];
static int PAGE_SHIFT = 12; // the kernel's own page size, 4 or 16 KB. The memory is at 4096..24575.
extern "C" boolean_t pmap_valid_page(ppnum_t p) { return ((uint64_t(p) + 1) << PAGE_SHIFT) > 4096 && (uint64_t(p) << PAGE_SHIFT) < 24576; }
extern "C" vm_offset_t ml_static_ptovirt(vm_offset_t pa) {
    assert(pa >= 4096 && pa < 24576);
    return uintptr_t(&page[(pa - 4096) / 16]);
}
#define SYSCTL_OUT(req, data, len) (int)(len)
#define SYSCTL_OID_MANUAL(...)
#define ACER_USB_IR_TEST
#include "AcerUsbIr.h"

int main()
{
    // Preserve EWE as requested by AppleUSBXHCI, even when disabling EU3S.
    assert(cameraCommand(0x40d) == 0x40d);
    assert(cameraCommand(0xc0d) == 0x40d);
    assert(cameraCommand(0x80d) == 0xd);
    assert(cameraCommand(2) == 2);
    assert(!cameraTrb(0) && !cameraTrb(4097) && !cameraTrb(24576));
    PAGE_SHIFT = 14;
    assert(cameraTrb(4096) && cameraTrb(24560) && !cameraTrb(0) && !cameraTrb(32768));
    PAGE_SHIFT = 12;
    for (unsigned i = 0; i < 3; ++i) {
        page[4*i] = {0x1100u + 256*i, 16, 0};
        irQueue[i].reset(4096 + 64*i);
    }
    hardwareQueue = irQueue[0];
    page[12] = {0x1c00, 16, 0};
    irQueue[0].reset(0x10c0);
    for (unsigned wrap = 0; wrap < 4; ++wrap) {
        for (unsigned i = 0; i < 16; ++i)
            page[16+i] = {16*wrap+i, 1u<<24, ((i%2 ? 3u : 1u)<<16) | (32u<<10) | (1u-wrap%2)};
        assert(acerRoute() == 6 && acerRoute() == 0);
        for (unsigned i = 0; i < 16; ++i) {
            const auto &trb = page[32+16*(i%2)+8*(wrap%2)+i/2];
            assert(trb.param == 16*wrap+i && (trb.control & 1) == 1-wrap/2);
        }
    }
    assert(!irMissed && irCount[1] == 32 && irCount[2] == 32);
    page[16].control = (33u<<10)|1;
    assert(acerRoute() == 1 && irCount[0] == 1 && page[192].control == ((33u<<10)|1));
    page[17].control = (39u<<10)|1;
    assert(acerRoute() == 1 && irWrap == 1 && page[193].control == ((39u<<10)|1));
    assert(acerRoute() == 0 && irWrap == 1);
    // Sleep after a wrap, with distinct physical and logical cursors.
    // Relay a real Command Ring Stopped event after clearing Run/Stop.
    page[18] = {0, 1u << 24, (1u << 16) | (32u << 10) | 1};
    assert(acerRoute() == 2);
    cameraCommand(0);
    page[19] = {0, 24u << 24, (33u << 10) | 1};
    assert(acerRoute() == 1 && !acerRoute());
    assert(page[194].status == 24u << 24);
    cameraCommand(1u << 8);
    cameraCommand(0);
    assert(cameraRestoreTable(0, 0x10c0) && cameraRestoreTable(2, 0x1080));
    assert(!cameraRestoreTable(0, 0x1040) && !cameraRestoreTable(1, 0));
    assert(cameraDequeue(0x1100) == 0x1140);
    cameraCommand(1u << 9);
    cameraCommand(0x40d);
    assert(!cameraRestoreTable(0, 0x10c0));
    page[20] = {0, 1u << 24, (33u << 10) | 1};
    assert(acerRoute() == 1 && page[195].status == 1u << 24);
    cameraCommand(1u << 8);
    cameraCommand(2);
    assert(!cameraRestoreTable(0, 0x10c0) && cameraDequeue(0x1100) == 0x1100);
    page[4].status = 0;
    page[21].control = (1u<<16)|(32u<<10)|1;
    assert(acerRoute() == 0 && irMissed == 1);
    uint32_t base[32] = {};
    base[0x50/4] = 0x1400;
    page[64].status = 0x1500;
    page[82].status = 0x1601;
    page[96] = {0, (1u<<22)|33, (2u<<10)|1};
    page[97] = {0x1680, 0, (6u<<10)|3};
    page[104] = {0, (2u<<22)|17, 1u<<10};
    page[105] = {0, 1u<<22, (1u<<10)|1};
    cameraDoorbell(base, 1, 1);
    assert(irNormalized == 2 && page[96].status == 33 && page[104].status == 17);
    assert(page[105].status == 1u<<22);
    // Photo Booth requests three batches of 264 microframes at 1080p.
    // A scan capped at 512 descriptors leaves the final batch on an absent IR.
    page[86].status = 0x2001;
    for (unsigned j = 0; j < 792; ++j)
        page[256+j] = {0, (2u<<22)|3060, (5u<<10)|1};
    cameraDoorbell(base, 1, 3);
    assert(irNormalized == 794 && page[256+791].status == 3060);
    // The first segment gets recycled before the host updates the context.
    // Link ownership passes to hardware on append. Its TC bit toggles phase.
    constexpr uint32_t link = 6u << 10, isoch = 5u << 10, ir2 = 2u << 22;
    page[86].status = 0x1701;
    page[112] = {0, ir2 | 10, isoch | 1};
    page[113] = {0x1800, ir2, link | 2};
    page[128] = {0, ir2 | 22, isoch};
    page[129] = {0x1900, ir2, link | 1};
    cameraDoorbell(base, 1, 3);
    assert(page[112].status == 10 && page[113].status == ir2 && page[128].status == (ir2 | 22));
    page[112] = {0, ir2 | 11, isoch}; // old context no longer reaches the new TDs
    page[113].control |= 1;
    cameraDoorbell(base, 1, 3);
    assert(page[112].status == (ir2 | 11) && !page[113].status && page[128].status == 22);

    // A stopped endpoint cannot retain a link to a previous transfer ring.
    page[22] = {0, 27u << 24, (3u << 16) | (32u << 10) | 1};
    assert(acerRoute() == 4 && videoTail == 0);
    page[129].control = link;
    page[144] = {0, ir2 | 50, isoch};
    page[86].status = 0x1a01;
    page[160] = {0, ir2 | 12, isoch | 1};
    page[161] = {0x1a80, ir2, link};
    cameraDoorbell(base, 1, 3);
    assert(page[144].status == (ir2 | 50) && page[160].status == 12);
    const auto videoLink = videoTail;
    assert(videoLink);

    // EP0's completed segment is recycled before the next doorbell.
    // The endpoint context still points at the old, now unowned link.
    constexpr uint32_t ir1 = 1u << 22;
    page[82].status = 0x1b01;
    page[176] = {0x1e00, ir1, link | 1};
    page[224] = {0, ir1 | 8, (2u << 10) | 1};
    page[225] = {0x1f00, ir1, link};
    cameraDoorbell(base, 1, 1);
    assert(!page[176].status && page[224].status == 8 && controlTail);
    page[176].control = link;
    page[225].control |= 1;
    page[240] = {0, ir1 | 64, (3u << 10) | 1};
    page[241] = {0x1b00, ir1, link};
    cameraDoorbell(base, 1, 1);
    assert(!page[225].status && page[240].status == 64 && controlTail);
    page[23] = {0, 6u << 24, (1u << 16) | (32u << 10) | 1};
    page[4].status = 16;
    assert(acerRoute() == 2 && !controlTail && videoTail == videoLink);
    page[24] = {0, 1u << 24, (34u << 10) | 1};
    assert(acerRoute() == 1 && !videoTail);
    puts("USB2 event routing, cycle bits and linked transfer rings passed");
}
