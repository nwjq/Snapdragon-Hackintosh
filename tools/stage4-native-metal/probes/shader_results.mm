// SPDX-License-Identifier: MIT
// Results the shader compiler got wrong: handles that differ within a wave, products and thread positions above 24 bits,
// more than 65535 threadgroups, partly unrolled loops with several live values, a loop variable without a first value,
// and half divisions by very small numbers. Compute only, no window.
// xcrun clang++ -std=c++20 -O1 -fobjc-arc -target arm64-apple-macos27.0 -framework Metal -framework Foundation
//   shader_results.mm -o shader_results && codesign -f -s - shader_results
// Every case runs in its own child process (20 s limit). --list names them, --case N runs one in this process.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
extern char **environ;

static const char *gName = "";
[[noreturn]] static void fail(const std::string &what) {
    printf("FAIL %s: %s\n", gName, what.c_str());
    fflush(stdout);
    _exit(1);
}

static const char *kSrc = R"MSL(
#include <metal_stdlib>
using namespace metal;

// ---- handles and indices that differ from thread to thread ----
struct TexArgs { array<texture2d<uint>, 8> tex; };
kernel void nu_argtex(device uint *out [[buffer(0)]], constant TexArgs &a [[buffer(1)]],
                      uint gid [[thread_position_in_grid]]) {
    out[gid] = a.tex[(gid * 5 + 3) & 7].read(uint2(0, 0)).x;
}
kernel void nu_bindtex(device uint *out [[buffer(0)]], array<texture2d<uint>, 8> tex [[texture(0)]],
                       uint gid [[thread_position_in_grid]]) {
    out[gid] = tex[(gid * 5 + 3) & 7].read(uint2(0, 0)).x;
}
kernel void nu_sample(device uint *out [[buffer(0)]], constant TexArgs &a [[buffer(1)]],
                      uint gid [[thread_position_in_grid]]) {
    constexpr sampler s(filter::nearest);
    out[gid] = a.tex[(gid * 3 + 1) & 7].sample(s, float2(0.5), level(0)).x;
}
kernel void nu_write(array<texture2d<uint, access::write>, 8> tex [[texture(0)]],
                     uint gid [[thread_position_in_grid]]) {
    tex[gid & 7].write(uint4(5000 + gid), uint2(gid >> 3, 0));
}
struct BufArgs { device const uint *b[8]; };
kernel void nu_argbuf(device uint *out [[buffer(0)]], constant BufArgs &a [[buffer(1)]],
                      uint gid [[thread_position_in_grid]]) {
    out[gid] = a.b[(gid * 5 + 3) & 7][gid & 3];
}
// the index comes out of a loop that each thread leaves at its own time
kernel void nu_loop(device uint *out [[buffer(0)]], array<texture2d<uint>, 8> tex [[texture(0)]],
                    uint gid [[thread_position_in_grid]]) {
    uint i = 0, k = 0;
    while (true) {
        k = (i * 3 + 1) & 7;
        if (i == (gid & 5)) break;
        ++i;
    }
    out[gid] = tex[k].read(uint2(0, 0)).x;
}

// ---- products above 24 bits ----
kernel void mul_addr(device uint *out [[buffer(0)]], device const uint *in [[buffer(1)]],
                     uint gid [[thread_position_in_grid]]) {
    uint i = gid + in[0];          // in[0] > 2^24
    uint j = i * 4097u;
    out[(j >> 22) + gid * 1024u] = 0xabc00000u + gid;
}
kernel void mul_value(device uint *out [[buffer(0)]], device const uint *in [[buffer(1)]],
                      uint gid [[thread_position_in_grid]]) {
    uint x = in[gid], y = in[gid + 64];
    out[gid] = x * y + x * 3000u + (gid + in[128]) * 12345u;
}
kernel void gid_over24(device uint *out [[buffer(0)]], uint gid [[thread_position_in_grid]]) {
    if (gid >= 16777216u) out[gid - 16777216u] = gid;
}
kernel void gid_over16(device uint *out [[buffer(0)]], uint gid [[thread_position_in_grid]]) {
    if (gid >= 70000u) out[gid - 70000u] = gid;
}

// ---- unrolled loops with several exits, and sin, sqrt and reciprocals in them ----
kernel void loop_sum(device float *out [[buffer(0)]], device const float *in [[buffer(1)]],
                     constant uint &n [[buffer(2)]], uint gid [[thread_position_in_grid]]) {
    float a = 0.0, b = 1.0, c = 0.0;
    for (uint i = 0; i < n + (gid & 7); ++i) {
        float v = in[i];
        a += sin(v);
        b *= 1.0 + 0.01 * sqrt(v);
        c += v > 2.0 ? 1.0 / v : 0.0;
    }
    out[gid * 3] = a; out[gid * 3 + 1] = b; out[gid * 3 + 2] = c;
}
kernel void loop_step(device float *out [[buffer(0)]], device const float *in [[buffer(1)]],
                      constant uint &n [[buffer(2)]], uint gid [[thread_position_in_grid]]) {
    float a = 0.0, b = 0.0;
    uint last = 0;
    for (uint i = gid & 3; i < n + (gid & 15); i += 4) {
        float v = in[i];
        a += sqrt(v); b += sin(v); last = i;
    }
    out[gid * 3] = a; out[gid * 3 + 1] = b; out[gid * 3 + 2] = float(last);
}
kernel void loop_do(device float *out [[buffer(0)]], device const float *in [[buffer(1)]],
                    constant uint &n [[buffer(2)]], uint gid [[thread_position_in_grid]]) {
    float a = 0.0, b = 0.0;
    uint i = 0, end = 1 + (gid & 15) + n;
    do {
        float v = in[i];
        a += sqrt(v); b += v > 3.0 ? 1.0 / sqrt(v) : sin(v);
    } while (++i != end);
    out[gid * 3] = a; out[gid * 3 + 1] = b; out[gid * 3 + 2] = float(i);
}
kernel void loop_two(device float *out [[buffer(0)]], device const float *in [[buffer(1)]],
                     constant uint &n [[buffer(2)]], uint gid [[thread_position_in_grid]]) {
    float a = 0.0, b = 0.0;
    for (uint i = 0; i < n; ++i) a += sin(in[i]);
    for (uint i = 0; i < n + (gid & 3); ++i) b += sqrt(in[i]);
    uint i = 0;
    for (; i < 64; ++i) { if (in[i] > float(gid % 17)) break; }
    out[gid * 3] = a; out[gid * 3 + 1] = b; out[gid * 3 + 2] = float(i);
}

// ---- a state machine whose variables have no value before the first round ----
kernel void undef_state(device float *out [[buffer(0)]], device const float *in [[buffer(1)]],
                        constant uint &n [[buffer(2)]], uint gid [[thread_position_in_grid]]) {
    float prev, never0, never1;    // no first value, on purpose
    float acc = 0.0;
    uint state = 0;
    for (uint i = 0; i < n + (gid & 3); ++i) {
        float t = (i & 1) ? never0 : never1;
        never0 = never1; never1 = t;
        if (state == 0) { prev = in[i]; state = 1; }
        else { acc += prev; prev = in[i]; state = (i & 4) ? 0 : 1; }
    }
    out[gid] = acc + clamp(never0, 0.0f, 0.0f);
}

// ---- subnormal half numbers ----
kernel void half_div(device float *out [[buffer(0)]], device const half *in [[buffer(1)]],
                     uint gid [[thread_position_in_grid]]) {
    half x = in[gid * 2], d = in[gid * 2 + 1];
    half q = x / d;
    out[gid] = float(q);
}
kernel void half_prod_div(device float *out [[buffer(0)]], device const half *in [[buffer(1)]],
                          uint gid [[thread_position_in_grid]]) {
    half a = in[gid * 4], b = in[gid * 4 + 1], c = in[gid * 4 + 2], s = in[gid * 4 + 3];
    out[gid] = float((a * s) / (b * s - c * s));
}
kernel void half_smooth(device float *out [[buffer(0)]], device const half *in [[buffer(1)]],
                        uint gid [[thread_position_in_grid]]) {
    half age = in[gid * 3], r = in[gid * 3 + 1], d = in[gid * 3 + 2];
    half scale = age < 0.1h ? 0.0001h : 0.7h;
    out[gid] = float(smoothstep((r + 0.08h) * scale, (r + 0.04h) * scale, d));
}
)MSL";

struct Ctx {
    id<MTLDevice> dev;
    id<MTLLibrary> lib;
    id<MTLCommandQueue> q;
    id<MTLComputePipelineState> pso(const char *fn) {
        NSError *e = nil;
        id<MTLFunction> f = [lib newFunctionWithName:@(fn)];
        if (!f) fail(std::string("no function ") + fn);
        id<MTLComputePipelineState> p = [dev newComputePipelineStateWithFunction:f error:&e];
        if (!p) fail(std::string("pipeline ") + e.localizedDescription.UTF8String);
        return p;
    }
    id<MTLBuffer> buf(size_t n) {
        id<MTLBuffer> b = [dev newBufferWithLength:n options:MTLResourceStorageModeShared];
        memset(b.contents, 0, n);
        return b;
    }
    void run(void (^enc)(id<MTLComputeCommandEncoder>)) {
        id<MTLCommandBuffer> cb = [q commandBuffer];
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        enc(e);
        [e endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.status != MTLCommandBufferStatusCompleted)
            fail(std::string("command buffer ") + (cb.error.localizedDescription.UTF8String ?: "?"));
    }
};

static std::string fmt(const char *f, ...) __attribute__((format(printf, 1, 2)));
static std::string fmt(const char *f, ...) {
    char b[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    return b;
}
static void expectU(const uint32_t *got, const std::vector<uint32_t> &want) {
    size_t bad = 0, first = 0;
    for (size_t i = 0; i < want.size(); ++i)
        if (got[i] != want[i] && !bad++) first = i;
    if (bad) fail(fmt("%zu of %zu wrong, number %zu is %u, not %u", bad, want.size(), first, got[first], want[first]));
}
static void expectF(const float *got, const std::vector<float> &want, float tol = 2e-3f) {
    size_t bad = 0, first = 0;
    for (size_t i = 0; i < want.size(); ++i)
        if (!(std::fabs(got[i] - want[i]) <= tol * std::max(1.0f, std::fabs(want[i]))) && !bad++) first = i;
    if (bad) fail(fmt("%zu of %zu wrong, number %zu is %g, not %g", bad, want.size(), first, got[first], want[first]));
}

static NSArray<id<MTLTexture>> *makeTex(Ctx &c, bool writable, NSUInteger w) {
    NSMutableArray *a = [NSMutableArray array];
    for (uint32_t i = 0; i < 8; ++i) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint
                                                                                    width:w height:1 mipmapped:NO];
        d.usage = writable ? MTLTextureUsageShaderWrite : MTLTextureUsageShaderRead;
        d.storageMode = MTLStorageModeShared;
        id<MTLTexture> t = [c.dev newTextureWithDescriptor:d];
        std::vector<uint32_t> v(w, 1000 + i * 111);
        [t replaceRegion:MTLRegionMake2D(0, 0, w, 1) mipmapLevel:0 withBytes:v.data() bytesPerRow:w * 4];
        [a addObject:t];
    }
    return a;
}

// mode 0: textures in an argument buffer, 1: a bound texture array
static void nuTex(Ctx &c, const char *fn, int mode, uint32_t (^idx)(uint32_t)) {
    auto p = c.pso(fn);
    NSArray<id<MTLTexture>> *tex = makeTex(c, false, 1);
    const uint32_t n = 256;
    id<MTLBuffer> out = c.buf(n * 4), args = nil;
    if (mode == 0) {
        id<MTLArgumentEncoder> ae = [[c.lib newFunctionWithName:@(fn)] newArgumentEncoderWithBufferIndex:1];
        args = c.buf(ae.encodedLength);
        [ae setArgumentBuffer:args offset:0];
        for (int i = 0; i < 8; ++i) [ae setTexture:tex[i] atIndex:i];
    }
    c.run(^(id<MTLComputeCommandEncoder> e) {
        [e setComputePipelineState:p];
        [e setBuffer:out offset:0 atIndex:0];
        if (args) [e setBuffer:args offset:0 atIndex:1];
        for (int i = 0; i < 8; ++i) {
            if (args) [e useResource:tex[i] usage:MTLResourceUsageRead];
            else [e setTexture:tex[i] atIndex:i];
        }
        [e dispatchThreads:MTLSizeMake(n, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
    });
    std::vector<uint32_t> want(n);
    for (uint32_t g = 0; g < n; ++g) want[g] = 1000 + idx(g) * 111;
    expectU((const uint32_t *)out.contents, want);
}

static void c_argtex(Ctx &c) { nuTex(c, "nu_argtex", 0, ^(uint32_t g) { return (g * 5 + 3) & 7; }); }
static void c_bindtex(Ctx &c) { nuTex(c, "nu_bindtex", 1, ^(uint32_t g) { return (g * 5 + 3) & 7; }); }
static void c_sample(Ctx &c) { nuTex(c, "nu_sample", 0, ^(uint32_t g) { return (g * 3 + 1) & 7; }); }
static void c_loopidx(Ctx &c) { nuTex(c, "nu_loop", 1, ^(uint32_t g) { return ((g & 5) * 3 + 1) & 7; }); }

static void c_write(Ctx &c) {
    auto p = c.pso("nu_write");
    NSArray<id<MTLTexture>> *tex = makeTex(c, true, 32);
    c.run(^(id<MTLComputeCommandEncoder> e) {
        [e setComputePipelineState:p];
        for (int i = 0; i < 8; ++i) [e setTexture:tex[i] atIndex:i];
        [e dispatchThreads:MTLSizeMake(256, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
    });
    std::vector<uint32_t> got(256), want(256);
    for (uint32_t i = 0; i < 8; ++i) {
        uint32_t row[32];
        [tex[i] getBytes:row bytesPerRow:128 fromRegion:MTLRegionMake2D(0, 0, 32, 1) mipmapLevel:0];
        for (uint32_t x = 0; x < 32; ++x) {
            got[x * 8 + i] = row[x];
            want[x * 8 + i] = 5000 + x * 8 + i;
        }
    }
    expectU(got.data(), want);
}

static void c_argbuf(Ctx &c) {
    auto p = c.pso("nu_argbuf");
    NSMutableArray<id<MTLBuffer>> *bufs = [NSMutableArray array];
    id<MTLArgumentEncoder> ae = [[c.lib newFunctionWithName:@"nu_argbuf"] newArgumentEncoderWithBufferIndex:1];
    id<MTLBuffer> args = c.buf(ae.encodedLength), out = c.buf(1024);
    [ae setArgumentBuffer:args offset:0];
    for (uint32_t i = 0; i < 8; ++i) {
        id<MTLBuffer> b = c.buf(16);
        for (uint32_t k = 0; k < 4; ++k) ((uint32_t *)b.contents)[k] = i * 100 + k;
        [bufs addObject:b];
        [ae setBuffer:b offset:0 atIndex:i];
    }
    c.run(^(id<MTLComputeCommandEncoder> e) {
        [e setComputePipelineState:p];
        [e setBuffer:out offset:0 atIndex:0];
        [e setBuffer:args offset:0 atIndex:1];
        for (id<MTLBuffer> b in bufs) [e useResource:b usage:MTLResourceUsageRead];
        [e dispatchThreads:MTLSizeMake(256, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
    });
    std::vector<uint32_t> want(256);
    for (uint32_t g = 0; g < 256; ++g) want[g] = ((g * 5 + 3) & 7) * 100 + (g & 3);
    expectU((const uint32_t *)out.contents, want);
}

static void c_mul_addr(Ctx &c) {
    auto p = c.pso("mul_addr");
    id<MTLBuffer> in = c.buf(4), out = c.buf(64 * 1024 * 4);
    ((uint32_t *)in.contents)[0] = 0x01000005u;
    c.run(^(id<MTLComputeCommandEncoder> e) {
        [e setComputePipelineState:p];
        [e setBuffer:out offset:0 atIndex:0];
        [e setBuffer:in offset:0 atIndex:1];
        [e dispatchThreads:MTLSizeMake(64, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
    });
    std::vector<uint32_t> want(64 * 1024, 0);
    for (uint32_t g = 0; g < 64; ++g) want[(((g + 0x01000005u) * 4097u) >> 22) + g * 1024] = 0xabc00000u + g;
    expectU((const uint32_t *)out.contents, want);
}

static void c_mul_value(Ctx &c) {
    auto p = c.pso("mul_value");
    id<MTLBuffer> in = c.buf(129 * 4), out = c.buf(64 * 4);
    uint32_t *v = (uint32_t *)in.contents;
    for (uint32_t i = 0; i < 64; ++i) {
        v[i] = 0x01000001u * (i + 1) + 0x00800000u;
        v[i + 64] = 0x02000003u + i * 977;
    }
    v[128] = 0x03000007u;
    c.run(^(id<MTLComputeCommandEncoder> e) {
        [e setComputePipelineState:p];
        [e setBuffer:out offset:0 atIndex:0];
        [e setBuffer:in offset:0 atIndex:1];
        [e dispatchThreads:MTLSizeMake(64, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
    });
    std::vector<uint32_t> want(64);
    for (uint32_t g = 0; g < 64; ++g) want[g] = v[g] * v[g + 64] + v[g] * 3000u + (g + v[128]) * 12345u;
    expectU((const uint32_t *)out.contents, want);
}

static void c_gid24(Ctx &c) {
    auto p = c.pso("gid_over24");
    id<MTLBuffer> out = c.buf(64 * 4);
    c.run(^(id<MTLComputeCommandEncoder> e) {
        [e setComputePipelineState:p];
        [e setBuffer:out offset:0 atIndex:0];
        [e dispatchThreadgroups:MTLSizeMake(16777216 + 64, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
    });
    std::vector<uint32_t> want(64);
    for (uint32_t g = 0; g < 64; ++g) want[g] = 16777216u + g;
    expectU((const uint32_t *)out.contents, want);
}

static void c_gid16(Ctx &c) {
    auto p = c.pso("gid_over16");
    id<MTLBuffer> out = c.buf(64 * 4);
    c.run(^(id<MTLComputeCommandEncoder> e) {
        [e setComputePipelineState:p];
        [e setBuffer:out offset:0 atIndex:0];
        [e dispatchThreadgroups:MTLSizeMake(70000 + 64, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
    });
    std::vector<uint32_t> want(64);
    for (uint32_t g = 0; g < 64; ++g) want[g] = 70000u + g;
    expectU((const uint32_t *)out.contents, want);
}

typedef void (^LoopRef)(uint32_t gid, uint32_t n, const float *in, float *o3);
static void loopCase(Ctx &c, const char *fn, LoopRef ref) {
    auto p = c.pso(fn);
    id<MTLBuffer> in = c.buf(256 * 4);
    float *v = (float *)in.contents;
    for (int i = 0; i < 256; ++i) v[i] = 0.25f + float((i * 7) % 23) * 0.5f;
    // n is 0 to 9, 13 and 32: every remainder of the unrolling
    for (uint32_t n : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 13u, 32u}) {
        id<MTLBuffer> out = c.buf(128 * 3 * 4);
        c.run(^(id<MTLComputeCommandEncoder> e) {
            [e setComputePipelineState:p];
            [e setBuffer:out offset:0 atIndex:0];
            [e setBuffer:in offset:0 atIndex:1];
            [e setBytes:&n length:4 atIndex:2];
            [e dispatchThreads:MTLSizeMake(128, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        });
        std::vector<float> want(128 * 3);
        for (uint32_t g = 0; g < 128; ++g) ref(g, n, v, &want[g * 3]);
        expectF((const float *)out.contents, want);
    }
}
static void c_loop_sum(Ctx &c) {
    loopCase(c, "loop_sum", ^(uint32_t g, uint32_t n, const float *in, float *o) {
        float a = 0, b = 1, cc = 0;
        for (uint32_t i = 0; i < n + (g & 7); ++i) {
            float x = in[i];
            a += sinf(x); b *= 1.0f + 0.01f * sqrtf(x); cc += x > 2.0f ? 1.0f / x : 0.0f;
        }
        o[0] = a; o[1] = b; o[2] = cc;
    });
}
static void c_loop_step(Ctx &c) {
    loopCase(c, "loop_step", ^(uint32_t g, uint32_t n, const float *in, float *o) {
        float a = 0, b = 0; uint32_t last = 0;
        for (uint32_t i = g & 3; i < n + (g & 15); i += 4) { a += sqrtf(in[i]); b += sinf(in[i]); last = i; }
        o[0] = a; o[1] = b; o[2] = float(last);
    });
}
static void c_loop_do(Ctx &c) {
    loopCase(c, "loop_do", ^(uint32_t g, uint32_t n, const float *in, float *o) {
        float a = 0, b = 0; uint32_t i = 0, end = 1 + (g & 15) + n;
        do { float x = in[i]; a += sqrtf(x); b += x > 3.0f ? 1.0f / sqrtf(x) : sinf(x); } while (++i != end);
        o[0] = a; o[1] = b; o[2] = float(i);
    });
}
static void c_loop_two(Ctx &c) {
    loopCase(c, "loop_two", ^(uint32_t g, uint32_t n, const float *in, float *o) {
        float a = 0, b = 0;
        for (uint32_t i = 0; i < n; ++i) a += sinf(in[i]);
        for (uint32_t i = 0; i < n + (g & 3); ++i) b += sqrtf(in[i]);
        uint32_t i = 0;
        for (; i < 64; ++i) if (in[i] > float(g % 17)) break;
        o[0] = a; o[1] = b; o[2] = float(i);
    });
}

static void c_undef(Ctx &c) {
    auto p = c.pso("undef_state");
    id<MTLBuffer> in = c.buf(256 * 4);
    float *v = (float *)in.contents;
    for (int i = 0; i < 256; ++i) v[i] = float(i % 13) + 1.0f;
    for (uint32_t n : {1u, 2u, 7u, 16u, 41u}) {
        id<MTLBuffer> out = c.buf(128 * 4);
        c.run(^(id<MTLComputeCommandEncoder> e) {
            [e setComputePipelineState:p];
            [e setBuffer:out offset:0 atIndex:0];
            [e setBuffer:in offset:0 atIndex:1];
            [e setBytes:&n length:4 atIndex:2];
            [e dispatchThreads:MTLSizeMake(128, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        });
        std::vector<float> want(128);
        for (uint32_t g = 0; g < 128; ++g) {
            float prev = 0, acc = 0; uint32_t state = 0;
            for (uint32_t i = 0; i < n + (g & 3); ++i) {
                if (state == 0) { prev = v[i]; state = 1; }
                else { acc += prev; prev = v[i]; state = (i & 4) ? 0 : 1; }
            }
            want[g] = acc;
        }
        expectF((const float *)out.contents, want);
    }
}

static void halfCase(Ctx &c, const char *fn, const std::vector<__fp16> &data, const std::vector<float> &want) {
    auto p = c.pso(fn);
    const NSUInteger n = want.size();
    id<MTLBuffer> in = c.buf(data.size() * 2), out = c.buf(n * 4);
    memcpy(in.contents, data.data(), data.size() * 2);
    c.run(^(id<MTLComputeCommandEncoder> e) {
        [e setComputePipelineState:p];
        [e setBuffer:out offset:0 atIndex:0];
        [e setBuffer:in offset:0 atIndex:1];
        [e dispatchThreads:MTLSizeMake(n, 1, 1) threadsPerThreadgroup:MTLSizeMake(n, 1, 1)];
    });
    expectF((const float *)out.contents, want, 2e-2f);
}
static void c_half_div(Ctx &c) {
    // the divisor itself is subnormal, read from a buffer
    std::vector<__fp16> d;
    std::vector<float> w;
    for (int k = 15; k <= 22; ++k) {
        d.push_back((__fp16)ldexpf(1.0f, 4 - k));       // x
        d.push_back((__fp16)ldexpf(1.0f, -k));          // d: 2^-15 to 2^-22
        w.push_back(16.0f);
    }
    halfCase(c, "half_div", d, w);
}
static void c_half_prod(Ctx &c) {
    // (a*s)/(b*s - c*s): the products and the difference are subnormal
    std::vector<__fp16> d;
    std::vector<float> w;
    for (int k = 0; k < 8; ++k) {
        float a = 0.5f, b = 0.25f + 0.0625f * k, cc = 0.125f, s = ldexpf(1.0f, -14);
        d.insert(d.end(), {(__fp16)a, (__fp16)b, (__fp16)cc, (__fp16)s});
        w.push_back(a / (b - cc));
    }
    halfCase(c, "half_prod_div", d, w);
}
static void c_half_smooth(Ctx &c) {
    // both edges are subnormal after the product with 0.0001h, and e0 > e1; for d=1 Apple gives 0, flushed edges give 1
    std::vector<__fp16> d;
    std::vector<float> w;
    for (int k = 0; k < 8; ++k) {
        d.insert(d.end(), {(__fp16)0.05f, (__fp16)(0.01f * k), (__fp16)1.0f});
        w.push_back(0.0f);
    }
    halfCase(c, "half_smooth", d, w);
}

struct Case { const char *name; void (*fn)(Ctx &); };
static const Case kCases[] = {
    {"nonuniform-argbuf-texture", c_argtex},   {"nonuniform-bound-texture-array", c_bindtex},
    {"nonuniform-sample", c_sample},           {"nonuniform-loop-exit-index", c_loopidx},
    {"nonuniform-texture-write", c_write},     {"argbuf-buffer-per-thread", c_argbuf},
    {"mul-over24-address", c_mul_addr},        {"mul-over24-value", c_mul_value},
    {"gid-over24", c_gid24},                   {"gid-over16", c_gid16},
    {"loop-multi-liveout-sin-sqrt", c_loop_sum},
    {"loop-step4", c_loop_step},               {"loop-do-while-ne", c_loop_do},
    {"loop-siblings-break", c_loop_two},       {"undef-state-machine", c_undef},
    {"half-div-subnormal", c_half_div},        {"half-product-div", c_half_prod},
    {"half-smoothstep", c_half_smooth},
};
static const int kN = sizeof(kCases) / sizeof(kCases[0]);

static int runCase(int i) {
    @autoreleasepool {
        gName = kCases[i].name;
        Ctx c;
        c.dev = MTLCreateSystemDefaultDevice();
        if (!c.dev) fail("no Metal device");
        NSError *e = nil;
        c.lib = [c.dev newLibraryWithSource:@(kSrc) options:nil error:&e];
        if (!c.lib) fail(std::string("compile ") + e.localizedDescription.UTF8String);
        c.q = [c.dev newCommandQueue];
        kCases[i].fn(c);
        printf("PASS %s\n", gName);
        fflush(stdout);
        return 0;
    }
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--list")) {
        for (int i = 0; i < kN; ++i) printf("%d %s\n", i, kCases[i].name);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "--case")) {
        int i = atoi(argv[2]);
        return (i >= 0 && i < kN) ? runCase(i) : 2;
    }
    char self[4096];
    uint32_t sz = sizeof self;
    _NSGetExecutablePath(self, &sz);
    int failures = 0;
    for (int i = 0; i < kN; ++i) {
        std::string n = std::to_string(i);
        char *av[] = {self, (char *)"--case", (char *)n.c_str(), nullptr};
        pid_t pid;
        if (posix_spawn(&pid, self, nullptr, nullptr, av, environ)) {
            printf("FAIL %s: spawn\n", kCases[i].name);
            ++failures;
            continue;
        }
        int st = 0, waited = 0;
        while (waitpid(pid, &st, WNOHANG) == 0) {
            if (++waited > 2000) {
                kill(pid, SIGKILL);
                waitpid(pid, &st, 0);
                printf("FAIL %s: more than 20 s\n", kCases[i].name);
                break;
            }
            usleep(10000);
        }
        if (waited > 2000) ++failures;
        else if (WIFSIGNALED(st)) {
            printf("FAIL %s: signal %d\n", kCases[i].name, WTERMSIG(st));
            ++failures;
        } else if (WEXITSTATUS(st)) ++failures;
        fflush(stdout);
    }
    printf("failures=%d/%d\n", failures, kN);
    return failures ? 1 : 0;
}
