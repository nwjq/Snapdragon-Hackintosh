// SPDX-License-Identifier: MIT
// SFA14-11, 26C62. Grow the installed root container inside the existing
// APFS store using the same request as X1ENVMeBlock's x1e-apfs-grow.
// No partition-map changes. Default to reporting sizes.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#include <sys/sysctl.h>
#include <unistd.h>

static const uint64_t kStoreSize = 1006344601600ULL;
static const uint64_t kImageSize = 94107000832ULL;

static NSDictionary *diskInfo(NSArray<NSString *> *args) {
    NSTask *task = [NSTask new];
    NSPipe *output = [NSPipe pipe];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/sbin/diskutil"];
    task.arguments = args;
    task.standardOutput = output;
    if (![task launchAndReturnError:nil]) return nil;
    NSData *data = [output.fileHandleForReading readDataToEndOfFile];
    [task waitUntilExit];
    if (task.terminationStatus != 0) return nil;
    return [NSPropertyListSerialization propertyListWithData:data options:0 format:nil error:nil];
}

static NSString *rootUUID(uint64_t *size) {
    NSDictionary *root = diskInfo(@[@"info", @"-plist", @"/"]);
    NSDictionary *store = diskInfo(@[@"info", @"-plist", @"disk0s2"]);
    NSString *ref = root[@"APFSContainerReference"];
    if (![store[@"Content"] isEqual:@"Apple_APFS"] ||
        ![store[@"APFSContainerReference"] isEqual:ref] ||
        [store[@"DeviceBlockSize"] unsignedIntValue] != 512 ||
        [store[@"PartitionMapPartitionOffset"] unsignedLongLongValue] != 159383552ULL ||
        [store[@"Size"] unsignedLongLongValue] != kStoreSize) return nil;

    for (NSDictionary *c in diskInfo(@[@"apfs", @"list", @"-plist"])[@"Containers"]) {
        if (![c[@"ContainerReference"] isEqual:ref] ||
            ![c[@"DesignatedPhysicalStore"] isEqual:@"disk0s2"] ||
            [c[@"PhysicalStores"] count] != 1) continue;
        *size = [c[@"CapacityCeiling"] unsignedLongLongValue];
        return c[@"APFSContainerUUID"];
    }
    return nil;
}

static BOOL grow(io_service_t target) {
    io_connect_t conn = IO_OBJECT_NULL;
    kern_return_t kr = IOServiceOpen(target, mach_task_self(), 0, &conn);
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "APFS open failed (0x%x)\n", kr);
        return NO;
    }
    uint64_t growToFit = 0;
    struct { int32_t error; uint32_t reserved; uint64_t bytes; } reply = {0};
    size_t len = sizeof(reply);
    kr = IOConnectCallStructMethod(conn, 2, &growToFit, sizeof(growToFit), &reply, &len);
    IOServiceClose(conn);
    if (kr || len != sizeof(reply) || reply.error) {
        fprintf(stderr, "APFS grow failed (0x%x, %d, %zu bytes)\n", kr, reply.error, len);
        return NO;
    }
    return YES;
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc > 2 || (argc == 2 && strcmp(argv[1], "--grow"))) {
            fprintf(stderr, "Usage: grow-apfs [--grow]\n");
            return 2;
        }
        char build[64] = {0};
        size_t len = sizeof(build);
        uint64_t size = 0;
        if (sysctlbyname("kern.osversion", build, &len, NULL, 0) || strcmp(build, "26C62")) {
            fprintf(stderr, "Requires the tested macOS 26C62 build\n");
            return 1;
        }
        NSString *uuid = rootUUID(&size);
        if (!uuid.length) {
            fprintf(stderr, "Unexpected root APFS store or partition geometry\n");
            return 1;
        }
        printf("Root container %llu / %llu bytes\n", size, kStoreSize);
        if (argc == 1 || size == kStoreSize) return 0;
        if (size != kImageSize || geteuid() != 0) {
            fprintf(stderr, "Requires root and the original 94.1 GB image\n");
            return 1;
        }
        io_iterator_t iter = IO_OBJECT_NULL;
        if (IOServiceGetMatchingServices(kIOMainPortDefault,
                                         IOServiceMatching("AppleAPFSContainer"), &iter)) return 1;
        BOOL ok = NO;
        io_service_t svc;
        while ((svc = IOIteratorNext(iter))) {
            NSString *idString = CFBridgingRelease(IORegistryEntryCreateCFProperty(
                svc, CFSTR("UUID"), kCFAllocatorDefault, 0));
            NSNumber *bytes = CFBridgingRelease(IORegistryEntryCreateCFProperty(
                svc, CFSTR("Size"), kCFAllocatorDefault, 0));
            BOOL match = [uuid isEqual:idString] && bytes.unsignedLongLongValue == size;
            if (match) ok = grow(svc);
            IOObjectRelease(svc);
            if (match) break;
        }
        IOObjectRelease(iter);
        if (!ok) return 1;
        for (int tries = 0; tries < 10; ++tries) {
            if ([uuid isEqual:rootUUID(&size)] && size == kStoreSize) {
                printf("Verified root container %llu bytes\n", size);
                return 0;
            }
            sleep(1);
        }
        fprintf(stderr, "Could not confirm final size\n");
        return 1;
    }
}
