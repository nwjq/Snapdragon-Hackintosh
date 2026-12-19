// SPDX-License-Identifier: MIT
// Exercise the dispatch geometry and producer/consumer order seen on the SE.
// The kernels and input are synthetic. No simulator runtime is required.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>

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
)msl";

int main()
{
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        NSError *error = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:source]
                                           options:nil error:&error];
        if (!lib) { NSLog(@"%@",error); return 1; }
        auto rows = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"rows"] error:&error];
        if (!rows) { NSLog(@"%@",error); return 2; }
        auto total = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"total"] error:&error];
        if (!total) { NSLog(@"%@",error); return 3; }
        id<MTLCommandQueue> queue = [dev newCommandQueue];
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float
                                                                      width:128 height:32 mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = MTLTextureUsageShaderRead;
        id<MTLBuffer> results[3];
        float expected[3] = {};
        for (unsigned k=0; k<3; ++k) {
            auto input = [dev newTextureWithDescriptor:desc];
            auto sums = [dev newBufferWithLength:8*sizeof(float) options:MTLResourceStorageModeShared];
            results[k] = [dev newBufferWithLength:sizeof(float) options:MTLResourceStorageModeShared];
            if (!input || !sums || !results[k]) return 4;
            float pixels[4096];
            for (unsigned i=0; i<4096; ++i) {
                pixels[i] = (i % 17 + 3*k) / 32.f;
                expected[k] += pixels[i];
            }
            [input replaceRegion:MTLRegionMake2D(0,0,128,32) mipmapLevel:0
                       withBytes:pixels bytesPerRow:128*sizeof(float)];
            id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
            [enc setComputePipelineState:rows];
            [enc setTexture:input atIndex:0];
            [enc setBuffer:sums offset:0 atIndex:0];
            [enc setThreadgroupMemoryLength:512*sizeof(float) atIndex:0];
            [enc dispatchThreadgroups:MTLSizeMake(1,8,1) threadsPerThreadgroup:MTLSizeMake(128,4,1)];
            [enc setComputePipelineState:total];
            [enc setBuffer:results[k] offset:0 atIndex:1];
            [enc dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];
            [enc endEncoding];
        }
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted) { NSLog(@"%@",cb.error); return 5; }
        unsigned bad = 0;
        for (unsigned k=0; k<3; ++k) {
            float value = *static_cast<float *>(results[k].contents);
            printf("pass=%u sum=%.5f expected=%.5f\n",k,value,expected[k]);
            if (value != expected[k]) ++bad;
        }
        return bad != 0;
    }
}
