// SPDX-License-Identifier: MIT
// An explicit switch to the preferred timing after wake can change the
// logical desktop without sending another timing request to IOMFB.
// Notify the panel only after CoreGraphics commits a mode change.
#import <Cocoa/Cocoa.h>
#include <sys/sysctl.h>

// Follow macOS when Low Power Mode changes, including scheduled changes
// on AC/battery transitions. Leave an explicit panel choice alone until
// the next change. A second login in normal mode must not reset it.
static void powerChanged(void)
{
    static BOOL low;
    BOOL active = NSProcessInfo.processInfo.lowPowerModeEnabled;
    if (low == active) return;
    low = active;
    const char *key = "debug.x1e_power_mode";
    int mode = 0, target = active ? 2 : 1;
    size_t length = sizeof(mode);
    if (!sysctlbyname(key, &mode, &length, NULL, 0) &&
        (mode == 1 || mode == 2) && mode != target)
        (void)sysctlbyname(key, NULL, NULL, &target, sizeof(target));
}

static void changed(CGDirectDisplayID display, CGDisplayChangeSummaryFlags flags, void *context)
{
    if ((flags & kCGDisplayBeginConfigurationFlag) || !(flags & kCGDisplaySetModeFlag)) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!CGDisplayIsBuiltin(display) || !CGDisplayIsActive(display) || CGDisplayIsAsleep(display))
            return;
        CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display);
        if (!mode) return;
        int hz = (int)lround(CGDisplayModeGetRefreshRate(mode));
        bool native = CGDisplayModeGetPixelWidth(mode) == 3600 && CGDisplayModeGetPixelHeight(mode) == 2250;
        CGDisplayModeRelease(mode);
        if (native && (hz == 60 || hz == 120)) {
            // Only a matching outstanding replay can change the scanout.
            // A regular modeset has already cleared it.
            (void)sysctlbyname("debug.x1e_acer_confirm", NULL, NULL, &hz, sizeof(hz));
        }
    });
}

int main(void)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        if (CGDisplayRegisterReconfigurationCallback(changed, NULL)) return 1;
        [NSNotificationCenter.defaultCenter
            addObserverForName:NSProcessInfoPowerStateDidChangeNotification
            object:nil queue:NSOperationQueue.mainQueue
            usingBlock:^(NSNotification *note) { powerChanged(); }];
        powerChanged();
        [NSApp run];
    }
    return 0;
}
