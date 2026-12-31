// SPDX-License-Identifier: GPL-3.0-or-later
// The interface of thorflow.idl as C functions: thorflow_dsp.cpp implements them, thorflow_skel.c calls them.
#pragma once
#include <stdint.h>

typedef long long int64;
typedef unsigned long long uint64;
typedef uint64_t remote_handle64;

#ifdef __cplusplus
extern "C" {
#endif
int thorflow_open(const char *uri, remote_handle64 *h);
int thorflow_close(remote_handle64 h);
int thorflow_ping(remote_handle64 h, int x, int *y);
int thorflow_bufs(remote_handle64 h, const unsigned char *a, int aLen, unsigned char *b, int bLen, int touch, int64 *res, int resLen);
int thorflow_fdop(remote_handle64 h, int op, int slot, int fd, int len, int arg, int64 *res, int resLen);
int thorflow_bench(remote_handle64 h, int id, const int *args, int argsLen, int64 *res, int resLen);
int thorflow_eopen(remote_handle64 h, const int *cfg, int cfgLen, const unsigned char *blob, int blobLen, int64 *info, int infoLen);
int thorflow_erun(remote_handle64 h, const unsigned char *inp, int inpLen, unsigned char *outp, int outpLen, int64 *stats, int statsLen);
int thorflow_erun_fd(remote_handle64 h, int in_slot, int out_slot, int64 *stats, int statsLen);
int thorflow_eclose(remote_handle64 h);
int thorflow_frun(remote_handle64 h, const unsigned char *inp, int inpLen, unsigned char *outp, int outpLen, const int *offs, int offsLen, int part,
                  int64 *stats, int statsLen);
int thorflow_frun_fd(remote_handle64 h, int in_slot, int in_off, int in_len, int out_slot, int out_off, int out_len, const int *offs, int offsLen,
                     int part, int64 *stats, int statsLen);
int thorflow_frame_gen_fd(remote_handle64 h, const int *args, int argsLen, int64 *stats, int statsLen);
#ifdef __cplusplus
}
#endif
