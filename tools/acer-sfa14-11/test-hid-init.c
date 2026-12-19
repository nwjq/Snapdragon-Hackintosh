// SPDX-License-Identifier: MIT
#include "i2c-hid.h"
#include <assert.h>
#include <string.h>

// Read-only fake HID descriptor register. Any SET_POWER or RESET is a test failure.
static uint8_t data[I2C_HID_DESC_BYTES] = {
    30,0, 0,1, 176,0, 2,0, 3,0, 32,0, 4,0, 8,0, 5,0, 6,0, 0xc6,0xff, 0xff,0xff
};
static uint8_t report[] = {5,1,9,6,0xa1,1,5,7,9,4,0x75,1,0x95,1,0x81,2,0xc0};
static unsigned int reads, selected;
int geni_i2c_write(struct geni_i2c *c, uint8_t addr, const uint8_t *p, uint32_t n, int stretch)
{
    assert(c && addr == 0x3a && stretch && n == 2 && (p[0] == 1 || p[0] == 2) && !p[1]);
    selected = p[0];
    return 0;
}
int geni_i2c_read(struct geni_i2c *c, uint8_t addr, uint8_t *p, uint32_t n)
{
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

    assert(!i2c_hid_begin(&dev, &bus, &cfg, NULL, NULL));
    assert(i2c_hid_step(&dev) == cfg.init_retry_us);
    data[20] = 0x8d;
    data[21] = 4;
    data[22] = 0x87;
    data[23] = 0x89;
    assert(!i2c_hid_step(&dev));
    assert(dev.state == I2C_HID_S_POWER_ON && dev.have_desc);
    assert(dev.desc.vendor_id == cfg.expect_vendor && dev.desc.product_id == cfg.expect_product);

    // A different descriptor after attachment must still fail at once.
    dev.state = I2C_HID_S_DESC;
    data[24]++;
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
    dev.state = I2C_HID_S_RDESC;
    report[9]++;
    assert(i2c_hid_step(&dev) == I2C_HID_NO_WAKE && dev.failure == I2C_HID_F_IDENTITY);
    return 0;
}
