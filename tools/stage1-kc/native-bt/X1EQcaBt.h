// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// X1EQcaBt: Clean-room H4 transport + WCN7850 QCA bootloader/firmware download + HCI/LE smoke test.
// Protocol sequences follow Linux drivers/bluetooth/btqca.c and hci_qca.c as hardware specifications.

#ifndef X1E_QCA_BT_H
#define X1E_QCA_BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define X1E_BT_MAX_SCAN_ADDRS 8

struct x1e_bt_scan_entry {
    uint8_t addr[6];
    uint8_t addr_type;
    int8_t rssi;
    bool extended;
};

struct x1e_qca_bt_ops {
    void *ctx;
    int (*uart_write)(void *ctx, const uint8_t *data, size_t len, uint32_t timeout_ms);
    size_t (*uart_read)(void *ctx, uint8_t *out, size_t max_len, uint32_t timeout_ms);
    int (*uart_set_baud)(void *ctx, uint32_t baud);
    void (*uart_set_flow)(void *ctx, bool hw_flow);
    void (*uart_flush_rx)(void *ctx);
    void (*delay_ms)(void *ctx, uint32_t ms);
    uint64_t (*now_ms)(void *ctx);
    int (*get_fw)(void *ctx, const char *name, const uint8_t **data, size_t *size);
    void *(*alloc)(void *ctx, size_t size);
    void (*free_mem)(void *ctx, void *ptr, size_t size);
    void (*log)(void *ctx, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
    void (*rx_trace_reset)(void *ctx, bool en);
    void (*rx_trace_dump)(void *ctx, const char *tag);
    bool allow_ibs;
};

struct x1e_qca_bt_info {
    uint32_t product_id;
    uint32_t soc_id;
    uint16_t rom_ver;
    uint16_t patch_ver;
    uint16_t board_id;
    bool use_ibs;
    uint8_t hci_version;
    uint16_t hci_revision;
    uint8_t lmp_version;
    uint16_t manufacturer;
    uint16_t lmp_subversion;
    uint8_t features[8];
    uint8_t bdaddr[6];
    char nvm_name[32];
    char build_info[96];
    uint32_t rampatch_segs;
    uint32_t nvm_segs;
    uint32_t ibs_bytes_skipped;
    uint32_t hw_errors;
    uint32_t le_reports;
    uint32_t le_unique_count;
    struct x1e_bt_scan_entry le_entries[X1E_BT_MAX_SCAN_ADDRS];
};

int x1e_qca_bt_boot(const struct x1e_qca_bt_ops *ops, uint32_t target_baud,
                    const uint8_t bdaddr[6], bool run_le_scan,
                    struct x1e_qca_bt_info *info);

#ifdef __cplusplus
}
#endif

#endif // X1E_QCA_BT_H
