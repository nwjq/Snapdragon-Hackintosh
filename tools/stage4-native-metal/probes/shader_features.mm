// SPDX-License-Identifier: MIT
// Shaders the compiler used to refuse: float atomics, function names above 255 bytes, sinpi and its relatives, quadgroup
// and simdgroup positions, broadcasts and shuffles next to simdgroup matrices, empty inline assembly, old language versions.
// Apple's compiler takes no atomic_float in threadgroup memory, no minimum or maximum of atomic_float and no
// threads_per_quadgroup, so those three are only in the unit tests of the shader compiler.
// xcrun clang++ -std=c++20 -O1 -fobjc-arc -target arm64-apple-macos27.0 -framework Metal -framework Foundation
//   shader_features.mm -o shader_features && codesign -f -s - shader_features
// Every case runs in its own child process (20 s limit). --list names them, --case N runs one in this process.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

extern char **environ;

static id<MTLDevice> dev;
static id<MTLCommandQueue> queue;
static const char *gName = "";

[[noreturn]] static void fail(NSString *what) {
    printf("FAIL %s: %s\n", gName, what.UTF8String);
    fflush(stdout);
    _exit(1);
}

static id<MTLLibrary> library(const std::string &src, MTLLanguageVersion ver = MTLLanguageVersion3_1) {
    MTLCompileOptions *o = [MTLCompileOptions new];
    o.languageVersion = ver;
    o.mathMode = MTLMathModeSafe;
    NSError *e = nil;
    id<MTLLibrary> l = [dev newLibraryWithSource:@(src.c_str()) options:o error:&e];
    if (!l) fail([NSString stringWithFormat:@"compile %@", e.localizedDescription]);
    return l;
}

static id<MTLComputePipelineState> pipeline(id<MTLLibrary> l, NSString *fn) {
    id<MTLFunction> f = [l newFunctionWithName:fn];
    if (!f) fail(@"no function");
    NSError *e = nil;
    id<MTLComputePipelineState> p = [dev newComputePipelineStateWithFunction:f error:&e];
    if (!p) fail([NSString stringWithFormat:@"pipeline %@", e.localizedDescription]);
    return p;
}

static id<MTLBuffer> buffer(size_t n) {
    id<MTLBuffer> b = [dev newBufferWithLength:n options:MTLResourceStorageModeShared];
    memset(b.contents, 0, n);
    return b;
}

static void run(id<MTLComputePipelineState> p, std::initializer_list<id<MTLBuffer>> bufs,
                NSUInteger threads, NSUInteger group, size_t tgBytes = 0, id<MTLTexture> tex = nil) {
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
    [enc setComputePipelineState:p];
    NSUInteger i = 0;
    for (id<MTLBuffer> b : bufs) [enc setBuffer:b offset:0 atIndex:i++];
    if (tgBytes) [enc setThreadgroupMemoryLength:tgBytes atIndex:0];
    if (tex) [enc setTexture:tex atIndex:0];
    [enc dispatchThreads:MTLSizeMake(threads, 1, 1) threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
    [enc endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status != MTLCommandBufferStatusCompleted)
        fail([NSString stringWithFormat:@"command buffer status %d %@", (int)cb.status, cb.error.localizedDescription]);
}

#define HDR "#include <metal_stdlib>\nusing namespace metal;\n"

// ---------- float atomics ----------
static void atomicDeviceAddSub() {
    auto l = library(HDR R"(
kernel void k(device atomic_float *a [[buffer(0)]], uint t [[thread_position_in_grid]]) {
    atomic_fetch_add_explicit(&a[0], 1.0f, memory_order_relaxed);
    atomic_fetch_sub_explicit(&a[1], 0.5f, memory_order_relaxed);
    atomic_fetch_add_explicit(&a[2 + (t & 7)], float(t & 3), memory_order_relaxed);
})");
    auto b = buffer(64 * 4);
    run(pipeline(l, @"k"), {b}, 16384, 64);
    const float *r = (const float *)b.contents;
    if (r[0] != 16384.0f) fail([NSString stringWithFormat:@"add=%f, not 16384", r[0]]);
    if (r[1] != -8192.0f) fail([NSString stringWithFormat:@"sub=%f, not -8192", r[1]]);
    for (int i = 0; i < 8; ++i) {
        float want = 2048.0f * (i & 3);
        if (r[2 + i] != want) fail([NSString stringWithFormat:@"slot %d=%f, not %f", i, r[2 + i], want]);
    }
}

static void atomicReturnValues() {
    auto l = library(HDR R"(
kernel void k(device atomic_float *a [[buffer(0)]], device float *out [[buffer(1)]],
              uint t [[thread_position_in_grid]]) {
    out[t] = atomic_fetch_add_explicit(&a[0], 1.0f, memory_order_relaxed);
})");
    auto a = buffer(16), o = buffer(4096 * 4);
    run(pipeline(l, @"k"), {a, o}, 4096, 64);
    std::vector<char> seen(4096, 0);
    const float *r = (const float *)o.contents;
    for (int i = 0; i < 4096; ++i) {
        int v = (int)r[i];
        if (v < 0 || v >= 4096 || (float)v != r[i] || seen[v]) fail([NSString stringWithFormat:@"old value twice or out of range, out[%d]=%f", i, r[i]]);
        seen[v] = 1;
    }
}

static void atomicExchangeCas() {
    auto l = library(HDR R"(
kernel void k(device atomic_float *a [[buffer(0)]], uint t [[thread_position_in_grid]]) {
    float e = atomic_load_explicit(&a[0], memory_order_relaxed);
    while (!atomic_compare_exchange_weak_explicit(&a[0], &e, e + 2.0f, memory_order_relaxed, memory_order_relaxed)) {}
    if (t == 0) atomic_exchange_explicit(&a[1], 7.5f, memory_order_relaxed);
})");
    auto b = buffer(16);
    run(pipeline(l, @"k"), {b}, 1024, 64);
    const float *r = (const float *)b.contents;
    if (r[0] != 2048.0f || r[1] != 7.5f) fail([NSString stringWithFormat:@"cas=%f xchg=%f", r[0], r[1]]);
}

// ---------- long function names ----------
static void longName(size_t len) {
    std::string n = "k_";
    while (n.size() < len) n += "abcdefghij";
    n.resize(len);
    auto l = library(std::string(HDR) + "kernel void " + n +
                     "(device uint *o [[buffer(0)]], uint t [[thread_position_in_grid]]) { o[t] = t * 3 + 1; }\n");
    NSString *ns = @(n.c_str());
    if (![l.functionNames containsObject:ns])
        fail([NSString stringWithFormat:@"not listed, %lu bytes; the first one listed has %lu", (unsigned long)len, (unsigned long)l.functionNames.firstObject.length]);
    auto o = buffer(64 * 4);
    run(pipeline(l, ns), {o}, 64, 64);
    const uint32_t *r = (const uint32_t *)o.contents;
    for (uint32_t i = 0; i < 64; ++i)
        if (r[i] != i * 3 + 1) fail([NSString stringWithFormat:@"o[%u]=%u", i, r[i]]);
}

// ---------- mathematics ----------
static const int kN = 256;
static std::vector<float> mathInputs() {
    std::vector<float> v(kN);
    for (int i = 0; i < kN; ++i) v[i] = (i - 128) * 0.0469f + 0.013f;
    v[0] = 1000.25f; v[1] = -777.75f; v[2] = 0.0f; v[3] = 1.0f; v[4] = -2.5f;
    return v;
}

static void mathCase(const std::string &type, const std::string &expr,
                     std::function<double(double)> ref, double tol, bool tanFilter = false) {
    auto l = library(std::string(HDR) + "kernel void k(device const float *in [[buffer(0)]], device float *o [[buffer(1)]], uint t [[thread_position_in_grid]]) {\n" +
                     type + " x = " + type + "(in[t]);\n o[t] = float(" + expr + "); }\n");
    auto in = buffer(kN * 4), o = buffer(kN * 4);
    auto v = mathInputs();
    if (type == "half") for (auto &x : v) x = (float)(__fp16)(fabsf(x) > 100 ? 1.25f : x);
    memcpy(in.contents, v.data(), kN * 4);
    run(pipeline(l, @"k"), {in, o}, kN, 64);
    const float *r = (const float *)o.contents;
    for (int i = 0; i < kN; ++i) {
        if (tanFilter && fabs(cos(M_PI * (double)v[i])) < 0.2) continue;
        double want = ref(v[i]);
        double err = fabs((double)r[i] - want);
        if (!(err <= tol * std::max(1.0, fabs(want))))
            fail([NSString stringWithFormat:@"x=%g gives %g, not %g", v[i], r[i], want]);
    }
}

static double sinpiRef(double x) { return sin(M_PI * fmod(x, 2.0)); }
static double cospiRef(double x) { return cos(M_PI * fmod(x, 2.0)); }
static double tanpiRef(double x) { return sinpiRef(x) / cospiRef(x); }

static void sincosModfVector() {
    auto l = library(HDR R"(
kernel void k(device const float4 *in [[buffer(0)]], device float4 *o [[buffer(1)]], uint t [[thread_position_in_grid]]) {
    float4 c, ip;
    float4 s = sincos(in[t], c);
    float4 fr = modf(in[t], ip);
    o[t * 4 + 0] = s; o[t * 4 + 1] = c; o[t * 4 + 2] = fr; o[t * 4 + 3] = ip;
})");
    auto in = buffer(kN * 4), o = buffer(kN * 16);
    auto v = mathInputs();
    v[0] = 5.75f; v[1] = -5.75f; v[5] = INFINITY; v[6] = -INFINITY;
    memcpy(in.contents, v.data(), kN * 4);
    run(pipeline(l, @"k"), {in, o}, kN / 4, 64);
    const float *r = (const float *)o.contents;
    for (int i = 0; i < kN; ++i) {
        float x = v[i];
        int q = i / 4, c = i % 4;
        float s = r[q * 16 + c], cs = r[q * 16 + 4 + c], fr = r[q * 16 + 8 + c], ip = r[q * 16 + 12 + c];
        if (std::isfinite(x)) {
            if (!(fabs(s - sin((double)x)) < 2e-3 && fabs(cs - cos((double)x)) < 2e-3))
                fail([NSString stringWithFormat:@"sincos x=%g gives %g %g", x, s, cs]);
            if (fr != x - truncf(x) || ip != truncf(x)) fail([NSString stringWithFormat:@"modf x=%g gives %g %g", x, fr, ip]);
        } else if (fr != 0.0f || ip != x) {
            fail([NSString stringWithFormat:@"modf x=%g gives %g %g", x, fr, ip]);
        }
    }
}

// ---------- quadgroup and simdgroup positions ----------
static void quadgroup() {
    auto l = library(HDR R"(
kernel void k(device uint4 *o [[buffer(0)]], device uint *sum [[buffer(1)]],
              uint t [[thread_index_in_threadgroup]], uint g [[threadgroup_position_in_grid]],
              uint ql [[thread_index_in_quadgroup]], uint qi [[quadgroup_index_in_threadgroup]],
              uint qc [[quadgroups_per_threadgroup]]) {
    o[g * 64 + t] = uint4(ql, qi, 4, qc);
    sum[g * 64 + t] = quad_sum(t);
})");
    auto o = buffer(256 * 16), s = buffer(256 * 4);
    run(pipeline(l, @"k"), {o, s}, 256, 64);
    const uint32_t *r = (const uint32_t *)o.contents, *sm = (const uint32_t *)s.contents;
    for (int g = 0; g < 4; ++g) {
        uint32_t want[16] = {}; int cnt[16][4] = {};
        for (int t = 0; t < 64; ++t) {
            const uint32_t *v = r + (g * 64 + t) * 4;
            if (v[0] >= 4 || v[1] >= 16 || v[2] != 4 || v[3] != 16)
                fail([NSString stringWithFormat:@"t=%d lane=%u idx=%u size=%u count=%u", t, v[0], v[1], v[2], v[3]]);
            cnt[v[1]][v[0]]++; want[v[1]] += t;
        }
        for (int q = 0; q < 16; ++q) for (int j = 0; j < 4; ++j)
            if (cnt[q][j] != 1) fail([NSString stringWithFormat:@"(quad %d, lane %d) %d times", q, j, cnt[q][j]]);
        for (int t = 0; t < 64; ++t)
            if (sm[g * 64 + t] != want[r[(g * 64 + t) * 4 + 1]])
                fail([NSString stringWithFormat:@"t=%d quad_sum=%u does not match the quadgroup, it should be %u", t, sm[g * 64 + t], want[r[(g * 64 + t) * 4 + 1]]]);
    }
}

static void simdgroupSysvals() {
    auto l = library(HDR R"(
kernel void k(device uint4 *o [[buffer(0)]], uint t [[thread_index_in_threadgroup]],
              uint sl [[thread_index_in_simdgroup]], uint si [[simdgroup_index_in_threadgroup]],
              uint sn [[threads_per_simdgroup]], uint sc [[simdgroups_per_threadgroup]]) {
    o[t] = uint4(sl, si, sn, sc);
})");
    auto p = pipeline(l, @"k");
    NSUInteger w = p.maxTotalThreadsPerThreadgroup >= 256 ? 256 : 64;
    auto o = buffer(w * 16);
    run(p, {o}, w, w);
    const uint32_t *r = (const uint32_t *)o.contents;
    std::vector<char> seen(w * w, 0);
    for (NSUInteger t = 0; t < w; ++t) {
        const uint32_t *v = r + t * 4;
        if (v[2] == 0 || v[0] >= v[2] || v[1] >= v[3] || v[1] >= w || v[0] >= w || seen[v[1] * w + v[0]])
            fail([NSString stringWithFormat:@"t=%lu lane=%u idx=%u size=%u count=%u", (unsigned long)t, v[0], v[1], v[2], v[3]]);
        seen[v[1] * w + v[0]] = 1;
    }
}

// ---------- simd operations in a kernel with simdgroup matrices ----------
static void sgmShuffle() {
    auto l = library(HDR R"(
kernel void k(device const float *a [[buffer(0)]], device float *m [[buffer(1)]], device uint4 *o [[buffer(2)]],
              uint t [[thread_position_in_grid]], uint sl [[thread_index_in_simdgroup]],
              uint si [[simdgroup_index_in_threadgroup]], uint sn [[threads_per_simdgroup]]) {
    simdgroup_float8x8 x;
    simdgroup_load(x, a);
    simdgroup_store(x, m + si * 64);
    o[t] = uint4(simd_broadcast(t, ushort(5)), simd_shuffle(t, ushort(sl ^ 1)),
                 simd_shuffle_xor(t, ushort(3)), sn * 1000 + si * 32 + sl);
})");
    auto a = buffer(64 * 4), m = buffer(4 * 64 * 4), o = buffer(128 * 16);
    for (int i = 0; i < 64; ++i) ((float *)a.contents)[i] = i + 1;
    run(pipeline(l, @"k"), {a, m, o}, 128, 128);
    const uint32_t *r = (const uint32_t *)o.contents;
    for (uint32_t t = 0; t < 128; ++t) {
        const uint32_t *v = r + t * 4;
        uint32_t base = t & ~31u;
        if (v[3] != 32000 + t || v[0] != base + 5 || v[1] != (t ^ 1) || v[2] != (t ^ 3))
            fail([NSString stringWithFormat:@"t=%u bcast=%u shuffle=%u xor=%u sys=%u", t, v[0], v[1], v[2], v[3]]);
    }
    for (int i = 0; i < 128; ++i)
        if (((float *)m.contents)[i] != (i % 64) + 1) fail([NSString stringWithFormat:@"matrix m[%d]=%f", i, ((float *)m.contents)[i]]);
}

// ---------- old language versions ----------
static void oldAsmLoop(MTLLanguageVersion ver) {
    auto l = library(HDR R"(
kernel void k(device const uint *n [[buffer(0)]], device uint *o [[buffer(1)]], uint t [[thread_position_in_grid]]) {
    uint s = 0;
    for (uint i = 0; i < n[0] + (t & 3); ++i) { __asm__ volatile(""); s += i; }
    o[t] = s;
})", ver);
    auto n = buffer(16), o = buffer(64 * 4);
    *(uint32_t *)n.contents = 100;
    run(pipeline(l, @"k"), {n, o}, 64, 64);
    for (uint32_t t = 0; t < 64; ++t) {
        uint32_t c = 100 + (t & 3), want = c * (c - 1) / 2, got = ((uint32_t *)o.contents)[t];
        if (got != want) fail([NSString stringWithFormat:@"o[%u]=%u, not %u", t, got, want]);
    }
}

static void oldSample(MTLLanguageVersion ver) {
    auto l = library(HDR R"(
kernel void k(device float4 *o [[buffer(0)]], texture2d<float> tex [[texture(0)]], uint t [[thread_position_in_grid]]) {
    constexpr sampler s(filter::nearest, mip_filter::nearest);
    o[t] = float4(tex.sample(s, float2(0.5), level(float(t % 3))).x,
                  tex.sample(s, float2(0.5), level(1.0)).x,
                  tex.sample(s, float2(0.375), level(0.0), int2(1, 0)).x,
                  float(tex.get_width()));
})", ver);
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:4 height:4 mipmapped:YES];
    id<MTLTexture> tex = [dev newTextureWithDescriptor:d];
    for (int lv = 0; lv < 3; ++lv) {
        int w = 4 >> lv;
        float px[16];
        for (int i = 0; i < w * w; ++i) px[i] = lv * 100 + i;
        [tex replaceRegion:MTLRegionMake2D(0, 0, w, w) mipmapLevel:lv withBytes:px bytesPerRow:w * 4];
    }
    auto o = buffer(64 * 16);
    run(pipeline(l, @"k"), {o}, 64, 64, 0, tex);
    const float *r = (const float *)o.contents;
    const float lvl[3] = {10, 103, 200};  // uv 0.5 is the lower right texel
    for (int t = 0; t < 64; ++t) {
        const float *v = r + t * 4;
        if (v[0] != lvl[t % 3] || v[1] != lvl[1] || v[2] != 6 || v[3] != 4)
            fail([NSString stringWithFormat:@"t=%d %g %g %g %g", t, v[0], v[1], v[2], v[3]]);
    }
}

struct Case { const char *name; std::function<void()> fn; };
static std::vector<Case> cases() {
    return {
        {"atomic-float-add-sub", atomicDeviceAddSub},
        {"atomic-float-old-values", atomicReturnValues},
        {"atomic-float-exchange", atomicExchangeCas},
        {"name-300-bytes", [] { longName(300); }},
        {"name-1200-bytes", [] { longName(1200); }},
        {"name-5000-bytes", [] { longName(5000); }},
        {"sinpi-float", [] { mathCase("float", "sinpi(x)", sinpiRef, 2e-3); }},
        {"cospi-float", [] { mathCase("float", "cospi(x)", cospiRef, 2e-3); }},
        {"tanpi-float", [] { mathCase("float", "tanpi(x)", tanpiRef, 1e-2, true); }},
        {"sinpi-half", [] { mathCase("half", "sinpi(x)", sinpiRef, 1e-2); }},
        {"cospi-half", [] { mathCase("half", "cospi(x)", cospiRef, 1e-2); }},
        {"sincos-modf-float4", sincosModfVector},
        {"quadgroup-positions", quadgroup},
        {"simdgroup-positions", simdgroupSysvals},
        {"simdgroup-matrix-shuffle", sgmShuffle},
        {"empty-asm-3.1", [] { oldAsmLoop(MTLLanguageVersion3_1); }},
        {"empty-asm-2.0", [] { oldAsmLoop(MTLLanguageVersion2_0); }},
        {"sample-2.0", [] { oldSample(MTLLanguageVersion2_0); }},
        {"sample-2.2", [] { oldSample(MTLLanguageVersion2_2); }},
    };
}

int main(int argc, char **argv) {
    @autoreleasepool {
        auto all = cases();
        if (argc > 1 && !strcmp(argv[1], "--list")) {
            for (size_t i = 0; i < all.size(); ++i) printf("%zu %s\n", i, all[i].name);
            return 0;
        }
        if (argc > 2 && !strcmp(argv[1], "--case")) {
            size_t i = strtoul(argv[2], nullptr, 10);
            if (i >= all.size()) return 2;
            gName = all[i].name;
            dev = MTLCreateSystemDefaultDevice();
            if (!dev) fail(@"no Metal device");
            queue = [dev newCommandQueue];
            all[i].fn();
            printf("PASS %s\n", gName);
            return 0;
        }
        char self[4096];
        uint32_t sz = sizeof self;
        _NSGetExecutablePath(self, &sz);
        int failures = 0;
        for (size_t i = 0; i < all.size(); ++i) {
            std::string idx = std::to_string(i);
            char *av[] = {self, (char *)"--case", (char *)idx.c_str(), nullptr};
            fflush(stdout);
            pid_t pid = 0;
            if (posix_spawn(&pid, self, nullptr, nullptr, av, environ)) { printf("FAIL %s: spawn\n", all[i].name); ++failures; continue; }
            int st = 0;
            bool done = false;
            for (int ms = 0; ms < 20000; ms += 20) {
                if (waitpid(pid, &st, WNOHANG) == pid) { done = true; break; }
                usleep(20000);
            }
            if (!done) {
                kill(pid, SIGKILL);
                waitpid(pid, &st, 0);
                printf("FAIL %s: more than 20 s\n", all[i].name);
                ++failures;
            } else if (!WIFEXITED(st)) {
                printf("FAIL %s: signal %d\n", all[i].name, WTERMSIG(st));
                ++failures;
            } else if (WEXITSTATUS(st)) {
                ++failures;
            }
        }
        printf("failures=%d/%zu\n", failures, all.size());
        return failures ? 1 : 0;
    }
}
