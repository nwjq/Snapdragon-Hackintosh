// SPDX-License-Identifier: MIT
// Synthetic SE-size dispatch sequence with nonzero buffer offsets.
// The kernels use a synthetic reduction with the observed binding sizes and order.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <vector>

static const char *source = R"msl(
#include <metal_stdlib>
using namespace metal;
struct Params { uint count, shift, bias, scale, extra; };

kernel void partial(device const Params &p [[buffer(0)]],
                    device float4 *out [[buffer(2)]],
                    texture2d<float, access::read> input [[texture(0)]],
                    threadgroup float4 *scratch [[threadgroup(0)]],
                    uint lane [[thread_index_in_threadgroup]],
                    uint2 pos [[thread_position_in_grid]]) {
    float x = input.read(pos).x;
    scratch[lane] = float4(x, x+p.shift, x*p.scale, p.bias);
    for (uint n=256; n; n >>= 1) {
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (lane<n) scratch[lane] += scratch[lane+n];
    }
    if (!lane) out[pos.y/4] = scratch[0];
}
kernel void finish(device const Params &p [[buffer(0)]],
                   device const float4 *parts [[buffer(1)]],
                   device float4 *out [[buffer(2)]],
                   threadgroup float4 *scratch [[threadgroup(0)]]) {
    scratch[0] = float4(p.extra);
    for (uint i=0; i<min(8u,p.count); ++i) scratch[0] += parts[i];
    *out = scratch[0];
}
)msl";

static constexpr size_t bytes = 0x40000;
static id<MTLBuffer> allocate(id<MTLDevice> dev, bool noCopy)
{
    if (!noCopy) return [dev newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    void *ptr = nullptr;
    if (posix_memalign(&ptr, getpagesize(), bytes)) return nil;
    auto buf = [dev newBufferWithBytesNoCopy:ptr length:bytes options:MTLResourceStorageModeShared
                                  deallocator:^(void *p, NSUInteger){ free(p); }];
    if (!buf) free(ptr);
    return buf;
}

static bool run(id<MTLDevice> dev, id<MTLComputePipelineState> first,
                id<MTLComputePipelineState> second, bool noCopy)
{
    auto params = allocate(dev,noCopy);
    auto results = allocate(dev,noCopy);
    auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float
                                                                  width:128 height:32 mipmapped:NO];
    desc.storageMode = MTLStorageModeShared;
    desc.usage = MTLTextureUsageShaderRead;
    auto image = [dev newTextureWithDescriptor:desc];
    if (!params || !results || !image) return false;
    float pixels[4096];
    for (unsigned i=0; i<4096; ++i) pixels[i] = float(i%17)/32;
    [image replaceRegion:MTLRegionMake2D(0,0,128,32) mipmapLevel:0
               withBytes:pixels bytesPerRow:128*sizeof(float)];

    auto queue = [dev newCommandQueue];
    auto cb = [queue commandBuffer];
    auto enc = [cb computeCommandEncoder];
    std::vector<uint8_t> refParams(bytes,0xa5), refResults(bytes,0xa5);
    memset(results.contents,0xa5,bytes);
    for (unsigned k=0; k<3; ++k) {
        const size_t p = 0x20e00 + k*256, r = 0x1c00 + k*512;
        uint32_t args[] = {8-k,k,3+k,2+k,10+k};
        memcpy(refParams.data()+p,args,sizeof(args));
        float parts[8][4] = {}, sum[4];
        for (auto &v : sum) v = float(args[4]);
        for (unsigned i=0; i<4096; ++i) {
            float x = pixels[i], *g = parts[i/512];
            g[0]+=x; g[1]+=x+args[1]; g[2]+=x*args[3]; g[3]+=args[2];
        }
        for (unsigned i=0; i<args[0]; ++i)
            for (unsigned j=0; j<4; ++j) sum[j] += parts[i][j];
        memcpy(refResults.data()+r,parts,sizeof(parts));
        memcpy(refResults.data()+r+256,sum,sizeof(sum));

        [enc setComputePipelineState:first];
        [enc setTexture:image atIndex:0];
        [enc setBuffer:params offset:p atIndex:0];
        [enc setBuffer:results offset:r atIndex:2];
        [enc setThreadgroupMemoryLength:8192 atIndex:0];
        [enc dispatchThreadgroups:MTLSizeMake(1,8,1) threadsPerThreadgroup:MTLSizeMake(128,4,1)];
        [enc setComputePipelineState:second];
        [enc setBuffer:results offset:r atIndex:1];
        [enc setBuffer:results offset:r+256 atIndex:2];
        [enc setThreadgroupMemoryLength:16 atIndex:0];
        [enc dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];
    }
    memcpy(params.contents,refParams.data(),bytes);
    [enc endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status != MTLCommandBufferStatusCompleted) { NSLog(@"%@",cb.error); return false; }
    for (size_t i=0; i<bytes; ++i) {
        if (static_cast<uint8_t *>(params.contents)[i] != refParams[i] ||
            static_cast<uint8_t *>(results.contents)[i] != refResults[i]) {
            printf("noCopy=%d mismatch at byte %#zx\n",noCopy,i);
            return false;
        }
    }
    printf("noCopy=%d 6 dispatches, parameters, partials, sums and guards passed\n",noCopy);
    return true;
}

int main()
{
    @autoreleasepool {
        auto dev = MTLCreateSystemDefaultDevice();
        NSError *err = nil;
        auto lib = [dev newLibraryWithSource:[NSString stringWithUTF8String:source] options:nil error:&err];
        if (!lib) { NSLog(@"%@",err); return 1; }
        auto first = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"partial"] error:&err];
        if (!first) { NSLog(@"%@",err); return 2; }
        auto second = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"finish"] error:&err];
        if (!second) { NSLog(@"%@",err); return 3; }
        if (!run(dev,first,second,false)) return 4;
        if (!run(dev,first,second,true)) return 5;
        return 0;
    }
}
