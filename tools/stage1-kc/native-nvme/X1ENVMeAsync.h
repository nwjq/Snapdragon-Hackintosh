/* SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 * X1ENVMeAsync.h — a second I/O queue whose completions raise an interrupt. Commands address the caller's pages, up to 64 at a time.
 * The first queue stays as it is, one polled command at a time, for the kernel log, panics and buffers NVMe cannot address.
 * A command that does not come back makes the owner restart the SSD, and everything that was out is sent once more.
 *
 * The SSD's MSI goes to the MSI receiver inside the PCIe controller, as the Wi-Fi's does, which raises SPI 773 for the PCIe 6a port.
 * Written from the NVMe Base Specification, the PCIe specification and the interrupt numbers in Linux's hamoa.dtsi.
 */
#pragma once

#include "X1ENVMePrp.h"
#include <kern/thread_call.h>

extern "C" IOReturn armcpu_spi_attach(uint32_t intid, bool edge, void (*handler)(void *), void *context, uint32_t *readback,
                                      uint64_t *router);

class X1ENVMeAsync {
public:
    static constexpr uint32_t kSlots = 64, kEntries = 128, kMaxBytes = 1024 * 1024;
    static constexpr uint32_t kLostMs = 10000, kUnmapMs = 60000, kSends = 4;
    static constexpr uint16_t kQueueID = 2;
    struct Stats {
        uint64_t commands, irqs, bytes, errors, stalls, again;
        uint32_t most, waited;      // commands in flight at most, requests that found all slots taken
    };

    // At most that many bytes in a command, by the SSD's own limit. lost is called in thread context, without locks.
    bool alloc(uint64_t limit, void (*lost)(void *), void *owner)
    {
        lost_ = lost;
        owner_ = owner;
        if (limit < maxBytes_) maxBytes_ = (uint32_t)limit;
        lock_ = IOLockAlloc();
        reap_ = thread_call_allocate_with_options(reapEntry, this, THREAD_CALL_PRIORITY_KERNEL_HIGH, THREAD_CALL_OPTIONS_ONCE);
        watch_ = thread_call_allocate_with_options(watchEntry, this, THREAD_CALL_PRIORITY_KERNEL, THREAD_CALL_OPTIONS_ONCE);
        if (!lock_ || !reap_ || !watch_ || !sq_.alloc(kEntries * sizeof(SQE)) || !cq_.alloc(kPageSize) || !msi_.alloc(kPageSize))
            return false;
        for (Slot &s : slots_) if (!s.list.alloc(kPageSize)) return false;
        return true;
    }
    uint64_t sqAddress() const { return sq_.pa; }
    uint64_t cqAddress() const { return cq_.pa; }

    // The SSD sends one MSI for all queues; the controller takes writes to that address and sets its status bit.
    IOReturn connect(const Mapping &root, const Mapping &card, const Mapping &bar, uint32_t sqDoorbell, uint32_t cqDoorbell)
    {
        root_ = &root;
        bar_ = &bar;
        sqDoorbell_ = sqDoorbell;
        cqDoorbell_ = cqDoorbell;
        uint32_t cap = card.r32(0x34) & 0xfc;
        for (int n = 0; cap && (card.r32(cap) & 0xff) != 0x05; ++n) cap = n < 48 ? (card.r32(cap) >> 8) & 0xfc : 0;
        if (!cap) return kIOReturnUnsupported;
        const uint32_t control = card.r32(cap);
        const bool wide = (control >> 23) & 1;
        if (!wide && msi_.pa >> 32) return kIOReturnUnsupported;
        root.w32(0x828, 0);
        root.w32(0x820, (uint32_t)msi_.pa);
        root.w32(0x824, (uint32_t)(msi_.pa >> 32));
        root.w32(0x82c, 0);
        root.w32(0x830, 0xffffffffu);
        uint32_t readback = 0;
        uint64_t router = 0;
        const IOReturn rc = armcpu_spi_attach(32u + 773u, false, irqEntry, this, &readback, &router);
        if (rc != kIOReturnSuccess) return rc;
        root.w32(0x828, 1);
        card.w32(cap + 4, (uint32_t)msi_.pa);
        if (wide) card.w32(cap + 8, (uint32_t)(msi_.pa >> 32));
        card.w32(cap + (wide ? 12 : 8), 0);
        if (control & (1u << 24)) card.w32(cap + (wide ? 16 : 12), 0);
        card.w32(cap, (control & 0xff8fffffu) | (1u << 16));
        return kIOReturnSuccess;
    }

    // Whether NVMe can address the buffer as it is.
    static bool fits(IOMemoryDescriptor *buffer, uint64_t bytes)
    {
        for (uint64_t at = 0; at < bytes; at += kMaxBytes) {
            X1ENVMePrp prp;
            prp.room = kListEntries;
            if (!walk(prp, buffer, at, bytes - at < kMaxBytes ? bytes - at : kMaxBytes)) return false;
        }
        return true;
    }

    // Takes a prepared buffer and completes it when done.
    IOReturn transfer(IOMemoryDescriptor *buffer, bool write, bool fua, uint64_t lba, uint64_t bytes, uint32_t blockSize,
                      IOStorageCompletion *completion)
    {
        Request *r = IONew(Request, 1);
        if (!r) return kIOReturnNoMemory;
        *r = Request();
        r->buffer = buffer;
        r->command.cdw0 = write ? 0x01 : 0x02;
        r->command.cdw12 = fua ? 1u << 30 : 0;
        r->lba = lba;
        r->bytes = bytes;
        r->blockSize = blockSize;
        if (completion) r->completion = *completion;
        accept(r);
        return kIOReturnSuccess;
    }

    // Any other command, sleeping until it is done. Returns the NVMe status, or -1 after timeoutMs, and then what the
    // command points to must stay. 0 waits for good, a lost command is sent again or fails.
    int run(const SQE &command, uint32_t timeoutMs = 0)
    {
        Request *r = IONew(Request, 1);
        if (!r) return -1;
        *r = Request();
        r->command = command;
        r->waited = true;
        accept(r);
        AbsoluteTime deadline;
        clock_interval_to_deadline(timeoutMs, kMillisecondScale, &deadline);
        IOLockLock(lock_);
        while (!r->done)
            if (!timeoutMs) IOLockSleep(lock_, r, THREAD_UNINT);
            else if (IOLockSleepDeadline(lock_, r, deadline, THREAD_UNINT) == THREAD_TIMED_OUT) break;
        const bool done = r->done;
        const int status = done ? r->status : -1;
        r->waited = false;          // a late completion frees it
        IOLockUnlock(lock_);
        if (done) IODelete(r, Request, 1);
        return status;
    }

    Stats stats() const { return stats_; }

    // Whether a command is out for longer than any takes.
    bool lost()
    {
        IOLockLock(lock_);
        const bool result = lostLocked();
        IOLockUnlock(lock_);
        return result;
    }

    // Around a restart of the SSD, which forgets its queues. Nothing is sent or looked at in between. started: it has
    // stopped, uses no buffer any more, and the queues exist again. Otherwise everything waits for the next try.
    void hold() { IOLockLock(lock_); }
    void release(bool started)
    {
        Request *finished = nullptr;
        if (started) {
            tail_ = head_ = 0;
            phase_ = 1;
            bzero(cq_.va, cq_.size);
            for (Slot &slot : slots_) {
                if (!slot.request) continue;
                if (slot.sends < kSends) {
                    send(slot);
                    ++stats_.again;
                } else {
                    retire(slot, 0x7ffe, finished);
                }
            }
        } else {
            const uint64_t now = mach_absolute_time();
            for (Slot &slot : slots_) slot.sentAt = now;
        }
        IOLockUnlock(lock_);
        finish(finished);
        pump();
    }


private:
    static constexpr uint32_t kListEntries = kPageSize / sizeof(uint64_t);
    struct Request {
        Request *next = nullptr;
        IOMemoryDescriptor *buffer = nullptr;
        IOStorageCompletion completion{};
        SQE command{};
        uint64_t lba = 0, bytes = 0, sent = 0;
        uint32_t blockSize = 0, inFlight = 0;
        int status = 0;
        bool waited = false, done = false;
        bool allSent() const { return buffer ? sent == bytes : sent != 0; }
    };
    struct Slot {
        DMA list;
        Request *request = nullptr;
        SQE command{};
        uint64_t sentAt = 0;
        uint8_t turn = 0;           // tells a late completion from the command that has the slot now
        uint8_t sends = 0;
    };

    static bool walk(X1ENVMePrp &prp, IOMemoryDescriptor *buffer, uint64_t at, uint64_t bytes)
    {
        while (bytes) {
            IOByteCount len = 0;
            const uint64_t pa = buffer->getPhysicalSegment(at, &len, kIOMemoryMapperNone);
            if (!pa || !len) return false;
            if (len > bytes) len = bytes;
            if (!prp.add(pa, len)) return false;
            at += len;
            bytes -= len;
        }
        return true;
    }

    void accept(Request *r)
    {
        IOLockLock(lock_);
        (last_ ? last_->next : first_) = r;
        last_ = r;
        if (inFlight_ == kSlots) ++stats_.waited;
        IOLockUnlock(lock_);
        pump();
    }

    void pump()
    {
        IOLockLock(lock_);
        while (first_ && inFlight_ < kSlots) {
            Request *r = first_;
            uint32_t i = 0;
            while (slots_[i].request) ++i;
            Slot &slot = slots_[i];
            slot.request = r;
            slot.sends = 0;
            ++r->inFlight;
            if (++inFlight_ > stats_.most) stats_.most = inFlight_;
            const uint64_t at = r->sent, left = r->bytes - at, bytes = left < maxBytes_ ? left : maxBytes_;
            r->sent += r->buffer ? bytes : 1;
            if (r->allSent()) {
                first_ = r->next;
                if (!first_) last_ = nullptr;
            }
            SQE &command = slot.command;
            command = r->command;
            if (r->buffer) {
                X1ENVMePrp prp;
                prp.list = static_cast<uint64_t *>(slot.list.va);
                prp.room = kListEntries;
                command.nsid = 1;
                if (walk(prp, r->buffer, at, bytes)) {
                    const uint64_t lba = r->lba + at / r->blockSize;
                    command.prp1 = prp.first;
                    command.prp2 = prp.second(slot.list.pa);
                    command.cdw10 = (uint32_t)lba;
                    command.cdw11 = (uint32_t)(lba >> 32);
                    command.cdw12 |= (uint32_t)(bytes / r->blockSize) - 1;
                    stats_.bytes += bytes;
                } else {        // fits() said otherwise: flush instead, and fail
                    command.cdw0 = 0;
                    command.cdw12 = 0;
                    r->status = 0x7fff;
                }
            }
            ++stats_.commands;
            send(slot);
            if (!watching_) {
                watching_ = true;
                watchIn(1000);
            }
        }
        IOLockUnlock(lock_);
    }

    void send(Slot &slot)
    {
        ++slot.turn;
        ++slot.sends;
        slot.sentAt = mach_absolute_time();
        slot.command.cdw0 = (slot.command.cdw0 & 0xffffu) | (uint32_t)((&slot - slots_) | slot.turn << 8) << 16;
        static_cast<SQE *>(sq_.va)[tail_] = slot.command;
        tail_ = (tail_ + 1) % kEntries;
        __builtin_arm_dsb(0xf);
        bar_->w32(sqDoorbell_, tail_);
    }

    bool lostLocked() const
    {
        const uint64_t now = mach_absolute_time();
        for (const Slot &slot : slots_) {
            uint64_t limit;
            clock_interval_to_absolutetime_interval((slot.command.cdw0 & 0xff) == 0x09 ? kUnmapMs : kLostMs, kMillisecondScale, &limit);
            if (slot.request && now > slot.sentAt && now - slot.sentAt > limit) return true;
        }
        return false;
    }

    void retire(Slot &slot, int status, Request *&finished)
    {
        Request *r = slot.request;
        slot.request = nullptr;
        --inFlight_;
        --r->inFlight;
        if (status) {
            r->status = status;
            ++stats_.errors;
            IOLog("[x1e-nvme] opcode %#x lba=%llu failed, status %#x\n", r->command.cdw0 & 0xff, r->lba, r->status);
        }
        if (r->inFlight || !r->allSent()) return;
        if (!r->buffer && r->waited) {
            r->done = true;
            IOLockWakeup(lock_, r, true);
        } else {
            r->next = finished;
            finished = r;
        }
    }

    static void finish(Request *finished)
    {
        while (Request *r = finished) {
            finished = r->next;
            if (r->buffer) {
                r->buffer->complete();
                IOStorage::complete(&r->completion, r->status ? kIOReturnIOError : kIOReturnSuccess, r->status ? 0 : r->bytes);
            }
            IODelete(r, Request, 1);
        }
    }

    void reap()
    {
        volatile CQE *cq = static_cast<volatile CQE *>(cq_.va);
        for (;;) {
            uint32_t n = 0;
            Request *finished = nullptr;
            IOLockLock(lock_);
            for (; n < kEntries / 2; ++n) {
                const uint16_t status = cq[head_].status;
                if ((status & 1u) != phase_) break;
                __builtin_arm_dmb(0x1);
                const uint16_t cid = cq[head_].cid;
                head_ = (head_ + 1) % kEntries;
                if (!head_) phase_ ^= 1;
                Slot &slot = slots_[(cid & 0xff) % kSlots];
                if ((cid & 0xff) >= kSlots || !slot.request || slot.turn != cid >> 8) {
                    IOLog("[x1e-nvme] completion %#x for no command\n", cid);
                    continue;
                }
                retire(slot, status >> 1, finished);
            }
            if (n) bar_->w32(cqDoorbell_, head_);
            seen_ += n;
            IOLockUnlock(lock_);
            if (!n) return;
            pump();
            finish(finished);
        }
    }

    // Looks once a second while commands are out, in case an interrupt or a command was lost.
    void watch()
    {
        IOLockLock(lock_);
        const bool stuck = inFlight_ && seen_ == seenBefore_;
        seenBefore_ = seen_;
        watching_ = inFlight_ != 0;
        if (watching_) watchIn(1000);
        if (stuck && !(stats_.stalls++ % 10))
            IOLog("[x1e-nvme] nothing completed in 1 s, %u commands out, CSTS=%#x\n", inFlight_, bar_->r32(kCSTS));
        const bool gone = lostLocked();
        IOLockUnlock(lock_);
        if (stuck) thread_call_enter(reap_);
        if (gone) lost_(owner_);
    }
    void watchIn(uint32_t ms)
    {
        uint64_t deadline;
        clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
        thread_call_enter_delayed(watch_, deadline);
    }

    static void irqEntry(void *arg)
    {
        auto *self = static_cast<X1ENVMeAsync *>(arg);
        const uint32_t status = self->root_->r32(0x830);
        if (status) self->root_->w32(0x830, status);
        ++self->stats_.irqs;
        thread_call_enter(self->reap_);
    }
    static void reapEntry(thread_call_param_t arg, thread_call_param_t) { static_cast<X1ENVMeAsync *>(arg)->reap(); }
    static void watchEntry(thread_call_param_t arg, thread_call_param_t) { static_cast<X1ENVMeAsync *>(arg)->watch(); }

    const Mapping *root_ = nullptr, *bar_ = nullptr;
    uint32_t sqDoorbell_ = 0, cqDoorbell_ = 0;
    DMA sq_, cq_, msi_;
    Slot slots_[kSlots];
    IOLock *lock_ = nullptr;
    thread_call_t reap_ = nullptr, watch_ = nullptr;
    void (*lost_)(void *) = nullptr;
    void *owner_ = nullptr;
    Request *first_ = nullptr, *last_ = nullptr;
    uint32_t inFlight_ = 0, tail_ = 0, head_ = 0;
    uint16_t phase_ = 1;
    uint32_t maxBytes_ = kMaxBytes;
    uint64_t seen_ = 0, seenBefore_ = 0;
    bool watching_ = false;
    Stats stats_{};
};
