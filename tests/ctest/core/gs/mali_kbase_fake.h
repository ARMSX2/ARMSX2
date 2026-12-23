// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// What a made-up Mali kernel driver answers. Requests are named by their full ioctl number, so a
/// kernel that has only the older, shorter form of a call refuses the newer one with ENOTTY, as a
/// real one does.
struct mali_kbase_fake
{
	int job_manager; ///< Answers the job-manager handshake and refuses the command-stream one.
	uint16_t uk_minor;
	uint32_t mem_alloc; ///< The one allocation request it has.
	uint32_t group_create; ///< The one queue group request it has.
	uint32_t heap_init; ///< The one tiler heap request it has.
	uint32_t empty_groups; ///< A bit for every memory group that has no memory (ENOMEM).
	int set_flags_error; ///< The errno SET_FLAGS fails with, 0 if it works.

	/// Counted while the probe runs.
	int bad_arguments; ///< A request arrived with a field that is not what the driver sends.
	int live_objects; ///< Allocations, queue groups, queues and heaps made and not given back.
};

/// mali_kbase_probe() against `kernel` instead of /dev/mali0.
int mali_kbase_probe_on_fake(struct mali_kbase_fake* kernel, char* json, size_t cap);

#ifdef __cplusplus
}
#endif
