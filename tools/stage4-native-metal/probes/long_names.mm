// SPDX-License-Identifier: MIT
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>

// Core Image can stitch a kernel name longer than NmAirFunctionDesc::name.
int main() {
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        NSString *prefix = [@"ci_" stringByPaddingToLength:440 withString:@"filter_" startingAtIndex:0];
        NSString *lhs = [prefix stringByAppendingString:@"a"];
        NSString *rhs = [prefix stringByAppendingString:@"b"];
        NSString *source = [NSString stringWithFormat:
            @"#include <metal_stdlib>\nusing namespace metal;\n"
             "kernel void %@(device uint *p [[buffer(0)]]) { p[0]=7; }\n"
             "kernel void %@(device uint *p [[buffer(0)]]) { p[0]=9; }\n", lhs, rhs];
        NSError *error = nil;
        id<MTLLibrary> lib = [device newLibraryWithSource:source options:nil error:&error];
        if (!lib) { NSLog(@"%@", error); return 2; }
        for (NSString *name in @[lhs, rhs]) {
            if (![lib.functionNames containsObject:name]) return 3;
            id<MTLFunction> fn = [lib newFunctionWithName:name];
            if (![fn.name isEqualToString:name]) return 4;
            if (![device newComputePipelineStateWithFunction:fn error:&error]) {
                NSLog(@"%@", error);
                return 5;
            }
        }
        if ([lib newFunctionWithName:[prefix substringToIndex:255]]) return 6;
        puts("two distinct 441-byte kernels compiled, truncated alias absent");
    }
}
