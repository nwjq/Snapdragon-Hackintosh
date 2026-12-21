// SPDX-License-Identifier: MIT
// Keep a precompiled copy of the Metal standard library for sandboxed apps.
// Runs at boot. The copy only depends on the macOS build, never on the installed apps.
// Compile variants follow prewarm-ro-pcm-cache.sh.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

static NSUInteger moduleCount(NSString *dir) {
    NSUInteger n = 0;
    for (NSString *p in [NSFileManager.defaultManager enumeratorAtPath:dir])
        n += [p.pathExtension isEqualToString:@"pcm"];
    return n;
}

static int fail(NSString *what, NSError *e) {
    fprintf(stderr, "%s: %s\n", what.UTF8String, e.localizedDescription.UTF8String ?: "failed");
    return 1;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        // The root is an argument only so that a test can use its own folder.
        NSString *root = argc > 1 ? @(argv[1]) : @"/Library/GPUBundles/NativeAdrenoMetal.cache";
        char os[64] = {};
        size_t size = sizeof(os) - 1;
        if (sysctlbyname("kern.osversion", os, &size, nullptr, 0) || !os[0]) return fail(@"kern.osversion", nil);
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *want = [@"msl-modules-" stringByAppendingString:@(os)];
        NSString *dst = [root stringByAppendingPathComponent:want];
        if (moduleCount(dst)) return 0;

        umask(022);
        NSError *e = nil;
        if (![fm createDirectoryAtPath:root withIntermediateDirectories:YES attributes:nil error:&e]) return fail(root, e);
        NSString *shaders = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        setenv("NATIVE_METAL_CACHE_DIR", shaders.fileSystemRepresentation, 1);
        setenv("NATIVE_METAL_DISABLE_RO_PCM", "1", 1);

        id<MTLDevice> gpu = MTLCreateSystemDefaultDevice();
        if (!gpu) return fail(@"Metal device", nil);
        NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\n"
            "kernel void seed(device float *out [[buffer(0)]], uint i [[thread_position_in_grid]]) { out[i] = sin(float(i)); }\n";
        const MTLLanguageVersion versions[] = {(MTLLanguageVersion)0, MTLLanguageVersion3_0, MTLLanguageVersion3_1, MTLLanguageVersion3_2};
        NSUInteger built = 0;
        for (MTLLanguageVersion version : versions) for (int bits = 0; bits < 4; ++bits) {
            MTLCompileOptions *o = [MTLCompileOptions new];
            if (version) o.languageVersion = version;
            o.fastMathEnabled = bits & 1;
            o.preserveInvariance = (bits & 2) != 0;
            built += [gpu newLibraryWithSource:source options:o error:&e] != nil;
        }
        [fm removeItemAtPath:shaders error:nil];
        NSString *made = [NSTemporaryDirectory() stringByAppendingPathComponent:[@"nm-v2-msl-modules-" stringByAppendingString:@(os)]];
        if (!built || !moduleCount(made)) return fail(@"compile", e);

        // Rename last, so that a power cut never leaves a partial copy in place.
        NSString *part = [root stringByAppendingPathComponent:@"modules.partial"];
        [fm removeItemAtPath:part error:nil];
        if (![fm copyItemAtPath:made toPath:part error:&e]) return fail(@"copy", e);
        [fm setAttributes:@{NSFilePosixPermissions: @0755} ofItemAtPath:part error:nil];
        for (NSString *p in [fm enumeratorAtPath:part]) {
            NSString *full = [part stringByAppendingPathComponent:p];
            const BOOL dir = [[fm attributesOfItemAtPath:full error:nil].fileType isEqualToString:NSFileTypeDirectory];
            if (![fm setAttributes:@{NSFilePosixPermissions: dir ? @0755 : @0644} ofItemAtPath:full error:&e]) return fail(p, e);
        }
        [fm removeItemAtPath:dst error:nil];
        if (![fm moveItemAtPath:part toPath:dst error:&e]) return fail(@"rename", e);
        for (NSString *p in [fm contentsOfDirectoryAtPath:root error:nil])
            if ([p hasPrefix:@"msl-modules-"] && ![p isEqualToString:want])
                [fm removeItemAtPath:[root stringByAppendingPathComponent:p] error:nil];
        printf("%s: %lu modules\n", os, (unsigned long)moduleCount(dst));
        return 0;
    }
}
