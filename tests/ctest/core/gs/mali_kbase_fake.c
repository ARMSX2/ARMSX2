// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Builds the Mali kernel probe a second time, with its system calls answered by a made-up kernel
// driver, so what it reports can be tested on a machine with no Mali.

#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE // MAP_ANONYMOUS, which older C libraries leave out of POSIX

#include "mali_kbase_fake.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define FAKE_FD 1000
#define FAKE_PAGE 4096
#define FAKE_COOKIE 0x41000 // the mmap offset a SAME_VA allocation is handed back as
#define FAKE_QUEUE_IO 0x50000 // the mmap offset of a bound queue's pages
#define FAKE_USER_REGS (47 << 12)
#define FAKE_GROUP 5
#define FAKE_HEAP 0x7000000

static struct mali_kbase_fake* s_kernel;
static uint64_t s_ring;

static int refuse(int err)
{
	errno = err;
	return -1;
}

static uint64_t field(const void* arg, size_t offset, size_t size)
{
	uint64_t v = 0;
	memcpy(&v, (const char*)arg + offset, size);
	return v;
}

static void answer(void* arg, size_t offset, uint64_t v, size_t size)
{
	memcpy((char*)arg + offset, &v, size);
}

static void expect(int ok)
{
	if (!ok)
		s_kernel->bad_arguments++;
}

static int fake_open(const char* path, int flags)
{
	(void)flags;
	return strcmp(path, "/dev/mali0") == 0 ? FAKE_FD : refuse(ENOENT);
}

static int fake_close(int fd)
{
	expect(fd == FAKE_FD);
	return 0;
}

static void* fake_mmap(void* addr, size_t size, int prot, int flags, int fd, off_t offset)
{
	(void)addr;
	(void)flags;
	expect(fd == FAKE_FD && (offset == FAKE_COOKIE || offset == FAKE_QUEUE_IO || offset == FAKE_USER_REGS));
	return mmap(NULL, size, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
}

static int version_check(void* arg, uint16_t major)
{
	const uint16_t asked_major = (uint16_t)field(arg, 0, 2);
	const uint16_t asked_minor = (uint16_t)field(arg, 2, 2);
	expect(asked_major == major);
	answer(arg, 0, major, 2);
	answer(arg, 2, asked_minor < s_kernel->uk_minor ? asked_minor : s_kernel->uk_minor, 2);
	return 0;
}

static int fake_ioctl(int fd, unsigned long request, void* arg)
{
	struct mali_kbase_fake* k = s_kernel;
	expect(fd == FAKE_FD);

	if (request == k->mem_alloc)
	{
		const uint64_t flags = field(arg, 24, 8);
		if (k->empty_groups & (1u << ((flags >> 22) & 0xf)))
			return refuse(ENOMEM);
		expect(field(arg, 0, 8) == 1 && field(arg, 8, 8) == 1);
		k->live_objects++;
		answer(arg, 0, flags, 8);
		answer(arg, 8, (flags & (1u << 13)) ? FAKE_COOKIE : 0x6000000, 8);
		return 0;
	}
	if (request == k->group_create)
	{
		expect(field(arg, 0, 8) == 1 && field(arg, 24, 1) == 3 && field(arg, 26, 1) == 1);
		k->live_objects++;
		answer(arg, 0, FAKE_GROUP, 8);
		return 0;
	}
	if (request == k->heap_init)
	{
		expect(field(arg, 0, 4) == 2u << 20 && field(arg, 4, 4) == 1 && field(arg, 12, 2) == 0xffff);
		k->live_objects++;
		answer(arg, 0, FAKE_HEAP, 8);
		answer(arg, 8, FAKE_HEAP + 0x1000, 8);
		return 0;
	}

	switch (request)
	{
		case 0xc0048034: // VERSION_CHECK of a command-stream kernel
			return k->job_manager ? refuse(EPERM) : version_check(arg, 1);
		case 0xc0048000: // VERSION_CHECK of a job-manager kernel
			return k->job_manager ? version_check(arg, 11) : refuse(EPERM);
		case 0x40048001: // SET_FLAGS
			return k->set_flags_error ? refuse(k->set_flags_error) : 0;
		case 0x40108003: // GET_GPUPROPS: one record, a 4-byte product id
			if (field(arg, 0, 8) != 0)
				memcpy((void*)(uintptr_t)field(arg, 0, 8), "\x06\0\0\0\x67\xa8\0\0", 8);
			return 8;
		case 0x40088007: // MEM_FREE
			k->live_objects--;
			return 0;
		default:
			break;
	}
	if (k->job_manager)
		return refuse(ENOTTY);

	switch (request)
	{
		case 0xc0188033: // CS_GET_GLB_IFACE: one group with one stream of 96 registers
			if (field(arg, 4, 4) != 0)
				answer((void*)(uintptr_t)field(arg, 16, 8), 0, 0x5f, 4);
			answer(arg, 8, 1, 8);
			answer(arg, 16, 1, 8);
			return 0;
		case 0x40088026: // MEM_EXEC_INIT
		case 0x4018800e: // MEM_JIT_INIT
		case 0xc0208032: // GET_CPU_GPU_TIMEINFO
			return 0;
		case 0x40108024: // CS_QUEUE_REGISTER
			k->live_objects++;
			s_ring = field(arg, 0, 8);
			return 0;
		case 0xc0108027: // CS_QUEUE_BIND
			expect(field(arg, 0, 8) == s_ring && field(arg, 8, 1) == FAKE_GROUP);
			answer(arg, 0, FAKE_QUEUE_IO, 8);
			return 0;
		case 0x40088029: // CS_QUEUE_TERMINATE
			expect(field(arg, 0, 8) == s_ring);
			k->live_objects--;
			return 0;
		case 0x4008802b: // CS_QUEUE_GROUP_TERMINATE
			expect(field(arg, 0, 1) == FAKE_GROUP);
			k->live_objects--;
			return 0;
		case 0x40088031: // CS_TILER_HEAP_TERM
			expect(field(arg, 0, 8) == FAKE_HEAP);
			k->live_objects--;
			return 0;
		default:
			return refuse(ENOTTY);
	}
}

#define open fake_open
#define close fake_close
#define ioctl fake_ioctl
#define mmap fake_mmap
#define mali_kbase_probe probe_with_fake_calls
#include "GS/DriverReport/mali_kbase_probe.c"

int mali_kbase_probe_on_fake(struct mali_kbase_fake* kernel, char* json, size_t cap)
{
	kernel->bad_arguments = 0;
	kernel->live_objects = 0;
	s_kernel = kernel;
	return probe_with_fake_calls(json, cap);
}
