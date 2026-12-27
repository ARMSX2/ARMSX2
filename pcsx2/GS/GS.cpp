// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Config.h"
#include "Counters.h"
#include "ImGui/FullscreenUI.h"
#include "ImGui/ImGuiManager.h"
#include "GS/GS.h"
#include "GS/GSCacheFile.h"
#include "GS/GSExtra.h"
#include "GS/GSFieldShow.h"
#include "GS/GSGL.h"
#include "GS/GSLzma.h"
#include "GS/GSPerfMon.h"
#include "GS/GSUtil.h"
#include "GS/MultiISA.h"
#include "GSDumpReplayer.h"
#include "Host.h"
#include "Input/InputManager.h"
#include "MTGS.h"
#include "PerformanceMetrics.h"
#include "pcsx2/GS.h"
#include "GS/Renderers/Common/GSBackThreadPolicy.h"
#include "GS/Renderers/Common/GSCopyRoadBlendingPolicy.h"
#include "GS/Renderers/Common/GSHeadlessPresent.h"
#include "GS/Renderers/Null/GSDeviceNone.h"
#include "GS/Renderers/Null/GSRendererNull.h"
#include "GS/Renderers/HW/GSRendererHW.h"
#include "GS/Renderers/HW/GSHwHack.h"
#include "GS/Renderers/HW/GSDrawLog.h"
#include "GS/Renderers/HW/GSTextureReplacements.h"
#include "VMManager.h"

#ifdef ENABLE_OPENGL
#include "GS/Renderers/OpenGL/GSDeviceOGL.h"
#endif

#ifdef __APPLE__
#include "GS/Renderers/Metal/GSMetalCPPAccessible.h"
#endif

#ifdef ENABLE_VULKAN
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#endif

#ifdef _WIN32

#include "GS/Renderers/DX11/GSDevice11.h"
#include "GS/Renderers/DX12/GSDevice12.h"
#include "GS/Renderers/DX11/D3D.h"

#endif

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/HostSys.h"
#include "common/Path.h"
#include "common/SmallString.h"
#include "common/StringUtil.h"

#include "IconsFontAwesome.h"

#include "fmt/format.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <algorithm>
#include <array>
#include <string_view>

Pcsx2Config::GSOptions GSConfig;

static GSRendererType GSCurrentRenderer;
static bool GSCurrentPresenterOffsetsRead;
// The API of the device that is open, kept apart from the device itself (which the GS thread creates and destroys)
// so another thread can ask.
static std::atomic<RenderAPI> GSCurrentRenderAPI{RenderAPI::None};
// What the CPU thread last asked the device for, as given to GSopen() and GSSetVSyncMode(). GS thread only.
// A device keeps the mode it fell back to, so GSreopen() uses these rather than asking the old device.
static GSVSyncMode s_requested_vsync_mode = GSVSyncMode::Disabled;
static bool s_requested_present_throttle = false;

GSRendererType GSGetCurrentRenderer()
{
	return GSCurrentRenderer;
}

bool GSIsHardwareRenderer()
{
	// Null gets flagged as hw.
	return (GSCurrentRenderer != GSRendererType::SW);
}

RenderAPI GSGetCurrentRenderAPI()
{
	return GSCurrentRenderAPI.load(std::memory_order_relaxed);
}

#ifdef PCSX2_RECOMPILER_TESTS
void GSSetCurrentRenderAPIForTest(RenderAPI api)
{
	GSCurrentRenderAPI.store(api, std::memory_order_relaxed);
}
#endif

bool GSPresenterOffsetsFramebufferRead()
{
	// Resolved per renderer instance in OpenGSRenderer rather than derived from the renderer
	// type here, because it is a property of the output path. Today it equals "is the software
	// renderer".
	return GSCurrentPresenterOffsetsRead;
}

std::string GetDefaultAdapter()
{
	// Will be treated as empty.
	return "(Default)";
}

static RenderAPI GetAPIForRenderer(GSRendererType renderer)
{
	switch (renderer)
	{
		// Null renderer pairs with the deviceless None host device — headless runs
		// (eerunner A/B, CI) must not require a working Vulkan/GL context.
		case GSRendererType::Null:
		// Same deviceless host device, but paired with GSRendererHW below (OpenGSRenderer's
		// `renderer != SW` branch already handles it, since NullHW is neither Null nor SW) --
		// a per-title CPU-only cost measurement of the hardware renderer path.
		case GSRendererType::NullHW:
			return RenderAPI::None;

		case GSRendererType::OGL:
			return RenderAPI::OpenGL;

		case GSRendererType::VK:
			return RenderAPI::Vulkan;

#ifdef _WIN32
		case GSRendererType::DX11:
			return RenderAPI::D3D11;

		case GSRendererType::DX12:
			return RenderAPI::D3D12;
#endif

#ifdef __APPLE__
		case GSRendererType::Metal:
			return RenderAPI::Metal;
#endif

			// We could end up here if we ever removed a renderer.
		default:
			return GetAPIForRenderer(GSUtil::GetPreferredRenderer());
	}
}

// create_error receives the backend's reason when Create() fails and it has one (GSDevice::GetCreateError).
static bool OpenGSDevice(GSRendererType renderer, bool clear_state_on_fail, bool recreate_window,
	GSVSyncMode vsync_mode, bool allow_present_throttle, std::string* create_error = nullptr)
{
	const RenderAPI new_api = GetAPIForRenderer(renderer);
	switch (new_api)
	{
		case RenderAPI::None:
			g_gs_device = std::make_unique<GSDeviceNone>();
			break;

#ifdef _WIN32
		case RenderAPI::D3D11:
			g_gs_device = std::make_unique<GSDevice11>();
			break;
		case RenderAPI::D3D12:
			g_gs_device = std::make_unique<GSDevice12>();
			break;
#endif
#ifdef __APPLE__
		case RenderAPI::Metal:
			g_gs_device = std::unique_ptr<GSDevice>(MakeGSDeviceMTL());
			break;
#endif
#ifdef ENABLE_OPENGL
		case RenderAPI::OpenGL:
			g_gs_device = std::make_unique<GSDeviceOGL>();
			break;
#endif

#ifdef ENABLE_VULKAN
		case RenderAPI::Vulkan:
			g_gs_device = std::make_unique<GSDeviceVK>();
			break;
#endif

		default:
			Console.Error("Unsupported render API %s", GSDevice::RenderAPIToString(new_api));
			return false;
	}

	bool okay = g_gs_device->Create(vsync_mode, allow_present_throttle);
	if (okay)
	{
		okay = ImGuiManager::Initialize();
		if (!okay)
			Console.Error("Failed to initialize ImGuiManager");
	}
	else
	{
		Console.Error("Failed to create GS device");
		if (create_error)
			*create_error = g_gs_device->GetCreateError();
	}

	if (!okay)
	{
		ImGuiManager::Shutdown(clear_state_on_fail);
		g_gs_device->Destroy();
		g_gs_device.reset();
		GSCurrentRenderAPI.store(RenderAPI::None, std::memory_order_relaxed);
		Host::ReleaseRenderWindow();
		return false;
	}

	GSCurrentRenderAPI.store(new_api, std::memory_order_relaxed);

	const bool gpu_timing = g_gs_device->SetGPUTimingEnabled(true);
	PerformanceMetrics::SetGPUTimerSupported(gpu_timing);
	if (!gpu_timing)
		GSConfig.OsdShowGPU = false;
	if (GSConfig.OsdShowGPUStats && !g_gs_device->SetGPUPipelineStatisticsEnabled(true))
		GSConfig.OsdShowGPUStats = false;

	Console.WriteLn(Color_StrongGreen, "%s Graphics Driver Info:", GSDevice::RenderAPIToString(new_api));
	Console.WriteLn(g_gs_device->GetDriverInfo());

	return true;
}

static void CloseGSDevice(bool clear_state)
{
	if (!g_gs_device)
		return;

	ImGuiManager::Shutdown(clear_state);
	g_gs_device->Destroy();
	g_gs_device.reset();
	GSCurrentRenderAPI.store(RenderAPI::None, std::memory_order_relaxed);
}

static void GSClampUpscaleMultiplier(Pcsx2Config::GSOptions& config)
{
	const u32 max_upscale_multiplier = GSGetMaxUpscaleMultiplier(g_gs_device->GetMaxTextureSize());
	if (config.UpscaleMultiplier <= static_cast<float>(max_upscale_multiplier))
	{
		// Shouldn't happen, but just in case.
		if (config.UpscaleMultiplier < 0.0f)
			config.UpscaleMultiplier = 0.0f;
		return;
	}

	Host::AddIconOSDMessage("GSUpscaleMultiplierInvalid", ICON_FA_TRIANGLE_EXCLAMATION,
		fmt::format(TRANSLATE_FS("GS", "Configured upscale multiplier {}x is above your GPU's supported multiplier of {}x."),
			config.UpscaleMultiplier, max_upscale_multiplier),
		Host::OSD_WARNING_DURATION);
	config.UpscaleMultiplier = static_cast<float>(max_upscale_multiplier);
}

// A title whose database entry caps its blending accuracy on a road that charges for the
// destination read gets that cap applied here, where the device that decides whether the cap means
// anything finally exists.
//
// Applied to GSConfig rather than to EmuConfig on purpose. The cap is a property of this device,
// not of the player's settings: writing it back would make the settings screen show a level the
// player never chose, raise the "blending accuracy is below Basic" unsafe-settings warning for a
// database decision, and persist a device fact into an INI that may next be read on another GPU.
// GSConfig is the renderer's own copy and is rebuilt from EmuConfig on every settings change, so
// this runs again each time and nothing accumulates.
//
// Reasoning, measurements and the picture-quality judgement: GSCopyRoadBlendingPolicy.h.
static void GSApplyCopyRoadBlendingCap(Pcsx2Config::GSOptions& config)
{
	// Blending accuracy is a hardware-renderer concept; the software renderer blends exactly and
	// reads none of this, so leaving its level alone keeps the log and the OSD honest.
	if (!GSIsHardwareRenderer() || config.CopyRoadMaximumBlendingLevel < 0)
		return;

	const GSDevice::FeatureSupport& f = g_gs_device->Features();

	GSCopyRoadBlendingInputs in;
	// The road, not the texture-barrier bit. A barrier road on a tiler charges for the destination
	// read on every draw that takes one, the same as a copy road does -- which is what the bit
	// cannot say, being equally true of the roads where the driver hands us the read for nothing.
	// Which barrier roads charge is the backend's measured answer, not an inference: see
	// barrier_read_costs_per_draw.
	in.road = GSSelfReadRoadFromPublishedBits(
		f.framebuffer_fetch, f.texture_barrier, f.declared_feedback_loop_orders_overlap);
	in.multidraw_fb_copy = f.multidraw_fb_copy;
	in.barrier_costs_per_draw = f.barrier_read_costs_per_draw;
	in.ordered_costs_per_draw = f.ordered_read_costs_per_draw;
	in.title_cap = config.CopyRoadMaximumBlendingLevel;
	in.configured_level = static_cast<int>(config.AccurateBlendingUnit);

	const int level = CopyRoadBlendingLevel(in);
	if (level == in.configured_level)
		return;

	static constexpr const char* blend_level_names[] = {
		"Minimum", "Basic", "Medium", "High", "Full", "Maximum"};

	Console.WriteLn("GS: this device pays for each destination read (%s), so the game database's "
					"copy-road blending cap applies: blending accuracy %s -> %s.",
		in.road == GSSelfReadRoad::InPassBarrier ? "a barrier per draw" : "a copy of the target per draw",
		blend_level_names[in.configured_level], blend_level_names[level]);
	config.AccurateBlendingUnit = static_cast<AccBlendLevel>(level);
}

// Resolves the GS multi-threading setting for the renderer about to open, into GSConfig only, for the same
// reason as the blending cap above: it depends on the device and the download mode, so it is
// re-derived every time a renderer opens and never written back into the player's settings. Must run before the renderer
// is constructed, because the renderer's constructor starts the back thread.
static GSBackThreadDecision GSDecideBackThreadFor(const Pcsx2Config::GSOptions& config, GSRendererType renderer)
{
	GSBackThreadInputs in;
	in.requested = config.BackThread;
	in.hardware_renderer = (renderer != GSRendererType::SW && renderer != GSRendererType::Null);
	in.vulkan_or_metal = g_gs_device &&
		(g_gs_device->GetRenderAPI() == RenderAPI::Vulkan || g_gs_device->GetRenderAPI() == RenderAPI::Metal);
	in.download_mode = config.HWDownloadMode;
	return GSDecideBackThread(in);
}

static void GSResolveBackThreadMode(Pcsx2Config::GSOptions& config, GSRendererType renderer)
{
	const GSBackThreadDecision decision = GSDecideBackThreadFor(config, renderer);
	config.BackThreadResolved = decision.on;

	// Scripts grep the log for the "GS: back thread" wording.
	if (decision.on != config.BackThread)
		Console.Warning("GS: back thread off, not pipelined (%s).", GSBackThreadReasonText(decision.reason));
	else
		Console.WriteLn("GS: back thread %s (%s).", decision.on ? "pipelined" : "off", GSBackThreadReasonText(decision.reason));
}

// The front parser object of the two-object split (GSState.h).
// Non-null only when GS multi-threading engaged; all GIF-parse entry
// points below route to it, while draw/present/TC stay on g_gs_renderer.
std::unique_ptr<GSFrontState> g_gs_front;

// The object GIF data, parse-side resets, readbacks, and savestates route to.
static __fi GSState* GSParseTarget()
{
	return g_gs_front ? static_cast<GSState*>(g_gs_front.get()) : static_cast<GSState*>(g_gs_renderer.get());
}

static bool OpenGSRenderer(GSRendererType renderer, u8* basemem)
{
	// Must be done first, initialization routines in GSState use GSIsHardwareRenderer().
	GSCurrentRenderer = renderer;

	// The software renderer's GetOutput() offsets the read itself; everything else reads the
	// whole framebuffer and leaves the offset to the presenter. Set before any renderer is
	// constructed, for the reason above.
	GSCurrentPresenterOffsetsRead = (renderer == GSRendererType::SW);

	GSVertexSW::InitStatic();

	GSResolveBackThreadMode(GSConfig, renderer);

	if (renderer == GSRendererType::Null)
	{
		g_gs_renderer = std::make_unique<GSRendererNull>();
	}
	else if (renderer != GSRendererType::SW)
	{
		// NullHW lands here too (paired with GSDeviceNone via GetAPIForRenderer above): it is
		// neither Null nor SW, so it gets the real GSRendererHW object, just with no GPU behind
		// the device it talks to.
		// Verify-by-effect for measurement harnesses: a scorer should not trust the command
		// line about which renderer a run used. It can read this line out of the emulog and
		// refuse a run whose identity does not match what it asked for; without it a
		// misconfigured run scores as whatever actually ran, under the name that was asked for.
		Console.WriteLn("GS: Classic renderer active (renderer=%s)",
			Pcsx2Config::GSOptions::GetRendererName(renderer));
		GSClampUpscaleMultiplier(GSConfig);
		GSApplyCopyRoadBlendingCap(GSConfig);
		g_gs_renderer = std::make_unique<GSRendererHW>();
	}
	else
	{
		g_gs_renderer = std::unique_ptr<GSRenderer>(MULTI_ISA_SELECT(makeGSRendererSW)(GSConfig.SWExtraThreads));
	}

	g_gs_renderer->SetRegsMem(basemem);
	g_gs_renderer->ResetPCRTC();
	g_gs_renderer->UpdateRenderFixes();

	// Pipeline precompile is for the hardware renderer's draws only. An empty serial stops it, which
	// a switch to the software renderer on the same device needs. The CPU thread does not hold the
	// VM info lock while the GS opens.
	if (g_gs_device)
	{
		if (GSIsHardwareRenderer())
			g_gs_device->SetGameIdentity(VMManager::GetDiscSerial(), VMManager::GetDiscCRC());
		else
			g_gs_device->SetGameIdentity(std::string(), 0);
	}

	// Instantiate the front parser only when the back thread really engaged.
	// GSResolveBackThreadMode has already turned the split off where it cannot
	// run (an OpenGL HW device, Unsynchronized downloads).
	if (GSConfig.BackThreadResolved && g_gs_renderer->IsBackThreadRunning())
	{
		// Which thread performs the readback is the wrong question here; what it reads is the
		// right one. Unsynchronized takes GS local memory directly, with no lock and no drain,
		// so a queued back thread leaves it arbitrarily far behind what the EE expects.
		// Asynchronous instead takes the CPU shadow under m_async_readback_mutex, and that
		// mutex is the synchronization point: the shadow only moves when the GS thread
		// publishes a completed GPU download, never when a record is queued or executed. Queue
		// depth therefore cannot change what the EE sees, and every shadow accessor already
		// routes through m_mem_target, so a front object reaches the back's authoritative copy.
		//
		// The one exception is a shadow that never came up — ReadLocalMemoryUnsync then falls
		// back to live local memory, which is exactly the Unsynchronized hazard, now against a
		// concurrently drawing back thread. The renderer is already constructed at this point,
		// so its shadow state is the thing to ask. (Its constructor allocates the shadow and
		// marks it ready, so this is a guard, not a road. Of the renderers with one, only Null
		// gets here with Unsynchronized: GSResolveBackThreadMode turns the split off for the rest.)
		//
		// The software renderer has no shadow and needs none: MTGS::InitAndReadFIFO waits for
		// the GS thread. So the open renderer is asked, as there, and not GSConfig.Renderer,
		// which still names the hardware renderer after a switch to software in the game.
		const bool ee_thread_reads_live_memory =
			GSConfig.HWDownloadMode == GSHardwareDownloadMode::Unsynchronized ||
			(GSConfig.HWDownloadMode == GSHardwareDownloadMode::Asynchronous &&
				!g_gs_renderer->IsAsyncReadbackReady());

		if (ee_thread_reads_live_memory && GSIsHardwareRenderer())
		{
			// Without a front object nothing produces records, so the renderer parses and draws on
			// this thread exactly as with multi-threading off.
			g_gs_renderer->StopBackThread();
			GSConfig.BackThreadResolved = false;
			Console.Warning("GS: back thread off, not pipelined (EE-thread reads of live GS memory).");
		}
		else
		{
			g_gs_front = std::make_unique<GSFrontState>(g_gs_renderer.get());
			g_gs_front->SetRegsMem(basemem);
			g_gs_front->ResetPCRTC();
			Console.WriteLn("GS: front parser object active (two-object split, pipelined).");
		}
	}

	g_perfmon.Reset();
	return true;
}

static void CloseGSRenderer()
{
	// The front must go first: its destructor drains the shared channel, and
	// the back object owns that channel and the pooled arrays. It also has to
	// precede the texture-replacement shutdown, which frees replacement textures
	// and clears the maps the back's texture cache reads while it draws.
	g_gs_front.reset();

	GSTextureReplacements::Shutdown();

	if (g_gs_renderer)
	{
		g_gs_renderer->Destroy();
		g_gs_renderer.reset();
	}
}

// Same hazard GSUpdateConfig documents: the back thread executes draws
// against g_gs_device, so mutating that device from the MTGS thread — swapchain
// resize, window recreate, vsync change — races it. Drain first. The front only
// parses on this thread, so one drain up front quiesces the back thread for the
// whole call. No-op when the back thread is off (the default), and g_gs_renderer
// can legitimately be null while g_gs_device exists: the device is created first.
static void DrainBackQueueBeforeDeviceMutation()
{
	if (g_gs_renderer)
		g_gs_renderer->DrainBackQueue();
}

void GSDrainBackQueue()
{
	DrainBackQueueBeforeDeviceMutation();
}

bool GSreopen(bool recreate_device, bool recreate_renderer, GSRendererType new_renderer,
	std::optional<const Pcsx2Config::GSOptions*> old_config)
{
	Console.WriteLn("Reopening GS with %s device", recreate_device ? "new" : "existing");

	GSParseTarget()->Flush(GSState::GSFlushReason::GSREOPEN);

	// The Flush above only flushes FRONT parse state — it queues the resulting
	// draw, it does not execute it. Everything below then hands the back thread's
	// textures to the shredder: the device-loss arm purges the texture cache and
	// the device pool outright, and the readback arm reads the texture cache. So
	// drain between the two.
	//
	// This is safe on the device-loss path, which is the one that looks alarming.
	// The back thread cannot be wedged in the driver here: BeginPresent only
	// reports DeviceLost off m_last_submit_failed, i.e. the driver has ALREADY
	// declared the loss, and post-loss calls return VK_ERROR_DEVICE_LOST rather
	// than blocking. Nor is there a backlog to chew through — SubmitVsync drains
	// before VSync and present never queues, so the queue is empty on
	// entry and the Flush above is the only producer.
	DrainBackQueueBeforeDeviceMutation();

	if (recreate_device && !recreate_renderer)
	{
		// Keeping the renderer around, this probably means we lost the device, so toss everything.
		g_gs_renderer->ReleaseDeviceObjects();
		g_gs_device->ClearCurrent();
		g_gs_device->PurgePool();
	}
	else if (GSConfig.UserHacks_ReadTCOnClose)
	{
		g_gs_renderer->ReadbackTextureCache();
	}

	u8* basemem = g_gs_renderer->GetRegsMem();

	freezeData fd = {};
	std::unique_ptr<u8[]> fd_data;
	if (recreate_renderer)
	{
		if (GSParseTarget()->Freeze(&fd, true) != 0)
		{
			Console.Error("(GSreopen) Failed to get GS freeze size");
			return false;
		}

		fd_data = std::make_unique<u8[]>(fd.size);
		fd.data = fd_data.get();
		if (GSParseTarget()->Freeze(&fd, false) != 0)
		{
			Console.Error("(GSreopen) Failed to freeze GS");
			return false;
		}

		if (!recreate_device)
			GSPaceRingEmpty();
		CloseGSRenderer();

		// The device can outlive a switch between single and split rendering.
		// The old back thread has stopped, so its counters can be discarded.
		if (!recreate_device)
			g_gs_device->ResetPacing();
	}

	if (recreate_device)
	{
		// We need a new render window when changing APIs.
		const bool recreate_window = (g_gs_device->GetRenderAPI() != GetAPIForRenderer(GSConfig.Renderer));
		// The new device gets the requested mode, not the old device's fallback result.
		const GSVSyncMode vsync_mode = s_requested_vsync_mode;
		const bool allow_present_throttle = s_requested_present_throttle;
		CloseGSDevice(false);

		if (!OpenGSDevice(new_renderer, false, recreate_window, vsync_mode, allow_present_throttle))
		{
			Host::AddKeyedOSDMessage("GSReopenFailed",
				TRANSLATE_STR("GS", "Failed to reopen, restoring old configuration."),
				Host::OSD_CRITICAL_ERROR_DURATION);

			CloseGSDevice(false);

			if (old_config.has_value())
				GSConfig = *old_config.value();

			if (!OpenGSDevice(GSConfig.Renderer, false, recreate_window, vsync_mode, allow_present_throttle))
			{
				pxFailRel("Failed to reopen GS on old config");
				Host::ReleaseRenderWindow();
				return false;
			}
		}
	}

	if (recreate_renderer)
	{
		if (!OpenGSRenderer(new_renderer, basemem))
		{
			Console.Error("(GSreopen) Failed to create new renderer");
			return false;
		}

		if (GSParseTarget()->Defrost(&fd) != 0)
		{
			Console.Error("(GSreopen) Failed to defrost");
			return false;
		}
	}

	return true;
}

u32 GSClearShaderCacheOnGSThread()
{
	// Drain first: the back thread compiles against the pipeline cache replaced below.
	GSDrainBackQueue();

	if (g_gs_device)
		g_gs_device->PrepareShaderCacheClear();
	const u32 removed = GSCacheFile::DeleteAll(EmuFolders::Cache);
	INFO_LOG("GS: shader cache cleared ({} files)", removed);
	return removed;
}

void GSClearShaderCache(std::function<void(u32)> done)
{
	auto work = [done = std::move(done)]() {
		const u32 removed = GSClearShaderCacheOnGSThread();
		if (done)
			done(removed);
	};

	if (MTGS::IsOpen())
		MTGS::RunOnGSThread(std::move(work));
	else
		work();
}

bool GSopen(const Pcsx2Config::GSOptions& config, GSRendererType renderer, u8* basemem,
	GSVSyncMode vsync_mode, bool allow_present_throttle)
{
	GSConfig = config;
	s_requested_vsync_mode = vsync_mode;
	s_requested_present_throttle = allow_present_throttle;

	if (renderer == GSRendererType::Auto)
		renderer = GSUtil::GetPreferredRenderer();

	std::string create_error;
	bool res = OpenGSDevice(renderer, true, false, vsync_mode, allow_present_throttle, &create_error);
	if (res)
	{
		res = OpenGSRenderer(renderer, basemem);
		if (!res)
			CloseGSDevice(true);
	}

	if (!res)
	{
		std::string message =
			fmt::format(TRANSLATE_FS("GS", "Failed to create render device. This may be due to your GPU not supporting the "
			                               "chosen renderer ({}), or because your graphics drivers need to be updated."),
			            Pcsx2Config::GSOptions::GetRendererName(GSConfig.Renderer));
		if (!create_error.empty())
		{
			message += "\n\n";
			message += create_error;
		}
		Host::ReportErrorAsync("Error", message);
		return false;
	}

	return true;
}

void GSclose()
{
	CloseGSRenderer();
	CloseGSDevice(true);
	Host::ReleaseRenderWindow();
}

// With a separate back thread, the mark covers parsing only. The device
// and the renderer's pending draws belong to the back thread.
void GSPaceTransferEnd()
{
	if (!g_gs_renderer || !g_gs_device || g_gs_front)
		return;

	GSParseTarget()->Flush(GSState::VSYNC);
	g_gs_renderer->PreparePacingTransfer();
	g_gs_device->EndPacingChain();
}

void GSPaceRingEmpty()
{
	if (!g_gs_renderer || !g_gs_device || g_gs_front || !g_gs_device->HasPendingPacingChain())
		return;

	g_gs_renderer->PreparePacingTransfer();
	g_gs_device->SubmitPacingChain();
}

void GSResetPacing()
{
	if (!g_gs_device || g_gs_front)
		return;
	GSPaceRingEmpty();
	g_gs_device->ResetPacing();
}

static void ResetFieldShow();

void GSreset(bool hardware_reset)
{
	// Front first: its Reset flushes pending buffered draws into records. They
	// must finish before the back's Reset runs, because GSRendererHW::Reset
	// reads back and removes every texture-cache entry and GSRenderer::Reset
	// clears the current display texture before GSState::Reset drains.
	if (g_gs_front)
	{
		g_gs_front->Reset(hardware_reset);
		g_gs_renderer->DrainBackQueue();
	}
	g_gs_renderer->Reset(hardware_reset);
	if (hardware_reset)
		ResetFieldShow();
}

void GSwriteCSR(u32 csr)
{
	GSParseTarget()->WriteCSR(csr);
}

void GSInitAndReadFIFO(u8* mem, u32 size)
{
	GL_PERF("Init and read FIFO %u qwc", size);
	GSParseTarget()->InitReadFIFO(mem, size);
	GSParseTarget()->ReadFIFO(mem, size);
}

void GSReadLocalMemoryUnsync(u8* mem, u32 qwc, u64 BITBLITBUF, u64 TRXPOS, u64 TRXREG)
{
	GSParseTarget()->ReadLocalMemoryUnsync(mem, qwc, GIFRegBITBLTBUF{BITBLITBUF}, GIFRegTRXPOS{TRXPOS}, GIFRegTRXREG{TRXREG});
}

#ifdef PCSX2_RECOMPILER_TESTS
// Test runners (pcsx2-eerunner): with PCSX2_GS_STREAM_OUT=<file> set, writes one line per vsync,
// "frame hash start start bytes": a hash of the quadwords handed to the GS since the last vsync, the
// hash's start value twice (the scripts that check these files expect five columns), and the bytes
// hashed. Matching lines from two runs mean the GS got the same bytes in the same order, which checks
// anything upstream (VU1 and XGKICK, VIF, DMA).
namespace
{
	struct GSStreamHash
	{
		std::once_flag once;
		std::FILE* file = nullptr;
		static constexpr u64 START = 0xcbf29ce484222325ull;
		u64 h = START;
		u64 bytes = 0;
		u64 frame = 0;

		void Init()
		{
			std::call_once(once, [this] {
				if (const char* path = std::getenv("PCSX2_GS_STREAM_OUT"); path && *path)
					file = std::fopen(path, "w");
			});
		}
		void Feed(const void* mem, u32 qwc)
		{
			const u64* p = static_cast<const u64*>(mem);
			u64 x = h;
			for (u32 i = 0; i < qwc * 2; i++)
				x = (x ^ p[i]) * 0x100000001b3ull;
			h = x;
			bytes += static_cast<u64>(qwc) * 16;
		}
		void Vsync()
		{
			std::fprintf(file, "%llu %016llx %016llx %016llx %llu\n", static_cast<unsigned long long>(frame++),
				static_cast<unsigned long long>(h), static_cast<unsigned long long>(START),
				static_cast<unsigned long long>(START), static_cast<unsigned long long>(bytes));
			std::fflush(file);
			h = START;
			bytes = 0;
		}
	};
	GSStreamHash s_gs_stream_hash;
} // namespace
#define GS_STREAM_FEED(mem, qwc) 	do 	{ 		s_gs_stream_hash.Init(); 		if (s_gs_stream_hash.file) 			s_gs_stream_hash.Feed(mem, qwc); 	} while (0)
#else
#define GS_STREAM_FEED(mem, qwc) 	do 	{ 	} while (0)
#endif

void GSgifTransfer(const u8* mem, u32 size)
{
	GS_STREAM_FEED(mem, size);
	GSParseTarget()->Transfer<3>(mem, size);
}

// Manual frameskip target. Set by the Android and iOS apps from their own threads,
// read on the GS thread in GSRenderer::ShowField. Relaxed atomic — a stale read
// at most mis-skips a single frame, which is harmless.
static std::atomic<u32> s_manual_frameskip{0};
void GSSetManualFrameSkip(u32 frames)
{
	s_manual_frameskip.store(frames, std::memory_order_relaxed);
}
u32 GSGetManualFrameSkip()
{
	return s_manual_frameskip.load(std::memory_order_relaxed);
}

// Caps display presentation without slowing emulation. The interval controls the
// exact cadence while milli-FPS preserves fractional targets for the OSD.
static std::atomic<u32> s_max_present_fps{0};
static std::atomic<u32> s_max_present_milli_fps{0};
static std::atomic<u64> s_max_present_interval{0};
static std::atomic<bool> s_present_cap_render_skip{false};
// Frontends can suspend a custom display cap independently of the emulation clock.
static std::atomic<bool> s_present_cap_suspended{false};
void GSSetMaxPresentFps(u32 fps, u64 present_interval, u32 milli_fps)
{
	s_max_present_fps.store(fps, std::memory_order_relaxed);
	s_max_present_milli_fps.store(present_interval == 0 ? 0 : (milli_fps != 0 ? milli_fps : fps * 1000),
		std::memory_order_relaxed);
	s_max_present_interval.store(present_interval, std::memory_order_relaxed);
}
u32 GSGetMaxPresentFps()
{
	return s_max_present_fps.load(std::memory_order_relaxed);
}
u32 GSGetMaxPresentMilliFps()
{
	return s_max_present_milli_fps.load(std::memory_order_relaxed);
}
u64 GSGetMaxPresentInterval()
{
	return s_max_present_interval.load(std::memory_order_relaxed);
}
void GSSetPresentCapRenderSkip(bool enabled)
{
	s_present_cap_render_skip.store(enabled, std::memory_order_relaxed);
}
bool GSGetPresentCapRenderSkip()
{
	return s_present_cap_render_skip.load(std::memory_order_relaxed);
}
void GSSetPresentCapSuspended(bool suspended)
{
	s_present_cap_suspended.store(suspended, std::memory_order_relaxed);
}
bool GSGetPresentCapSuspended()
{
	return s_present_cap_suspended.load(std::memory_order_relaxed);
}

static std::atomic<u32> s_video_decode_count{0};
void GSNoteVideoDecode()
{
	s_video_decode_count.fetch_add(1, std::memory_order_relaxed);
}
u32 GSGetVideoDecodeCount()
{
	return s_video_decode_count.load(std::memory_order_relaxed);
}

// What is shown, and when. Fed on the MTGS thread, where the commands are parsed.
static GSFieldShow s_field_show;
// The draw in the vertex buffer is from before the last vsync packet: it is not the first of the field.
static bool s_draw_is_older = false;
// It was noted already since that packet, without a flush.
static bool s_draw_is_noted = false;

// The last vsync packet said that the game wrote a display register in its field.
static bool s_field_registers_written = false;

// The display registers and CSR of the last vsync packet, and of the one before it.
static constexpr size_t DISPLAY_REGISTERS_SIZE = offsetof(GSPrivRegSet, _pad11);
static GSPrivRegSet s_registers;
static GSPrivRegSet s_registers_before;

static void SetRegisters(GSPrivRegSet& dst, const GSPrivRegSet& src)
{
	std::memcpy(&dst, &src, DISPLAY_REGISTERS_SIZE);
	dst.CSR = src.CSR;
}

const GSPrivRegSet& GSGetRegistersBefore()
{
	return s_registers_before;
}

GSPrivRegSet GSGetDumpRegisters()
{
	GSPrivRegSet regs = *g_gs_renderer->m_regs;
	SetRegisters(regs, GSGetRegistersBefore());
	return regs;
}

// The GS memory or the registers were replaced.
static void ResetFieldShow()
{
	s_field_show.Reset();
	SetRegisters(s_registers, *g_gs_renderer->m_regs);
	SetRegisters(s_registers_before, s_registers);
}

static GSFieldShow::Pages GetPages(u32 bp, u32 bw, u32 psm, const GSVector4i& r)
{
	const GSVector2i& pgs = GSLocalMemory::m_psm[psm].pgs;
	const int row = std::max(static_cast<int>(bw * 64) / pgs.x, 1);
	const int page = static_cast<int>(bp / GS_BLOCKS_PER_PAGE);
	return {page + (r.y / pgs.y) * row + r.x / pgs.x, page + ((r.w - 1) / pgs.y) * row + (r.z - 1) / pgs.x};
}

static GSFieldShow::Pages GetShownPages(const GSState::GSPCRTCRegs::PCRTCDisplay& display)
{
	GSVector4i r = display.framebufferRect; // the offsets into the buffer are in it
	r.x = std::max(r.x, 0);
	r.y = std::max(r.y, 0);
	// An offset of a line or two makes the circuit read that much past the picture.
	const int page_height = GSLocalMemory::m_psm[display.PSM].pgs.y;
	if (r.w > page_height && (r.w % page_height) <= 2)
		r.w -= r.w % page_height;
	r.z = std::max(r.z, r.x + 1);
	r.w = std::max(r.w, r.y + 1);
	return GetPages(display.Block(), display.FBW, display.PSM, r);
}

// The rectangles of the last vsync packet. A merge takes the offsets into the frame buffer out of the renderer's.
static GSState::GSPCRTCRegs s_displays;
// The rectangles before a provisional packet set them: its vblank end sets them again from there.
static GSState::GSPCRTCRegs s_displays_before;

// Merges and presents the field.
static void ShowField()
{
	// The renderer gets what it had at the packet, and the parser's count of SCANMSK, which the merge takes one off.
	GSState* const front = GSParseTarget();
	front->PCRTCDisplays = s_displays;
	front->SubmitPcrtcSync();
	g_gs_renderer->DrainBackQueue();
	g_gs_renderer->ShowField(s_field_show.Take());
	if (g_gs_front)
		g_gs_front->MirrorPostVsyncState();
	MTGS::FinishVsync();
}

void GSNoteDraw(const GIFRegFRAME& FRAME, const GSVector4i& r, bool textured, u32 display_psm)
{
	const bool again = std::exchange(s_draw_is_noted, false);
	const bool older = std::exchange(s_draw_is_older, false);
	// Some games draw a point or two at the start of each frame, wherever the frame buffer points.
	if ((older && !again) || (r.width() <= 8 && r.height() <= 8))
		return;

	const GSFieldShow::Pages pages = GetPages(FRAME.Block(), FRAME.FBW, FRAME.PSM, r);
	// A draw from before the packet is never one over what the field shows, not even when the vblank end shows the buffer it
	// goes to. Still there at a second look, it only tells that a packet ended with no copy.
	if (!older && s_field_show.OnDrawOf(pages, FRAME.FBMSK, FRAME.PSM, display_psm, textured, again))
		ShowField();
	else if (s_field_show.IsWaiting() && !s_field_show.IsShown(pages))
		MTGS::FinishVsync(); // no copy, or not yet
}

void GSNoteTransfer(const GIFRegBITBLTBUF& BITBLTBUF, const GSVector4i& r)
{
	// The 8H, 4HL and 4HH formats store only into the alpha of 32-bit pixels, which is not shown.
	if ((GSLocalMemory::m_psm[BITBLTBUF.DPSM].fmsk & 0x00FFFFFF) == 0)
		return;

	s_field_show.OnTransfer(GetPages(BITBLTBUF.DBP, BITBLTBUF.DBW, BITBLTBUF.DPSM, r));
}

// The copy can still be in the vertex buffer.
static void NoteUnflushedDraw()
{
	GSState* const front = GSParseTarget();
	const bool older = s_draw_is_older;
	front->NotePendingDraw();
	s_draw_is_noted = front->HasPendingDraw();
	s_draw_is_older = older && s_draw_is_noted;
}

void GSFinishField()
{
	NoteUnflushedDraw();
	if (s_field_show.IsDue())
	{
		GSParseTarget()->Flush(GSState::VSYNC);
		if (s_field_show.IsDue())
			ShowField();
	}
}

void GSLateSwap()
{
	// A field that was shown is not shown again: what was drawn into it since is the start of the next picture.
	if (s_field_show.IsWaiting())
		GSFinishField();
	s_field_show.OnLateSwap();
}

void GSPacketEnd()
{
	if (s_field_show.IsProvisional())
		MTGS::PollVblankEnd();
	if (!s_field_show.IsWaiting())
		return;

	NoteUnflushedDraw();
	if (s_field_show.OnPacketEnd())
	{
		GSParseTarget()->Flush(GSState::VSYNC);
		if (s_field_show.OnPacketEnd())
			ShowField();
	}
}

void GSRingDrained()
{
	if (s_field_show.IsProvisional())
		MTGS::PollVblankEnd();
	if (!s_field_show.IsWaiting())
		return;

	GSPacketEnd();
	MTGS::FinishVsync();
}

// The display rectangles of the registers in m_regs, for the draws that follow and for the field's show.
static void SetDisplays(GSState* front)
{
	front->PCRTCDisplays.SetVideoMode(front->GetVideoMode());
	front->PCRTCDisplays.EnableDisplays(front->m_regs->PMODE, front->m_regs->SMODE2, front->isReallyInterlaced());
	front->PCRTCDisplays.SetRects(0, front->m_regs->DISP[0].DISPLAY, front->m_regs->DISP[0].DISPFB);
	front->PCRTCDisplays.SetRects(1, front->m_regs->DISP[1].DISPLAY, front->m_regs->DISP[1].DISPFB);
	front->PCRTCDisplays.CheckSameSource();
	front->PCRTCDisplays.CalculateDisplayOffset(front->m_scanmask_used);
	front->PCRTCDisplays.CalculateFramebufferOffset(front->m_scanmask_used, front->m_regs->DISP[0].DISPFB, front->m_regs->DISP[1].DISPFB);

	// The PCRTC record must precede the vsync-flushed draw records — those draws
	// see the fresh display state, mid-frame draws saw the previous frame's.
	front->SubmitPcrtcSync();
	s_displays = front->PCRTCDisplays;
}

static u32 GetShownPages(const GSState* front, GSFieldShow::Pages* shown)
{
	u32 count = 0;
	for (const auto& display : front->PCRTCDisplays.PCRTCDisplays)
	{
		if (display.enabled)
			shown[count++] = GetShownPages(display);
	}
	return count;
}

static u32 GetDisplayPSM(const GSState* front)
{
	const auto& displays = front->PCRTCDisplays.PCRTCDisplays;
	return displays[displays[0].enabled ? 0 : 1].PSM;
}

bool GSvsync(u32 field, bool registers_written, bool may_wait, bool provisional)
{
#ifdef PCSX2_RECOMPILER_TESTS
	s_gs_stream_hash.Init();
	if (s_gs_stream_hash.file)
		s_gs_stream_hash.Vsync();
#endif
	// Update this here because we need to check if the pending draw affects the current frame, so our regs need to be updated.
	GSState* const front = GSParseTarget();
	s_displays_before = front->PCRTCDisplays;
	SetDisplays(front);

	// Do not move the flush into the VSync() method. It's here because EE transfers
	// get cleared in HW VSync, and may be needed for a buffered draw (FFX FMVs).
	front->Flush(GSState::VSYNC);

	GSFieldShow::Pages shown[2] = {};
	const u32 count = GetShownPages(front, shown);
	const bool registers_changed = std::memcmp(&s_registers, front->m_regs, DISPLAY_REGISTERS_SIZE) != 0;
	// A dump holds the registers of the field that ends.
	SetRegisters(s_registers_before, GSDumpReplayer::IsReplayingDump() ? *front->m_regs : s_registers);
	SetRegisters(s_registers, *front->m_regs);

	s_field_registers_written = registers_written;
	const bool show_now = s_field_show.OnPacket(field, shown, count, registers_changed, may_wait, provisional);
	g_gs_renderer->SubmitVsync(field, registers_written, show_now ? std::optional(s_field_show.Take()) : std::nullopt);
	if (g_gs_front)
		g_gs_front->MirrorPostVsyncState();
	s_draw_is_older = front->HasPendingDraw();
	s_draw_is_noted = false;
	// A provisional field holds the EE back no longer than it would have, shown here: its vblank end comes before the
	// next packet.
	return show_now || (provisional && !s_field_show.WaitsForCopy());
}

void GSVblankEnd(bool registers_written)
{
	if (!s_field_show.IsProvisional())
		return;

	// Written after the packet: the field counts as one with register writes, once.
	if (registers_written && !std::exchange(s_field_registers_written, true))
		PerformanceMetrics::AddRegisterWrite();

	GSState* const front = GSParseTarget();
	bool registers_changed = std::memcmp(&s_registers_before, &s_registers, DISPLAY_REGISTERS_SIZE) != 0;
	const bool amended = std::memcmp(&s_registers, front->m_regs, DISPLAY_REGISTERS_SIZE) != 0;
	if (amended)
	{
		// Written in the vblank after the packet: the rectangles are worked out again from those before it, which
		// keep the offsets of the field before.
		front->PCRTCDisplays = s_displays_before;
		SetDisplays(front);
		registers_changed = std::memcmp(&s_registers_before, front->m_regs, DISPLAY_REGISTERS_SIZE) != 0;
		SetRegisters(s_registers, *front->m_regs);
	}
	s_registers.CSR = front->m_regs->CSR;
	const u32 field = (front->m_regs->CSR.U32[0] & 0x2000) ? 0 : 1;

	GSFieldShow::Pages shown[2] = {};
	const u32 count = GetShownPages(front, shown);
	NoteUnflushedDraw();
	if (s_field_show.OnRegisters(field, shown, count, registers_changed, amended, GetDisplayPSM(front)))
	{
		front->Flush(GSState::VSYNC);
		if (s_field_show.IsDue())
			ShowField();
	}
}

int GSfreeze(FreezeAction mode, freezeData* data)
{
	if (mode == FreezeAction::Save)
	{
		return GSParseTarget()->Freeze(data, false);
	}
	else if (mode == FreezeAction::Size)
	{
		return GSParseTarget()->Freeze(data, true);
	}
	else // if (mode == FreezeAction::Load)
	{
		// Since Defrost doesn't do a hardware reset (since it would be clearing
		// local memory just before it's overwritten), we have to manually wipe
		// out the current textures. Queued draws first: the back thread may be
		// mid-draw on the device.
		g_gs_renderer->DrainBackQueue();
		g_gs_device->ClearCurrent();
		ResetFieldShow();

		return GSParseTarget()->Defrost(data);
	}
}

bool GSQueueSnapshot(const std::string& path, u32 gsdump_frames, bool quiet)
{
	return g_gs_renderer && g_gs_renderer->QueueSnapshot(path, gsdump_frames, quiet);
}

void GSStopGSDump(bool close_now)
{
	if (g_gs_renderer)
		g_gs_renderer->StopGSDump(close_now);
}

bool GSIsDumpRecording()
{
	return g_gs_renderer && g_gs_renderer->IsDumpRecording();
}

bool GSHasFrontParser()
{
	return static_cast<bool>(g_gs_front);
}

void GSPresentCurrentFrame()
{
	// Presenting records into the device's command buffer and begins a render pass, so it is a
	// device mutation exactly like the four sites above -- this was the one that did not drain.
	//
	// It matters most while PAUSED. MTGS's idle loop re-presents the frame on a spin whenever the
	// VM is not Running (MTGS.cpp, the s_run_idle_flag branch), so the moment the user pauses, this
	// runs concurrently with a back thread that may still be executing queued draws. Both then call
	// vkCmdBeginRenderPass on the same VkCommandBuffer, which Vulkan requires the caller to
	// externally synchronize; Adreno's driver faults inside vkCmdBeginRenderPass rather than
	// erroring, and both threads abort. Reproduced on an Adreno 740 by pausing with the GS back
	// thread enabled.
	DrainBackQueueBeforeDeviceMutation();

	g_gs_renderer->PresentCurrentFrame();
}

bool GSIsPresentHeld()
{
	return g_gs_device && g_gs_device->IsPresentHeld();
}

void GSPresentHeld(bool at_once)
{
	// The device is the back thread's while that has draws, and its draws look too.
	if (at_once)
		g_gs_renderer->DrainBackQueue();
	else if (!g_gs_renderer->IsBackQueueDrained())
		return Threading::Sleep(1);

	g_gs_device->PresentHeld(at_once ? GSDevice::FOREVER : 1'000'000);
}

void GSThrottlePresentation()
{
	if (g_gs_device->GetVSyncMode() == GSVSyncMode::FIFO && !GSHeadless::IsEnabled())
	{
		// Let vsync take care of throttling.
		return;
	}

	g_gs_device->ThrottlePresentation();
}

void GSGameChanged(const std::string& serial, u32 crc)
{
	// Stops the pipeline precompile and lets go of the pipeline key list the back thread records
	// into, and resets hack state its draws use.
	DrainBackQueueBeforeDeviceMutation();

	if (g_gs_device)
		g_gs_device->SetGameIdentity(GSIsHardwareRenderer() ? serial : std::string(), crc);

	if (GSIsHardwareRenderer())
	{
		GSHwHack::ResetState();
		GSTextureReplacements::GameChanged();
	}
}

bool GSHasDisplayWindow()
{
	pxAssert(g_gs_device);
	// A headless host's offscreen present target stands in for the window.
	return (g_gs_device->GetWindowInfo().type != WindowInfo::Type::Surfaceless) || GSHeadless::IsEnabled();
}

void GSResizeDisplayWindow(u32 width, u32 height, float scale)
{
	DrainBackQueueBeforeDeviceMutation();

	g_gs_device->ResizeWindow(width, height, scale);
	ImGuiManager::WindowResized();
}

void GSUpdateDisplayWindow()
{
	DrainBackQueueBeforeDeviceMutation();

	if (!g_gs_device->UpdateWindow())
	{
		Host::ReportErrorAsync("Error", TRANSLATE_SV("GS", "Failed to change window after update. The log may contain more information."));
		return;
	}

	ImGuiManager::WindowResized();
}

void GSSetVSyncMode(GSVSyncMode mode, bool allow_present_throttle)
{
	static constexpr std::array<const char*, static_cast<size_t>(GSVSyncMode::Count)> modes = {{
		"Disabled",
		"FIFO",
		"Mailbox",
	}};
	Console.WriteLnFmt(Color_StrongCyan, "Setting vsync mode: {}{}", modes[static_cast<size_t>(mode)],
		allow_present_throttle ? " (throttle allowed)" : "");

	s_requested_vsync_mode = mode;
	s_requested_present_throttle = allow_present_throttle;

	DrainBackQueueBeforeDeviceMutation();

	g_gs_device->SetVSyncMode(mode, allow_present_throttle);
}

bool GSWantsExclusiveFullscreen()
{
	if (!g_gs_device || !g_gs_device->SupportsExclusiveFullscreen())
		return false;

	u32 width, height;
	float refresh_rate;
	return GSDevice::GetRequestedExclusiveFullscreenMode(&width, &height, &refresh_rate);
}

std::optional<float> GSGetHostRefreshRate()
{
	if (!g_gs_device)
		return std::nullopt;

	const float surface_refresh_rate = g_gs_device->GetWindowInfo().surface_refresh_rate;
	if (surface_refresh_rate == 0.0f)
		return std::nullopt;
	else
		return surface_refresh_rate;
}

std::vector<GSAdapterInfo> GSGetAdapterInfo(GSRendererType renderer)
{
	std::vector<GSAdapterInfo> ret;
	switch (renderer)
	{
#ifdef _WIN32
		case GSRendererType::DX11:
		case GSRendererType::DX12:
		{
			auto factory = D3D::CreateFactory(false);
			if (factory)
				ret = D3D::GetAdapterInfo(factory.get());
		}
		break;
#endif

#ifdef ENABLE_OPENGL
		case GSRendererType::OGL:
		{
			ret = GSDeviceOGL::GetAdapterInfo();
		}
		break;
#endif

#ifdef ENABLE_VULKAN
		case GSRendererType::VK:
		{
			ret = GSDeviceVK::GetAdapterInfo();
		}
		break;
#endif

#ifdef __APPLE__
		case GSRendererType::Metal:
		{
			ret = GetMetalAdapterList();
		}
		break;
#endif

		default:
			break;
	}

	return ret;
}

u32 GSGetMaxUpscaleMultiplier(u32 max_texture_size)
{
	// Maximum GS target size is 1280x1280. Assume we want to upscale the max size target.
	return std::max(max_texture_size / 1280, 1u);
}

GSVideoMode GSgetDisplayMode()
{
	GSRenderer* gs = g_gs_renderer.get();

	return gs->GetVideoMode();
}

void GSgetInternalResolution(int* width, int* height)
{
	GSRenderer* gs = g_gs_renderer.get();
	if (!gs)
	{
		*width = 0;
		*height = 0;
		return;
	}

	const GSVector2i res(gs->GetInternalResolution());
	*width = res.x;
	*height = res.y;
}

void GSgetStats(SmallStringBase& info)
{
	GSPerfMon& pm = g_perfmon;
	const char* api_name = GSDevice::RenderAPIToString(g_gs_device->GetRenderAPI());
	if (GSCurrentRenderer == GSRendererType::SW)
	{
		const double fps = GetVerticalFrequency();
		const double fillrate = pm.Get(GSPerfMon::Fillrate);
		double pps = fps * fillrate;
		char prefix = '\0';

		if (pps >= 170000000)
		{
			pps /= _1gb; // Gpps
			prefix = 'G';
		}
		else if (pps >= 35000000)
		{
			pps /= _1mb; // Mpps
			prefix = 'M';
		}
		else if (pps >= _1kb)
		{
			pps /= _1kb; // kpps
			prefix = 'k';
		}

		info.format("{} SW | {} SYNP | {} PRIM | {} DRW | {:.2f} SWIZ | {:.2f} UNSWIZ | {:.2f} {}pps",
			api_name,
			(int)pm.Get(GSPerfMon::SyncPoint),
			(int)pm.Get(GSPerfMon::Prim),
			(int)pm.Get(GSPerfMon::Draw),
			pm.Get(GSPerfMon::Swizzle) / _1kb,
			pm.Get(GSPerfMon::Unswizzle) / _1kb,
			pps, prefix);
	}
	else if (GSCurrentRenderer == GSRendererType::Null)
	{
		info.format("{} Null", api_name);
	}
	else
	{
		if (!GSConfig.HWROV)
		{
			info.format("{} HW | {} PRIM | {} DRW | {} DRWC | {} BAR | {} RP | {} RB | {} TC | {} TU",
				api_name,
				(int)pm.Get(GSPerfMon::Prim),
				(int)pm.Get(GSPerfMon::Draw),
				(int)std::ceil(pm.Get(GSPerfMon::DrawCalls)),
				(int)std::ceil(pm.Get(GSPerfMon::Barriers)),
				(int)std::ceil(pm.Get(GSPerfMon::RenderPasses)),
				(int)std::ceil(pm.Get(GSPerfMon::Readbacks)),
				(int)std::ceil(pm.Get(GSPerfMon::TextureCopies)),
				(int)std::ceil(pm.Get(GSPerfMon::TextureUploads)));
		}
		else
		{
			// Add ROV stats along standard stats.
			info.format("{} HW | {} PRIM | {} DRW | {}/{} DRWC | {}/{} BAR | {} RP | {} RB | {}/{} TC | {} TU",
				api_name,
				(int)pm.Get(GSPerfMon::Prim),
				(int)pm.Get(GSPerfMon::Draw),
				(int)std::ceil(pm.Get(GSPerfMon::DrawCalls)),
				(int)std::ceil(pm.Get(GSPerfMon::DrawCallsROV)),
				(int)std::ceil(pm.Get(GSPerfMon::Barriers)),
				(int)std::ceil(pm.Get(GSPerfMon::BarriersROV)),
				(int)std::ceil(pm.Get(GSPerfMon::RenderPasses)),
				(int)std::ceil(pm.Get(GSPerfMon::Readbacks)),
				(int)std::ceil(pm.Get(GSPerfMon::TextureCopies)),
				(int)std::ceil(pm.Get(GSPerfMon::TextureCopiesROV)),
				(int)std::ceil(pm.Get(GSPerfMon::TextureUploads)));
		}
	}
}

void GSgetMemoryStats(SmallStringBase& info)
{
	if (!g_texture_cache)
	{
		info.assign("");
		return;
	}

	// Get megabyte values. Round negligible values to 0.1 MB to avoid swamping.
	const auto get_MB = [](const double bytes) {
		return (bytes <= 0.0 ? bytes : std::max(0.1, bytes / static_cast<double>(_1mb)));
	};

	const auto format_precision = [](const double megabytes) -> std::string {
		return (megabytes < 10.0 ?
			fmt::format("{:.1f}", megabytes) :
			fmt::format("{:.0f}", std::round(megabytes)));
	};

	const double targets_MB = get_MB(static_cast<double>(g_texture_cache->GetTargetMemoryUsage()));
	const double sources_MB = get_MB(static_cast<double>(g_texture_cache->GetSourceMemoryUsage()));
	const double pool_MB = get_MB(static_cast<double>(g_gs_device->GetPoolMemoryUsage()));

	if (GSConfig.TexturePreloading == TexturePreloadingLevel::Full)
	{
		const double hashcache_MB = get_MB(static_cast<double>(g_texture_cache->GetHashCacheMemoryUsage()));
		const double total_MB = targets_MB + sources_MB + hashcache_MB + pool_MB;
		info.format("VRAM: {} MB | TGT: {} MB | SRC: {} MB | HC: {} MB | PL: {} MB",
			format_precision(total_MB),
			format_precision(targets_MB),
			format_precision(sources_MB),
			format_precision(hashcache_MB),
			format_precision(pool_MB));
	}
	else
	{
		const double total_MB = targets_MB + sources_MB + pool_MB;
		info.format("VRAM: {} MB | TGT: {} MB | SRC: {} MB | PL: {} MB",
			format_precision(total_MB),
			format_precision(targets_MB),
			format_precision(sources_MB),
			format_precision(pool_MB));
	}
}

void GSgetTitleStats(std::string& info)
{
	static constexpr const char* deinterlace_modes[] = {
		"Automatic", "None", "Weave tff", "Weave bff", "Bob tff", "Bob bff", "Blend tff", "Blend bff", "Adaptive tff", "Adaptive bff"};

	const char* api_name = GSDevice::RenderAPIToString(g_gs_device->GetRenderAPI());
	const char* hw_sw_name = (GSCurrentRenderer == GSRendererType::Null) ? " Null" : (GSIsHardwareRenderer() ? " HW" : " SW");
	const char* deinterlace_mode = deinterlace_modes[static_cast<int>(GSConfig.InterlaceMode)];

	const char* interlace_mode = ReportInterlaceMode();
	const char* video_mode = ReportVideoMode();
	info = StringUtil::StdStringFromFormat("%s%s | %s | %s | %s", api_name, hw_sw_name, video_mode, interlace_mode, deinterlace_mode);
}

void GSUpdateConfig(const Pcsx2Config::GSOptions& new_config)
{
	// A pending field still belongs to the old scale and depth representation. Check the
	// device actually in use, including after a failed reopen restored the previous one.
	const bool depth_change = g_gs_device &&
		(g_gs_device->GetRenderAPI() == RenderAPI::Vulkan || g_gs_device->GetRenderAPI() == RenderAPI::OpenGL) &&
		g_gs_device->Features().precise_depth != new_config.UsePreciseDepth();
	const bool scale_change = new_config.UpscaleMultiplier != GSConfig.UpscaleMultiplier;
	if (g_gs_renderer && (scale_change || depth_change))
	{
		if (scale_change)
			DevCon.WriteLn("GS: Resolution scale %.2fx -> %.2fx", GSConfig.UpscaleMultiplier, new_config.UpscaleMultiplier);
		GSFinishField();
		GSParseTarget()->Flush(GSState::GSREOPEN);
	}

	// Everything below mutates state the back thread may be reading mid-draw: GSConfig (read on
	// every draw; its strings are moved out just below), settings, ImGui font textures, texture
	// cache purges. The front only parses on this (MTGS) thread, so one drain up front quiesces
	// the back thread for the whole apply.
	if (g_gs_renderer)
		g_gs_renderer->DrainBackQueue();

	// Materialize pending copies and convert GPU targets back to GS memory under
	// the old encoding. The new device must never see those targets as linear Z.
	if (depth_change && g_gs_renderer)
	{
		g_gs_device->FlushBeforeReadback();
		g_gs_renderer->ReadbackTextureCache();
	}

	Pcsx2Config::GSOptions old_config(std::move(GSConfig));
	GSConfig = new_config;
	// The resolved back-thread setting belongs to the open renderer. A changed request that decides
	// differently reopens the renderer below, which resolves again.
	GSConfig.BackThreadResolved = old_config.BackThreadResolved;
	if (!g_gs_renderer)
		return;

	// Handle OSD scale changes by pushing a window resize through.
	if (new_config.OsdScale != old_config.OsdScale)
		ImGuiManager::RequestScaleUpdate();

	if (new_config.OsdFontPath != old_config.OsdFontPath)
		ImGuiManager::ReloadFonts();

	// Options which need a full teardown/recreate.
	const bool restart = !GSConfig.RestartOptionsAreEqual(old_config);
	if (restart || depth_change)
	{
		if (!GSreopen(true, true, restart ? GSConfig.Renderer : GSCurrentRenderer, &old_config))
			pxFailRel("Failed to do full GS reopen");
		return;
	}

	// Ensure upscale multiplier is in range.
	GSClampUpscaleMultiplier(GSConfig);

	// GSConfig was just replaced wholesale, so the cap has to be re-derived; old_config carries
	// the previous run's capped value and new_config carries none.
	GSApplyCopyRoadBlendingCap(GSConfig);

	// The back thread belongs to the renderer, not the device, and the decision on it only runs when
	// a renderer opens. A changed request (the thread placement turning the split on or off), or a
	// download mode change that would decide differently (Unsynchronized reads live GS memory from
	// the EE thread, which a running back thread leaves behind), reopens the renderer on the device
	// it has: the swapchain, the pipelines and the device's caches stay.
	if ((GSConfig.BackThread != old_config.BackThread || GSConfig.HWDownloadMode != old_config.HWDownloadMode) &&
		GSDecideBackThreadFor(GSConfig, GSCurrentRenderer).on != GSConfig.BackThreadResolved)
	{
		if (!GSreopen(false, true, GSCurrentRenderer, &old_config))
			pxFailRel("Failed to reopen GS renderer for a back thread change");

		return;
	}

	// Options which aren't using the global struct yet, so we need to recreate all GS objects.
	if (GSConfig.SWExtraThreads != old_config.SWExtraThreads ||
		GSConfig.SWExtraThreadsHeight != old_config.SWExtraThreadsHeight)
	{
		if (!GSreopen(false, true, GSConfig.Renderer, &old_config))
			pxFailRel("Failed to do quick GS reopen");

		return;
	}

	if (GSConfig.UserHacks_DisableRenderFixes != old_config.UserHacks_DisableRenderFixes ||
		GSConfig.UpscaleMultiplier != old_config.UpscaleMultiplier ||
		GSConfig.GetSkipCountFunctionId != old_config.GetSkipCountFunctionId ||
		GSConfig.BeforeDrawFunctionId != old_config.BeforeDrawFunctionId ||
		GSConfig.MoveHandlerFunctionId != old_config.MoveHandlerFunctionId)
	{
		g_gs_renderer->UpdateRenderFixes();
	}

	// renderer-specific options (e.g. auto flush, TC offset)
	g_gs_renderer->UpdateSettings(old_config);
	if (g_gs_front)
		g_gs_front->UpdateSettings(old_config);

	// reload texture cache when trilinear filtering or TC options change
	if (
		(GSIsHardwareRenderer() && GSConfig.HWMipmap != old_config.HWMipmap) ||
		GSConfig.TexturePreloading != old_config.TexturePreloading ||
		GSConfig.TriFilter != old_config.TriFilter ||
		GSConfig.GPUPaletteConversion != old_config.GPUPaletteConversion ||
		GSConfig.PreloadFrameWithGSData != old_config.PreloadFrameWithGSData ||
		GSConfig.UserHacks_CPUFBConversion != old_config.UserHacks_CPUFBConversion ||
		GSConfig.UserHacks_DisableDepthSupport != old_config.UserHacks_DisableDepthSupport ||
		GSConfig.UserHacks_DisablePartialInvalidation != old_config.UserHacks_DisablePartialInvalidation ||
		GSConfig.UserHacks_TextureInsideRt != old_config.UserHacks_TextureInsideRt ||
		GSConfig.UserHacks_CPUSpriteRenderBW != old_config.UserHacks_CPUSpriteRenderBW ||
		GSConfig.UserHacks_CPUCLUTRender != old_config.UserHacks_CPUCLUTRender ||
		GSConfig.UserHacks_GPUTargetCLUTMode != old_config.UserHacks_GPUTargetCLUTMode ||
		// The geometry hacks below all outlive the draw, because what they move ends up
		// baked into a cached target: native scaling swaps a target's texture for a
		// downscaled one and pins m_scale to 1, the rest shift vertices or texture
		// coordinates on the way in. Switch one off and a target the game doesn't redraw
		// keeps the old pixels — that's the ghosting people report as a stuck setting.
		GSConfig.UserHacks_NativeScaling != old_config.UserHacks_NativeScaling ||
		GSConfig.UserHacks_AlignSpriteX != old_config.UserHacks_AlignSpriteX ||
		GSConfig.UserHacks_MergePPSprite != old_config.UserHacks_MergePPSprite ||
		GSConfig.UserHacks_RoundSprite != old_config.UserHacks_RoundSprite ||
		GSConfig.UserHacks_HalfPixelOffset != old_config.UserHacks_HalfPixelOffset ||
		GSConfig.UserHacks_ForceEvenSpritePosition != old_config.UserHacks_ForceEvenSpritePosition ||
		GSConfig.UserHacks_NativePaletteDraw != old_config.UserHacks_NativePaletteDraw ||
		GSConfig.UserHacks_BilinearHack != old_config.UserHacks_BilinearHack ||
		GSConfig.UserHacks_TCOffsetX != old_config.UserHacks_TCOffsetX ||
		GSConfig.UserHacks_TCOffsetY != old_config.UserHacks_TCOffsetY)
	{
		if (GSConfig.UserHacks_ReadTCOnClose)
			g_gs_renderer->ReadbackTextureCache();
		g_gs_renderer->PurgeTextureCache(true, true, true);
		g_gs_device->ClearCurrent();
		g_gs_device->PurgePool();
	}

	// texture dumping/replacement options
	if (GSIsHardwareRenderer())
		GSTextureReplacements::UpdateConfig(old_config);

	// clear the hash texture cache since we might have replacements now
	// also clear it when dumping changes, since we want to dump everything being used
	// and when upscaling changes, so textures revert to native or are upscaled with the new mode
	if (GSConfig.LoadTextureReplacements != old_config.LoadTextureReplacements ||
		GSConfig.DumpReplaceableTextures != old_config.DumpReplaceableTextures ||
		GSConfig.TextureUpscale != old_config.TextureUpscale)
	{
		g_gs_renderer->PurgeTextureCache(true, false, true);
	}

	// Per-draw ledger. Writing on the true->false edge means a live capture is just
	// "turn it on, play the slow bit, turn it off" -- both edges drivable over PINE.
	if (GSConfig.DumpDrawLog != old_config.DumpDrawLog)
	{
		if (GSConfig.DumpDrawLog)
		{
			GSDrawLog::Reset();
			GSDrawLog::Start();
			Console.WriteLn("GSDrawLog: recording started.");
		}
		else
		{
			GSDrawLog::Stop();
			if (GSDrawLog::GetRecordCount() > 0)
				GSDrawLog::WriteCSV(Path::Combine(EmuFolders::Logs, "gs_drawlog.csv"));
		}
	}

	if (GSConfig.OsdShowGPU && !old_config.OsdShowGPU)
	{
		if (!g_gs_device->SetGPUTimingEnabled(true))
			GSConfig.OsdShowGPU = false;
	}

	if (GSConfig.OsdShowGPUStats != old_config.OsdShowGPUStats)
	{
		if (!g_gs_device->SetGPUPipelineStatisticsEnabled(GSConfig.OsdShowGPUStats))
			GSConfig.OsdShowGPUStats = false;
	}
}

void GSSetSoftwareRendering(bool software_renderer, GSInterlaceMode new_interlace)
{
	if (!g_gs_renderer)
		return;

	GSConfig.InterlaceMode = new_interlace;

	if (!GSIsHardwareRenderer() != software_renderer)
	{
		// Config might be SW, and we're switching to HW -> use Auto.
		const GSRendererType renderer = (software_renderer ? GSRendererType::SW :
			(GSConfig.Renderer == GSRendererType::SW ? GSRendererType::Auto : GSConfig.Renderer));
		if (!GSreopen(false, true, renderer, std::nullopt))
			pxFailRel("Failed to reopen GS for renderer switch.");
	}
}

bool GSSaveSnapshotToMemory(u32 window_width, u32 window_height, bool apply_aspect, bool crop_borders,
	u32* width, u32* height, std::vector<u32>* pixels)
{
	if (!g_gs_renderer)
		return false;

	return g_gs_renderer->SaveSnapshotToMemory(window_width, window_height, apply_aspect, crop_borders,
		width, height, pixels);
}

#ifdef _WIN32

void* GSAllocateWrappedMemory(size_t size, size_t repeat)
{
	// No static handle: the mapped views keep the section alive, so the handle
	// closes before returning and multiple wrapped allocations can coexist
	// (the two-object split runs two GSStates, each with a wrapped vm).
	const HANDLE fh = CreateFileMapping(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, size, nullptr);
	if (fh == NULL)
	{
		Console.Error("Failed to create file mapping of size %zu. WIN API ERROR:%u", size, GetLastError());
		return nullptr;
	}

	// Reserve the whole area with repeats.
	u8* base = static_cast<u8*>(VirtualAlloc2(
		GetCurrentProcess(), nullptr, repeat * size,
		MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS,
		nullptr, 0));
	if (base)
	{
		bool okay = true;
		for (size_t i = 0; i < repeat; i++)
		{
			// Everything except the last needs the placeholders split to map over them. Then map the same file over the region.
			u8* addr = base + i * size;
			if ((i != (repeat - 1) && !VirtualFreeEx(GetCurrentProcess(), addr, size, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) ||
				!MapViewOfFile3(fh, GetCurrentProcess(), addr, 0, size, MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE, nullptr, 0))
			{
				Console.Error("Failed to map repeat %zu of size %zu.", i, size);
				okay = false;

				for (size_t j = 0; j < i; j++)
					UnmapViewOfFile2(GetCurrentProcess(), addr, MEM_PRESERVE_PLACEHOLDER);
			}
		}

		if (okay)
		{
			DbgCon.WriteLn("fifo_alloc(): Mapped %zu repeats of %zu bytes at %p.", repeat, size, base);
			CloseHandle(fh);
			return base;
		}

		VirtualFreeEx(GetCurrentProcess(), base, 0, MEM_RELEASE);
	}

	Console.Error("Failed to reserve VA space of size %zu. WIN API ERROR:%u", size, GetLastError());
	CloseHandle(fh);
	return nullptr;
}

void GSFreeWrappedMemory(void* ptr, size_t size, size_t repeat)
{
	for (size_t i = 0; i < repeat; i++)
	{
		u8* addr = (u8*)ptr + i * size;
		UnmapViewOfFile2(GetCurrentProcess(), addr, MEM_PRESERVE_PLACEHOLDER);
	}

	VirtualFreeEx(GetCurrentProcess(), ptr, 0, MEM_RELEASE);
}

#else

#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

void* GSAllocateWrappedMemory(size_t size, size_t repeat)
{
	// No static fd: the mappings keep the shm object alive, so the descriptor
	// closes before returning and multiple wrapped allocations can coexist
	// (the two-object split runs two GSStates, each with a wrapped vm).
	// Creation routes through HostSys::CreateSharedMemory so iOS gets the
	// file-backed fallback (the bare shm_open the prior implementation used
	// is rejected by the iOS sandbox); the helper unlinks the name (or uses
	// memfd) immediately, so coexisting allocations never collide on it, and
	// it ftruncates to the requested size before returning.
	const std::string file_name = HostSys::GetFileMappingName("GS.mem");
	void* const handle = HostSys::CreateSharedMemory(file_name.c_str(), repeat * size);
	if (!handle)
	{
		std::fprintf(stderr,
			"GSAllocateWrappedMemory: HostSys::CreateSharedMemory failed "
			"(size=%zu repeat=%zu total=%zu)\n",
			size, repeat, repeat * size);
		return nullptr;
	}
	const int fd = static_cast<int>(reinterpret_cast<intptr_t>(handle));

	void* fifo = mmap(nullptr, size * repeat, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

	for (size_t i = 1; i < repeat; i++)
	{
		void* base = (u8*)fifo + size * i;
		u8* next = (u8*)mmap(base, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
		if (next != base)
			fprintf(stderr, "Fail to mmap contiguous segment\n");
	}

	close(fd);

	return fifo;
}

void GSFreeWrappedMemory(void* ptr, size_t size, size_t repeat)
{
	munmap(ptr, size * repeat);
}

#endif

std::pair<u8, u8> GSGetRGBA8AlphaMinMax(const void* data, u32 width, u32 height, u32 stride)
{
	GSVector4i minc = GSVector4i::xffffffff();
	GSVector4i maxc = GSVector4i::zero();

	const u8* ptr = static_cast<const u8*>(data);
	if ((width % 4) == 0)
	{
		for (u32 r = 0; r < height; r++)
		{
			const u8* rptr = ptr;
			for (u32 c = 0; c < width; c += 4)
			{
				const GSVector4i v = GSVector4i::load<false>(rptr);
				rptr += sizeof(GSVector4i);
				minc = minc.min_u32(v);
				maxc = maxc.max_u32(v);
			}

			ptr += stride;
		}
	}
	else
	{
		const u32 aligned_width = Common::AlignDownPow2(width, 4);
		static constexpr const GSVector4i masks[3][2] = {
			{GSVector4i::cxpr(0xFFFFFFFF, 0, 0, 0), GSVector4i::cxpr(0, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF)},
			{GSVector4i::cxpr(0xFFFFFFFF, 0xFFFFFFFF, 0, 0), GSVector4i::cxpr(0, 0, 0xFFFFFFFF, 0xFFFFFFFF)},
			{GSVector4i::cxpr(0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0), GSVector4i::cxpr(0, 0, 0, 0xFFFFFFFF)},
		};
		const u32 unaligned_pixels = width & 3;
		const GSVector4i last_mask_and = masks[unaligned_pixels - 1][0];
		const GSVector4i last_mask_or = masks[unaligned_pixels - 1][1];

		for (u32 r = 0; r < height; r++)
		{
			const u8* rptr = ptr;
			for (u32 c = 0; c < aligned_width; c += 4)
			{
				const GSVector4i v = GSVector4i::load<false>(rptr);
				rptr += sizeof(GSVector4i);
				minc = minc.min_u32(v);
				maxc = maxc.max_u32(v);
			}

			GSVector4i v;
			u32 vu;
			if (unaligned_pixels == 3)
			{
				v = GSVector4i::loadl(rptr);
				std::memcpy(&vu, rptr + sizeof(u32) * 2, sizeof(vu));
				v = v.insert32<2>(vu);
			}
			else if (unaligned_pixels == 2)
			{
				v = GSVector4i::loadl(rptr);
			}
			else
			{
				std::memcpy(&vu, rptr, sizeof(vu));
				v = GSVector4i::load(vu);
			}

			minc = minc.min_u32(v | last_mask_or);
			maxc = maxc.max_u32(v & last_mask_and);

			ptr += stride;
		}
	}

	return std::make_pair<u8, u8>(static_cast<u8>(minc.minv_u32() >> 24),
		static_cast<u8>(maxc.maxv_u32() >> 24));
}

static void HotkeyAdjustUpscaleMultiplier(const float delta)
{
	if (!g_gs_renderer)
		return;

	if (GSCurrentRenderer == GSRendererType::SW || GSCurrentRenderer == GSRendererType::Null)
	{
		Host::AddIconOSDMessage("UpscaleMultiplierChanged", ICON_FA_ARROW_UP_RIGHT_FROM_SQUARE,
								TRANSLATE_STR("GS", "Upscaling can only be changed while using the Hardware Renderer."), Host::OSD_QUICK_DURATION);
		return;
	}

	// Clamp logic mirrors GraphicsSettingsWidget::populateUpscaleMultipliers().
	float candidate_multiplier = EmuConfig.GS.UpscaleMultiplier + delta;
	const float max_multiplier = static_cast<float>(std::clamp(GSGetMaxUpscaleMultiplier(g_gs_device->GetMaxTextureSize()),
													10u, EmuConfig.GS.ExtendedUpscalingMultipliers ? 25u : 12u));

	std::string osd_message;
	if (candidate_multiplier <= 1)
	{
		candidate_multiplier = 1;
		osd_message = TRANSLATE_STR("GS", "Upscale multiplier set to native resolution.");
	}
	else if (candidate_multiplier >= max_multiplier)
	{
		candidate_multiplier = max_multiplier;
		osd_message = fmt::format(TRANSLATE_FS("GS", "Upscale multiplier maximized to {}x."), max_multiplier);
	}
	else
	{
		osd_message = fmt::format(TRANSLATE_FS("GS", "Upscale multiplier {} to {}x."),
							  delta > 0 ? TRANSLATE_STR("GS", "increased") : TRANSLATE_STR("GS", "decreased"), candidate_multiplier);
	}

	// Need to calculate our own target resolution. Reading after applying settings is a race condition.
	const GSVector2i base_resolution = g_gs_renderer ? g_gs_renderer->PCRTCDisplays.GetResolution() : GSVector2i(0, 0);
	const int target_iwidth = static_cast<int>(std::round(static_cast<float>(base_resolution.x) * candidate_multiplier));
	const int target_iheight = static_cast<int>(std::round(static_cast<float>(base_resolution.y) * candidate_multiplier));

	//: Leftmost value is an OSD message about the upscale multiplier. Values in parentheses are a resolution width (left) and height (right).
	Host::AddIconOSDMessage("UpscaleMultiplierChanged", ICON_FA_ARROW_UP_RIGHT_FROM_SQUARE,
							fmt::format(TRANSLATE_FS("GS", "{} ({} x {})"), osd_message, target_iwidth, target_iheight), Host::OSD_QUICK_DURATION);

	// This is pretty slow. We only really need to flush the TC and recompile shaders.
	// TODO(Stenzek): Make it faster at some point in the future.
	EmuConfig.GS.UpscaleMultiplier = candidate_multiplier;
	MTGS::ApplySettings();
}

static bool s_osd_hotkey_forced_simple = false;

static bool HasConfiguredOSD()
{
	return EmuConfig.GS.OsdShowSpeed || EmuConfig.GS.OsdShowFPS || EmuConfig.GS.OsdShowVPS ||
		   EmuConfig.GS.OsdShowResolution || EmuConfig.GS.OsdShowGSStats || EmuConfig.GS.OsdShowCPU ||
		   EmuConfig.GS.OsdShowGPU || EmuConfig.GS.OsdShowGPUDebug || EmuConfig.GS.OsdShowIndicators ||
		   EmuConfig.GS.OsdShowFrameTimes || EmuConfig.GS.OsdShowHardwareInfo || EmuConfig.GS.OsdShowVersion ||
		   EmuConfig.GS.OsdShowSettings || EmuConfig.GS.OsdshowPatches || EmuConfig.GS.OsdShowInputs ||
		   EmuConfig.GS.OsdShowInputRec || EmuConfig.GS.OsdShowTextureReplacements;
}

static void SetForcedSimpleOSD(bool enabled)
{
	s_osd_hotkey_forced_simple = enabled;
	GSConfig.OsdShowFPS = enabled;
	GSConfig.OsdShowVPS = enabled;
	GSConfig.OsdShowSpeed = enabled;
	GSConfig.OsdShowVersion = enabled;
	GSConfig.OsdShowIndicators = enabled;
	GSConfig.OsdMessagesPos = enabled ? OsdOverlayPos::TopLeft : OsdOverlayPos::None;
	GSConfig.OsdPerformancePos = enabled ? OsdOverlayPos::TopRight : OsdOverlayPos::None;
}

static void HotkeyToggleOSD()
{
	if (!HasConfiguredOSD())
	{
		SetForcedSimpleOSD(!s_osd_hotkey_forced_simple || GSConfig.OsdPerformancePos == OsdOverlayPos::None);
		return;
	}

	s_osd_hotkey_forced_simple = false;

	GSConfig.OsdShowSettings ^= EmuConfig.GS.OsdShowSettings;
	GSConfig.OsdshowPatches ^= EmuConfig.GS.OsdshowPatches;
	GSConfig.OsdShowInputs ^= EmuConfig.GS.OsdShowInputs;
	GSConfig.OsdShowInputRec ^= EmuConfig.GS.OsdShowInputRec;
	GSConfig.OsdShowTextureReplacements ^= EmuConfig.GS.OsdShowTextureReplacements;

	GSConfig.OsdMessagesPos =
		GSConfig.OsdMessagesPos == OsdOverlayPos::None ? EmuConfig.GS.OsdMessagesPos : OsdOverlayPos::None;
	GSConfig.OsdPerformancePos =
		GSConfig.OsdPerformancePos == OsdOverlayPos::None ? EmuConfig.GS.OsdPerformancePos : OsdOverlayPos::None;
}

BEGIN_HOTKEY_LIST(g_gs_hotkeys){"Screenshot", TRANSLATE_NOOP("Hotkeys", "Graphics"),
	TRANSLATE_NOOP("Hotkeys", "Save Screenshot"),
	[](s32 pressed) {
		if (!pressed)
		{
			MTGS::RunOnGSThread([]() { GSQueueSnapshot(std::string(), 0); });
		}
	}},
	{"GSDumpSingleFrame", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Save Single Frame GS Dump"),
		[](s32 pressed) {
			if (!pressed)
			{
				MTGS::RunOnGSThread([]() { GSQueueSnapshot(std::string(), 1); });
			}
		}},
	{"GSDumpMultiFrame", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Save Multi Frame GS Dump"),
		[](s32 pressed) {
			MTGS::RunOnGSThread([pressed]() {
				if (pressed > 0)
					GSQueueSnapshot(std::string(), std::numeric_limits<u32>::max());
				else
					GSStopGSDump();
			});
		}},
	{"ToggleSoftwareRendering", TRANSLATE_NOOP("Hotkeys", "Graphics"),
		TRANSLATE_NOOP("Hotkeys", "Toggle Software Rendering"),
		[](s32 pressed) {
			if (!pressed)
				MTGS::ToggleSoftwareRendering();
		}},
	{"IncreaseUpscaleMultiplier", TRANSLATE_NOOP("Hotkeys", "Graphics"),
		TRANSLATE_NOOP("Hotkeys", "Increase Upscale Multiplier"),
		[](s32 pressed) {
			if (!pressed)
				HotkeyAdjustUpscaleMultiplier(1.0f);
		}},
	{"DecreaseUpscaleMultiplier", TRANSLATE_NOOP("Hotkeys", "Graphics"),
		TRANSLATE_NOOP("Hotkeys", "Decrease Upscale Multiplier"),
		[](s32 pressed) {
			if (!pressed)
				HotkeyAdjustUpscaleMultiplier(-1.0f);
		}},
	{"ToggleOSD", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Toggle On-Screen Display"),
		[](s32 pressed) {
			if (!pressed)
				HotkeyToggleOSD();
		}},
	{"CycleAspectRatio", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Cycle Aspect Ratio"),
		[](s32 pressed) {
			if (pressed)
				return;

			// technically this races, but the worst that'll happen is one frame uses the old AR.
			EmuConfig.CurrentAspectRatio = static_cast<AspectRatioType>(
				(static_cast<int>(EmuConfig.CurrentAspectRatio) + 1) % static_cast<int>(AspectRatioType::MaxCount));
			Host::AddKeyedOSDMessage("CycleAspectRatio",
				fmt::format(TRANSLATE_FS("Hotkeys", "Aspect ratio set to '{}'."),
					Pcsx2Config::GSOptions::AspectRatioNames[static_cast<int>(EmuConfig.CurrentAspectRatio)]),
				Host::OSD_QUICK_DURATION);
		}},
	{"ToggleMipmapMode", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Toggle Hardware Mipmapping"),
		[](s32 pressed) {
			if (!pressed)
			{
				EmuConfig.GS.HWMipmap = !EmuConfig.GS.HWMipmap;
				Host::AddKeyedOSDMessage("ToggleMipmapMode",
					EmuConfig.GS.HWMipmap ?
						TRANSLATE_STR("Hotkeys", "Hardware mipmapping is now enabled.") :
						TRANSLATE_STR("Hotkeys", "Hardware mipmapping is now disabled."),
					Host::OSD_INFO_DURATION);
				MTGS::ApplySettings();
			}
		}},
	{"CycleInterlaceMode", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Cycle Deinterlace Mode"),
		[](s32 pressed) {
			if (pressed)
				return;

			static constexpr std::array<const char*, static_cast<int>(GSInterlaceMode::Count)> option_names = {{
				TRANSLATE_NOOP("Hotkeys", "Automatic"),
				TRANSLATE_NOOP("Hotkeys", "Off"),
				TRANSLATE_NOOP("Hotkeys", "Weave (Top Field First)"),
				TRANSLATE_NOOP("Hotkeys", "Weave (Bottom Field First)"),
				TRANSLATE_NOOP("Hotkeys", "Bob (Top Field First)"),
				TRANSLATE_NOOP("Hotkeys", "Bob (Bottom Field First)"),
				TRANSLATE_NOOP("Hotkeys", "Blend (Top Field First)"),
				TRANSLATE_NOOP("Hotkeys", "Blend (Bottom Field First)"),
				TRANSLATE_NOOP("Hotkeys", "Adaptive (Top Field First)"),
				TRANSLATE_NOOP("Hotkeys", "Adaptive (Bottom Field First)"),
			}};

			const GSInterlaceMode new_mode = static_cast<GSInterlaceMode>(
				(static_cast<s32>(EmuConfig.GS.InterlaceMode) + 1) % static_cast<s32>(GSInterlaceMode::Count));
			Host::AddKeyedOSDMessage("CycleInterlaceMode",
				fmt::format(
					TRANSLATE_FS("Hotkeys", "Deinterlace mode set to '{}'."), option_names[static_cast<s32>(new_mode)]),
				Host::OSD_QUICK_DURATION);

			EmuConfig.GS.InterlaceMode = new_mode;
			MTGS::RunOnGSThread([new_mode]() { GSConfig.InterlaceMode = new_mode; });
		}},
	{"CycleTVShader", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Cycle TV Shader"),
		[](s32 pressed) {
			if (pressed)
				return;

			static constexpr std::array<const char*, 8> option_names = {{
				TRANSLATE_NOOP("Hotkeys", "None (Default)"),
				TRANSLATE_NOOP("Hotkeys", "Scanline Filter"),
				TRANSLATE_NOOP("Hotkeys", "Diagonal Filter"),
				TRANSLATE_NOOP("Hotkeys", "Triangular Filter"),
				TRANSLATE_NOOP("Hotkeys", "Wave Filter"),
				TRANSLATE_NOOP("Hotkeys", "Lottes CRT"),
				TRANSLATE_NOOP("Hotkeys", "4xRGSS"),
				TRANSLATE_NOOP("Hotkeys", "NxAGSS"),
			}};

			const u32 new_shader = (EmuConfig.GS.TVShader + 1) % 8;
			Host::AddKeyedOSDMessage("CycleTVShader",
				fmt::format(
					TRANSLATE_FS("Hotkeys", "TV shader set to '{}'."), option_names[new_shader]),
				Host::OSD_QUICK_DURATION);

			EmuConfig.GS.TVShader = new_shader;
			MTGS::RunOnGSThread([new_shader]() { GSConfig.TVShader = new_shader; });
		}},
		{"CycleBlendingAccuracy", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Cycle Blending Accuracy"),
			[](s32 pressed) {
				if (pressed)
					return;

				static constexpr std::array<const char*, static_cast<u8>(AccBlendLevel::MaxCount)> s_blending_option_names = {{
					TRANSLATE_NOOP("Hotkeys_BlendAcc", "Minimum"),
					TRANSLATE_NOOP("Hotkeys_BlendAcc", "Basic"),
					TRANSLATE_NOOP("Hotkeys_BlendAcc", "Medium"),
					TRANSLATE_NOOP("Hotkeys_BlendAcc", "High"),
					TRANSLATE_NOOP("Hotkeys_BlendAcc", "Full"),
					TRANSLATE_NOOP("Hotkeys_BlendAcc", "Maximum"),
				}};

				const AccBlendLevel new_blend_mode = static_cast<AccBlendLevel>(
					(static_cast<u8>(EmuConfig.GS.AccurateBlendingUnit) + 1) % static_cast<u8>(AccBlendLevel::MaxCount));
				Host::AddKeyedOSDMessage("CycleBlendingAccuracy",
					fmt::format(
						TRANSLATE_FS("Hotkeys", "Blending Accuracy set to {}."), s_blending_option_names[static_cast<u8>(new_blend_mode)]),
					Host::OSD_QUICK_DURATION);

				EmuConfig.GS.AccurateBlendingUnit = new_blend_mode;
				MTGS::RunOnGSThread([new_blend_mode]() {
					// Read by every queued draw; switch between draws, not under them.
					GSDrainBackQueue();
					GSConfig.AccurateBlendingUnit = new_blend_mode;
				});
			}},
	{"ToggleTextureDumping", TRANSLATE_NOOP("Hotkeys", "Graphics"), TRANSLATE_NOOP("Hotkeys", "Toggle Texture Dumping"),
		[](s32 pressed) {
			if (!pressed)
			{
				EmuConfig.GS.DumpReplaceableTextures = !EmuConfig.GS.DumpReplaceableTextures;
				Host::AddKeyedOSDMessage("ToggleTextureReplacements",
					EmuConfig.GS.DumpReplaceableTextures ? TRANSLATE_STR("Hotkeys", "Texture dumping is now enabled.") :
														   TRANSLATE_STR("Hotkeys", "Texture dumping is now disabled."),
					Host::OSD_INFO_DURATION);
				MTGS::ApplySettings();
			}
		}},
	{"ToggleTextureReplacements", TRANSLATE_NOOP("Hotkeys", "Graphics"),
		TRANSLATE_NOOP("Hotkeys", "Toggle Texture Replacements"),
		[](s32 pressed) {
			if (!pressed)
			{
				EmuConfig.GS.LoadTextureReplacements = !EmuConfig.GS.LoadTextureReplacements;
				Host::AddKeyedOSDMessage("ToggleTextureReplacements",
					EmuConfig.GS.LoadTextureReplacements ?
						TRANSLATE_STR("Hotkeys", "Texture replacements are now enabled.") :
						TRANSLATE_STR("Hotkeys", "Texture replacements are now disabled."),
					Host::OSD_INFO_DURATION);
				MTGS::ApplySettings();
			}
		}},
	{"ReloadTextureReplacements", TRANSLATE_NOOP("Hotkeys", "Graphics"),
		TRANSLATE_NOOP("Hotkeys", "Reload Texture Replacements"),
		[](s32 pressed) {
			if (!pressed)
			{
				if (!EmuConfig.GS.LoadTextureReplacements)
				{
					Host::AddKeyedOSDMessage("ReloadTextureReplacements",
						TRANSLATE_STR("Hotkeys", "Texture replacements are not enabled."), Host::OSD_INFO_DURATION);
				}
				else
				{
					Host::AddKeyedOSDMessage("ReloadTextureReplacements",
						TRANSLATE_STR("Hotkeys", "Reloading texture replacements..."), Host::OSD_INFO_DURATION);
					MTGS::RunOnGSThread(&GSTextureReplacements::ReloadPack);
				}
			}
		}},
	END_HOTKEY_LIST()
