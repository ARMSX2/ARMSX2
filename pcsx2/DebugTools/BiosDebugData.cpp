// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "BiosDebugData.h"
#include "PineStep.h"
#include "PineRetire.h"
#include "IopMem.h"
#include "Memory.h"
#include "VMManager.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <optional>
#include <span>

namespace
{
	using Ram = std::span<const u8>;
	using Threads = std::vector<std::unique_ptr<BiosThread>>;

	bool Contains(size_t capacity, u32 address, size_t size)
	{
		return address < capacity && size <= capacity - address;
	}

	template <typename T = u32>
	T Read(Ram ram, u32 address)
	{
		T result;
		std::memcpy(&result, ram.data() + address, sizeof(result));
		return result;
	}

	// Both kernels materialize a pointer in v0. ADDIU sign extends its low
	// half, unlike ORI. Verify both registers before using the immediates.
	std::optional<u32> LoadAddress(Ram ram, u32 pc)
	{
		const u32 high = Read(ram, pc);
		const u32 low = Read(ram, pc + 4);
		if ((high >> 16) != 0x3c02)
			return {};
		if ((low >> 16) == 0x2442)
			return (high << 16) + static_cast<s16>(low);
		if ((low >> 16) == 0x3442)
			return (high << 16) | static_cast<u16>(low);
		return {};
	}

	bool ValidStatus(u32 status)
	{
		switch (static_cast<ThreadStatus>(status))
		{
			case ThreadStatus::THS_RUN:
			case ThreadStatus::THS_READY:
			case ThreadStatus::THS_WAIT:
			case ThreadStatus::THS_SUSPEND:
			case ThreadStatus::THS_WAIT_SUSPEND:
			case ThreadStatus::THS_DORMANT:
				return true;
			default:
				return false;
		}
	}

	constexpr u32 kernel_size = 0x5000 + 24;

	std::optional<u32> EETable(Ram kernel, u32* instruction = nullptr)
	{
		std::optional<u32> result;
		for (u32 pc = 0; pc + 28 <= kernel.size(); pc += 4)
		{
			if (std::memcmp(kernel.data() + pc, ThreadListInstructions, sizeof(ThreadListInstructions)) != 0)
				continue;
			// The loop initializes the status member, eight bytes into the first record.
			const auto status = LoadAddress(kernel, pc + 20);
			if (!status || *status < 0x80010008 || *status >= 0x80020008 || *status % 4)
				continue;
			if (result)
				return {};
			if (instruction)
				*instruction = pc;
			result = *status - 0x80000000 - offsetof(EEInternalThread, status);
		}
		return result;
	}

	bool ValidEEThread(u32 tid, const EEInternalThread& thread)
	{
		if (!ValidStatus(thread.status) || thread.currentPriority < 0 || thread.currentPriority > 128 ||
			thread.entry % 4 || thread.resumeAddr % 4)
			return false;
		// Slot zero is the idle thread. Its context can be a kernel sentinel
		// instead of a saved frame on a user stack.
		return !tid || (thread.entry && thread.stackSize > 0 &&
			Contains(Ps2MemSize::ExposedRam, thread.stackMem, thread.stackSize));
	}

	// The debugger can walk a switched-out thread's frame. Identifying the
	// running thread uses only the live SP and never reads these frames.
	bool ValidSavedFrame(u32 tid, const EEInternalThread& thread)
	{
		const auto state = static_cast<ThreadStatus>(thread.status);
		return !tid || state == ThreadStatus::THS_RUN || state == ThreadStatus::THS_DORMANT ||
			(thread.regCtx && thread.regCtx % 16 == 0 && thread.regCtx >= thread.stackMem &&
				Contains(thread.stackSize, thread.regCtx - thread.stackMem, sizeof(EEInternalCtx)));
	}

	std::optional<u32> IOPHead(Ram ram, u32* saved = nullptr)
	{
		std::optional<u32> result;
		const bool known = saved && *saved;
		const u32 start = known ? *saved - 1 : 0;
		for (u32 table = start; Contains(ram.size(), table, 0x24); table += 4)
		{
			if (known && table != start)
				break;
			// The thbase export table's fourth function returns the manager.
			// Import tables use the same name but have jump stubs instead of pointers.
			if (std::memcmp(ram.data() + table + 12, "thbase\0", 8) != 0 || Read(ram, table) == 0x41e00000)
				continue;
			const u16 version = Read<u16>(ram, table + 8);
			const u32 fn = Read(ram, table + 0x20);
			if ((version >> 8) != 1 || !fn || fn % 4 || !Contains(ram.size(), fn, 16))
				continue;
			const auto manager = LoadAddress(ram, fn);
			if (!manager || !*manager || *manager % 4 || Read(ram, fn + 8) != 0x03e00008 || Read(ram, fn + 12))
				continue;
			const u32 offset = version > 0x101 ? 0x430 : 0x42c;
			if (result || !Contains(ram.size(), *manager, offset + 4))
				return {};
			if (saved)
				*saved = table + 1;
			result = Read(ram, *manager + offset);
		}
		return result;
	}

	std::optional<IOPInternalThread> ReadIOPThread(Ram ram, u32 item)
	{
		const u32 capacity = static_cast<u32>(ram.size());
		if (item % 4 || !Contains(capacity, item, 0x44) || Read<u16>(ram, item + 8) != 0x7f01)
			return {};
		IOPInternalThread data{};
		data.tid = Read<u16>(ram, item + 0xa);
		data.status = ram[item + 0xc];
		data.initPriority = Read<u16>(ram, item + 0xe);
		data.regCtx = Read(ram, item + 0x10);
		data.waitstate = Read<u16>(ram, item + 0x1c);
		data.waitId = Read(ram, item + 0x20);
		data.entrypoint = Read(ram, item + 0x38);
		data.stacMem = Read(ram, item + 0x3c);
		data.stackSize = Read(ram, item + 0x40);

		if (!ValidStatus(data.status) || data.initPriority > 127 || data.entrypoint % 4 ||
			!data.stackSize || !Contains(capacity, data.stacMem, data.stackSize))
			return {};
		if (data.regCtx)
		{
			if (data.regCtx % 4 || data.regCtx < data.stacMem || !Contains(data.stackSize, data.regCtx - data.stacMem, 0x90))
				return {};
			data.PC = Read(ram, data.regCtx + 0x8c);
		}
		else if (data.status != static_cast<u32>(ThreadStatus::THS_DORMANT))
			return {};
		return data;
	}
} // namespace

#ifdef ENABLE_PINE_DEBUGGER
PineRetire::Internal::Thread PineStep::Internal::CurrentIOPThread(u32 sp, u32& manager)
{
	if (!iopMem)
		return {};
	const Ram ram{iopMem->Main, Ps2MemSize::ExposedIopRam};
	const auto head = IOPHead(ram, &manager);
	if (!head)
		return {};

	PineRetire::Internal::Thread current;
	std::array<u32, 256> ids;
	u32 count = 0;
	for (u32 item = *head; item; item = Read(ram, item + 0x24))
	{
		const auto thread = ReadIOPThread(ram, item);
		if (!thread || count == ids.size() || std::find(ids.begin(), ids.begin() + count, thread->tid) != ids.begin() + count)
			return {};
		ids[count++] = thread->tid;
		if (thread->status != static_cast<u32>(ThreadStatus::THS_RUN))
			continue;
		if (current.id != UINT32_MAX || sp - thread->stacMem > thread->stackSize)
			return {};
		current = {thread->tid, thread->entrypoint, thread->stacMem, thread->stackSize, item};
	}
	return current;
}

namespace PineRetire::Internal
{
	ThreadTable LocateTable()
	{
		if (!eeMem)
			return {};
		u32 instruction;
		const auto start = EETable({eeMem->Main, kernel_size}, &instruction);
		if (!start || !Contains(Ps2MemSize::ExposedRam, *start, 256 * sizeof(EEInternalThread)))
			return {};
		return {instruction, *start};
	}

	ThreadObservation ObserveThread(ThreadTable table, u32 sp)
	{
		// Recheck the kernel signature and table address at each witness.
		// Never retain a pointer into guest memory or infer a thread from sp.
		if (!eeMem || !Contains(kernel_size, table.instruction, 28) ||
			!Contains(Ps2MemSize::ExposedRam, table.address, 256 * sizeof(EEInternalThread)))
			return {{}, UINT32_MAX, "no-table"};
		const Ram ram{eeMem->Main, Ps2MemSize::ExposedRam};
		if (std::memcmp(ram.data() + table.instruction, ThreadListInstructions, sizeof(ThreadListInstructions)) != 0 ||
			LoadAddress(ram, table.instruction + 20) != 0x80000000 + table.address + offsetof(EEInternalThread, status))
			return {{}, UINT32_MAX, "changed-table"};

		ThreadObservation result;
		u32 running = 0;
		for (u32 tid = 0; tid < 256; ++tid)
		{
			const u32 address = table.address + tid * sizeof(EEInternalThread);
			if (!Read(ram, address + offsetof(EEInternalThread, status)))
				continue;
			const auto thread = Read<EEInternalThread>(ram, address);
			if (!ValidEEThread(tid, thread) && result.invalid == UINT32_MAX)
				result.invalid = tid;
			if (thread.status != static_cast<int>(ThreadStatus::THS_RUN))
				continue;
			++running;
			result.scheduled = {tid, thread.entry, thread.stackMem, static_cast<u32>(thread.stackSize), thread.root};
		}

		if (running != 1)
			result.scheduled = {};
		if (result.invalid != UINT32_MAX)
			result.reason = "invalid-record";
		else if (running != 1)
			result.reason = running ? "multiple-running" : "no-running";
		else if (!result.scheduled.id)
			result.reason = "idle-thread";
		else if (sp - result.scheduled.stack > result.scheduled.size)
			result.reason = "outside-stack";
		return result;
	}
} // namespace PineRetire::Internal
#endif

std::vector<std::unique_ptr<BiosThread>> getEEThreads()
{
	if (VMManager::GetState() != VMState::Paused || !eeMem)
		return {};

	// Loading a checkpoint can skip the kernel's startup syscalls. Discover
	// the table on demand and keep no guest pointers between stops.
	const std::vector<u8> kernel(eeMem->Main, eeMem->Main + kernel_size);
	const auto start = EETable(kernel);
	std::array<EEInternalThread, 256> table;
	if (!start || !Contains(Ps2MemSize::ExposedRam, *start, sizeof(table)))
		return {};
	std::memcpy(table.data(), eeMem->Main + *start, sizeof(table));

	Threads threads;
	u32 running = 0;
	for (u32 tid = 0; tid < table.size(); ++tid)
	{
		const auto& thread = table[tid];
		if (!thread.status)
			continue;
		if (!ValidEEThread(tid, thread) || !ValidSavedFrame(tid, thread))
			return {};
		running += thread.status == static_cast<int>(ThreadStatus::THS_RUN);
		threads.emplace_back(std::make_unique<EEThread>(tid, thread));
	}
	if (running != 1)
		return {};
	return threads;
}

std::vector<std::unique_ptr<BiosThread>> getIOPThreads()
{
	if (VMManager::GetState() != VMState::Paused || !iopMem)
		return {};

	// The export table, list links and saved contexts can all be in different
	// parts of IOP RAM. Follow only offsets in this copy, never I/O handlers.
	const u32 capacity = Ps2MemSize::ExposedIopRam;
	const std::vector<u8> ram(iopMem->Main, iopMem->Main + capacity);
	const auto head = IOPHead(ram);
	if (!head)
		return {};

	Threads threads;
	u32 running = 0;
	for (u32 item = *head; item; item = Read(ram, item + 0x24))
	{
		if (threads.size() == 256)
			return {};
		const auto thread = ReadIOPThread(ram, item);
		if (!thread)
			return {};
		const auto& data = *thread;
		// A repeated thread ID also detects a cyclic list.
		if (std::any_of(threads.begin(), threads.end(), [&](const auto& thread) { return thread->TID() == data.tid; }))
			return {};
		running += data.status == static_cast<u32>(ThreadStatus::THS_RUN);
		threads.emplace_back(std::make_unique<IOPThread>(data));
	}
	if (running != 1)
		return {};
	return threads;
}

std::vector<IopMod> getIOPModules()
{
	if (!VMManager::HasValidVM() || CurrentBiosInformation.iopModListAddr == 0)
		return {};

	u32 maddr = iopMemRead32(CurrentBiosInformation.iopModListAddr);
	std::vector<IopMod> modlist;

	for (int i = 0; maddr != 0; i++)
	{
		if (maddr >= Ps2MemSize::ExposedIopRam)
		{
			// outside of memory
			return {};
		}

		if (i > 1000)
			return {};

		IopMod& mod = modlist.emplace_back();

		u32 nstr = iopMemRead32(maddr + 4);
		if (nstr)
		{
			mod.name = iopMemReadString(iopMemRead32(maddr + 4));
		}
		else
		{
			mod.name = "(NULL)";
		}

		mod.version = iopMemRead16(maddr + 8);
		mod.entry = iopMemRead32(maddr + 0x10);
		mod.gp = iopMemRead32(maddr + 0x14);
		mod.text_addr = iopMemRead32(maddr + 0x18);
		mod.text_size = iopMemRead32(maddr + 0x1c);
		mod.data_size = iopMemRead32(maddr + 0x20);
		mod.bss_size = iopMemRead32(maddr + 0x24);

		maddr = iopMemRead32(maddr);
	}

	return modlist;
}
