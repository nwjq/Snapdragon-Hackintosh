// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include "X1EActivity.h"

typedef struct {
    X1EActivity activity;
    uint64_t busyNs, stamp;
    int fan;
    double fanTime;
} AcerSampler;

typedef struct {
    double percent, ghz, degrees;
} AcerCluster;

typedef struct {
    double time, cpu, work, soc, gpu, gpuTemp;
    AcerCluster c0, c1, c2;
    int mode, megahertz, asleep, fan, cooling, throttle;
    uint64_t ram, inUse, compressed, swapped;
    int pressure, charge, battery, connected;
} AcerReading;

// Negative scalar readings mean "unavailable", not a measured zero.
AcerReading acerRead(AcerSampler *state);
int acerSelectMode(int mode);
