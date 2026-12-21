// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// Tickets for frames WindowServer hands to the display before their last command buffer reaches the GPU. A swap records the
// newest ticket open when it arrives; the display's copy thread waits until none up to it is open, and only then reads the
// surface's fence. Pure logic, no IOKit: the GPU service holds the lock and does the sleeping.

#ifndef X1E_FRAME_HOLD_H
#define X1E_FRAME_HOLD_H

#include <stdint.h>

namespace x1e_gpu {

class FrameHoldTable {
public:
    static constexpr uint32_t kSlots = 64;

    explicit FrameHoldTable(uint64_t last = 0) : fLast(last) {}

    // A new ticket for `owner`, or 0 when the ticket whose slot it would take is still open.
    uint64_t open(uint64_t owner)
    {
        const uint64_t ticket = fLast + (static_cast<uint32_t>(fLast + 1) ? 1 : 2);   // the low half is a mark: never 0
        if (!owner || (fOpen & bit(ticket)))
            return 0;
        fLast = ticket;
        fOpen |= bit(ticket);
        fOwner[ticket % kSlots] = owner;
        return ticket;
    }

    // Whether `ticket` was open and belonged to `owner`.
    bool close(uint64_t owner, uint64_t ticket)
    {
        if (!live(ticket) || fOwner[ticket % kSlots] != owner)
            return false;
        fOpen &= ~bit(ticket);
        return true;
    }

    // A client went away with tickets open. Returns how many.
    uint32_t closeAll(uint64_t owner)
    {
        uint32_t closed = 0;
        for (uint32_t i = 0; i < kSlots; i++) {
            if ((fOpen >> i & 1) && fOwner[i] == owner) {
                fOpen &= ~(1ULL << i);
                closed++;
            }
        }
        return closed;
    }

    // What a swap arriving now must wait for: the newest ticket's low half, or 0 when none is open.
    uint32_t mark() const { return fOpen ? static_cast<uint32_t>(fLast) : 0; }

    // Whether a ticket no newer than `mark` is still open.
    bool pending(uint32_t low) const
    {
        if (!low || !fOpen)
            return false;
        const uint64_t mark = fLast - static_cast<uint32_t>(static_cast<uint32_t>(fLast) - low);
        const uint64_t oldest = fLast >= kSlots ? fLast - kSlots + 1 : 1;
        for (uint64_t t = oldest; t <= fLast && t <= mark; t++)
            if (fOpen & bit(t))
                return true;
        return false;
    }

private:
    static uint64_t bit(uint64_t ticket) { return 1ULL << (ticket % kSlots); }
    bool live(uint64_t ticket) const
    {
        return ticket && ticket <= fLast && fLast - ticket < kSlots && (fOpen & bit(ticket));
    }

    uint64_t fLast, fOpen = 0;
    uint64_t fOwner[kSlots] = {};
};

} // namespace x1e_gpu
#endif
