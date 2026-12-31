// SPDX-License-Identifier: GPL-3.0-or-later
// Power votes and VTCM acquisition for the thorflow library (DSP side).
#include "tf_common.h"
#include "HAP_dcvs.h"   // the duty-cycle helper (weak sysmon symbol: reports an error code where it is absent)

// mode = TFP_MODE(mode) | corner << 4 | allow_sleep << 8 | bus_max << 9 (tf_common.h): the corner index
// (0 = MAX, today's) picks min = target = max for the core and (unless bus_max) the bus; allow_sleep leaves the DSP free to
// sleep between calls (latency vote 40 us kept). Mode 1 with no other bits is the vote the engine always made.
static HAP_dcvs_voltage_corner_t corner_of(int i) {
  switch (i) {
    case 1: return HAP_DCVS_VCORNER_TURBO;
    case 2: return HAP_DCVS_VCORNER_NOM_PLUS;
    case 3: return HAP_DCVS_VCORNER_NOM;
    case 4: return HAP_DCVS_VCORNER_SVS_PLUS;
    case 5: return HAP_DCVS_VCORNER_TURBO_PLUS;
    case 6: return HAP_DCVS_VCORNER_SVS;
    default: return HAP_DCVS_VCORNER_MAX;
  }
}

extern "C" int tf_power(void* ctx, int mode_bits, int64_t* rc_out) {
  HAP_power_request_t r;
  int rc_hvx = 0, rc_dcvs = 0, rc_duty = 0;
  const int mode = mode_bits & 15;
  const HAP_dcvs_voltage_corner_t core = corner_of((mode_bits >> 4) & 15);
  const HAP_dcvs_voltage_corner_t bus = (mode_bits & TFP_BUS_MAX) ? HAP_DCVS_VCORNER_MAX : core;
  const bool sleep_ok = (mode_bits & TFP_SLEEP) != 0;
  if (mode == 0) {
    // rc_out (when given): [0] HVX vote rc, [1] DCVS vote rc, [3] duty-cycle helper rc, [4] 1 if duty cycle asked.
// Drop the vote: DCVS back on, no corner floor, sleep allowed.
    memset(&r, 0, sizeof(r));
    r.type = HAP_power_set_DCVS_v3;
    r.dcvs_v3.set_dcvs_enable = TRUE;
    r.dcvs_v3.dcvs_enable = TRUE;
    r.dcvs_v3.dcvs_option = HAP_DCVS_V2_POWER_SAVER_MODE;
    r.dcvs_v3.set_core_params = TRUE;
    r.dcvs_v3.core_params.min_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.core_params.max_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.core_params.target_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.set_bus_params = TRUE;
    r.dcvs_v3.bus_params.min_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.bus_params.max_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.bus_params.target_corner = HAP_DCVS_VCORNER_DISABLE;
    r.dcvs_v3.set_sleep_disable = TRUE;
    r.dcvs_v3.sleep_disable = FALSE;
    rc_dcvs = HAP_power_set(ctx, &r);
    memset(&r, 0, sizeof(r));
    r.type = HAP_power_set_HVX;
    r.hvx.power_up = FALSE;
    rc_hvx = HAP_power_set(ctx, &r);
  } else {
    memset(&r, 0, sizeof(r));
    r.type = HAP_power_set_HVX;
    r.hvx.power_up = TRUE;
    rc_hvx = HAP_power_set(ctx, &r);
    memset(&r, 0, sizeof(r));
    r.type = HAP_power_set_DCVS_v3;
    r.dcvs_v3.set_dcvs_enable = TRUE;
    r.dcvs_v3.dcvs_enable = mode == 2 ? TRUE : FALSE;
    r.dcvs_v3.dcvs_option = HAP_DCVS_V2_PERFORMANCE_MODE;
    r.dcvs_v3.set_core_params = TRUE;
    r.dcvs_v3.core_params.min_corner = core;
    r.dcvs_v3.core_params.max_corner = core;
    r.dcvs_v3.core_params.target_corner = core;
    r.dcvs_v3.set_bus_params = TRUE;
    r.dcvs_v3.bus_params.min_corner = bus;
    r.dcvs_v3.bus_params.max_corner = bus;
    r.dcvs_v3.bus_params.target_corner = bus;
    r.dcvs_v3.set_sleep_disable = TRUE;
    r.dcvs_v3.sleep_disable = sleep_ok ? FALSE : TRUE;
    r.dcvs_v3.set_latency = TRUE;
    const int lat_sel = (mode_bits >> 10) & 3;   // 0: 40 us (as always), 1: 1000, 2: 65535
    r.dcvs_v3.latency = lat_sel == 1 ? 1000 : lat_sel == 2 ? 65535 : 40;
    if (mode_bits & TFP_DUTY) {   // DCVS duty-cycle mode: SVS2 in the gaps, up to `core` while active
      const uint32_t active_ms = (uint32_t)(mode_bits >> 16) & 255, period_ms = (uint32_t)(mode_bits >> 24) & 127;
      r.dcvs_v3.dcvs_enable = TRUE;
      r.dcvs_v3.dcvs_option = HAP_DCVS_V2_DUTY_CYCLE_MODE;
      r.dcvs_v3.core_params.min_corner = HAP_DCVS_VCORNER_SVS2;
      r.dcvs_v3.core_params.max_corner = core;
      r.dcvs_v3.core_params.target_corner = core;
      r.dcvs_v3.bus_params.min_corner = HAP_DCVS_VCORNER_SVS2;
      r.dcvs_v3.bus_params.max_corner = bus;
      r.dcvs_v3.bus_params.target_corner = bus;
      rc_duty = HAP_set_dcvs_v3_duty_cycle_params(&r, active_ms, period_ms);
    }
    rc_dcvs = HAP_power_set(ctx, &r);
  }
  if (rc_out) { rc_out[0] = rc_hvx; rc_out[1] = rc_dcvs; rc_out[3] = rc_duty; rc_out[4] = (mode_bits & TFP_DUTY) ? 1 : 0; }
  return rc_hvx ? rc_hvx : rc_dcvs;
}

extern "C" int tf_vtcm_acquire(tf_vtcm* v, unsigned int size, unsigned int timeout_us) {
  if (v->ctx) return TF_ERR_STATE;
  compute_res_attr_t a;
  const uint64_t t0 = tf_ticks();
  if (HAP_compute_res_attr_init(&a) != 0) return TF_ERR_VTCM;
  // An HVX gather region cannot cross a page boundary (V73 HVX manual, section 6.5).
  // The layout knows the sizes of its regions, but cannot inspect arbitrary page splits.
  if (HAP_compute_res_attr_set_vtcm_param(&a, size, 1) != 0) return TF_ERR_VTCM;
  if (v->no_clear) HAP_compute_res_attr_set_vtcm_clear_on_release(&a, 0);
  const unsigned int ctx = HAP_compute_res_acquire(&a, timeout_us);
  const uint64_t t1 = tf_ticks();
  v->acquire_ticks = t1 - t0;
  if (!ctx) return TF_ERR_VTCM;
  v->ctx = ctx;
  v->ptr = HAP_compute_res_attr_get_vtcm_ptr(&a);
  v->size = size;
  if (!v->ptr) { HAP_compute_res_release(ctx); v->ctx = 0; v->size = 0; return TF_ERR_VTCM; }
  return 0;
}

extern "C" uint32_t tf_vtcm_budget(uint32_t cap) {
  constexpr uint32_t MB = 1u << 20;
  unsigned int total = 0, avail = 0;
  uint32_t budget = cap ? cap : 8 * MB;
  if (HAP_compute_res_query_VTCM(0, &total, nullptr, &avail, nullptr) == 0) {
    if (total && total < budget) budget = total;
    // Availability is a snapshot. If even the minimum looks busy, let acquisition wait for it.
    if (avail >= 4 * MB && avail < budget) budget = avail;
  }
  return budget >= 8 * MB ? 8 * MB : (budget >= 4 * MB ? 4 * MB : 0u);
}

extern "C" int tf_frame_vtcm_acquire(tf_vtcm* v, uint32_t cap) {
  constexpr uint32_t MB = 1u << 20;
  const uint32_t budget = tf_vtcm_budget(cap);
  if (!budget) return TF_ERR_VTCM;
  v->no_clear = 1;
  const int rc = tf_vtcm_acquire(v, budget, 20000);
  // Retry a smaller layout, keeping the same page constraint.
  return rc == TF_ERR_VTCM && budget == 8 * MB ? tf_vtcm_acquire(v, 4 * MB, 20000) : rc;
}

extern "C" int tf_vtcm_release(tf_vtcm* v) {
  if (!v->ctx) return 0;
  const uint64_t t0 = tf_ticks();
  int rc = HAP_compute_res_release(v->ctx);
  v->release_ticks = tf_ticks() - t0;
  v->ctx = 0; v->ptr = nullptr; v->size = 0;
  return rc;
}
