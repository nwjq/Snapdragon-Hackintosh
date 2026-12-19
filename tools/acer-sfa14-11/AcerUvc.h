// SPDX-License-Identifier: BSD-2-Clause-Patent
// Opt-in streaming test for the 1bcf:28c4 on SFA14-11, UVC 1.00.
// The caller owns all DMA buffers until HCHalted.
#pragma once

#include "AcerUvcMode.h"

struct AcerUvcSink {
    const AcerUvcMode *mode;
    uint8_t *jpeg;
    bool (*requested)();
    void (*publish)(const uint8_t *, unsigned);
};

struct AcerUvcFrames {
    AcerUvcSink *sink = nullptr;
    unsigned frames = 0, rejected = 0, bytes = 0, size = 0;
    int fid = -1;
    uint8_t prev = 0, last = 0;
    bool valid = false;

    void packet(const uint8_t *p, unsigned n) {
        if (!n) return;
        if (n < 2 || p[0] < 2 || p[0] > n) { valid = false; return; }
        const int id = p[1] & 1;
        if (id != fid) {
            if (size) ++rejected;
            fid = id;
            size = 0;
            valid = true;
        }
        if (p[1] & 0x40) valid = false;
        const unsigned limit = acerUvcCapacity(sink ? sink->mode : &acerUvcModes[0]);
        for (unsigned i = p[0]; i < n; ++i) {
            prev = last;
            last = p[i];
            if (size >= limit) { valid = false; break; }
            if (sink) sink->jpeg[size] = p[i];
            ++size;
            if (size == 2 && (prev != 0xff || last != 0xd8)) valid = false;
        }
        if (p[1] & 2) {
            if (valid && size > 4 && prev == 0xff && last == 0xd9) {
                ++frames;
                bytes += size;
                if (sink) sink->publish(sink->jpeg, size);
            } else ++rejected;
            size = 0;
            valid = false;
        }
    }
};

#ifdef ACER_UVC_KERNEL
// This camera's alt 11 offers three 1020-byte transactions per microframe.
template <class Control, class Wait>
static unsigned acerUvcStream(IOService *owner, uint8_t *buf, Control &control,
                              Wait &wait, volatile uint32_t *regs, unsigned db,
                              unsigned slot, unsigned ctx, uint8_t *pool, uint64_t pa,
                              IOBufferMemoryDescriptor *&stream, AcerUvcSink *sink)
{
    if (!control(0x00, 9, 1, 0, 0)) return 1; // SET_CONFIGURATION
    bzero(buf, 26);
    buf[0] = 1; // fixed frame interval
    buf[2] = 1; // MJPEG
    const auto *mode = sink ? sink->mode : &acerUvcModes[0];
    buf[3] = mode->frameIndex;
    buf[4] = 0x15; buf[5] = 0x16; buf[6] = 5; // 333333 x 100 ns
    if (!control(0x21, 1, 0x100, 1, 26)) return 2; // VS_PROBE_CONTROL
    if (!control(0xa1, 0x81, 0x100, 1, 26)) return 3;
    owner->setProperty("AcerCameraProbe", buf, 26);
    const unsigned payload = buf[22] | (buf[23] << 8) | (buf[24] << 16) | (unsigned(buf[25]) << 24);
    constexpr unsigned packet = 3060, count = 4095;
    const unsigned frameSize = buf[18] | (buf[19] << 8) | (buf[20] << 16) | (unsigned(buf[21]) << 24);
    if (buf[2] != 1 || buf[3] != mode->frameIndex || !payload || payload > packet ||
        !frameSize || frameSize > acerUvcCapacity(mode)) return 4;
    if (!control(0x21, 1, 0x200, 1, 26)) return 5; // VS_COMMIT_CONTROL

    // One TRB per 125 us microframe, up to 512 ms in flight.
    // A ring segment must fit entirely within one 64 KiB window.
    constexpr unsigned dataOffset = 2 * 65536;
    constexpr unsigned allocation = dataOffset + count * 4096;
    stream = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) | kIOMemoryPhysicallyContiguous,
        allocation, 0x0000000ffffff000ULL);
    if (!stream) return 6;
    auto *mem = static_cast<uint8_t *>(stream->getBytesNoCopy());
    const uint64_t poolAddress = stream->getPhysicalAddress();
    const uint64_t address = (poolAddress + 65535u) & ~65535ULL;
    bzero(mem, allocation);
    auto *ring = reinterpret_cast<XhciTrb *>(mem + (address - poolAddress));
    // Add the slot context and DCI 3 (EP 1 IN). Only IR0 exists.
    uint8_t *input = pool + 0x5000;
    bzero(input, 4096);
    reinterpret_cast<uint32_t *>(input)[1] = 1u | (1u << 3);
    memcpy(input + ctx, pool + 0x4000, ctx);
    auto *s = reinterpret_cast<uint32_t *>(input + ctx);
    s[0] = (s[0] & 0x07ffffffu) | (3u << 27);
    s[3] = 0;
    auto *ep = reinterpret_cast<uint32_t *>(input + ctx * 4);
    ep[1] = (5u << 3) | (2u << 8) | (1020u << 16);
    ep[2] = uint32_t(address) | 1;
    ep[3] = uint32_t(address >> 32);
    ep[4] = (packet << 16) | packet;
    auto *commands = reinterpret_cast<XhciTrb *>(pool + 0x1000);
    commands[3] = {pa + 0x5000, 0, (slot << 24) | (12u << 10) | 1u};
    __asm__ volatile("dsb sy" ::: "memory");
    mmioWrite32(regs, db, 0);
    XhciTrb event{};
    if (!wait(33, &event, 200) || (event.status >> 24) != 1) return 7;
    if (!control(1, 11, 11, 1, 0)) return 8; // SET_INTERFACE
    constexpr unsigned flags = (1u << 31) | (2u << 16) | (5u << 10) | (1u << 5) | (1u << 2);
    // The boot sample is linear. In live mode keep a gap at the producer
    // and flip the link cycle before publishing the final TD of each lap.
    const unsigned queued = sink ? count - 16 : count;
    for (unsigned i = 0; i < count; i++)
        ring[i] = {poolAddress + dataOffset + i * 4096u, packet, flags | unsigned(i < queued)};
    if (sink) ring[count] = {address, 0, (6u << 10) | 2u};
    __asm__ volatile("dsb sy" ::: "memory");
    mmioWrite32(regs, db + slot * 4, 3);
    AcerUvcFrames result;
    result.sink = sink;
    uint32_t completions[32] = {};
    unsigned errors = 0, packets = 0, code = 0, skipped = 0, head = 0;
    // Missed-service completions can advance past multiple TDs. The event
    // pointer identifies the consumed TD, not the software packet count.
    for (; sink || (packets < count && result.frames < 8); ++packets) {
        if (sink && !(packets % 64) && !sink->requested()) break;
        if (!wait(32, &event, 25)) { code = 9; break; }
        const unsigned cc = event.status >> 24;
        if (cc < 32) ++completions[cc];
        const unsigned remain = event.status & 0xffffff;
        if ((event.control >> 24) != slot || ((event.control >> 16) & 31u) != 3) {
            code = 0x100 | cc;
            break;
        }
        if (cc == 14 || cc == 15) { code = 0x100 | cc; break; }
        const uint64_t offset = event.param - address;
        if ((!sink && offset < head * sizeof(XhciTrb)) ||
            offset >= count * sizeof(XhciTrb) || offset % sizeof(XhciTrb)) {
            code = 0x200 | cc;
            break;
        }
        const unsigned i = offset / sizeof(XhciTrb);
        if (head != i) {
            skipped += (i + count - head) % count;
            result.valid = false;
        }
        __asm__ volatile("dmb oshld" ::: "memory");
        if ((cc == 1 || cc == 13) && remain <= packet)
            result.packet(mem + dataOffset + i * 4096u, packet - remain);
        else { ++errors; result.valid = false; }
        if (sink) {
            for (;;) {
                const unsigned tail = (head + queued) % count;
                if (tail == count - 1) {
                    ring[count].control ^= 1u;
                    __asm__ volatile("dmb oshst" ::: "memory");
                }
                ring[tail].control ^= 1u;
                if (head == i) break;
                head = (head + 1) % count;
            }
            __asm__ volatile("dsb sy" ::: "memory");
            if (!(packets % 64)) mmioWrite32(regs, db + slot * 4, 3);
        }
        head = (i + 1) % count;
    }
    owner->setProperty("AcerCameraCompletions", completions, sizeof(completions));
    owner->setProperty("AcerCameraSkipped", skipped, 32);
    owner->setProperty("AcerCameraPackets", packets, 32);
    owner->setProperty("AcerCameraErrors", errors, 32);
    owner->setProperty("AcerCameraFrames", result.frames, 32);
    owner->setProperty("AcerCameraBytes", result.bytes, 32);
    owner->setProperty("AcerCameraRejected", result.rejected, 32);
    return code;
}
#endif
