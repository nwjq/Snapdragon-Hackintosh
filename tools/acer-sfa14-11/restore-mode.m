// SPDX-License-Identifier: MIT
// Reconcile the cached desktop timing with the Acer panel after wake.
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

// Stay at the physical refresh rate during the intermediate switch. Two
// asynchronous DPU retimings in succession can complete out of order.
static CGDisplayModeRef intermediate(CGDisplayModeRef current, NSArray *modes,
                                     NSString *v, int state, bool staleAppKit)
{
    size_t width = CGDisplayModeGetWidth(current);
    CGDisplayModeRef wider = NULL, narrower = NULL;
    for (id item in modes) {
        CGDisplayModeRef m = (__bridge CGDisplayModeRef)item;
        size_t w = CGDisplayModeGetWidth(m), h = CGDisplayModeGetHeight(m);
        if (CGDisplayModeGetPixelWidth(m) != w * 2 || CGDisplayModeGetPixelHeight(m) != h * 2 ||
            lround(CGDisplayModeGetRefreshRate(m)) != (state == 2 ? 120 : 60)) continue;
        if (staleAppKit) {
            // A no-op selection leaves the old AppKit interval cached. Prefer
            // the next wider desktop to avoid shrinking existing windows.
            if (w == width || w * 5 != h * 8) continue;
            if (w > width && (!wider || w < CGDisplayModeGetWidth(wider))) wider = m;
            if (w < width && (!narrower || w > CGDisplayModeGetWidth(narrower))) narrower = m;
        } else if (state == 2) {
            if (largest(m, 120)) return m;
        } else if (![v hasPrefix:@"3600x2250 "] &&
                   [v hasPrefix:[NSString stringWithFormat:@"%zux%zu -> ", w * 2, h * 2]]) {
            return m;
        }
    }
    return wider ?: narrower;
}

static void check(CGDirectDisplayID d)
{
    static bool correcting;
    if (correcting || !CGDisplayIsBuiltin(d) || !CGDisplayIsActive(d) || CGDisplayIsAsleep(d)) return;
    int state = -1;
    size_t len = sizeof(state);
    if (sysctlbyname("debug.x1e_acer_refresh", &state, &len, NULL, 0) || (state != 0 && state != 2)) return;
    CGDisplayModeRef m = CGDisplayCopyDisplayMode(d);
    if (!m) return;
    bool stale = false;
    if (state == 2 && lround(CGDisplayModeGetRefreshRate(m)) == 120 &&
        CGDisplayModeGetPixelWidth(m) == CGDisplayModeGetWidth(m) * 2 &&
        CGDisplayModeGetPixelHeight(m) == CGDisplayModeGetHeight(m) * 2) {
        for (NSScreen *screen in NSScreen.screens)
            if ([screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue] == d)
                stale = screen.maximumFramesPerSecond == 60;
    }
    if (stale || largest(m, 60)) {
        NSString *v = viewport();
        if ([v hasSuffix:@" -> 2560x1600"]) {
            NSDictionary *opts = @{(__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes:@YES};
            NSArray *modes = CFBridgingRelease(CGDisplayCopyAllDisplayModes(d, (__bridge CFDictionaryRef)opts));
            CGDisplayModeRef other = intermediate(m, modes, v, state, stale);
            if (other) {
                correcting = true;
                CGError err = selectMode(d, other);
                if (!err) err = selectMode(d, m);
                NSLog(@"Acer %@ restore: %d, %@", stale ? @"AppKit" : @"1800x1125/60", err, viewport());
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC),
                               dispatch_get_main_queue(), ^{ correcting = false; });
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
        [NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceScreensDidWakeNotification
            object:nil queue:nil usingBlock:^(NSNotification *n) {
                changed(CGMainDisplayID(), 0, NULL);
            }];
        if (CGDisplayRegisterReconfigurationCallback(changed, NULL)) return 1;
        check(CGMainDisplayID());
        [NSApp run];
    }
    return 0;
}
