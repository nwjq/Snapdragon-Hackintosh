// SPDX-License-Identifier: MIT
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cmath>
#include <cstdio>

int main()
{
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\n"
            "kernel void wave(device const float *x [[buffer(0)]], device float *y [[buffer(1)]],"
            " uint i [[thread_position_in_grid]]) { y[i] = fast::sinpi(x[i]); }";
        NSError *error = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:source options:nil error:&error];
        if (!lib) { NSLog(@"%@", error); return 2; }
        id<MTLComputePipelineState> state =
            [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"wave"] error:&error];
        if (!state) { NSLog(@"%@", error); return 3; }

        constexpr unsigned count = 321;
        id<MTLBuffer> a = [dev newBufferWithLength:count * sizeof(float) options:MTLResourceStorageModeShared];
        id<MTLBuffer> b = [dev newBufferWithLength:count * sizeof(float) options:MTLResourceStorageModeShared];
        if (!a || !b) return 4;
        auto x = static_cast<float *>(a.contents);
        auto y = static_cast<float *>(b.contents);
        for (unsigned i = 0; i < count; ++i) {
            x[i] = (static_cast<int>(i) - 160) / 16.f;
            y[i] = NAN;
        }

        id<MTLCommandQueue> queue = [dev newCommandQueue];
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
        [enc setComputePipelineState:state];
        [enc setBuffer:a offset:0 atIndex:0];
        [enc setBuffer:b offset:0 atIndex:1];
        [enc dispatchThreads:MTLSizeMake(count, 1, 1) threadsPerThreadgroup:MTLSizeMake(32, 1, 1)];
        [enc endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        unsigned bad = 0;
        double maxError = 0;
        for (unsigned i = 0; i < count; ++i) {
            double delta = fabs(sin(M_PI * x[i]) - y[i]);
            if (!(delta < 0.0001)) ++bad;
            if (delta > maxError) maxError = delta;
        }
        printf("samples=%u bad=%u maxerr=%.9f status=%ld\n", count, bad, maxError, (long)cb.status);
        return bad || cb.status != MTLCommandBufferStatusCompleted;
    }
}
