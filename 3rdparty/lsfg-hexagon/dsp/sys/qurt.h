// SPDX-License-Identifier: GPL-3.0-or-later
// The part of QuRT, the DSP's operating system, that the engine uses. The functions are in the process the library is
// loaded into; nothing of them is linked.
//
// Declared from public sources:
//   threads, and the fields of their attributes, HVX locking:
//     https://github.com/halide/Halide/blob/main/src/runtime/mini_qurt.h (MIT)
//   semaphores, cache maintenance, clocks, HVX units, the priority and id of a thread (names and arguments):
//     https://github.com/qualcomm/hexagon-hypervisor/tree/master/libs/qurt/include (BSD-3-Clause-Clear)
//   the priority's argument, and fields that newer versions added to a thread's attributes:
//     https://github.com/LibreStatic/lightforge-hvx/blob/main/dsp/dsp_common.h (MIT)
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned int qurt_thread_t;
typedef unsigned int qurt_addr_t;
typedef unsigned int qurt_size_t;

enum { QURT_EOK = 0 };

// ---- threads
typedef struct {
    char name[16];
    unsigned char tcb_partition, affinity;
    unsigned short priority;
    unsigned char asid, bus_priority;
    unsigned short timetest_id;
    unsigned int stack_size;
    void *stack_addr;
    unsigned char later[96];   // zero: room for the fields of newer versions
} qurt_thread_attr_t;

int qurt_thread_create(qurt_thread_t *id, qurt_thread_attr_t *attr, void (*entry)(void *), void *arg);
int qurt_thread_join(unsigned int id, int *status);
void qurt_thread_exit(int status);
qurt_thread_t qurt_thread_get_id(void);
int qurt_thread_get_priority(qurt_thread_t id);

static inline void qurt_thread_attr_init(qurt_thread_attr_t *a) {
    memset(a, 0, sizeof *a);
    a->affinity = 0xff;
    a->priority = 255;
    a->bus_priority = 255;
    a->timetest_id = (unsigned short)-2;
}
static inline void qurt_thread_attr_set_name(qurt_thread_attr_t *a, const char *name) {
    size_t i = 0;
    for (; i + 1 < sizeof a->name && name[i]; i++) a->name[i] = name[i];
    a->name[i] = 0;
}
static inline void qurt_thread_attr_set_stack_addr(qurt_thread_attr_t *a, void *p) { a->stack_addr = p; }
static inline void qurt_thread_attr_set_stack_size(qurt_thread_attr_t *a, unsigned int n) { a->stack_size = n; }
static inline void qurt_thread_attr_set_priority(qurt_thread_attr_t *a, unsigned short p) { a->priority = p; }

// ---- semaphores: only ever handed over by address, so the type is room enough and nothing more
typedef struct { uint64_t opaque[4]; } qurt_sem_t;
void qurt_sem_init_val(qurt_sem_t *s, unsigned short value);
void qurt_sem_destroy(qurt_sem_t *s);
int qurt_sem_add(qurt_sem_t *s, unsigned int n);
int qurt_sem_down(qurt_sem_t *s);
static inline int qurt_sem_up(qurt_sem_t *s) { return qurt_sem_add(s, 1); }

// ---- HVX
typedef enum { QURT_HVX_MODE_64B = 0, QURT_HVX_MODE_128B = 1 } qurt_hvx_mode_t;
int qurt_hvx_lock(qurt_hvx_mode_t mode);
int qurt_hvx_try_lock(qurt_hvx_mode_t mode);
int qurt_hvx_unlock(void);
int qurt_hvx_get_mode(void);
int qurt_hvx_get_units(void);

// ---- caches and clocks
typedef enum { QURT_MEM_CACHE_FLUSH = 0, QURT_MEM_CACHE_INVALIDATE = 1 } qurt_mem_cache_op_t;
typedef enum { QURT_MEM_ICACHE = 0, QURT_MEM_DCACHE = 1 } qurt_mem_cache_type_t;
int qurt_mem_cache_clean(qurt_addr_t addr, qurt_size_t size, qurt_mem_cache_op_t op, qurt_mem_cache_type_t type);
unsigned long long qurt_sysclock_get_hw_ticks(void);
unsigned long long qurt_get_core_pcycles(void);

#ifdef __cplusplus
}
#endif
