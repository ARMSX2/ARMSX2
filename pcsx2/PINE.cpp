// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "BuildVersion.h"
#include "Achievements.h"
#include "Common.h"
#include "Host.h"
#include "Elfheader.h"
#include "GS.h"
#include "GS/GSDumpBundle.h"
#include "GS/GSHostOverlay.h"
#include "GS/GSPerfMon.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "ImGui/FullscreenUIShot.h"
#include "MTGS.h"
#include "PerformanceMetrics.h"
#include "Placement/ThreadObserver.h"
#include "SaveState.h"
#include "SIO/Pad/PadScript.h"
#include "PINE.h"
#include "VMManager.h"
#include "PineWire.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PineSession.h"
#include "common/ScopedGuard.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/FPControl.h"
#include "common/MemorySettingsInterface.h"
#include "common/SettingsInterface.h"
#include "common/SettingsWrapper.h"
#include "common/Threading.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <memory>
#include <mutex>
#include <thread>

#include "fmt/format.h"

#ifdef _WIN32
#include "common/RedtapeWindows.h"
#include <WinSock2.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#define PINE_EMULATOR_NAME "pcsx2"

// Which socket family PINE listens on is a property of the host, not of the protocol: the wire
// format below is identical either way, and reference clients already speak both because Windows
// has always needed TCP.
//
// Android joins Windows on the TCP side for a different reason. A Unix socket needs a path both
// sides can name, and Android gives us nowhere to put one: there is no /tmp, XDG_RUNTIME_DIR is
// unset, so the existing code would fall back to binding "/tmp/pcsx2.sock" and simply fail. The
// writable directories that do exist are all app-private, and every plausible client -- adb, a
// shell, another app -- runs under a different uid, so a socket placed there binds successfully
// and then admits nobody. Loopback TCP is the transport Android actually supports reaching into:
// "adb forward" bridges a device port to the workstation, which is what makes a handheld
// debuggable from a desk at all.
#if defined(_WIN32) || defined(__ANDROID__)
#define PINE_TCP_TRANSPORT 1
#endif

// sockaddr_in and htons()/htonl(). Windows already has them via WinSock2.h above; the POSIX
// spelling lives in headers the Unix-socket path never needed, so it is pulled in only here.
#if defined(PINE_TCP_TRANSPORT) && !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#endif

// The TCP setup below is now shared, so its failure comparisons have to be too. Winsock spells
// these as named constants and POSIX returns -1 from both socket() and bind(); neither name
// exists on the other platform.
#ifdef _WIN32
#define PINE_INVALID_SOCKET INVALID_SOCKET
#define PINE_SOCKET_ERROR SOCKET_ERROR
#else
#define PINE_INVALID_SOCKET (-1)
#define PINE_SOCKET_ERROR (-1)
#endif

#ifdef _WIN32

static bool InitializeWinsock()
{
	static bool initialized = false;
	if (initialized)
		return true;

	WSADATA wsa = {};
	if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
		return false;

	initialized = true;
	std::atexit([]() { WSACleanup(); });
	return true;
}

#endif

namespace PINEServer
{
	using namespace PineWire;
	using namespace std::chrono_literals;

	static std::thread s_thread;
	static int s_slot;
	static std::atomic_bool s_end{true};
#ifdef _WIN32
	using Socket = SOCKET;
#else
	using Socket = int;
#endif
	static Socket s_sock = PINE_INVALID_SOCKET;
#ifndef PINE_TCP_TRANSPORT
	static std::string s_socket_name;
#endif

	static_assert(MsgUIScreenshot == FullscreenUIShot::OpScreenshot && MsgUIOpenPage == FullscreenUIShot::OpOpenPage &&
				  MsgUIWaitFrames == FullscreenUIShot::OpWaitFrames);

	// The save-state error callback is destroyed on success too. Keep the grant busy until
	// the worker drops its last copy, including when a queue is discarded during shutdown.
	struct Deferred
	{
		~Deferred() { PineDebug::EndDeferred(); }
	};

	/**
	 * What BuildStatsJson reads on the GS thread: the texture cache's memory and the device's name and driver.
	 * Written by the GS thread, read by the CPU thread, under `mutex`.
	 */
	struct GSThreadStats
	{
		std::mutex mutex;
		bool have = false;
		std::string gs_memory;
		std::string device_name;
		std::string driver_info;
		/// A refresh is queued and has not run yet.
		std::atomic<bool> pending{false};
	};
	static GSThreadStats s_gs_stats;

	/// On the GS thread.
	static void SampleGSThreadStats()
	{
		SmallString memory;
		GSgetMemoryStats(memory);
		std::string name, info;
		if (g_gs_device)
		{
			name = g_gs_device->GetName();
			info = g_gs_device->GetDriverInfo();
		}
		std::unique_lock lock(s_gs_stats.mutex);
		s_gs_stats.gs_memory.assign(memory.view());
		s_gs_stats.device_name = std::move(name);
		s_gs_stats.driver_info = std::move(info);
		s_gs_stats.have = true;
		s_gs_stats.pending.store(false, std::memory_order_release);
	}

	/**
	 * Builds the host-side statistics document. Called on the CPU thread.
	 *
	 * Legacy performance counters are approximate. The GS thread can advance
	 * PerformanceMetrics and g_perfmon between reads, so clients cannot use
	 * them as a stopped debugger snapshot. GSgetStats/GSgetMemoryStats are unsafe
	 * here: they dereference g_texture_cache and g_gs_device, which are GS-thread
	 * owned, so the texture-cache memory figures are gathered via RunOnGSThread.
	 */
	static std::string BuildStatsJson()
	{
		// Device identity is the axis nearly every mobile GPU bug turns on, so a stats
		// blob without it is not attributable to a driver. Adreno tiers run drivers
		// (Mesa Turnip vs Qualcomm proprietary) that behave oppositely for fbfetch and
		// push descriptors, so the driver string matters more than the device name.
		std::string gs_memory, device_name, driver_info;
		if (MTGS::IsOpen())
		{
			// Only the first query drains the queue. Subsequent queries return the last sample
			// and request a refresh without stalling emulation.
			bool have;
			{
				std::unique_lock lock(s_gs_stats.mutex);
				have = s_gs_stats.have;
			}
			if (!have)
			{
				MTGS::RunOnGSThread(SampleGSThreadStats);
				MTGS::WaitGS(false);
			}
			else if (!s_gs_stats.pending.exchange(true, std::memory_order_acq_rel))
			{
				if (PineDebug::BeginDeferred())
				{
					MTGS::RunOnGSThread([job = std::make_shared<Deferred>()]() { SampleGSThreadStats(); });
				}
				else
					s_gs_stats.pending.store(false, std::memory_order_release);
			}
			std::unique_lock lock(s_gs_stats.mutex);
			gs_memory = s_gs_stats.gs_memory;
			device_name = s_gs_stats.device_name;
			driver_info = s_gs_stats.driver_info;
		}
		else
		{
			// The next renderer may be another device.
			std::unique_lock lock(s_gs_stats.mutex);
			s_gs_stats.have = false;
			s_gs_stats.pending.store(false, std::memory_order_release);
		}
		// Newlines and quotes would break the JSON; GetDriverInfo() is multi-line on Vulkan.
		const auto sanitize = [](std::string& s) {
			for (char& c : s)
			{
				if (c == '\n' || c == '\r' || c == '\t')
					c = ' ';
				else if (c == '"' || c == '\\')
					c = '\'';
			}
		};
		sanitize(device_name);
		sanitize(driver_info);

		const auto counter = [](GSPerfMon::counter_t c) { return g_perfmon.Get(c); };

		std::string host_overlay;
#ifdef ENABLE_KOTLIN_UI
		// Neither moves while the overlay is hidden: a frame then has no call into the frontend.
		const GSHostOverlay::Counters overlay = GSHostOverlay::GetCounters();
		host_overlay = fmt::format("\"overlay_visible\":{},\"overlay_frames\":{},\"overlay_client_calls\":{},",
			GSHostOverlay::IsVisible() ? "true" : "false", overlay.frames, overlay.client_calls);
#endif

		return fmt::format(
			"{{{}"
			"\"fps\":{:.3f},\"internal_fps\":{:.3f},\"speed\":{:.3f},\"followed_rate\":{:.5f},"
			"\"frame_ms_avg\":{:.3f},\"frame_ms_min\":{:.3f},\"frame_ms_max\":{:.3f},"
			"\"cpu_thread_pct\":{:.3f},\"cpu_thread_ms\":{:.3f},"
			"\"gs_thread_pct\":{:.3f},\"gs_thread_ms\":{:.3f},"
			"\"gs_back_thread_pct\":{:.3f},\"gs_back_thread_ms\":{:.3f},"
			"\"vu_thread_pct\":{:.3f},\"vu_thread_ms\":{:.3f},"
			"\"iop_thread_pct\":{:.3f},\"iop_thread_ms\":{:.3f},"
			"\"gpu_pct\":{:.3f},\"gpu_ms_avg\":{:.3f},\"gpu_ms_last\":{:.3f},"
			"\"gpu_vs_invocations\":{:.0f},\"gpu_ps_invocations\":{:.0f},"
			"\"prims\":{:.1f},\"draws\":{:.1f},\"draw_calls\":{:.1f},"
			"\"render_passes\":{:.1f},\"barriers\":{:.1f},\"readbacks\":{:.1f},"
			"\"texture_copies\":{:.1f},\"texture_uploads\":{:.1f},"
			"\"draw_calls_rov\":{:.1f},\"barriers_rov\":{:.1f},\"texture_copies_rov\":{:.1f},"
			"\"tc_source_hit\":{:.1f},\"tc_source_miss\":{:.1f},"
			"\"tc_target_hit\":{:.1f},\"tc_target_miss\":{:.1f},"
			"\"hash_cache_hit\":{:.1f},\"hash_cache_miss\":{:.1f},"
			"\"gs_memory\":\"{}\",\"frame_number\":{},\"gs_front_parser\":{},"
			"\"renderer\":\"{}\",\"device_name\":\"{}\",\"driver_info\":\"{}\""
			"}}",
			host_overlay,
			PerformanceMetrics::GetFPS(), PerformanceMetrics::GetInternalFPS(), PerformanceMetrics::GetSpeed(), VMManager::GetFollowedRate(),
			PerformanceMetrics::GetAverageFrameTime(), PerformanceMetrics::GetMinimumFrameTime(),
			PerformanceMetrics::GetMaximumFrameTime(),
			PerformanceMetrics::GetCPUThreadUsage(), PerformanceMetrics::GetCPUThreadAverageTime(),
			PerformanceMetrics::GetGSThreadUsage(), PerformanceMetrics::GetGSThreadAverageTime(),
			// Zero unless GS multi-threading is on. gs_thread_* is the MTGS thread only,
			// so under the split the two have to be read together to see the GS cost.
			PerformanceMetrics::GetGSBackThreadUsage(), PerformanceMetrics::GetGSBackThreadAverageTime(),
			PerformanceMetrics::GetVUThreadUsage(), PerformanceMetrics::GetVUThreadAverageTime(),
			// Zero unless the IOP runs on its own thread beside the EE.
			PerformanceMetrics::GetIOPThreadUsage(), PerformanceMetrics::GetIOPThreadAverageTime(),
			PerformanceMetrics::GetGPUUsage(), PerformanceMetrics::GetGPUAverageTime(),
			PerformanceMetrics::GetLastGPUTime(),
			PerformanceMetrics::GetGPUAverageVSInvocations(), PerformanceMetrics::GetGPUAveragePSInvocations(),
			counter(GSPerfMon::Prim), counter(GSPerfMon::Draw), counter(GSPerfMon::DrawCalls),
			counter(GSPerfMon::RenderPasses), counter(GSPerfMon::Barriers), counter(GSPerfMon::Readbacks),
			counter(GSPerfMon::TextureCopies), counter(GSPerfMon::TextureUploads),
			counter(GSPerfMon::DrawCallsROV), counter(GSPerfMon::BarriersROV), counter(GSPerfMon::TextureCopiesROV),
			counter(GSPerfMon::TCSourceHit), counter(GSPerfMon::TCSourceMiss),
			counter(GSPerfMon::TCTargetHit), counter(GSPerfMon::TCTargetMiss),
			counter(GSPerfMon::HashCacheHit), counter(GSPerfMon::HashCacheMiss),
			// Whether the two-object split actually engaged, which the BackThreadMode setting
			// alone does not tell you -- it downgrades to lockstep on an unsupported config.
			// True is also what makes gs_back_thread_* worth reading next to gs_thread_*.
			gs_memory, PerformanceMetrics::GetFrameNumber(), GSHasFrontParser() ? "true" : "false",
			Pcsx2Config::GSOptions::GetRendererName(EmuConfig.GS.Renderer), device_name, driver_info);
	}

	/**
	 * Escapes a string for embedding in a JSON string literal. Only paths go through this
	 * -- a Windows path is full of backslashes, which would otherwise leave the reply
	 * unparseable. BuildStatsJson's sanitizer is a different job: it flattens driver blurb
	 * that is allowed to lose fidelity, whereas a path the client is about to open is not.
	 */
	static std::string JsonEscape(const std::string_view str)
	{
		std::string out;
		out.reserve(str.size());
		for (const char c : str)
		{
			if (c == '"' || c == '\\')
				out.push_back('\\');
			out.push_back(c);
		}
		return out;
	}

	static std::string PadErrorJson(std::string_view error)
	{
		return fmt::format("{{\"ok\":false,\"error\":\"{}\"}}", JsonEscape(error));
	}

	/**
	 * MsgPadScript after its header: starts or stops a script. Returns the reply.
	 */
	static std::string HandlePadScript(u8 action, u8 source, std::string data)
	{
		if (action == 0)
		{
			PadScript::StopScript();
			return "{\"ok\":true}";
		}
		if (action > 2 || source > 1)
			return PadErrorJson("bad action or source");

		std::string text;
		if (source == 1)
		{
			std::optional<std::string> contents = FileSystem::ReadFileToString(data.c_str());
			if (!contents.has_value())
				return PadErrorJson(fmt::format("cannot read '{}'", data));
			text = std::move(*contents);
		}
		else
		{
			text = std::move(data);
		}

		std::vector<PadScript::Event> events;
		std::string error;
		if (!PadScript::ParseScript(text, &events, &error))
		{
			// Diagnostics may contain entire tokens. A path supplied by a peer
			// must not turn the script parser into a file reader.
			if (source == 1)
				return PadErrorJson("invalid pad script file");
			return PadErrorJson(error);
		}

		const size_t count = events.size();
		const u32 last_frame = events.empty() ? 0 : events.back().frame;
		PadScript::StartScript(std::move(events), action == 2);
		return fmt::format("{{\"ok\":true,\"events\":{},\"last_frame\":{},\"start\":\"{}\"}}", count, last_frame,
			action == 2 ? "savestate load" : "next vsync");
	}

	/**
	 * Reports what a setting is actually running as, which on any game carrying GameDB fixes is
	 * NOT what the INI says: applyGSHardwareFixes runs after the settings load and rewrites
	 * EmuConfig in memory without ever touching the file. Reading the persisted value alone gets
	 * you told that autoflush is off while the renderer is running it at 2.
	 *
	 * The measurement hazard is worse than the confusion. A settings A/B that writes a key to
	 * "off" measures the GameDB value in BOTH arms -- because GameDB re-applies it after every
	 * settings load -- while the two arms report different settings. That is a wrong answer with
	 * no symptom, on exactly the titles worth investigating.
	 *
	 * Effective values come from serialising the live EmuConfig back out through the same wrapper
	 * that writes the INI, so they land under the identical section/key names the caller already
	 * uses. Game-only settings excluded from global saves need an explicit entry.
	 *
	 * `known` false means the key is not part of Pcsx2Config at all -- EnableFastBoot, the UI
	 * section, anything host-side. That is not an error: it says the persisted value is the whole
	 * truth for that key, which is worth telling apart from "both agree".
	 *
	 * `differs` is deliberately a claim about the two STRINGS and not about the cause. Something
	 * mutated the config after it was loaded -- a GameDB fix, safe-mode masking, or a settings
	 * layer this query does not read -- and which one it was is not knowable from here. Naming it
	 * "overridden" would be inventing the reason.
	 */
	static std::string BuildEffectiveSettingJson(const std::string& section, const std::string& key)
	{
		MemorySettingsInterface effective_si;
		{
			// Serialise a copy, so nothing the wrapper does can reach the live config. The FPCR
			// backup matches every other Pcsx2Config round-trip in the tree: the struct carries FP
			// control state, and this runs on the CPU thread, whose FPCR is its own to restore.
			FPControlRegisterBackup fpcr_backup(FPControlRegister::GetDefault());
			Pcsx2Config snapshot = EmuConfig;
			SettingsSaveWrapper wrapper(effective_si);
			snapshot.LoadSave(wrapper);

			// Per-game pacing is resolved from the disc and the game layer.
			// LoadSave omits it so a global save cannot pin the game's default.
			effective_si.SetBoolValue("EmuCore/Speedhacks", "DynamicPacing", snapshot.Speedhacks.DynamicPacing);
		}

		std::string effective;
		const bool known = effective_si.GetStringValue(section.c_str(), key.c_str(), &effective);

		std::string persisted;
		{
			auto lock = Host::GetSettingsLock();
			persisted = Host::GetSettingsInterface()->GetStringValue(section.c_str(), key.c_str(), "");
		}

		// An unpersisted key reads back empty, which means "never written", not "set to empty".
		// Counting that as a difference would flag most of the config the moment anyone asked,
		// since the INI only stores what has been changed away from its default.
		const bool differs = known && !persisted.empty() && persisted != effective;

		return fmt::format(
			"{{\"section\":\"{}\",\"key\":\"{}\",\"effective\":\"{}\",\"persisted\":\"{}\","
			"\"known\":{},\"differs\":{}}}",
			JsonEscape(section), JsonEscape(key), JsonEscape(effective), JsonEscape(persisted),
			known ? "true" : "false", differs ? "true" : "false");
	}

	/**
	 * Queues a GS dump of the next `frames` frames, or stops a dump already recording when
	 * `frames` is zero -- the same pair of actions the GSDumpMultiFrame hotkey binds to press
	 * and release. `path` may be empty for the usual auto-named file under the snapshots
	 * folder. Returns false only if there is no GS to dump, which fails the command.
	 *
	 * The reply describes the request, not a finished file. The dump is opened on the next
	 * VSync and a multi-frame dump is closed some frames after that, so a client that waits
	 * for the file has to keep the VM running or step it with MsgFrameAdvance -- a paused VM
	 * never reaches the VSync that writes anything. `path` is the dump's zip, which holds the
	 * dump, its driver report and its screenshot. It is written when the dump closes and
	 * appears whole, so the file existing means the dump is finished.
	 *
	 * `queued` false carries a `reason`, because both ways a request can be turned away are
	 * served commands that quietly did nothing rather than socket-level failures. The reasons
	 * are not symmetric: "snapshot pending" is a request that arrived between another one and
	 * the VSync servicing it, and retrying a frame later works. "already recording" is a
	 * refusal -- the snapshot path creates a dump only when none exists, so a second request
	 * would take a screenshot and write no dump. Handing back a path for a file that will never
	 * appear is the worst of the available answers, so stop the running dump first if you mean
	 * to. (Refusing here also predates the fix for the truncation that used to follow: the
	 * request and the recording shared a frame counter, so a second one cut the first short.
	 * They are separate fields now -- see GSSnapshotPolicy.h -- and the refusal stands on the
	 * unanswerable-path argument alone.)
	 */
	static bool QueueGSDump(u32 frames, std::string path, std::string* reply)
	{
		if (!MTGS::IsOpen())
			return false;

		// QueueSnapshot honours a caller-supplied path only when it ends in .png, which it
		// strips to get the base name shared by the screenshot and the dump; anything else is
		// silently discarded in favour of an auto-named file in the snapshots folder. Silence
		// is the wrong failure for a scripted client -- it writes somewhere the script never
		// looks -- so meet that contract here instead. Drop a dump or image suffix if the
		// caller spelled one out, so naming the file you want does not earn you a doubled
		// extension, and let what is left be the base name.
		if (!path.empty())
		{
			for (const std::string_view suffix : {".gs.zip", ".gs.zst", ".gs.xz", ".gs", ".png"})
			{
				if (StringUtil::EndsWithNoCase(path, suffix))
				{
					path.erase(path.size() - suffix.size());
					break;
				}
			}
		}

		bool queued = false, stopped = false;
		std::string base;
		const char* reason = "";

		MTGS::RunOnGSThread([&]() {
			if (frames == 0)
			{
				GSStopGSDump();
				stopped = true;
				return;
			}

			if (GSIsDumpRecording())
			{
				reason = "already recording";
				return;
			}

			// Resolve the auto-name here rather than leaving it to QueueSnapshot, so the
			// reply can name the exact file the client is about to wait for.
			base = path.empty() ? GSGetBaseSnapshotFilename() : path;
			queued = GSQueueSnapshot(base + ".png", frames);
			if (!queued)
			{
				reason = "snapshot pending";
				return;
			}
		});
		MTGS::WaitGS(false);
		*reply = fmt::format(
			"{{\"queued\":{},\"stopped\":{},\"frames\":{},\"path\":\"{}\",\"reason\":\"{}\"}}",
			queued ? "true" : "false", stopped ? "true" : "false", frames,
			queued ? JsonEscape(GSDumpBundle::ZipPath(base)) : std::string(), reason);
		return true;
	}

	static std::string_view VersionString()
	{
		static const std::string version = fmt::format("ARMSX2 {}", BuildVersion::GitRev);
		return version;
	}

	static bool AppendString(Bytes& out, std::string_view text)
	{
		if (MaxReply - out.size() < 5 || text.size() > MaxReply - out.size() - 5)
			return false;
		Append(out, text.size() + 1, 4);
		out.insert(out.end(), text.begin(), text.end());
		out.push_back(0);
		return true;
	}

	static bool UICommand(const Command& cmd, Bytes& out, const std::function<bool()>& cancelled = {})
	{
		std::string reply;
		u32 consumed;
		return FullscreenUIShot::HandlePineCommand(cmd.op, cmd.args.data(), static_cast<u32>(cmd.args.size()), &consumed, &reply, cancelled) &&
		       consumed == cmd.args.size() && AppendString(out, reply);
	}

	// CPU thread, except for the static version query and waits for UI frames.
	static bool LegacyCommand(const Command& cmd, Bytes& out)
	{
		switch (cmd.op)
		{
			case MsgVersion:
				return AppendString(out, VersionString());
			case MsgSaveState:
			{
				if (!VMManager::HasValidVM() || !PineDebug::BeginDeferred())
					return false;
				const u32 slot = cmd.number;
				VMManager::SaveStateToSlot(slot, true, [slot, job = std::make_shared<Deferred>()](const std::string& error) {
					SaveState_ReportSaveErrorOSD(error, slot);
				});
				return true;
			}
			case MsgLoadState:
			{
				if (!VMManager::HasValidVM())
					return false;
				Error error;
				if (!VMManager::LoadStateFromSlot(cmd.number, false, &error))
					SaveState_ReportLoadErrorOSD(error.GetDescription(), cmd.number, false);
				return true;
			}
			case MsgTitle:
				return VMManager::HasValidVM() && AppendString(out, VMManager::GetTitle(false));
			case MsgID:
				return VMManager::HasValidVM() && AppendString(out, VMManager::GetDiscSerial());
			case MsgUUID:
				return VMManager::HasValidVM() && AppendString(out, fmt::format("{:08x}", VMManager::GetDiscCRC()));
			case MsgGameVersion:
				return VMManager::HasValidVM() && AppendString(out, VMManager::GetDiscVersion());
			case MsgStatus:
			{
				if (MaxReply - out.size() < 4)
					return false;
				const VMState state = VMManager::GetState();
				Append(out, state == VMState::Running ? 0 : state == VMState::Paused ? 1 :
																					   2,
					4);
				return true;
			}
			case MsgGetStats:
				return AppendString(out, BuildStatsJson());
			case MsgGetSetting:
			case MsgGetEffectiveSetting:
			case MsgSetSetting:
			{
				const std::string section(cmd.text[0]), key(cmd.text[1]);
				if (cmd.op == MsgGetEffectiveSetting)
					return AppendString(out, BuildEffectiveSettingJson(section, key));
				if (cmd.op == MsgGetSetting)
				{
					auto lock = Host::GetSettingsLock();
					return AppendString(out, Host::GetSettingsInterface()->GetStringValue(section.c_str(), key.c_str(), ""));
				}
				const bool restart = Pcsx2Config::GSOptions::IsRestartOption(key.c_str());
				if (!AppendString(out, fmt::format("{{\"restart_required\":{}}}", restart)))
					return false;
				Host::SetBaseStringSettingValue(section.c_str(), key.c_str(), std::string(cmd.text[2]).c_str());
				Host::CommitBaseSettingChanges();
				VMManager::ApplySettings();
				return true;
			}
			case MsgFrameAdvance:
				if (!VMManager::HasValidVM())
					return false;
				VMManager::FrameAdvance(1);
				return true;
			case MsgGSDump:
			{
				std::string reply;
				return VMManager::HasValidVM() && QueueGSDump(cmd.number, std::string(cmd.text[0]), &reply) && AppendString(out, reply);
			}
			case MsgUIScreenshot:
			case MsgUIOpenPage:
				return UICommand(cmd, out);
			case MsgPadSet:
			{
				u8 pad;
				std::optional<PadScript::PadFrame> state;
				std::string error;
				if (!PadScript::ParsePadCommand(cmd.text[0], &pad, &state, &error))
					return AppendString(out, PadErrorJson(error));
				PadScript::SetPad(pad, state);
				return AppendString(out, "{\"ok\":true}");
			}
			case MsgPadScript:
				return AppendString(out, HandlePadScript(cmd.action, cmd.source, std::string(cmd.text[0])));
			case MsgPadRecord:
			{
				if (!cmd.action)
					return AppendString(out, PadScript::StopRecording());
				if (cmd.action > 2 || cmd.text[0].empty())
					return AppendString(out, PadErrorJson("bad action, or no path"));
				std::string error;
				if (!PadScript::StartRecording(std::string(cmd.text[0]), cmd.source, cmd.action == 2, &error))
					return AppendString(out, PadErrorJson(error));
				return AppendString(out, fmt::format("{{\"ok\":true,\"path\":\"{}\",\"start\":\"{}\"}}", JsonEscape(cmd.text[0]),
											 cmd.action == 2 ? "savestate load" : "next vsync"));
			}
			case MsgPadStatus:
				return AppendString(out, PadScript::StatusJson());
			case MsgPlacement:
				return AppendString(out, ThreadObserver::HandleCommand(cmd.text[0]));
			default:
				return false;
		}
	}

	struct Batch
	{
		Bytes input;
		Packet packet;
		uint64_t generation;
		Bytes output = Bytes(5);

		~Batch() { PineDebug::EndLegacy(); }

		bool Execute(size_t first, size_t end)
		{
			const auto& commands = packet.commands;
			while (first < end)
			{
				if (s_end.load() || PineDebug::Generation() != generation || Achievements::IsHardcoreModeActive())
					return false;
				if (commands[first].op > MsgWrite64)
				{
					const auto& command = commands[first++];
					if (!LegacyCommand(command, output))
						return false;
					// The synchronous load invalidates other queued work, not its own suffix.
					if (command.op == MsgLoadState)
						generation = PineDebug::Generation();
					continue;
				}
				if (!PineDebug::BeginMemoryBatch())
					return false;
				ScopedGuard release([] { PineDebug::EndMemoryBatch(); });
				do
				{
					const Command& cmd = commands[first++];
					const bool write = cmd.op >= MsgWrite8;
					uint64_t value = cmd.value;
					if (!PineDebug::LegacyMemory(cmd.number, cmd.Width(), write, value))
						value = 0; // Legacy faults read as zero and writes have no reply.
					if (!write)
					{
						if (MaxReply - output.size() < cmd.Width())
							return false;
						Append(output, value, cmd.Width());
					}
				} while (first < end && commands[first].op <= MsgWrite64);
			}
			return true;
		}
	};

	static bool Disconnected(Socket socket)
	{
#ifdef _WIN32
		WSAPOLLFD fd = {socket, POLLRDNORM, 0};
		const int status = WSAPoll(&fd, 1, 0);
#else
		pollfd fd = {socket, POLLIN, 0};
		const int status = poll(&fd, 1, 0);
#endif
		return status > 0 && (fd.revents & (POLLERR | POLLHUP | POLLNVAL));
	}

	static bool DispatchLegacy(Socket socket, const std::shared_ptr<Batch>& batch)
	{
		const auto& commands = batch->packet.commands;
		const auto cancelled = [socket, &batch]() {
			return s_end.load() || batch->generation != PineDebug::Generation() || Disconnected(socket);
		};
		size_t first = 0;
		while (first < commands.size())
		{
			// Waiting here leaves the CPU free to present those frames.
			if (commands[first].op == MsgUIWaitFrames)
			{
				if (cancelled() || !UICommand(commands[first++], batch->output, cancelled) || cancelled())
					return false;
				continue;
			}
			size_t end = first + 1;
			while (end < commands.size() && commands[end].op != MsgUIWaitFrames)
				++end;

			// CPU shutdown can join this peer while an item is still queued or even during
			// ApplySettings(). A weak reference cancels unstarted work. A running callback
			// owns the bytes and the admission until it returns.
			auto done = std::make_shared<std::promise<bool>>();
			auto result = done->get_future();
			VMManager::RunAtExecutionBoundary([weak = std::weak_ptr(batch), done, first, end]() {
				auto work = weak.lock();
				const bool ok = work && work->Execute(first, end);
				work.reset();
				done->set_value(ok);
			});
			while (result.wait_for(20ms) != std::future_status::ready)
			{
				if (s_end.load() || Disconnected(socket))
					return false;
			}
			if (!result.get())
				return false;
			first = end;
		}
		return true;
	}

	static Bytes Dispatch(Socket socket, uint64_t peer, Bytes input)
	{
		auto packet = Decode(input, VersionString().size());
		if (!packet)
			return Failure();
		if (!packet->json.empty())
#ifdef ENABLE_PINE_DEBUGGER
			return DebugReply(PineDebug::Request(peer, packet->json));
#else
			return Failure();
#endif

		Bytes reply(5);
		if (packet->only_version)
		{
			for (const auto& cmd : packet->commands)
			{
				if (!LegacyCommand(cmd, reply))
					return Failure();
			}
		}
		else
		{
			const uint64_t generation = PineDebug::Generation();
			if (!PineDebug::BeginLegacy(packet->mutating))
				return Failure();
			auto batch = std::make_shared<Batch>();
			batch->generation = generation;
			batch->input = std::move(input);
			batch->packet = std::move(*packet);
			if (!DispatchLegacy(socket, batch))
				return Failure();
			reply = std::move(batch->output);
		}
		for (unsigned i = 0; i < 4; ++i)
			reply[i] = static_cast<u8>(reply.size() >> (8 * i));
		return reply;
	}

	static void Close(Socket socket)
	{
#ifdef _WIN32
		closesocket(socket);
#else
		close(socket);
#endif
	}

	static bool Configure(Socket socket)
	{
#ifdef _WIN32
		u_long nonblocking = 1;
		return ioctlsocket(socket, FIONBIO, &nonblocking) == 0;
#else
#ifdef __APPLE__
		const int nosigpipe = 1;
		if (setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &nosigpipe, sizeof(nosigpipe)) != 0)
			return false;
#endif
		const int flags = fcntl(socket, F_GETFL);
		return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0 &&
		       fcntl(socket, F_SETFD, FD_CLOEXEC) == 0;
#endif
	}

	static bool Retry()
	{
#ifdef _WIN32
		const int error = WSAGetLastError();
		return error == WSAEWOULDBLOCK || error == WSAEINTR;
#else
		return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
	}

	static int Poll(Socket socket, bool writing, int timeout = 100)
	{
#ifdef _WIN32
		WSAPOLLFD fd = {socket, static_cast<short>(writing ? POLLWRNORM : POLLRDNORM), 0};
		return WSAPoll(&fd, 1, timeout);
#else
		pollfd fd = {socket, static_cast<short>(writing ? POLLOUT : POLLIN), 0};
		return poll(&fd, 1, timeout);
#endif
	}

	using Clock = std::chrono::steady_clock;

	// Read exactly one header and its declared body. A partial frame has a single
	// deadline, so trickling more bytes cannot extend it.
	static bool Transfer(Socket socket, std::span<u8> bytes, bool writing, Clock::time_point& deadline, bool idle = false)
	{
		while (!bytes.empty())
		{
			const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
			if (s_end.load() || remaining <= 0ms)
				return false;
			const int ready = Poll(socket, writing, static_cast<int>(std::min(remaining, 100ms).count()));
			if (ready == 0 || (ready < 0 && Retry()))
				continue;
			if (ready < 0)
				return false;
#ifdef MSG_NOSIGNAL
			constexpr int flags = MSG_NOSIGNAL;
#else
			constexpr int flags = 0;
#endif
			char* data = reinterpret_cast<char*>(bytes.data());
			const int length = static_cast<int>(bytes.size());
			const auto count = writing ? send(socket, data, length, flags) : recv(socket, data, length, 0);
			if (count < 0 && Retry())
				continue;
			if (count <= 0)
				return false;
			if (idle)
			{
				deadline = Clock::now() + 5s;
				idle = false;
			}
			bytes = bytes.subspan(static_cast<size_t>(count));
		}
		return true;
	}

	static void ClientLoop(Socket socket, uint64_t peer, bool reserved)
	{
		Threading::SetNameOfCurrentThread("PINE Client");
		bool first = true;
		while (!s_end.load())
		{
			std::array<u8, 4> header;
			// A reserved connection gets one second for the entire initial frame.
			auto deadline = Clock::now() + (reserved ? (first ? 1s : 30s) : (first ? 5s : 5min));
			if (!Transfer(socket, header, false, deadline, !reserved || !first))
				break;
			first = false;
			const uint64_t length = Read(header);
			if (length < 4 || length > MaxRequest || (reserved && (length < 7 || length > 6 + MaxJson)))
				break;
			Bytes input(length - 4);
			if (!Transfer(socket, input, false, deadline) || (reserved && input.front() != MsgDebug))
				break;

			Bytes reply = Dispatch(socket, peer, std::move(input));
			deadline = Clock::now() + 2s;
			if (!Transfer(socket, reply, true, deadline))
				break;
#ifdef ENABLE_PINE_DEBUGGER
			if (reserved && !PineDebug::Authenticated(peer))
				break;
#endif
		}
#ifdef ENABLE_PINE_DEBUGGER
		PineDebug::Disconnect(peer);
#endif
		Close(socket);
	}

	static void MainLoop()
	{
		Threading::SetNameOfCurrentThread("PINE Server");
		struct Client
		{
			std::thread thread;
			std::atomic_bool finished{true};
		};
#ifdef ENABLE_PINE_DEBUGGER
		std::array<Client, PineDebug::StandardConnections + PineDebug::ControlConnections> clients;
#else
		std::array<Client, PineDebug::StandardConnections> clients;
#endif
		static uint64_t next_id = 1;
#ifdef ENABLE_PINE_DEBUGGER
		auto tick = Clock::now();
#endif
		while (!s_end.load())
		{
#ifdef ENABLE_PINE_DEBUGGER
			if (Clock::now() >= tick)
			{
				PineDebug::Tick();
				tick = Clock::now() + 100ms;
			}
#endif
			if (Poll(s_sock, false) <= 0)
				continue;
			const Socket socket = accept(s_sock, nullptr, nullptr);
			if (socket == PINE_INVALID_SOCKET)
				continue;
			auto slot = std::find_if(clients.begin(), clients.end(), [](const Client& client) { return client.finished.load(); });
			// Keep the existing pool intact even when all peers are in mid-packet.
			// Allocate overflow workers only for a staged grant or an active controller.
			const bool reserved = slot >= clients.begin() + PineDebug::StandardConnections;
#ifdef ENABLE_PINE_DEBUGGER
			if (reserved && slot != clients.end() && !PineDebug::CanAuthenticate())
				slot = clients.end();
#endif
			if (slot == clients.end() || !Configure(socket))
			{
				Close(socket);
				continue;
			}
			if (slot->thread.joinable())
				slot->thread.join();
			slot->finished.store(false);
			slot->thread = std::thread([socket, slot, reserved, peer = next_id++]() {
				ClientLoop(socket, peer, reserved);
				slot->finished.store(true);
			});
		}
		for (Client& client : clients)
		{
			if (client.thread.joinable())
				client.thread.join();
		}
	}
} // namespace PINEServer

bool PINEServer::Initialize(int slot)
{
	if (IsInitialized())
		return false;
	s_slot = slot;

#ifdef _WIN32
	if (!InitializeWinsock())
	{
		Console.WriteLn(Color_Red, "PINE: Cannot initialize winsock! Shutting down...");
		Deinitialize();
		return false;
	}
#endif

#ifdef PINE_TCP_TRANSPORT
	s_sock = socket(AF_INET, SOCK_STREAM, 0);
	if ((s_sock == PINE_INVALID_SOCKET) || slot <= 0 || slot > 65535)
	{
		Console.WriteLn(Color_Red, "PINE: Cannot open socket! Shutting down...");
		Deinitialize();
		return false;
	}

	// A listener that survives its own process is worse than one that fails to start: the port
	// sits in TIME_WAIT after a crash or a fast restart, bind() refuses, and PINE looks broken
	// for a minute or so for reasons nothing reports. This matters far more on a handheld than
	// on a desktop, because killing and relaunching the app is the normal debugging loop there.
#ifndef _WIN32
	const int reuse = 1;
	setsockopt(s_sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif

	sockaddr_in server = {};
	server.sin_family = AF_INET;
	server.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // localhost only
	server.sin_port = htons(slot);

	if (bind(s_sock, (struct sockaddr*)&server, sizeof(server)) == PINE_SOCKET_ERROR)
	{
		Console.WriteLn(Color_Red, "PINE: Error while binding to socket! Shutting down...");
		Deinitialize();
		return false;
	}

	// Loopback is not reachable from another machine, so on a handheld the port is useless until
	// something bridges it. Name the bridge in the log rather than leaving the reader to work it
	// out: on Android this line is the entire setup instruction for driving the device from a
	// workstation. Desktop hosts get the address only -- there the client is already local, and
	// telling a Windows user to run adb would just be wrong.
#ifdef __ANDROID__
	Console.WriteLnFmt("PINE: Listening on 127.0.0.1:{} -- bridge it with: adb forward tcp:{} tcp:{}",
		slot, slot, slot);
#else
	Console.WriteLnFmt("PINE: Listening on 127.0.0.1:{}.", slot);
#endif

#else
	std::string name;
	char* runtime_dir = nullptr;
#ifdef __APPLE__
	runtime_dir = std::getenv("TMPDIR");
#else
	runtime_dir = std::getenv("XDG_RUNTIME_DIR");
#endif
	// fallback in case macOS or other OSes don't implement the XDG base
	// spec
	if (runtime_dir == nullptr)
		name = "/tmp/" PINE_EMULATOR_NAME ".sock";
	else
	{
		name = runtime_dir;
		name += "/" PINE_EMULATOR_NAME ".sock";
	}

	if (slot != PINE_DEFAULT_SLOT)
		name += "." + std::to_string(slot);

	sockaddr_un server = {};
	if (name.size() >= sizeof(server.sun_path))
	{
		Console.Error("PINE: Socket path is too long.");
		return false;
	}
	server.sun_family = AF_UNIX;
	StringUtil::Strlcpy(server.sun_path, name, sizeof(server.sun_path));
	const auto* address = reinterpret_cast<const sockaddr*>(&server);
	s_sock = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s_sock == PINE_INVALID_SOCKET)
		return false;

	if (bind(s_sock, address, sizeof(server)) != 0)
	{
		// Reclaim a stale socket only. Never remove a regular file, another user's
		// socket or a live listener at this slot.
		struct stat info;
		if (errno != EADDRINUSE || lstat(name.c_str(), &info) != 0 || !S_ISSOCK(info.st_mode) ||
			info.st_uid != geteuid() || !Configure(s_sock) || connect(s_sock, address, sizeof(server)) == 0 ||
			errno != ECONNREFUSED || unlink(name.c_str()) != 0 || bind(s_sock, address, sizeof(server)) != 0)
		{
			Console.Error("PINE: Cannot bind socket.");
			Deinitialize();
			return false;
		}
	}
	s_socket_name = std::move(name);
	if (chmod(s_socket_name.c_str(), S_IRUSR | S_IWUSR) != 0)
	{
		Deinitialize();
		return false;
	}
#endif

	if (!Configure(s_sock) || listen(s_sock, 4) != 0)
	{
		Console.Error("PINE: Cannot listen for connections.");
		Deinitialize();
		return false;
	}
	PineDebug::Startup();
	s_end.store(false);
	s_thread = std::thread(MainLoop);
	return true;
}

bool PINEServer::IsInitialized()
{
	return !s_end.load();
}

int PINEServer::GetSlot()
{
	return s_slot;
}

void PINEServer::Deinitialize()
{
	if (!s_end.exchange(true))
		PineDebug::Shutdown();

	// Each worker owns and closes its socket. Finite poll waits allow shutdown
	// without closing a descriptor another thread may still be using.
	if (s_thread.joinable())
		s_thread.join();
	if (s_sock != PINE_INVALID_SOCKET)
	{
		Close(s_sock);
		s_sock = PINE_INVALID_SOCKET;
	}
#ifndef PINE_TCP_TRANSPORT
	if (!s_socket_name.empty())
	{
		unlink(s_socket_name.c_str());
		s_socket_name.clear();
	}
#endif
}
