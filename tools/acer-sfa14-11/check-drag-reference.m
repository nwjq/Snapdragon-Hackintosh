// SPDX-License-Identifier: MIT
// F03. Compare pointer and title-bar movement. Only the test panel accepts synthetic events.
// This measures WindowServer geometry, not presentation at the panel.
#import <Cocoa/Cocoa.h>
#include <time.h>
#include <unistd.h>

static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9; }

static CGRect bounds(CGWindowID window) {
    NSArray *items =
        CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow, window));
    CGRect box = CGRectZero;
    if (items.count)
        CGRectMakeWithDictionaryRepresentation(
            (__bridge CFDictionaryRef)items[0][(id)kCGWindowBounds], &box);
    return box;
}

// A bundle ID selects the frontmost normal window for passive USB measurements.
// Do not fall through to the next window if the requested app lost focus.
static CGWindowID frontWindow(NSString *bundleID) {
    NSRunningApplication *app = NSWorkspace.sharedWorkspace.frontmostApplication;
    if (![app.bundleIdentifier isEqualToString:bundleID])
        return kCGNullWindowID;
    NSArray *items = CFBridgingRelease(CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary *item in items) {
        if ([item[(id)kCGWindowLayer] intValue] != 0)
            continue;
        if ([item[(id)kCGWindowOwnerPID] intValue] != app.processIdentifier)
            break;
        return [item[(id)kCGWindowNumber] unsignedIntValue];
    }
    return kCGNullWindowID;
}

static bool onPanel(CGWindowID window, CGPoint point) {
    AXUIElementRef system = AXUIElementCreateSystemWide(), hit = NULL;
    AXError error = AXUIElementCopyElementAtPosition(system, point.x, point.y, &hit);
    pid_t pid = 0;
    if (hit) {
        AXUIElementGetPid(hit, &pid);
        CFRelease(hit);
    }
    CFRelease(system);
    return error == kAXErrorSuccess && pid == getpid() &&
           CGRectContainsPoint(bounds(window), point) &&
           !CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState, kCGMouseButtonLeft);
}

static void post(CGEventType type, CGPoint point) {
    CGEventRef event = CGEventCreateMouseEvent(NULL, type, point, kCGMouseButtonLeft);
    CGEventSetIntegerValueField(event, kCGMouseEventClickState, 1);
    CGEventPost(kCGHIDEventTap, event);
    CFRelease(event);
}

static CGPoint pointer(void) {
    CGEventRef event = CGEventCreate(NULL);
    CGPoint point = CGEventGetLocation(event);
    CFRelease(event);
    return point;
}

static bool measure(CGWindowID window, int rate) {
    CGRect box = bounds(window);
    CGPoint saved = pointer();
    CGPoint origin = CGPointMake(CGRectGetMidX(box), CGRectGetMinY(box) + 13), p = origin;
    if (CGRectIsEmpty(box))
        return false;
    if (!rate) {
        // Passive mode for a real USB mouse. Only follow this window, starting with
        // the first visible title-bar displacement. Never post events or warp.
        printf("drag %.0f %.0f\n", origin.x, origin.y);
        fflush(stdout);
        double deadline = now() + 20;
        while (true)
            @autoreleasepool {
                CGRect current = bounds(window);
                if (CGRectIsEmpty(current) || now() >= deadline)
                    return false;
                if (current.origin.x != box.origin.x)
                    break;
                usleep(2000);
            }
    } else {
        if (!onPanel(window, origin))
            return false;
        post(kCGEventMouseMoved, origin);
        usleep(90000);
        if (!onPanel(window, origin)) {
            CGWarpMouseCursorPosition(saved);
            return false;
        }
        post(kCGEventLeftMouseDown, origin);
        usleep(60000);
    }
    double start = now(), elapsed, first = 0, last = 0, prevPointer = 0, prevWindow = 0;
    double firstDrag = 0, lastDrag = 0;
    unsigned sent = 0, samples = 0, moves = 0, drags = 0, singlePoint = 0;
    double pointerTravel = 0, windowTravel = 0;
    bool interrupted = false;
    while ((elapsed = now() - start) < 8)
        @autoreleasepool {
            if (CGEventSourceSecondsSinceLastEventType(kCGEventSourceStateHIDSystemState,
                                                       kCGEventKeyDown) < .25) {
                interrupted = true;
                break;
            }
            // Triangle wave at 400 points/s. Skip missed events instead of sending a burst.
            if (rate && elapsed * rate >= sent) {
                double t = fmod(elapsed, 2);
                p.x = origin.x + round(400 * (t < .5 ? t : t < 1.5 ? 1 - t : t - 2));
                post(kCGEventLeftMouseDragged, p);
                sent = (unsigned)(elapsed * rate) + 1;
            }
            double px = pointer().x;
            CGRect current = bounds(window);
            if (CGRectIsEmpty(current))
                break;
            double wx = current.origin.x, time = now() - start;
            if (time >= .5 && time < 7.5) {
                if (samples) {
                    // The pointer has fractional coordinates. A title bar moving
                    // by whole points may not need a new frame on every VBL.
                    // Sum absolute deltas so reversing direction does not cancel.
                    pointerTravel += fabs(px - prevPointer);
                    moves += px != prevPointer;
                    if (wx != prevWindow) {
                        double distance = fabs(wx - prevWindow);
                        windowTravel += distance;
                        singlePoint += distance == 1;
                        if (!drags++)
                            firstDrag = time;
                        lastDrag = time;
                    }
                } else
                    first = time;
                prevPointer = px;
                prevWindow = wx;
                last = time;
                samples++;
            }
            usleep(850);
        }
    if (rate)
        post(kCGEventLeftMouseUp, p);
    usleep(130000);
    if (rate && !interrupted)
        CGWarpMouseCursorPosition(saved);
    if (interrupted || elapsed < 8 || last - first < 6.9 || lastDrag - firstDrag < 6.5)
        return false;
    double duration = last - first;
    // CLOCK_UPTIME_RAW and X1EFrameTrace submit_ns both exclude system sleep.
    printf("source=%s samples=%u seconds=%.3f pointer/s=%.2f window/s=%.2f "
           "pointer_pt/s=%.2f window_pt/s=%.2f one_pt=%u/%u sample_ns=%.0f..%.0f\n",
           rate == 125   ? "125"
           : rate == 240 ? "240"
                         : "usb",
           samples, duration, moves / duration, drags / duration,
           pointerTravel / duration, windowTravel / duration, singlePoint, drags,
           (start + first) * 1e9, (start + last) * 1e9);
    return true;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        bool usb = argc > 1 && !strcmp(argv[1], "usb");
        bool synthetic = argc == 2 && (!strcmp(argv[1], "125") || !strcmp(argv[1], "240"));
        if (!synthetic && !(usb && (argc == 2 || argc == 3))) {
            fprintf(stderr, "Usage: %s 125|240|usb [bundle-id for USB only]\n", argv[0]);
            return 2;
        }
        int rate = atoi(argv[1]);
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        NSRect screen = NSScreen.screens.firstObject.frame;
        if (screen.size.width < 1000 || screen.size.height < 480) {
            fprintf(stderr, "Need a desktop at least 1000x480.\n");
            return 1;
        }
        if (rate && (!CGPreflightPostEventAccess() || !AXIsProcessTrusted())) {
            fprintf(stderr, "Event injection requires Accessibility access. Use usb for passive "
                            "measurement.\n");
            return 1;
        }
        NSPanel *panel = nil;
        CGWindowID window;
        if (usb && argc == 3) {
            window = frontWindow([NSString stringWithUTF8String:argv[2]]);
            if (!window) {
                fprintf(stderr, "Bring a window of %s to the front first.\n", argv[2]);
                return 1;
            }
        } else {
            NSRect frame = NSMakeRect(NSMidX(screen) - 228, NSMidY(screen) - 110, 456, 220);
            panel = [[NSPanel alloc]
                initWithContentRect:frame
                          styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskNonactivatingPanel
                            backing:NSBackingStoreBuffered
                              defer:NO];
            panel.title = @"F03";
            panel.level = NSFloatingWindowLevel;
            panel.hidesOnDeactivate = NO;
            [panel orderFrontRegardless];
            window = (CGWindowID)panel.windowNumber;
        }
        __block int result = 1;
        dispatch_after(
            dispatch_time(DISPATCH_TIME_NOW, 350 * NSEC_PER_MSEC),
            dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
                @autoreleasepool {
                    bool ok = measure(window, rate);
                    dispatch_async(dispatch_get_main_queue(), ^{
                        [panel orderOut:nil];
                        if (!ok)
                            fprintf(stderr, "No isolated title bar or incomplete drag.\n");
                        result = ok ? 0 : 1;
                        [NSApp stop:nil];
                        [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                                            location:NSZeroPoint
                                                       modifierFlags:0
                                                           timestamp:0
                                                        windowNumber:0
                                                             context:nil
                                                             subtype:0
                                                               data1:0
                                                               data2:0]
                                 atStart:YES];
                    });
                }
            });
        [NSApp run];
        return result;
    }
}
