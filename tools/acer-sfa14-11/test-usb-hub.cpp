// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AcerUsbHub.h"
#include <cassert>
#include <string>
using namespace acer_usb;
struct Fake {
    uint32_t two = 0x0e000e03, three = 0x0e001203;
    uint64_t ms = 1000, signal = 0;
    bool idle = true, pauseOk = true, stuck = false, paused = false;
    unsigned notReady = 0;
    std::string log;
    uint32_t read(bool usb3) { return usb3 ? three : two; }
    void write(bool usb3, uint32_t v)
    {
        assert((v >> 16 & 1) && !(v & 2)); // link write strobe, never clears PED
        assert(paused);                    // no link change while the system may use the devices
        const uint32_t link = v >> 5 & 15;
        log += (usb3 ? 'S' : 'H'); log += link == 3 ? '3' : link == 15 ? 'r' : '0';
        if (!usb3 && link == 15) signal = ms;
        if (!usb3 && link == 0) assert(ms - signal >= 20);
        if (stuck && link == 3) return;
        uint32_t &r = usb3 ? three : two;
        r = (r & ~(15u << 5)) | link << 5;
    }
    uint64_t now() { return ms; }
    void wait(unsigned n) { ms += n; }
    bool unused() { return idle; }
    bool pause(bool on) { log += on ? 'p' : 'u'; if (on && !pauseOk) return false; if (!on && notReady) { --notReady; return false; } paused = on; return true; }
};
static bool run(HubIdle &h, Fake &f, uint64_t ms, bool sleeping = false, bool on = true)
{
    bool r = false;
    for (uint64_t end = f.ms + ms; f.ms < end; f.ms += 500) r = h.tick(f, sleeping, on);
    return r;
}
int main()
{
    { // parks after ten quiet seconds, both sides, traffic stopped first
        Fake f; HubIdle h;
        assert(!run(h, f, 10000) && f.log.empty());
        assert(!run(h, f, 1500) && run(h, f, 1500) && f.log == "pS3H3" && h.naps == 1);
        assert(run(h, f, 60000) && f.log == "pS3H3");
        // a request wakes it: resume signaling, USB 3 back, then the devices
        assert(h.asleep()); h.want(); assert(!h.tick(f, false, true) && f.log == "pS3H3HrH0S0u" && !h.parked() && !h.asleep());
        assert(!run(h, f, 9000) && run(h, f, 4000) && h.naps == 2);
        // a device plugged in: the hub signals resume on its own, on either side
        f.log.clear(); f.two = (f.two & ~(15u << 5)) | 15u << 5; f.signal = f.ms;
        assert(!h.tick(f, false, true) && f.log == "H0S0u" && h.calls == 1 && linkState(f.two) == 0);
        run(h, f, 13000); assert(h.parked()); f.log.clear(); f.three = (f.three & ~(15u << 5));
        assert(!h.tick(f, false, true) && f.log == "HrH0u" && h.calls == 2);
    }
    { // stays up while something is attached, or switched off, and counts from the last change
        Fake f; HubIdle h; f.idle = false;
        assert(!run(h, f, 60000)); f.idle = true;
        assert(!run(h, f, 1500)); f.idle = false; assert(!run(h, f, 12000)); f.idle = true; // gone for a moment only
        assert(!run(h, f, 1500)); f.three = 0x0e0002a0; assert(!run(h, f, 11500));
        assert(run(h, f, 1500) && f.log == "pH3"); // nothing on the USB 3 side
        f.log.clear(); assert(!h.tick(f, false, false) && f.log == "HrH0u" && !run(h, f, 30000, false, false));
    }
    { // system sleep: untouched while asleep, up right after it
        Fake f; HubIdle h; assert(run(h, f, 13000)); f.log.clear();
        assert(run(h, f, 20000, true) && f.log.empty());
        assert(!h.tick(f, false, true) && f.log == "HrH0S0u" && !h.parked());
        assert(!run(h, f, 30000, true)); // never enters during sleep
        assert(!run(h, f, 9000) && run(h, f, 4000) && run(h, f, 5000, true)); f.log.clear(); f.notReady = 3;
        assert(!h.tick(f, false, true) && f.log == "HrH0S0uuuu" && !h.fails && !f.paused); // devices come back late
        assert(!run(h, f, 9000));
    }
    { // devices that take longer than that are asked for again, not for ever, and nothing is parked meanwhile
        Fake f; HubIdle h; assert(run(h, f, 13000)); f.notReady = 24; h.want();
        assert(!h.tick(f, false, true) && h.fails == 1 && f.paused && !h.parked()); f.log.clear();
        assert(!run(h, f, 5000) && f.log == "uu" && f.paused); assert(!run(h, f, 3000, true) && f.log == "uu");
        assert(!run(h, f, 6000) && f.log == "uuuu" && !f.paused); assert(run(h, f, 90000) && h.naps == 2);
        f.notReady = 1000; h.want(); assert(!h.tick(f, false, true)); f.log.clear();
        run(h, f, 59500); assert(f.log.size() == 29);
    }
    { // unplugged or reset while parked: nothing to resume on that port
        Fake f; HubIdle h; assert(run(h, f, 13000)); f.log.clear(); f.two = f.three = 0x0e0002a0;
        assert(!h.tick(f, false, true) && f.log == "u");
        assert(!run(h, f, 60000) && f.log == "u");
    }
    { // refused or stuck: back up, one minute pause, gives up after three in a row
        Fake f; HubIdle h; f.pauseOk = false;
        assert(!run(h, f, 13000) && f.log == "pu" && h.fails == 1 && !h.parked());
        assert(!run(h, f, 55000) && h.fails == 1 && !run(h, f, 10000) && h.fails == 2);
        f.pauseOk = true; f.stuck = true; assert(!run(h, f, 66000) && h.fails == 3 && linkState(f.two) == 0);
        const auto log = f.log; assert(!run(h, f, 600000) && f.log == log && !f.paused && h.naps == 0);
    }
}
