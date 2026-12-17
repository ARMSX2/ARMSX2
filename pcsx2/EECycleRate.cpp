// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "EECycleRate.h"

#include "Achievements.h"
#include "Config.h"
#include "GSDumpReplayer.h"
#include "R5900.h"
#include "VMManager.h"
#include "VUmicro.h"

#if defined(ARCH_ARM64)
#include "arm64/iR5900-arm64.h"
#endif

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/HostSys.h"

#include <algorithm>

namespace
{
	// CPU-thread owned. Plain scalars: every writer and every reader that
	// matters is the CPU thread. Anything cross-thread (the overlay) gets a
	// published snapshot instead of reaching in here.
	s8  s_effective = 0;
	u32 s_transitions = 0;

	EECycleRate::ResetGenerations s_generations = {};
	EECycleRate::TransitionCost s_last_cost = {};
	EECycleRate::TransitionPath s_last_path = {};
} // namespace

namespace
{
	s8 FloorFor(s8 configured)
	{
		return static_cast<s8>(std::max<int>(Pcsx2Config::SpeedhackOptions::MIN_EE_CYCLE_RATE, configured - 2));
	}
} // namespace

s8 EECycleRate::GetEffective()
{
	return s_effective;
}

s8 EECycleRate::GetConfigured()
{
	return EmuConfig.Speedhacks.EECycleRate;
}

void EECycleRate::SyncToConfigured()
{
	s_effective = GetConfigured();
}

s8 EECycleRate::GetFloor()
{
	return FloorFor(GetConfigured());
}

bool EECycleRate::ApplyEffective(s8 selector, const char* reason)
{
	pxAssertMsg(VMManager::Internal::IsOnCPUThread(),
		"EECycleRate::ApplyEffective must run on the CPU thread — it resets code caches.");

	const s8 configured = GetConfigured();
	if (selector > configured || selector < GetFloor())
	{
		DevCon.WriteLn("EE cycle rate: rejecting effective %d (configured %d, floor %d), reason '%s'",
			static_cast<int>(selector), static_cast<int>(configured), static_cast<int>(GetFloor()),
			reason ? reason : "");
		return false;
	}

	if (selector == s_effective)
		return true;

	const s8 old = s_effective;
	s_effective = selector;
	s_transitions++;

	// The EE recompiler bakes the selector into charge immediates that can be
	// rewritten in place, avoiding a reset and the re-JIT after it. The pass
	// either brings every recorded site into agreement with the new selector or
	// touches nothing and says so; the reset is the fallback for anything it
	// refuses, and is always taken on x86, which has no such pass.
	s_last_path = TransitionPath{};
#if defined(ARCH_ARM64)
	const bool patched = recEeRepatchCycleCharges(selector);
#else
	const bool patched = false;
	s_last_path.reason = "immediate patching is an AArch64 recompiler path";
#endif

	// The IOP thread needs no hold here: everything below touches the EE recompiler's code
	// and microVU0, and the IOP thread executes neither. The IOP recompiler is not reset
	// because it bakes no EE selector; ClearCPUExecutionCaches, which would reset it, must
	// be called with the IOP thread held or stopped (IopThread::AssertHeldOrStopped). The
	// only IOP-visible effect of a transition is that the EE's cycle counter, which the IOP
	// thread follows as the guest time base, advances at a different rate.
	//
	// Order matters when the reset is taken. recResetEE defers to the next safe
	// execution boundary when the EE is mid-execute; mVUreset is immediate.
	// Between the two, a live EE block that reaches VU0 does so through a C
	// entry point, so it meets the fresh mVU0 rather than a half-torn-down one.
	//
	// microVU0's reset is required on the patched path too. mVUtestCycles scales its
	// compile-time cycle count by the selector and gates the emit on the scaled value
	// being 1, so the emitted code shape changes with the selector and patching cannot
	// add an instruction that was never emitted.
	const u64 t0 = GetCPUTicks();
	if (!patched)
		Cpu->Reset();
	const u64 t1 = GetCPUTicks();
	CpuVU0->Reset();
	const u64 t2 = GetCPUTicks();
	s_last_cost.cpu_reset = t1 - t0;
	s_last_cost.vu0_reset = t2 - t1;

	DevCon.WriteLn("EE cycle rate: effective %d -> %d (configured %d), reason '%s'; EE %s",
		static_cast<int>(old), static_cast<int>(selector), static_cast<int>(configured),
		reason ? reason : "",
		patched ? "patched in place" : "reset");
	return true;
}

EECycleRate::TransitionPath EECycleRate::GetLastTransitionPath()
{
	return s_last_path;
}

void EECycleRate::NoteEePatchPass(const TransitionPath& path)
{
	s_last_path = path;
	if (!s_last_path.reason)
		s_last_path.reason = "";
}

EECycleRate::TransitionCost EECycleRate::GetLastTransitionCost()
{
	return s_last_cost;
}

void EECycleRate::NoteEeRebuildCost(u64 ticks)
{
	s_last_cost.ee_rebuild = ticks;
	s_last_cost.ee_rebuild_generation = s_generations.ee;
}

u32 EECycleRate::GetTransitionCount()
{
	return s_transitions;
}

EECycleRate::ResetGenerations EECycleRate::GetResetGenerations()
{
	return s_generations;
}

void EECycleRate::NoteEeReset()
{
	s_generations.ee++;
}

void EECycleRate::NoteIopReset()
{
	s_generations.iop++;
}

void EECycleRate::NoteVuReset(int vu_index)
{
	if (vu_index == 0)
		s_generations.vu0++;
	else
		s_generations.vu1++;
}

void EECycleRate::NoteVifReset()
{
	s_generations.vif++;
}

EECycleRateEligibility EECycleRate::ResolveEligibility(const EligibilityInputs& in, EligibilityReasons* reasons)
{
	EligibilityReasons why;
	EECycleRateEligibility out;

	// The configured selector is the baseline whether the governor runs or not: it is
	// both the ceiling and what a restore goes back to.
	out.baseline = in.configured;

	// Precedence. A per-game dynamic key is the player answering this exact question
	// for this exact game, so it wins over everything, including a fixed-rate claim it
	// sits next to. Otherwise any fixed-rate claim (database or per-game file) is a
	// statement about this game's timing that a transient underclock would contradict,
	// so the governor stays out. Only when nobody has claimed the rate does the global
	// switch decide.
	const bool blocked_by_pacing = in.dynamic_pacing && !(in.pergame_claims_dynamic && in.dynamic_setting);
	if (blocked_by_pacing)
	{
		out.enabled = false;
		why.enabled = "dynamic pacing requires a manual per-game governor";
	}
	else if (in.pergame_claims_dynamic)
	{
		out.enabled = in.dynamic_setting;
		why.enabled = out.enabled ? "the per-game key opts this game in" : "the per-game key opts this game out";
	}
	else if (in.gamedb_set_rate)
	{
		out.enabled = false;
		why.enabled = "the game database sets this game's cycle rate";
	}
	else if (in.pergame_claims_rate)
	{
		out.enabled = false;
		why.enabled = "the per-game file sets this game's cycle rate";
	}
	else
	{
		out.enabled = in.dynamic_setting;
		why.enabled = out.enabled ? "on globally, and nothing claims this game's rate" : "off globally";
	}

	// Ordered so the reason names the thing a player would have to change first.
	if (!in.vm_running)
		why.eligible = "no VM is running";
	else if (blocked_by_pacing)
		why.eligible = why.enabled;
	else if (in.hardcore)
		why.eligible = "hardcore mode forbids underclocking";
	else if (in.ee_cycle_skip != 0)
		why.eligible = "EE cycle skip is not zero";
	else if (!in.limiter_nominal)
		why.eligible = "the limiter is not at normal speed";
	else if (in.paced_by_host_vsync)
		why.eligible = "pacing comes from host vsync, not the limiter";
	else if (in.gs_dump_replay)
		why.eligible = "a GS dump is being replayed";
	else if (in.frame_advancing)
		why.eligible = "a frame advance is in progress";
	else
	{
		out.eligible = true;
		why.eligible = "nothing is suspending it";
	}

	if (reasons)
		*reasons = why;

	return out;
}

EECycleRate::EligibilityInputs EECycleRate::ReadEligibilityInputs()
{
	pxAssertMsg(VMManager::Internal::IsOnCPUThread(),
		"EECycleRate::ReadEligibilityInputs reads EmuConfig and VM state, which the CPU thread owns.");

	EligibilityInputs in;

	in.dynamic_setting = EmuConfig.Speedhacks.DynamicEECycleRate;
	in.dynamic_pacing = EmuConfig.Speedhacks.DynamicPacing;
	in.pergame_claims_dynamic = EmuConfig.PerGameClaimsDynamicEECycleRate;
	in.pergame_claims_rate = EmuConfig.PerGameClaimsEECycleRate;
	in.gamedb_set_rate = EmuConfig.GameDBSetEECycleRate;
	in.configured = GetConfigured();

	in.hardcore = Achievements::IsHardcoreModeActive();
	in.ee_cycle_skip = EmuConfig.Speedhacks.EECycleSkip;
	in.limiter_nominal = (VMManager::GetLimiterMode() == LimiterModeType::Nominal);
	in.paced_by_host_vsync = VMManager::IsUsingVSyncForTiming();
	in.gs_dump_replay = GSDumpReplayer::IsReplayingDump();
	in.frame_advancing = VMManager::IsFrameAdvancing();
	in.vm_running = (VMManager::GetState() == VMState::Running);

	return in;
}

EECycleRateEligibility EECycleRate::ResolveEligibility()
{
	return ResolveEligibility(ReadEligibilityInputs());
}

EECycleRate::GovernorStatus EECycleRate::ResolveGovernorStatus(const EligibilityInputs& in, s8 effective)
{
	EligibilityReasons why;
	const EECycleRateEligibility e = ResolveEligibility(in, &why);

	GovernorStatus out;
	out.enabled = e.enabled;
	out.eligible = e.eligible;
	out.active = e.enabled && e.eligible;
	out.configured = e.baseline;
	out.effective = effective;
	out.floor = FloorFor(e.baseline);
	out.enabled_reason = why.enabled;
	out.eligible_reason = why.eligible;
	return out;
}

EECycleRate::GovernorStatus EECycleRate::GetGovernorStatus()
{
	return ResolveGovernorStatus(ReadEligibilityInputs(), GetEffective());
}

void EECycleRate::LogResolvedEligibility()
{
	EligibilityReasons why;
	const EECycleRateEligibility e = ResolveEligibility(ReadEligibilityInputs(), &why);

	DevCon.WriteLn("EE cycle rate: dynamic is %s (%s); %s (%s); baseline %d",
		e.enabled ? "on" : "off", why.enabled,
		e.eligible ? "eligible" : "suspended", why.eligible,
		static_cast<int>(e.baseline));
}
