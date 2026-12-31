// SPDX-License-Identifier: GPL-3.0-or-later
// The duty-cycle part of a clock vote: no public source gives it (https://github.com/tinygrad/tinygrad/blob/master/tinygrad/runtime/ops_dsp.py,
// the source of HAP_power.h, has none), so it answers "unsupported" and the vote is made without it.
#pragma once
#include "HAP_power.h"
static inline int HAP_set_dcvs_v3_duty_cycle_params(HAP_power_request_t *r, unsigned int active_ms, unsigned int period_ms) {
    (void)r; (void)active_ms; (void)period_ms;
    return -1;
}
