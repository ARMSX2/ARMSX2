// SPDX-License-Identifier: GPL-3.0-or-later
// DSP-side implementation of thorflow.idl (the skel calls these). One tf_session per open handle.
#include "AEEStdErr.h"
#include "HAP_mem.h"
#include "thorflow.h"
#include "tf_engine.h"
#include "tf_flow.h"
#include "tf_session.h"

namespace {

tf_session* S(remote_handle64 h) {
  tf_session* s = (tf_session*)(uintptr_t)h;
  return (s && s->magic == TF_SESSION_MAGIC) ? s : nullptr;
}

uint64_t checksum(const uint8_t* p, uint32_t n) {
  uint64_t s = 0;
  const uint32_t* w = (const uint32_t*)p;
  for (uint32_t i = 0; i < n / 4; i++) s += (uint64_t)w[i] * (i % 251 + 1);
  return s;
}

}  // namespace

extern "C" {

int thorflow_open(const char* uri, remote_handle64* h) {
  (void)uri;
  tf_session* s = (tf_session*)tf_alloc(sizeof(tf_session));
  if (!s) return AEE_ENOMEMORY;
  s->magic = TF_SESSION_MAGIC;
  for (int i = 0; i < TF_FD_SLOTS; i++) s->fds[i].fd = -1;
  *h = (remote_handle64)(uintptr_t)s;
  return 0;
}

int thorflow_close(remote_handle64 h) {
  tf_session* s = S(h);
  if (!s) return AEE_EBADPARM;
  if (s->eng) { tf_engine_close(s->eng); s->eng = nullptr; }
  tf_vtcm_release(&s->vtcm);
  for (int i = 0; i < TF_FD_SLOTS; i++) if (s->fds[i].fd >= 0) HAP_mmap_put(s->fds[i].fd);
  if (s->power_mode) tf_power(s, 0, nullptr);
  s->magic = 0;
  free(s);
  return 0;
}

int thorflow_ping(remote_handle64 h, int x, int* y) {
  (void)h;
  *y = x + 1;
  return 0;
}

int thorflow_bufs(remote_handle64 h, const unsigned char* a, int aLen, unsigned char* b, int bLen, int touch, int64* res,
                  int resLen) {
  (void)h;
  if (resLen < 2) return AEE_EBADPARM;
  const uint64_t t0 = tf_ticks();
  uint64_t sum = 0;
  if (touch == 1) {
    for (int i = 0; i < aLen; i += 4096) sum += a[i];
    for (int i = 0; i < bLen; i += 4096) b[i] = (unsigned char)i;
  } else if (touch == 2) {
    sum = checksum(a, (uint32_t)aLen);
    const int n = aLen < bLen ? aLen : bLen;
    for (int i = 0; i < n; i++) b[i] = a[i] ^ 0x5a;
  }
  res[0] = (int64)sum;
  res[1] = (int64)(tf_ticks() - t0);
  return 0;
}

int thorflow_fdop(remote_handle64 h, int op, int slot, int fd, int len, int arg, int64* res, int resLen) {
  tf_session* s = S(h);
  if (!s) return AEE_EBADPARM;
  if (op == 4) {  // unmap_all: ignores slot/fd/len/arg
    const uint64_t t0 = tf_ticks();
    for (int i = 0; i < resLen && i < 4; i++) res[i] = 0;
    for (int i = 0; i < TF_FD_SLOTS; i++) {
      if (s->fds[i].fd >= 0) {
        HAP_mmap_put(s->fds[i].fd);
        s->fds[i].fd = -1;
        s->fds[i].va = nullptr;
        s->fds[i].len = 0;
      }
    }
    if (resLen >= 1) res[0] = (int64)(tf_ticks() - t0);
    return 0;
  }
  if (slot < 0 || slot >= TF_FD_SLOTS || resLen < 4) return AEE_EBADPARM;
  tf_fdslot& f = s->fds[slot];
  const uint64_t t0 = tf_ticks();
  int rc = 0;
  res[0] = res[1] = res[2] = res[3] = 0;
  switch (op) {
    case 0: {  // map
      if (f.fd >= 0) return TF_ERR_STATE;
      if (len < 0) return AEE_EBADPARM;
      void* va = nullptr;
      uint64 pa = 0;
      rc = HAP_mmap_get(fd, &va, &pa);
      if (rc) return rc;
      f.fd = fd; f.va = va; f.len = (uint32_t)len;
      res[1] = (int64)(uintptr_t)va;
      res[2] = ((uintptr_t)va & 127) == 0;
      break;
    }
    case 1:  // unmap
      if (f.fd < 0) return TF_ERR_STATE;
      rc = HAP_mmap_put(f.fd);
      f.fd = -1; f.va = nullptr; f.len = 0;
      break;
    case 2: {  // checksum, optionally after a cache invalidate
      if (f.fd < 0) return TF_ERR_STATE;
      const uint64_t c0 = tf_ticks();
      if (arg & 1) tf_cache_invalidate(f.va, f.len);
      res[2] = (int64)(tf_ticks() - c0);
      res[1] = (int64)checksum((const uint8_t*)f.va, f.len);
      break;
    }
    case 3: {  // fill, then flush unless arg & 0x100
      if (f.fd < 0) return TF_ERR_STATE;
      uint8_t* p = (uint8_t*)f.va;
      for (uint32_t i = 0; i < f.len; i += 4) *(uint32_t*)(p + i) = (i + (uint32_t)(arg & 0xff)) * 2654435761u;
      const uint64_t c0 = tf_ticks();
      if (!(arg & 0x100)) tf_cache_flush(f.va, f.len);
      res[2] = (int64)(tf_ticks() - c0);
      res[1] = (int64)checksum(p, f.len);
      break;
    }
    default:
      return AEE_EBADPARM;
  }
  res[0] = (int64)(tf_ticks() - t0);
  return rc;
}

int thorflow_bench(remote_handle64 h, int id, const int* args, int argsLen, int64* res, int resLen) {
  tf_session* s = S(h);
  if (!s) return AEE_EBADPARM;
  return tf_bench_run(s, id, args, argsLen, (int64_t*)res, resLen);
}

int thorflow_eopen(remote_handle64 h, const int* cfg, int cfgLen, const unsigned char* blob, int blobLen, int64* info,
                   int infoLen) {
  tf_session* s = S(h);
  if (!s) return AEE_EBADPARM;
  if (s->eng) return TF_ERR_STATE;
  return tf_engine_open(&s->eng, cfg, cfgLen, blob, blobLen, (int64_t*)info, infoLen);
}

int thorflow_erun(remote_handle64 h, const unsigned char* inp, int inpLen, unsigned char* outp, int outpLen, int64* stats,
                  int statsLen) {
  tf_session* s = S(h);
  if (!s || !s->eng) return AEE_EBADPARM;
  return tf_engine_run(s->eng, inp, inpLen, outp, outpLen, (int64_t*)stats, statsLen);
}

int thorflow_erun_fd(remote_handle64 h, int in_slot, int out_slot, int64* stats, int statsLen) {
  tf_session* s = S(h);
  if (!s || !s->eng || in_slot < 0 || in_slot >= TF_FD_SLOTS || out_slot < 0 || out_slot >= TF_FD_SLOTS) return AEE_EBADPARM;
  tf_fdslot& fi = s->fds[in_slot];
  tf_fdslot& fo = s->fds[out_slot];
  if (fi.fd < 0 || fo.fd < 0 || statsLen < TFE_ST_N) return TF_ERR_STATE;
  // The fd mappings get no cache maintenance from the driver: drop stale input lines before reading, write the
  // output back after writing.
  const uint64_t c0 = tf_ticks();
  tf_cache_invalidate(fi.va, fi.len);
  const uint64_t c1 = tf_ticks();
  int rc = tf_engine_run(s->eng, (const uint8_t*)fi.va, (int)fi.len, (uint8_t*)fo.va, (int)fo.len, (int64_t*)stats, statsLen);
  const uint64_t c2 = tf_ticks();
  tf_cache_flush(fo.va, fo.len);
  const uint64_t c3 = tf_ticks();
  stats[TFE_ST_CACHE_TICKS] = (int64)((c1 - c0) + (c3 - c2));
  return rc;
}

int thorflow_frun(remote_handle64 h, const unsigned char* inp, int inpLen, unsigned char* outp, int outpLen, const int* offs,
                  int offsLen, int part, int64* stats, int statsLen) {
  tf_session* s = S(h);
  if (!s || !s->eng || !s->eng->flow) return AEE_EBADPARM;
  if (s->eng->cfg[TFE_CFG_PIPELINE] == TFE_PIPE_FRAME)   // one game frame; part = TFR_* flags
    return tf_flow_run_frame(s->eng->flow, s->eng, inp, inpLen, outp, outpLen, offs, offsLen, part, (int64_t*)stats, statsLen);
  return tf_flow_run(s->eng->flow, s->eng, inp, inpLen, outp, outpLen, offs, offsLen, part, (int64_t*)stats, statsLen);
}

int thorflow_frun_fd(remote_handle64 h, int in_slot, int in_off, int in_len, int out_slot, int out_off, int out_len,
                     const int* offs, int offsLen, int part, int64* stats, int statsLen) {
  tf_session* s = S(h);
  if (!s || !s->eng || !s->eng->flow) return AEE_EBADPARM;
  if (s->eng->cfg[TFE_CFG_PIPELINE] != TFE_PIPE_FRAME) return TF_ERR_STATE;
  if (!offs || !stats || statsLen < TFF_ST_N) return AEE_EBADPARM;

  const uint8_t* in_ptr = nullptr;
  if (in_slot >= 0) {
    if (in_slot >= TF_FD_SLOTS || in_off < 0 || in_len < 0) return AEE_EBADPARM;
    const tf_fdslot& fi = s->fds[in_slot];
    if (fi.fd < 0) return TF_ERR_STATE;
    if ((uint64_t)in_off + (uint64_t)in_len > (uint64_t)fi.len) return AEE_EBADPARM;
    in_ptr = (const uint8_t*)fi.va + in_off;
  } else if (in_slot == -1) {
    if (!(part & TFR_GEN_ONLY) || in_len != 0) return AEE_EBADPARM;
  } else {
    return AEE_EBADPARM;
  }

  uint8_t* out_ptr = nullptr;
  if (out_slot >= 0) {
    if (out_slot >= TF_FD_SLOTS || out_off < 0 || out_len < 0) return AEE_EBADPARM;
    const tf_fdslot& fo = s->fds[out_slot];
    if (fo.fd < 0) return TF_ERR_STATE;
    if ((uint64_t)out_off + (uint64_t)out_len > (uint64_t)fo.len) return AEE_EBADPARM;
    out_ptr = (uint8_t*)fo.va + out_off;
  } else if (out_slot == -1) {
    if (out_len != 0) return AEE_EBADPARM;
  } else {
    return AEE_EBADPARM;
  }

  const uint64_t c0 = tf_ticks();
  if (!(part & TFR_GEN_ONLY) && in_ptr && in_len > 0)
    tf_cache_invalidate((void*)in_ptr, (size_t)in_len);
  const uint64_t c1 = tf_ticks();
  const int rc = tf_flow_run_frame(s->eng->flow, s->eng, in_ptr, in_len, out_ptr, out_len, offs, offsLen, part,
                                   (int64_t*)stats, statsLen);
  const uint64_t c2 = tf_ticks();
  // The output span is written back after every run, as erun_fd does: a call that does not run gamma/delta (the first
  // after TFR_RESET, every TFR_ALPHA_ONLY call: stats[TFR_ST_RAN] = 0) still writes the alpha halves, and a call that
  // fails may have written part of its outputs. Lines left in the DSP's cache would reach the app only when evicted.
  if (out_ptr && out_len > 0)
    tf_cache_flush(out_ptr, (size_t)out_len);
  const uint64_t c3 = tf_ticks();
  if (statsLen > TFG_ST_CACHE_TICKS)
    stats[TFG_ST_CACHE_TICKS] = (int64)((c1 - c0) + (c3 - c2));
  return rc;
}

int thorflow_frame_gen_fd(remote_handle64 h, const int* args, int argsLen, int64* stats, int statsLen) {
  tf_session* s = S(h);
  if (!s || !s->eng || !s->eng->flow) return AEE_EBADPARM;
  if (s->eng->cfg[TFE_CFG_PIPELINE] != TFE_PIPE_FRAME) return TF_ERR_STATE;
  if (!args || argsLen < TFG_ARGS_N || !stats || statsLen < TFF_ST_N) return AEE_EBADPARM;

  const int flags = args[TFG_ARG_FLAGS];
  const int img_w = args[TFG_ARG_IMG_W];
  const int img_h = args[TFG_ARG_IMG_H];
  if (img_w < 1 || img_w > 8192 || img_h < 1 || img_h > 8192) return AEE_EBADPARM;
  const uint64_t min_stride = (uint64_t)img_w * 4u;

  const bool do_mip = (flags & TFG_DO_MIPMAPS) != 0;
  const bool do_gen = (flags & TFG_DO_GENERATE) != 0;
  const bool gen_only = (flags & TFR_GEN_ONLY) != 0;
  const bool bac_t1 = (flags & TFG_BAC_TIER1_ONLY) != 0;
  if (bac_t1 && (img_w < 4 || img_h < 4 || (img_w & 3) || (img_h & 3))) return AEE_EBADPARM;
  const int out_rot = bac_t1 ? 0 : args[TFG_ARG_OUT_ROT];
  if (out_rot != 0 && out_rot != 1 && out_rot != 3) return AEE_EBADPARM;
  const uint64_t rot_min_stride = (uint64_t)img_h * 4u;

  auto resolve_img_slot_ex = [&](int slot, int off, int stride, uint64_t req_min_stride, uint64_t rows,
                                 bool required, uint8_t*& ptr, size_t& bytes) -> int {
    ptr = nullptr;
    bytes = 0;
    if (slot == -1) return required ? AEE_EBADPARM : 0;
    if (slot < 0 || slot >= TF_FD_SLOTS) return AEE_EBADPARM;
    const tf_fdslot& f = s->fds[slot];
    if (f.fd < 0) return TF_ERR_STATE;
    if (off < 0 || stride < 0 || (uint64_t)stride < req_min_stride) return AEE_EBADPARM;
    const uint64_t span = (uint64_t)stride * rows;
    if ((uint64_t)off + span > (uint64_t)f.len) return AEE_EBADPARM;
    ptr = (uint8_t*)f.va + off;
    bytes = (size_t)span;
    return 0;
  };

  uint8_t *prev_ptr = nullptr, *cur_ptr = nullptr, *out_ptr = nullptr, *real_rot_ptr = nullptr;
  size_t prev_bytes = 0, cur_bytes = 0, out_bytes = 0, real_rot_bytes = 0;
  const uint64_t qh_rows = (uint64_t)(img_h >> 2);
  const uint64_t qw_cols = (uint64_t)(img_w >> 2);
  int rc = resolve_img_slot_ex(args[TFG_ARG_PREV_SLOT], args[TFG_ARG_PREV_OFF], args[TFG_ARG_PREV_STRIDE],
                               min_stride, (uint64_t)img_h, do_gen, prev_ptr, prev_bytes);
  if (rc) return rc;
  rc = resolve_img_slot_ex(args[TFG_ARG_CUR_SLOT], args[TFG_ARG_CUR_OFF], args[TFG_ARG_CUR_STRIDE],
                           bac_t1 ? qw_cols * 5u : min_stride, bac_t1 ? qh_rows : (uint64_t)img_h,
                           do_mip || do_gen || !gen_only || bac_t1, cur_ptr, cur_bytes);
  if (rc) return rc;
  rc = resolve_img_slot_ex(args[TFG_ARG_OUT_SLOT], args[TFG_ARG_OUT_OFF], args[TFG_ARG_OUT_STRIDE],
                           bac_t1 ? qw_cols : (out_rot ? rot_min_stride : min_stride),
                           bac_t1 ? qh_rows : (out_rot ? (uint64_t)img_w : (uint64_t)img_h),
                           do_gen || bac_t1, out_ptr, out_bytes);
  if (rc) return rc;
  if (out_rot && do_mip && args[TFG_ARG_REAL_ROT_SLOT] >= 0) {
    rc = resolve_img_slot_ex(args[TFG_ARG_REAL_ROT_SLOT], 0, args[TFG_ARG_REAL_ROT_STRIDE],
                             rot_min_stride, (uint64_t)img_w, true, real_rot_ptr, real_rot_bytes);
    if (rc) return rc;
  }

  const uint64_t t0 = tf_ticks(), pc0 = tf_pcycles();
  const uint64_t c0 = tf_ticks();
  if ((flags & TFG_CACHE_INV_CUR) && cur_ptr && cur_bytes > 0)
    tf_cache_invalidate(cur_ptr, cur_bytes);
  if ((flags & TFG_CACHE_INV_PREV) && prev_ptr && prev_bytes > 0)
    tf_cache_invalidate(prev_ptr, prev_bytes);
  uint64_t cache_ticks = tf_ticks() - c0;

  int flushed_mask = 0;
  rc = tf_flow_run_frame_gen_ex(s->eng->flow, s->eng,
                                prev_ptr, args[TFG_ARG_PREV_STRIDE],
                                cur_ptr, args[TFG_ARG_CUR_STRIDE],
                                out_ptr, args[TFG_ARG_OUT_STRIDE],
                                img_w, img_h, (uint32_t)args[TFG_ARG_RIS_F32],
                                flags, out_rot,
                                real_rot_ptr, real_rot_ptr ? args[TFG_ARG_REAL_ROT_STRIDE] : 0,
                                (int64_t*)stats, statsLen, &flushed_mask);

  // The output image is written back after every call that asked to generate, whatever the call's result and whether or
  // not it set TFG_CACHE_FLUSH_OUT: a generate stage that fails part way has written the rows it reached, and lines left
  // in the DSP's cache would reach the buffer only when evicted, after the app may have reused or freed it. (A call that
  // ran no flow, stats[TFR_ST_RAN] = 0, wrote nothing there: its write-back finds no dirty line.)
  // When `rc == 0` and the HVX workers already flushed disjoint slabs in parallel (`flushed_mask`), skip the redundant
  // single-threaded cache walk.
  if ((do_gen || bac_t1) && out_ptr && out_bytes > 0 && (rc != 0 || !(flushed_mask & 1))) {
    const uint64_t c1 = tf_ticks();
    tf_cache_flush(out_ptr, out_bytes);
    cache_ticks += tf_ticks() - c1;
  }
  if (real_rot_ptr && real_rot_bytes > 0 && (rc != 0 || !(flushed_mask & 2))) {
    const uint64_t c1 = tf_ticks();
    tf_cache_flush(real_rot_ptr, real_rot_bytes);
    cache_ticks += tf_ticks() - c1;
  }
  stats[TFG_ST_CACHE_TICKS] = (int64)cache_ticks;
  stats[TFF_ST_PCYCLES] = (int64)(tf_pcycles() - pc0);
  stats[TFF_ST_TOTAL] = (int64)(tf_ticks() - t0);
  return rc;
}

int thorflow_eclose(remote_handle64 h) {
  tf_session* s = S(h);
  if (!s) return AEE_EBADPARM;
  if (s->eng) { tf_engine_close(s->eng); s->eng = nullptr; }
  return 0;
}

}  // extern "C"
