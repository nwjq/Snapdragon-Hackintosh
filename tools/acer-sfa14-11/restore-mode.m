// SPDX-License-Identifier: MIT
// Handle the desktop server caching its own 1800x1125/60 power-on timing.
// Observe only actual display changes. Never poll or write user preferences.
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>
#include <sys/sysctl.h>

static unsigned generation;

static bool largest(CGDisplayModeRef mode, int hz)
{
    return mode && CGDisplayModeGetWidth(mode) == 1800 && CGDisplayModeGetHeight(mode) == 1125 &&
           CGDisplayModeGetPixelWidth(mode) == 3600 && CGDisplayModeGetPixelHeight(mode) == 2250 &&
           lround(CGDisplayModeGetRefreshRate(mode)) == hz;
}

static NSString *viewport(void)
{
    io_iterator_t it = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("AppleParavirtDisplay"), &it))
        return nil;
    id value = nil;
    for (io_service_t entry; (entry = IOIteratorNext(it));) {
        value = CFBridgingRelease(IORegistryEntryCreateCFProperty(entry, CFSTR("AcerViewport"), NULL, 0));
        IOObjectRelease(entry);
        if (value) break;
    }
    IOObjectRelease(it);
    return [value isKindOfClass:NSString.class] ? value : nil;
}

static CGError selectMode(CGDirectDisplayID d, CGDisplayModeRef mode)
{
    CGDisplayConfigRef c;
    CGError err = CGBeginDisplayConfiguration(&c);
    if (err) return err;
    err = CGConfigureDisplayWithDisplayMode(c, d, mode, NULL);
    if (err) {
        CGCancelDisplayConfiguration(c);
        return err;
    }
    return CGCompleteDisplayConfiguration(c, kCGConfigureForSession);
}

static void check(CGDirectDisplayID d)
{
    if (!CGDisplayIsBuiltin(d) || !CGDisplayIsActive(d) || CGDisplayIsAsleep(d)) return;
    CGDisplayModeRef m = CGDisplayCopyDisplayMode(d);
    if (!m) return;
    if (largest(m, 60)) {
        NSString *v = viewport();
        static bool correcting;
        int state = -1;
        size_t len = sizeof(state);
        // Avoid a 60 -> 120 -> 60 round trip. The first switch is asynchronous
        // and can finish after the second request, leaving the panel at 120 Hz.
        if (!correcting && [v hasSuffix:@" -> 2560x1600"] &&
            !sysctlbyname("debug.x1e_acer_refresh", &state, &len, NULL, 0) &&
            (state == 2 || (state == 0 && ![v hasPrefix:@"3600x2250 "]))) {
            NSDictionary *opts = @{(__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes:@YES};
            NSArray *modes = CFBridgingRelease(CGDisplayCopyAllDisplayModes(d, (__bridge CFDictionaryRef)opts));
            for (id item in modes) {
                CGDisplayModeRef other = (__bridge CGDisplayModeRef)item;
                if (state == 2) {
                    if (!largest(other, 120)) continue;
                } else {
                    // Reapply the actual source dimensions at the current rate.
                    if (lround(CGDisplayModeGetRefreshRate(other)) != 60 ||
                        CGDisplayModeGetPixelWidth(other) != CGDisplayModeGetWidth(other) * 2 ||
                        CGDisplayModeGetPixelHeight(other) != CGDisplayModeGetHeight(other) * 2) continue;
                    NSString *src = [NSString stringWithFormat:@"%zux%zu -> ",
                                     CGDisplayModeGetPixelWidth(other), CGDisplayModeGetPixelHeight(other)];
                    if (![v hasPrefix:src]) continue;
                }
                correcting = true;
                CGError err = selectMode(d, other);
                if (!err) err = selectMode(d, m);
                NSLog(@"Acer 1800x1125/60 restore: %d, %@", err, viewport());
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC),
                               dispatch_get_main_queue(), ^{ correcting = false; });
                break;
            }
        }
    }
    CGDisplayModeRelease(m);
}

static void changed(CGDirectDisplayID d, CGDisplayChangeSummaryFlags flags, void *ctx)
{
    if (flags & kCGDisplayBeginConfigurationFlag) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!CGDisplayIsBuiltin(d)) return;
        const unsigned order = ++generation;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 400 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
            if (order == generation) check(d);
        });
    });
}

int main(void)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:nil usingBlock:^(NSNotification *n) {
            changed(CGMainDisplayID(), 0, NULL);
        }];
        if (CGDisplayRegisterReconfigurationCallback(changed, NULL)) return 1;
        check(CGMainDisplayID());
        [NSApp run];
    }
    return 0;
}
