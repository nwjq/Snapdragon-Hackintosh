// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdint>
#include "AcerUvc.h"

int main()
{
    AcerUvcFrames stream;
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
    assert(stream.frames == 6 && stream.rejected == 4 && stream.bytes == 36);
}
