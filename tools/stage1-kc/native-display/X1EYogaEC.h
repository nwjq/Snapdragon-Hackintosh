// SPDX-License-Identifier: MIT
// X1E embedded controller over Qualcomm GENI I2C5 (0x00B94000, addr 0x76).
// Yoga Slim 7x and SFA14-11 fan speed:
//   Write { 0x22, 0x01 } with repeated-start (STOP_STRETCH), Read 3 bytes { 0x02, rpm_lo, rpm_hi }.
//   Read byte data 0x24 returns fan ID and the firmware profile.
// Bounded microsecond polling only; never modifies clocks, GPIOs, or firmware cooling curves.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include "../native-input/geni-i2c.h"

namespace x1e_yoga_ec {

static constexpr uint64_t kI2c5PhysBase     = 0x00B94000ULL;
static constexpr uint64_t kI2c5PhysSize     = 0x00004000ULL;
static constexpr uint8_t  kEcI2cAddr        = 0x76u;

static inline uint32_t rd32(volatile uint8_t *b, uint32_t off) {
    return *reinterpret_cast<volatile uint32_t *>(b + off);
}
static inline void wr32(volatile uint8_t *b, uint32_t off, uint32_t v) {
    *reinterpret_cast<volatile uint32_t *>(b + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void cancelCmd(volatile uint8_t *b, void (*delayUs)(uint32_t)) {
    if (!(rd32(b, GENI_STATUS) & GENI_M_ACTIVE)) return;
    wr32(b, GENI_M_CMD_CTRL, GENI_CMD_CANCEL);
    for (int i = 0; i < 100; ++i) {
        if (rd32(b, GENI_M_IRQ_STATUS) & GENI_IRQ_CANCEL) break;
        delayUs(20);
    }
    wr32(b, GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
    if (rd32(b, GENI_STATUS) & GENI_M_ACTIVE) {
        wr32(b, GENI_M_CMD_CTRL, GENI_CMD_ABORT);
        for (int i = 0; i < 100; ++i) {
            if (rd32(b, GENI_M_IRQ_STATUS) & GENI_IRQ_ABORT) break;
            delayUs(20);
        }
        wr32(b, GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
    }
}

struct FanResult {
    int rc;           // 0 = OK, negative = error
    uint32_t rpm;
    uint32_t fwRev;
    uint32_t irqSt;
    uint8_t  reply[4];
};

static inline uint32_t waitDone(volatile uint8_t *b, void (*delayUs)(uint32_t)) {
    for (int i = 0; i < 200; ++i) {
        const auto status = rd32(b, GENI_M_IRQ_STATUS);
        if (status & (GENI_IRQ_DONE | GENI_IRQ_ERRORS)) return status;
        delayUs(25);
    }
    return rd32(b, GENI_M_IRQ_STATUS);
}

// The fan command holds the bus for a repeated start. A standalone SMBus
// write ends with STOP. Never cancel a command we did not start.
static inline int writeCommand(volatile uint8_t *b, uint8_t reg, uint8_t value, bool hold,
                               void (*delayUs)(uint32_t), uint32_t &irq, bool commandOnly) {
    if (!b) return -1;
    if (((rd32(b, GENI_FW_REVISION_RO) >> 8) & 0xffu) != GENI_PROTOCOL_I2C) return -2;
    if (rd32(b, GENI_STATUS) & GENI_M_ACTIVE) return -3;
    wr32(b, GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
    wr32(b, GENI_I2C_TX_TRANS_LEN, commandOnly ? 1u : 2u);
    wr32(b, GENI_M_CMD0, (GENI_I2C_OP_WRITE << GENI_OPCODE_SHIFT) |
         (kEcI2cAddr << GENI_I2C_ADDR_SHIFT) | (hold ? GENI_I2C_STOP_STRETCH : 0u));
    wr32(b, GENI_TX_FIFO, reg | ((uint32_t)value << 8));
    irq = waitDone(b, delayUs);
    wr32(b, GENI_M_IRQ_CLEAR, irq);
    if ((irq & GENI_IRQ_DONE) && !(irq & GENI_IRQ_ERRORS)) return 0;
    cancelCmd(b, delayUs);
    return -4;
}

static inline int writeByte(volatile uint8_t *b, uint8_t reg, uint8_t value, bool hold,
                            void (*delayUs)(uint32_t), uint32_t &irq) {
    return writeCommand(b, reg, value, hold, delayUs, irq, false);
}

enum class FanQuery { speed, profile };
static inline FanResult readFan(volatile uint8_t *b, void (*delayUs)(uint32_t), FanQuery query) {
    const bool profile = query == FanQuery::profile;
    FanResult r{};
    if (b) r.fwRev = rd32(b, GENI_FW_REVISION_RO);
    r.rc = profile ? writeCommand(b, 0x24, 0, true, delayUs, r.irqSt, true) :
                     writeByte(b, 0x22, 1, true, delayUs, r.irqSt);
    if (r.rc) return r;

    // Single byte for profile, or 3 bytes { len=2, rpm_lo, rpm_hi }.
    wr32(b, GENI_M_IRQ_CLEAR, 0xFFFFFFFFu);
    wr32(b, GENI_I2C_RX_TRANS_LEN, profile ? 1u : 3u);
    wr32(b, GENI_M_CMD0, (GENI_I2C_OP_READ << GENI_OPCODE_SHIFT) |
         (kEcI2cAddr << GENI_I2C_ADDR_SHIFT));
    const uint32_t st = waitDone(b, delayUs);
    r.irqSt = st;
    if (!(st & GENI_IRQ_DONE) || (st & GENI_IRQ_ERRORS)) {
        wr32(b, GENI_M_IRQ_CLEAR, st);
        cancelCmd(b, delayUs);
        r.rc = -5;
        return r;
    }

    uint32_t rxWords = rd32(b, GENI_RX_FIFO_STATUS) & 0x1FFFFFFu;
    uint32_t w0 = (rxWords > 0u) ? rd32(b, GENI_RX_FIFO) : 0u;
    wr32(b, GENI_M_IRQ_CLEAR, st);

    r.reply[0] = (uint8_t)(w0 & 0xFFu);
    r.reply[1] = (uint8_t)((w0 >> 8) & 0xFFu);
    r.reply[2] = (uint8_t)((w0 >> 16) & 0xFFu);
    r.reply[3] = (uint8_t)((w0 >> 24) & 0xFFu);
    if (profile) {
        if (!rxWords) r.rc = -6;
        return r;
    }
    if (r.reply[0] != 2u) {
        r.rc = -6;
        return r;
    }
    r.rpm = (uint32_t)r.reply[1] | ((uint32_t)r.reply[2] << 8);
    r.rc = 0;
    return r;
}

static inline FanResult readFanRpm(volatile uint8_t *b, void (*delayUs)(uint32_t)) {
    return readFan(b, delayUs, FanQuery::speed);
}

} // namespace x1e_yoga_ec
