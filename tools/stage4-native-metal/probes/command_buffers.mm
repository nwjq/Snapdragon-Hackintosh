// SPDX-License-Identifier: MIT
// Command buffers and resources: indirect arguments written by the GPU just before, a copy as the last command, handles in
// argument buffers, one IOSurface read only and then writable, shared events, functions and pipelines from many threads,
// and overlapping triangles that read the color attachment. --risky adds a case that can hang the GPU.
// xcrun clang++ -std=c++20 -O1 -fobjc-arc -target arm64-apple-macos27.0 -framework Metal -framework Foundation -framework IOSurface
//   command_buffers.mm -o command_buffers && codesign -f -s - command_buffers
// Every case runs in its own child process (20 s limit). --list names them, --case N runs one in this process.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern char **environ;

static const char *kSource = R"MSL(
#include <metal_stdlib>
using namespace metal;

kernel void write_args(device uint *a [[buffer(0)]], constant uint &n [[buffer(1)]]) {
    a[0] = n; a[1] = 1; a[2] = 1;           // dispatch threadgroups
    a[4] = 1; a[5] = n; a[6] = 0; a[7] = 0; // draw: vertexCount, instanceCount
}
kernel void read_args(const device uint *a [[buffer(0)]], device uint *out [[buffer(1)]]) {
    out[0] = a[0] + a[5];
}
kernel void count_threads(device atomic_uint *c [[buffer(0)]]) {
    atomic_fetch_add_explicit(c, 1, memory_order_relaxed);
}
struct VOut { float4 pos [[position]]; float psize [[point_size]]; };
vertex VOut point_vs(uint iid [[instance_id]]) {
    VOut o;
    o.pos = float4((iid + 0.5) / 256.0 * 2.0 - 1.0, 0.0, 0.0, 1.0);
    o.psize = 1.0;
    return o;
}
fragment float4 white_fs() { return float4(1.0); }

vertex float4 full_vs(uint vid [[vertex_id]]) {
    uint v = vid % 3;
    return float4(v == 1 ? 3.0 : -1.0, v == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
fragment uint add_u32_fs(uint d [[color(0)]]) { return d + 1u; }
fragment float4 add_unorm_fs(float4 d [[color(0)]]) { return d + float4(1.0 / 255.0); }
fragment uint set_u32_fs() { return 7u; }

struct Table { array<texture2d<float>, 8> t; };
kernel void fetch_table(constant Table &tab [[buffer(0)]], const device uint *idx [[buffer(1)]],
                        device float4 *out [[buffer(2)]], uint i [[thread_position_in_grid]]) {
    out[i] = tab.t[idx[i]].read(uint2(0, 0));
}
// Handle loaded from plain memory, so the compiler cannot bound it.
struct Entry { texture2d<float> t; };
kernel void fetch_entry(const device Entry *tab [[buffer(0)]], const device uint *idx [[buffer(1)]],
                        device float4 *out [[buffer(2)]], uint i [[thread_position_in_grid]]) {
    out[i] = tab[idx[i]].t.read(uint2(0, 0));
}

kernel void read_texel(texture2d<float> t [[texture(0)]], device float4 *out [[buffer(0)]]) {
    out[0] = t.read(uint2(3, 3));
}

constant uint kAdd [[function_constant(0)]];
kernel void add_const(device uint *out [[buffer(0)]], uint i [[thread_position_in_grid]]) {
    out[i] = i + kAdd;
}
kernel void add_buf(device uint *out [[buffer(0)]], constant uint &k [[buffer(1)]], uint i [[thread_position_in_grid]]) {
    out[i] = i / (k | 1u) + k;
}
)MSL";

static id<MTLDevice> dev;
static id<MTLCommandQueue> queue;
static id<MTLLibrary> lib;

[[noreturn]] static void fail(const char *name, const std::string &what) {
    printf("FAIL %s: %s\n", name, what.c_str());
    fflush(stdout);
    _exit(1);
}
#define CHECK(cond, ...) do { if (!(cond)) { char m_[256]; snprintf(m_, sizeof m_, __VA_ARGS__); fail(gName, m_); } } while (0)
static const char *gName = "";

static id<MTLComputePipelineState> cps(const char *n) {
    NSError *e = nil;
    id<MTLFunction> f = [lib newFunctionWithName:@(n)];
    id<MTLComputePipelineState> p = f ? [dev newComputePipelineStateWithFunction:f error:&e] : nil;
    CHECK(p, "compute pipeline %s: %s", n, e.localizedDescription.UTF8String);
    return p;
}
static id<MTLRenderPipelineState> rps(const char *vs, const char *fs, MTLPixelFormat fmt) {
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = [lib newFunctionWithName:@(vs)];
    d.fragmentFunction = [lib newFunctionWithName:@(fs)];
    d.colorAttachments[0].pixelFormat = fmt;
    if (strcmp(vs, "point_vs") == 0) d.inputPrimitiveTopology = MTLPrimitiveTopologyClassPoint;
    NSError *e = nil;
    id<MTLRenderPipelineState> p = [dev newRenderPipelineStateWithDescriptor:d error:&e];
    CHECK(p, "render pipeline %s/%s: %s", vs, fs, e.localizedDescription.UTF8String);
    return p;
}
static id<MTLBuffer> buf(NSUInteger len, MTLResourceOptions o = MTLResourceStorageModeShared) {
    id<MTLBuffer> b = [dev newBufferWithLength:len options:o];
    CHECK(b, "buffer alloc %lu", (unsigned long)len);
    if (o == MTLResourceStorageModeShared) memset(b.contents, 0, len);
    return b;
}
static id<MTLTexture> tex2d(MTLPixelFormat f, NSUInteger w, NSUInteger h, MTLTextureUsage u, MTLStorageMode s) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:NO];
    d.usage = u;
    d.storageMode = s;
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    CHECK(t, "texture alloc");
    return t;
}
static void finish(id<MTLCommandBuffer> cb) {
    [cb commit];
    [cb waitUntilCompleted];
    CHECK(cb.status == MTLCommandBufferStatusCompleted, "command buffer status %d %s", (int)cb.status,
          cb.error.localizedDescription.UTF8String ?: "");
}
static const MTLSize kOne = {1, 1, 1};

// readFirst: another kernel reads the args between the write and the indirect consumer.
// rewrite: the args were already consumed once, then get a new value.
static void indirectCase(bool draw, bool readFirst, bool rewrite) {
    auto wr = cps("write_args"), rd = cps("read_args"), cnt = cps("count_threads");
    id<MTLRenderPipelineState> pts = rps("point_vs", "white_fs", MTLPixelFormatRGBA8Unorm);
    id<MTLBuffer> args = buf(64, MTLResourceStorageModePrivate);
    id<MTLBuffer> counter = buf(4), sink = buf(4), rb = buf(256 * 4);
    id<MTLTexture> rt = tex2d(MTLPixelFormatRGBA8Unorm, 256, 1, MTLTextureUsageRenderTarget, MTLStorageModePrivate);
    for (uint32_t it = 0; it < 200; ++it) @autoreleasepool {
        const uint32_t n = 1 + (it * 37) % 200, stale = 201 + it % 40;
        *(uint32_t *)counter.contents = 0;
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder];
        auto write = [&](uint32_t v) {
            [c setComputePipelineState:wr];
            [c setBuffer:args offset:0 atIndex:0];
            [c setBytes:&v length:4 atIndex:1];
            [c dispatchThreadgroups:kOne threadsPerThreadgroup:kOne];
        };
        auto read = [&] {
            [c setComputePipelineState:rd];
            [c setBuffer:args offset:0 atIndex:0];
            [c setBuffer:sink offset:0 atIndex:1];
            [c dispatchThreadgroups:kOne threadsPerThreadgroup:kOne];
        };
        if (rewrite) {
            write(stale);
            read();
        }
        write(n);
        if (readFirst) read();
        if (!draw) {
            [c setComputePipelineState:cnt];
            [c setBuffer:counter offset:0 atIndex:0];
            [c dispatchThreadgroupsWithIndirectBuffer:args indirectBufferOffset:0 threadsPerThreadgroup:MTLSizeMake(4, 1, 1)];
            [c endEncoding];
            finish(cb);
            const uint32_t got = *(uint32_t *)counter.contents;
            CHECK(got == n * 4, "iteration %u: %u threads, want %u", it, got, n * 4);
        } else {
            [c endEncoding];
            MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
            p.colorAttachments[0].texture = rt;
            p.colorAttachments[0].loadAction = MTLLoadActionClear;
            p.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> r = [cb renderCommandEncoderWithDescriptor:p];
            [r setRenderPipelineState:pts];
            [r drawPrimitives:MTLPrimitiveTypePoint indirectBuffer:args indirectBufferOffset:16];
            [r endEncoding];
            id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
            [b copyFromTexture:rt sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                    sourceSize:MTLSizeMake(256, 1, 1) toBuffer:rb destinationOffset:0
        destinationBytesPerRow:1024 destinationBytesPerImage:1024];
            [b endEncoding];
            finish(cb);
            uint32_t got = 0;
            for (int x = 0; x < 256; ++x) got += ((uint8_t *)rb.contents)[x * 4] == 255;
            CHECK(got == n, "iteration %u: %u points, want %u", it, got, n);
        }
    }
}

// The copy is the last command of the command buffer; the CPU reads right after completion.
static void lastBlit(bool renderFirst, NSUInteger side) {
    const MTLPixelFormat f = MTLPixelFormatRGBA8Unorm;
    id<MTLTexture> t = tex2d(f, side, side, renderFirst ? MTLTextureUsageRenderTarget : MTLTextureUsageShaderRead,
                             renderFirst ? MTLStorageModePrivate : MTLStorageModeShared);
    id<MTLBuffer> out = buf(side * side * 4);
    std::vector<uint32_t> src(side * side);
    for (uint32_t it = 0; it < 200; ++it) @autoreleasepool {
        const uint32_t col = 0xff000000u | ((it * 7 + 1) & 255) | (((it * 13 + 5) & 255) << 8) | (((255 - it) & 255) << 16);
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        if (renderFirst) {
            MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
            p.colorAttachments[0].texture = t;
            p.colorAttachments[0].loadAction = MTLLoadActionClear;
            p.colorAttachments[0].storeAction = MTLStoreActionStore;
            p.colorAttachments[0].clearColor = MTLClearColorMake((col & 255) / 255.0, ((col >> 8) & 255) / 255.0,
                                                                 ((col >> 16) & 255) / 255.0, 1.0);
            [[cb renderCommandEncoderWithDescriptor:p] endEncoding];
        } else {
            std::fill(src.begin(), src.end(), col);
            [t replaceRegion:MTLRegionMake2D(0, 0, side, side) mipmapLevel:0 withBytes:src.data() bytesPerRow:side * 4];
        }
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
        [b copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                sourceSize:MTLSizeMake(side, side, 1) toBuffer:out destinationOffset:0
    destinationBytesPerRow:side * 4 destinationBytesPerImage:side * side * 4];
        [b endEncoding];
        finish(cb);
        const uint32_t *p = (const uint32_t *)out.contents;
        for (NSUInteger i = 0; i < side * side; ++i)
            CHECK(p[i] == col, "iteration %u pixel %lu: %08x, want %08x", it, (unsigned long)i, p[i], col);
    }
}

static id<MTLTexture> solid(int k) {
    id<MTLTexture> t = tex2d(MTLPixelFormatRGBA8Unorm, 4, 4, MTLTextureUsageShaderRead, MTLStorageModeShared);
    std::vector<uint32_t> px(16, 0xff000000u | (uint32_t)(10 + k * 20));
    [t replaceRegion:MTLRegionMake2D(0, 0, 4, 4) mipmapLevel:0 withBytes:px.data() bytesPerRow:16];
    return t;
}

static void lastBlit(bool renderFirst, NSUInteger side);
// mode 0: gpuResourceID, slot 5 empty; 1: MTLTextureSPI gpuHandle; 2 (risky): empty and out-of-range handles
static void argTable(const char *kernel, int mode) {
    auto p = cps(kernel);
    id<MTLTexture> t[8];
    id<MTLBuffer> table = buf(8 * 8), idx = buf(64 * 4), out = buf(64 * 16);
    uint64_t *h = (uint64_t *)table.contents;
    for (int k = 0; k < 8; ++k) {
        if (k == 5) continue;
        t[k] = solid(k);
        h[k] = t[k].gpuResourceID._impl;
        if (mode == 1) {
            SEL s = sel_registerName("gpuHandle");
            CHECK([t[k] respondsToSelector:s], "texture has no gpuHandle");
            h[k] = ((uint64_t (*)(id, SEL))[(id)t[k] methodForSelector:s])(t[k], s);
            CHECK(h[k] == t[k].gpuResourceID._impl, "gpuHandle %llx != gpuResourceID %llx",
                  (unsigned long long)h[k], (unsigned long long)t[k].gpuResourceID._impl);
        }
    }
    uint32_t *ix = (uint32_t *)idx.contents;
    static const uint32_t valid[7] = {0, 1, 2, 3, 4, 6, 7};
    for (int i = 0; i < 64; ++i) ix[i] = valid[(i * 3) % 7];
    if (mode == 2) {
        h[1] = 0x7fffffffull;
        h[2] = 0x0000000123456000ull;
        h[3] = 70000;
        for (int i = 0; i < 64; ++i) ix[i] = 1 + i % 3 + (i % 4 == 3 ? 4 - i % 3 : 0); // 1,2,3 and the empty 5
    }
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder];
    [c setComputePipelineState:p];
    [c setBuffer:table offset:0 atIndex:0];
    [c setBuffer:idx offset:0 atIndex:1];
    [c setBuffer:out offset:0 atIndex:2];
    for (int k = 0; k < 8; ++k)
        if (t[k]) [c useResource:t[k] usage:MTLResourceUsageRead];
    [c dispatchThreads:MTLSizeMake(64, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
    [c endEncoding];
    if (mode == 2) { // no hang, and the queue keeps working; a reported GPU error is acceptable
        [cb commit];
        [cb waitUntilCompleted];
        CHECK(cb.status >= MTLCommandBufferStatusCompleted, "status %d", (int)cb.status);
        lastBlit(false, 64);
        return;
    }
    finish(cb);
    const float *o = (const float *)out.contents;
    for (int i = 0; i < 64; ++i) {
        const int got = (int)lroundf(o[i * 4] * 255), want = 10 + (int)ix[i] * 20;
        CHECK(got == want, "thread %d slot %u: %d, want %d", i, ix[i], got, want);
    }
}

static void surfaceRoThenRw() {
    const int w = 64, h = 64;
    IOSurfaceRef s = IOSurfaceCreate((__bridge CFDictionaryRef) @{
        (id)kIOSurfaceWidth : @(w), (id)kIOSurfaceHeight : @(h), (id)kIOSurfaceBytesPerElement : @4,
        (id)kIOSurfaceBytesPerRow : @(w * 4), (id)kIOSurfacePixelFormat : @((uint32_t)'BGRA')});
    CHECK(s, "IOSurfaceCreate");
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                 width:w height:h mipmapped:NO];
    d.storageMode = MTLStorageModeShared;
    d.usage = MTLTextureUsageShaderRead;
    id<MTLTexture> ro = [dev newTextureWithDescriptor:d iosurface:s plane:0];
    CHECK(ro, "read-only texture is nil");
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    id<MTLTexture> rw = [dev newTextureWithDescriptor:d iosurface:s plane:0];
    CHECK(rw, "read-write texture is nil while the read-only one is alive");
    auto p = cps("read_texel");
    id<MTLBuffer> out = buf(16);
    for (int it = 0; it < 8; ++it) {
        const int red = 20 + it * 25;
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
        rp.colorAttachments[0].texture = rw;
        rp.colorAttachments[0].loadAction = MTLLoadActionClear;
        rp.colorAttachments[0].storeAction = MTLStoreActionStore;
        rp.colorAttachments[0].clearColor = MTLClearColorMake(red / 255.0, 0, 0, 1);
        [[cb renderCommandEncoderWithDescriptor:rp] endEncoding];
        finish(cb);
        IOSurfaceLock(s, kIOSurfaceLockReadOnly, nullptr);
        const int cpu = ((const uint8_t *)IOSurfaceGetBaseAddress(s))[3 * w * 4 + 3 * 4 + 2];
        IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, nullptr);
        CHECK(cpu == red, "iteration %d: CPU sees %d, want %d", it, cpu, red);
        cb = [queue commandBuffer];
        id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder];
        [c setComputePipelineState:p];
        [c setTexture:ro atIndex:0];
        [c setBuffer:out offset:0 atIndex:0];
        [c dispatchThreadgroups:kOne threadsPerThreadgroup:kOne];
        [c endEncoding];
        finish(cb);
        const int got = (int)lroundf(((float *)out.contents)[0] * 255);
        CHECK(got == red, "iteration %d: read-only texture reads %d, want %d", it, got, red);
    }
    CFRelease(s);
}

static void sharedEvent(bool cpuAhead) {
    auto p = cps("count_threads");
    id<MTLSharedEvent> ev = [dev newSharedEvent];
    id<MTLBuffer> counter = buf(4);
    uint64_t v = 1;
    auto work = [&](id<MTLCommandBuffer> cb) {
        id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder];
        [c setComputePipelineState:p];
        [c setBuffer:counter offset:0 atIndex:0];
        [c dispatchThreads:MTLSizeMake(4096, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        [c endEncoding];
    };
    for (int it = 0; it < 300; ++it, v += 3) @autoreleasepool {
        id<MTLCommandBuffer> a = [queue commandBuffer];
        [a encodeSignalEvent:ev value:v];
        [a commit];
        id<MTLCommandBuffer> b = [queue commandBuffer];
        work(b);
        [b encodeSignalEvent:ev value:v + 1];
        [b encodeWaitForEvent:ev value:v + 1];
        work(b);
        [b commit];
        if (cpuAhead && (it & 1)) ev.signaledValue = v + 2;
        for (int ms = 0; b.status < MTLCommandBufferStatusCompleted && ms < 3000; ++ms) usleep(1000);
        CHECK(b.status == MTLCommandBufferStatusCompleted, "iteration %d: waiter stuck, status %d", it, (int)b.status);
    }
    CHECK(*(uint32_t *)counter.contents == 300u * 8192u, "counter %u", *(uint32_t *)counter.contents);
}

static void threads() {
    dispatch_group_t g = dispatch_group_create();
    static std::atomic<int> bad{0};
    auto shared = cps("add_buf");
    for (int th = 0; th < 8; ++th) {
        NSThread *t = [[NSThread alloc] initWithBlock:^{
            for (int i = 0; i < 200; ++i) @autoreleasepool {
                NSError *e = nil;
                const uint32_t add = (uint32_t)((i + th) % 8);
                MTLFunctionConstantValues *cv = [MTLFunctionConstantValues new];
                [cv setConstantValue:&add type:MTLDataTypeUInt atIndex:0];
                id<MTLFunction> f = [lib newFunctionWithName:@"add_const" constantValues:cv error:&e];
                id<MTLFunction> f2 = [lib newFunctionWithName:(i & 1) ? @"add_buf" : @"count_threads"];
                id<MTLComputePipelineState> pso = f ? [dev newComputePipelineStateWithFunction:f error:&e] : nil;
                if (!pso || !f2 || lib.functionNames.count < 5) { bad++; continue; }
                const uint32_t tg = 1u << (i % 5), k = 1u + (uint32_t)((i * th) % 3) * 2u;
                id<MTLBuffer> out = [dev newBufferWithLength:512 options:MTLResourceStorageModeShared];
                id<MTLBuffer> out2 = [dev newBufferWithLength:512 options:MTLResourceStorageModeShared];
                id<MTLCommandBuffer> cb = [queue commandBuffer];
                id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder];
                [c setComputePipelineState:pso];
                [c setBuffer:out offset:0 atIndex:0];
                [c dispatchThreads:MTLSizeMake(64, 1, 1) threadsPerThreadgroup:MTLSizeMake(tg, 1, 1)];
                [c setComputePipelineState:shared];
                [c setBuffer:out2 offset:0 atIndex:0];
                [c setBytes:&k length:4 atIndex:1];
                [c dispatchThreads:MTLSizeMake(64, 1, 1) threadsPerThreadgroup:MTLSizeMake(tg, 1, 1)];
                [c endEncoding];
                if (i % 10 == 9) {
                    [cb commit];
                    [cb waitUntilCompleted];
                    const uint32_t *o = (const uint32_t *)out.contents, *o2 = (const uint32_t *)out2.contents;
                    for (uint32_t x = 0; x < 64; ++x)
                        if (o[x] != x + add || o2[x] != x / k + k) { bad++; break; }
                } else {
                    [cb commit];
                }
            }
            dispatch_group_leave(g);
        }];
        dispatch_group_enter(g);
        [t start];
    }
    dispatch_group_wait(g, DISPATCH_TIME_FOREVER);
    CHECK(bad.load() == 0, "%d bad iterations", bad.load());
}

// One draw of 100 overlapping triangles that each read color(0) and add one.
static void blend(MTLPixelFormat f, NSUInteger w, NSUInteger h, bool mixed) {
    const bool u32 = f == MTLPixelFormatR32Uint;
    auto add = rps("full_vs", u32 ? "add_u32_fs" : "add_unorm_fs", f);
    id<MTLRenderPipelineState> set = mixed ? rps("full_vs", "set_u32_fs", f) : nil;
    id<MTLTexture> t = tex2d(f, w, h, MTLTextureUsageRenderTarget, MTLStorageModePrivate);
    id<MTLBuffer> out = buf(w * h * 4);
    for (int it = 0; it < 10; ++it) @autoreleasepool {
        id<MTLCommandBuffer> cb = [queue commandBuffer];
        MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
        p.colorAttachments[0].texture = t;
        p.colorAttachments[0].loadAction = MTLLoadActionClear;
        p.colorAttachments[0].storeAction = MTLStoreActionStore;
        p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
        id<MTLRenderCommandEncoder> r = [cb renderCommandEncoderWithDescriptor:p];
        if (mixed) { // plain draw, reading draw, plain draw, reading draw
            [r setRenderPipelineState:set];
            [r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [r setRenderPipelineState:add];
            [r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:150];
            [r setRenderPipelineState:set];
            [r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        }
        [r setRenderPipelineState:add];
        [r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:300];
        [r endEncoding];
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
        [b copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                sourceSize:MTLSizeMake(w, h, 1) toBuffer:out destinationOffset:0
    destinationBytesPerRow:w * 4 destinationBytesPerImage:w * h * 4];
        [b endEncoding];
        finish(cb);
        const uint32_t *px = (const uint32_t *)out.contents;
        const uint32_t want = u32 ? (mixed ? 107u : 100u) : 0x64646464u;
        NSUInteger wrong = 0, first = 0;
        for (NSUInteger i = 0; i < w * h; ++i)
            if (px[i] != want) { if (!wrong++) first = i; }
        CHECK(!wrong, "iteration %d: %lu wrong pixels, first %08x, want %08x", it, (unsigned long)wrong, px[first], want);
    }
}

struct Case { const char *name; bool risky; void (*run)(); };
static const Case kCases[] = {
    {"indirect-dispatch", false, [] { indirectCase(false, false, false); }},
    {"indirect-dispatch-read-first", false, [] { indirectCase(false, true, false); }},
    {"indirect-dispatch-read-rewrite", false, [] { indirectCase(false, true, true); }},
    {"indirect-draw", false, [] { indirectCase(true, false, false); }},
    {"indirect-draw-read-first", false, [] { indirectCase(true, true, false); }},
    {"indirect-draw-read-rewrite", false, [] { indirectCase(true, true, true); }},
    {"last-blit-after-render-64", false, [] { lastBlit(true, 64); }},
    {"last-blit-only-64", false, [] { lastBlit(false, 64); }},
    {"last-blit-only-512", false, [] { lastBlit(false, 512); }},
    {"argbuf-texture-array", false, [] { argTable("fetch_table", 0); }},
    {"argbuf-handle-from-memory", false, [] { argTable("fetch_entry", 0); }},
    {"argbuf-gpuHandle", false, [] { argTable("fetch_entry", 1); }},
    {"iosurface-ro-then-rw", false, [] { surfaceRoThenRw(); }},
    {"shared-event-gpu", false, [] { sharedEvent(false); }},
    {"shared-event-cpu-ahead", false, [] { sharedEvent(true); }},
    {"threads-functions-pipelines", false, [] { threads(); }},
    {"color0-add-u32-64", false, [] { blend(MTLPixelFormatR32Uint, 64, 64, false); }},
    {"color0-add-u32-1024", false, [] { blend(MTLPixelFormatR32Uint, 1024, 1024, false); }},
    {"color0-add-bgra8-512", false, [] { blend(MTLPixelFormatBGRA8Unorm, 512, 512, false); }},
    {"color0-add-bgra8-2560x1600", false, [] { blend(MTLPixelFormatBGRA8Unorm, 2560, 1600, false); }},
    {"color0-mixed-draws-u32-256", false, [] { blend(MTLPixelFormatR32Uint, 256, 256, true); }},
    {"argbuf-bad-handles", true, [] { argTable("fetch_entry", 2); }},
};
static const int kCount = sizeof(kCases) / sizeof(kCases[0]);

int main(int argc, char **argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    bool risky = false;
    int only = -1;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--list")) {
            for (int k = 0; k < kCount; ++k) printf("%d %s%s\n", k, kCases[k].name, kCases[k].risky ? " (risky)" : "");
            return 0;
        }
        if (!strcmp(argv[i], "--risky")) risky = true;
        if (!strcmp(argv[i], "--case") && i + 1 < argc) only = atoi(argv[++i]);
    }
    if (only >= 0) {
        if (only >= kCount) return 2;
        @autoreleasepool {
            gName = kCases[only].name;
            dev = MTLCreateSystemDefaultDevice();
            CHECK(dev, "no device");
            queue = [dev newCommandQueue];
            NSError *e = nil;
            lib = [dev newLibraryWithSource:@(kSource) options:nil error:&e];
            CHECK(lib, "library: %s", e.localizedDescription.UTF8String);
            kCases[only].run();
            printf("PASS %s\n", gName);
        }
        return 0;
    }
    char self[4096];
    uint32_t n = sizeof self;
    _NSGetExecutablePath(self, &n);
    int failures = 0, total = 0;
    for (int k = 0; k < kCount; ++k) {
        if (kCases[k].risky && !risky) continue;
        ++total;
        std::string num = std::to_string(k);
        char *args[] = {self, (char *)"--case", (char *)num.c_str(), nullptr};
        pid_t pid = 0;
        if (posix_spawn(&pid, self, nullptr, nullptr, args, environ) != 0) {
            printf("FAIL %s: spawn\n", kCases[k].name);
            ++failures;
            continue;
        }
        int status = 0;
        bool done = false;
        for (int ms = 0; ms < 20000; ms += 10) {
            if (waitpid(pid, &status, WNOHANG) == pid) { done = true; break; }
            usleep(10000);
        }
        if (!done) {
            kill(pid, SIGKILL);
            printf("FAIL %s: more than 20 s\n", kCases[k].name);
            ++failures;
            // A hung child may not be reapable; do not block on it.
            waitpid(pid, &status, WNOHANG);
        } else if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            if (!WIFEXITED(status)) printf("FAIL %s: signal %d\n", kCases[k].name, WTERMSIG(status));
            else if (WEXITSTATUS(status) != 1) printf("FAIL %s: exit code %d\n", kCases[k].name, WEXITSTATUS(status));
            ++failures;
        }
    }
    printf("failures=%d/%d\n", failures, total);
    return failures ? 1 : 0;
}
