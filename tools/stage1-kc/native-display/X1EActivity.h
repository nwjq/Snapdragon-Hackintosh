// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Read debug.x1e_cpu_activity twice. Subtract as uint64_t (wrapping) before
// dividing. Each row describes one four-core frequency domain. Counters
// advance only when the CPU governor has a complete set of samples.
typedef struct {
    uint64_t ticks, busy, ticksKHz, busyKHz;
} X1EClusterActivity;

typedef struct {
    X1EClusterActivity clusters[3];
} X1EActivity;
