// SPDX-License-Identifier: MIT
#include "AcerEc.h"
#include <cassert>
#include <initializer_list>

static uint32_t regs[GENI_WINDOW_BYTES / 4];
static auto *base = reinterpret_cast<volatile uint8_t *>(regs);
static unsigned retries, elapsed;
static uint32_t response;

// After our own command times out, make the controller acknowledge either
// cancellation or (if it ignored cancellation) abort.
static unsigned finish;
static void stuck(uint32_t us)
{
    elapsed += us;
    const auto cmd = regs[GENI_M_CMD_CTRL / 4];
    if (!cmd) regs[GENI_STATUS / 4] = GENI_M_ACTIVE;
    if (cmd == finish) {
        regs[GENI_M_IRQ_STATUS / 4] = cmd == 4 ? (1u << 4) : (1u << 5);
        regs[GENI_STATUS / 4] = 0;
    }
}

static void tick(uint32_t us)
{
    elapsed += us;
    regs[GENI_M_IRQ_STATUS / 4] = response;
}

static void retry(uint32_t ms)
{
    assert(ms == 50);
    ++retries;
}

int main()
{
    acer_ec::Standby s;
    auto notify = [&](bool enter) { return s.notify(enter, base, tick, retry); };
    assert(!notify(false));
    assert(notify(true) && !s.pending && s.lastEnter == -2);
    regs[GENI_FW_REVISION_RO / 4] = 0x303;
    regs[GENI_STATUS / 4] = GENI_M_ACTIVE;
    assert(notify(true) && s.lastEnter == -3 && !s.pending && retries == 4);
    assert(!regs[GENI_M_CMD_CTRL / 4] && !regs[GENI_M_CMD0 / 4]);
    regs[GENI_STATUS / 4] = 0;
    retries = 0;
    response = GENI_IRQ_DONE;
    assert(notify(true) && s.pending && !s.lastEnter && !notify(true));
    assert(regs[GENI_M_CMD0 / 4] == ((1u << 27) | (0x76u << 9)));
    assert(regs[GENI_I2C_TX_TRANS_LEN / 4] == 2 && regs[GENI_TX_FIFO / 4] == 0x123);
    assert(notify(false) && !s.pending && !s.lastExit && !notify(false));
    assert(regs[GENI_TX_FIFO / 4] == 0x23 && s.entries == 1 && s.exits == 1 && !retries);
    for (auto irq : {1u << 10, 1u << 12, 1u << 13, 1u << 3}) {
        regs[GENI_M_IRQ_STATUS / 4] = irq | GENI_IRQ_DONE;
        assert(notify(true) && s.pending && s.lastEnter == -4);
        assert(notify(false) && s.pending && s.lastExit == -4);
        regs[GENI_M_IRQ_STATUS / 4] = GENI_IRQ_DONE;
        assert(notify(false) && !s.pending && !s.lastExit);
    }
    // A silent controller cannot hold up the power coordinator indefinitely.
    regs[GENI_M_IRQ_STATUS / 4] = response = 0;
    retries = elapsed = 0;
    assert(notify(true) && s.pending && s.lastEnter == -4 && retries == 4 && elapsed == 25000);
    response = GENI_IRQ_DONE;
    assert(notify(false) && !s.pending);
    for (unsigned command : {4u, 2u}) {
        finish = command;
        regs[GENI_M_IRQ_STATUS / 4] = regs[GENI_M_CMD_CTRL / 4] = elapsed = 0;
        uint32_t status = 0;
        assert(x1e_yoga_ec::writeByte(base, 0x23, 0, false, stuck, status) == -4);
        assert(regs[GENI_M_CMD_CTRL / 4] == finish && !regs[GENI_STATUS / 4]);
        assert(elapsed == (command == 4 ? 5020 : 7020));
    }
    // Fan reads still use the repeated START sequence and a length byte.
    regs[GENI_M_IRQ_STATUS / 4] = 0;
    regs[GENI_RX_FIFO_STATUS / 4] = 1;
    regs[GENI_RX_FIFO / 4] = 0x096002;
    auto fan = x1e_yoga_ec::readFanRpm(base, tick);
    assert(fan.rc == 0 && fan.rpm == 2400 && regs[GENI_TX_FIFO / 4] == 0x122);
    assert(regs[GENI_M_CMD0 / 4] == ((2u << 27) | (0x76u << 9)));
    regs[GENI_RX_FIFO / 4] = 0x16;
    auto profile = x1e_yoga_ec::readFan(base, tick, x1e_yoga_ec::FanQuery::profile);
    assert(!profile.rc && profile.reply[0] == 0x16 && !profile.rpm);
    assert(regs[GENI_TX_FIFO / 4] == 0x24 && regs[GENI_I2C_TX_TRANS_LEN / 4] == 1);
    assert(regs[GENI_I2C_RX_TRANS_LEN / 4] == 1);
    assert(acer_ec::readProfile(base, tick) == 6);
    regs[GENI_RX_FIFO / 4] = 0x06;
    assert(acer_ec::readProfile(base, tick) == 6);
    for (auto bad : {0x00u, 0x0fu, 0x10u, 0x18u, 0x22u, 0xffu}) {
        regs[GENI_RX_FIFO / 4] = bad;
        assert(acer_ec::readProfile(base, tick) < 0);
    }
    assert(acer_ec::requestProfile(base, tick, 0) < 0);
    assert(acer_ec::requestProfile(base, tick, 8) < 0);
    assert(acer_ec::requestProfile(base, tick, 2) == 0);
    assert(regs[GENI_TX_FIFO / 4] == 0x1224 && regs[GENI_I2C_TX_TRANS_LEN / 4] == 2);
    assert(!(regs[GENI_M_CMD0 / 4] & GENI_I2C_STOP_STRETCH));
    acer_ec::Cooling c;
    assert(c.profile(0, true) == 6 && c.profile(0, false) == 7);
    assert(c.profile(1, true) == 2 && c.profile(1, false) == 3);
    assert(c.profile(2, true) == 1 && c.profile(2, false) == 1);
    regs[GENI_RX_FIFO / 4] = 0x16;
    c.update(2, base, tick);
    assert(c.needed(2) && c.actual == 6 && regs[GENI_TX_FIFO / 4] == 0x1224);
    regs[GENI_RX_FIFO / 4] = 2;
    c.update(2, base, tick);
    assert(!c.needed(2) && c.actual == 2 && regs[GENI_TX_FIFO / 4] == 0x24);
    assert(c.needed(1));
    regs[GENI_RX_FIFO / 4] = 0xff;
    for (int i = 0; i < 10; ++i) c.update(1, base, tick);
    assert(!c.needed(1) && c.attempts == 4 && c.actual < 0);
    assert(regs[GENI_TX_FIFO / 4] == 0x24 && c.needed(2));
    regs[GENI_RX_FIFO_STATUS / 4] = 0;
    assert(x1e_yoga_ec::readFan(base, tick, x1e_yoga_ec::FanQuery::profile).rc == -6);
    assert(x1e_yoga_ec::readFanRpm(base, tick).rc == -6);
}
