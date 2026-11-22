// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/PlacementRuntime.h"
#include "Placement/HostView.h"
#include "Placement/PlacementApplier.h"
#include "Placement/PlacementController.h"
#include "Placement/PlacementDemand.h"
#include "Placement/PlacementStore.h"
#include "Placement/ThreadObserver.h"

#include "AutoTune/AutoTuneApplier.h"
#include "AutoTune/AutoTuneSampler.h"
#include "Config.h"
#include "EECycleRateSampler.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSBackThreadPolicy.h"
#include "GameDatabase.h"
#include "GSDumpReplayer.h"
#include "Host.h"
#include "IopThread/IopThread.h"
#include "IopThread/IopThreadVm.h"
#include "VMManager.h"

#include "common/Console.h"
#include "common/SettingsInterface.h"

#include "fmt/format.h"

#include <atomic>
#include <map>
#include <mutex>

namespace Placement
{
	namespace
	{
		struct Structure
		{
			bool iop = false;
			bool split = false;
			bool vu1 = false;
		};

		Structure StructureOf(const Plan& p)
		{
			return {p.iop_thread, p.gs_split, p.vu1_thread};
		}

		bool Decide(Choice limit, std::optional<bool> wanted, bool otherwise)
		{
			if (limit == Choice::On)
				return true;
			if (limit == Choice::Off)
				return false;
			return wanted.value_or(otherwise);
		}

		// All of it on the CPU thread, except s_json (any thread, under s_json_mutex) and s_debug_hold.
		struct Runtime
		{
			// The game and layout the record below was read for.
			std::string game_key;
			std::string signature;
			std::vector<ProcessorClass> classes;
			/// The record of each layout seen this session, as read or as written since.
			std::map<std::string, StoredRecord> records;
			/// The controller's (or the stored plan's) structure; empty: leave the configuration as the settings made it.
			std::optional<Structure> structure;
			Limits allowed;
			StructureHints hints;

			PlacementController controller;
			DemandModel model;
			AutoTuneSampler sampler;
			bool active = false;
			bool applying = false;
			bool pending_scene = false;
			bool pending_settings = false;
			u64 last_record_seq = 0;
		};

		Runtime& Rt()
		{
			static Runtime rt;
			return rt;
		}

		std::atomic<bool> s_debug_hold{false};
		std::mutex s_json_mutex;
		std::string s_json = "null";

		std::string GameKey()
		{
			return fmt::format("{}|{:08X}", VMManager::GetSerialForGameSettings(), VMManager::GetDiscCRC());
		}

		HostView ReadHostNow()
		{
			static const std::vector<u32> capacity = ReadCpuCapacities();
			static const CgroupMounts mounts = ReadCgroupMounts();
			return MakeHostView(ReadCpusetBound(mounts).cpus, capacity, ConfiguredProcessorCount());
		}

		// The host view with the speeds the demand model learned in place of the capacity ratios, so the planner ranks
		// with what the cores deliver. The classes stay the same classes (DemandModel caps a correction below the next
		// class's speed), and the processors inside a class keep their ratios to each other, so the prime stays the prime.
		HostView CorrectedHost(const HostView& host, const DemandModel& model)
		{
			const std::vector<ProcessorClass> measured = DeriveClasses(host);
			const std::vector<ProcessorClass> corrected = model.CorrectedClasses();
			HostView out = host;
			for (Processor& p : out.processors)
			{
				for (size_t c = 0; c < measured.size() && c < corrected.size(); c++)
				{
					if (p.id < 64 && (measured[c].mask & (u64{1} << p.id)) && p.capacity != 0 && measured[c].speed > 0)
						p.capacity = std::max<u32>(1, static_cast<u32>(p.capacity * corrected[c].speed / measured[c].speed + 0.5));
				}
			}
			return out;
		}

		StoredRecord& RecordFor(Runtime& rt, const std::string& signature, const std::vector<ProcessorClass>& classes)
		{
			auto it = rt.records.find(signature);
			if (it != rt.records.end())
				return it->second;
			StoredRecord record;
			if (const SettingsInterface* game = Host::Internal::GetGameSettingsLayer())
				record = ReadStoredRecord(*game, signature, classes);
			return rt.records.emplace(signature, std::move(record)).first->second;
		}

		void PublishJson(const Runtime& rt)
		{
			std::string stored = "null";
			if (auto it = rt.records.find(rt.signature); it != rt.records.end() && it->second.kept)
				stored = fmt::format("\"{}\"", EncodePlan(*it->second.kept, rt.classes));
			const std::string json = fmt::format("{{\"active\":{},\"held\":{},\"layout\":\"{}\",\"in_effect\":\"{}\",\"stored\":{},\"controller\":{}}}",
				rt.active ? "true" : "false", s_debug_hold.load(std::memory_order_relaxed) ? "true" : "false", rt.signature,
				ActivePlanText(), stored, rt.controller.DescribeJson());
			std::unique_lock lock(s_json_mutex);
			s_json = json;
		}

		void SaveToRecord(Runtime& rt, const std::function<void(SettingsInterface&)>& edit)
		{
			if (!AutoTune::EditRunningGameFile(edit))
				Console.Warning("Placement: the game has no settings file; the plan holds for this session only.");
		}

		void Apply(Runtime& rt, const Plan& plan)
		{
			const std::optional<Plan> now = PlanInEffect();
			const bool structural = !now || PlacementController::StructuralDistance(plan, *now) > 0;
			rt.structure = StructureOf(plan);
			if (structural)
			{
				// The same road a settings change takes. The desired plan is set first, so the threads that start in
				// the apply are placed by it as they register.
				SetDesiredPlan(plan);
				rt.applying = true;
				{
					AutoTune::ApplyScope quiet; // the game database's hints and the unsafe-settings warning stay quiet
					VMManager::ApplySettings();
				}
				rt.applying = false;
			}
			else
			{
				SetDesiredPlan(plan);
				// The governor's windows straddle the change; it starts its evidence over.
				EECycleRateSampler::OnLifecycleReset("thread placement changed");
			}
			AutoTune::OnPlacementChanged();
		}

		void Execute(Runtime& rt, const ControllerAction& a)
		{
			using Kind = ControllerAction::Kind;
			if (a.kind == Kind::None)
				return;
			Console.WriteLn("Placement: %s", a.reason.c_str());
			StoredRecord& record = RecordFor(rt, rt.signature, rt.classes);
			switch (a.kind)
			{
				case Kind::StartTrial:
				case Kind::Prime:
					Apply(rt, a.plan);
					break;
				case Kind::Keep:
					record.kept = a.plan;
					rt.structure = StructureOf(a.plan);
					SaveToRecord(rt, [&](SettingsInterface& si) { WriteKeptPlan(si, rt.signature, rt.classes, a.plan); });
					break;
				case Kind::Undo:
					Apply(rt, a.plan);
					if (a.remembered)
					{
						record.rejected.push_back(a.tried);
						SaveToRecord(rt, [&](SettingsInterface& si) { AddRejectedPlan(si, rt.signature, rt.classes, a.tried); });
					}
					if (a.store)
					{
						record.kept = a.plan;
						SaveToRecord(rt, [&](SettingsInterface& si) { WriteKeptPlan(si, rt.signature, rt.classes, a.plan); });
					}
					break;
				case Kind::None:
					break;
			}
		}

		void Begin(Runtime& rt)
		{
			const std::optional<HostView> host = HostViewInEffect();
			const std::optional<Plan> plan = PlanInEffect();
			if (!host || !plan)
				return;
			rt.signature = LayoutSignature(*host);
			rt.classes = DeriveClasses(*host);
			rt.model.Reset(rt.classes, false);
			rt.controller.Begin(*plan, RecordFor(rt, rt.signature, rt.classes).rejected);
			EECycleRateSampler::RequestTally(EECycleRateSampler::TallyClient::Placement, true);
			rt.sampler.ResetLive();
			rt.pending_scene = rt.pending_settings = false;
			rt.active = true;
			Console.WriteLn("Placement: controller watching on processors %s; %zu plan(s) known not to help", rt.signature.c_str(),
				rt.controller.Rejected().size());
		}

		// The processors the process may use changed (Android moved it between cpusets): the classes are others, and the
		// plan for them is that layout's own.
		void ChangeLayout(Runtime& rt, const HostView& host, const Plan& in_effect)
		{
			if (std::optional<ControllerAction> a = rt.controller.OnDisturbance(Disturbance::LayoutChange))
				Execute(rt, *a);
			rt.signature = LayoutSignature(host);
			rt.classes = DeriveClasses(host);
			rt.model.Reset(rt.classes, true);
			const StoredRecord& record = RecordFor(rt, rt.signature, rt.classes);
			// The structure is not switched for a layout change; a stored plan with the structure in effect is taken.
			std::optional<Plan> desired;
			if (record.kept && PlacementController::StructuralDistance(*record.kept, in_effect) == 0)
				desired = record.kept;
			SetDesiredPlan(desired);
			rt.controller.Begin(PlanInEffect().value_or(in_effect), record.rejected);
			Console.WriteLn("Placement: processors now %s; %s", rt.signature.c_str(), desired ? "its stored plan applies" : "no stored plan for them");
		}
	} // namespace

	Choice MayUse(bool setting, bool host_default)
	{
		return (!setting && host_default) ? Choice::Off : Choice::Free;
	}

	GameDbStructure ReadGameDbStructure(const GameDatabaseSchema::GameEntry* game, bool can_split)
	{
		GameDbStructure out;
		if (!game)
			return out;
		for (const auto& [hack, value] : game->speedHacks)
		{
			if (hack == SpeedHack::IOPThread)
			{
				if (value != 0)
					out.hints.iop_thread = true;
				else
					out.iop_thread = false; // an entry that keeps a title off the IOP thread, for compatibility
			}
			else if (hack == SpeedHack::MTVU)
				out.vu1_thread = value != 0;
		}
		for (const auto& [id, value] : game->gsHWFixes)
		{
			if (id == GameDatabaseSchema::GSHWFixId::BackThread && value != 0 && can_split)
				out.hints.gs_split = true;
		}
		return out;
	}

	void ResolveStructure(Pcsx2Config& config, const SettingsInterface& si)
	{
		Runtime& rt = Rt();
		if (GSDumpReplayer::IsReplayingDump())
			return;
		const HostView host = ReadHostNow();
		if (host.processors.empty())
			return;

		// What may be chosen, and what the game database hints at.
		const GameDbStructure db = ReadGameDbStructure(GameDatabase::findGame(VMManager::GetDiscSerial()), VMManager::Internal::CanSplitGS());
		const std::optional<bool>& db_iop = db.iop_thread;
		const std::optional<bool>& db_vu1 = db.vu1_thread;
		rt.hints = db.hints;
		const auto forced = [](const std::optional<bool>& v, Choice otherwise) {
			return v ? (*v ? Choice::On : Choice::Off) : otherwise;
		};
		const bool player_vu1 = si.GetBoolValue("EmuCore/Speedhacks", "vuThread", false);
		const bool player_iop = si.GetBoolValue("EmuCore/Speedhacks", "iopThread", false);
		const bool player_split = si.GetIntValue("EmuCore/GS", "GSBackThreadMode", 0) != 0;
		const bool vu1_default = ConfiguredProcessorCount() >= 3;
		const IopThread::HostCpuInfo cpu = IopThread::CurrentHostInfo();

		Limits allowed;
		allowed.vu1_thread = forced(db_vu1, MayUse(player_vu1, vu1_default));
		allowed.iop_thread = forced(db_iop, MayUse(player_iop, IopThread::DefaultOnForHost(cpu, vu1_default)));
		const IopThread::VmConditions vm = IopThread::CurrentVmConditions();
		if (!cpu.is_arm64 || config.Speedhacks.iopThreadLockstep || vm.ps1_mode || vm.arcade || vm.iop_breakpoints)
			allowed.iop_thread = Choice::Off;
		GSBackThreadInputs back;
		back.requested = true;
		back.hardware_renderer = config.GS.Renderer != GSRendererType::SW && config.GS.Renderer != GSRendererType::Null;
		back.vulkan = config.GS.Renderer == GSRendererType::VK ||
		              (config.GS.Renderer == GSRendererType::Auto && GSGetCurrentRenderAPI() != RenderAPI::OpenGL);
		back.download_mode = config.GS.HWDownloadMode;
		allowed.gs_split = MayUse(player_split, false);
		if (!GSDecideBackThread(back).on)
			allowed.gs_split = Choice::Off;
		rt.allowed = allowed;

		// A new game (or a boot): its stored plan for this layout, if any, is the start. Its masks go to the applier,
		// which uses them once the threads they name exist. A layout change under a running game does not switch the
		// structure; OnVSync takes it (ChangeLayout).
		const std::string key = GameKey();
		const std::string signature = LayoutSignature(host);
		if (key != rt.game_key)
		{
			rt.records.clear();
			rt.game_key = key;
			rt.signature = signature;
			rt.classes = DeriveClasses(host);
			const StoredRecord& record = RecordFor(rt, signature, rt.classes);
			rt.structure = record.kept ? std::optional<Structure>(StructureOf(*record.kept)) : std::nullopt;
			SetDesiredPlan(record.kept);
			if (record.kept)
				Console.WriteLn("Placement: the stored plan for processors %s applies: %s", signature.c_str(), EncodePlan(*record.kept, rt.classes).c_str());
			rt.active = false; // the controller starts over on the new record
		}

		const std::optional<Structure>& s = rt.structure;
		config.Speedhacks.iopThread = Decide(allowed.iop_thread, s ? std::optional<bool>(s->iop) : std::nullopt, config.Speedhacks.iopThread);
		config.Speedhacks.vuThread = Decide(allowed.vu1_thread, s ? std::optional<bool>(s->vu1) : std::nullopt, config.Speedhacks.vuThread);
		config.GS.BackThread = Decide(allowed.gs_split, s ? std::optional<bool>(s->split) : std::nullopt, config.GS.BackThread);
	}

	void OnVMStarted()
	{
		Rt().active = false; // set up on the first vsync that finds the VM running
	}

	void OnVMShutdown()
	{
		Runtime& rt = Rt();
		rt.active = false;
		rt.game_key.clear();
		rt.signature.clear();
		rt.records.clear();
		rt.structure.reset();
		EECycleRateSampler::RequestTally(EECycleRateSampler::TallyClient::Placement, false);
		std::unique_lock lock(s_json_mutex);
		s_json = "null";
	}

	void OnSceneChanged()
	{
		Rt().pending_scene = true;
	}

	void OnSettingsApplied()
	{
		Runtime& rt = Rt();
		if (!rt.applying)
			rt.pending_settings = true;
	}

	bool ControllerBusy()
	{
		const Runtime& rt = Rt();
		return rt.active && rt.controller.Busy();
	}

	void ForgetStoredRecord()
	{
		Runtime& rt = Rt();
		rt.records.clear();
		rt.structure.reset();
		rt.game_key.clear(); // read again, empty, at the settings load that follows
		SetDesiredPlan(std::nullopt);
		rt.active = false;
	}

	void SetDebugHold(bool hold)
	{
		s_debug_hold.store(hold, std::memory_order_relaxed);
	}

	std::string DescribeControllerJson()
	{
		std::unique_lock lock(s_json_mutex);
		return s_json;
	}

	void OnVSync()
	{
		Runtime& rt = Rt();
		if (!VMManager::HasValidVM() || VMManager::GetState() != VMState::Running || GSDumpReplayer::IsReplayingDump())
			return;
		if (!rt.active)
		{
			Begin(rt);
			if (!rt.active)
				return;
		}

		AutoTuneWindow atw;
		if (!rt.sampler.PollLive(&atw))
			return;

		const std::optional<HostView> host = HostViewInEffect();
		const std::optional<Plan> in_effect = PlanInEffect();
		if (!host || !in_effect)
			return;
		if (LayoutSignature(*host) != rt.signature)
			ChangeLayout(rt, *host, *in_effect);

		if (rt.pending_scene)
		{
			if (std::optional<ControllerAction> a = rt.controller.OnDisturbance(Disturbance::SceneBreak))
				Execute(rt, *a);
			rt.sampler.ResetLive();
		}
		else if (rt.pending_settings)
		{
			if (std::optional<ControllerAction> a = rt.controller.OnDisturbance(Disturbance::SettingsChange))
				Execute(rt, *a);
		}
		rt.pending_scene = rt.pending_settings = false;
		rt.controller.NotePlanInEffect(*in_effect);

		ControllerWindow w;
		w.usable = atw.usable;
		w.seconds = atw.seconds;
		w.speed_pct = atw.speed_pct;
		w.fps = atw.speed_pct / 100.0 * VMManager::GetFrameRate();
		w.late = atw.late_frame_ratio > 0.0;

		ThreadObserver::WindowRecord rec;
		if (ThreadObserver::LatestWindow(&rec) && rec.seq != rt.last_record_seq && rec.frames > 0)
		{
			rt.last_record_seq = rec.seq;
			w.longest_frame_ms = rec.frame_ms_max;
			if (rec.process_cpu_ms > 0)
				w.cpu_ms_per_frame = rec.process_cpu_ms / static_cast<double>(rec.frames);

			DemandWindow dw;
			dw.threads = rec.threads;
			dw.seconds = rec.seconds;
			dw.frames = static_cast<double>(rec.frames);
			const double fps = VMManager::GetFrameRate() * VMManager::GetTargetSpeed();
			dw.budget_seconds = fps > 0 ? 1.0 / fps : 0.0;
			dw.ee_wait_gs = atw.ee_wait_gs_ratio;
			dw.ee_wait_vu1 = atw.ee_wait_vu1_ratio;
			dw.ee_wait_iop = atw.ee_wait_iop_ratio;
			dw.ee_cycles = rec.ee_cycles;
			dw.vu1_cycles = rec.vu1_cycles;
			dw.iop_cycles = rec.iop_cycles;
			w.demand = rt.model.Observe(dw, *in_effect);
		}

		ControllerContext ctx;
		ctx.host = CorrectedHost(*host, rt.model);
		ctx.limits = rt.allowed;
		ctx.in_effect = in_effect;
		ctx.waits_settable = true;
		ctx.held = s_debug_hold.load(std::memory_order_relaxed) || AutoTune::IsMeasuring() || EECycleRateSampler::GovernorMeasuring();
		ctx.hints = rt.hints;

		Execute(rt, rt.controller.OnWindow(w, ctx));
		PublishJson(rt);
	}
} // namespace Placement
