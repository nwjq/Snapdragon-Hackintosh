// SPDX-License-Identifier: MIT
// An explicit switch to the preferred timing after wake can change the
// logical desktop without sending another timing request to IOMFB.
// Notify the panel only after CoreGraphics commits a mode change.
#import <Cocoa/Cocoa.h>
#include <dlfcn.h>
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

// macOS lets apps vary the refresh rate only on the MacBook Pro models in a
// list of the window server. Posing as one of them makes it take the screen
// for a mini-LED one too: the glass interface then asks for 1.2 times the white
// level all the time, and the GPU darkens every pixel again. The window server
// has a debug option for the refresh rate alone. It counts for all screens and
// modes, so it is on only while the built-in one is alone at 120 Hz. This takes
// a private permission, which counts only for binaries in the kernel's trust
// cache.
static void adaptiveRefresh(void)
{
    static int now = -1;
    static int (*set)(unsigned);
    if (now == -2) return;
    if (!set) {
        void *skylight = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_LAZY);
        set = skylight ? (int (*)(unsigned))dlsym(skylight, "SLSSetDebugOptions") : NULL;
        char build[16] = "";
        size_t length = sizeof(build);
        (void)sysctlbyname("kern.osversion", build, &length, NULL, 0);
        if (!set || strcmp(build, "26C62")) { // the option numbers are not an interface
            NSLog(@"adaptive refresh: not checked with macOS %s, left off", build);
            now = -2;
            return;
        }
    }
    CGDirectDisplayID displays[2];
    uint32_t count = 0;
    int want = 0;
    if (CGGetOnlineDisplayList(2, displays, &count)) return;
    if (count == 1 && CGDisplayIsBuiltin(displays[0])) {
        CGDisplayModeRef mode = CGDisplayCopyDisplayMode(displays[0]);
        want = mode && CGDisplayModeGetRefreshRate(mode) > 60.5;
        CGDisplayModeRelease(mode);
    }
    if (want == now) return;
    const int error = set(want ? 0x80000192u : 0x80000193u);
    if (error) NSLog(@"adaptive refresh: refused with %d, not from the build of this kernel?", error);
    now = error ? -2 : want;
}

static void changed(CGDirectDisplayID display, CGDisplayChangeSummaryFlags flags, void *context)
{
    if (flags & kCGDisplayBeginConfigurationFlag) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        adaptiveRefresh();
        if (!(flags & kCGDisplaySetModeFlag) || !CGDisplayIsBuiltin(display) ||
            !CGDisplayIsActive(display) || CGDisplayIsAsleep(display))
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
        adaptiveRefresh();
        [NSApp run];
    }
    return 0;
}
