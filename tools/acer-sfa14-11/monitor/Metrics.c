// SPDX-License-Identifier: MIT
#include "Metrics.h"
#include <CoreFoundation/CFNumber.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int integer(const char *key) {
    int value = -1;
    size_t n = sizeof(value);
    return !sysctlbyname(key, &value, &n, NULL, 0) && n == sizeof(value) ? value : -1;
}

int acerSelectMode(int mode) {
    if (mode != 1 && mode != 2) return EINVAL;
    const char *key = "debug.x1e_power_mode";
    if (sysctlbyname(key, NULL, NULL, &mode, sizeof(mode))) return errno;
    return integer(key) == mode ? 0 : EIO;
}

static int stringValue(const char *key, char *value, size_t capacity) {
    size_t n = capacity;
    if (sysctlbyname(key, value, &n, NULL, 0) || !n || n > capacity) return 0;
    value[capacity - 1] = 0;
    return 1;
}

static const char *field(const char *line, const char *key) {
    const size_t n = strlen(key);
    for (const char *p = line; p; p = strchr(p, ' ')) {
        while (*p == ' ') ++p;
        if (!strncmp(p, key, n) && p[n] == '=') return p + n + 1;
    }
    return NULL;
}

static double number(const char *line, const char *key) {
    const char *s = field(line, key);
    if (!s) return -1;
    char *end = NULL;
    const double v = strtod(s, &end);
    return s != end && isfinite(v) ? v : -1;
}

static int counter(const char *line, const char *key, uint64_t *count) {
    const char *p = field(line, key);
    if (!p || *p < '0' || *p > '9') return 0;
    char *end;
    errno = 0;
    *count = strtoull(p, &end, 10);
    return !errno && (!*end || *end == ' ');
}

// VPU33 counts decoded pictures separately from the GPU's render work.
// Only compare samples from one continuous run, never across a firmware reset.
static void videoSample(AcerSampler *s, AcerReading *r, const char *line, uint64_t dt) {
    r->decodeRate = r->encodeRate = -1;
    r->videoFault = 0;
    int previous = s->videoReset;
    s->videoReset = -1;
    if (!line) return;
    if (!field(line, "err") || !field(line, "sysErr")) return;
    r->videoFault = number(line, "err") != 0 || number(line, "sysErr") != 0;
    if (number(line, "st") != 20 || r->videoFault) return;
    uint64_t reset, dec, enc;
    if (!counter(line, "rst", &reset) || reset > INT_MAX ||
        !counter(line, "dec", &dec) || !counter(line, "enc", &enc)) return;
    s->videoReset = (int)reset;
    if (dt && previous == s->videoReset && dec >= s->decoded && enc >= s->encoded) {
        r->decodeRate = (dec - s->decoded) * 1e9 / dt;
        r->encodeRate = (enc - s->encoded) * 1e9 / dt;
    }
    s->decoded = dec;
    s->encoded = enc;
}

static void cpuSample(AcerSampler *state, AcerReading *r, int consecutive) {
    AcerCluster *c[] = {&r->c0, &r->c1, &r->c2};
    for (unsigned i=0; i<3; i++) *c[i] = (AcerCluster){-1,-1,-1};
    r->work = r->cpu = -1;
    X1EActivity next;
    size_t n = sizeof(next);
    if (sysctlbyname("debug.x1e_cpu_activity", &next, &n, NULL, 0) || n != sizeof(next)) {
        memset(&state->activity, 0, sizeof(state->activity));
        return;
    }
    const X1EActivity old = state->activity;
    state->activity = next;
    if (!consecutive || !old.clusters[0].ticks) return;
    double sum = 0, work = 0;
    for (unsigned i=0; i<3; i++) {
        X1EClusterActivity a = old.clusters[i], b = next.clusters[i];
        uint64_t total = b.ticks - a.ticks, busy = b.busy - a.busy;
        if (!total || busy > total) return;
        double khz = (double)(b.ticksKHz - a.ticksKHz) / total;
        if (khz <= 0 || khz > 3417601) return;
        c[i]->ghz = khz / 1e6;
        c[i]->percent = 100.0 * busy / total;
        sum += c[i]->percent;
        // Occupied cycles relative to all 12 cores at 3.4176 GHz. This
        // captures short boosts without inventing a voltage or wattage.
        work += (double)(b.busyKHz - a.busyKHz) / total / 3417600.0;
    }
    r->cpu = sum / 3.0;
    r->work = fmin(100, work * 100.0 / 3);
}

static void memorySample(AcerReading *r) {
    size_t n = sizeof(r->ram);
    if (sysctlbyname("hw.memsize", &r->ram, &n, NULL, 0)) return;
    mach_port_t h = mach_host_self();
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_statistics64(h, HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS) {
        // Activity Monitor includes reserved physical memory in the used
        // total. Speculative pages appear in both the free and file counts.
        uint64_t available = (uint64_t)vm.free_count + vm.external_page_count;
        if (available >= vm.speculative_count) available -= vm.speculative_count;
        available *= vm_kernel_page_size;
        r->compressed = (uint64_t)vm.compressor_page_count * vm_kernel_page_size;
        if (available <= r->ram) r->inUse = r->ram - available;
        else r->ram = 0;
    } else {
        r->ram = 0;
    }
    mach_port_deallocate(mach_task_self(), h);
    struct xsw_usage swap;
    n = sizeof(swap);
    if (!sysctlbyname("vm.swapusage", &swap, &n, NULL, 0)) r->swapped = swap.xsu_used;
    r->pressure = integer("kern.memorystatus_vm_pressure_level");
}

static int batteryInt(io_service_t battery, CFStringRef key) {
    CFTypeRef obj = IORegistryEntryCreateCFProperty(battery, key, kCFAllocatorDefault, 0);
    if (!obj) return -1;
    int value = -1;
    if (CFGetTypeID(obj) == CFNumberGetTypeID()) CFNumberGetValue(obj, kCFNumberIntType, &value);
    if (CFGetTypeID(obj) == CFBooleanGetTypeID()) value = CFBooleanGetValue(obj);
    CFRelease(obj);
    return value;
}

AcerReading acerRead(AcerSampler *s, int readFan) {
    uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    uint64_t dt = now - s->stamp;
    int consecutive = s->stamp && dt > 0 && dt < 12000000000ULL;
    AcerReading r = {.time = now / 1e9,
                     .soc = -1, .gpu = -1, .gpuTemp = -1, .megahertz = -1, .asleep = -1,
                     .charge = -1, .resume = -1, .battery = -1, .connected = -1, .charging = -1,
                     .millivolts = -1, .minutes = -1, .cycles = -1, .health = -1, .cellTemp = -1,
                     .swapped = UINT64_MAX};
    cpuSample(s, &r, consecutive);
    r.mode = integer("debug.x1e_power_mode");
    r.cooling = integer("debug.x1e_acer_profile");
    char buf[512];
    if (stringValue("debug.x1e_gpu_slumber_stats", buf, sizeof(buf))) {
        r.megahertz = number(buf, "cur_mhz");
        r.asleep = number(buf, "slumber");
        uint64_t ns;
        if (counter(buf, "busy_ns", &ns) && number(buf, "measured") == 1) {
            if (consecutive && s->busyNs != UINT64_MAX && ns >= s->busyNs)
                r.gpu = fmin(100, 100.0 * (ns - s->busyNs) / dt);
            s->busyNs = ns;
        } else s->busyNs = UINT64_MAX;
    } else s->busyNs = UINT64_MAX;
    videoSample(s, &r, stringValue("debug.x1e_vpu_status", buf, sizeof(buf)) ? buf : NULL,
                consecutive ? dt : 0);
    s->stamp = now;
    if (stringValue("debug.x1e_tsens", buf, sizeof(buf)) && number(buf, "valid") == 1) {
        r.soc = number(buf, "max");
        r.c0.degrees = number(buf, "c0");
        r.c1.degrees = number(buf, "c1");
        r.c2.degrees = number(buf, "c2");
        r.gpuTemp = number(buf, "gpu");
        r.throttle = number(buf, "thr");
    }
    // The fan read performs an EC transaction. Avoid repeated reads during UI updates.
    if (readFan && (!consecutive || !s->fanTime || r.time - s->fanTime >= 2.8)) {
        s->fan = integer("debug.x1e_ec_fan");
        s->fanTime = r.time;
    }
    r.fan = s->fanTime ? s->fan : -1;
    memorySample(&r);
    int limit = integer("debug.x1e_batt_limit");
    if (limit >= 5500 && limit <= 10099) {
        r.charge = limit / 100;
        r.resume = limit % 100;
    }
    io_service_t battery = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("AppleSmartBattery"));
    if (battery) {
        int maximum = batteryInt(battery, CFSTR("MaxCapacity"));
        int current = batteryInt(battery, CFSTR("CurrentCapacity"));
        if (maximum > 0 && current >= 0) r.battery = (int)lround(100.0 * current / maximum);
        r.connected = batteryInt(battery, CFSTR("ExternalConnected"));
        r.charging = batteryInt(battery, CFSTR("IsCharging"));
        r.millivolts = batteryInt(battery, CFSTR("Voltage"));
        // Signed: negative while the battery supplies the machine.
        r.milliamps = batteryInt(battery, CFSTR("InstantAmperage"));
        r.minutes = batteryInt(battery, CFSTR("TimeRemaining"));
        r.cycles = batteryInt(battery, CFSTR("CycleCount"));
        int full = batteryInt(battery, CFSTR("AppleRawMaxCapacity"));
        int design = batteryInt(battery, CFSTR("DesignCapacity"));
        if (full > 0 && design > 0) r.health = (int)fmin(100, lround(100.0 * full / design));
        int kelvin = batteryInt(battery, CFSTR("Temperature")); // 0.01 K
        if (kelvin > 25000 && kelvin < 38000) r.cellTemp = kelvin / 100.0 - 273.15;
        IOObjectRelease(battery);
    }
    return r;
}
