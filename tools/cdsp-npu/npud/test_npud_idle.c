/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Run on the X1E with npud active. Keep the same client and mappings
 * throughout. Each iteration changes both inputs and checks every output. */
#include "../x1e_npu.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define CHECK(expr) do { int rc = (expr); if (rc) { fprintf(stderr, "%s: %d\n", #expr, rc); return 1; } } while (0)
enum { N = 64 };

int main(int argc, char **argv) {
    int rounds = argc > 1 ? atoi(argv[1]) : 32;
    int wait_s = argc > 2 ? atoi(argv[2]) : 0;
    if (rounds <= 0 || wait_s < 0) return 2;
    setenv("X1E_NPU_DAEMON", "1", 1);
    x1e_npu_session_t *s = NULL;
    uint32_t h = 0;
    CHECK(x1e_npu_open(&s, 1));
    CHECK(x1e_npu_module_open(s, "file:///libx1e_npu_skel.so?x1e_npu_skel_handle_invoke&_modver=1.0", &h, NULL, 0));
    x1e_npu_buf_t bufs[3] = {0};
    uint32_t dims[] = {N, N, N, X1E_NPU_GEMM_FLAG_TRANSB | X1E_NPU_GEMM_FLAG_FORCE_HMX};
    x1e_npu_arg_t args[4] = {{dims, sizeof(dims), 0, 0}};
    size_t bytes = N * N * sizeof(__fp16);
    for (int j = 0; j < 3; ++j) {
        CHECK(x1e_npu_alloc(s, bytes, 0, &bufs[j]));
        args[1+j] = (x1e_npu_arg_t){NULL, bytes, bufs[j].buf_id, 0};
    }
    __fp16 *a = bufs[0].cpu_ptr, *b = bufs[1].cpu_ptr, *c = bufs[2].cpu_ptr;
    for (int i = 0; i < rounds; ++i) {
        if (wait_s) {
            if (i) sleep(wait_s); /* Automatic idle or a system power transition. */
        } else {
            CHECK(x1e_npu_invoke(s, h, X1E_NPU_SCALARS_MAKE(X1E_NPU_SKEL_METHOD_IDLE,0,0), NULL, 2000));
        }
        for (int j = 0; j < N*N; ++j) {
            a[j] = ((11*j + i) % 257) - 128;
            b[j] = j%N == (j/N + i)%N;
            c[j] = -256;
        }
        uint64_t t = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
        CHECK(x1e_npu_invoke(s, h, X1E_NPU_SCALARS_MAKE(X1E_NPU_SKEL_METHOD_GEMM_FP16,3,1), args, 5000));
        t = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) - t;
        for (int j = 0; j < N*N; ++j) {
            if (c[j] != a[j/N*N + (j%N + i)%N]) {
                fprintf(stderr, "mismatch at iteration %d, result %d\n", i, j);
                return 1;
            }
        }
        uint32_t info[10] = {0};
        x1e_npu_arg_t arg = {info, sizeof(info), 0, 0};
        CHECK(x1e_npu_invoke(s, h, X1E_NPU_SCALARS_MAKE(X1E_NPU_SKEL_METHOD_SYS_INFO,0,1), &arg, 5000));
        if (!info[4] || !(info[5] & 2u)) return 3;
        printf("%d/%d us=%llu KiB=%u MHz=%u\n", i+1, rounds, t/1000, info[4], info[7]);
        fflush(stdout);
    }
    for (int j = 0; j < 3; ++j) x1e_npu_free(s, &bufs[j]);
    CHECK(x1e_npu_module_close(s, h));
    x1e_npu_close(s);
    return 0;
}
