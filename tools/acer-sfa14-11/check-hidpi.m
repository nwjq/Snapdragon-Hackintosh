// SPDX-License-Identifier: MIT
// Run on the Acer desktop. Read-only, including after a display or system wake.
#import <CoreGraphics/CoreGraphics.h>
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>

static NSDictionary *panel(void)
{
    io_iterator_t it;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("AppleParavirtDisplay"), &it))
        return nil;
    NSDictionary *result = nil;
    for (io_service_t entry; (entry = IOIteratorNext(it));) {
        CFMutableDictionaryRef info = NULL;
        kern_return_t kr = IORegistryEntryCreateCFProperties(entry, &info, NULL, 0);
        IOObjectRelease(entry);
        if (kr != KERN_SUCCESS) continue;
        NSDictionary *values = CFBridgingRelease(info);
        if (values[@"AcerViewport"]) {
            result = values;
            break;
        }
    }
    IOObjectRelease(it);
    return result;
}

static NSString *key(CGDisplayModeRef m)
{
    size_t w = CGDisplayModeGetWidth(m), h = CGDisplayModeGetHeight(m);
    if (CGDisplayModeGetPixelWidth(m) != 2*w || CGDisplayModeGetPixelHeight(m) != 2*h) return nil;
    return [NSString stringWithFormat:@"%zux%zu@%ld", w, h, lround(CGDisplayModeGetRefreshRate(m))];
}

int main(void)
{
    @autoreleasepool {
        CGDirectDisplayID d = CGMainDisplayID();
        NSDictionary *info = panel();
        if (!info || !CGDisplayIsBuiltin(d) || CGDisplayIsAsleep(d)) {
            fprintf(stderr, "Run from the Acer desktop with the built-in panel active and primary.\n");
            return 2;
        }
        NSDictionary *opts = @{(__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes:@YES};
        NSArray *all = CFBridgingRelease(CGDisplayCopyAllDisplayModes(d, (__bridge CFDictionaryRef)opts));
        NSMutableSet *available = [NSMutableSet set];
        for (id item in all) {
            NSString *s = key((__bridge CGDisplayModeRef)item);
            if (s) [available addObject:s];
        }
        NSMutableSet *required = [NSMutableSet set];
        for (NSString *size in @[@"1144x715", @"1352x845", @"1512x945", @"1800x1125"]) {
            for (NSNumber *hz in @[@60, @120]) {
                NSString *s = [NSString stringWithFormat:@"%@@%@", size, hz];
                [required addObject:s];
            }
        }
        NSMutableSet *missing = [required mutableCopy];
        [missing minusSet:available];
        for (NSString *s in missing)
            fprintf(stderr, "Missing 2x mode %s\n", s.UTF8String);
        CGDisplayModeRef m = CGDisplayCopyDisplayMode(d);
        if (!m) return 2;
        NSString *active = key(m);
        NSString *expected = [NSString stringWithFormat:@"%zux%zu -> 2560x1600",
                              CGDisplayModeGetPixelWidth(m), CGDisplayModeGetPixelHeight(m)];
        double hz = CGDisplayModeGetRefreshRate(m);
        CGDisplayModeRelease(m);
        [NSApplication sharedApplication];
        NSInteger appHz = 0;
        for (NSScreen *screen in NSScreen.screens)
            if ([screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue] == d)
                appHz = screen.maximumFramesPerSecond;
        NSString *viewport = info[@"AcerViewport"];
        double measured = [info[@"X1EDpuPanelMilliHz"] doubleValue] / 1000;
        NSNumber *miss = info[@"X1EDpuUnderrunCount"];
        printf("HiDPI %s, AppKit %ld fps, DPU %s, %.3f Hz, underruns %s\n",
               active.UTF8String ?: "off", (long)appHz, viewport.UTF8String, measured,
               miss.stringValue.UTF8String ?: "unknown");
        return !(missing.count == 0 && active && [required containsObject:active] &&
                 [viewport isEqual:expected] && measured > 0 &&
                 fabs(measured - hz) < 0.5 && appHz == lround(hz) && miss && miss.unsignedLongLongValue == 0);
    }
}
