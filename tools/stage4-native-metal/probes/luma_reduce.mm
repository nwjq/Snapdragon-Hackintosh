// SPDX-License-Identifier: MIT
// Exercise the dispatch geometry and producer/consumer order seen on the SE.
// The kernels and input are synthetic. No simulator runtime is required.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <cstring>
#include <cstdint>

static const char *source = R"msl(
#include <metal_stdlib>
using namespace metal;
kernel void rows(texture2d<float, access::read> luma [[texture(0)]],
                 device float *row [[buffer(0)]],
                 threadgroup float *scratch [[threadgroup(0)]],
                 uint i [[thread_index_in_threadgroup]],
                 uint2 pos [[thread_position_in_grid]]) {
    scratch[i] = luma.read(pos).x;
    for (uint stride=256; stride; stride >>= 1) {
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (i < stride) scratch[i] += scratch[i+stride];
    }
    if (!i) row[pos.y/4] = scratch[0];
}
kernel void total(device const float *row [[buffer(0)]],
                  device float *result [[buffer(1)]]) {
    float sum = 0;
    for (uint i=0; i<8; ++i) sum += row[i];
    *result = sum;
}

// Four rows per threadgroup, using just 16 bytes of dynamic shared memory.
kernel void bands(texture2d<float, access::read> luma [[texture(0)]],
                  device float *row [[buffer(0)]],
                  threadgroup float *scratch [[threadgroup(0)]],
                  uint2 pos [[thread_position_in_grid]]) {
    const uint y = pos.y & 3;
    if (pos.x == 0) {
        float sum = 0;
        for (uint x=0; x<128; ++x) sum += luma.read(uint2(x,pos.y)).x;
        scratch[y] = sum;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (!pos.x && !y) row[pos.y/4] = scratch[0]+scratch[1]+scratch[2]+scratch[3];
}
kernel void combine(device const float *row [[buffer(0)]],
                    constant uint &count [[buffer(1)]],
                    device float *result [[buffer(2)]]) {
    float sum = 0;
    for (uint i=0; i<min(count,8u); ++i) sum += row[i];
    *result = sum;
}
)msl";

// The simulator reuses one encoder and binds disjoint regions of one
// allocation as both parameters and output. Check all untouched bytes too.
static int run(bool offsets)
{
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        NSError *error = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:source]
                                           options:nil error:&error];
        if (!lib) { NSLog(@"%@",error); return 1; }
        auto rows = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:(offsets ? @"bands" : @"rows")] error:&error];
        if (!rows) { NSLog(@"%@",error); return 2; }
        auto total = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:(offsets ? @"combine" : @"total")] error:&error];
        if (!total) { NSLog(@"%@",error); return 3; }
        id<MTLCommandQueue> queue = [dev newCommandQueue];
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float
                                                                      width:128 height:32 mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead;
        id<MTLBuffer> results[3];
        constexpr NSUInteger size = 0x40000;
        constexpr NSUInteger rowStart = 0x20e00, argStart = 0x2400;
        id<MTLBuffer> partial = nil, shared = nil;
        id<MTLComputeCommandEncoder> enc = nil;
        if (offsets) {
            partial = [dev newBufferWithLength:size options:MTLResourceStorageModeShared];
            shared = [dev newBufferWithLength:size options:MTLResourceStorageModeShared];
            if (!partial || !shared) return 4;
            memset(partial.contents, 0xa5, size);
            memset(shared.contents, 0xa5, size);
            enc = [cb computeCommandEncoder];
        }
        float expected[3] = {};
        float groups[3][8] = {};
        for (unsigned k=0; k<3; ++k) {
            auto input = [dev newTextureWithDescriptor:desc];
            id<MTLBuffer> sums = offsets ? partial : [dev newBufferWithLength:8*sizeof(float) options:MTLResourceStorageModeShared];
            results[k] = offsets ? shared : [dev newBufferWithLength:sizeof(float) options:MTLResourceStorageModeShared];
            if (!input || !sums || !results[k]) return 4;
            float pixels[4096];
            for (unsigned i=0; i<4096; ++i) {
                pixels[i] = (i % 17 + 3*k) / 32.f;
                if (!offsets || i/512 < 8-k) expected[k] += pixels[i];
                groups[k][i/512] += pixels[i];
            }
            [input replaceRegion:MTLRegionMake2D(0,0,128,32) mipmapLevel:0
                       withBytes:pixels bytesPerRow:128*sizeof(float)];
            if (!offsets) enc = [cb computeCommandEncoder];
            const NSUInteger arg = argStart + 0x200*k;
            // Vary the number of partial sums. A stale parameter binding
            // must not produce the correct result by coincidence.
            if (offsets) static_cast<uint32_t *>(shared.contents)[arg/4] = 8-k;
            [enc setComputePipelineState:rows];
            [enc setTexture:input atIndex:0];
            [enc setBuffer:sums offset:(offsets ? rowStart + 0x100*k : 0) atIndex:0];
            [enc setThreadgroupMemoryLength:(offsets ? 16 : 512*sizeof(float)) atIndex:0];
            [enc dispatchThreadgroups:MTLSizeMake(1,8,1) threadsPerThreadgroup:MTLSizeMake(128,4,1)];
            [enc setComputePipelineState:total];
            if (offsets) {
                [enc setBuffer:shared offset:arg atIndex:1];
                [enc setBuffer:shared offset:arg+0x100 atIndex:2];
            } else {
                [enc setBuffer:results[k] offset:0 atIndex:1];
            }
            [enc dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];
            if (!offsets || k==2) [enc endEncoding];
        }
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) { NSLog(@"%@",cb.error); return 5; }
        unsigned bad = 0;
        for (unsigned k=0; k<3; ++k) {
            const NSUInteger out = offsets ? argStart + 0x200*k + 0x100 : 0;
            float value = static_cast<float *>(results[k].contents)[out/4];
            printf("%s pass=%u sum=%.5f expected=%.5f\n", offsets ? "shared" : "separate", k, value, expected[k]);
            if (value != expected[k]) ++bad;
            if (offsets) {
                auto *a = static_cast<uint8_t *>(partial.contents) + rowStart + 0x100*k;
                auto *b = static_cast<uint8_t *>(shared.contents) + argStart + 0x200*k;
                if (memcmp(a, groups[k], sizeof(groups[k])) || *reinterpret_cast<uint32_t *>(b) != 8-k) ++bad;
                // Restore only the verified fields before scanning for stray writes.
                memset(a, 0xa5, sizeof(groups[k]));
                memset(b, 0xa5, 4);
                memset(b+0x100, 0xa5, 4);
            }
        }
        if (offsets) {
            for (NSUInteger i=0; i<size; ++i) {
                if (static_cast<uint8_t *>(partial.contents)[i] != 0xa5 ||
                    static_cast<uint8_t *>(shared.contents)[i] != 0xa5) {
                    printf("unexpected write at byte %lu\n", (unsigned long)i);
                    return 6;
                }
            }
            printf("shared offsets and guards: %s\n", bad ? "failed" : "passed");
        }
        return bad != 0;
    }
}

int main()
{
    int status = run(false);
    return status ? status : run(true);
}
