// SPDX-License-Identifier: MIT
// Compute writes into any mip level of a texture, and threadgroup memory of several sizes up to the limit of 32 KiB.
// xcrun clang++ -std=c++20 -O1 -fobjc-arc -target arm64-apple-macos27.0 -framework Metal -framework Foundation
//   mip_writes_threadgroup.mm -o mip_writes_threadgroup && codesign -f -s - mip_writes_threadgroup
// Every case runs in its own child process (20 s limit). --list names them, --case N runs one in this process.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <signal.h>
#include <unistd.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;

static const char *kSrc = R"MSL(
#include <metal_stdlib>
using namespace metal;
static float4 v(uint n) { return float4(float(n) / 255.f, 0, 0, 1); }
// every thread of the group picks its own level
kernel void perThread(texture2d<float, access::write> t [[texture(0)]], uint2 p [[thread_position_in_grid]]) {
    uint m = (p.x + p.y) % 4;
    if (p.x < (16u >> m) && p.y < (16u >> m)) t.write(v(10 + m), p, m);
}
kernel void constLevels(texture2d<float, access::write> t [[texture(5)]], uint2 p [[thread_position_in_grid]]) {
    if (p.x < 2 && p.y < 2) t.write(v(33), p, 3);
    if (p.x < 4 && p.y < 4) t.write(v(32), p, 2);
    if (p.x < 8 && p.y < 8) t.write(v(31), p, 1);
    t.write(v(30), p, 0);
}
kernel void arrayTex(texture2d_array<float, access::write> t [[texture(1)]], constant uint &m [[buffer(0)]],
                     uint3 p [[thread_position_in_grid]]) { t.write(v(40 + 4 * p.z + m), p.xy, p.z, m); }
kernel void volTex(texture3d<float, access::write> t [[texture(2)]], constant uint &m [[buffer(0)]],
                   uint3 p [[thread_position_in_grid]]) { t.write(v(60 + 4 * p.z + m), p, m); }
kernel void texArray(array<texture2d<float, access::write>, 5> t [[texture(3)]], constant uint &m [[buffer(0)]],
                     uint2 p [[thread_position_in_grid]]) { for (uint i = 0; i < 5; ++i) t[i].write(v(80 + 4 * i + m), p, m); }
kernel void orderA(texture2d<float, access::write> a [[texture(0)]], texture2d<float, access::write> b [[texture(1)]],
                   constant uint &m [[buffer(0)]], uint2 p [[thread_position_in_grid]]) { a.write(v(100), p, m); b.write(v(101), p, m); }
kernel void orderB(texture2d<float, access::write> a [[texture(0)]], texture2d<float, access::write> b [[texture(1)]],
                   constant uint &m [[buffer(0)]], uint2 p [[thread_position_in_grid]]) { b.write(v(111), p, m); a.write(v(110), p, m); }

// parameter order differs from slot numbers; c sits at a sparse slot
kernel void tg3(threadgroup uint *c [[threadgroup(30)]], threadgroup uint *a [[threadgroup(0)]],
                threadgroup uint *b [[threadgroup(2)]], constant uint3 &n [[buffer(0)]], device uint *out [[buffer(1)]],
                uint lane [[thread_index_in_threadgroup]]) {
    threadgroup uint s[64];
    s[lane] = 4000 + lane;
    a[n.x - 16 + lane] = 1000 + lane; b[n.y - 16 + lane] = 2000 + lane; c[n.z - 16 + lane] = 3000 + lane;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    uint k = (lane + 1) & 15;
    out[4 * lane] = a[n.x - 16 + k]; out[4 * lane + 1] = b[n.y - 16 + k];
    out[4 * lane + 2] = c[n.z - 16 + k]; out[4 * lane + 3] = s[k];
}
kernel void tg2(threadgroup uint *a [[threadgroup(0)]], threadgroup uint *b [[threadgroup(1)]],
                constant uint3 &n [[buffer(0)]], device uint *out [[buffer(1)]], uint lane [[thread_index_in_threadgroup]]) {
    a[n.x - 16 + lane] = 5000 + lane; b[n.y - 16 + lane] = 6000 + lane;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    uint k = (lane + 1) & 15;
    out[4 * lane] = a[n.x - 16 + k]; out[4 * lane + 1] = b[n.y - 16 + k]; out[4 * lane + 2] = 0; out[4 * lane + 3] = 0;
}
)MSL";

static id<MTLDevice> dev;
static id<MTLCommandQueue> q;
static id<MTLLibrary> lib;
static std::string why;

static id<MTLComputePipelineState> pso(const char *n) {
    NSError *e = nil;
    id<MTLComputePipelineState> p = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@(n)] error:&e];
    if (!p) { why = std::string(n) + ": " + (e.localizedDescription.UTF8String ?: "no pipeline"); }
    return p;
}
static id<MTLTexture> tex(MTLTextureType type, unsigned w, unsigned layers = 1) {
    MTLTextureDescriptor *d = [MTLTextureDescriptor new];
    d.textureType = type; d.pixelFormat = MTLPixelFormatRGBA8Unorm; d.width = w; d.height = w;
    if (type == MTLTextureType3D) d.depth = layers; else d.arrayLength = layers;
    d.mipmapLevelCount = 4; d.storageMode = MTLStorageModeShared;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    for (unsigned m = 0; m < 4; ++m) {
        const unsigned lw = w >> m, ld = type == MTLTextureType3D ? (layers >> m ? layers >> m : 1) : 1;
        const unsigned slices = type == MTLTextureType3D ? 1 : layers;
        std::vector<uint8_t> z(lw * lw * ld * 4, 0);
        for (unsigned s = 0; s < slices; ++s)
            [t replaceRegion:MTLRegionMake3D(0, 0, 0, lw, lw, ld) mipmapLevel:m slice:s withBytes:z.data() bytesPerRow:lw * 4 bytesPerImage:lw * lw * 4];
    }
    return t;
}
// every texel of the region must read `want`
static bool expect(id<MTLTexture> t, unsigned m, unsigned slice, unsigned z, unsigned want, const char *what) {
    const unsigned w = t.width >> m;
    std::vector<uint8_t> px(w * w * 4);
    [t getBytes:px.data() bytesPerRow:w * 4 bytesPerImage:w * w * 4 fromRegion:MTLRegionMake3D(0, 0, z, w, w, 1) mipmapLevel:m slice:slice];
    for (unsigned i = 0; i < w * w; ++i)
        if (px[4 * i] != want) {
            char b[160]; snprintf(b, sizeof b, "%s mip=%u slice=%u z=%u texel=%u got=%u want=%u", what, m, slice, z, i, px[4 * i], want);
            why = b; return false;
        }
    return true;
}
static bool finish(id<MTLCommandBuffer> cb) {
    [cb commit]; [cb waitUntilCompleted];
    if (cb.status == MTLCommandBufferStatusCompleted) return true;
    why = cb.error.localizedDescription.UTF8String ?: "command buffer failed";
    return false;
}
static void run(id<MTLComputeCommandEncoder> e, MTLSize grid, unsigned tg = 8) {
    [e dispatchThreads:grid threadsPerThreadgroup:MTLSizeMake(tg, tg > 1 ? 8 : 1, 1)];
}

static bool cPerThread() {
    auto p = pso("perThread"); if (!p) return false;
    auto t = tex(MTLTextureType2D, 16);
    auto cb = [q commandBuffer]; auto e = [cb computeCommandEncoder];
    [e setComputePipelineState:p]; [e setTexture:t atIndex:0]; run(e, MTLSizeMake(16, 16, 1)); [e endEncoding];
    if (!finish(cb)) return false;
    for (unsigned m = 0; m < 4; ++m) {
        const unsigned w = 16 >> m; std::vector<uint8_t> px(w * w * 4);
        [t getBytes:px.data() bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, w) mipmapLevel:m];
        for (unsigned y = 0; y < w; ++y)
            for (unsigned x = 0; x < w; ++x) {
                const unsigned want = (x + y) % 4 == m ? 10 + m : 0, got = px[4 * (y * w + x)];
                if (got != want) { char b[96]; snprintf(b, sizeof b, "mip=%u (%u,%u) got=%u want=%u", m, x, y, got, want); why = b; return false; }
            }
    }
    return true;
}
static bool cConstAndView() {
    auto p = pso("constLevels"); if (!p) return false;
    auto t = tex(MTLTextureType2D, 16), base = tex(MTLTextureType2D, 32);
    // a view starting at level 1: its level k is the parent's level k+1
    auto view = [base newTextureViewWithPixelFormat:base.pixelFormat textureType:MTLTextureType2D levels:NSMakeRange(1, 3) slices:NSMakeRange(0, 1)];
    auto cb = [q commandBuffer]; auto e = [cb computeCommandEncoder];
    [e setComputePipelineState:p]; [e setTexture:t atIndex:5]; run(e, MTLSizeMake(16, 16, 1)); [e endEncoding];
    if (!finish(cb)) return false;
    for (unsigned m = 0; m < 4; ++m) if (!expect(t, m, 0, 0, 30 + m, "const")) return false;
    cb = [q commandBuffer]; e = [cb computeCommandEncoder];
    // the view has 3 levels: level 3 does not exist, so do not write it
    auto pv = pso("orderA"); if (!pv) return false;
    auto other = tex(MTLTextureType2D, 16);
    for (uint32_t m = 0; m < 3; ++m) {
        [e setComputePipelineState:pv]; [e setTexture:view atIndex:0]; [e setTexture:other atIndex:1];
        [e setBytes:&m length:4 atIndex:0]; run(e, MTLSizeMake(16u >> m, 16u >> m, 1));
    }
    [e endEncoding];
    if (!finish(cb)) return false;
    for (unsigned m = 0; m < 3; ++m) if (!expect(base, m + 1, 0, 0, 100, "view")) return false;
    return expect(base, 0, 0, 0, 0, "view-parent0");
}
static bool cArray3D() {
    auto pa = pso("arrayTex"), pv = pso("volTex"); if (!pa || !pv) return false;
    auto a = tex(MTLTextureType2DArray, 16, 3), v = tex(MTLTextureType3D, 16, 8);
    auto cb = [q commandBuffer]; auto e = [cb computeCommandEncoder];
    for (uint32_t m = 0; m < 4; ++m) {
        const unsigned w = 16u >> m;
        [e setComputePipelineState:pa]; [e setTexture:a atIndex:1]; [e setBytes:&m length:4 atIndex:0]; run(e, MTLSizeMake(w, w, 3));
        [e setComputePipelineState:pv]; [e setTexture:v atIndex:2]; [e setBytes:&m length:4 atIndex:0]; run(e, MTLSizeMake(w, w, 8u >> m));
    }
    [e endEncoding];
    if (!finish(cb)) return false;
    for (unsigned m = 0; m < 4; ++m) {
        for (unsigned s = 0; s < 3; ++s) if (!expect(a, m, s, 0, 40 + 4 * s + m, "array")) return false;
        for (unsigned z = 0; z < (8u >> m); ++z) if (!expect(v, m, 0, z, 60 + 4 * z + m, "3d")) return false;
    }
    return true;
}
// five mip textures: the 4th and 5th tables live past the argument-buffer range
static bool cTexArray() {
    auto p = pso("texArray"); if (!p) return false;
    id<MTLTexture> t[5];
    for (auto &x : t) x = tex(MTLTextureType2D, 16);
    auto cb = [q commandBuffer]; auto e = [cb computeCommandEncoder];
    [e setComputePipelineState:p];
    for (unsigned i = 0; i < 5; ++i) [e setTexture:t[i] atIndex:3 + i];
    for (uint32_t m = 0; m < 4; ++m) { [e setBytes:&m length:4 atIndex:0]; run(e, MTLSizeMake(16u >> m, 16u >> m, 1)); }
    [e endEncoding];
    if (!finish(cb)) return false;
    for (unsigned i = 0; i < 5; ++i) for (unsigned m = 0; m < 4; ++m) if (!expect(t[i], m, 0, 0, 80 + 4 * i + m, "texarray")) return false;
    return true;
}
// A, B, A in one encoder without rebinding; the pipelines first-use the textures in opposite order
static bool cSwitch() {
    auto pa = pso("orderA"), pb = pso("orderB"), pa2 = pso("orderA"); if (!pa || !pb || !pa2) return false;
    auto a = tex(MTLTextureType2D, 16), b = tex(MTLTextureType2D, 16);
    auto cb = [q commandBuffer]; auto e = [cb computeCommandEncoder];
    [e setTexture:a atIndex:0]; [e setTexture:b atIndex:1];
    uint32_t m = 1; [e setBytes:&m length:4 atIndex:0]; [e setComputePipelineState:pa]; run(e, MTLSizeMake(8, 8, 1));
    m = 2; [e setBytes:&m length:4 atIndex:0]; [e setComputePipelineState:pb]; run(e, MTLSizeMake(4, 4, 1));
    m = 3; [e setBytes:&m length:4 atIndex:0]; [e setComputePipelineState:pa2]; run(e, MTLSizeMake(2, 2, 1));
    [e endEncoding];
    if (!finish(cb)) return false;
    return expect(a, 0, 0, 0, 0, "a") && expect(a, 1, 0, 0, 100, "a") && expect(b, 1, 0, 0, 101, "b") &&
           expect(a, 2, 0, 0, 110, "a") && expect(b, 2, 0, 0, 111, "b") && expect(a, 3, 0, 0, 100, "a") && expect(b, 3, 0, 0, 101, "b");
}

struct D { uint32_t a, b, c; bool three; };
static bool tgRun(const std::vector<D> &ds, int mode) { // mode 0 threadgroups, 1 dispatchThreads, 2 indirect
    auto p3 = pso("tg3"), p2 = pso("tg2"); if (!p3 || !p2) return false;
    auto out = [dev newBufferWithLength:ds.size() * 256 options:MTLResourceStorageModeShared];
    const uint32_t ind[3] = {1, 1, 1};
    auto ib = [dev newBufferWithBytes:ind length:12 options:MTLResourceStorageModeShared];
    std::memset(out.contents, 0xff, out.length);
    auto cb = [q commandBuffer]; auto e = [cb computeCommandEncoder];
    for (size_t i = 0; i < ds.size(); ++i) {
        const D &d = ds[i];
        [e setComputePipelineState:d.three ? p3 : p2];
        if (d.three) {
            [e setThreadgroupMemoryLength:d.c atIndex:30]; [e setThreadgroupMemoryLength:d.a atIndex:0]; [e setThreadgroupMemoryLength:d.b atIndex:2];
        } else {
            [e setThreadgroupMemoryLength:d.a atIndex:0]; [e setThreadgroupMemoryLength:d.b atIndex:1];
        }
        const uint32_t n[4] = {d.a / 4, d.b / 4, d.c / 4, 0};
        [e setBytes:n length:16 atIndex:0]; [e setBuffer:out offset:i * 256 atIndex:1];
        const MTLSize one = MTLSizeMake(1, 1, 1), tg = MTLSizeMake(16, 1, 1);
        if (mode == 0) [e dispatchThreadgroups:one threadsPerThreadgroup:tg];
        else if (mode == 1) [e dispatchThreads:tg threadsPerThreadgroup:tg];
        else [e dispatchThreadgroupsWithIndirectBuffer:ib indirectBufferOffset:0 threadsPerThreadgroup:tg];
    }
    [e endEncoding];
    if (!finish(cb)) return false;
    for (size_t i = 0; i < ds.size(); ++i)
        for (unsigned l = 0; l < 16; ++l) {
            const uint32_t *g = (const uint32_t *)out.contents + 64 * i + 4 * l, k = (l + 1) & 15;
            const uint32_t w[4] = {(ds[i].three ? 1000 : 5000) + k, (ds[i].three ? 2000 : 6000) + k,
                                   ds[i].three ? 3000 + k : 0, ds[i].three ? 4000 + k : 0};
            if (std::memcmp(g, w, 16)) {
                char b[128]; snprintf(b, sizeof b, "dispatch=%zu lane=%u got=%u,%u,%u,%u", i, l, g[0], g[1], g[2], g[3]);
                why = b; return false;
            }
        }
    return true;
}
// small, oversize non-last slot, the same total split differently, small again, pipeline switches
static const std::vector<D> kSeq = {{64, 64, 64, true}, {8192, 64, 64, true}, {64, 8192, 64, true}, {256, 256, 0, false},
                                    {64, 64, 16384, true}, {16384, 4096, 0, false}, {6144, 6144, 6144, true}, {64, 64, 64, true}};
static bool cTgSmall() { return tgRun({{64, 128, 256, true}, {4096, 4096, 1024, true}, {512, 512, 0, false}}, 0); }
static bool cTgMixed() { return tgRun(kSeq, 0); }
static bool cTgThreads() { return tgRun(kSeq, 1); }
static bool cTgIndirect() { return tgRun(kSeq, 2); }
// exactly 32 KiB (tg3 has 256 B static), only possible without the 4 KiB stride
static bool cTgLimit() { return tgRun({{64, 64, 32384, true}, {32704, 64, 0, false}, {64, 32704, 0, false}, {64, 64, 64, true}}, 0); }

struct Case { const char *name; bool (*fn)(); };
static const Case kCases[] = {{"mip_per_thread", cPerThread}, {"mip_const_and_view", cConstAndView}, {"mip_array_3d", cArray3D},
                              {"mip_texture_array5", cTexArray}, {"mip_pipeline_switch", cSwitch}, {"tg_small", cTgSmall},
                              {"tg_mixed_sizes", cTgMixed}, {"tg_dispatch_threads", cTgThreads}, {"tg_indirect", cTgIndirect},
                              {"tg_32k_limit", cTgLimit}};
constexpr int kCount = sizeof(kCases) / sizeof(kCases[0]);

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc > 1 && !strcmp(argv[1], "--list")) { for (int i = 0; i < kCount; ++i) printf("%d %s\n", i, kCases[i].name); return 0; }
        if (argc > 2 && !strcmp(argv[1], "--case")) {
            const int i = atoi(argv[2]); if (i < 0 || i >= kCount) return 2;
            dev = MTLCreateSystemDefaultDevice(); q = [dev newCommandQueue];
            NSError *e = nil; lib = [dev newLibraryWithSource:@(kSrc) options:nil error:&e];
            const bool ok = lib && kCases[i].fn();
            if (!lib) why = e.localizedDescription.UTF8String;
            if (ok) printf("PASS %s\n", kCases[i].name); else printf("FAIL %s: %s\n", kCases[i].name, why.c_str());
            fflush(stdout); return ok ? 0 : 1;
        }
        char self[4096]; uint32_t size = sizeof self; _NSGetExecutablePath(self, &size);
        int fails = 0;
        for (int i = 0; i < kCount; ++i) {
            char num[8]; snprintf(num, sizeof num, "%d", i);
            char *args[] = {self, (char *)"--case", num, nullptr};
            fflush(stdout);
            pid_t pid = 0; int st = 0; bool done = false;
            if (posix_spawn(&pid, self, nullptr, nullptr, args, environ)) { printf("FAIL %s: spawn\n", kCases[i].name); ++fails; continue; }
            for (int t = 0; t < 2000 && !done; ++t) { done = waitpid(pid, &st, WNOHANG) == pid; if (!done) usleep(10000); }
            if (!done) { kill(pid, SIGKILL); waitpid(pid, &st, 0); printf("FAIL %s: more than 20 s\n", kCases[i].name); ++fails; continue; }
            if (!WIFEXITED(st)) { printf("FAIL %s: signal %d\n", kCases[i].name, WTERMSIG(st)); ++fails; }
            else if (WEXITSTATUS(st)) ++fails;
        }
        printf("failures=%d/%d\n", fails, kCount);
        return fails ? 1 : 0;
    }
}
