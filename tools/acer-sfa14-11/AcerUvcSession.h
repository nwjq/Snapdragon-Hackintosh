// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only installed for acer-uvc=4. A single reader consumes the newest JPEG.
// No frames in IORegistry. Every operation requires a privileged sysctl write.
#pragma once

static const X1EDwc3Desc *uvcDevice;
static IOService *uvcManager;
static IOLock *uvcLock;
static bool uvcRunning, uvcStop;
static uint64_t uvcReadAt;
static uint8_t *uvcLatest;
static unsigned uvcLength;

static bool uvcRequested()
{
    uint64_t now, ns;
    clock_get_uptime(&now);
    IOLockLock(uvcLock);
    const bool stop = uvcStop;
    const uint64_t last = uvcReadAt;
    IOLockUnlock(uvcLock);
    absolutetime_to_nanoseconds(now > last ? now - last : 0, &ns);
    return !stop && ns < 2000000000ULL;
}

static void uvcPublish(const uint8_t *data, unsigned n)
{
    IOLockLock(uvcLock);
    if (!uvcStop) {
        memcpy(uvcLatest, data, n);
        uvcLength = n;
    }
    IOLockUnlock(uvcLock);
}

static void uvcWorker(void *, wait_result_t)
{
    auto *frames = static_cast<uint8_t *>(IOMallocData(2 * kAcerUvcMax));
    if (frames) {
        AcerUvcSink sink{frames, uvcRequested, uvcPublish};
        IOLockLock(uvcLock);
        uvcLatest = frames + kAcerUvcMax;
        IOLockUnlock(uvcLock);
        runRawXhciProbe(*uvcDevice, uvcManager, true, &sink);
    }
    IOLockLock(uvcLock);
    uvcLength = 0;
    uvcLatest = nullptr;
    uvcRunning = false;
    IOLockUnlock(uvcLock);
    if (frames) IOFreeData(frames, 2 * kAcerUvcMax);
}

static int uvcControl(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    uint32_t cmd = 0;
    if (!req->newptr) return EPERM;
    if (req->newlen != sizeof(cmd)) return EINVAL;
    int err = SYSCTL_IN(req, &cmd, sizeof(cmd));
    if (err) return err;
    IOLockLock(uvcLock);
    if (cmd == 1) {
        if (uvcRunning) err = EBUSY;
        else {
            thread_t worker = THREAD_NULL;
            uvcRunning = true;
            uvcStop = false;
            clock_get_uptime(&uvcReadAt);
            if (kernel_thread_start(uvcWorker, nullptr, &worker) == KERN_SUCCESS)
                thread_deallocate(worker);
            else {
                uvcRunning = false;
                err = ENOMEM;
            }
        }
    } else if (cmd == 2) {
        if (!uvcRunning || uvcStop) err = ENXIO;
        else {
            clock_get_uptime(&uvcReadAt);
            if (!uvcLength) err = EAGAIN;
            else {
                err = SYSCTL_OUT(req, uvcLatest, uvcLength);
                if (!err && req->oldptr) uvcLength = 0;
            }
        }
    } else if (!cmd) uvcStop = true;
    else err = EINVAL;
    IOLockUnlock(uvcLock);
    return err;
}

SYSCTL_OID_MANUAL(_debug, OID_AUTO, acer_uvc, CTLTYPE_OPAQUE | CTLFLAG_RW | CTLFLAG_LOCKED,
                  nullptr, 0, uvcControl, "S", "Acer Sunplus MJPEG: 1 open, 2 read latest, 0 close");

static void registerAcerCamera(IOService *manager, const X1EDwc3Desc *device)
{
    if (uvcLock || !(uvcLock = IOLockAlloc())) return;
    manager->retain();
    uvcManager = manager;
    uvcDevice = device;
    sysctl_register_oid(&sysctl__debug_acer_uvc);
}
