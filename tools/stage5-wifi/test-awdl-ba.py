"""从实际编译的独立 Wi-Fi 组件提取协商代码，在宿主注入固件响应。"""

import importlib.util
import subprocess
import tempfile
from pathlib import Path

spec = importlib.util.spec_from_file_location("ath", Path(__file__).with_name("build-ath12k-objs.py"))
ath = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ath)
source = ath.patched_bridge(ath.SRC / ath.AWDL_UNIT)


def extract(begin, end):
    start = source.index(begin)
    return source[start:source.index(end, start)]


mock = r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#define NW_AWDL_HWDP_MAX_PEERS 2
#define NW_AWDL_BA_RX_Q_SLOTS 8
#define READ_ONCE(value) (value)
""" + extract("struct nw_awdl_hwdp_peer {", "struct nw_awdl_rx_dedup {") + r"""
struct nw_awdl_runtime {
    struct { bool enabled; uint8_t self_mac[6]; uint16_t action_seq; } proto;
    struct nw_awdl_hwdp_peer hwdp_peers[2];
    struct nw_awdl_ba_rx_event ba_rx_q[8];
    uint32_t ba_rx_count, ba_rx_tail, ba_rx_head, hwdp_bw_mhz;
    uint64_t hwdp_coex_hold_until_ms;
    uint8_t ba_next_token;
    bool tx_kick;
};
static struct nw_awdl_runtime runtime, *g_awdl_rt = &runtime;
static struct { unsigned peers, ba_resp_rx, ba_req_rx, ba_resp_tx, ba_req_tx; } g_awdl_dp_stats;
static uint8_t nw_awdl_default_bssid[6] = {0x44,0x55};
static int g_awdl_lock, setups, failure, replies;
static uint64_t clock_ms = 100;
static uint8_t last[33];
static uint64_t lx_now_ms(void) { return clock_ms; }
static void lx_shared_spin_lock(int *lock) { assert(!*lock); *lock = 1; }
static void lx_shared_spin_unlock(int *lock) { assert(*lock); *lock = 0; }
static int ensure(void *ctx, const uint8_t *addr, int wide, uint8_t streams) {
    assert(!g_awdl_lock);
    return 0;
}
static int setup(void *ctx, const uint8_t *addr, uint8_t tid, uint16_t win, uint16_t ssn) {
    assert(!g_awdl_lock && tid == 3 && win == 32 && ssn == 0xabc);
    ++setups;
    return failure;
}
static int transmit(void *ctx, const uint8_t *data, size_t bytes, int no_ack) {
    assert(!g_awdl_lock && bytes == sizeof(last));
    memcpy(last, data, bytes);
    ++replies;
    return 0;
}
struct nw_awdl_hw_dp_ops {
    __typeof__(&ensure) ensure_peer;
    __typeof__(&setup) setup_rx_ba;
    __typeof__(&transmit) tx_mgmt;
};
""" + extract("int nw_awdl_ba_rx_hook(", "int nw_awdl_bridge_is_active(") + extract(
    "static size_t awdl_build_addba_action(", "void nw_awdl_bridge_step("
) + r"""
static const struct nw_awdl_hw_dp_ops ops = {ensure, setup, transmit};
static void drain(void) {
    awdl_hwdp_drain_ba_events(&runtime, &ops, NULL);
    assert(!g_awdl_lock && !runtime.ba_rx_count);
}
static void request(const uint8_t da[6]) {
    struct nw_awdl_runtime *rt = &runtime;
    const struct nw_awdl_hw_dp_ops *dp_ops = &ops;
    void *dp_ctx = NULL;
    struct { bool connected; unsigned home_freq_mhz; } coex = {false, 0};
    unsigned dp_freq = 5745;
    uint8_t *self_mac = rt->proto.self_mac;
    uint64_t step_us = clock_ms * 1000;
""" + extract("            lx_shared_spin_lock(&g_awdl_lock);\n            int pidx = awdl_hwdp_find_peer(rt, da);",
              "            int txrc = dp_ops->tx_data(") + r"""
    assert(!g_awdl_lock);
}
int main(void) {
    uint8_t frame[33], peer[6] = {2, 4};
    runtime.proto.enabled = true;
    runtime.proto.action_seq = 0xfff;
    awdl_build_addba_action(frame, runtime.proto.self_mac, peer, nw_awdl_default_bssid,
                            0, 4, 0, 3, 32, 0xabc, 0x135);
    assert(frame[22] == 0x50 && frame[23] == 0x13);
    for (size_t len = 0; len < 33; ++len) nw_awdl_ba_rx_hook(frame, len, 5745);
    assert(!runtime.ba_rx_count);
    nw_awdl_ba_rx_hook(frame, 33, 5745);
    assert(runtime.hwdp_coex_hold_until_ms == 4100);
    failure = -1;
    drain();
    struct nw_awdl_hwdp_peer *slot = &runtime.hwdp_peers[0];
    assert(last[27] == 37 && !slot->ba_rx_ok && last[22] == 0xf0 && last[23] == 0xff);
    failure = 0;
    for (int index = 0; index < 2; ++index) {
        nw_awdl_ba_rx_hook(frame, 33, 5745);
        drain();
        assert(slot->ba_rx_ok && last[27] == 0 && last[29] == 14 && last[30] == 8);
    }
    assert(setups == 2 && replies == 3);
    uint8_t missing[6] = {2, 5};
    request(missing);
    assert(!g_awdl_dp_stats.ba_req_tx);
    runtime.ba_next_token = 255;
    request(peer);
    assert(slot->ba_tx_token == 1 && last[26] == 1);
    clock_ms += 299;
    request(peer);
    assert(g_awdl_dp_stats.ba_req_tx == 1);
    ++clock_ms;
    request(peer);
    assert(g_awdl_dp_stats.ba_req_tx == 2 && slot->ba_tx_token == 2);
    for (int attempt = 0; attempt < 5; ++attempt) {
        awdl_build_addba_action(frame, runtime.proto.self_mac, peer, nw_awdl_default_bssid,
                                1, attempt == 0 ? 1 : 2, attempt == 1 ? 37 : 0,
                                attempt == 2 ? 3 : 0, 64, 0, 1);
        slot->kickout_pending = attempt == 3;
        nw_awdl_ba_rx_hook(frame, 33, 5745);
        drain();
        assert(slot->ba_tx_ok == (attempt == 4));
    }
    clock_ms += 300;
    request(peer);
    assert(g_awdl_dp_stats.ba_req_tx == 2);
    slot->ba_tx_ok = 0;
    nw_awdl_ba_rx_hook(frame, 33, 5745);
    clock_ms += 401;
    drain();
    assert(!slot->ba_tx_ok);
    return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
    binary = Path(directory) / "awdl-ba"
    subprocess.run([ath.CLANG, "-std=gnu11", "-Wall", "-Werror", "-fsanitize=address,undefined",
                    "-x", "c", "-", "-o", binary], input=mock, text=True, check=True)
    subprocess.run([binary], check=True)
print("PASS AWDL ADDBA fields, lock scope, duplicate, rejection, missing peer, retry, token, TID, kickout and expiry")
