// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineTrace.h"

#include "DebugTools/Debug.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineSession.h"
#include "Hw.h"
#include "IopThread/IopThreadMode.h"
#include "R3000A.h"
#include "R5900.h"
#include "R5900OpcodeTables.h"
#include "VMManager.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>
#include <new>
#include <thread>

namespace PineTrace
{
	namespace
	{
		std::atomic<u32> s_console[2]{};
		std::atomic<u32> s_console_bytes[2]{};
		std::atomic<u32> s_disc{};
		std::atomic<u32> s_core{}, s_cop1{};

		struct Source
		{
			const char* name;
			TraceLog* log;
			const char* coverage;
			std::atomic<u32>* direct = nullptr;
		};

		// Match source objects, never display prefixes shared by the CPUs.
		// Direct sources have their own tickets independent of legacy sinks.
		const Source sources[] = {
			{"ee.bios", &TraceLogging.EE.Bios, "Syscall numbers only. No guest descriptors."},
			{"ee.memory", &TraceLogging.EE.Memory, "Uninstalled and unknown memory handlers, plus IOP SIF register diagnostics."},
			{"ee.giftag", &TraceLogging.EE.GIFtag, "Accepted path tags. Decoded format and counts only."},
			{"ee.vifcode", &TraceLogging.EE.VIFcode, "VIF command log pass."},
			{"ee.mskpath3", &TraceLogging.EE.MSKPATH3, "ARM64 VIF compiler row mask setup only. No runtime path masking."},
			{"ee.r5900", nullptr, "EE issue sites excluding coprocessors and CACHE. Sampled cycles, no retirement proof.", &s_core},
			{"ee.cop0", &TraceLogging.EE.COP0, "TLB and selected debug register operations."},
			{"ee.cop1", nullptr, "EE COP1, LWC1 and SWC1 issue sites. Sampled cycles, no retirement proof.", &s_cop1},
			{"ee.cop2", &TraceLogging.EE.COP2, "VU helper diagnostics only. No compiled instruction stream."},
			{"ee.cache", &TraceLogging.EE.Cache, "Interpreter cache simulation. Host addresses suppressed."},
			{"ee.knownhw", &TraceLogging.EE.KnownHw, "Named hardware handler accesses, subject to register filters."},
			{"ee.unknownhw", &TraceLogging.EE.UnknownHw, "Unmatched hardware handler accesses, subject to register filters."},
			{"ee.dmahw", &TraceLogging.EE.DMAhw, "DMA register and transfer diagnostics."},
			{"ee.ipu", &TraceLogging.EE.IPU, "Image processing commands, FIFOs and DMA."},
			{"ee.dmac", &TraceLogging.EE.DMAC, "Channel start, queue and resume decisions. No transfer payload."},
			{"ee.counters", &TraceLogging.EE.Counters, "Counter registers and gate transitions."},
			{"ee.spr", &TraceLogging.EE.SPR, "Scratchpad DMA and FIFO diagnostics."},
			{"ee.vif", &TraceLogging.EE.VIF, "VIF FIFO, unpack and transfer diagnostics, including compiler messages."},
			{"ee.gif", &TraceLogging.EE.GIF, "GIF transfers and graphics register handlers."},
			{"iop.bios", &TraceLogging.IOP.Bios, "Interpreter IRX import indices and arguments. Dynamic names suppressed."},
			{"iop.memcards", &TraceLogging.IOP.Memcards, "SIO2 card requests, including absent cards. Storage stays disabled."},
			{"iop.pad", &TraceLogging.IOP.PAD, "SIO2 pad requests by port and byte count. No button or response data."},
			{"iop.r3000a", &TraceLogging.IOP.R3000A, "Interpreter dispatch words, branch and exception diagnostics."},
			{"iop.cop2", &TraceLogging.IOP.COP2, "Geometry engine helper entry including transfers. No operand values."},
			{"iop.memory", &TraceLogging.IOP.Memory, "Selected failing accesses only."},
			{"iop.knownhw", &TraceLogging.IOP.KnownHw, "Named register accesses. Disc data suppressed."},
			{"iop.unknownhw", &TraceLogging.IOP.UnknownHw, "Unmatched register accesses."},
			{"iop.dmahw", &TraceLogging.IOP.DMAhw, "Selected DMA channels."},
			{"iop.dmac", &TraceLogging.IOP.DMAC, "DMA interrupt checks, including masked requests and bank polls."},
			{"iop.counters", &TraceLogging.IOP.Counters, "Timer registers and interrupts."},
			{"iop.cdvd", &TraceLogging.IOP.CDVD, "Command, status and sector diagnostics. No keys or parameter streams."},
			{"iop.mdec", &TraceLogging.IOP.MDEC, "Motion decoder registers and DMA. No extra data reads."},
			{"misc.sif", &TraceLogging.SIF, "Shared FIFO and transfer diagnostics. No single cycle domain."},
			{"ee.console", nullptr, "SIO transmit lines. Fixed status labels only. Other text redacted.", &s_console[0]},
			{"iop.console", nullptr, "STDOUT port lines. Fixed status labels only. Other text redacted. Includes EE cycle.", &s_console[1]},
			{"iop.disc", nullptr, "CD, audio and DVD read requests with EE cycle. No payload or completion evidence.", &s_disc},
			{"ee.consoleBytes", nullptr, "Sensitive guest SIO transmit bytes in hex. First-byte context, up to 64 bytes per event.", &s_console_bytes[0]},
			{"iop.consoleBytes", nullptr, "Sensitive guest STDOUT bytes in hex. First-byte context and EE cycle, up to 64 bytes per event.", &s_console_bytes[1]},
		};

		constexpr size_t source_count = std::size(sources);
		constexpr u32 max_events = 16384;
		static_assert(sizeof(Event) * max_events + sizeof(Count) * source_count <= 4 * 1024 * 1024);

		const char* Unavailable(const Source& source)
		{
#ifndef PCSX2_DEVBUILD
			return "notBuilt";
#else
			const TraceLog* log = source.log;
			if (source.direct == &s_core || source.direct == &s_cop1)
			{
#ifdef ARCH_ARM64
				if (Cpu == &recCpu)
					return nullptr;
#endif
				return Cpu == &intCpu ? nullptr : "interpreterOnly";
			}
			if (!log)
				return source.direct ? nullptr : "noProducer";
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
		std::array<u32, 64> s_site_storage;
		std::span<const u32> s_sites;

		std::atomic<u32>& Subscription(const Source& src)
		{
			return src.direct ? *src.direct : src.log->capture;
		}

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
			// A concurrent hardware channel must not expose console or disc bytes.
			const u32 reg = hardware ? static_cast<u32>(fields[1].number) : 0;
			if ((syscall && !syscall_name) ||
				(&log == &TraceLogging.EE.Cache && format.find("%z") != format.npos) ||
				(&log == &TraceLogging.IOP.CDVD && !PublicDiscEvent(format)) ||
				(&log == &TraceLogging.IOP.KnownHw && format.find("Cdvd") != format.npos) ||
				(reg & 0xffff0000u) == 0x1f400000u ||
				(reg & ~0xfu) == SIO_TXFIFO || (reg & ~0xfu) == 0x1f803800u)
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

		u32 s_last_channel = 0;

		Event* Reserve(u32 index)
		{
			s_last_channel = index;
			Count& count = s_counts[index];
			++count.seen;
			if (s_size == s_limit)
			{
				++count.dropped;
				return nullptr;
			}

			const TraceLog* log = sources[index].log;
			Event& event = s_events[s_size++];
			event = {};
			event.channel = index;
			event.sequence = s_size;
			event.cpu_thread = std::this_thread::get_id() == s_owner;
			event.has_context = event.cpu_thread && log != &TraceLogging.SIF &&
				log != &TraceLogging.EE.MSKPATH3 && log != &TraceLogging.EE.COP2;
			if (event.has_context)
			{
				event.iop = std::string_view(sources[index].name).starts_with("iop.");
				event.cycle = event.iop ? psxRegs.cycle : cpuRegs.cycle;
				event.pc = event.iop ? psxRegs.pc : cpuRegs.pc;
			}
			return &event;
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
			if (Event* event = Reserve(index))
				Render(*event, s_counts[index], log, format, fields, size);
		}

		// Reserve on the first byte so interleaved events retain their order and
		// timestamp. A full chunk can be the last one, so defer its final label.
		struct ConsoleChunk
		{
			static constexpr u32 limit = 64;
			static_assert(2 * limit + sizeof("eeCycle=18446744073709551615 more ") <= sizeof(Event::text));
			Event* event = nullptr;
			u64 ee_cycle = 0;
			u32 length = 0;
			char hex[2 * limit + 1]{};

			void Finish(const char* kind)
			{
				if (event)
					std::snprintf(event->text, sizeof(event->text), "eeCycle=%llu %s %s",
						static_cast<unsigned long long>(ee_cycle), kind, hex);
				*this = {};
			}

			void Append(u32 index, u8 byte)
			{
				if (length && (length == limit || s_last_channel != index))
					Finish("more");
				if (!length)
				{
					event = Reserve(index);
					ee_cycle = cpuRegs.cycle;
				}
				if (event)
				{
					constexpr char digits[] = "0123456789abcdef";
					hex[2 * length] = digits[byte >> 4];
					hex[2 * length + 1] = digits[byte & 15];
				}
				++length;
				if (byte == '\r' || byte == '\n')
					Finish(byte == '\r' ? "cr" : "lf");
			}
		};

		ConsoleChunk s_chunks[2];

		// Status channels match only static labels and never copy guest text.
		constexpr std::string_view statuses[] = {
			"OK", "READY", "PASS", "FAIL", "FAILED", "SUCCESS", "DONE", "DEBUG", "INFO",
			"WARN", "WARNING", "ERROR", "FATAL", "PANIC", "START", "STOP", "LOADING"};
		static_assert(std::size(statuses) < 32);

		struct Line
		{
			u32 possible = (1u << std::size(statuses)) - 1;
			u32 length = 0;
			std::string_view status;
			bool bracket = false;
			bool cr = false;

			void Match(u8 byte, bool newline)
			{
				if (!length && byte == '[')
				{
					bracket = true;
					return;
				}
				const u32 pos = length - bracket;
				const u8 upper = (byte >= 'a' && byte <= 'z') ? byte - ('a' - 'A') : byte;
				for (u32 i = 0; i < std::size(statuses); ++i)
				{
					if (!(possible & (1u << i)))
						continue;
					const std::string_view word = statuses[i];
					if (pos == word.size() && (bracket ? byte == ']' : newline || byte == ':' || byte == ' ' || byte == '\t'))
						status = word;
					if (pos >= word.size() || upper != word[pos])
						possible &= ~(1u << i);
				}
			}
		};

		Line s_lines[2];

		void FlushLine(u32 index, Line& line, bool partial)
		{
			if (Event* event = Reserve(index))
			{
				const bool truncated = partial || line.length >= sizeof(event->text);
				const bool hidden = truncated || (line.length && line.status.empty());
				const bool suffix = !hidden && line.length > line.status.size() + (line.bracket ? 2 : 0);
				const char* label = hidden ? "[redacted]" : line.length ? line.status.data() : "[blank]";
				const char* extra = suffix ? " [redacted]" : "";
				s_counts[index].truncated += truncated;
				s_counts[index].redacted += hidden || suffix;
				if (event->iop)
					std::snprintf(event->text, sizeof(event->text), "eeCycle=%llu %s%s",
						static_cast<unsigned long long>(cpuRegs.cycle), label, extra);
				else
					std::snprintf(event->text, sizeof(event->text), "%s%s", label, extra);
			}
			line = {};
		}
#endif
	} // namespace

#ifdef PCSX2_DEVBUILD
	static u8 InstructionClass(u32 word)
	{
		switch (word >> 26)
		{
			case 0x11: // COP1, LWC1, SWC1
			case 0x31:
			case 0x39:
				return 2;
			case 0x10: // COP0, COP2, COP3, CACHE, LQC2, SQC2
			case 0x12:
			case 0x13:
			case 0x2f:
			case 0x36:
			case 0x3e:
				return 0;
			default:
				return 1;
		}
	}

	bool EEUnfiltered()
	{
		return EEInstructions() && s_sites.empty();
	}

	bool HasEESites(u32 start, u32 end)
	{
		const auto site = std::lower_bound(s_sites.begin(), s_sites.end(), start);
		return site != s_sites.end() && *site < end;
	}

	bool ObserveEE(u32 pc, u32 word)
	{
		return (ee_mask & InstructionClass(word)) && (s_sites.empty() || HasEESites(pc, pc + 1));
	}

	static void RenderSite(Event& event, u32 word)
	{
		const auto reg = [](u32 index) { return cpuRegs.GPR.r[index].UL[0]; };
		const u32 rs = reg((word >> 21) & 31);
		const u32 rt = (word >> 16) & 31;
		const u32 op = word >> 26;
		char store[32]{};
		if (op == 0x2b || op == 0x39) // SW or SWC1
		{
			const u32 address = rs + static_cast<s16>(word);
			if (op == 0x39)
				std::snprintf(store, sizeof(store), " addr=%08x fpr=%08x", address, fpuRegs.fpr[rt].Word());
			else
				std::snprintf(store, sizeof(store), " addr=%08x", address);
		}
		std::snprintf(event.text, sizeof(event.text),
			"instruction %08x %.16s rs=%08x rt=%08x r2=%08x r4=%08x r5=%08x r6=%08x r7=%08x"
			" r16=%08x r17=%08x r18=%08x r29=%08x r31=%08x%s",
			word, R5900::GetInstruction(word).Name, rs, reg(rt), reg(2), reg(4), reg(5), reg(6), reg(7),
			reg(16), reg(17), reg(18), reg(29), reg(31), store);
	}

	void EEIssue(u32 pc, u32 word)
	{
		if (!ObserveEE(pc, word))
			return;
		const auto& source = InstructionClass(word) == 1 ? s_core : s_cop1;
		std::lock_guard lock(s_mutex);
		const u32 ticket = source.load(std::memory_order_relaxed);
		if (!ticket || std::this_thread::get_id() != s_owner)
			return;
		if (Event* event = Reserve(ticket - s_ticket))
		{
			event->pc = pc;
			if (!s_sites.empty())
				return RenderSite(*event, word);
			std::snprintf(event->text, sizeof(event->text), "instruction %08x %.16s", word,
				R5900::GetInstruction(word).Name);
		}
	}

	void ConsoleByte(bool iop, u8 value)
	{
		const u32 ticket = s_console[iop].load(std::memory_order_acquire);
		const u32 bytes = s_console_bytes[iop].load(std::memory_order_acquire);
		if (!ticket && !bytes)
			return;
		std::lock_guard lock(s_mutex);
		if (ticket != s_console[iop].load(std::memory_order_relaxed) ||
			bytes != s_console_bytes[iop].load(std::memory_order_relaxed) || std::this_thread::get_id() != s_owner)
			return;
		if (bytes)
			s_chunks[iop].Append(bytes - s_ticket, value);
		if (!ticket)
			return;
		Line& line = s_lines[iop];
		const bool skip = line.cr && value == '\n';
		line.cr = false;
		if (skip)
			return;
		const bool newline = value == '\r' || value == '\n';
		if (line.possible)
			line.Match(value, newline);
		if (newline)
		{
			FlushLine(ticket - s_ticket, line, false);
			line.cr = value == '\r';
		}
		else if (line.length < sizeof(Event::text))
			++line.length;
	}

	void DiscRead(DiscCommand command, u32 sector, u32 blocks, u32 size, u32 speed, bool cav)
	{
		const u32 ticket = s_disc.load(std::memory_order_acquire);
		if (!ticket)
			return;
		constexpr const char* commands[] = {"CDRead", "CdAudioRead", "DvdRead"};
		const auto kind = static_cast<u32>(command);
		std::lock_guard lock(s_mutex);
		if (ticket != s_disc.load(std::memory_order_relaxed) || std::this_thread::get_id() != s_owner ||
			kind >= std::size(commands))
			return;
		if (Event* event = Reserve(ticket - s_ticket))
			std::snprintf(event->text, sizeof(event->text), "eeCycle=%llu %s sector=%u blocks=%u size=%u speed=%ux %s",
				static_cast<unsigned long long>(cpuRegs.cycle), commands[kind], sector, blocks, size, speed, cav ? "CAV" : "CLV");
	}
#endif

	size_t ChannelCount()
	{
		return source_count;
	}

	std::span<const Channel> Channels()
	{
		static std::array<Channel, source_count> list;
		for (size_t i = 0; i < source_count; ++i)
			list[i] = {sources[i].name, Unavailable(sources[i]), sources[i].coverage};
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
			if (it == std::end(sources) || Unavailable(*it))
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
				Subscription(sources[i]).store(s_ticket + i, std::memory_order_release);
		ee_mask = (s_core.load(std::memory_order_relaxed) ? 1 : 0) | (s_cop1.load(std::memory_order_relaxed) ? 2 : 0);
		return true;
#else
		return false;
#endif
	}

	u32 IssueThrough()
	{
#ifdef PCSX2_DEVBUILD
		std::lock_guard lock(s_mutex);
		if (std::this_thread::get_id() == s_owner && !s_sites.empty())
			return s_size;
#endif
		return UINT32_MAX;
	}

	bool SetSites(std::span<const u32> sites)
	{
#ifdef PCSX2_DEVBUILD
		if (!EEUnfiltered() || std::this_thread::get_id() != s_owner ||
			sites.empty() || sites.size() > s_site_storage.size())
			return false;
		for (size_t i = 0; i < sites.size(); ++i)
			if ((sites[i] & 3) || sites[i] >= 0x02000000 || (i && sites[i] <= sites[i - 1]))
				return false;
		std::copy(sites.begin(), sites.end(), s_site_storage.begin());
		s_sites = std::span(s_site_storage).first(sites.size());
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
		ee_mask = 0;
		s_sites = {};
		for (size_t i = 0; i < std::size(s_lines); ++i)
		{
			s_chunks[i].Finish("end");
			if (s_lines[i].length)
				FlushLine(s_console[i].load(std::memory_order_relaxed) - s_ticket, s_lines[i], true);
			s_lines[i] = {};
		}
		for (u32 i = 0; i < source_count; ++i)
			if (s_counts[i].selected)
				Subscription(sources[i]).store(0, std::memory_order_release);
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
