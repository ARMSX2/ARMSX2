// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Breakpoints.h"
#ifdef ENABLE_PINE_DEBUGGER
#include "PineInspect.h"
#include "PinePoint.h"
#include "IopThread/IopThreadVm.h"
#include "vtlb.h"
#endif
#include <cstring>
#include <array>
#include <type_traits>
#include "SymbolGuardian.h"
#include "MIPSAnalyst.h"
#include <cstdio>
#include "R5900.h"
#include "R5900OpcodeTables.h"
#include "R3000A.h"
#include "Memory.h"
#include "IopMem.h"
#include "common/Console.h"

std::vector<BreakPoint> CBreakPoints::breakPoints_;
u32 CBreakPoints::breakSkipFirstAtEE_ = 0;
u32 CBreakPoints::breakSkipFirstAtIop_ = 0;
bool CBreakPoints::pendingClearSkipFirstAtEE_ = false;
bool CBreakPoints::pendingClearSkipFirstAtIop_ = false;
std::vector<MemCheck> CBreakPoints::memChecks_;
std::vector<MemCheck*> CBreakPoints::cleanupMemChecks_;
bool CBreakPoints::breakpointTriggered_ = false;
BreakPointCpu CBreakPoints::breakpointTriggeredCpu_;
bool CBreakPoints::corePaused = false;

u32 BreakPointCond::Evaluate() const
{
#ifdef ENABLE_PINE_DEBUGGER
	if (pine)
		return PineDebug::EvaluatePoint(*debug, expressionString).value_or(0) != 0;
#endif

	u64 result;
	std::string error;
	return debug->parseExpression(expression, result, error) && result != 0;
}

// called from the dynarec
u32 standardizeBreakpointAddress(u32 addr)
{
	if (addr >= 0xFFFF8000)
		return addr;

	if (addr >= 0xBFC00000 && addr <= 0xBFFFFFFF)
		addr &= 0x1FFFFFFF;

	addr &= 0x7FFFFFFF;

	if ((addr >> 28) == 2 || (addr >> 28) == 3)
		addr &= ~(0xF << 28);
	return addr;
}

// Parses a format string. Calls onLiteral for strings of literal characters and calls
// onExpression for escaped expressions. An escaped expression is an expression that appears
// between curly braces (e.g. {v0}). Can interpret literal curly braces by double escaping,
// e.g. "{{v0}}" would call onLiteral on "{v0}" rather than onExpression. Ideally this is
// meant to be used how we use it in EvaluateInstrumentationLogFormat, building a literal
// string out of the literal segments and evaluating the expressions for the expression statements.
// Returns false if the brackets are unbalanced (e.g. "{{}" contains an unbalanced set of brackets).
template <typename LiteralFn, typename ExpressionFn>
static bool ParseInstrumentationLogFormat(const std::string& format, std::string& error, LiteralFn onLiteral, ExpressionFn onExpression)
{
	std::string literal;
	for (size_t i = 0; i < format.size(); i++)
	{
		const char c = format[i];
		if (c == '{')
		{
			if (i + 1 < format.size() && format[i + 1] == '{')
			{
				literal += '{';
				i++;
				continue;
			}

			const size_t close = format.find('}', i + 1);
			if (close == std::string::npos)
			{
				error = "Unmatched '{' in log format.";
				return false;
			}

			if (!literal.empty())
			{
				onLiteral(literal);
				literal.clear();
			}

			onExpression(format.substr(i + 1, close - (i + 1)));
			i = close;
		}
		else if (c == '}')
		{
			if (i + 1 < format.size() && format[i + 1] == '}')
			{
				literal += '}';
				i++;
				continue;
			}

			error = "Unmatched '}' in log format.";
			return false;
		}
		else
		{
			literal += c;
		}
	}

	if (!literal.empty())
		onLiteral(literal);

	return true;
}

#ifdef ENABLE_PINE_DEBUGGER
namespace PinePoint
{
	struct Program
	{
		PineDebug::PointExpression predicate;
		std::vector<PineDebug::PointExpression> fields;
		mutable u64 last_dispatch = 0;
	};

	struct Occurrence
	{
		u64 id = 0;
		u32 pc = 0;
		bool checking = false;
		bool stopped = false;
	};

	static Occurrence& Current(BreakPointCpu cpu)
	{
		static Occurrence ee, iop;
		return cpu == BREAKPOINT_EE ? ee : iop;
	}

	Dispatch::Dispatch(BreakPointCpu cpu, u32 pc)
		: m_cpu(cpu)
	{
		auto& current = Current(cpu);
		if (!current.stopped || current.pc != pc)
			current.id++;
		current.pc = pc;
		current.checking = true;
		current.stopped = false;
	}

	Dispatch::~Dispatch()
	{
		Current(m_cpu).checking = false;
	}

	void Redirect(BreakPointCpu cpu)
	{
		Current(cpu).stopped = false;
	}

	static constexpr size_t MAX_ROWS = 64;
	static constexpr size_t MAX_FIELDS = 8;
	static std::vector<Row> s_rows;
	static u32 s_dropped = 0;
	static std::optional<Row> s_trigger;

	struct Snapshot
	{
		u32 pc, word, va, address, size, registerSize;
		MemCheckCondition access;
		bool fault;
		std::array<u8, 16> before, after, registerBytes;
	};
	static Snapshot s_ee, s_iop;

	static Snapshot& Staged(BreakPointCpu cpu)
	{
		return cpu == BREAKPOINT_EE ? s_ee : s_iop;
	}

	bool UnskewedLockstep()
	{
		return !IopThread::LockstepSkewSetting() && !IopThread::g_thread.LockstepSkew();
	}

	bool SupportsChange(BreakPointCpu cpu)
	{
		if (!Serialized())
			return false;
		if (cpu == BREAKPOINT_EE)
		{
			if (!eeMem || !vtlb_private::vtlbdata.vmap || CHECK_CACHE || EmuConfig.Gamefixes.GoemonTlbHack)
				return false;
#ifdef ARCH_ARM64
			if (Cpu == &recCpu)
				return true;
#endif
#ifdef PCSX2_DEVBUILD
			return Cpu == &intCpu;
#endif
		}
		if (cpu == BREAKPOINT_IOP && iopMem)
		{
#ifdef ARCH_ARM64
			if (psxCpu == &psxRec)
				return true;
#endif
#ifdef PCSX2_DEVBUILD
			return psxCpu == &psxInt;
#endif
		}
		return false;
	}

	static bool Direct(BreakPointCpu cpu, const Snapshot& item)
	{
		if (!SupportsChange(cpu) || PineDebug::TranslateRam(cpu, item.va, item.size) != item.address)
			return false;
		if (cpu == BREAKPOINT_IOP && item.access == MEMCHECK_WRITE)
		{
			const u32 page = (item.va & 0x1fffffff) >> 16;
			if (!psxMemWLUT || (psxRegs.CP0.n.Status & 0x10000) ||
				psxMemWLUT[page] != reinterpret_cast<uptr>(iopMem->Main + (item.address & ~0xffffu)))
				return false;
		}
		const u32 op = item.word >> 26;
		// Left/right merges already carry the exact unaligned fragment.
		return op == 0x1a || op == 0x1b || op == 0x22 || op == 0x26 || op == 0x2a ||
			op == 0x2c || op == 0x2d || op == 0x2e || ((item.va | item.address) & (item.size - 1)) == 0;
	}

	void Stage(BreakPointCpu cpu, u32 pc, u32 word, u32 va, u32 address, u32 size, MemCheckCondition access)
	{
		auto& item = Staged(cpu);
		item = {};
		const u32 limit = cpu == BREAKPOINT_EE ? Ps2MemSize::ExposedRam : Ps2MemSize::ExposedIopRam;
		if (!size || size > item.before.size() || address > limit - size ||
			!CBreakPoints::HasPineChanges(cpu, address, size, access))
			return;
		item.pc = pc;
		item.word = word;
		item.va = va;
		item.address = address;
		item.size = size;
		item.access = access;
		item.fault = !Direct(cpu, item);
		if (!item.fault)
			std::memcpy(item.before.data(), (cpu == BREAKPOINT_EE ? eeMem->Main : iopMem->Main) + address, size);
	}

	// At retirement the destination of a load and the source of a store
	// are visible in the flushed GPR file. Compare just the transferred lanes.
	static bool Verify(BreakPointCpu cpu, Snapshot& item)
	{
		if (item.fault || !Direct(cpu, item))
			return false;
		const bool ee = cpu == BREAKPOINT_EE;
		std::memcpy(item.after.data(), (ee ? eeMem->Main : iopMem->Main) + item.address, item.size);
		const bool read = item.access == MEMCHECK_READ;
		if (read && item.before != item.after)
			return false;
		const u32 op = item.word >> 26;
		const u32 rt = (item.word >> 16) & 31;
		// Discarded reads and coprocessor transfers have no GPR value.
		if ((!rt && read) || (ee ? (op == 0x31 || op == 0x36 || op == 0x39 || op == 0x3e) :
			(op == 0x32 || op == 0x3a)))
			return true;
		item.registerSize = ee ? (item.size == 16 ? 16 : 8) : 4;
		if (ee)
			std::memcpy(item.registerBytes.data(), &cpuRegs.GPR.r[rt], item.registerSize);
		else
			std::memcpy(item.registerBytes.data(), &psxRegs.GPR.r[rt], item.registerSize);
		const u32 lane = (op == 0x22 || op == 0x2a) ? 4 - item.size :
			(op == 0x1a || op == 0x2c) ? 8 - item.size : 0;
		return lane + item.size <= item.registerSize &&
			!std::memcmp(item.registerBytes.data() + lane, item.after.data(), item.size);
	}

	void Cancel(BreakPointCpu cpu)
	{
		Staged(cpu).size = 0;
	}

	bool Pending(BreakPointCpu cpu)
	{
		return Staged(cpu).size != 0;
	}

	std::span<const Row> Rows()
	{
		return s_rows;
	}

	u32 Dropped()
	{
		return s_dropped;
	}

	const Row* Trigger()
	{
		return s_trigger ? &*s_trigger : nullptr;
	}

	bool Committed()
	{
		return s_trigger && s_trigger->committed;
	}

	bool PredicateFault()
	{
		return s_trigger && s_trigger->predicateFault;
	}

	void Reset()
	{
		Redirect(BREAKPOINT_EE);
		Redirect(BREAKPOINT_IOP);
		s_rows.clear();
		s_dropped = 0;
		s_trigger.reset();
		s_ee = s_iop = {};
	}

	static bool Printable(std::string_view text)
	{
		return text.size() <= 256 && std::all_of(text.begin(), text.end(), [](char c) { return c >= 32 && c <= 126; });
	}

	static bool CompileFormat(DebugInterface& cpu, std::string_view format, Program& program)
	{
		if (!Printable(format))
			return false;
		bool valid = true;
		std::string error;
		return ParseInstrumentationLogFormat(std::string(format), error, [](const std::string&) {},
			[&](const std::string& expression) {
				if (valid)
					valid = program.fields.size() < MAX_FIELDS &&
						static_cast<bool>(program.fields.emplace_back(PineDebug::CompilePoint(cpu, expression)));
			}) && valid;
	}

	bool ValidFormat(DebugInterface& cpu, std::string_view format)
	{
		Program program;
		return CompileFormat(cpu, format, program);
	}

	static void Count(u32& count)
	{
		if (count != UINT32_MAX)
			count++;
	}

	// Poll the live point, even when the probe was emitted from an older snapshot.
	// A continuing point expires here without resetting the executing recompiler.
	// A stopping point stays enabled until the pause hook has recorded its owner.
	template <typename Point>
	static bool Hit(Point& point, u32 start, u32 end, u32 pc, u32 address, u32 size, MemCheckCondition access,
		u32 va, const Snapshot* snapshot = nullptr)
	{
		if (point.maxHits && point.hitsSinceEnabled >= point.maxHits)
			return false;
		auto& cpu = DebugInterface::get(point.cpu);
		const auto& program = point.cond.program;
		auto& current = Current(point.cpu);
		// Each installed policy owns a distinct program. Replacing a point
		// therefore cannot inherit a previous policy's resume suppression.
		if (!snapshot && current.checking && program)
		{
			if (program->last_dispatch == current.id)
				return false;
			program->last_dispatch = current.id;
		}
		const PineDebug::PointAccess operand{va, access == MEMCHECK_READ, access == MEMCHECK_WRITE};
		std::optional<u64> match;
		const bool uncertain = snapshot && snapshot->fault;
		if (program && !uncertain)
			match = program->predicate ? program->predicate(cpu, pc, operand) : std::optional<u64>(1);
		if (match && !*match)
			return false;

		bool fault = !match;
		std::array<std::optional<u64>, MAX_FIELDS> operands;
		u32 floating = 0;
		size_t count = 0;
		if (match)
		{
			Count(point.hitsSinceEnabled);
			Count(point.totalHits);
			if (point.instrumentationEnabled)
			{
				for (const auto& field : program->fields)
				{
					bool is_float = false;
					auto& value = operands[count];
					value = field.run(cpu, pc, operand, is_float);
					if (is_float)
						floating |= 1u << count;
					++count;
					fault |= !value.has_value();
				}
			}
		}

		const bool stop = fault || !point.continueOnHit;
		const bool log = fault || point.instrumentationEnabled;
		const bool keep = log && s_rows.size() < MAX_ROWS;
		if (log && !keep)
			Count(s_dropped);
		if (stop || keep)
		{
			const u64 cycle = point.cpu == BREAKPOINT_EE ? cpuRegs.cycle : psxRegs.cycle;
			Row row{keep ? static_cast<u32>(s_rows.size() + 1) : 0, start, end, pc, address, size, point.totalHits,
				cycle, point.cpu, access, fault && !uncertain, point.logFormat, {}};
			row.va = va;
			row.values.assign(operands.begin(), operands.begin() + count);
			row.floating = floating;
			if (snapshot)
			{
				if constexpr (std::is_same_v<Point, MemCheck>)
					row.change = point.pineChange;
				row.accessFault = uncertain;
				row.committed = !uncertain;
				row.word = snapshot->word;
				row.successor = point.cpu == BREAKPOINT_EE ? cpuRegs.pc : psxRegs.pc;
				if (!uncertain)
				{
					row.before = snapshot->before;
					row.after = snapshot->after;
					row.registerSize = snapshot->registerSize;
					row.registerBytes = snapshot->registerBytes;
				}
			}
			if (keep)
				s_rows.push_back(row);
			if (stop)
			{
				if (!snapshot && current.checking)
					current.stopped = true;
				s_trigger = std::move(row);
				return true;
			}
		}
		if (point.maxHits && point.hitsSinceEnabled >= point.maxHits)
		{
			if constexpr (std::is_same_v<Point, BreakPoint>)
				point.enabled = false;
			else
				point.result = MEMCHECK_IGNORE;
		}
		return false;
	}
} // namespace PinePoint
#endif

// Example of evaluated strings:
// format: "hit at PC={pc} ra={ra} a0={a0} a1={a1} v0={v0} sp={sp} mem=[{sp}]={{[{sp}]}} lit={{braces}}"
// out: "hit at PC=0x438AB4 ra=0x438AAC a0=0x0 a1=0x0 v0=0x0 sp=0x1FFFA70 mem=[0x1FFFA70]={[0x1FFFA70]} lit={braces}"
std::string EvaluateInstrumentationLogFormat(DebugInterface& debug, const std::string& format)
{
	std::string out;
	std::string error;
	ParseInstrumentationLogFormat(
		format,
		error,
		[&out](const std::string& literal) { out += literal; },
		[&out, &debug](const std::string& expression) {
			PostfixExpression expr;
			std::string err;
			u64 value;
			if (debug.initExpression(expression.c_str(), expr, err) && debug.parseExpression(expr, value, err))
			{
				char buffer[32];
				std::snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(value));
				out += buffer;
			}
			else
			{
				out += "<err>";
			}
		});
	return out;
}

bool ValidateInstrumentationLogFormat(DebugInterface& debug, const std::string& format, std::string& error)
{
	bool areExpressionsValid = true;
	const bool areBracketsBalanced = ParseInstrumentationLogFormat(
		format,
		error,
		[](const std::string&) {},
		[&areExpressionsValid, &error, &debug](const std::string& expression) {
			if (!areExpressionsValid)
				return;
			PostfixExpression expr;
			u64 value;
			if (!debug.initExpression(expression.c_str(), expr, error) ||
				!debug.parseExpression(expr, value, error))
				areExpressionsValid = false;
		});
	return areBracketsBalanced && areExpressionsValid;
}

// Logs an instrumentation message to the console for the breakpoint/memcheck that was just hit.
static void LogInstrumentation(BreakPointCpu cpu, const std::string& logFormat)
{
	if (logFormat.empty())
		return;

	DebugInterface& debug = (cpu == BREAKPOINT_IOP) ? static_cast<DebugInterface&>(r3000Debug)
													: static_cast<DebugInterface&>(r5900Debug);
	const ConsoleColors color = (cpu == BREAKPOINT_IOP) ? Color_Yellow : Color_Cyan;
	Console.WriteLn(color, "%s", EvaluateInstrumentationLogFormat(debug, logFormat).c_str());
}

std::string GetMemCheckDefaultLogFormat(BreakPointCpu cpu)
{
	const u32 pc = (cpu == BREAKPOINT_IOP) ? psxRegs.pc : cpuRegs.pc;

	// We need to handle the branch delay slot!!! When the memory access happens in a branch
	// delay slot, PC points at the branch but the actual load/store is one instruction later.
	// To handle that, we can check the return of isMemCheckNeeded and handle pc appropriately.
	const int needed = (cpu == BREAKPOINT_IOP) ? psxIsMemcheckNeeded(pc) : isMemcheckNeeded(pc);
	const bool inDelaySlot = (needed == 2);
	const u32 accessPc = inDelaySlot ? pc + 4 : pc;
	const u32 op = (cpu == BREAKPOINT_IOP) ? iopMemRead32(accessPc) : memRead32(accessPc);

	// The R5900 opcode table is used for both CPUs... confusing, I know!
	const char* const pcExpr = inDelaySlot ? "{pc + 4}" : "{pc}";
	const std::string defaultLogFormat = (R5900::GetInstruction(op).flags & IS_STORE)
		? std::string("Hit write breakpoint @ ") + pcExpr
		: std::string("Hit read breakpoint @ ") + pcExpr;
	return defaultLogFormat;
}

MemCheck::MemCheck()
	: start(0)
	, end(0)
	, hasCond(false)
	, memCond(MEMCHECK_READWRITE)
	, result(MEMCHECK_BOTH)
	, cpu(BREAKPOINT_EE)
	, maxHits(0)
	, hitsSinceEnabled(0)
	, totalHits(0)
	, instrumentationEnabled(false)
	, continueOnHit(false)
	, lastPC(0)
	, lastAddr(0)
	, lastSize(0)
{
}

void MemCheck::Log(u32 addr, bool write, int size, u32 pc)
{
}

void MemCheck::Action(u32 addr, bool write, int size, u32 pc)
{
	int mask = write ? MEMCHECK_WRITE : MEMCHECK_READ;
	if (memCond & mask)
	{
		++totalHits;

		Log(addr, write, size, pc);
		if (result & MEMCHECK_BREAK)
		{
			//	Core_EnableStepping(true);
			//	host->SetDebugMode(true);
		}
	}
}

void MemCheck::JitBefore(u32 addr, bool write, int size, u32 pc)
{
	int mask = MEMCHECK_WRITE | MEMCHECK_WRITE_ONCHANGE;
	if (write && (memCond & mask) == mask)
	{
		lastAddr = addr;
		lastPC = pc;
		lastSize = size;

		// We have to break to find out if it changed.
		//Core_EnableStepping(true);
	}
	else
	{
		lastAddr = 0;
		Action(addr, write, size, pc);
	}
}

void MemCheck::JitCleanup()
{
	if (lastAddr == 0 || lastPC == 0)
		return;
	/*
	// Here's the tricky part: would this have changed memory?
	// Note that it did not actually get written.
	bool changed = MIPSAnalyst::OpWouldChangeMemory(lastPC, lastAddr);
	if (changed)
	{
		++numHits;
		Log(lastAddr, true, lastSize, lastPC);
	}

	// Resume if it should not have gone to stepping, or if it did not change.
	if ((!(result & MEMCHECK_BREAK) || !changed) && coreState == CORE_STEPPING)
	{
		CBreakPoints::SetSkipFirst(lastPC);
		Core_EnableStepping(false);
	}
	else
		host->SetDebugMode(true);*/
}

size_t CBreakPoints::FindBreakpoint(BreakPointCpu cpu, u32 addr, bool matchTemp, bool temp)
{
	if (cpu == BREAKPOINT_EE)
		addr = standardizeBreakpointAddress(addr);

	for (size_t i = 0; i < breakPoints_.size(); ++i)
	{
		u32 cmp = cpu == BREAKPOINT_EE ? standardizeBreakpointAddress(breakPoints_[i].addr) : breakPoints_[i].addr;
		if (cpu == breakPoints_[i].cpu && cmp == addr && (!matchTemp || breakPoints_[i].temporary == temp))
			return i;
	}

	return INVALID_BREAKPOINT;
}

size_t CBreakPoints::FindMemCheck(BreakPointCpu cpu, u32 start, u32 end)
{
	if (cpu == BREAKPOINT_EE)
	{
		start = standardizeBreakpointAddress(start);
		end = standardizeBreakpointAddress(end);
	}

	for (size_t i = 0; i < memChecks_.size(); ++i)
	{
		u32 cmpStart = cpu == BREAKPOINT_EE ? standardizeBreakpointAddress(memChecks_[i].start) : memChecks_[i].start;
		u32 cmpEnd = cpu == BREAKPOINT_EE ? standardizeBreakpointAddress(memChecks_[i].end) : memChecks_[i].end;
		if (memChecks_[i].cpu == cpu && cmpStart == start && cmpEnd == end)
			return i;
	}

	return INVALID_MEMCHECK;
}

bool CBreakPoints::IsAddressBreakPoint(BreakPointCpu cpu, u32 addr)
{
	size_t bp = FindBreakpoint(cpu, addr);
	if (bp != INVALID_BREAKPOINT && breakPoints_[bp].enabled)
		return true;
	// Check again for overlapping temp breakpoint
	bp = FindBreakpoint(cpu, addr, true, true);
	return bp != INVALID_BREAKPOINT && breakPoints_[bp].enabled;
}

bool CBreakPoints::IsAddressBreakPoint(BreakPointCpu cpu, u32 addr, bool* enabled)
{
	const size_t bp = FindBreakpoint(cpu, addr);
	if (bp == INVALID_BREAKPOINT)
		return false;
	if (enabled != NULL)
		*enabled = breakPoints_[bp].enabled;
	return true;
}

#ifdef ENABLE_PINE_DEBUGGER
bool CBreakPoints::IsPineBreakpoint(BreakPointCpu cpu, u32 addr)
{
	const size_t bp = FindBreakpoint(cpu, addr);
	return bp != INVALID_BREAKPOINT && breakPoints_[bp].pine && breakPoints_[bp].enabled;
}
#endif

bool CBreakPoints::IsTempBreakPoint(BreakPointCpu cpu, u32 addr)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, true);
	return bp != INVALID_BREAKPOINT;
}

bool CBreakPoints::IsSteppingBreakPoint(BreakPointCpu cpu, u32 addr)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, true);
	return bp != INVALID_BREAKPOINT && breakPoints_[bp].stepping;
}

void CBreakPoints::AddBreakPoint(BreakPointCpu cpu, u32 addr, bool temp, bool enabled, bool stepping)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, temp);
	if (bp == INVALID_BREAKPOINT)
	{
		BreakPoint pt;
		pt.enabled = enabled;
		pt.temporary = temp;
		pt.stepping = stepping;
		pt.addr = addr;
		pt.cpu = cpu;

		breakPoints_.push_back(pt);
		Update(cpu, addr);
	}
	else if (!breakPoints_[bp].enabled)
	{
		breakPoints_[bp].enabled = true;
		breakPoints_[bp].hasCond = false;
		Update(cpu, addr);
	}
}

void CBreakPoints::RemoveBreakPoint(BreakPointCpu cpu, u32 addr)
{
	size_t bp = FindBreakpoint(cpu, addr);
	if (bp != INVALID_BREAKPOINT)
	{
		breakPoints_.erase(breakPoints_.begin() + bp);

		// Check again, there might've been an overlapping temp breakpoint.
		bp = FindBreakpoint(cpu, addr);
		if (bp != INVALID_BREAKPOINT)
			breakPoints_.erase(breakPoints_.begin() + bp);

		Update(cpu, addr);
	}
}

void CBreakPoints::ChangeBreakPoint(BreakPointCpu cpu, u32 addr, bool status)
{
	const size_t bp = FindBreakpoint(cpu, addr);
	if (bp != INVALID_BREAKPOINT)
	{
		breakPoints_[bp].enabled = status;
		breakPoints_[bp].hitsSinceEnabled = 0;
		Update(cpu, addr);
	}
}

void CBreakPoints::ClearAllBreakPoints()
{
	if (!breakPoints_.empty())
	{
		breakPoints_.clear();
		Update();
	}
}

void CBreakPoints::ClearTemporaryBreakPoints()
{
	if (breakPoints_.empty())
		return;

	for (int i = (int)breakPoints_.size() - 1; i >= 0; --i)
	{
		if (breakPoints_[i].temporary)
		{
			Update(breakPoints_[i].cpu, breakPoints_[i].addr);
			breakPoints_.erase(breakPoints_.begin() + i);
		}
	}
}

void CBreakPoints::ChangeBreakPointAddCond(BreakPointCpu cpu, u32 addr, const BreakPointCond& cond)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, false);
	if (bp != INVALID_BREAKPOINT)
	{
		breakPoints_[bp].hasCond = true;
		breakPoints_[bp].cond = cond;
		Update();
	}
}

void CBreakPoints::ChangeBreakPointRemoveCond(BreakPointCpu cpu, u32 addr)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, false);
	if (bp != INVALID_BREAKPOINT)
	{
		breakPoints_[bp].hasCond = false;
		Update();
	}
}

BreakPointCond* CBreakPoints::GetBreakPointCondition(BreakPointCpu cpu, u32 addr)
{
	size_t bp = FindBreakpoint(cpu, addr, true, true);
	if (bp != INVALID_BREAKPOINT)
		return breakPoints_[bp].hasCond ? &breakPoints_[bp].cond : nullptr;

	bp = FindBreakpoint(cpu, addr, true, false);
	if (bp != INVALID_BREAKPOINT && breakPoints_[bp].hasCond)
		return &breakPoints_[bp].cond;
	return NULL;
}

void CBreakPoints::ChangeBreakPointDescription(BreakPointCpu cpu, u32 addr, const std::string& description)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, false);
	if (bp != INVALID_BREAKPOINT)
	{
		breakPoints_[bp].description = description;
		Update();
	}
}

void CBreakPoints::ChangeBreakPointMaxHits(BreakPointCpu cpu, u32 addr, u32 maxHits)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, false);
	if (bp != INVALID_BREAKPOINT)
	{
		breakPoints_[bp].maxHits = maxHits;
		Update();
	}
}

void CBreakPoints::ChangeBreakPointTotalHits(BreakPointCpu cpu, u32 addr, u32 totalHits)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, false);
	if (bp != INVALID_BREAKPOINT)
	{
		breakPoints_[bp].totalHits = totalHits;
		Update();
	}
}

void CBreakPoints::ChangeBreakPointInstrumentation(BreakPointCpu cpu, u32 addr, bool enabled, const std::string& logFormat, bool continueOnHit)
{
	const size_t bp = FindBreakpoint(cpu, addr, true, false);
	if (bp != INVALID_BREAKPOINT)
	{
		breakPoints_[bp].instrumentationEnabled = enabled;
		breakPoints_[bp].logFormat = logFormat;
		breakPoints_[bp].continueOnHit = continueOnHit;
		Update();
	}
}

bool CBreakPoints::HandleBreakpointHit(BreakPointCpu cpu, u32 addr)
{

	const size_t temp = FindBreakpoint(cpu, addr, true, true);
	const size_t index = temp != INVALID_BREAKPOINT && breakPoints_[temp].enabled ?
		temp : FindBreakpoint(cpu, addr, true, false);
	if (index == INVALID_BREAKPOINT || !breakPoints_[index].enabled)
		return false;

	BreakPoint& breakpoint = breakPoints_[index];
#ifdef ENABLE_PINE_DEBUGGER
	if (breakpoint.pine)
		return PinePoint::Hit(breakpoint, breakpoint.addr, 0, addr, addr, 0, MEMCHECK_INVALID, addr);
#endif
	if (breakpoint.temporary)
		return true;
	breakpoint.hitsSinceEnabled++;
	breakpoint.totalHits++;

	const bool instrumentationEnabled = breakpoint.instrumentationEnabled;
	const std::string logFormat = breakpoint.logFormat.empty()
		? "Hit execute breakpoint @ {pc}"
		: breakpoint.logFormat;
	const bool continueOnHit = breakpoint.continueOnHit;

	if (instrumentationEnabled)
		LogInstrumentation(cpu, logFormat);

	if (breakpoint.maxHits > 0 && breakpoint.hitsSinceEnabled >= breakpoint.maxHits)
	{
		ChangeBreakPoint(cpu, addr, false);
	}

	if (instrumentationEnabled && continueOnHit)
		return false;

	return true;
}

bool CBreakPoints::HandleMemCheckHit(BreakPointCpu cpu, u32 start, u32 end, u32 pc, u32 address,
	u32 size, MemCheckCondition access, u32 va)
{
	const size_t memCheckIndex = FindMemCheck(cpu, start, end);
	if (memCheckIndex == INVALID_MEMCHECK)
		return false;

	MemCheck& memCheck = memChecks_[memCheckIndex];
#ifdef ENABLE_PINE_DEBUGGER
	if (memCheck.pine)
	{
		if (memCheck.pineChange || memCheck.pineAfterAccess || !(memCheck.result & MEMCHECK_BREAK) ||
			(access != MEMCHECK_INVALID && !(access & memCheck.memCond)))
			return false;
		return PinePoint::Hit(memCheck, start, end, pc, address, size, access, va);
	}
#endif
	memCheck.hitsSinceEnabled++;
	memCheck.totalHits++;

	const bool instrumentationEnabled = memCheck.instrumentationEnabled;
	const bool continueOnHit = memCheck.continueOnHit;
	if (instrumentationEnabled)
		LogInstrumentation(cpu, memCheck.logFormat.empty() ? GetMemCheckDefaultLogFormat(cpu) : memCheck.logFormat);

	if (memCheck.maxHits > 0 && memCheck.hitsSinceEnabled >= memCheck.maxHits)
	{
		ChangeMemCheck(cpu, start, end, memCheck.memCond, MemCheckResult(memCheck.result & ~MEMCHECK_BREAK));
	}

	if (instrumentationEnabled && continueOnHit)
		return false;

	return true;
}

#ifdef ENABLE_PINE_DEBUGGER
bool CBreakPoints::HasPineChanges(BreakPointCpu cpu, u32 address, u32 size, MemCheckCondition access)
{
	return std::any_of(memChecks_.begin(), memChecks_.end(), [=](const MemCheck& check) {
		return check.cpu == cpu && (check.pineChange || check.pineAfterAccess) && (check.memCond & access) &&
			(check.result & MEMCHECK_BREAK) &&
			(!size || (address < check.end && check.start < address + size));
	});
}

bool CBreakPoints::CommitPineChanges(BreakPointCpu cpu)
{
	auto& staged = PinePoint::Staged(cpu);
	if (!staged.size)
		return false;

	auto item = staged;
	staged.size = 0;
	item.fault = !PinePoint::Verify(cpu, item);
	const u32 address = item.address;
	const u32 size = item.size;
	std::optional<PinePoint::Row> stop;
	for (auto& check : memChecks_)
	{
		if (check.cpu != cpu || (!check.pineChange && !check.pineAfterAccess) ||
			!(check.memCond & item.access) || !(check.result & MEMCHECK_BREAK))
			continue;
		const u32 first = std::max(address, check.start);
		const u32 end = std::min(address + size, check.end);
		if (first >= end || (check.pineChange && (item.fault || !std::memcmp(item.before.data() + (first - address),
				item.after.data() + (first - address), end - first))))
			continue;
		if (PinePoint::Hit(check, check.start, check.end, item.pc, address, size, item.access, item.va, &item) &&
			(!stop || PinePoint::PredicateFault()))
			stop = std::move(PinePoint::s_trigger);
	}
	if (!stop)
		return false;

	PinePoint::s_trigger = std::move(stop);
	SetBreakpointTriggered(true, cpu, true, item.access, address);
	return true;
}
#endif

void CBreakPoints::AddMemCheck(BreakPointCpu cpu, u32 start, u32 end, MemCheckCondition cond, MemCheckResult result)
{
	// This will ruin any pending memchecks.
	cleanupMemChecks_.clear();

	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc == INVALID_MEMCHECK)
	{
		MemCheck check;
		check.start = start;
		check.end = end;
		check.memCond = cond;
		check.result = result;
		check.cpu = cpu;

		memChecks_.push_back(check);
		Update(cpu);
	}
	else
	{
		memChecks_[mc].memCond = (MemCheckCondition)(memChecks_[mc].memCond | cond);
		memChecks_[mc].result = (MemCheckResult)(memChecks_[mc].result | result);
		Update(cpu);
	}
}

void CBreakPoints::RemoveMemCheck(BreakPointCpu cpu, u32 start, u32 end)
{
	// This will ruin any pending memchecks.
	cleanupMemChecks_.clear();

	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc != INVALID_MEMCHECK)
	{
		memChecks_.erase(memChecks_.begin() + mc);
		Update(cpu);
	}
}

void CBreakPoints::ChangeMemCheck(BreakPointCpu cpu, u32 start, u32 end, MemCheckCondition cond, MemCheckResult result)
{
	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc != INVALID_MEMCHECK)
	{
		memChecks_[mc].memCond = cond;
		memChecks_[mc].result = result;
		memChecks_[mc].hitsSinceEnabled = 0;
		Update(cpu);
	}
}

void CBreakPoints::ChangeMemCheckRemoveCond(BreakPointCpu cpu, u32 start, u32 end)
{
	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc != INVALID_MEMCHECK)
	{
		memChecks_[mc].hasCond = false;
		Update(cpu);
	}
}

void CBreakPoints::ChangeMemCheckAddCond(BreakPointCpu cpu, u32 start, u32 end, const BreakPointCond& cond)
{
	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc != INVALID_MEMCHECK)
	{
		memChecks_[mc].hasCond = true;
		memChecks_[mc].cond = cond;
		Update(cpu);
	}
}

void CBreakPoints::ChangeMemCheckDescription(BreakPointCpu cpu, u32 start, u32 end, const std::string& description)
{
	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc != INVALID_MEMCHECK)
	{
		memChecks_[mc].description = description;
		Update(cpu);
	}
}

void CBreakPoints::ChangeMemCheckMaxHits(BreakPointCpu cpu, u32 start, u32 end, u32 maxHits)
{
	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc != INVALID_MEMCHECK)
	{
		memChecks_[mc].maxHits = maxHits;
		Update(cpu);
	}
}

void CBreakPoints::ChangeMemCheckTotalHits(BreakPointCpu cpu, u32 start, u32 end, u32 totalHits)
{
	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc != INVALID_MEMCHECK)
	{
		memChecks_[mc].totalHits = totalHits;
		Update(cpu);
	}
}

void CBreakPoints::ChangeMemCheckInstrumentation(BreakPointCpu cpu, u32 start, u32 end, bool enabled, const std::string& logFormat, bool continueOnHit)
{
	const size_t mc = FindMemCheck(cpu, start, end);
	if (mc != INVALID_MEMCHECK)
	{
		memChecks_[mc].instrumentationEnabled = enabled;
		memChecks_[mc].logFormat = logFormat;
		memChecks_[mc].continueOnHit = continueOnHit;
		Update(cpu);
	}
}

void CBreakPoints::ClearAllMemChecks()
{
	// This will ruin any pending memchecks.
	cleanupMemChecks_.clear();

	if (!memChecks_.empty())
	{
		memChecks_.clear();
		Update();
	}
}

#ifdef ENABLE_PINE_DEBUGGER
bool CBreakPoints::ArmPinePoints(BreakPointCpu cpu, std::span<const PinePoint::Definition> points)
{
	if (points.empty() || points.size() > 16 || !breakPoints_.empty() || !memChecks_.empty())
		return false;

	// Only the CPU owner reaches here, with both processors stopped. Build
	// in private lists so a late predicate or format error changes nothing.
	std::vector<BreakPoint> breaks;
	std::vector<MemCheck> checks;
	u32 remaining = 256 * 1024;
	const u32 capacity = cpu == BREAKPOINT_EE ? Ps2MemSize::ExposedRam : Ps2MemSize::ExposedIopRam;
	for (const auto& point : points)
	{
		const u32 size = point.end ? point.end - point.start : 4;
		if (!size || size > std::min(remaining, 65536u) || point.start >= capacity || size > capacity - point.start ||
			(!point.end && point.access != MEMCHECK_INVALID) || (point.options.resume && !point.options.log))
			return false;
		remaining -= size;
		// Profile coordinates are physical offsets. Reject overlaps across
		// instruction and data points as well as within either list.
		const u32 end = point.start + size;
		for (const auto& bp : breaks)
			if (bp.addr < end && point.start < bp.addr + 4)
				return false;
		for (const auto& check : checks)
			if (check.start < end && point.start < check.end)
				return false;
		if (!BuildPinePoint(cpu, point, nullptr, breaks, checks))
			return false;
	}
	PinePoint::Cancel(cpu);
	cleanupMemChecks_.clear();
	breakPoints_.swap(breaks);
	memChecks_.swap(checks);
	return true;
}

bool CBreakPoints::AddPinePoint(BreakPointCpu cpu, u32 start, u32 end, MemCheckCondition access, bool temporary,
	std::string_view condition, u32 max_hits, const PinePoint::Options& options, const PinePoint::Target* replace)
{
	const PinePoint::Definition point{start, end, access, temporary, condition, max_hits, options};
	if (!BuildPinePoint(cpu, point, replace, breakPoints_, memChecks_))
		return false;
	if (end)
	{
		// A new policy cannot claim an access staged under the previous one.
		PinePoint::Cancel(cpu);
		cleanupMemChecks_.clear();
	}
	return true;
}

bool CBreakPoints::BuildPinePoint(BreakPointCpu cpu, const PinePoint::Definition& definition, const PinePoint::Target* replace,
	std::vector<BreakPoint>& breaks, std::vector<MemCheck>& checks)
{
	const auto& [start, end, access, temporary, condition, max_hits, options] = definition;
	if ((cpu != BREAKPOINT_EE && cpu != BREAKPOINT_IOP) || (!end && (start & 3)) ||
		(temporary && (end || max_hits || options.resume)) || (replace && bool(end) != bool(replace->end)) ||
		(options.change && (!end || access != MEMCHECK_WRITE || !PinePoint::SupportsChange(cpu))) ||
		(options.afterAccess && (!end || options.change || !PinePoint::SupportsChange(cpu))) ||
		!PinePoint::Printable(options.description) || (!options.log && !options.format.empty()))
		return false;

	auto& debug = DebugInterface::get(cpu);
	auto program = std::make_shared<PinePoint::Program>();
	if (!condition.empty())
	{
		program->predicate = PineDebug::CompilePoint(debug, condition);
		if (!program->predicate)
			return false;
	}
	if (options.log && !PinePoint::CompileFormat(debug, options.format, *program))
		return false;

	// Prepare the complete revision off-list. Keep totals on policy edits, reset
	// the active count on rearm and discard both counts when retargeting.
	auto configure = [&](auto& point, const auto* old, bool was_enabled) {
		point.pine = true;
		point.cpu = cpu;
		point.maxHits = max_hits;
		point.hasCond = !condition.empty();
		point.cond.debug = &debug;
		point.cond.expressionString = condition;
		point.cond.pine = true;
		point.cond.program = program;
		point.description = options.description;
		point.instrumentationEnabled = options.log;
		point.logFormat = options.format;
		point.continueOnHit = options.resume;
		if (old)
		{
			point.totalHits = old->totalHits;
			if (was_enabled || !options.enabled)
				point.hitsSinceEnabled = old->hitsSinceEnabled;
		}
		return options.enabled && (!max_hits || point.hitsSinceEnabled < max_hits);
	};

	auto canonical = [cpu](u32 address) {
		return cpu == BREAKPOINT_EE ? standardizeBreakpointAddress(address) : address;
	};

	if (end)
	{
		if (end <= start || end > (cpu == BREAKPOINT_EE ? Ps2MemSize::ExposedRam : Ps2MemSize::ExposedIopRam) ||
			(access != MEMCHECK_READ && access != MEMCHECK_WRITE && access != MEMCHECK_READWRITE))
			return false;
		MemCheck* old = nullptr;
		if (replace)
		{
			const size_t index = FindMemCheck(cpu, replace->start, replace->end);
			if (index == INVALID_MEMCHECK || !checks[index].pine || replace->temporary)
				return false;
			old = &checks[index];
		}
		for (const auto& check : checks)
		{
			if (&check != old && check.cpu == cpu && start < canonical(check.end) && canonical(check.start) < end)
				return false;
		}
		MemCheck check;
		check.start = start;
		check.end = end;
		check.memCond = access;
		check.pineChange = options.change;
		check.pineAfterAccess = options.afterAccess;
		const bool same = old && start == old->start && end == old->end && access == old->memCond;
		check.result = configure(check, same ? old : nullptr, old && (old->result & MEMCHECK_BREAK)) ?
			MEMCHECK_BREAK : MEMCHECK_IGNORE;
		if (old)
			*old = std::move(check);
		else
			checks.push_back(std::move(check));
	}
	else
	{
		BreakPoint* old = nullptr;
		if (replace)
		{
			const size_t index = FindBreakpoint(cpu, replace->start, true, replace->temporary);
			if (index == INVALID_BREAKPOINT || !breaks[index].pine)
				return false;
			old = &breaks[index];
		}
		for (const auto& point : breaks)
		{
			if (&point != old && point.cpu == cpu && canonical(start) == canonical(point.addr))
				return false;
		}
		BreakPoint point;
		point.addr = start;
		point.temporary = temporary;
		point.stepping = temporary;
		point.enabled = configure(point, old && start == old->addr ? old : nullptr, old && old->enabled);
		if (old)
			*old = std::move(point);
		else
			breaks.push_back(std::move(point));
	}
	return true;
}

// Wait until the pause hook has recorded the owner of the final hit.
// Update() would reset the executing CPU from inside its trap callback.
void CBreakPoints::DisableExpiredPinePoints()
{
	for (BreakPoint& point : breakPoints_)
	{
		if (point.pine && point.maxHits && point.hitsSinceEnabled >= point.maxHits)
			point.enabled = false;
	}
	for (MemCheck& check : memChecks_)
	{
		if (check.pine && check.maxHits && check.hitsSinceEnabled >= check.maxHits)
			check.result = MEMCHECK_IGNORE;
	}
}

void CBreakPoints::RemovePinePoint(BreakPointCpu cpu, u32 start, u32 end, bool temporary)
{
	PinePoint::Cancel(cpu);
	if (end)
	{
		const size_t index = FindMemCheck(cpu, start, end);
		if (index != INVALID_MEMCHECK && memChecks_[index].pine)
		{
			cleanupMemChecks_.clear();
			memChecks_.erase(memChecks_.begin() + index);
		}
	}
	else
	{
		const size_t index = FindBreakpoint(cpu, start, true, temporary);
		if (index != INVALID_BREAKPOINT && breakPoints_[index].pine)
			breakPoints_.erase(breakPoints_.begin() + index);
	}
}
#endif

void CBreakPoints::SetSkipFirst(BreakPointCpu cpu, u32 pc)
{
	if (cpu == BREAKPOINT_EE)
	{
		breakSkipFirstAtEE_ = standardizeBreakpointAddress(pc);
		pendingClearSkipFirstAtEE_ = false;
	}
	else if (cpu == BREAKPOINT_IOP)
	{
		breakSkipFirstAtIop_ = pc;
		pendingClearSkipFirstAtIop_ = false;
	}
}

u32 CBreakPoints::CheckSkipFirst(BreakPointCpu cpu, u32 cmpPc)
{
	if (cpu == BREAKPOINT_EE && breakSkipFirstAtEE_ == standardizeBreakpointAddress(cmpPc))
		return breakSkipFirstAtEE_;
	else if (cpu == BREAKPOINT_IOP && breakSkipFirstAtIop_ == cmpPc)
		return breakSkipFirstAtIop_;
	return 0;
}

void CBreakPoints::ClearSkipFirst(BreakPointCpu cpu)
{
	if((cpu & BREAKPOINT_EE) != 0)
		pendingClearSkipFirstAtEE_ = true;
	if ((cpu & BREAKPOINT_IOP) != 0)
		pendingClearSkipFirstAtIop_ = true;
	
	if(cpu == BREAKPOINT_IOP_AND_EE)
		CommitClearSkipFirst(BREAKPOINT_IOP_AND_EE);
}

void CBreakPoints::CommitClearSkipFirst(BreakPointCpu cpu)
{
	if((cpu & BREAKPOINT_EE) != 0 && pendingClearSkipFirstAtEE_)
	{
		pendingClearSkipFirstAtEE_ = false;
		breakSkipFirstAtEE_ = 0;
	}
	if ((cpu & BREAKPOINT_IOP) != 0 && pendingClearSkipFirstAtIop_)
	{
		pendingClearSkipFirstAtIop_ = false;
		breakSkipFirstAtIop_ = 0;
	}
}

const std::vector<MemCheck> CBreakPoints::GetMemCheckRanges()
{
	std::vector<MemCheck> ranges = memChecks_;
	for (auto it = memChecks_.begin(), end = memChecks_.end(); it != end; ++it)
	{
		MemCheck check = *it;
		// Toggle the cached part of the address.
		check.start ^= 0x40000000;
		if (check.end != 0)
			check.end ^= 0x40000000;
		ranges.push_back(check);
	}

	return ranges;
}

const std::vector<MemCheck> CBreakPoints::GetMemChecks(BreakPointCpu cpu)
{
	std::vector<MemCheck> memChecks;
	std::copy_if(memChecks_.begin(), memChecks_.end(), std::back_inserter(memChecks), [cpu](MemCheck& mc) { return mc.cpu == cpu; });
	return memChecks;
}

const std::vector<BreakPoint> CBreakPoints::GetBreakpoints(BreakPointCpu cpu, bool includeTemp)
{
	std::vector<BreakPoint> breakPoints;
	std::copy_if(breakPoints_.begin(), breakPoints_.end(), std::back_inserter(breakPoints),
		[cpu, includeTemp](const BreakPoint& point) {
			return (cpu & point.cpu) && (includeTemp || !point.temporary);
		});
	return breakPoints;
}

void CBreakPoints::Update(BreakPointCpu cpu, u32 addr)
{
	bool resume = false;
	if (!r5900Debug.isCpuPaused())
	{
		corePaused = true; // This will be set to false in whatever handles the VM pause event
		r5900Debug.pauseCpu();
		resume = true;
	}

	if (cpu & BREAKPOINT_EE)
	{
		Cpu->Reset();
	}

	if (cpu & BREAKPOINT_IOP)
	{
		psxCpu->Reset();
	}

	if (resume)
		r5900Debug.resumeCpu();
}
