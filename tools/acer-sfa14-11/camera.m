// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang -fobjc-arc -framework Cocoa -framework ImageIO camera.m -o camera
// sudo ./camera capture 10 1080p | ./camera preview
#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

#include "AcerUvcMode.h"

enum { maxJPEG = 1920 * 1080 * 2 };
static volatile sig_atomic_t done;
static void finish(int sig) { (void)sig; done = 1; }
static double now(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC) * 1e-9; }

static int command(uint32_t op, void *data, size_t *n)
{
    return sysctlbyname("debug.acer_uvc", data, n, &op, sizeof(op));
}

// Each record is a little-endian 32-bit length followed by one complete JPEG.
static int capture(int seconds, const AcerUvcMode *mode)
{
    static uint8_t buf[maxJPEG];
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, finish);
    signal(SIGTERM, finish);
    if (isatty(STDOUT_FILENO)) {
        fprintf(stderr, "Pipe capture to preview or check.\n");
        return 2;
    }
    if (command(mode->command, NULL, NULL)) { perror("open camera"); return 1; }
    double begin = now(), first = 0, last = begin;
    unsigned count = 0;
    int status = 0;
    while (!done && (!count || now() - first < seconds)) {
        size_t size = acerUvcCapacity(mode);
        if (command(2, buf, &size)) {
            if (errno == EINTR && done) break;
            if (errno == ETIMEDOUT && now() - last < 4) continue;
            perror("read camera"); status = 1; break;
        }
        last = now();
        if (!count++) first = last;
        uint32_t length = (uint32_t)size;
        if (!size || size > maxJPEG || fwrite(&length, sizeof(length), 1, stdout) != 1 ||
            fwrite(buf, 1, size, stdout) != size || fflush(stdout)) {
            if (errno != EPIPE) status = 1;
            break;
        }
    }
    if (command(0, NULL, NULL)) { perror("close camera"); status = 1; }
    if (count) fprintf(stderr, "first=%.3fs read=%u duration=%.3fs\n", first - begin, count, last - first);
    return status;
}

static int decode(NSImageView *view)
{
    static uint8_t buf[maxJPEG];
    unsigned width = 0, height = 0;
    CGContextRef ctx = NULL;
    unsigned frames = 0, changed = 0, errors = 0;
    double first = 0, last = 0, maxGap = 0;
    uint64_t previous = 0;
    for (;;) @autoreleasepool {
        uint32_t n;
        size_t got = fread(&n, 1, 4, stdin);
        if (!got && feof(stdin)) break;
        if (got != 4 || !n || n > maxJPEG || fread(buf, 1, n, stdin) != n) { errors++; break; }
        NSData *data = [NSData dataWithBytes:buf length:n];
        CGImageSourceRef src = CGImageSourceCreateWithData((__bridge CFDataRef)data, NULL);
        CGImageRef image = src ? CGImageSourceCreateImageAtIndex(src, 0, NULL) : NULL;
        if (src) CFRelease(src);
        if (image && !ctx) {
            for (unsigned i = 0; i < sizeof(acerUvcModes) / sizeof(acerUvcModes[0]); ++i) {
                const AcerUvcMode mode = acerUvcModes[i];
                if (mode.width != CGImageGetWidth(image) || mode.height != CGImageGetHeight(image)) continue;
                width = mode.width;
                height = mode.height;
                CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
                ctx = CGBitmapContextCreate(NULL, width, height, 8, width * 4,
                                            space, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
                CGColorSpaceRelease(space);
                if (!ctx) { CGImageRelease(image); return 1; }
                if (view) dispatch_sync(dispatch_get_main_queue(), ^{
                    view.window.title = [NSString stringWithFormat:@"Acer SFA14-11 · Sunplus %u × %u", width, height];
                    CGFloat scale = MIN(1.0, 960.0 / width);
                    [view.window setContentSize:NSMakeSize(width * scale, height * scale)];
                    [view.window center];
                });
                break;
            }
        }
        if (!ctx || !image || CGImageGetWidth(image) != width || CGImageGetHeight(image) != height) {
            if (image) CGImageRelease(image);
            errors++;
            continue;
        }
        CGContextDrawImage(ctx, CGRectMake(0, 0, width, height), image);
        double t = now();
        if (!frames) first = t;
        else if (t - last > maxGap) maxGap = t - last;
        last = t;
        uint64_t sample = 0;
        const uint8_t *pixels = CGBitmapContextGetData(ctx);
        for (unsigned i = 0; i < width * height * 4; i += 4 * 103)
            sample = sample * 31 + pixels[i + 1];
        if (frames && sample != previous) changed++;
        previous = sample;
        frames++;
        if (view) {
            NSImage *photo = [[NSImage alloc] initWithCGImage:image size:NSMakeSize(width, height)];
            dispatch_sync(dispatch_get_main_queue(), ^{ view.image = photo; });
        }
        CGImageRelease(image);
    }
    if (ctx) CGContextRelease(ctx);
    printf("decoded=%u changed=%u errors=%u fps=%.2f max_gap=%.1fms size=%ux%u\n", frames, changed, errors,
           last > first ? (frames - 1) / (last - first) : 0, 1000 * maxGap, width, height);
    return errors || frames < 2 || !changed;
}

int main(int argc, const char **argv)
{
    @autoreleasepool {
        if ((argc == 3 || argc == 4) && !strcmp(argv[1], "capture")) {
            int seconds = atoi(argv[2]);
            const char *format = argc == 4 ? argv[3] : "480p";
            const AcerUvcMode *mode = !strcmp(format, "480p") ? acerUvcMode(1) :
                                      !strcmp(format, "720p") ? acerUvcMode(3) :
                                      !strcmp(format, "1080p") ? acerUvcMode(4) : NULL;
            if (mode && seconds > 0) return capture(seconds, mode);
        }
        if (argc == 2 && !strcmp(argv[1], "check")) return decode(nil);
        if (argc != 2 || strcmp(argv[1], "preview")) {
            fprintf(stderr, "usage: camera capture SECONDS [480p|720p|1080p] | camera (preview|check)\n");
            return 2;
        }
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 640, 480)
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
            backing:NSBackingStoreBuffered defer:NO];
        window.title = @"Acer SFA14-11 · Sunplus";
        window.releasedWhenClosed = NO;
        NSImageView *view = [[NSImageView alloc] initWithFrame:window.contentView.bounds];
        view.imageScaling = NSImageScaleProportionallyUpOrDown;
        window.contentView = view;
        [window center];
        [window makeKeyAndOrderFront:nil];
        [NSApp activate];
        [NSNotificationCenter.defaultCenter addObserverForName:NSWindowWillCloseNotification
            object:window queue:nil usingBlock:^(NSNotification *note) { (void)note; [NSApp terminate:nil]; }];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            int status = decode(view);
            dispatch_async(dispatch_get_main_queue(), ^{ exit(status); });
        });
        [NSApp run];
    }
}
