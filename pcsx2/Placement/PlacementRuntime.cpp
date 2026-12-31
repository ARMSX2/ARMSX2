// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/PlacementRuntime.h"
#include "Placement/HostView.h"
#include "Placement/PlacementApplier.h"
#include "Placement/PlacementController.h"
#include "Placement/PlacementDemand.h"
#include "Placement/PlacementStore.h"
#include "Placement/ThreadObserver.h"
#include "Placement/WaitPolicy.h"

#include "AutoTune/AutoTuneApplier.h"
#include "AutoTune/AutoTuneSampler.h"
#include "Config.h"
#include "EECycleRate.h"
#include "EECycleRateSampler.h"
#include "GS/GS.h"
#include "GS/GSCompileStats.h"
#include "GS/Renderers/Common/GSBackThreadPolicy.h"
#include "GameDatabase.h"
#include "GSDumpReplayer.h"
#include "Host.h"
#include "IopThread/IopThread.h"
#include "IopThread/IopThreadVm.h"
#include "PerformanceMetrics.h"
#include "VMManager.h"

#include "common/Console.h"
#include "common/MemorySettingsInterface.h"
#include "common/SettingsInterface.h"

#include "fmt/format.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <utility>

namespace Placement
{
	namespace
	{
		struct Structure
		{
			bool iop = false;
			bool split = false;
			bool vu1 = false;
			bool operator==(const Structure&) const = default;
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
			/// The game's record file (RecordFilePath), empty when nothing names the game, and its lines as read once when
			/// the game started: a layout's record is read from these, so the CPU thread reads no file during play.
			std::string record_path;
			MemorySettingsInterface record_file;
			/// The record of each layout seen this session, as read or as written since.
			std::map<std::string, StoredRecord> records;
			/// Said once a game that its record cannot be saved.
			bool warned_unsaved = false;
			/// The controller's (or the stored plan's) structure; empty: leave the configuration as the settings made it.
			std::optional<Structure> structure;
			Limits allowed;
			/// `allowed` changed under the running game since the last vsync that looked.
			bool allowed_changed = false;
			/// DescribeDecisions of the last settings load, logged when it changes.
			std::string decisions;
			/// The structure Auto starts from with nothing stored (RememberKept).
			Plan auto_start;

			PlacementController controller;
			DemandModel model;
			AutoTuneSampler sampler;
			bool active = false;
			bool applying = false;
			bool pending_scene = false;
			bool pending_settings = false;
			/// The controller has had the turn since Begin (said once in the log).
			bool had_turn = false;
			/// EECycleRate::GetTransitionCount at the last window.
			u32 last_rate_transitions = 0;
			u64 last_record_seq = 0;
			/// GSCompileStats' GS thread stall total at the last window.
			u64 last_compile_stall_ns = 0;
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

		// The running game's record file (PlacementStore.h), or empty when nothing names the game.
		std::string RecordPath()
		{
			const std::string serial = VMManager::GetSerialForGameSettings();
			const u32 crc = AutoTune::RunningGameFileCRC();
			return (crc == 0 && serial.empty()) ? std::string() : RecordFilePath(serial, crc);
		}

		HostView ReadHostNow()
		{
			const std::vector<u32> capacity = CapacitiesForVm();
			return MakeHostView(ReadBound(capacity), capacity, ConfiguredProcessorCount());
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
			return rt.records.emplace(signature, ReadStoredRecord(rt.record_file, signature, classes)).first->second;
		}

		void PublishJson(const Runtime& rt)
		{
			std::string stored = "null";
			if (auto it = rt.records.find(rt.signature); it != rt.records.end())
			{
				const std::optional<Plan> applies = StoredPlanFor(it->second, rt.allowed, rt.classes);
				if (const std::optional<Plan>& p = applies ? applies : it->second.kept)
					stored = fmt::format("\"{}\"", EncodePlan(*p, rt.classes));
			}
			const std::string json = fmt::format("{{\"active\":{},\"held\":{},\"layout\":\"{}\",\"in_effect\":\"{}\",\"stored\":{},\"controller\":{}}}",
				rt.active ? "true" : "false", s_debug_hold.load(std::memory_order_relaxed) ? "true" : "false", rt.signature,
				ActivePlanText(), stored, rt.controller.DescribeJson());
			std::unique_lock lock(s_json_mutex);
			s_json = json;
		}

		// The structure and the desired plan become the stored plan's, where one applies to what is allowed now, and the
		// settings' and the planner's where none does.
		void UseStoredPlan(Runtime& rt)
		{
			const StoredRecord& record = RecordFor(rt, rt.signature, rt.classes);
			const std::optional<Plan> stored = StoredPlanFor(record, rt.allowed, rt.classes);
			rt.structure = stored ? std::optional<Structure>(StructureOf(*stored)) : std::nullopt;
			SetDesiredPlan(stored);
			if (stored)
				Console.WriteLn("Placement: the stored plan for processors %s applies: %s", rt.signature.c_str(), EncodePlan(*stored, rt.classes).c_str());
			else if (record.kept)
				Console.WriteLn("Placement: the stored plan is kept but not applied while a thread is forced against it or its GS split "
								"does not fit these processors (%s).",
					rt.decisions.c_str());
		}

		// Queued for the sampler thread (FlushRecordWrites): `edit` holds copies.
		void SaveToRecord(Runtime& rt, std::function<void(SettingsInterface&)> edit)
		{
			if (!rt.record_path.empty())
				QueueRecordEdit(rt.record_path, std::move(edit));
			else if (!std::exchange(rt.warned_unsaved, true))
				Console.Warning("Placement: the game has no record file; the plan holds for this session only.");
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
				// A mask, wait or prime change leaves the EE cycle rate and the governor alone: the governor acts only
				// once placement is done trying, and placement's settle holds it meanwhile. (A structural change goes
				// through the settings apply above, and a VU1 switch resets the governor there with the EE's code
				// caches.)
				SetDesiredPlan(plan);
			}
			AutoTune::OnPlacementChanged(structural);
		}

		void Execute(Runtime& rt, const ControllerAction& a)
		{
			using Kind = ControllerAction::Kind;
			if (!a.reason.empty())
				Console.WriteLn("Placement: %s", a.reason.c_str());
			if (a.sleep_counts)
			{
				RecordFor(rt, rt.signature, rt.classes).sleeps = *a.sleep_counts;
				SaveToRecord(rt, [sig = rt.signature, counts = *a.sleep_counts](SettingsInterface& si) { WriteSleepCounts(si, sig, counts); });
			}
			if (!a.undecided.empty())
			{
				StoredRecord& record = RecordFor(rt, rt.signature, rt.classes);
				for (const UndecidedWrite& w : a.undecided)
				{
					std::erase_if(record.undecided, [&](const UndecidedSwitch& u) { return u.thread == w.entry.thread; });
					if (!w.erase)
						record.undecided.push_back(w.entry);
				}
				SaveToRecord(rt, [sig = rt.signature, writes = a.undecided](SettingsInterface& si) {
					for (const UndecidedWrite& w : writes)
					{
						if (w.erase)
							RemoveUndecided(si, sig, w.entry.thread);
						else
							WriteUndecided(si, sig, w.entry);
					}
				});
			}
			if (a.kind == Kind::None)
				return;
			StoredRecord& record = RecordFor(rt, rt.signature, rt.classes);
			switch (a.kind)
			{
				case Kind::StartTrial:
				case Kind::Prime:
					Apply(rt, a.plan);
					break;
				case Kind::Keep:
					// The IOP rule keeps a plan it has not applied yet; a trial's kept plan is in effect already.
					if (const std::optional<Plan> now = PlanInEffect(); !now || !PlacementController::SamePlan(*now, a.plan))
						Apply(rt, a.plan);
					RememberKept(record, a.plan, rt.allowed, rt.auto_start, rt.classes);
					rt.structure = StructureOf(a.plan);
					for (const Plan& d : a.dropped)
						record.rejected.erase(std::remove(record.rejected.begin(), record.rejected.end(), d), record.rejected.end());
					if (a.beaten)
						record.rejected.push_back(*a.beaten);
					if (a.iop_work)
						record.iop_work = a.iop_work;
					SaveToRecord(rt, [sig = rt.signature, classes = rt.classes, record, beaten = a.beaten, dropped = a.dropped](SettingsInterface& si) {
						WriteKeptPlans(si, sig, classes, record);
						if (beaten)
							AddRejectedPlan(si, sig, classes, *beaten);
						for (const Plan& d : dropped)
							RemoveRejectedPlan(si, sig, classes, d);
					});
					break;
				case Kind::Undo:
					Apply(rt, a.plan);
					if (a.remembered)
					{
						record.rejected.push_back(a.tried);
						SaveToRecord(rt, [sig = rt.signature, classes = rt.classes, tried = a.tried](SettingsInterface& si) {
							AddRejectedPlan(si, sig, classes, tried);
						});
					}
					if (a.store)
					{
						RememberKept(record, a.plan, rt.allowed, rt.auto_start, rt.classes);
						SaveToRecord(rt, [sig = rt.signature, classes = rt.classes, record](SettingsInterface& si) {
							WriteKeptPlans(si, sig, classes, record);
						});
					}
					break;
				case Kind::Remember:
					if (a.remembered)
					{
						record.rejected.push_back(a.tried);
						SaveToRecord(rt, [sig = rt.signature, classes = rt.classes, tried = a.tried](SettingsInterface& si) {
							AddRejectedPlan(si, sig, classes, tried);
						});
					}
					break;
				case Kind::None:
					break;
			}
		}

		void Begin(Runtime& rt)
		{
			const std::optional<PlanOnHost> view = PlanOnHostInEffect();
			if (!view)
				return;
			rt.signature = LayoutSignature(view->host);
			rt.classes = DeriveClasses(view->host);
			rt.model.Reset(rt.classes, false);
			const StoredRecord& record = RecordFor(rt, rt.signature, rt.classes);
			rt.controller.Begin(view->plan, record.rejected, record.sleeps, record.undecided, record.iop_work);
			EECycleRateSampler::RequestTally(EECycleRateSampler::TallyClient::Placement, true);
			rt.sampler.ResetLive();
			PerformanceMetrics::TakeLongestFrameTime(PerformanceMetrics::LongestFrameReader::Placement);
			TakeOversleep(OversleepReader::Controller);
			rt.last_compile_stall_ns = GSCompileStats::Get(GSCompileStats::GSThreadStallNs);
			rt.pending_scene = rt.pending_settings = rt.allowed_changed = false;
			rt.had_turn = false;
			rt.active = true;
			Console.WriteLn("Placement: controller watching on processors %s; %zu plan(s) known not to help; sleeping waits: %s", rt.signature.c_str(),
				rt.controller.Rejected().size(), DescribeSleepCounts(record.sleeps).c_str());
		}

		// The processors the process may use changed (Android moved it between cpusets): the classes are others, and the
		// plan for them is that layout's own. The new layout's record applies in full, structure included, as at a boot:
		// a structural difference goes through the settings apply, at the same point in the frame a trial's switch takes.
		// A trial in flight is undone with nothing stored, and the controller starts over on the new record.
		void ChangeLayout(Runtime& rt, const HostView& host, const Plan& in_effect)
		{
			std::optional<Plan> before_trial;
			if (std::optional<ControllerAction> a = rt.controller.OnDisturbance(Disturbance::LayoutChange); a && a->kind == ControllerAction::Kind::Undo)
			{
				Console.WriteLn("Placement: %s", a->reason.c_str());
				before_trial = a->plan;
			}
			const std::string old_signature = rt.signature;
			rt.signature = LayoutSignature(host);
			rt.classes = DeriveClasses(host);
			rt.model.Reset(rt.classes, true);
			const StoredRecord& record = RecordFor(rt, rt.signature, rt.classes);
			const std::optional<Plan> kept = StoredPlanFor(record, rt.allowed, rt.classes);
			if (kept)
				Apply(rt, *kept);
			else if (before_trial)
				Apply(rt, *before_trial);
			if (!kept)
				SetDesiredPlan(std::nullopt); // the planner's plan for the new layout, the structure as it is
			rt.controller.Begin(PlanInEffect().value_or(in_effect), record.rejected, record.sleeps, record.undecided, record.iop_work);
			Console.WriteLn("Placement: processors now %s (were %s); %s", rt.signature.c_str(), old_signature.c_str(),
				kept ? fmt::format("its stored plan applies: {}", EncodePlan(*kept, rt.classes)).c_str() :
				       (record.kept ? "its stored plan is kept but not applied while a thread is forced against it or its GS split does not fit them" :
				                      "no stored plan for them"));
		}
	} // namespace

	const char* ChoiceSourceText(ChoiceSource source)
	{
		switch (source)
		{
			case ChoiceSource::Impossible: return "not possible here";
			case ChoiceSource::PlayerGame: return "player, this game";
			case ChoiceSource::PlayerGlobal: return "player";
			case ChoiceSource::Database: return "game database";
			case ChoiceSource::Chosen: return "chosen";
		}
		return "unknown";
	}

	ThreadDecision DecideThread(const ThreadChoiceInputs& in)
	{
		ThreadDecision d;
		if (in.impossible)
		{
			d.limit = Choice::Off;
			d.source = ChoiceSource::Impossible;
			return d;
		}

		const auto forced = [&d](bool on, ChoiceSource source) {
			d.start = on;
			d.limit = on ? Choice::On : Choice::Off;
			d.source = source;
			return d;
		};

		// The game's own On or Off beats any database entry.
		if (in.game && *in.game != ThreadSetting::Auto)
		{
			forced(*in.game == ThreadSetting::On, ChoiceSource::PlayerGame);
			d.over_database = in.database && *in.database != d.start;
			return d;
		}

		// An entry that turns the thread off is there for correctness, and beats the global choice too.
		if (in.database && !*in.database)
			return forced(false, ChoiceSource::Database);

		// A game's own Auto stands over a global On or Off: the game's key, when there is one, is the player's choice.
		if (!in.game && in.global && *in.global != ThreadSetting::Auto)
		{
			forced(*in.global == ThreadSetting::On, ChoiceSource::PlayerGlobal);
			d.over_database = in.database && *in.database != d.start;
			return d;
		}

		// An entry that turns the thread on is there for speed: where the player left Auto the game starts with the
		// thread on, and the controller is free from there, as from any other start.
		if (in.database)
		{
			d.start = true;
			d.source = ChoiceSource::Database;
			return d;
		}

		d.start = in.host_default;
		return d;
	}

	std::string DescribeDecisions(const ThreadDecisions& d)
	{
		const auto one = [](const char* name, const ThreadDecision& t) {
			const char* state = t.limit != Choice::Free ? (t.start ? "on" : "off") : (t.source == ChoiceSource::Database ? "auto, starts on" : "auto");
			return fmt::format("{} {} ({})", name, state, ChoiceSourceText(t.source));
		};
		return fmt::format("{}, {}, {}", one("IOP thread", d.iop), one("GS split", d.split), one("VU1 thread", d.vu1));
	}

	Plan PlanToStore(const Plan& kept, const Limits& limits, const Plan& earlier, const std::vector<ProcessorClass>& classes)
	{
		Plan out = kept;
		const auto keep = [&](Choice c, bool Plan::*on, WaitGroup g) {
			if (c == Choice::Free || out.*on == earlier.*on)
				return;
			out.*on = earlier.*on;
			out.waits[static_cast<size_t>(g)] = Wait::Spin;
		};
		keep(limits.iop_thread, &Plan::iop_thread, WaitGroup::IOPForWork);
		keep(limits.gs_split, &Plan::gs_split, WaitGroup::GSBack);
		keep(limits.vu1_thread, &Plan::vu1_thread, WaitGroup::VU1ForWork);
		return StandingMasks(out, classes);
	}

	void RememberKept(StoredRecord& record, const Plan& plan, const Limits& limits, const Plan& auto_start, const std::vector<ProcessorClass>& classes)
	{
		record.kept = PlanToStore(plan, limits, record.kept.value_or(auto_start), classes);
		std::erase_if(record.kept_forced, [&](const ForcedPlan& f) { return f.limits == limits; });
		if (limits != Limits{})
			record.kept_forced.push_back({limits, StandingMasks(plan, classes)});
	}

	GameDbStructure ReadGameDbStructure(const GameDatabaseSchema::GameEntry* game)
	{
		GameDbStructure out;
		if (!game)
			return out;
		for (const auto& [hack, value] : game->speedHacks)
		{
			if (hack == SpeedHack::IOPThread)
				out.iop_thread = value != 0;
			else if (hack == SpeedHack::MTVU)
				out.vu1_thread = value != 0;
		}
		return out;
	}

	void ResolveStructure(Pcsx2Config& config)
	{
		Runtime& rt = Rt();
		const bool replay = GSDumpReplayer::IsReplayingDump();

		// The player's choice is the loaded value (the layered settings, after anything that forces it). The game's own
		// file is told apart from the global settings only to say who chose.
		const SettingsInterface* game_layer = Host::Internal::GetGameSettingsLayer();
		const auto player = [&](ThreadChoiceInputs& in, ThreadSetting loaded, const char* section, const char* key) {
			if (game_layer && game_layer->ContainsValue(section, key))
				in.game = loaded;
			else
				in.global = loaded;
		};

		// The game database's forced values count only where database fixes are on, as its other entries.
		GameDbStructure db;
		if (config.EnableGameFixes)
			db = ReadGameDbStructure(GameDatabase::findGame(VMManager::GetDiscSerial()));

		ThreadDecisions d;

		ThreadChoiceInputs vu1;
		player(vu1, config.Speedhacks.VU1ThreadChoice, "EmuCore/Speedhacks", "VU1ThreadChoice");
		// The thread doesn't need the recompiler: it runs the VU1 interpreter too.
		vu1.impossible = replay;
		vu1.database = db.vu1_thread;
		vu1.host_default = VMManager::Internal::VU1ThreadDefaultForHost();
		d.vu1 = DecideThread(vu1);

		// The IOP thread is impossible where ResolveMode would refuse it with the setting on: the host, PS1 mode, an
		// arcade title, an IOP breakpoint, a dump replay. The VU1 thread counts as it starts.
		const IopThread::HostCpuInfo cpu = IopThread::CurrentHostInfo();
		IopThread::VmConditions vm = IopThread::CurrentVmConditions();
		vm.gs_dump_replay = replay;
		Pcsx2Config probe;
		probe.Speedhacks.iopThread = true;
		probe.Speedhacks.iopThreadLockstep = config.Speedhacks.iopThreadLockstep;
		probe.Speedhacks.vuThread = d.vu1.start;
		ThreadChoiceInputs iop;
		player(iop, config.Speedhacks.IOPThreadChoice, "EmuCore/Speedhacks", "IOPThreadChoice");
		iop.impossible = IopThread::ResolveMode(probe, cpu, vm) == IopThreadMode::Off;
		iop.database = db.iop_thread;
		d.iop = DecideThread(iop);
		// Lockstep is the IOP thread's correctness reference for tests and debugging. The placement never chooses
		// there: only a player's On runs it.
		if (config.Speedhacks.iopThreadLockstep && d.iop.limit == Choice::Free)
			d.iop = ThreadDecision{Choice::Off, false, ChoiceSource::Impossible, false};

		GSBackThreadInputs back;
		back.requested = true;
		back.hardware_renderer = config.GS.Renderer != GSRendererType::SW && config.GS.Renderer != GSRendererType::Null;
		back.vulkan_or_metal = config.GS.Renderer == GSRendererType::VK || config.GS.Renderer == GSRendererType::Metal ||
		                       (config.GS.Renderer == GSRendererType::Auto && GSGetCurrentRenderAPI() != RenderAPI::OpenGL);
		back.download_mode = config.GS.HWDownloadMode;
		ThreadChoiceInputs split;
		player(split, config.GS.SplitChoice, "EmuCore/GS", "GSSplitChoice");
		split.impossible = !GSDecideBackThread(back).on;
		d.split = DecideThread(split);

		config.Speedhacks.vuThread = d.vu1.start;
		config.Speedhacks.iopThread = d.iop.start;
		config.GS.BackThread = d.split.start;
		const auto auto_start = [](ThreadChoiceInputs in) {
			in.impossible = false;
			in.game.reset();
			in.global.reset();
			return DecideThread(in).start;
		};
		rt.auto_start.iop_thread = auto_start(iop);
		rt.auto_start.gs_split = auto_start(split);
		rt.auto_start.vu1_thread = auto_start(vu1);

		const std::string text = DescribeDecisions(d);
		if (text != rt.decisions)
		{
			rt.decisions = text;
			Console.WriteLn("Placement: %s", text.c_str());
			const auto warn = [](const char* name, const ThreadDecision& t) {
				if (t.over_database)
					Console.Warning("Placement: the %s is %s by the player's choice (%s), against the game database's entry.", name,
						t.start ? "on" : "off", ChoiceSourceText(t.source));
			};
			warn("IOP thread", d.iop);
			warn("GS split", d.split);
			warn("VU1 thread", d.vu1);
		}
		SetDecisionsText(text);

		if (replay)
			return;
		const HostView host = ReadHostNow();
		if (host.processors.empty())
			return;

		Limits allowed;
		allowed.iop_thread = d.iop.limit;
		allowed.gs_split = d.split.limit;
		allowed.vu1_thread = d.vu1.limit;
		const bool allowed_changed = allowed != rt.allowed;
		rt.allowed = allowed;

		// A new game (or a boot): its stored plan for this layout, if any, is the start. Its masks go to the applier,
		// which uses them once the threads they name exist. A layout change under a running game is OnVSync's
		// (ChangeLayout).
		const std::string key = GameKey();
		const std::string signature = LayoutSignature(host);
		if (key != rt.game_key)
		{
			rt.records.clear();
			rt.game_key = key;
			rt.record_path = RecordPath();
			rt.record_file.Clear();
			if (!rt.record_path.empty())
			{
				ReadRecordFile(rt.record_path, [&rt](const SettingsInterface& si) {
					rt.record_file.SetKeyValueList(kRecordSection, si.GetKeyValueList(kRecordSection));
				});
			}
			rt.warned_unsaved = false;
			rt.signature = signature;
			rt.classes = DeriveClasses(host);
			UseStoredPlan(rt);
			rt.active = false; // the controller starts over on the new record
		}
		else if (allowed_changed && !rt.applying)
		{
			// Neither a plan the new choice rules out nor one that only the old choice led to stays: back on Auto, a thread
			// that was forced is as Auto has it. The load by which the controller puts a plan in effect keeps that plan,
			// unless it is not allowed (below).
			UseStoredPlan(rt);
			rt.allowed_changed = true;
		}
		else if (rt.structure)
		{
			Plan as_plan;
			as_plan.iop_thread = rt.structure->iop;
			as_plan.gs_split = rt.structure->split;
			as_plan.vu1_thread = rt.structure->vu1;
			// A GS split that Auto does not run on the processors of now, or a plan of the controller's that is not allowed
			// any more.
			if (!PlanAllowedBy(as_plan, allowed, rt.classes))
				UseStoredPlan(rt);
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
		rt.record_path.clear();
		rt.record_file.Clear();
		rt.records.clear();
		rt.structure.reset();
		SetDebugHold(false);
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

	bool HasTurn()
	{
		const Runtime& rt = Rt();
		return rt.active && rt.controller.HasTurn();
	}

	bool DoneTrying()
	{
		const Runtime& rt = Rt();
		return !rt.active || rt.controller.DoneTrying();
	}

	void ForgetStoredRecord()
	{
		Runtime& rt = Rt();
		// The writes queued from the old record are done before the file goes, and every later one comes from the empty
		// record: none of the old record comes back. The game is the same, so the file is not read again.
		if (!rt.record_path.empty())
			QueueRecordDelete(rt.record_path);
		rt.record_file.Clear();
		rt.records.clear();
		rt.structure.reset();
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

#ifdef PCSX2_RECOMPILER_TESTS
	void ApplyPlanForTests(const Plan& plan)
	{
		Apply(Rt(), plan);
	}
#endif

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
		ThreadObserver::NoteEeWaits(atw.ee_wait_gs_ratio, atw.ee_wait_vu1_ratio, atw.ee_wait_iop_ratio);
		// The late flag covers the frames since the last sampler window: the longest frame and the sleeping waits'
		// oversleep are taken over the same frames.
		const float longest = PerformanceMetrics::TakeLongestFrameTime(PerformanceMetrics::LongestFrameReader::Placement);
		const std::array<Oversleep, kWaitGroupCount> overslept = TakeOversleep(OversleepReader::Controller);

		// The window was measured under `measured_under`. The plan in effect and the processors it was made for are read
		// together, as the controller judges them together. A layout change or a disturbance's undo below changes the
		// plan in effect, which is read again after them for the controller.
		std::optional<PlanOnHost> view = PlanOnHostInEffect();
		if (!view)
			return;
		const Plan measured_under = view->plan;
		if (LayoutSignature(view->host) != rt.signature)
		{
			// Android moves the app between cpusets as it leaves the foreground and comes back, and the sampler reads the
			// cpuset only at its full windows: back in the foreground, the plan in effect can still be the one made for the
			// background's processors. Planned again with the processors of now first, such a set is not taken up as a new
			// layout, and the classes the controller judges with stay those of the plan in effect.
			Replan();
			view = PlanOnHostInEffect();
			if (!view)
				return;
			if (LayoutSignature(view->host) != rt.signature)
				ChangeLayout(rt, view->host, measured_under);
			// The window ran under a plan made for other processors than the controller's: it measures nothing it can use.
			rt.sampler.ResetLive();
			PublishJson(rt);
			return;
		}

		const auto disturb = [&rt](Disturbance kind) {
			std::optional<ControllerAction> a = rt.controller.OnDisturbance(kind);
			if (!a)
				return;
			// The settings load that changed what is allowed put the stored plan for it in place. The one from before a
			// trial it cut short is not put back over that.
			if (rt.allowed_changed)
				a->kind = ControllerAction::Kind::None;
			Execute(rt, *a);
		};
		if (rt.pending_scene)
		{
			disturb(Disturbance::SceneBreak);
			rt.sampler.ResetLive();
		}
		else if (rt.pending_settings)
		{
			disturb(Disturbance::SettingsChange);
		}
		rt.pending_scene = rt.pending_settings = rt.allowed_changed = false;
		// An undo plans again with the cpuset of now: one that moved meanwhile is the next window's to take up.
		view = PlanOnHostInEffect();
		if (!view || LayoutSignature(view->host) != rt.signature)
			return;
		const Plan& in_effect = view->plan;
		rt.controller.NotePlanInEffect(in_effect);

		// Speed against real time, not against the limiter's target: with the limiter off or at a turbo target a game
		// at real time is at full speed.
		const WindowSpeed speed = ReadWindowSpeed(atw.console_speed_pct, atw.target_speed, VMManager::GetFrameRate());
		ControllerWindow w;
		w.usable = atw.steady && speed.readable;
		w.paced = speed.paced;
		w.seconds = atw.seconds;
		w.speed_pct = speed.speed_pct;
		w.fps = speed.fps;
		w.late = atw.late_frame_ratio > 0.0;
		if (w.usable && w.late && w.paced)
			ThreadObserver::NoteControllerLate();
		w.longest_frame_ms = longest;
		w.overslept = overslept;
		w.ee_rate_lowered = EECycleRate::GetEffective() < EECycleRate::GetConfigured();
		w.ee_rate_changed = EECycleRate::GetTransitionCount() != rt.last_rate_transitions;
		rt.last_rate_transitions = EECycleRate::GetTransitionCount();
		const u64 stall_ns = GSCompileStats::Get(GSCompileStats::GSThreadStallNs);
		w.compile_stall_ms = static_cast<double>(stall_ns - rt.last_compile_stall_ns) * 1e-6;
		rt.last_compile_stall_ns = stall_ns;

		ThreadObserver::WindowRecord rec;
		if (ThreadObserver::LatestWindow(&rec) && rec.seq != rt.last_record_seq && rec.frames > 0)
		{
			rt.last_record_seq = rec.seq;
			if (rec.process_cpu_ms > 0)
			{
				w.cpu_ms_per_frame = rec.process_cpu_ms / static_cast<double>(rec.frames);
				w.cpu_frames = static_cast<double>(rec.frames);
			}

			DemandWindow dw;
			dw.threads = rec.threads;
			dw.seconds = rec.seconds;
			dw.frames = static_cast<double>(rec.frames);
			dw.budget_seconds = speed.budget_seconds;
			dw.ee_wait_gs = atw.ee_wait_gs_ratio;
			dw.ee_wait_vu1 = atw.ee_wait_vu1_ratio;
			dw.ee_wait_iop = atw.ee_wait_iop_ratio;
			dw.ee_cycles = rec.ee_cycles;
			dw.vu1_cycles = rec.vu1_cycles;
			dw.iop_cycles = rec.iop_cycles;
			w.demand = rt.model.Observe(dw, measured_under);
			w.guest = GuestLoad{static_cast<double>(rec.gs_prims) / static_cast<double>(rec.frames),
				static_cast<double>(rec.vu1_programs) / static_cast<double>(rec.frames)};
		}

		ControllerContext ctx;
		ctx.host = CorrectedHost(view->host, rt.model);
		ctx.limits = rt.allowed;
		ctx.in_effect = in_effect;
		ctx.waits_settable = true;
		ctx.iop_database_start = rt.allowed.iop_thread == Choice::Free && rt.auto_start.iop_thread;
		// The EE governor holds nobody: it is the last resort and waits for the others (EECycleRateEligibility::others_first).
		ctx.held = s_debug_hold.load(std::memory_order_relaxed) || AutoTune::IsMeasuring();
		ctx.lever_tuner = AutoTune::IsActive();
		ctx.lever_diagnoses = AutoTune::Diagnoses();

		Execute(rt, rt.controller.OnWindow(w, ctx));
		if (!rt.had_turn && rt.controller.HasTurn())
		{
			// Once a session: the turn follows the speed window by window, and the debug socket shows it live.
			Console.WriteLn("Placement: a thread switch to try or a pair of looks in flight; the EE cycle rate and auto-tune wait for it");
			rt.had_turn = true;
		}
		PublishJson(rt);
	}
} // namespace Placement
