// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <initializer_list>
#include <cstdint>
#include <cstring>
#include "AcerUvc.h"

int main()
{
    assert(!acerUvcMode(0) && !acerUvcMode(2) && !acerUvcMode(5));
    assert(acerUvcMode(1)->frameIndex == 6 && acerUvcCapacity(acerUvcMode(1)) == 614400);
    assert(acerUvcMode(3)->frameIndex == 3 && acerUvcCapacity(acerUvcMode(3)) == 1843200);
    assert(acerUvcMode(4)->frameIndex == 1 && acerUvcCapacity(acerUvcMode(4)) == 4147200);
    static uint8_t jpeg[1920 * 1080 * 2];
    static unsigned delivered;
    AcerUvcSink sink{acerUvcMode(1), jpeg, nullptr, [](const uint8_t *data, unsigned n) {
        const uint8_t expected[] = {0xff, 0xd8, 1, 2, 0xff, 0xd9};
        assert(n == sizeof(expected) && !memcmp(data, expected, n));
        ++delivered;
    }};
    AcerUvcFrames stream;
    stream.sink = &sink;
    const uint8_t start[] = {2, 0x80, 0xff};
    const uint8_t mid[] = {4, 0x80, 0, 1, 0xd8, 1, 2, 0xff};
    const uint8_t end[] = {2, 0x82, 0xd9};
    const uint8_t whole[] = {2, 0x83, 0xff, 0xd8, 1, 2, 0xff, 0xd9};
    const uint8_t error[] = {2, 0xc2, 0xff, 0xd8, 1, 2, 0xff, 0xd9};
    const uint8_t badHeader[] = {3, 0x80};
    const uint8_t badTrailer[] = {2, 0x82, 0xff, 0xd8, 1, 2, 0xff, 0xd7};
    // Both JPEG markers may straddle microframes. Skip UVC header extensions.
    stream.packet(start, sizeof(start));
    stream.packet(nullptr, 0);
    stream.packet(mid, sizeof(mid));
    stream.packet(end, sizeof(end));
    stream.packet(whole, sizeof(whole));
    assert(stream.frames == 2 && stream.bytes == 12 && !stream.rejected);
    stream.packet(error, sizeof(error));
    stream.packet(whole, sizeof(whole));
    stream.packet(start, sizeof(start));
    stream.packet(badHeader, sizeof(badHeader));
    stream.packet(mid, sizeof(mid));
    stream.packet(end, sizeof(end));
    assert(stream.frames == 3 && stream.rejected == 2);
    stream.packet(whole, sizeof(whole));
    stream.packet(badTrailer, sizeof(badTrailer));
    stream.packet(whole, sizeof(whole));
    stream.packet(start, sizeof(start));
    stream.packet(whole, sizeof(whole)); // lost EOF, recover at next FID
    assert(stream.frames == 6 && stream.rejected == 4 && stream.bytes == 36 && delivered == 6);
    stream.packet(start, sizeof(start));
    stream.size = acerUvcCapacity(sink.mode);
    stream.packet(end, sizeof(end));
    assert(delivered == 6 && stream.rejected == 5);
    for (unsigned cmd : {3u, 4u}) {
        sink.mode = acerUvcMode(cmd);
        stream.packet(whole, sizeof(whole));
        stream.packet(start, sizeof(start));
        stream.size = 614400;
        stream.packet(mid, sizeof(mid));
        assert(stream.valid && stream.size == 614404);
        stream.size = acerUvcCapacity(sink.mode);
        stream.packet(end, sizeof(end));
    }
    assert(delivered == 8 && stream.rejected == 7);
}
