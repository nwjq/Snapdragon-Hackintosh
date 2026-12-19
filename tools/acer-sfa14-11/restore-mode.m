// SPDX-License-Identifier: MIT
// Reconcile the cached desktop timing with the Acer panel after wake.
// Respond to display changes without writing user preferences.
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>
#include <sys/sysctl.h>
#include <unistd.h>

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

static int refreshState(void)
{
    int state;
    size_t len = sizeof(state);
    return sysctlbyname("debug.x1e_acer_refresh", &state, &len, NULL, 0) ? -1 : state;
}

// Refresh AppKit without resizing the desktop. For a missed switch to
// 1800x1125/60, first select the mode the panel is actually using.
static CGDisplayModeRef intermediate(CGDisplayModeRef current, NSArray *modes,
                                     NSString *v, int state, bool staleAppKit)
{
    int hz = staleAppKit || state == 0 ? 60 : 120;
    for (id item in modes) {
        CGDisplayModeRef m = (__bridge CGDisplayModeRef)item;
        size_t w = CGDisplayModeGetWidth(m), h = CGDisplayModeGetHeight(m);
        if (CGDisplayModeGetPixelWidth(m) != w * 2 || CGDisplayModeGetPixelHeight(m) != h * 2 ||
            lround(CGDisplayModeGetRefreshRate(m)) != hz) continue;
        if (staleAppKit) {
            if (w == CGDisplayModeGetWidth(current) && h == CGDisplayModeGetHeight(current)) return m;
        } else if (state == 2) {
            if (largest(m, 120)) return m;
        } else if (![v hasPrefix:@"3600x2250 "] &&
                   [v hasPrefix:[NSString stringWithFormat:@"%zux%zu -> ", w * 2, h * 2]]) {
            return m;
        }
    }
    return NULL;
}

static void check(CGDirectDisplayID d)
{
    static bool correcting;
    if (correcting || !CGDisplayIsBuiltin(d) || !CGDisplayIsActive(d) || CGDisplayIsAsleep(d)) return;
    int state = refreshState();
    if (state != 0 && state != 2) return;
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
                if (!err) {
                    // Switching to 60 Hz verifies the panel for 300 ms. At the
                    // largest size the OS can reuse its cached 60 Hz mode, so
                    // the driver may already be idle at 120 Hz.
                    for (int i = 0; i < 50 && refreshState() == 1; ++i) usleep(20000);
                    CGDisplayModeRef active = CGDisplayCopyDisplayMode(d);
                    if (active && CGDisplayModeGetIODisplayModeID(active) == CGDisplayModeGetIODisplayModeID(other) &&
                        !CGDisplayIsAsleep(d))
                        err = selectMode(d, m);
                    else
                        err = kCGErrorCannotComplete;
                    if (active) CGDisplayModeRelease(active);
                }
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
