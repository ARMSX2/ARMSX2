// SPDX-License-Identifier: GPL-3.0-or-later
// The clock vote. The engine fills in the request below (this library's own type); HAP_power_set translates it into the one
// request whose layout is public, which pins the core's and the bus's clocks at one step, or hands them back.
//
// Declared from public sources:
//   the function and the layout of its request (type 7), step 6 = TURBO:
//     https://github.com/tinygrad/tinygrad/blob/master/tinygrad/runtime/ops_dsp.py (MIT)
//   the same request on a device, what the steps 4, 6, 7 and 8 gave there, and how the clocks are handed back:
//     https://github.com/LibreStatic/lightforge-hvx/blob/main/dsp/lfrife_skel.c and docs/rife.md (MIT)
//   the order of a vote and its release:
//     https://github.com/qualcomm/QHLHub/blob/main/qhl/tests/inc/vector/qhl_common.h (BSD-3-Clause-Clear)
// Both projects that give the layout re-declared it themselves. Build with -DTF_NO_POWER_VOTE to leave the vote out: the
// engine then runs at whatever clocks the DSP chooses.
//
// What this request cannot say and the engine's options can: another step for the bus than for the core, sleep between calls
// on or off, and a duty cycle. The steps below NOM and NOM_PLUS have no public number: they are refused, and the clocks stay
// with the DSP.
#pragma once
#include <stdint.h>
#include <string.h>

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

typedef enum {
    HAP_DCVS_VCORNER_DISABLE = 0,
    HAP_DCVS_VCORNER_NOM = 4,          // (named here: the step lightforge-hvx measured below TURBO)
    HAP_DCVS_VCORNER_TURBO = 6,
    HAP_DCVS_VCORNER_TURBO_PLUS = 7,   // (named here: the step it measured above TURBO)
    HAP_DCVS_VCORNER_MAX = 255,
    HAP_DCVS_VCORNER_SVS2 = 0x1001, HAP_DCVS_VCORNER_SVS, HAP_DCVS_VCORNER_SVS_PLUS, HAP_DCVS_VCORNER_NOM_PLUS,   // refused
} HAP_dcvs_voltage_corner_t;
enum { HAP_DCVS_V2_PERFORMANCE_MODE, HAP_DCVS_V2_POWER_SAVER_MODE, HAP_DCVS_V2_DUTY_CYCLE_MODE };   // (not handed on)
enum { HAP_power_set_HVX, HAP_power_set_DCVS_v3 };

typedef struct { HAP_dcvs_voltage_corner_t min_corner, max_corner, target_corner; } tf_sys_corners;
typedef struct {
    int type;
    struct { int power_up; } hvx;
    struct {
        int set_dcvs_enable, dcvs_enable, dcvs_option, set_latency, set_core_params, set_bus_params, set_sleep_disable, sleep_disable;
        unsigned int latency;
        tf_sys_corners core_params, bus_params;
    } dcvs_v3;
} HAP_power_request_t;

#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    int type, pad0;
    unsigned char dcvs_enable;
    char dcvs_option;
    unsigned char set_latency;
    int latency;
    unsigned char set_dcvs_params;
    short pad1;
    unsigned char target_corner, min_corner, max_corner;
    int pad2[3];
} tf_sys_dcvs_v2;
__attribute__((weak)) int tf_sys_power_set(void *client, void *request) __asm__("HAP_power_set");

static inline int tf_sys_vote(void *client, const HAP_power_request_t *r) {
#ifdef TF_NO_POWER_VOTE
    (void)client; (void)r;
    return -1;
#else
    if (r->type == HAP_power_set_HVX) return 0;   // (locking an HVX context powers it)
    const unsigned int step = r->dcvs_v3.core_params.target_corner;
    if (!tf_sys_power_set || step > HAP_DCVS_VCORNER_MAX) return -1;
    tf_sys_dcvs_v2 q;
    memset(&q, 0, sizeof q);
    q.type = 7;
    q.dcvs_enable = r->dcvs_v3.dcvs_enable != 0;
    q.set_latency = 1;
    q.latency = r->dcvs_v3.set_latency ? (int)r->dcvs_v3.latency : 65535;   // microseconds to wake up; a large one lets it sleep deeply
    q.set_dcvs_params = 1;
    q.target_corner = (unsigned char)step;
    return tf_sys_power_set(client, &q);
#endif
}
#ifdef __cplusplus
}
#endif
#define HAP_power_set(client, request) tf_sys_vote(client, request)
