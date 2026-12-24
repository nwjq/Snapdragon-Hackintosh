/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host unit test for X1EGpr + X1EAudioReach packet builders & parsers (ASan/UBSan). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "X1EGpr.h"
#include "X1EAudioReach.h"

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int main(void)
{
    uint8_t pkt[X1E_GPR_MAX_PACKET];
    X1EGprPacket dec;
    X1EArFormat f2 = { 48000u, 16u, 2u };
    uint32_t n;

    /* 1. Playback graph open/config packets fit in 1 GLINK 512B intent and decode cleanly */
    n = x1e_ar_open_speaker_device(pkt, sizeof(pkt), 0x2001u, 1u);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_GRAPH_OPEN && dec.dst_port == X1E_AR_APM_IID);
    printf("  open_speaker_device:   %u bytes OK\n", n);

    n = x1e_ar_config_speaker_device(pkt, sizeof(pkt), 0x2001u, 2u, &f2, 0x3u);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_SET_CFG);
    printf("  config_speaker_device: %u bytes OK\n", n);

    n = x1e_ar_open_playback_stream(pkt, sizeof(pkt), 0x2001u, 3u);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_GRAPH_OPEN);
    printf("  open_playback_stream:  %u bytes OK\n", n);

    n = x1e_ar_config_playback_stream(pkt, sizeof(pkt), 0x2001u, 4u, &f2);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_SET_CFG);
    printf("  config_playback_stream:%u bytes OK\n", n);

    n = x1e_ar_config_playback_shmem(pkt, sizeof(pkt), 0x2001u, 5u, &f2);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.dst_port == X1E_AR_IID_PLAY_SHMEM);
    printf("  config_playback_shmem: %u bytes OK\n", n);

    /* 2. Capture graph open/config packets */
    n = x1e_ar_open_mic_device(pkt, sizeof(pkt), 0x2001u, 6u);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_GRAPH_OPEN);
    printf("  open_mic_device:       %u bytes OK\n", n);

    n = x1e_ar_config_mic_device(pkt, sizeof(pkt), 0x2001u, 7u, &f2, 0x3u);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_SET_CFG);
    printf("  config_mic_device:     %u bytes OK\n", n);

    n = x1e_ar_open_capture_stream(pkt, sizeof(pkt), 0x2001u, 8u);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_GRAPH_OPEN);
    printf("  open_capture_stream:   %u bytes OK\n", n);

    n = x1e_ar_config_capture_stream(pkt, sizeof(pkt), 0x2001u, 9u, &f2);
    assert(n > 24u && n <= 512u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_SET_CFG);
    printf("  config_capture_stream: %u bytes OK\n", n);

    /* 3. Lifecycle, map, data, PRM */
    n = x1e_ar_graph_cmd(pkt, sizeof(pkt), 0x2001u, 10u, X1E_AR_OP_GRAPH_PREPARE, X1E_AR_SG_SPEAKER);
    assert(n > 24u && n <= 512u);
    n = x1e_ar_mem_map(pkt, sizeof(pkt), 0x2001u, 11u, 0x18D800000ULL, 65536u);
    assert(n > 24u && n <= 512u);
    n = x1e_ar_write(pkt, sizeof(pkt), 0x2001u, 12u, 0x18D800000ULL, 0x42u, 1920u);
    assert(n > 24u && n <= 512u);
    n = x1e_ar_read(pkt, sizeof(pkt), 0x2001u, 13u, 0x18D810000ULL, 0x42u, 1920u);
    assert(n > 24u && n <= 512u);
    n = x1e_ar_prm_vote(pkt, sizeof(pkt), X1E_AR_PRM_IID, 14u, X1E_AR_HW_MACRO, 1);
    assert(n > 24u && n <= 512u);
    n = x1e_ar_prm_clock(pkt, sizeof(pkt), X1E_AR_PRM_IID, 15u, X1E_AR_CLK_WSA_CORE_MCLK, 19200000u, 1u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_PRM_REQUEST);
    assert(dec.payload_bytes == 52u);
    n = x1e_ar_prm_clock(pkt, sizeof(pkt), X1E_AR_PRM_IID, 16u, X1E_AR_CLK_WSA_CORE_MCLK, 0, 0);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_PRM_RELEASE);
    /* Clock release carries a count and ID only. */
    uint8_t release[8];
    put32(release, 1u);
    put32(release + 4u, X1E_AR_CLK_WSA_CORE_MCLK);
    assert(dec.payload_bytes == 40u && !memcmp(dec.payload + 32u, release, sizeof(release)));

    /* 4. Parse synthetic answers */
    uint8_t pl[56] = {0};
    X1EGprPacket rp = { .dst_domain = X1E_GPR_DOMAIN_APPS, .src_domain = X1E_GPR_DOMAIN_ADSP,
                        .src_port = X1E_AR_APM_IID, .dst_port = 0x2001u, .token = 11u,
                        .opcode = X1E_AR_OP_MEM_MAP_DONE };
    put32(pl, 0x12345678u);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, pl, 4u);
    X1EArAnswer ans;
    assert(x1e_ar_parse(pkt, n, &ans) == X1EArMapped && ans.handle == 0x12345678u && ans.token == 11u);
    rp.opcode = X1E_AR_OP_PRM_RELEASE_DONE;
    put32(pl, 0u);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, pl, 4u);
    assert(x1e_ar_parse(pkt, n, &ans) == X1EArPrmDone && !ans.status);
    put32(pl + 4, 9u);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, pl, 8u);
    assert(x1e_ar_parse(pkt, n, &ans) == X1EArPrmDone && ans.status == 9u);

    rp.opcode = X1E_AR_OP_READ_DONE;
    rp.token = 13u;
    put32(pl + 0, 0u);
    put32(pl + 4, 0x8D810000u);
    put32(pl + 8, 1u);
    put32(pl + 12, 0x12345678u);
    put32(pl + 16, 1920u);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, pl, sizeof(pl));
    assert(x1e_ar_parse(pkt, n, &ans) == X1EArReadDone && ans.data_bytes == 1920u && ans.address == 0x18D810000ULL);
    X1EArAnswer timestamped;
    put32(pl + 20, 0xfedcba99u);
    put32(pl + 24, 0x12345678u);
    put32(pl + 28, 0x80000000u);
    put32(pl + 32, 1u);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, pl, sizeof(pl));
    assert(x1e_ar_parse(pkt, n, &timestamped) == X1EArReadDone);
    assert(memcmp(&ans, &timestamped, sizeof(ans)) == 0);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, pl, 16u);
    assert(x1e_ar_parse(pkt, n, &timestamped) == X1EArBad);

    /* The delay of a path: the question and the answer have the same layout after the headers */
    n = x1e_ar_path_delay(pkt, sizeof(pkt), 0x2001u, 21u, X1E_AR_IID_PLAY_SHMEM, X1E_AR_IID_SPK_DMA);
    assert(n == 24u + 16u + 16u + 24u);
    assert(x1e_gpr_decode(pkt, n, &dec) == X1EGprOk && dec.opcode == X1E_AR_OP_GET_CFG &&
           dec.dst_port == X1E_AR_APM_IID && dec.token == 21u);
    uint8_t delay[44];
    memset(delay, 0, sizeof(delay));
    put32(delay + 4, X1E_AR_APM_IID);
    put32(delay + 8, 0x08001119u);
    put32(delay + 12, 24u);
    put32(delay + 20, 1u);
    put32(delay + 24, X1E_AR_IID_PLAY_SHMEM);
    put32(delay + 32, X1E_AR_IID_SPK_DMA);
    put32(delay + 40, 3125u);
    rp.opcode = X1E_AR_OP_GET_CFG_DONE;
    rp.token = 21u;
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, delay, sizeof(delay));
    assert(x1e_ar_parse(pkt, n, &ans) == X1EArPathDelay && !ans.status && ans.delay_us == 3125u && ans.token == 21u);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, delay, 40u);
    assert(x1e_ar_parse(pkt, n, &ans) == X1EArBad);
    put32(delay + 16, 2u);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, delay, sizeof(delay));
    assert(x1e_ar_parse(pkt, n, &ans) == X1EArPathDelay && ans.status == 2u);
    put32(delay, 7u);
    n = x1e_gpr_encode(pkt, sizeof(pkt), &rp, delay, 4u);
    assert(x1e_ar_parse(pkt, n, &ans) == X1EArPathDelay && ans.status == 7u && !ans.delay_us);

    printf("ALL X1E AUDIOREACH HOST TESTS PASSED!\n");
    return 0;
}
