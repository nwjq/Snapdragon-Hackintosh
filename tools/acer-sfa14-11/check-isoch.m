// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run as root under acer-uvc=5 with camera apps closed. Temporarily takes
// exclusive ownership of the Sunplus device. No images are saved or printed.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOUSBHost/IOUSBHost.h>
#include <sys/sysctl.h>

enum { packets = 264, stride = 3060, requests = 3 };

static io_service_t findCamera(BOOL device)
{
    CFMutableDictionaryRef match = device ?
        [IOUSBHostDevice createMatchingDictionaryWithVendorID:@0x1bcf productID:@0x28c4
            bcdDevice:nil deviceClass:nil deviceSubclass:nil deviceProtocol:nil speed:nil productIDArray:nil] :
        [IOUSBHostInterface createMatchingDictionaryWithVendorID:@0x1bcf productID:@0x28c4
            bcdDevice:nil interfaceNumber:@1 configurationValue:@1 interfaceClass:@14
            interfaceSubclass:@2 interfaceProtocol:nil speed:nil productIDArray:nil];
    io_iterator_t iter;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, match, &iter)) return IO_OBJECT_NULL;
    io_service_t node;
    while ((node = IOIteratorNext(iter))) {
        io_string_t path;
        if (!IORegistryEntryGetPath(node, kIOServicePlane, path) && strstr(path, "/usb-acer-camera/")) break;
        IOObjectRelease(node);
    }
    IOObjectRelease(iter);
    return node;
}

static BOOL configure(IOUSBHostInterface *stream, NSError **error)
{
    // UVC 1.00, MJPEG 640x480, 333333 x 100 ns. Probe, read back, commit.
    uint8_t arg[26] = {1, 0, 1, 6, 0x15, 0x16, 5};
    NSMutableData *data = [NSMutableData dataWithBytes:arg length:sizeof(arg)];
    const IOUSBDeviceRequest setup[] = {
        {0x21, 1, 0x100, 1, 26}, {0xa1, 0x81, 0x100, 1, 26}, {0x21, 1, 0x200, 1, 26}
    };
    for (unsigned i = 0; i < 3; i++) {
        NSUInteger count = 0;
        if (![stream sendDeviceRequest:setup[i] data:data bytesTransferred:&count
                     completionTimeout:2 error:error] || count != 26) return NO;
        const uint8_t *p = data.bytes;
        if (i == 1 && (p[2] != 1 || p[3] != 6 || p[22] + 256 * p[23] != stride || p[24] || p[25]))
            return NO;
    }
    return [stream selectAlternateSetting:11 error:error];
}

static BOOL test(IOUSBHostInterface *stream, IOUSBHostPipe *pipe, NSError **error)
{
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);
    NSMutableArray<NSMutableData *> *lists = [NSMutableArray array];
    unsigned queued = 0, callbacks = 0, good = 0, stamped = 0;
    __block unsigned failed = 0;
    for (unsigned j = 0; j < requests; j++) {
        NSMutableData *b = [stream ioDataWithCapacity:packets * stride error:error];
        if (!b) break;
        NSUInteger size = packets * sizeof(IOUSBHostIsochronousTransaction);
        NSMutableData *m = [stream dataWithCapacity:size options:IOUSBHostObjectDataOptionsKernelUserShared
                                              error:error];
        if (!m) break;
        IOUSBHostIsochronousTransaction *list = m.mutableBytes;
        memset(list, 0, size);
        for (unsigned i = 0; i < packets; i++) {
            list[i].requestCount = stride;
            list[i].offset = i * stride;
        }
        BOOL sent = [pipe enqueueIORequestWithData:b transactionList:list transactionListCount:packets
                                 firstFrameNumber:0 options:0 error:error
                                completionHandler:^(IOReturn status, IOUSBHostIsochronousTransaction *result) {
            (void)result;
            // Retain both mappings until the async request retires, even on abort.
            if (status || !b.length || !m.length) failed++;
            dispatch_semaphore_signal(sem);
        }];
        if (!sent) break;
        [lists addObject:m];
        queued++;
    }
    dispatch_time_t deadline = dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC);
    while (callbacks < queued && !dispatch_semaphore_wait(sem, deadline)) callbacks++;
    // A successful abort can release queued callbacks. Only count those received
    // before the deadline, and check the shared status fields before aborting.
    for (NSData *m in lists) {
        const IOUSBHostIsochronousTransaction *list = m.bytes;
        for (unsigned i = 0; i < packets; i++) {
            good += list[i].status == 0 && list[i].completeCount > 0 && list[i].completeCount <= stride;
            stamped += list[i].timeStamp != 0;
        }
    }
    printf("queued=%u callbacks=%u packets=%u timestamps=%u\n", queued, callbacks, good, stamped);
    if (callbacks < queued) [pipe abortWithOption:IOUSBHostAbortOptionSynchronous error:nil];
    return callbacks == requests && !failed && good == packets * requests && stamped == good;
}

int main(void)
{
    @autoreleasepool {
        size_t length = 0;
        if (sysctlbyname("debug.acer_usb_ir", NULL, &length, NULL, 0)) {
            fprintf(stderr, "Boot the Sunplus USB host entry (acer-uvc=5).\n");
            return 2;
        }
        NSError *error = nil;
        io_service_t node = findCamera(YES);
        if (!node) { fprintf(stderr, "Internal Sunplus camera not found.\n"); return 2; }
        IOUSBHostDevice *dev = [[IOUSBHostDevice alloc] initWithIOService:node
            options:IOUSBHostObjectInitOptionsDeviceCapture queue:nil error:&error interestHandler:nil];
        IOObjectRelease(node);
        IOUSBHostInterface *stream = nil;
        int rc = 2;
        if ([dev configureWithValue:1 matchInterfaces:NO error:&error] && (node = findCamera(NO))) {
            stream = [[IOUSBHostInterface alloc] initWithIOService:node options:0
                    queue:nil error:&error interestHandler:nil];
            IOObjectRelease(node);
            if (configure(stream, &error)) {
                IOUSBHostPipe *pipe = [stream copyPipeWithAddress:0x81 error:&error];
                if (pipe) rc = test(stream, pipe, &error) ? 0 : 1;
                [stream selectAlternateSetting:0 error:nil];
            }
        }
        [stream destroy];
        [dev destroy];
        if (error) fprintf(stderr, "%s (%x)\n", error.localizedDescription.UTF8String, (unsigned)error.code);
        else if (rc == 2) fprintf(stderr, "Unable to configure the video interface.\n");
        return rc;
    }
}
