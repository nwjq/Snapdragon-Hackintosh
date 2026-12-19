// SPDX-License-Identifier: MIT
// Run in an Aqua session. Use a real CAMetalLayer so Core Animation chooses the pitch.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>

static bool check(id<MTLCommandQueue> queue, unsigned width, MTLPixelFormat format)
{
    CAMetalLayer *layer = [CAMetalLayer layer];
    layer.device = queue.device;
    layer.framebufferOnly = YES;
    layer.pixelFormat = format;
    layer.drawableSize = CGSizeMake(width, 779);
    id<CAMetalDrawable> drawable = [layer nextDrawable];
    id<MTLTexture> tex = drawable.texture;
    if (!tex || tex.width != width || tex.height != 779 || tex.pixelFormat != format) return false;
    if (format == MTLPixelFormatBGRA8Unorm) return true;

    IOSurfaceRef surface = tex.iosurface;
    if (!surface || IOSurfaceGetPixelFormat(surface) != 0x26526841 ||
        IOSurfaceGetPlaneCount(surface) != 1) return false;
    size_t pitch = IOSurfaceGetBytesPerRowOfPlane(surface, 0) / 16;
    if (pitch < width * 8 || pitch > IOSurfaceGetAllocSize(surface) / 779) return false;
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    rp.colorAttachments[0].texture = tex;
    rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
    rp.colorAttachments[0].clearColor = MTLClearColorMake(0.25, 0.5, 1, 1);
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
    if (!enc) return false;
    [enc endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status != MTLCommandBufferStatusCompleted ||
        IOSurfaceLock(surface, kIOSurfaceLockReadOnly, nullptr) != kIOReturnSuccess) return false;
    const auto *pixels = static_cast<const uint8_t *>(IOSurfaceGetBaseAddressOfPlane(surface, 0));
    const uint16_t expected[] = {0x3400, 0x3800, 0x3c00, 0x3c00};
    bool ok = pixels && pixels == IOSurfaceGetBaseAddress(surface);
    for (unsigned y = 0; y < 779 && ok; ++y) {
        const uint8_t *row = pixels + y * pitch;
        ok = !memcmp(row, expected, 8) && !memcmp(row + (width - 1) * 8, expected, 8);
    }
    IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, nullptr);
    return ok;
}

int main()
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        id<MTLCommandQueue> queue = [MTLCreateSystemDefaultDevice() newCommandQueue];
        if (!queue) return 2;
        unsigned failed = 0;
        for (unsigned w : {1344, 1359, 1360, 1376}) {
            for (auto fmt : {MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA16Float}) {
                @autoreleasepool {
                    bool ok = check(queue, w, fmt);
                    printf("width=%u format=%lu ok=%d\n", w, (unsigned long)fmt, ok);
                    if (!ok) ++failed;
                }
            }
        }
        return failed ? 1 : 0;
    }
}
