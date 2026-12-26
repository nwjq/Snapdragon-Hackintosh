// SPDX-License-Identifier: MIT
// clang++ -std=c++20 -fobjc-arc -framework Metal -framework Foundation depth_mip_chain.mm -o depth_mip_chain
// Depth and stencil textures with several mip levels: clear every level to its own value, read and sample the
// whole chain in a shader, then draw into the left half of each level and check that nothing else moved.
// Weather asks for a 16x16 Depth32Float_Stencil8 with four levels at launch and quits when it gets nil.
// The last part renders with a depth texture and a separate stencil texture.
// Run once as is and once with NATIVE_METAL_FORCE_SYSMEM=1 to cover both render paths.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

static NSString *const kSource = @R"(
#include <metal_stdlib>
using namespace metal;
struct Expect { uint width, height, level, slice, split; float depthLeft, depthRight; uint stencilLeft, stencilRight; };
static void count(device atomic_uint *bad, uint kind, bool wrong) {
    if (wrong) atomic_fetch_add_explicit(&bad[kind], 1, memory_order_relaxed);
}
constexpr sampler texel(coord::normalized, filter::nearest, mip_filter::nearest, address::clamp_to_edge);
kernel void read_depth(depth2d<float> t [[texture(0)]], constant Expect &e [[buffer(0)]],
                       device atomic_uint *bad [[buffer(1)]], uint2 at [[thread_position_in_grid]]) {
    if (at.x >= e.width || at.y >= e.height) return;
    const float want = at.x < e.split ? e.depthLeft : e.depthRight;
    count(bad, 0, fabs(t.read(at, e.level) - want) > 2e-5);
    count(bad, 1, fabs(t.sample(texel, (float2(at) + 0.5) / float2(e.width, e.height), level(float(e.level))) - want) > 2e-5);
    count(bad, 2, t.get_width(e.level) != e.width || t.get_height(e.level) != e.height);
}
kernel void read_depth_array(depth2d_array<float> t [[texture(0)]], constant Expect &e [[buffer(0)]],
                             device atomic_uint *bad [[buffer(1)]], uint2 at [[thread_position_in_grid]]) {
    if (at.x >= e.width || at.y >= e.height) return;
    const float want = at.x < e.split ? e.depthLeft : e.depthRight;
    count(bad, 0, fabs(t.read(at, e.slice, e.level) - want) > 2e-5);
    count(bad, 1, fabs(t.sample(texel, (float2(at) + 0.5) / float2(e.width, e.height), e.slice, level(float(e.level))) - want) > 2e-5);
    count(bad, 2, t.get_width(e.level) != e.width || t.get_height(e.level) != e.height);
}
kernel void read_stencil(texture2d<uint> t [[texture(0)]], constant Expect &e [[buffer(0)]],
                         device atomic_uint *bad [[buffer(1)]], uint2 at [[thread_position_in_grid]]) {
    if (at.x >= e.width || at.y >= e.height) return;
    count(bad, 0, t.read(at, e.level).r != (at.x < e.split ? e.stencilLeft : e.stencilRight));
}
struct Vertex { float4 position [[position]]; };
vertex Vertex cover(uint i [[vertex_id]], constant float &depth [[buffer(0)]]) {
    return {float4(float2((i << 1) & 2, i & 2) * 2 - 1, depth, 1)};
}
fragment float4 green() { return float4(0, 1, 0, 1); }
)";

struct Expect {
    uint32_t width, height, level, slice, split;
    float depthLeft, depthRight;
    uint32_t stencilLeft, stencilRight;
};

static id<MTLDevice> device;
static id<MTLCommandQueue> queue;
static id<MTLLibrary> library;
static id<MTLComputePipelineState> readDepth, readDepthArray, readStencil;
static int failures;

static bool fail(const char *what, const char *why) {
    printf("  %s: %s\n", what, why);
    ++failures;
    return false;
}

static bool finish(id<MTLCommandBuffer> commands, const char *what) {
    [commands commit];
    [commands waitUntilCompleted];
    return commands.status == MTLCommandBufferStatusCompleted ||
           fail(what, commands.error.localizedDescription.UTF8String ?: "command buffer failed");
}

static void report(const char *what, int before) { printf("%s %s\n", failures == before ? "PASS" : "FAIL", what); }

// `texture` is the whole chain, not a view of one level: the shader picks the level.
static void check(id<MTLTexture> texture, id<MTLComputePipelineState> reader, Expect expect, const char *what) {
    id<MTLBuffer> bad = [device newBufferWithLength:3 * sizeof(uint32_t) options:MTLResourceStorageModeShared];
    memset(bad.contents, 0, bad.length);
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
    [encoder setComputePipelineState:reader];
    [encoder setTexture:texture atIndex:0];
    [encoder setBytes:&expect length:sizeof expect atIndex:0];
    [encoder setBuffer:bad offset:0 atIndex:1];
    [encoder dispatchThreadgroups:MTLSizeMake((expect.width + 7) / 8, (expect.height + 7) / 8, 1)
            threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
    [encoder endEncoding];
    if (!finish(commands, what)) return;
    const uint32_t *n = (const uint32_t *)bad.contents;
    if (!n[0] && !n[1] && !n[2]) return;
    char why[128];
    snprintf(why, sizeof why, "level %u slice %u %ux%u: %u reads, %u samples, %u sizes wrong", expect.level, expect.slice,
             expect.width, expect.height, n[0], n[1], n[2]);
    fail(what, why);
}

static id<MTLRenderPipelineState> pipeline(MTLPixelFormat color, MTLPixelFormat depth, MTLPixelFormat stencil) {
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = [library newFunctionWithName:@"cover"];
    if (color != MTLPixelFormatInvalid) d.fragmentFunction = [library newFunctionWithName:@"green"];
    d.colorAttachments[0].pixelFormat = color;
    d.depthAttachmentPixelFormat = depth;
    d.stencilAttachmentPixelFormat = stencil;
    NSError *error = nil;
    id<MTLRenderPipelineState> state = [device newRenderPipelineStateWithDescriptor:d error:&error];
    if (!state) fail("pipeline", error.localizedDescription.UTF8String ?: "nil");
    return state;
}

static float depthOf(unsigned level, unsigned slice) { return 0.9f - 0.07f * level - 0.02f * slice; }
static uint32_t stencilOf(unsigned level, unsigned slice) { return 0x10 * (level + 1) + slice + 1; }

static void chain(const char *name, MTLPixelFormat format, unsigned width, unsigned height, unsigned levels, unsigned slices) {
    char what[96];
    snprintf(what, sizeof what, "%s %ux%u, %u levels, %u slices", name, width, height, levels, slices);
    const int before = failures;
    const bool stencil = format == MTLPixelFormatDepth32Float_Stencil8;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:YES];
    d.mipmapLevelCount = levels;
    if (slices > 1) d.textureType = MTLTextureType2DArray, d.arrayLength = slices;
    d.storageMode = MTLStorageModePrivate;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget | (stencil ? MTLTextureUsagePixelFormatView : 0);
    id<MTLTexture> texture = [device newTextureWithDescriptor:d];
    if (!texture) {
        fail(what, "newTextureWithDescriptor: returned nil");
        return report(what, before);
    }
    auto attach = [&](unsigned level, unsigned slice, MTLLoadAction load) {
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.depthAttachment.texture = texture;
        pass.depthAttachment.level = level;
        pass.depthAttachment.slice = slice;
        pass.depthAttachment.loadAction = load;
        pass.depthAttachment.storeAction = MTLStoreActionStore;
        pass.depthAttachment.clearDepth = depthOf(level, slice);
        if (stencil) {
            pass.stencilAttachment.texture = texture;
            pass.stencilAttachment.level = level;
            pass.stencilAttachment.slice = slice;
            pass.stencilAttachment.loadAction = load;
            pass.stencilAttachment.storeAction = MTLStoreActionStore;
            pass.stencilAttachment.clearStencil = stencilOf(level, slice);
        }
        return pass;
    };
    auto expectLevel = [&](unsigned level, unsigned slice, unsigned split, float left) {
        Expect e{std::max(1u, width >> level), std::max(1u, height >> level), level, slice, split,
                 left, depthOf(level, slice), stencilOf(level, slice), stencilOf(level, slice)};
        if (format == MTLPixelFormatDepth16Unorm)
            e.depthLeft = roundf(e.depthLeft * 65535) / 65535, e.depthRight = roundf(e.depthRight * 65535) / 65535;
        check(texture, slices > 1 ? readDepthArray : readDepth, e, what);
        if (!stencil) return;
        id<MTLTexture> view = [texture newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8 textureType:MTLTextureType2D
                                                              levels:NSMakeRange(0, levels) slices:NSMakeRange(slice, 1)];
        if (view) check(view, readStencil, e, what);
        else fail(what, "no stencil view");
    };

    // Smallest level first, so a level written over its neighbour shows up.
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    for (unsigned slice = 0; slice < slices; ++slice)
        for (unsigned level = levels; level-- > 0;) {
            id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:attach(level, slice, MTLLoadActionClear)];
            if (!encoder) return (void)fail(what, "no encoder for the clear"), report(what, before);
            [encoder endEncoding];
        }
    if (!finish(commands, what)) return report(what, before);
    for (unsigned slice = 0; slice < slices; ++slice)
        for (unsigned level = 0; level < levels; ++level) expectLevel(level, slice, 0, 0);

    id<MTLRenderPipelineState> draw = pipeline(MTLPixelFormatInvalid, format, stencil ? format : MTLPixelFormatInvalid);
    MTLDepthStencilDescriptor *closer = [MTLDepthStencilDescriptor new];
    closer.depthCompareFunction = MTLCompareFunctionLess;
    closer.depthWriteEnabled = YES;
    id<MTLDepthStencilState> closerState = [device newDepthStencilStateWithDescriptor:closer];
    if (!draw) return report(what, before);
    commands = [queue commandBuffer];
    for (unsigned slice = 0; slice < slices; ++slice)
        for (unsigned level = 0; level < levels; ++level) {
            const unsigned w = std::max(1u, width >> level), h = std::max(1u, height >> level);
            if (w < 2) continue;
            id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:attach(level, slice, MTLLoadActionLoad)];
            if (!encoder) return (void)fail(what, "no encoder for the draw"), report(what, before);
            const float depth = depthOf(level, slice) * 0.5f;
            [encoder setRenderPipelineState:draw];
            [encoder setDepthStencilState:closerState];
            [encoder setScissorRect:MTLScissorRect{0, 0, w / 2, h}];
            [encoder setVertexBytes:&depth length:sizeof depth atIndex:0];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [encoder endEncoding];
        }
    if (!finish(commands, what)) return report(what, before);
    for (unsigned slice = 0; slice < slices; ++slice)
        for (unsigned level = 0; level < levels; ++level)
            expectLevel(level, slice, (width >> level) / 2, depthOf(level, slice) * 0.5f);
    report(what, before);
}

static void separateTextures(unsigned width, unsigned height) {
    char what[96];
    snprintf(what, sizeof what, "separate depth and stencil textures %ux%u", width, height);
    const int before = failures;
    auto make = [&](MTLPixelFormat format) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
        d.storageMode = MTLStorageModePrivate;
        d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
        return [device newTextureWithDescriptor:d];
    };
    id<MTLTexture> depth = make(MTLPixelFormatDepth32Float), stencil = make(MTLPixelFormatStencil8), color = make(MTLPixelFormatRGBA8Unorm);
    id<MTLRenderPipelineState> state = pipeline(MTLPixelFormatRGBA8Unorm, MTLPixelFormatDepth32Float, MTLPixelFormatStencil8);
    if (!depth || !stencil || !color || !state) return (void)fail(what, "setup"), report(what, before);
    auto test = [&](MTLCompareFunction compare, MTLStencilOperation operation) {
        MTLStencilDescriptor *face = [MTLStencilDescriptor new];
        face.stencilCompareFunction = compare;
        face.depthStencilPassOperation = operation;
        MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new];
        d.depthCompareFunction = MTLCompareFunctionLess;
        d.depthWriteEnabled = YES;
        d.frontFaceStencil = d.backFaceStencil = face;
        return [device newDepthStencilStateWithDescriptor:d];
    };
    auto draw = [&](id<MTLCommandBuffer> commands, MTLLoadAction load, id<MTLDepthStencilState> depthStencil, uint32_t reference, float z, unsigned right) {
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = color;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        pass.colorAttachments[0].clearColor = MTLClearColorMake(1, 0, 0, 1);
        pass.depthAttachment.texture = depth;
        pass.stencilAttachment.texture = stencil;
        pass.depthAttachment.loadAction = pass.stencilAttachment.loadAction = load;
        pass.depthAttachment.storeAction = pass.stencilAttachment.storeAction = MTLStoreActionStore;
        pass.depthAttachment.clearDepth = 0.8;
        pass.stencilAttachment.clearStencil = 0x11;
        id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
        if (!encoder) return fail(what, commands.error.localizedDescription.UTF8String ?: "no encoder");
        [encoder setRenderPipelineState:state];
        [encoder setDepthStencilState:depthStencil];
        [encoder setStencilReferenceValue:reference];
        [encoder setScissorRect:MTLScissorRect{0, 0, right, height}];
        [encoder setVertexBytes:&z length:sizeof z atIndex:0];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [encoder endEncoding];
        return true;
    };
    // The left half writes both, then only the untouched right half passes the stencil test.
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    if (!draw(commands, MTLLoadActionClear, test(MTLCompareFunctionAlways, MTLStencilOperationReplace), 0x33, 0.3f, width / 2) ||
        !finish(commands, what)) return report(what, before);
    check(depth, readDepth, {width, height, 0, 0, width / 2, 0.3f, 0.8f, 0, 0}, what);
    check(stencil, readStencil, {width, height, 0, 0, width / 2, 0, 0, 0x33, 0x11}, what);
    commands = [queue commandBuffer];
    if (!draw(commands, MTLLoadActionLoad, test(MTLCompareFunctionEqual, MTLStencilOperationIncrementClamp), 0x11, 0.5f, width))
        return report(what, before);
    const NSUInteger row = (width * 4 + 255) & ~255ul;
    id<MTLBuffer> pixels = [device newBufferWithLength:row * height options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromTexture:color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(width, height, 1)
                 toBuffer:pixels destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:row * height];
    [blit endEncoding];
    if (!finish(commands, what)) return report(what, before);
    unsigned wrong = 0;
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x)
            wrong += ((const uint32_t *)((const uint8_t *)pixels.contents + y * row))[x] != (x < width / 2 ? 0xff0000ffu : 0xff00ff00u);
    if (wrong) fail(what, "wrong color");
    check(depth, readDepth, {width, height, 0, 0, width / 2, 0.3f, 0.5f, 0, 0}, what);
    check(stencil, readStencil, {width, height, 0, 0, width / 2, 0, 0, 0x33, 0x12}, what);
    report(what, before);
}

int main() {
    @autoreleasepool {
        device = MTLCreateSystemDefaultDevice();
        queue = [device newCommandQueue];
        NSError *error = nil;
        library = [device newLibraryWithSource:kSource options:nil error:&error];
        auto reader = [](NSString *name) {
            return [device newComputePipelineStateWithFunction:[library newFunctionWithName:name] error:nil];
        };
        if (library) readDepth = reader(@"read_depth"), readDepthArray = reader(@"read_depth_array"), readStencil = reader(@"read_stencil");
        if (!readDepth || !readDepthArray || !readStencil) {
            printf("cannot build the shaders: %s\n", error.localizedDescription.UTF8String ?: "?");
            return 2;
        }
        const struct { const char *name; MTLPixelFormat format; } formats[] = {
            {"D32", MTLPixelFormatDepth32Float}, {"D16", MTLPixelFormatDepth16Unorm}, {"D32S8", MTLPixelFormatDepth32Float_Stencil8}};
        const struct { unsigned width, height, levels, slices; } sizes[] = {
            {16, 16, 4, 1}, {16, 16, 5, 1}, {129, 97, 8, 1}, {300, 200, 9, 3}, {1920, 1080, 6, 1}};
        for (const auto &f : formats)
            for (const auto &s : sizes)
                @autoreleasepool { chain(f.name, f.format, s.width, s.height, s.levels, s.slices); }
        @autoreleasepool { separateTextures(256, 256); }
        @autoreleasepool { separateTextures(1920, 1200); }
        printf("failures=%d\n", failures);
        return failures ? 1 : 0;
    }
}
