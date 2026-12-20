// SPDX-License-Identifier: MIT
// Clean-room minimal AppleSMC stand-in for X1E80100 bare-metal macOS 27.3.
// Handles type-1 AppleSMCClient connections and 80/168-byte SMC struct calls
// for charge-limit keys ('CHLS', 'BSEC', 'BSCL', 'BSEI'), returning 0x84
// (kSMCKeyNotFound) for all other keys. Runtime-gated off by default.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <kern/task.h>

extern "C" void proc_selfname(char *, int);

namespace x1e_smc {

static constexpr uint8_t  kCmdReadKey      = 5u;
static constexpr uint8_t  kCmdWriteKey     = 6u;
static constexpr uint8_t  kCmdGetKeyInfo   = 9u;

static constexpr uint8_t  kSmcSuccess      = 0x00u;
static constexpr uint8_t  kSmcKeyNotFound  = 0x84u;

static constexpr uint32_t kKeyChls         = 0x43484c53u; // 'CHLS'
static constexpr uint32_t kKeyBsec         = 0x42534543u; // 'BSEC'
static constexpr uint32_t kKeyBscl         = 0x4253434cu; // 'BSCL'
static constexpr uint32_t kKeyBsei         = 0x42534549u; // 'BSEI'

static constexpr uint32_t kTypeHex         = 0x6865785fu; // 'hex_'
static constexpr uint32_t kTypeUi8         = 0x75693820u; // 'ui8 '

static constexpr uint8_t  kAttrRead        = 0x80u;
static constexpr uint8_t  kAttrReadWrite   = 0xC0u;

struct __attribute__((packed)) SmcParam80 {
    uint32_t key;
    uint8_t  pad0[24];
    uint32_t dataSize;
    uint32_t dataType;
    uint8_t  dataAttributes;
    uint8_t  pad1[3];
    uint8_t  result;
    uint8_t  status;
    uint8_t  data8;
    uint8_t  pad2;
    uint32_t data32;
    uint8_t  bytes[32];
};

static_assert(sizeof(SmcParam80) == 80u, "SmcParam80 must be 80 bytes");
static_assert(offsetof(SmcParam80, key) == 0x00u, "SmcParam80 key offset");
static_assert(offsetof(SmcParam80, dataSize) == 0x1cu, "SmcParam80 dataSize offset");
static_assert(offsetof(SmcParam80, dataType) == 0x20u, "SmcParam80 dataType offset");
static_assert(offsetof(SmcParam80, dataAttributes) == 0x24u, "SmcParam80 dataAttributes offset");
static_assert(offsetof(SmcParam80, result) == 0x28u, "SmcParam80 result offset");
static_assert(offsetof(SmcParam80, data8) == 0x2au, "SmcParam80 data8 offset");
static_assert(offsetof(SmcParam80, bytes) == 0x30u, "SmcParam80 bytes offset");

struct SmcBatteryCallbacks {
    void (*readState)(uint8_t *chlsSoc, uint8_t *chlsFlags, bool *shipEnabled, bool *shipHeld);
    IOReturn (*writeChls)(uint8_t soc, uint8_t flags, const char *caller);
    IOReturn (*writeBscl)(uint8_t val, const char *caller);
};

struct SmcLogEntry {
    uint32_t seq;
    uint32_t key;
    uint8_t  cmd;
    uint8_t  smcResult;
    IOReturn ioStatus;
    char     caller[24];
};

static inline void formatFourCC(uint32_t fourcc, char out[5])
{
    for (int i = 0; i < 4; ++i) {
        const uint8_t ch = static_cast<uint8_t>((fourcc >> ((3 - i) * 8)) & 0xFFu);
        out[i] = (ch >= 0x20u && ch <= 0x7Eu) ? static_cast<char>(ch) : '?';
    }
    out[4] = '\0';
}

} // namespace x1e_smc

class AppleSMCFamily : public IOService {
    OSDeclareDefaultStructors(AppleSMCFamily)
};

class AppleSMC : public IOService {
    OSDeclareDefaultStructors(AppleSMC)
public:
    bool init(OSDictionary *dictionary = nullptr) override
    {
        if (!IOService::init(dictionary))
            return false;
        fLock = IOLockAlloc();
        if (!fLock)
            return false;
        memset(&fCallbacks, 0, sizeof(fCallbacks));
        memset(fLog, 0, sizeof(fLog));
        memset(fSeenUnknownKeys, 0, sizeof(fSeenUnknownKeys));
        fLogSeq = 0u;
        fUnknownCount = 0u;
        fRefusedClientCount = 0u;
        return true;
    }

    void free() override
    {
        if (fLock) {
            IOLockFree(fLock);
            fLock = nullptr;
        }
        IOService::free();
    }

    void setCallbacks(const x1e_smc::SmcBatteryCallbacks &callbacks)
    {
        if (fLock) IOLockLock(fLock);
        fCallbacks = callbacks;
        if (fLock) IOLockUnlock(fLock);
    }

    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
                           OSDictionary *properties, IOUserClient **handler) override;
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
                           IOUserClient **handler) override;

    IOReturn handleStructCall(task_t task, const void *inBuf, size_t inSize,
                              void *outBuf, size_t outSize)
    {
        if (!inBuf || !outBuf || inSize != outSize || (inSize != 80u && inSize != 168u))
            return kIOReturnBadArgument;

        x1e_smc::SmcParam80 in{};
        x1e_smc::SmcParam80 out{};
        memcpy(&in, inBuf, sizeof(in));
        memset(outBuf, 0, outSize);

        char caller[24] = {};
        proc_selfname(caller, sizeof(caller));
        if (!caller[0])
            strlcpy(caller, "unknown", sizeof(caller));

        out.key = in.key;
        out.data8 = in.data8;
        out.result = x1e_smc::kSmcSuccess;

        x1e_smc::SmcBatteryCallbacks cbs{};
        if (fLock) IOLockLock(fLock);
        cbs = fCallbacks;
        if (fLock) IOLockUnlock(fLock);

        uint8_t chlsSoc = 0u;
        uint8_t chlsFlags = 0u;
        bool shipEnabled = false;
        bool shipHeld = false;
        if (cbs.readState)
            cbs.readState(&chlsSoc, &chlsFlags, &shipEnabled, &shipHeld);

        IOReturn ioStatus = kIOReturnSuccess;
        bool knownKey = true;

        switch (in.key) {
            case x1e_smc::kKeyChls:
                out.dataSize = 2u;
                out.dataType = x1e_smc::kTypeHex;
                out.dataAttributes = x1e_smc::kAttrReadWrite;
                if (in.data8 == x1e_smc::kCmdGetKeyInfo) {
                    // Metadata already populated above.
                } else if (in.data8 == x1e_smc::kCmdReadKey) {
                    out.bytes[0] = chlsSoc;
                    out.bytes[1] = chlsFlags;
                } else if (in.data8 == x1e_smc::kCmdWriteKey) {
                    if (IOUserClient::clientHasPrivilege(
                            reinterpret_cast<void *>(task ? task : current_task()),
                            kIOClientPrivilegeAdministrator) != kIOReturnSuccess) {
                        ioStatus = kIOReturnNotPrivileged;
                    } else if (in.dataSize != 2u) {
                        ioStatus = kIOReturnBadArgument;
                    } else if (cbs.writeChls) {
                        ioStatus = cbs.writeChls(in.bytes[0], in.bytes[1], caller);
                    } else {
                        ioStatus = kIOReturnNotReady;
                    }
                } else {
                    ioStatus = kIOReturnUnsupported;
                }
                break;

            case x1e_smc::kKeyBsec:
                out.dataSize = 1u;
                out.dataType = x1e_smc::kTypeUi8;
                out.dataAttributes = x1e_smc::kAttrRead;
                if (in.data8 == x1e_smc::kCmdGetKeyInfo) {
                    // Metadata only.
                } else if (in.data8 == x1e_smc::kCmdReadKey) {
                    out.bytes[0] = 1u;
                } else if (in.data8 == x1e_smc::kCmdWriteKey) {
                    ioStatus = kIOReturnNotWritable;
                } else {
                    ioStatus = kIOReturnUnsupported;
                }
                break;

            case x1e_smc::kKeyBscl:
                out.dataSize = 1u;
                out.dataType = x1e_smc::kTypeUi8;
                out.dataAttributes = x1e_smc::kAttrReadWrite;
                if (in.data8 == x1e_smc::kCmdGetKeyInfo) {
                    // Metadata only.
                } else if (in.data8 == x1e_smc::kCmdReadKey) {
                    out.bytes[0] = shipEnabled ? 1u : 0u;
                } else if (in.data8 == x1e_smc::kCmdWriteKey) {
                    if (IOUserClient::clientHasPrivilege(
                            reinterpret_cast<void *>(task ? task : current_task()),
                            kIOClientPrivilegeAdministrator) != kIOReturnSuccess) {
                        ioStatus = kIOReturnNotPrivileged;
                    } else if (in.dataSize != 1u) {
                        ioStatus = kIOReturnBadArgument;
                    } else if (cbs.writeBscl) {
                        ioStatus = cbs.writeBscl(in.bytes[0], caller);
                    } else {
                        ioStatus = kIOReturnNotReady;
                    }
                } else {
                    ioStatus = kIOReturnUnsupported;
                }
                break;

            case x1e_smc::kKeyBsei:
                out.dataSize = 1u;
                out.dataType = x1e_smc::kTypeUi8;
                out.dataAttributes = x1e_smc::kAttrRead;
                if (in.data8 == x1e_smc::kCmdGetKeyInfo) {
                    // Metadata only.
                } else if (in.data8 == x1e_smc::kCmdReadKey) {
                    out.bytes[0] = shipEnabled ? (shipHeld ? 2u : 1u) : 0u;
                } else if (in.data8 == x1e_smc::kCmdWriteKey) {
                    ioStatus = kIOReturnNotWritable;
                } else {
                    ioStatus = kIOReturnUnsupported;
                }
                break;

            default:
                knownKey = false;
                out.result = x1e_smc::kSmcKeyNotFound;
                break;
        }

        if (ioStatus == kIOReturnSuccess)
            memcpy(outBuf, &out, sizeof(out));

        recordCall(in.key, in.data8, out.result, ioStatus, caller, knownKey);
        return ioStatus;
    }

private:
    void recordCall(uint32_t key, uint8_t cmd, uint8_t smcResult,
                    IOReturn ioStatus, const char *caller, bool knownKey)
    {
        bool logToConsole = knownKey;
        char fourcc[5] = {};
        x1e_smc::formatFourCC(key, fourcc);

        if (!fLock) return;
        IOLockLock(fLock);
        if (!knownKey) {
            bool seen = false;
            for (uint32_t i = 0; i < fUnknownCount; ++i) {
                if (fSeenUnknownKeys[i] == key) {
                    seen = true;
                    break;
                }
            }
            if (!seen) {
                if (fUnknownCount < 16u)
                    fSeenUnknownKeys[fUnknownCount++] = key;
                logToConsole = true;
            }
        }
        if (logToConsole) {
            auto &entry = fLog[fLogSeq % 16u];
            entry.seq = ++fLogSeq;
            entry.key = key;
            entry.cmd = cmd;
            entry.smcResult = smcResult;
            entry.ioStatus = ioStatus;
            strlcpy(entry.caller, caller ? caller : "unknown", sizeof(entry.caller));

            char buf[1024] = {};
            size_t used = 0u;
            const uint32_t count = fLogSeq < 16u ? fLogSeq : 16u;
            const uint32_t first = fLogSeq - count;
            for (uint32_t i = 0; i < count && used < sizeof(buf); ++i) {
                const auto &item = fLog[(first + i) % 16u];
                char itemKey[5] = {};
                x1e_smc::formatFourCC(item.key, itemKey);
                const int n = snprintf(buf + used, sizeof(buf) - used,
                                       "%s#%u %s:'%s' cmd=%u smc=0x%02x io=0x%x",
                                       used ? "; " : "", item.seq, item.caller,
                                       itemKey, item.cmd, item.smcResult, item.ioStatus);
                if (n < 0) break;
                used += static_cast<size_t>(n) < sizeof(buf) - used
                    ? static_cast<size_t>(n) : sizeof(buf) - used - 1u;
            }
            setProperty("X1EAppleSmcLog", buf);
        }
        IOLockUnlock(fLock);

        if (logToConsole) {
            IOLog("X1EAppleSmc: caller=%s key='%s' cmd=%u smc=0x%02x io=0x%x\n",
                  caller ? caller : "unknown", fourcc, cmd, smcResult, ioStatus);
        }
    }

    IOLock *fLock = nullptr;
    x1e_smc::SmcBatteryCallbacks fCallbacks{};
    x1e_smc::SmcLogEntry fLog[16]{};
    uint32_t fLogSeq = 0u;
    uint32_t fSeenUnknownKeys[16]{};
    uint32_t fUnknownCount = 0u;
    uint32_t fRefusedClientCount = 0u;
};

class AppleSMCClient : public IOUserClient {
    OSDeclareDefaultStructors(AppleSMCClient)
public:
    bool initWithTask(task_t owningTask, void *securityID, UInt32 type,
                      OSDictionary *properties) override
    {
        if (!IOUserClient::initWithTask(owningTask, securityID, type, properties))
            return false;
        fTask = owningTask;
        return true;
    }

    bool start(IOService *provider) override
    {
        if (!IOUserClient::start(provider))
            return false;
        fOwner = OSDynamicCast(AppleSMC, provider);
        return fOwner != nullptr;
    }

    IOReturn clientClose() override
    {
        terminate();
        return kIOReturnSuccess;
    }

    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                            IOExternalMethodDispatch *dispatch, OSObject *target,
                            void *reference) override
    {
        (void)dispatch;
        (void)target;
        (void)reference;
        if (selector == 0u || selector == 1u)
            return kIOReturnSuccess;
        if (selector == 2u) {
            if (!fOwner || !args)
                return kIOReturnBadArgument;
            return fOwner->handleStructCall(fTask,
                                            args->structureInput, args->structureInputSize,
                                            args->structureOutput, args->structureOutputSize);
        }
        return kIOReturnUnsupported;
    }

private:
    task_t    fTask  = TASK_NULL;
    AppleSMC *fOwner = nullptr;
};

OSDefineMetaClassAndStructors(AppleSMCFamily, IOService)
OSDefineMetaClassAndStructors(AppleSMC, IOService)
OSDefineMetaClassAndStructors(AppleSMCClient, IOUserClient)

inline IOReturn AppleSMC::newUserClient(task_t owningTask, void *securityID, UInt32 type,
                                        OSDictionary *properties, IOUserClient **handler)
{
    if (!handler)
        return kIOReturnBadArgument;
    *handler = nullptr;
    if (type != 1u) {
        // thermalmonitord retries type 0 once per second. Do not allocate a
        // new property and append to the kernel log for every such retry.
        if (fLock) {
            IOLockLock(fLock);
            const uint32_t n = ++fRefusedClientCount;
            if ((n & (n - 1u)) == 0)
                setProperty("X1EAppleSmcRefusedClientsSample", static_cast<unsigned long long>(n), 32u);
            IOLockUnlock(fLock);
        }
        return kIOReturnUnsupported;
    }

    AppleSMCClient *client = OSTypeAlloc(AppleSMCClient);
    if (!client)
        return kIOReturnNoMemory;
    if (!client->initWithTask(owningTask, securityID, type, properties)) {
        client->release();
        return kIOReturnError;
    }
    if (!client->attach(this)) {
        client->release();
        return kIOReturnError;
    }
    if (!client->start(this)) {
        client->detach(this);
        client->release();
        return kIOReturnError;
    }
    *handler = client;
    return kIOReturnSuccess;
}

inline IOReturn AppleSMC::newUserClient(task_t owningTask, void *securityID, UInt32 type,
                                        IOUserClient **handler)
{
    return newUserClient(owningTask, securityID, type, nullptr, handler);
}
