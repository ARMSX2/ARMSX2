// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <algorithm>
#include <iterator>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "DebugInterface.h"
#include "common/Pcsx2Types.h"

#ifdef ENABLE_PINE_DEBUGGER
namespace PinePoint
{
	struct Program;

	struct Options
	{
		bool enabled = true;
		bool log = false;
		bool resume = false;
		std::string_view description;
		std::string_view format;
		bool change = false;
		bool afterAccess = false;
	};

	struct Target
	{
		u32 start, end;
		bool temporary;
	};
} // namespace PinePoint
#endif

struct BreakPointCond
{
	DebugInterface* debug = nullptr;
	PostfixExpression expression;
	std::string expressionString;
#ifdef ENABLE_PINE_DEBUGGER
	bool pine = false;
	std::shared_ptr<const PinePoint::Program> program;
#else
	static constexpr bool pine = false;
#endif

	u32 Evaluate() const;
};

struct BreakPoint
{
	u32 addr = 0;
	bool enabled = false;
	bool temporary = false;
#ifdef ENABLE_PINE_DEBUGGER
	bool pine = false;
#else
	static constexpr bool pine = false;
#endif
	bool stepping = false;

	bool hasCond = false;
	BreakPointCond cond;
	BreakPointCpu cpu;

	u32 maxHits = 0;
	u32 hitsSinceEnabled = 0;
	u32 totalHits = 0;

	bool instrumentationEnabled = false;
	std::string logFormat;
	bool continueOnHit = false;

	std::string description;

	bool operator==(const BreakPoint& other) const
	{
		return addr == other.addr;
	}
	bool operator<(const BreakPoint& other) const
	{
		return addr < other.addr;
	}
};

enum MemCheckCondition
{
	MEMCHECK_READ = 0x01,
	MEMCHECK_WRITE = 0x02,
	MEMCHECK_WRITE_ONCHANGE = 0x04,

	MEMCHECK_READWRITE = 0x03,
	MEMCHECK_INVALID = 0x08, // Invalid condition, used by the CSV parser to know if the line is for a memcheck
};

#ifdef ENABLE_PINE_DEBUGGER
namespace PinePoint
{
	struct Definition
	{
		u32 start = 0, end = 0;
		MemCheckCondition access = MEMCHECK_INVALID;
		bool temporary = false;
		std::string_view condition;
		u32 maxHits = 0;
		Options options;
	};
} // namespace PinePoint
#endif

enum MemCheckResult
{
	MEMCHECK_IGNORE = 0x00,
	MEMCHECK_BREAK = 0x02,

	MEMCHECK_BOTH = 0x03,
};

struct MemCheck
{
	MemCheck();
#ifdef ENABLE_PINE_DEBUGGER
	bool pine = false;
	bool pineChange = false;
	bool pineAfterAccess = false;
#else
	static constexpr bool pine = false;
#endif
	u32 start;
	u32 end;

	bool hasCond;
	BreakPointCond cond;
	MemCheckCondition memCond;
	MemCheckResult result;
	BreakPointCpu cpu;

	std::string description;

	u32 maxHits;
	u32 hitsSinceEnabled;
	u32 totalHits;

	bool instrumentationEnabled;
	std::string logFormat;
	bool continueOnHit;

	u32 lastPC;
	u32 lastAddr;
	int lastSize;

	void Action(u32 addr, bool write, int size, u32 pc);
	void JitBefore(u32 addr, bool write, int size, u32 pc);
	void JitCleanup();

	void Log(u32 addr, bool write, int size, u32 pc);

	bool operator==(const MemCheck& other) const
	{
		return start == other.start && end == other.end;
	}
};

// BreakPoints cannot overlap, only one is allowed per address.
// MemChecks can overlap, as long as their ends are different.
// WARNING: MemChecks are not used in the interpreter or HLE currently.
class CBreakPoints
{
public:
	static const size_t INVALID_BREAKPOINT = -1;
	static const size_t INVALID_MEMCHECK = -1;

	static bool HasAnyPoints() { return !breakPoints_.empty() || !memChecks_.empty(); }
	static bool IsAddressBreakPoint(BreakPointCpu cpu, u32 addr);
	static bool IsAddressBreakPoint(BreakPointCpu cpu, u32 addr, bool* enabled);
#ifdef ENABLE_PINE_DEBUGGER
	static bool IsPineBreakpoint(BreakPointCpu cpu, u32 addr);
#else
	static constexpr bool IsPineBreakpoint(BreakPointCpu, u32) { return false; }
#endif
	static bool IsTempBreakPoint(BreakPointCpu cpu, u32 addr);
	static bool IsSteppingBreakPoint(BreakPointCpu cpu, u32 addr);
	static void AddBreakPoint(BreakPointCpu cpu, u32 addr, bool temp = false, bool enabled = true, bool stepping = false);
	static void RemoveBreakPoint(BreakPointCpu cpu, u32 addr);
	static void ChangeBreakPoint(BreakPointCpu cpu, u32 addr, bool enable);
	static void ClearAllBreakPoints();
	static void ClearTemporaryBreakPoints();

	// The desktop editor only changes permanent points.
	static void ChangeBreakPointAddCond(BreakPointCpu cpu, u32 addr, const BreakPointCond& cond);
	static void ChangeBreakPointRemoveCond(BreakPointCpu cpu, u32 addr);
	static BreakPointCond* GetBreakPointCondition(BreakPointCpu cpu, u32 addr);
	static void ChangeBreakPointDescription(BreakPointCpu cpu, u32 addr, const std::string& description);
	static void ChangeBreakPointMaxHits(BreakPointCpu cpu, u32 addr, u32 maxHits);
	static void ChangeBreakPointTotalHits(BreakPointCpu cpu, u32 addr, u32 totalHits);
	static void ChangeBreakPointInstrumentation(BreakPointCpu cpu, u32 addr, bool enabled, const std::string& logFormat, bool continueOnHit);

	static bool HandleBreakpointHit(BreakPointCpu cpu, u32 addr);

	static void AddMemCheck(BreakPointCpu cpu, u32 start, u32 end, MemCheckCondition cond, MemCheckResult result);
	static void RemoveMemCheck(BreakPointCpu cpu, u32 start, u32 end);
	static void ChangeMemCheck(BreakPointCpu cpu, u32 start, u32 end, MemCheckCondition cond, MemCheckResult result);
	static void ChangeMemCheckRemoveCond(BreakPointCpu cpu, u32 start, u32 end);
	static void ChangeMemCheckAddCond(BreakPointCpu cpu, u32 start, u32 end, const BreakPointCond& cond);
	static void ChangeMemCheckDescription(BreakPointCpu cpu, u32 start, u32 end, const std::string& description);
	static void ChangeMemCheckMaxHits(BreakPointCpu cpu, u32 start, u32 end, u32 maxHits);
	static void ChangeMemCheckTotalHits(BreakPointCpu cpu, u32 start, u32 end, u32 totalHits);
	static void ChangeMemCheckInstrumentation(BreakPointCpu cpu, u32 start, u32 end, bool enabled, const std::string& logFormat, bool continueOnHit);
	static void ClearAllMemChecks();

	static bool HandleMemCheckHit(BreakPointCpu cpu, u32 start, u32 end, u32 pc = 0, u32 address = 0,
		u32 size = 0, MemCheckCondition access = MEMCHECK_INVALID, u32 va = 0);
#ifdef ENABLE_PINE_DEBUGGER
	static bool HasPineChanges(BreakPointCpu cpu, u32 address = 0, u32 size = 0,
		MemCheckCondition access = MEMCHECK_READWRITE);
	static bool CommitPineChanges(BreakPointCpu cpu);

	// PINE handles cache invalidation when outside guest execution. Point
	// teardown must not run Update(), which pauses and resumes the VM.
	static bool AddPinePoint(BreakPointCpu cpu, u32 start, u32 end, MemCheckCondition access, bool temporary,
		std::string_view condition = {}, u32 max_hits = 0, const PinePoint::Options& options = {},
		const PinePoint::Target* replace = nullptr);
	static bool ArmPinePoints(BreakPointCpu cpu, std::span<const PinePoint::Definition> points);
	static void DisableExpiredPinePoints();
	static void RemovePinePoint(BreakPointCpu cpu, u32 start, u32 end, bool temporary);
#endif

	static void SetSkipFirst(BreakPointCpu cpu, u32 pc);
	static u32 CheckSkipFirst(BreakPointCpu cpu, u32 pc);
	static void ClearSkipFirst(BreakPointCpu cpu = BREAKPOINT_IOP_AND_EE);
	static void CommitClearSkipFirst(BreakPointCpu cpu);

	// Includes uncached addresses.
	static const std::vector<MemCheck> GetMemCheckRanges();

	static const std::vector<MemCheck> GetMemChecks(BreakPointCpu cpu);
	static const std::vector<BreakPoint> GetBreakpoints(BreakPointCpu cpu, bool includeTemp);
	// Returns count of all non-temporary breakpoints
	static size_t GetNumBreakpoints()
	{
		return std::count_if(breakPoints_.begin(), breakPoints_.end(), [](const BreakPoint& bp) { return !bp.temporary; });
	}
	static size_t GetNumMemchecks() { return memChecks_.size(); }
	static bool HasAnyBreakpointsOrMemchecks() { return !breakPoints_.empty() || !memChecks_.empty(); }

	static void Update(BreakPointCpu cpu = BREAKPOINT_IOP_AND_EE, u32 addr = 0);

	static void SetBreakpointTriggered(bool triggered, BreakPointCpu cpu = BREAKPOINT_IOP_AND_EE, bool pine = false,
		MemCheckCondition access = MEMCHECK_INVALID, u32 address = 0)
	{
		breakpointTriggered_ = triggered;
#ifdef ENABLE_PINE_DEBUGGER
		pineTriggered_ = triggered && pine;
		triggeredAccess_ = access;
		triggeredAddress_ = address;
#endif
		breakpointTriggeredCpu_ = cpu;
	};
#ifdef ENABLE_PINE_DEBUGGER
	static MemCheckCondition GetTriggeredAccess() { return triggeredAccess_; }
	static u32 GetTriggeredAddress() { return triggeredAddress_; }
	static bool GetPineTriggered() { return pineTriggered_; }
#endif
	static bool GetBreakpointTriggered() { return breakpointTriggered_; };
	static BreakPointCpu GetBreakpointTriggeredCpu() { return breakpointTriggeredCpu_; };

	static bool GetCorePaused() { return corePaused; };
	static void SetCorePaused(bool b) { corePaused = b; };

private:
#ifdef ENABLE_PINE_DEBUGGER
	static bool BuildPinePoint(BreakPointCpu cpu, const PinePoint::Definition& point, const PinePoint::Target* replace,
		std::vector<BreakPoint>& breaks, std::vector<MemCheck>& checks);
#endif
	static size_t FindBreakpoint(BreakPointCpu cpu, u32 addr, bool matchTemp = false, bool temp = false);
	// Finds exactly, not using a range check.
	static size_t FindMemCheck(BreakPointCpu cpu, u32 start, u32 end);

	static std::vector<BreakPoint> breakPoints_;
	static u32 breakSkipFirstAtEE_;
	static bool pendingClearSkipFirstAtEE_;
	static u32 breakSkipFirstAtIop_;
	static bool pendingClearSkipFirstAtIop_;

	static bool breakpointTriggered_;
#ifdef ENABLE_PINE_DEBUGGER
	static inline bool pineTriggered_ = false;
	static inline MemCheckCondition triggeredAccess_ = MEMCHECK_INVALID;
	static inline u32 triggeredAddress_ = 0;
#endif
	static BreakPointCpu breakpointTriggeredCpu_;
	static bool corePaused;

	static std::vector<MemCheck> memChecks_;
	static std::vector<MemCheck*> cleanupMemChecks_;
};


// called from the dynarec
u32 standardizeBreakpointAddress(u32 addr);

std::string EvaluateInstrumentationLogFormat(DebugInterface& debug, const std::string& format);
bool ValidateInstrumentationLogFormat(DebugInterface& debug, const std::string& format, std::string& error);
