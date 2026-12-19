// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineTrace.h"

#include "DebugTools/Debug.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineSession.h"
#include "IopThread/IopThreadMode.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <mutex>
#include <new>
#include <thread>

namespace PineTrace
{
	namespace
	{
		struct Source
		{
			const char* name;
			TraceLog* log;
			const char* coverage;
		};

		// Match source objects, never their display prefixes (e.g. both
		// processors use "Counters"). Null entries have no usable producer.
		const Source sources[] = {
			{"ee.bios", &TraceLogging.EE.Bios, "Syscall numbers only. No guest descriptors."},
			{"ee.memory", &TraceLogging.EE.Memory, "Uninstalled and unknown memory handlers, plus IOP SIF register diagnostics."},
			{"ee.giftag", nullptr, "No active GIF tag logger."},
			{"ee.vifcode", &TraceLogging.EE.VIFcode, "VIF command log pass."},
			{"ee.mskpath3", &TraceLogging.EE.MSKPATH3, "ARM64 VIF compiler row mask setup only. No runtime path masking."},
			{"ee.r5900", nullptr, "Instruction logging compiled out. Unknown opcode diagnostics excluded."},
			{"ee.cop0", &TraceLogging.EE.COP0, "TLB and selected debug register operations."},
			{"ee.cop1", nullptr, "No COP1 trace producer."},
			{"ee.cop2", &TraceLogging.EE.COP2, "VU helper diagnostics only. No compiled instruction stream."},
			{"ee.cache", &TraceLogging.EE.Cache, "Interpreter cache simulation. Host addresses suppressed."},
			{"ee.knownhw", &TraceLogging.EE.KnownHw, "Named hardware handler accesses, subject to register filters."},
			{"ee.unknownhw", &TraceLogging.EE.UnknownHw, "Unmatched hardware handler accesses, subject to register filters."},
			{"ee.dmahw", &TraceLogging.EE.DMAhw, "DMA register and transfer diagnostics."},
			{"ee.ipu", &TraceLogging.EE.IPU, "Image processing commands, FIFOs and DMA."},
			{"ee.dmac", nullptr, "No separate controller logger. DMA diagnostics use ee.dmahw."},
			{"ee.counters", &TraceLogging.EE.Counters, "Counter registers and gate transitions."},
			{"ee.spr", &TraceLogging.EE.SPR, "Scratchpad DMA and FIFO diagnostics."},
			{"ee.vif", &TraceLogging.EE.VIF, "VIF FIFO, unpack and transfer diagnostics, including compiler messages."},
			{"ee.gif", &TraceLogging.EE.GIF, "GIF transfers and graphics register handlers."},
			{"iop.bios", &TraceLogging.IOP.Bios, "Interpreter IRX import indices and arguments. Dynamic names suppressed."},
			{"iop.memcards", nullptr, "No card logger. Storage disabled in the runner."},
			{"iop.pad", nullptr, "No pad trace producer."},
			{"iop.r3000a", &TraceLogging.IOP.R3000A, "Interpreter dispatch words, branch and exception diagnostics."},
			{"iop.cop2", nullptr, "No IOP COP2 trace producer."},
			{"iop.memory", &TraceLogging.IOP.Memory, "Selected failing accesses only."},
			{"iop.knownhw", &TraceLogging.IOP.KnownHw, "Named register accesses. Disc data suppressed."},
			{"iop.unknownhw", &TraceLogging.IOP.UnknownHw, "Unmatched register accesses."},
			{"iop.dmahw", &TraceLogging.IOP.DMAhw, "Selected DMA channels."},
			{"iop.dmac", nullptr, "No separate controller logger. DMA diagnostics use iop.dmahw."},
			{"iop.counters", &TraceLogging.IOP.Counters, "Timer registers and interrupts."},
			{"iop.cdvd", &TraceLogging.IOP.CDVD, "Command, status and sector diagnostics. No keys or parameter streams."},
			{"iop.mdec", &TraceLogging.IOP.MDEC, "Motion decoder registers and DMA. No extra data reads."},
			{"misc.sif", &TraceLogging.SIF, "Shared FIFO and transfer diagnostics. No single cycle domain."},
		};

		constexpr size_t source_count = std::size(sources);
		constexpr u32 max_events = 16384;
		static_assert(sizeof(Event) * max_events + sizeof(Count) * source_count <= 4 * 1024 * 1024);

		const char* Unavailable(const TraceLog* log)
		{
#ifndef PCSX2_DEVBUILD
			return "notBuilt";
#else
			if (!log)
				return "noProducer";
#ifndef ARCH_ARM64
			if (log == &TraceLogging.EE.MSKPATH3)
				return "notBuilt";
#endif
			if ((log == &TraceLogging.IOP.Bios || log == &TraceLogging.IOP.R3000A) && psxCpu != &psxInt)
				return "interpreterOnly";
			if (log == &TraceLogging.EE.Cache && (Cpu != &intCpu || !CHECK_CACHE))
				return "cacheDisabled";
			return nullptr;
#endif
		}

		std::array<Count, source_count> s_counts{};
		std::unique_ptr<Event[]> s_events;
		u32 s_size = 0;
		u32 s_limit = 0;
		bool s_active = false;

#ifdef PCSX2_DEVBUILD
		std::mutex s_mutex;
		std::thread::id s_owner;
		u32 s_ticket = 0;

		bool PublicDiscEvent(std::string_view format)
		{
			// Only retain commands, status, seeks and transfer sizes. Other
			// register and data paths include credentials and payload bytes.
			constexpr std::string_view prefixes[] = {
				"SECTOR ", "READBLOCK:", "Buffering sector", "Cdvd Seek ", "CdSpinUp ", "CdSeek ",
				"CDRead ", "DvdRead ", "Cdr Interrupt ", "cdvdRead0", "cdvdRead13(", "cdvdRead15(",
				"cdvdRead16(", "cdvdRead17(", "cdvdWrite04:", "cdvdWrite06(", "cdvdWrite07(",
				"cdvdWrite08(", "cdvdWrite0A(", "cdvdWrite0F(", "cdvdWrite16:"};
			for (const auto prefix : prefixes)
				if (format.starts_with(prefix))
					return true;
			return false;
		}

		// Producer formats mix platform-specific length modifiers. Never replay
		// their varargs or accept a pointer as an integer. Only static syscall
		// names and the two hardware adapters can contribute string fields.
		void Render(Event& event, Count& count, const TraceLog& log, std::string_view format,
			const TraceLog::Field* fields, size_t size)
		{
			const bool syscall = &log == &TraceLogging.EE.Bios && format == "Bios call: %s (%x)" && size == 2;
			const char* syscall_name = nullptr;
			if (syscall && !fields[1].text && fields[1].number < std::size(R5900::bios))
				syscall_name = R5900::bios[fields[1].number];
			const bool hardware = format == "%-12s @ 0x%08X/%-16s %s %s" && size == 5 &&
				(&log == &TraceLogging.EE.KnownHw || &log == &TraceLogging.EE.UnknownHw ||
				 &log == &TraceLogging.IOP.KnownHw || &log == &TraceLogging.IOP.UnknownHw);
			if ((syscall && !syscall_name) ||
				(&log == &TraceLogging.EE.Cache && format.find("%z") != format.npos) ||
				(&log == &TraceLogging.IOP.CDVD && !PublicDiscEvent(format)) ||
				(&log == &TraceLogging.IOP.KnownHw && format.find("Cdvd") != format.npos) ||
				(hardware && (fields[1].number & 0xffff0000u) == 0x1f400000u))
			{
				std::snprintf(event.text, sizeof(event.text), "[redacted]");
				++count.redacted;
				return;
			}
			if (&log == &TraceLogging.IOP.R3000A && format == "%s" && event.has_context)
			{
				std::snprintf(event.text, sizeof(event.text), "instruction %08x", psxRegs.code);
				return;
			}

			size_t pos = 0;
			bool redacted = false;
			auto put = [&](char ch) {
				if (pos < sizeof(event.text) - 1)
					event.text[pos] = ch >= ' ' && ch <= '~' ? ch : ' ';
				++pos;
			};
			size_t arg = 0;
			for (size_t i = 0; i < format.size(); ++i)
			{
				if (format[i] != '%')
				{
					put(format[i]);
					continue;
				}
				if (++i < format.size() && format[i] == '%')
				{
					put('%');
					continue;
				}

				int width = 0;
				while (i < format.size() && (format[i] == '-' || format[i] == '.' ||
					(format[i] >= '0' && format[i] <= '9')))
				{
					if (format[i] == '.')
						width = 0;
					else if (format[i] != '-')
						width = std::min(32, width * 10 + format[i] - '0');
					++i;
				}
				if (format.substr(i).starts_with("I64"))
					i += 3;
				while (i < format.size() && (format[i] == 'l' || format[i] == 'z'))
					++i;
				if (i == format.size() || arg == size)
				{
					redacted = true;
					put('?');
					break;
				}
				const auto& field = fields[arg++];
				const char* label = hardware ? field.text : nullptr;
				if (syscall && arg == 1 && field.text == syscall_name)
					label = syscall_name;
				if (format[i] == 's' && label)
				{
					for (const char* p = label; *p; ++p)
						put(*p);
					continue;
				}
				char number[40];
				const char type = format[i];
				if (field.text || (type != 'd' && type != 'u' && type != 'x' && type != 'X' && type != 'i'))
				{
					redacted = true;
					put('?');
					continue;
				}
				if (type == 'd' || type == 'i')
					std::snprintf(number, sizeof(number), "%0*lld", width, static_cast<long long>(field.number));
				else
					std::snprintf(number, sizeof(number), type == 'u' ? "%0*llu" : type == 'X' ? "%0*llX" : "%0*llx",
						width, static_cast<unsigned long long>(field.number));
				for (const char* p = number; *p; ++p)
					put(*p);
			}
			count.redacted += redacted;
			count.truncated += pos >= sizeof(event.text);
		}

		void Capture(const TraceLog& log, u32 ticket, const char* format, const TraceLog::Field* fields, size_t size)
		{
			std::lock_guard lock(s_mutex);
			// A worker may have entered the macro before End or a later Begin.
			if (ticket != log.capture.load(std::memory_order_relaxed))
				return;
			const u32 index = ticket - s_ticket;
			if (index >= source_count || sources[index].log != &log)
				return;

			Count& count = s_counts[index];
			++count.seen;
			if (s_size == s_limit)
			{
				++count.dropped;
				return;
			}

			Event& event = s_events[s_size++];
			event = {};
			event.channel = index;
			event.sequence = s_size;
			event.cpu_thread = std::this_thread::get_id() == s_owner;
			event.has_context = event.cpu_thread && &log != &TraceLogging.SIF &&
				&log != &TraceLogging.EE.MSKPATH3 && &log != &TraceLogging.EE.COP2;
			if (event.has_context)
			{
				event.iop = std::string_view(sources[index].name).starts_with("iop.");
				event.cycle = event.iop ? psxRegs.cycle : cpuRegs.cycle;
				event.pc = event.iop ? psxRegs.pc : cpuRegs.pc;
			}
			Render(event, count, log, format, fields, size);
		}
#endif
	} // namespace

	std::span<const Channel> Channels()
	{
		static std::array<Channel, source_count> list;
		for (size_t i = 0; i < source_count; ++i)
			list[i] = {sources[i].name, Unavailable(sources[i].log), sources[i].coverage};
		return list;
	}

	bool Begin(std::span<const std::string_view> names, u32 limit)
	{
#ifdef PCSX2_DEVBUILD
		if (s_active || names.empty() || names.size() > source_count || !limit || limit > max_events ||
			!PineDebug::Entry::Internal::IsRunner() || !VMManager::Internal::IsOnCPUThread() ||
			VMManager::GetState() != VMState::Paused || !PineDebug::IsolatedStorage() ||
			IopThread::GetMode() != IopThreadMode::Off)
			return false;

		std::array<Count, source_count> selection{};
		for (auto name : names)
		{
			const auto it = std::find_if(std::begin(sources), std::end(sources),
				[name](const Source& src) { return name == src.name; });
			if (it == std::end(sources) || Unavailable(it->log))
				return false;
			Count& count = selection[it - sources];
			if (count.selected)
				return false;
			count.selected = true;
		}

		std::lock_guard lock(s_mutex);
		s_events.reset();
		s_size = 0;
		s_counts = {};
		s_events.reset(new (std::nothrow) Event[limit]);
		if (!s_events)
			return false;
		s_limit = limit;
		s_counts = selection;
		s_owner = std::this_thread::get_id();
		s_active = true;
		s_ticket = s_ticket > UINT32_MAX - 2 * source_count ? 1 : s_ticket + source_count;
		for (u32 i = 0; i < source_count; ++i)
			if (s_counts[i].selected)
				sources[i].log->capture.store(s_ticket + i, std::memory_order_release);
		return true;
#else
		return false;
#endif
	}

	bool Active()
	{
		return s_active;
	}

	void End()
	{
#ifdef PCSX2_DEVBUILD
		if (!s_active)
			return;
		std::lock_guard lock(s_mutex);
		for (u32 i = 0; i < source_count; ++i)
			if (s_counts[i].selected)
				sources[i].log->capture.store(0, std::memory_order_release);
		s_active = false;
#endif
	}

	std::span<const Event> Events()
	{
		if (s_active)
			return {};
		return {s_events.get(), s_size};
	}

	std::span<const Count> Counts()
	{
		if (s_active)
			return {};
		return s_counts;
	}

	void Reset()
	{
		End();
		s_events.reset();
		s_size = 0;
		s_counts = {};
	}
} // namespace PineTrace

#ifdef PCSX2_DEVBUILD
void TraceLog::Record(u32 ticket, const char* format, const Field* fields, size_t count) const
{
	PineTrace::Capture(*this, ticket, format, fields, count);
}
#endif
