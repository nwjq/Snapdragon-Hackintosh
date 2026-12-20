// SPDX-License-Identifier: MIT
#include "i2c-hid.h"
#include <assert.h>
#include <string.h>

// Read-only fake HID descriptor register. Any SET_POWER or RESET is a test failure.
static uint8_t data[I2C_HID_DESC_BYTES] = {
    30,0, 0,1, 176,0, 2,0, 3,0, 32,0, 4,0, 8,0, 5,0, 6,0, 0xc6,0xff, 0xff,0xff
};
static uint8_t report[] = {5,1,9,6,0xa1,1,5,7,9,4,0x75,1,0x95,1,0x81,2,0xc0};
static unsigned int reads, selected, input_reads;
static int pending;
static uint16_t length = 3;
static unsigned good_prefix;
static int asserted(void *ctx) { (void)ctx; return pending != 0; }
int geni_i2c_write(struct geni_i2c *c, uint8_t addr, const uint8_t *p, uint32_t n, int stretch)
{
    assert(c && addr == 0x3a && stretch && n == 2 && (p[0] == 1 || p[0] == 2) && !p[1]);
    selected = p[0];
    return 0;
}
int geni_i2c_read(struct geni_i2c *c, uint8_t addr, uint8_t *p, uint32_t n)
{
    if (n == 32) {
        input_reads++;
        if (pending < 0)
            return GENI_I2C_NACK;
        assert(pending > 0);
        --pending;
        uint16_t size = input_reads <= good_prefix ? 3 : length;
        p[0] = (uint8_t)size;
        p[1] = (uint8_t)(size >> 8);
        p[2] = pending & 1;
        return 0;
    }
    assert(c && addr == 0x3a && (selected == 1 ? n == sizeof(data) : n == sizeof(report)));
    memcpy(p, selected == 1 ? data : report, n);
    reads++;
    return 0;
}
int main(void)
{
    struct geni_i2c bus = {.started = 1};
    struct i2c_hid_config cfg;
    struct i2c_hid_dev dev;
    i2c_hid_default_config(&cfg, 0x3a, 1);
    cfg.expect_vendor = 0x048d;
    cfg.expect_product = 0x8987;
    assert(!i2c_hid_begin(&dev, &bus, &cfg, NULL, NULL));
    for (unsigned i = 0; i < cfg.max_init_errors; i++) {
        assert(i2c_hid_step(&dev) == cfg.init_retry_us);
        assert(!dev.have_desc && dev.state == I2C_HID_S_DESC);
    }
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE);
    assert(reads == cfg.max_init_errors + 1 && dev.failure == I2C_HID_F_IDENTITY);
    assert(dev.stats.bad_desc == reads && !dev.stats.bad_rdesc);

    assert(!i2c_hid_begin(&dev, &bus, &cfg, NULL, NULL));
    assert(i2c_hid_step(&dev) == cfg.init_retry_us);
    data[20] = 0x8d;
    data[21] = 4;
    data[22] = 0x87;
    data[23] = 0x89;
    assert(!i2c_hid_step(&dev));
    assert(dev.state == I2C_HID_S_POWER_ON && dev.have_desc);
    assert(dev.stats.bad_desc == 1 && !dev.stats.bad_rdesc);
    assert(dev.desc.vendor_id == cfg.expect_vendor && dev.desc.product_id == cfg.expect_product);

    // A persistent change must never replace the original descriptor.
    dev.state = I2C_HID_S_DESC;
    data[24]++;
    for (unsigned i = 1; i < cfg.max_init_errors; ++i) {
        assert(i2c_hid_step(&dev) == cfg.init_retry_us);
        assert(dev.desc_raw[24] != data[24] && dev.state == I2C_HID_S_DESC);
    }
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE && dev.failure == I2C_HID_F_IDENTITY);

    // Malformed descriptors get the same bounded read-only treatment.
    data[0] = 0;
    cfg.max_init_errors = 1;
    assert(!i2c_hid_begin(&dev, &bus, &cfg, NULL, NULL));
    assert(i2c_hid_step(&dev) == cfg.init_retry_us);
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE && dev.failure == I2C_HID_F_DESCRIPTOR);

    data[0] = sizeof(data);
    data[4] = sizeof(report);
    assert(!i2c_hid_begin(&dev, &bus, &cfg, NULL, NULL));
    assert(!i2c_hid_step(&dev));
    dev.state = I2C_HID_S_RDESC;
    report[16] = 0x75; // Truncated item instead of End Collection.
    assert(i2c_hid_step(&dev) == cfg.init_retry_us);
    assert(dev.state == I2C_HID_S_RDESC && !dev.have_rdesc);
    report[16] = 0xc0;
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE);
    assert(dev.have_rdesc && dev.state == I2C_HID_S_READY && dev.init_errors == 0);
    assert(!dev.stats.bad_desc && dev.stats.bad_rdesc == 1);
    // A stuck attention line during IRQ, sleep or wake must not skip delays.
    i2c_hid_set_attention(&dev, asserted, NULL);
    assert(i2c_hid_run(&dev) == I2C_HID_R_OK);
    assert(i2c_hid_drain(&dev) == cfg.poll_us && !input_reads);
    // A successful burst after a NACK clears the error streak and drains the FIFO.
    pending = -1;
    assert(i2c_hid_drain(&dev) == cfg.poll_us && dev.consecutive_errors == 1);
    pending = cfg.max_reads_per_tick + 1;
    assert(i2c_hid_drain(&dev) == cfg.poll_us && pending == 0);
    assert(dev.stats.reports == cfg.max_reads_per_tick + 1 && !dev.consecutive_errors);

    // Holding attention without a usable frame must not monopolize the shared bus.
    const uint16_t invalid[] = {0, 2, 0xffff, 1, 33, 4};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        length = invalid[i];
        pending = 20;
        input_reads = 0;
        assert(i2c_hid_drain(&dev) == cfg.poll_us);
        assert(input_reads == 1 && pending == 19 && dev.input_stalled);
        assert(!dev.consecutive_errors && dev.state == I2C_HID_S_RUNNING);
    }
    assert(dev.stats.empty == 2 && dev.stats.bogus == 1);
    assert(dev.stats.bad_length == 2 && dev.stats.wrong_size == 1);
    // Stop at the first empty frame even after useful data in the same group.
    pending = 20;
    input_reads = 0;
    good_prefix = 2;
    length = 0;
    unsigned delivered = dev.stats.reports;
    assert(i2c_hid_drain(&dev) == cfg.poll_us && dev.input_stalled);
    assert(input_reads == 3 && dev.stats.reports == delivered + 2);
    good_prefix = 0;
    // A full valid burst can still drain up to four groups in one IRQ.
    length = 3;
    pending = 4 * cfg.max_reads_per_tick + 1;
    assert(i2c_hid_drain(&dev) == cfg.poll_us && pending == 1 && !dev.input_stalled);
    assert(i2c_hid_drain(&dev) == cfg.poll_us && !pending);

    input_reads = 0;
    pending = -1;
    for (unsigned i = 1; i < cfg.max_consecutive_errors; i++) {
        assert(i2c_hid_drain(&dev) == cfg.poll_us && input_reads == i);
        assert(dev.state == I2C_HID_S_RUNNING && dev.consecutive_errors == i);
    }
    unsigned before = reads;
    assert(i2c_hid_drain(&dev) == cfg.init_retry_us);
    assert(dev.state == I2C_HID_S_DESC && input_reads == cfg.max_consecutive_errors);
    assert(dev.stats.reinits == 1 && dev.stats.transfer_errors == cfg.max_consecutive_errors + 1);
    assert(i2c_hid_drain(&dev) == I2C_HID_NO_WAKE && reads == before);
    // Reinitialization may see the same transient malformed reads as cold boot.
    data[2] = 1;
    assert(i2c_hid_step(&dev) == cfg.init_retry_us && reads == before + 1);
    assert(dev.desc_raw[2] == 0 && dev.state == I2C_HID_S_DESC);
    data[2] = 0;
    assert(!i2c_hid_step(&dev) && reads == before + 2);
    assert(dev.state == I2C_HID_S_POWER_ON && i2c_hid_drain(&dev) == I2C_HID_NO_WAKE);

    dev.state = I2C_HID_S_RDESC;
    report[9]++;
    // Device and report descriptor reads share the same error budget.
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE && dev.failure == I2C_HID_F_IDENTITY);
    assert(dev.rdesc[9] != report[9]);
    assert(dev.stats.bad_desc == 1 && dev.stats.bad_rdesc == 2);

    // With budget left, retry the report register without another reset.
    report[9]--;
    assert(!i2c_hid_begin(&dev, &bus, &cfg, NULL, NULL));
    assert(!i2c_hid_step(&dev));
    dev.state = I2C_HID_S_RDESC;
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE && !i2c_hid_run(&dev));
    dev.state = I2C_HID_S_RDESC;
    report[9]++;
    assert(i2c_hid_step(&dev) == cfg.init_retry_us && dev.state == I2C_HID_S_RDESC);
    assert(dev.rdesc[9] != report[9]);
    report[9]--;
    assert(i2c_hid_step(&dev) == cfg.poll_us && dev.state == I2C_HID_S_RUNNING && !dev.init_errors);

    // Separate outages must not exhaust the lifetime of the keyboard or touchpad.
    i2c_hid_set_attention(&dev, asserted, NULL);
    const unsigned outages = cfg.max_reinit + 1;
    for (unsigned i = 0; i < outages + cfg.max_reinit; ++i) {
        pending = -1;
        for (unsigned j = 1; j < cfg.max_consecutive_errors; ++j)
            assert(i2c_hid_drain(&dev) == cfg.poll_us);
        assert(i2c_hid_drain(&dev) == cfg.init_retry_us && dev.state == I2C_HID_S_DESC);
        assert(!i2c_hid_step(&dev) && dev.state == I2C_HID_S_POWER_ON);
        dev.state = I2C_HID_S_RDESC; // Skip the fake bus's unsupported power/reset writes.
        assert(i2c_hid_step(&dev) == cfg.poll_us && dev.state == I2C_HID_S_RUNNING);
        length = i < outages ? 3 : 0;
        pending = 1;
        assert(i2c_hid_drain(&dev) == cfg.poll_us && !pending);
        assert(dev.stats.reinits == i + 1);
    }
    // A device that returns only empty frames still hits the consecutive limit.
    pending = -1;
    for (unsigned j = 1; j < cfg.max_consecutive_errors; ++j)
        assert(i2c_hid_drain(&dev) == cfg.poll_us);
    assert(i2c_hid_drain(&dev) == I2C_HID_NO_WAKE && dev.failure == I2C_HID_F_REINIT);

    assert(!i2c_hid_begin(&dev, &bus, &cfg, NULL, NULL));
    assert(!i2c_hid_step(&dev));
    dev.state = I2C_HID_S_RDESC;
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE && !i2c_hid_run(&dev));
    dev.state = I2C_HID_S_RDESC;
    report[9]++;
    assert(i2c_hid_step(&dev) == cfg.init_retry_us);
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE && dev.failure == I2C_HID_F_IDENTITY);
    return 0;
}
