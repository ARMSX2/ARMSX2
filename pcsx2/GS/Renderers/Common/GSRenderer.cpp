// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineDraw.h"
#include "ImGui/FullscreenUI.h"
#include "ImGui/ImGuiManager.h"
#include "DebugTools/PineImage.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "GS/Renderers/Common/GSFieldShiftPolicy.h"
#include "GS/Renderers/Common/GSInterlaceModePolicy.h"
#include "GS/Renderers/Common/GSPresentationPolicy.h"
#include "GS/Renderers/Common/GSSnapshotPolicy.h"
#include "GS/DriverReport/GSDriverReport.h"
#include "GS/GSDump.h"
#include "GS/GSDumpBundle.h"
#include "GS/GSGL.h"
#include "GS/GSPerfMon.h"
#include "GS/GSRemotePlay.h"
#include "GS/GSUtil.h"
#include "GSDumpReplayer.h"
#ifdef ENABLE_VULKAN
#include "GS/Renderers/Vulkan/GSLsfg.h"
#include "GS/Renderers/Vulkan/VKLibretro.h"
#endif
#ifdef ENABLE_OPENGL
#include "GS/Renderers/OpenGL/GLLibretro.h"
#endif
#include "Host.h"
#include "PerformanceMetrics.h"
#include "common/HostSys.h" // GetCPUTicks — present-cap pacer
#include "pcsx2/Config.h"
#include "VMManager.h"

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Image.h"
#include "common/Path.h"
#include "common/StringUtil.h"
#include "common/Timer.h"

#include "fmt/format.h"
#include "IconsFontAwesome.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <thread>
#include <mutex>

static void DumpGSPrivRegs(const GSPrivRegSet& r, const std::string& filename);

static constexpr std::array<PresentShader, 8> s_tv_shader_indices = {
	PresentShader::COPY, PresentShader::SCANLINE,
	PresentShader::DIAGONAL_FILTER, PresentShader::TRIANGULAR_FILTER,
	PresentShader::COMPLEX_FILTER, PresentShader::LOTTES_FILTER,
	PresentShader::SUPERSAMPLE_4xRGSS, PresentShader::SUPERSAMPLE_AUTO};

static std::deque<std::thread> s_screenshot_threads;
static std::mutex s_screenshot_threads_mutex;

// Where the last GS dump request is, for GSGetDumpStatus(). The GS thread writes these (QueueSnapshot
// and VSync both run on it) and any thread reads. The counts are stored before the phase that makes
// them meaningful, with release, so a reader that sees the phase sees its counts.
static std::atomic<u32> s_dump_phase{static_cast<u32>(GSDumpPhase::Idle)};
static std::atomic<u32> s_dump_vsyncs_to_open{0};
static std::atomic<u32> s_dump_vsyncs_to_recorded{0};
// GS thread only: vsyncs seen, and the count when the current dump request was accepted.
static u32 s_vsync_count = 0;
static u32 s_dump_request_vsync = 0;

static void SetDumpPhase(GSDumpPhase phase)
{
	s_dump_phase.store(static_cast<u32>(phase), std::memory_order_release);
}

GSDumpStatus GSGetDumpStatus()
{
	// The phase first: the counts it vouches for were stored before it was.
	const GSDumpPhase phase = static_cast<GSDumpPhase>(s_dump_phase.load(std::memory_order_acquire));
	return GSDumpStatus{phase, s_dump_vsyncs_to_open.load(std::memory_order_relaxed),
		s_dump_vsyncs_to_recorded.load(std::memory_order_relaxed)};
}

std::unique_ptr<GSRenderer> g_gs_renderer;

// Since we read this on the EE thread, we can't put it in the renderer, because
// we might be switching while the other thread reads it.
static GSVector4 s_last_draw_rect;

// Last time we reset the renderer due to a GPU crash, if any.
static Common::Timer::Value s_last_gpu_reset_time;

// Screen alignment
static GSDisplayAlignment s_display_alignment = GSDisplayAlignment::Center;
// Android portrait (GitHub #375): top-align the render instead of vertically centering it,
// so the bottom of a tall screen is free for touch controls. Applied only when the window
// is portrait (height > width); read live per-present. Default on; user can switch to Center.
static bool s_portrait_render_top = true;
// Pixels to leave clear at the top of a portrait window when top-aligning. Supplied by the Android
// side from the display cutout, so a punch-hole or notch camera does not sit on top of the image.
// Zero everywhere else; only consulted on the top-align path, which by definition has spare room
// below it (that space is what the touch controls occupy).
static int s_portrait_render_top_inset = 0;
// Android landscape: top-align the render instead of vertically centering it. Foldables and
// clamshell controllers (Backbone and friends) open the screen DOWNWARD, so a centred image sits
// awkwardly low and the letterbox lands where the hinge/controller is — reported as the one thing
// keeping those users on another emulator. Default off (centre), so nothing changes unless asked.
static bool s_landscape_render_top = false;
// Side-by-side VR (GSSetSideBySideVR): the frame drawn once in each half of the window, for phone
// headsets. Off unless a frontend turns it on.
static bool s_sbs_vr = false;
static int s_sbs_vr_size = 80;
static int s_sbs_vr_distance = 0;
static int s_sbs_vr_height = 0;

// Defined further down alongside the present path. Forward-declared because Merge() needs the
// frame's on-screen rect to size the RetroArch shader chain, and it runs before them.
static GSVector4i CalculateDrawSrcRect(const GSTexture* src, const GSVector2i real_size);
static GSVector4 CalculateDrawDstRect(s32 window_width, s32 window_height, const GSVector4i& src_rect,
	const GSVector2i& src_size, GSDisplayAlignment alignment, bool flip_y, bool is_progressive);

GSRenderer::GSRenderer()
	: m_shader_time_start(Common::Timer::GetCurrentValue())
{
	s_last_draw_rect = GSVector4::zero();
}

GSRenderer::~GSRenderer() = default;

void GSRenderer::Reset(bool hardware_reset)
{
	// Clear the current display texture.
	if (hardware_reset)
		g_gs_device->ClearCurrent();

	// Whatever the field-shift detector had in flight belonged to the old device state.
	m_field_shift.Reset();

	GSState::Reset(hardware_reset);
}

void GSRenderer::Destroy()
{
	// A request that was still waiting or recording will not be served; a poller must not wait on it.
	SetDumpPhase(GSDumpPhase::Idle);

	// The probe target and its readback buffer belong to the device, which is torn down right
	// after this. Hand them back while it still exists.
	m_field_shift.Reset();
}

void GSRenderer::ReleaseDeviceObjects()
{
	// The field-shift detector keeps its probe target between rounds, and the CLUT keeps its GPU
	// palette textures between draws.
	m_field_shift.Reset();
	m_mem.m_clut.ReleaseGPUTextures();
	if (m_mem_target != this)
		m_mem_target->m_mem.m_clut.ReleaseGPUTextures();
}

void GSRenderer::UpdateRenderFixes()
{
}

template <GSRenderer::MergeMode merge_mode>
bool GSRenderer::Merge(int field)
{
	// Before anything below can reallocate the target it points at or return early.
	g_gs_device->ClearShaderChainSource();
	GSVector2i fs(0, 0);
	GSTexture* tex[3] = { nullptr, nullptr, nullptr };
	float tex_scale[3] = { 0.0f, 0.0f, 0.0f };
	int y_offset[3] = { 0, 0, 0 };
	const bool feedback_merge = m_regs->EXTWRITE.WRITE == 1;

	// Need to do this here, if the user has Anti-Blur enabled, these offsets can get wiped out/changed.
	const bool game_deinterlacing = (PCRTCDisplays.PCRTCDisplays[0].prevFramebufferOffsets.y != PCRTCDisplays.PCRTCDisplays[0].framebufferOffsets.y) !=
	                                (PCRTCDisplays.PCRTCDisplays[1].prevFramebufferOffsets.y != PCRTCDisplays.PCRTCDisplays[1].framebufferOffsets.y);

	// Only need to check the right/bottom on software renderer, hardware always gets the full texture then cuts a bit out later.
	if (PCRTCDisplays.FrameRectMatch() && !PCRTCDisplays.FrameWrap() && !feedback_merge)
	{
		tex[0] = GetOutput(-1, tex_scale[0], y_offset[0]);
		tex[1] = tex[0]; // saves one texture fetch
		y_offset[1] = y_offset[0];
		tex_scale[1] = tex_scale[0];
	}
	else
	{
		const bool use_rc1 =
			PCRTCDisplays.PCRTCDisplays[0].enabled &&                    // RC1 enabled.
				(!(m_regs->PMODE.MMOD == 1 && m_regs->PMODE.ALP == 0) || // Blend RC1 with non-zero alpha.
				(m_regs->PMODE.AMOD == 0) ||                             // Use alpha of RC1.
				(feedback_merge && m_regs->EXTBUF.FBIN == 0));           // Use RC1 for feedback merge.

		// The following two flags determine if RC1 output completely overwrites RC2 output
		// due to the alpha used for blending and the respective rectangles of the outputs.
		const bool rc1_contains_rc2 =
			PCRTCDisplays.PCRTCDisplays[0].displayRect.rcontains(PCRTCDisplays.PCRTCDisplays[1].displayRect);

		const bool rc1_overwrites_rc2 = use_rc1 && rc1_contains_rc2 && m_regs->PMODE.MMOD == 1 && m_regs->PMODE.ALP == 255;

		const bool use_rc2 =
			PCRTCDisplays.PCRTCDisplays[1].enabled &&                // RC2 enabled.
				((m_regs->PMODE.SLBG == 0 && !rc1_overwrites_rc2) || // Blending RC2 and not overwritten by RC1.
				(m_regs->PMODE.AMOD == 1) ||                         // Use alpha of RC2.
				(feedback_merge && m_regs->EXTBUF.FBIN == 1));       // Use RC2 for feedback merge.

		if (use_rc1)
			tex[0] = GetOutput(0, tex_scale[0], y_offset[0]);
		if (use_rc2)
			tex[1] = GetOutput(1, tex_scale[1], y_offset[1]);
		if (feedback_merge)
			tex[2] = GetFeedbackOutput(tex_scale[2]);
	}

	if (!tex[0] && !tex[1])
	{
		// Clear out the MAD buffer as some remnants of the previously shown frame came be left over, causing a flash for one frame.
		if (GSConfig.InterlaceMode == GSInterlaceMode::Automatic || GSConfig.InterlaceMode >= GSInterlaceMode::AdaptiveTFF)
		{
			GSTexture* mad_tex = g_gs_device->GetMAD();

			if (mad_tex)
			{
				g_gs_device->ClearRenderTarget(mad_tex, 0);
				mad_tex = nullptr;
			}
		}

		// Both circuits off still outputs BGCOLOR on real hardware.
		if (PCRTCDisplays.PCRTCDisplays[0].enabled || PCRTCDisplays.PCRTCDisplays[1].enabled)
		{
			m_real_size = GSVector2i(0, 0);
			return false;
		}
	}

	s_n++;

	// Progressive frames have no temporal deinterlacing state to preserve. Once the active
	// outputs have been resolved, a frame which will not be presented can therefore omit the
	// display merge and all following post-processing without affecting emulated GS memory.
	if constexpr (merge_mode == MergeMode::SkipFinalComposition)
	{
		if (m_scanmask_used)
			m_scanmask_used--;
		return true;
	}

	GSVector4 src_gs_read[2] = {};
	GSVector4 dst[3] = {};
	// Filled in only for a circuit whose shifted read would fall above its own rect in the texture,
	// where the sampler's clamp cannot supply the rect's first row (see below).
	GSDevice::MergeTopBand top_band[2] = {};
	// Device rows at the top of the merge target each circuit's picture was pushed past. The target
	// is cleared, so for the field that moved down, nothing drew those rows.
	GSFieldPadRows top_pad[2] = {};

	// Use offset for bob deinterlacing always, extra offset added later for FFMD mode.
	const bool scanmask_frame = m_scanmask_used && abs(PCRTCDisplays.PCRTCDisplays[0].displayRect.y - PCRTCDisplays.PCRTCDisplays[1].displayRect.y) != 1;

	// At an integer upscale of 2 or more a field render has that many device rows per field line,
	// and the s'th of them is the scene at display line 2j+f+s -- so the render already holds EVERY
	// display line of the screen at that field's moment. A weave can only replace half of them with
	// lines from a different moment. Present it as it stands instead, and let the FFMD offset be
	// the only correction (see below). Requires every enabled circuit to actually be at that scale:
	// a target that was downscaled back to native holds half the lines and still needs the weave.
	const float upscale = GetUpscaleMultiplier();
	const int upscale_rows = static_cast<int>(upscale);
	bool field_render_is_whole_picture =
		(upscale_rows >= 2) && (static_cast<float>(upscale_rows) == upscale) && !feedback_merge;
	for (int i = 0; i < 2 && field_render_is_whole_picture; i++)
	{
		if (PCRTCDisplays.PCRTCDisplays[i].enabled && tex[i] && tex_scale[i] != upscale)
			field_render_is_whole_picture = false;
	}
	field_render_is_whole_picture &= isReallyInterlaced() && !m_scanmask_used;

	// A movie is playing while the IPU keeps decoding pictures (see SelectGSInterlaceMode).
	const u32 video_decodes = GSGetVideoDecodeCount();
	if (video_decodes != m_video_decode_count)
	{
		m_video_decode_count = video_decodes;
		m_video_merges_left = VIDEO_MERGES;
	}
	else if (m_video_merges_left > 0)
	{
		m_video_merges_left--;
	}

	// FFMD (half frames) requires blend deinterlacing, so automatically use that. Same when SCANMSK is used but not blended in the merge circuit (Alpine Racer 3).
	// Centralised in GSInterlaceModePolicy.h so the progressive pass-through case (shader_mode -1)
	// is pinned by static_assert and unit tests rather than resting on the sign behaviour of a
	// shift. Ported from sashkinbro/EmuCoreX.
	const GSInterlaceModeSelection interlace_selection = SelectGSInterlaceMode(
		static_cast<int>(GSConfig.InterlaceMode),
		GSConfig.InterlaceMode == GSInterlaceMode::Automatic,
		game_deinterlacing,
		m_regs->SMODE2.FFMD,
		scanmask_frame,
		field_render_is_whole_picture,
		GSConfig.MovieCombDeinterlace && m_video_merges_left > 0);
	const int field2 = interlace_selection.field_offset;
	const bool present_field_direct = interlace_selection.present_field_direct;
	int mode = interlace_selection.shader_mode;
	bool is_bob = GSConfig.InterlaceMode == GSInterlaceMode::BobTFF || GSConfig.InterlaceMode == GSInterlaceMode::BobBFF;

	// Half the field-mode titles move their projection half a display line between fields, so their
	// consecutive field renders are one native line apart and need the offset to line up; the rest
	// draw the identical picture on both fields, and giving them the offset is what makes a still
	// picture jitter a line every frame. The detector watches the frames and says, defaulting to
	// shift until it has an answer.
	bool apply_field_shift = false;
	if (present_field_direct && !GSConfig.DisableInterlaceOffset)
	{
		apply_field_shift = m_field_shift.WantsShift();
	}

	// FastMAD (mode 3) stores four fields in a two-bank history target. Older Mali-G57 Vulkan drivers
	// can expose stale/alternating banks during reconstruction; Bob isn't a safe fallback (its
	// alternating field phase makes the whole picture move vertically). Use weave+blend (mode 2)
	// instead, and suppress the FFMD merge offset so both passes keep a fixed coordinate system.
	// Ported from sashkinbro/EmuCoreX.
	const bool stable_mad_fallback = (mode == 3 && g_gs_device->Features().broken_mad_deinterlace);
	if (stable_mad_fallback)
		mode = 2;

	for (int i = 0; i < 2; i++)
	{
		 const GSPCRTCRegs::PCRTCDisplay& curCircuit = PCRTCDisplays.PCRTCDisplays[i];

		if (!curCircuit.enabled || !tex[i])
			continue;

		const GSVector4 scale = GSVector4(tex_scale[i]);

		// dst is the final destination rect with offset on the screen.
		dst[i] = scale * GSVector4(curCircuit.displayRect);
		const float unshifted_top = dst[i].y;

		// src_gs_read is the size which we're really reading from GS memory.
		src_gs_read[i] = ((GSVector4(curCircuit.framebufferRect) + GSVector4(0, y_offset[i], 0, y_offset[i])) * scale) / GSVector4(tex[i]->GetSize()).xyxy();

		float interlace_offset = 0.0f;
		if (present_field_direct)
		{
			// The offset is no longer a nudge before a deinterlace pass; it is the entire
			// correction, so it is applied only to the games that move between fields.
			if (apply_field_shift)
				interlace_offset = (scale.y) * static_cast<float>(field ^ field2);
		}
		else if (isReallyInterlaced() && m_regs->SMODE2.FFMD && !is_bob && !stable_mad_fallback && !GSConfig.DisableInterlaceOffset && GSConfig.InterlaceMode != GSInterlaceMode::Off)
		{
			interlace_offset = (scale.y) * static_cast<float>(field ^ field2);
		}
		// Scanmask frame offsets. It's gross, I'm sorry but it sucks.
		if (m_scanmask_used)
		{
			int displayIntOffset = PCRTCDisplays.PCRTCDisplays[i].displayRect.y - PCRTCDisplays.PCRTCDisplays[1 - i].displayRect.y;

			if (displayIntOffset > 0)
			{
				displayIntOffset &= 1;
				dst[i].y -= displayIntOffset * scale.y;
				dst[i].w -= displayIntOffset * scale.y;
				interlace_offset += displayIntOffset;
			}
		}

		if (present_field_direct)
		{
			// Move what is READ rather than where it is drawn. Screen row r gets the source content
			// of row r - offset either way, so every drawn pixel is identical; the difference is at
			// the top edge, where shifting the destination leaves rows the cleared merge target
			// never drew (AC5's black row 1) and shifting the source asks the sampler for rows
			// above the rect and gets the clamp -- the first drawn row, repeated, which is the fill
			// the interlace shaders do by hand. Every backend's merge sampler clamps on both axes.
			// The bottom is the same under both: the shifted field's last rows of source content
			// fall off the screen, and no band appears.
			const float dst_span = dst[i].w - dst[i].y;
			if (interlace_offset != 0.0f && dst_span > 0.0f)
			{
				const float src_per_dst_row = (src_gs_read[i].w - src_gs_read[i].y) / dst_span;
				const float src_shift = interlace_offset * src_per_dst_row;

				// The clamp is at the TEXTURE's edge, which is the rect's own first row only when
				// the rect starts at the texture top. When DISPFB.DBY (or a whole-page offset into
				// the target) puts it lower, the clamp would hand back rows this circuit does not
				// own, so the merge draws the band itself. Every field-mode title in the corpus
				// that shifts has DBY = 0, so this costs them nothing and cannot move their pixels.
				const GSFieldShiftTopBand band = GSComputeFieldShiftTopBand(
					curCircuit.framebufferRect.y + y_offset[i], src_gs_read[i].y, dst[i].y,
					interlace_offset, tex[i]->GetHeight());
				if (band.enabled)
				{
					top_band[i].src = GSVector4(src_gs_read[i].x, band.src_v, src_gs_read[i].z, band.src_v);
					top_band[i].dst = GSVector4(dst[i].x, band.dst_top, dst[i].z, band.dst_bottom);
					top_band[i].enabled = true;
				}

				src_gs_read[i] -= GSVector4(0.0f, src_shift, 0.0f, src_shift);

				// The band owns its rows, so the main draw starts below it.
				const GSFieldShiftMainTop main_top =
					GSFieldShiftMainDrawBelowBand(band, dst[i].y, src_gs_read[i].y, src_shift);
				dst[i].y = main_top.dst_top;
				src_gs_read[i].y = main_top.src_top_v;
			}

			// The shift here moves what is read, so no destination row is left undrawn above the
			// picture and there is nothing for the deinterlacer to pad.
			top_pad[i] = {};
		}
		else
		{
			dst[i] += GSVector4(0.0f, interlace_offset, 0.0f, interlace_offset);

			// Whole rows, from where this circuit's rect starts: at a fractional scale the offset is
			// not a whole number of rows, and a rect lower on the screen leaves its hole lower too.
			// 2 rows at 2x, 1 at 1.5x.
			top_pad[i] = GSComputeFieldPadRows(unshifted_top, dst[i].y);
		}
	}

	if (feedback_merge && tex[2])
	{
		const GSVector4 scale = GSVector4(tex_scale[2]);
		GSVector4i feedback_rect;

		feedback_rect.left = m_regs->EXTBUF.WDX;
		feedback_rect.right = feedback_rect.left + ((m_regs->EXTDATA.WW + 1) / ((m_regs->EXTDATA.SMPH - m_regs->DISP[m_regs->EXTBUF.FBIN].DISPLAY.MAGH) + 1));
		feedback_rect.top = m_regs->EXTBUF.WDY;
		feedback_rect.bottom = ((m_regs->EXTDATA.WH + 1) * (2 - m_regs->EXTBUF.WFFMD)) / ((m_regs->EXTDATA.SMPV - m_regs->DISP[m_regs->EXTBUF.FBIN].DISPLAY.MAGV) + 1);

		dst[2] = GSVector4(scale * GSVector4(feedback_rect.rsize()));
	}

	const GSVector2i resolution = PCRTCDisplays.GetResolution();
	fs = GSVector2i(static_cast<int>(static_cast<float>(resolution.x) * GetUpscaleMultiplier()),
		static_cast<int>(static_cast<float>(resolution.y) * GetUpscaleMultiplier()));

	m_real_size = GSVector2i(fs.x, fs.y);

	if ((tex[0] || tex[1]) && (tex[0] == tex[1]) && (src_gs_read[0] == src_gs_read[1]).alltrue() && (dst[0] == dst[1]).alltrue() &&
		(PCRTCDisplays.PCRTCDisplays[0].displayRect == PCRTCDisplays.PCRTCDisplays[1].displayRect).alltrue() &&
		(PCRTCDisplays.PCRTCDisplays[0].framebufferRect == PCRTCDisplays.PCRTCDisplays[1].framebufferRect).alltrue() &&
		!feedback_merge && !m_regs->PMODE.SLBG)
	{
		// the two outputs are identical, skip drawing one of them (the one that is alpha blended)
		tex[0] = nullptr;
	}

	const u32 c = (m_regs->BGCOLOR.U32[0] & 0x00FFFFFFu) | (m_regs->PMODE.ALP << 24);
	g_gs_device->Merge(tex, src_gs_read, dst, top_band, fs, m_regs->PMODE, m_regs->EXTBUF, c);

	// Show the detector this field, offset and all. It is told which offset was applied so it can
	// take it back out and measure what the GAME did between fields. Costs nothing once decided.
	if (present_field_direct && (tex[0] || tex[1]) && !GSConfig.DisableInterlaceOffset)
	{
		m_field_shift.Update(g_gs_device->GetCurrent(), fs, upscale_rows,
			apply_field_shift ? (upscale_rows * (field ^ field2)) : 0, field ^ field2);
	}

	if ((tex[0] || tex[1]) && isReallyInterlaced() && GSConfig.InterlaceMode != GSInterlaceMode::Off)
	{
		const float offset = is_bob ? (tex[1] ? tex_scale[1] : tex_scale[0]) : 0.0f;

		// Device rows at the top of the merge that nothing drew for this field. In FFMD mode the
		// loop above pushed one field's picture down by a native line, and the merge target is
		// cleared, so the weave and MAD passes would otherwise read a hole there. Read from the same
		// circuit the bob offset is taken from.
		const GSFieldPadRows field_pad = top_pad[tex[1] ? 1 : 0];

		// The comb pass works in the native lines of the circuit's picture. The field on screen shows
		// the framebuffer lines of its parity, which start at the framebuffer rect's top.
		const int circuit = tex[1] ? 1 : 0;
		const int fb_top = PCRTCDisplays.PCRTCDisplays[circuit].framebufferRect.y + y_offset[circuit];
		const int interlace_field = (mode == 4) ? (field ^ field2 ^ (fb_top & 1)) : (field ^ field2);
		g_gs_device->Interlace(fs, interlace_field, mode, offset, field_pad, tex_scale[circuit], dst[circuit].y);
		if (PineImage::Pending()) [[unlikely]]
			PineImage::Interlace(mode, interlace_field);
	}

	// Adaptive deinterlacing consumes prior fields. A skipped interlaced frame must update that
	// history, but it does not need optional visual filters or output-size shader work.
	if constexpr (merge_mode == MergeMode::InterlaceHistoryOnly)
	{
		if (m_scanmask_used)
			m_scanmask_used--;
		return true;
	}

	if (GSConfig.ShadeBoost)
		g_gs_device->ShadeBoost();

	if (GSConfig.FXAA)
		g_gs_device->FXAA();

	// RetroArch (.slangp) shader chain runs last in the post-process chain, so it sees the
	// finished frame the way the user actually sees it (ShadeBoost/FXAA included).
	//
	// It renders at the frame's ON-SCREEN size, not the internal one. Shaders that generate
	// detail per output pixel — CRT scanlines above all — must run at display pixel density:
	// generated at 640x448 and then upscaled to a 1080p window, one scanline lands on ~2.4
	// screen pixels, so the presenter's filtering smears them into the uneven, wrong-looking
	// pattern reported on an AYN Thor. RetroArch itself renders the chain into the viewport
	// for exactly this reason.
	//
	// The target MUST be the aspect-corrected draw rect, not the raw window. librashader maps
	// the whole input to the whole viewport, so a 16:9 target for a 4:3 frame stretches the
	// picture — and CalculateDrawDstRect derives its rect from the aspect-ratio SETTING, not
	// from the texture, so it would then letterbox the already-stretched result instead of
	// correcting it. Matching the draw rect keeps the final present a 1:1 blit.
	//
	// m_real_size is left alone: in CalculateDrawSrcRect it only scales the Crop
	// values (with no crop the src rect is the whole texture either way), so holding it at the
	// internal size keeps crop proportional to the frame rather than to the shaded target.
	if (GSConfig.ShaderChainEnabled && !GSConfig.ShaderChainPreset.empty())
	{
		if (GSTexture* const pre_chain = g_gs_device->GetCurrent())
		{
			// Laid out like the present lays it out: in the presentation size, which is the window's
			// with the axes swapped under a 90 or 270 degree display rotation.
			const GSVector4i pre_src(CalculateDrawSrcRect(pre_chain, m_real_size));
			const GSVector2i pres_size = g_gs_device->GetPresentationSize();
			const GSVector4 pre_dst(CalculateDrawDstRect(pres_size.x,
				pres_size.y, pre_src, pre_chain->GetSize(), s_display_alignment,
				g_gs_device->UsesLowerLeftOrigin(), GetVideoMode() == GSVideoMode::SDTV_480P));
			const GSVector2i on_screen(
				static_cast<int>(std::floor((pre_dst.z - pre_dst.x) + 0.5f)),
				static_cast<int>(std::floor((pre_dst.w - pre_dst.y) + 0.5f)));
			g_gs_device->ApplyShaderChain(on_screen);
		}
	}

	// Sharpens biinear at lower resolutions, almost nearest but with more uniform pixels.
	const GSVector2i pres_size = g_gs_device->GetPresentationSize();
	if (GSConfig.LinearPresent == GSPostBilinearMode::BilinearSharp && (pres_size.x > fs.x || pres_size.y > fs.y))
	{
		g_gs_device->Resize(pres_size.x, pres_size.y);
	}

	if (m_scanmask_used)
		m_scanmask_used--;

	return true;
}

GSVector2i GSRenderer::GetInternalResolution()
{
	return m_real_size;
}

float GSRenderer::GetModXYOffset()
{
	if (GSConfig.UserHacks_HalfPixelOffset == GSHalfPixelOffset::Normal)
	{
		float mod_xy = GetUpscaleMultiplier();
		const int rounded_mod_xy = static_cast<int>(std::round(mod_xy));
		if (rounded_mod_xy > 1)
		{
			if (!(rounded_mod_xy & 1))
				return mod_xy += 0.2f;
			else if (!(rounded_mod_xy & 2))
				return mod_xy += 0.3f;
			else
				return mod_xy += 0.1f;
		}
	}

	return 0.0f;
}

static float GetCurrentAspectRatioFloat(bool is_progressive)
{
	switch (GSConfig.AspectRatio)
	{
		default:
		// We don't know the AR of the display here, nor we care about it
		case AspectRatioType::Stretch:
		case AspectRatioType::RAuto4_3_3_2:
			if (EmuConfig.CurrentCustomAspectRatio > 0.f)
				return EmuConfig.CurrentCustomAspectRatio;
			else if (is_progressive)
				return 3.0f / 2.0f;
			else
				return 4.0f / 3.0f;
		case AspectRatioType::R4_3:
			return 4.0f / 3.0f;
		case AspectRatioType::R16_9:
			return 16.0f / 9.0f;
		case AspectRatioType::R10_7:
			return 10.0f / 7.0f;
		case AspectRatioType::R21_9:
			return 21.0f / 9.0f;
		case AspectRatioType::R20_9:
			return 20.0f / 9.0f;
		case AspectRatioType::R19_5_9:
			return 19.5f / 9.0f;
		case AspectRatioType::Custom:
			// Clamped, not trusted: a 0 or negative would divide by zero downstream.
			return std::clamp(GSConfig.CustomAspectRatio, 0.5f, 5.0f);
	}
}

static GSVector4 CalculateDrawDstRect(s32 window_width, s32 window_height, const GSVector4i& src_rect, const GSVector2i& src_size, GSDisplayAlignment alignment, bool flip_y, bool is_progressive)
{
	const float f_width = static_cast<float>(window_width);
	const float f_height = static_cast<float>(window_height);
	const float clientAr = f_width / f_height;

	float targetAr = clientAr;
	if (EmuConfig.CurrentAspectRatio == AspectRatioType::RAuto4_3_3_2)
	{
		if (is_progressive)
			targetAr = 3.0f / 2.0f;
		else
			targetAr = 4.0f / 3.0f;
		// Fall back on the custom aspect ratio set by patches (e.g. 16:9, 21:9)
		if (EmuConfig.CurrentCustomAspectRatio > 0.f)
			targetAr = EmuConfig.CurrentCustomAspectRatio;
	}
	else if (EmuConfig.CurrentAspectRatio == AspectRatioType::R4_3)
	{
		targetAr = 4.0f / 3.0f;
	}
	else if (EmuConfig.CurrentAspectRatio == AspectRatioType::R16_9)
	{
		targetAr = 16.0f / 9.0f;
	}
	else if (EmuConfig.CurrentAspectRatio == AspectRatioType::R10_7)
	{
		targetAr = 10.0f / 7.0f;
	}
	else if (EmuConfig.CurrentAspectRatio == AspectRatioType::R21_9)
	{
		targetAr = 21.0f / 9.0f;
	}
	else if (EmuConfig.CurrentAspectRatio == AspectRatioType::R20_9)
	{
		targetAr = 20.0f / 9.0f;
	}
	else if (EmuConfig.CurrentAspectRatio == AspectRatioType::R19_5_9)
	{
		targetAr = 19.5f / 9.0f;
	}
	else if (EmuConfig.CurrentAspectRatio == AspectRatioType::Custom)
	{
		targetAr = std::clamp(GSConfig.CustomAspectRatio, 0.5f, 5.0f);
	}

	const float crop_adjust = (static_cast<float>(src_rect.width()) / static_cast<float>(src_size.x)) /
		(static_cast<float>(src_rect.height()) / static_cast<float>(src_size.y));

	const double arr = (targetAr * crop_adjust) / clientAr;
	float target_width = f_width;
	float target_height = f_height;
	if (arr < 1)
		target_width = std::floor(f_width * arr + 0.5f);
	else if (arr > 1)
		target_height = std::floor(f_height / arr + 0.5f);

	target_height *= GSConfig.StretchY / 100.0f;

	if (GSConfig.IntegerScaling)
	{
		// make the target height a whole multiple of the picture's height
		float t_height = static_cast<double>(src_rect.height());

		// If using Bilinear (Shape) the image will be prescaled to larger than the window, so we need to unscale it.
		if (GSConfig.LinearPresent == GSPostBilinearMode::BilinearSharp && src_rect.width() > 0 && src_rect.height() > 0)
		{
			const GSVector2i resolution = g_gs_renderer->PCRTCDisplays.GetResolution();
			const GSVector2i fs = GSVector2i(static_cast<int>(static_cast<float>(resolution.x) * g_gs_renderer->GetUpscaleMultiplier()),
				static_cast<int>(static_cast<float>(resolution.y) * g_gs_renderer->GetUpscaleMultiplier()));

			const GSVector2i pres_size = g_gs_device->GetPresentationSize();
			if (pres_size.x > fs.x || pres_size.y > fs.y)
				t_height *= static_cast<float>(fs.y) / src_rect.height();
		}

		// A whole number of screen rows for each line of the picture, with the width following
		// the aspect ratio. PS2 pixels are not square and the picture's width differs from game
		// to game (512, 640, 704...) while it is shown at one aspect ratio, so a factor taken
		// from the width gives two games with the same number of lines different sizes, and
		// lines of uneven height.
		const float scale = (t_height > 0.0f) ? (target_height / t_height) : 0.0f;
		if (scale > 1.0f)
		{
			const float adjust = std::floor(scale) / scale;
			target_width = target_width * adjust;
			target_height = target_height * adjust;
		}
	}

	float target_x, target_y;
	if (target_width >= f_width)
	{
		target_x = -((target_width - f_width) * 0.5f);
	}
	else
	{
		switch (alignment)
		{
			case GSDisplayAlignment::Center:
				target_x = (f_width - target_width) * 0.5f;
				break;
			case GSDisplayAlignment::RightOrBottom:
				target_x = (f_width - target_width);
				break;
			case GSDisplayAlignment::LeftOrTop:
			default:
				target_x = 0.0f;
				break;
		}
	}
	const bool is_portrait_window_outer = window_height > window_width;
	if (target_height >= f_height)
	{
		// The render is TALLER than the window, so the overflow is normally split evenly and the
		// image is cropped at both edges. Top-align instead when asked: anchor the top edge and let
		// the crop fall entirely at the bottom.
		//
		// ★ This branch is the one landscape actually takes. A 4:3 game on a wide phone fills the
		// height and pillarboxes the sides, so there is no vertical slack and the `else` below never
		// runs — which is exactly why the landscape setting appeared to do nothing at first.
		target_y = (s_landscape_render_top && !is_portrait_window_outer)
			? 0.0f
			: -((target_height - f_height) * 0.5f);
	}
	else
	{
		// Android #375: top-align the render in a PORTRAIT window (bottom stays free for
		// touch controls). Vertical only — horizontal alignment (target_x) is unchanged.
		const bool is_portrait_window = is_portrait_window_outer;
		GSDisplayAlignment v_align = alignment;
		if ((s_portrait_render_top && is_portrait_window) ||
			(s_landscape_render_top && !is_portrait_window))
			v_align = GSDisplayAlignment::LeftOrTop;
		switch (v_align)
		{
			case GSDisplayAlignment::Center:
				target_y = (f_height - target_height) * 0.5f;
				break;
			case GSDisplayAlignment::RightOrBottom:
				target_y = (f_height - target_height);
				break;
			case GSDisplayAlignment::LeftOrTop:
			default:
				// Push clear of a notch/punch-hole camera when the host asked for it. Only applies
				// to the top-align case; this branch already knows the render is shorter than the
				// window, so shifting it down cannot clip the bottom.
				target_y = (s_portrait_render_top && window_height > window_width)
					? static_cast<float>(s_portrait_render_top_inset)
					: 0.0f;
				break;
		}
	}

	GSVector4 ret(target_x, target_y, target_x + target_width, target_y + target_height);

	if (flip_y)
	{
		const float height = ret.w - ret.y;
		ret.y = static_cast<float>(window_height) - ret.w;
		ret.w = ret.y + height;
	}

	return ret;
}

/// The two eye rects of side-by-side VR. Each half of the window holds a box s_sbs_vr_size percent
/// of the half, moved within the room left over by the distance and height settings; the frame is
/// fitted into each box at its aspect ratio and centred there. The display alignment and render-top
/// options do not apply: a headset's lenses are centred on its halves.
static void CalculateSideBySideRects(s32 window_width, s32 window_height, const GSVector4i& src_rect,
	const GSVector2i& src_size, bool flip_y, bool is_progressive, GSVector4* left, GSVector4* right)
{
	const float half_w = static_cast<float>(window_width) * 0.5f;
	const float full_h = static_cast<float>(window_height);
	const float scale = static_cast<float>(std::clamp(s_sbs_vr_size, 30, 100)) / 100.0f;
	const float box_w = std::max(half_w * scale, 1.0f);
	const float box_h = std::max(full_h * scale, 1.0f);
	const float room_x = (half_w - box_w) * 0.5f;
	const float room_y = (full_h - box_h) * 0.5f;
	const float apart = room_x * static_cast<float>(std::clamp(s_sbs_vr_distance, -100, 100)) / 100.0f;
	const float box_y = room_y + room_y * static_cast<float>(std::clamp(s_sbs_vr_height, -100, 100)) / 100.0f;
	const float left_box_x = room_x - apart;
	const float right_box_x = half_w + room_x + apart;

	const GSVector4 fit = CalculateDrawDstRect(static_cast<s32>(box_w), static_cast<s32>(box_h), src_rect, src_size,
		GSDisplayAlignment::Center, false, is_progressive);
	const float fit_w = fit.z - fit.x;
	const float fit_h = fit.w - fit.y;
	const float in_x = (box_w - fit_w) * 0.5f;
	float top = box_y + (box_h - fit_h) * 0.5f;
	if (flip_y)
		top = full_h - (top + fit_h);
	*left = GSVector4(left_box_x + in_x, top, left_box_x + in_x + fit_w, top + fit_h);
	*right = GSVector4(right_box_x + in_x, top, right_box_x + in_x + fit_w, top + fit_h);
}

/// Draws [current] at [draw_rect], or at both eye rects while side-by-side VR is on.
static void PresentFrameRects(GSTexture* current, const GSVector4i& src_rect, const GSVector4& src_uv,
	const GSVector4& draw_rect, bool is_progressive, float shader_time, bool force_linear = false)
{
	const PresentShader shader = s_tv_shader_indices[GSConfig.TVShader];
	const Filter filter = BilnIf(force_linear || GSConfig.LinearPresent != GSPostBilinearMode::Off);
	if (!s_sbs_vr)
	{
		g_gs_device->PresentRect(current, src_uv, nullptr, draw_rect, shader, shader_time, filter);
		return;
	}
	const GSVector2i pres_size = g_gs_device->GetPresentationSize();
	GSVector4 left, right;
	CalculateSideBySideRects(pres_size.x, pres_size.y, src_rect, current->GetSize(), g_gs_device->UsesLowerLeftOrigin(),
		is_progressive, &left, &right);
	g_gs_device->PresentRect(current, src_uv, nullptr, left, shader, shader_time, filter);
	g_gs_device->PresentRect(current, src_uv, nullptr, right, shader, shader_time, filter);
}

static GSVector4i CalculateDrawSrcRect(const GSTexture* src, const GSVector2i real_size)
{
	const GSVector2i size(src->GetSize());
	const GSVector2 scale = GSVector2(size.x, size.y) / GSVector2(real_size.x, real_size.y).max(GSVector2(0.1f, 0.1f));
	const float upscale = GSIsHardwareRenderer() ? GSConfig.UpscaleMultiplier : 1;
	// Upscaled hardware rendering often leaves garbage in the outermost row/column, so trim one
	// native pixel off every edge.
	const int trim = (GSConfig.TrimUpscaledEdges && upscale >= 2.0f) ? 1 : 0;
	const int left = static_cast<int>(static_cast<float>((GSConfig.Crop[0] + trim) * scale.x) * upscale);
	const int top = static_cast<int>(static_cast<float>((GSConfig.Crop[1] + trim) * scale.y) * upscale);
	const int right =  size.x - static_cast<int>(static_cast<float>((GSConfig.Crop[2] + trim) * scale.x) * upscale);
	const int bottom = size.y - static_cast<int>(static_cast<float>((GSConfig.Crop[3] + trim) * scale.y) * upscale);
	return GSVector4i(left, top, right, bottom);
}

static const char* GetScreenshotSuffix()
{
	static constexpr const char* suffixes[static_cast<u8>(GSScreenshotFormat::Count)] = {
		"png", "jpg", "webp"};
	return suffixes[static_cast<u8>(GSConfig.ScreenshotFormat)];
}

// `announce` false is a screenshot that goes into a dump's zip: the file is gone by the time the OSD
// would name it, and the dump's own message names the zip. `quiet` also drops the failure message.
static void CompressAndWriteScreenshot(std::string filename, u32 width, u32 height, std::vector<u32> pixels, bool announce = true,
	bool quiet = false)
{
	RGBA8Image image;
	image.SetPixels(width, height, std::move(pixels));

	std::string key(fmt::format("GSScreenshot_{}", filename));

	if (announce && !GSDumpReplayer::IsRunner())
	{
		Host::AddIconOSDMessage(key, ICON_FA_CAMERA,
			fmt::format(TRANSLATE_FS("GS", "Saving screenshot to '{}'."), Path::GetFileName(filename)), 60.0f);
	}

	// maybe std::async would be better here.. but it's definitely worth threading, large screenshots take a while to compress.
	std::unique_lock lock(s_screenshot_threads_mutex);
	s_screenshot_threads.emplace_back([key = std::move(key), filename = std::move(filename), image = std::move(image),
										  quality = GSConfig.ScreenshotQuality, announce, quiet]() {
		if (image.SaveToFile(filename.c_str(), quality))
		{
			if (announce && !GSDumpReplayer::IsRunner())
			{
				Host::AddIconOSDMessage(std::move(key), ICON_FA_CAMERA,
					fmt::format(TRANSLATE_FS("GS", "Saved screenshot to '{}'."), Path::GetFileName(filename)),
					Host::OSD_INFO_DURATION);
			}
		}
		else if (!quiet)
		{
			Host::AddIconOSDMessage(std::move(key), ICON_FA_CAMERA,
				fmt::format(TRANSLATE_FS("GS", "Failed to save screenshot to '{}'."), Path::GetFileName(filename),
					Host::OSD_ERROR_DURATION));
		}

		// remove ourselves from the list, if the GS thread is waiting for us, we won't be in there
		const auto this_id = std::this_thread::get_id();
		std::unique_lock lock(s_screenshot_threads_mutex);
		for (auto it = s_screenshot_threads.begin(); it != s_screenshot_threads.end(); ++it)
		{
			if (it->get_id() == this_id)
			{
				it->detach();
				s_screenshot_threads.erase(it);
				break;
			}
		}
	});
}

void GSJoinSnapshotThreads()
{
	std::unique_lock lock(s_screenshot_threads_mutex);
	while (!s_screenshot_threads.empty())
	{
		std::thread save_thread(std::move(s_screenshot_threads.front()));
		s_screenshot_threads.pop_front();
		lock.unlock();
		save_thread.join();
		lock.lock();
	}
}

// What was live when the GPU died, as one greppable block for the emulog.
//
// A lost device is almost always the driver refusing something we asked it to do, and the ask is
// visible in the feature set rather than in the crash. The Mali r44p1 blob is the worked example:
// it loses the Vulkan device under attachment-feedback-loop and mishandles in-tile framebuffer
// fetch on GL, both of which are the accurate-blending destination read. Neither is deducible from
// "host GPU lost" -- and nothing else in the log says which blend path the device had picked,
// because that decision is made from driver strings at startup and never restated.
//
// So this exists to make the report actionable rather than to change behaviour: a user who says
// "it crashed on my handheld" now hands us the driver build and the exact blend configuration that
// killed it. Keep it to facts we can act on -- identity, the destination-read path, and the
// settings that steer it.
static std::string DescribeDeviceForLossReport()
{
	static constexpr const char* blend_level_names[] = {
		"Minimum", "Basic", "Medium", "High", "Full", "Maximum"};

	const GSDevice::FeatureSupport& f = g_gs_device->Features();

	// The destination read is the thing most likely to have killed us, so name the path in words
	// rather than making a reader reconstruct it from three booleans.
	const char* blend_path;
	if (f.framebuffer_fetch)
		blend_path = f.framebuffer_fetch_orders_overlap ? "in-tile framebuffer fetch (orders overlap)" :
														 "in-tile framebuffer fetch (barrier still taken on overlap)";
	else if (f.texture_barrier)
		blend_path = "texture barrier";
	else if (f.multidraw_fb_copy)
		blend_path = "render-target copy per primitive group";
	else
		blend_path = "render-target copy per draw";

	const u8 blend_level = static_cast<u8>(GSConfig.AccurateBlendingUnit);

	// Every backend's driver info is several lines (the GL version string, the Vulkan driver and
	// conformance versions, the device name), and the driver build is the single most useful field
	// in here -- it is what identifies r44p1. Indent its continuation lines so the block stays one
	// visually contiguous report instead of three lines that look like unrelated log output.
	const std::string driver_info = StringUtil::ReplaceAll(g_gs_device->GetDriverInfo(), "\n", "\n  ");

	return fmt::format(
		"  Renderer: {}\n"
		"  {}\n"
		"  Destination read: {}\n"
		"  framebuffer_fetch={} texture_barrier={} multidraw_fb_copy={} depth_feedback={}\n"
		"  Blending accuracy: {}, DisableFramebufferFetch={}, OverrideTextureBarriers={}",
		Pcsx2Config::GSOptions::GetRendererName(GSGetCurrentRenderer()), driver_info, blend_path,
		f.framebuffer_fetch, f.texture_barrier, f.multidraw_fb_copy, f.depth_feedback,
		(blend_level < std::size(blend_level_names)) ? blend_level_names[blend_level] : "?",
		static_cast<bool>(GSConfig.DisableFramebufferFetch), static_cast<int>(GSConfig.OverrideTextureBarriers));
}

bool GSRenderer::BeginPresentFrame(bool frame_skip)
{
	Host::BeginPresentFrame();

	const GSDevice::PresentResult res = g_gs_device->BeginPresent(frame_skip);
	if (res == GSDevice::PresentResult::FrameSkipped)
	{
		// If we're skipping a frame, we need to reset imgui's state, since
		// we won't be calling EndPresentFrame().
		ImGuiManager::SkipFrame();
		return false;
	}
	else if (res == GSDevice::PresentResult::OK)
	{
		// All good!
		return true;
	}

	// Describe the device BEFORE anything below touches it. The abort path never returns and the
	// recovery path destroys the device, so this is the last point at which the driver identity and
	// the feature set that caused the loss can still be read.
	const std::string device_description = DescribeDeviceForLossReport();
	Console.Error(fmt::format("Host GPU device lost. Configuration in use at the time:\n{}", device_description));

	// Frame generation's compute passes are the likeliest cause when they were running: drivers that
	// run the renderer fine have faulted in them. They stay off on this GPU and driver from here on,
	// so the reopen below and the next game start run without them instead of losing the device
	// again. Recorded before the abort check, so the next start is clean even if this one aborts.
	// Such a loss is exempt from that check: turning frame generation off already breaks the loop,
	// and a user who switches it back on soon after an earlier loss should get the same fallback.
#ifdef ENABLE_VULKAN
	const bool frame_generation_was_running = GSLsfg::IsActive();
	if (frame_generation_was_running)
		GSLsfg::NoteDeviceLost();
#else
	constexpr bool frame_generation_was_running = false;
#endif

	// If we're constantly crashing on something in particular, we don't want to end up in an
	// endless reset loop.. that'd probably end up leaking memory and/or crashing us for other
	// reasons. So just abort in such case.
	//
	// A configuration the driver cannot survive reaches this deterministically: the recovery below
	// rebuilds the identical device, so the second loss follows the first within a frame or two.
	// That makes this the normal end state for such a device rather than the rare one, and it fires
	// before the OSD warning further down -- so from the user's side it is an unexplained crash and
	// this message is the whole bug report. Say what died.
	const Common::Timer::Value current_time = Common::Timer::GetCurrentValue();
	if (!frame_generation_was_running && s_last_gpu_reset_time != 0 &&
		Common::Timer::ConvertValueToSeconds(current_time - s_last_gpu_reset_time) < 15.0f)
	{
		pxFailRel(fmt::format("Host GPU lost too many times, device is probably completely wedged.\n{}",
			device_description)
					  .c_str());
	}
	s_last_gpu_reset_time = current_time;

	// Device lost, something went really bad.
	// Let's just toss out everything, and try to hobble on.
	if (!GSreopen(true, false, GSGetCurrentRenderer(), std::nullopt))
	{
		pxFailRel(
			fmt::format("Failed to recreate GS device after loss.\n{}", device_description).c_str());
		return false;
	}

	// First frame after reopening is definitely going to be trash, so skip it.
	Host::AddIconOSDMessage("GSDeviceLost", ICON_FA_TRIANGLE_EXCLAMATION,
		frame_generation_was_running ?
			TRANSLATE_SV("GS", "Frame generation made the GPU fail and has been turned off. The game continues without it. To try it again, switch it off and on in the settings.") :
			TRANSLATE_SV("GS", "Host GPU device encountered an error and was recovered. This may have broken rendering."),
		Host::OSD_CRITICAL_ERROR_DURATION);
	return false;
}

void GSRenderer::EndPresentFrame()
{
	if (GSDumpReplayer::IsReplayingDump())
		GSDumpReplayer::RenderUI();

	FullscreenUI::Render();
	ImGuiManager::RenderOSD();
	g_gs_device->EndPresent();
	ImGuiManager::NewFrame();
}

void GSRenderer::SubmitVsync(u32 field, bool registers_written, const std::optional<GSFieldShow::Field>& show)
{
	m_show_at_vsync = show;

	// VSYNC is never queued: present runs on the MTGS thread behind a drain, so
	// the back thread stays off the GSDevice on present paths entirely (which
	// is also what keeps SW + GL-present devices legal in queued modes).
	DrainBackQueue();

	GSBackQueue::VsyncRecord rec;
	rec.field = field;
	rec.registers_written = registers_written;
	// The back thread advances the draw and transfer serials as it executes records, so this has
	// to follow the drain.
	rec.idle_frame = IsIdleFrame();
	ExecVsyncRecord(rec);
}

void GSRenderer::ExecVsyncRecord(const GSBackQueue::VsyncRecord& rec)
{
	VSync(rec.field, rec.registers_written, rec.idle_frame);
}

#ifdef __ANDROID__
// Remote play: where the picture goes in the stream's frame, as fractions of it (x, y, width,
// height). The aspect ratio is kept, with black around the picture; a stretched picture fills the
// frame, since the viewer's screen does its own stretching.
static GSVector4 RemotePlayArea(const GSVector4& draw_rect)
{
	const u32 size = GSRemotePlay::g_max_size.load(std::memory_order_relaxed);
	const float frame_w = static_cast<float>(size >> 16);
	const float frame_h = static_cast<float>(size & 0xffff);
	const float draw_w = draw_rect.z - draw_rect.x;
	const float draw_h = draw_rect.w - draw_rect.y;
	if (GSConfig.AspectRatio == AspectRatioType::Stretch || frame_w <= 0.0f || frame_h <= 0.0f || draw_w <= 0.0f ||
		draw_h <= 0.0f)
	{
		return GSVector4(0.0f, 0.0f, 1.0f, 1.0f);
	}

	// draw_rect is in the window as the player holds it, so a rotated screen needs no correction.
	const float ratio = (draw_w / draw_h) / (frame_w / frame_h);
	if (ratio >= 1.0f)
		return GSVector4(0.0f, (1.0f - 1.0f / ratio) * 0.5f, 1.0f, 1.0f / ratio);
	return GSVector4((1.0f - ratio) * 0.5f, 0.0f, ratio, 1.0f);
}
#endif

void GSRenderer::ShowField(const GSFieldShow::Field& show)
{
	const u32 field = show.field;
	const bool idle_frame = IsIdleFrame();
	m_new_picture |= show.new_picture;
	m_picture_since_present |= show.new_picture;

	bool skip_frame = false;
	if (GSConfig.SkipDuplicateFrames)
	{
		bool is_unique_frame;
		switch (PerformanceMetrics::GetInternalFPSMethod())
		{
		case PerformanceMetrics::InternalFPSMethod::GSPrivilegedRegister:
			is_unique_frame = show.new_picture || show.registers_changed;
			break;
		case PerformanceMetrics::InternalFPSMethod::DISPFBBlit:
			is_unique_frame = show.new_picture;
			break;
		default:
			is_unique_frame = true;
			break;
		}

		if (!is_unique_frame && m_skipped_duplicate_frames < MAX_SKIPPED_DUPLICATE_FRAMES)
		{
			m_skipped_duplicate_frames++;
			skip_frame = true;
		}
		else
		{
			m_skipped_duplicate_frames = 0;
		}
	}

	// ★ Manual frame skip and the max-presented-FPS cap. Both were fully implemented in GS.cpp with
	// JNI setters wired to live UI controls, and both had ZERO readers — GSGetManualFrameSkip() and
	// GSGetMaxPresentInterval() were never called, so the in-game "Frame Skip" picker (0..5) and the
	// FPS cap silently did nothing. The GS.cpp comments named this exact function as the reader, so
	// the consumer was lost rather than never written. Restored here.
	//
	// Manual skipping omits presentation only. Platform-opted FPS caps may additionally omit final
	// composition after Merge() has verified the current outputs; emulation and GS writes still run.
	m_fps_cap_present_skip = false;
	{
		const u32 manual_skip = GSGetManualFrameSkip();
		if (manual_skip > 0)
		{
			// Present 1 frame in every (manual_skip + 1).
			m_manual_frameskip_phase = (m_manual_frameskip_phase + 1) % (manual_skip + 1);
			if (m_manual_frameskip_phase != 0)
				skip_frame = true;
		}
		else
		{
			m_manual_frameskip_phase = 0;
		}
	}
	if (!skip_frame)
	{
		if (!GSGetPresentCapSuspended())
		{
			const u64 interval = GSGetMaxPresentInterval();
			if (interval == 0)
				m_present_cap.Reset();
			else if (!m_present_cap.ShouldPresent(GetCPUTicks(), interval))
				skip_frame = m_fps_cap_present_skip = true;
		}
		else
		{
			// Turbo owns presentation cadence while a custom cap is active. Re-prime
			// from the next normal frame instead of carrying a stale deadline forward.
			m_present_cap.Reset();
		}
	}

	// The GS has already processed draw commands and framebuffer writes before VSync. A cap-skipped
	// frame can omit display-only work when no image consumer is active.
	// Interlaced frames take a separate history-only path below so temporal deinterlacing remains
	// correct. Requiring an actual cap-created skip keeps duplicate/manual skips on master's
	// original full-render path when the default 60 FPS mode is selected.
	const bool request_skipped_final_render =
		m_fps_cap_present_skip && GSGetPresentCapRenderSkip() &&
		GSIsHardwareRenderer() &&
		m_regs->EXTWRITE.WRITE == 0 &&
		m_snapshot.empty() && !m_dump && m_dump_frames == 0 &&
		!GSConfig.ShouldDump(s_n, g_perfmon.GetFrame()) && g_gs_device->GetCurrent() != nullptr;

	const u64 draws_before = s_n;
	const u64 transfers_before = s_transfer_n;
	bool merged_frame;
	if (!request_skipped_final_render)
	{
		// Compile-time specialization leaves the default 60 FPS path with the same
		// full Merge() work and no per-frame merge-mode checks.
		merged_frame = Merge<MergeMode::Full>(field);
	}
	else if (isReallyInterlaced() && GSConfig.InterlaceMode != GSInterlaceMode::Off)
	{
		merged_frame = Merge<MergeMode::InterlaceHistoryOnly>(field);
	}
	else
	{
		merged_frame = Merge<MergeMode::SkipFinalComposition>(field);
	}
	const bool skipped_final_render = request_skipped_final_render && merged_frame;
	const bool blank_frame = !merged_frame;
	if (PineDraw::Active()) [[unlikely]]
		PineDraw::Frame(merged_frame && !skipped_final_render ? g_gs_device->GetCurrent() : nullptr, field);
	if (PineImage::Pending()) [[unlikely]]
	{
		PineImage::Frame frame;
		frame.field = field;
		frame.draw = draws_before;
		frame.transfer = transfers_before;
		frame.pmode = m_regs->PMODE.U64;
		frame.smode2 = m_regs->SMODE2.U64;
		frame.dispfb = {m_regs->DISP[0].DISPFB.U64, m_regs->DISP[1].DISPFB.U64};
		frame.display = {m_regs->DISP[0].DISPLAY.U64, m_regs->DISP[1].DISPLAY.U64};
		frame.interlaced = isReallyInterlaced();
		frame.newPicture = show.new_picture;
		frame.registersChanged = show.registers_changed;
		GSTexture* const current = g_gs_device->GetCurrent();
		if (current && merged_frame && !skipped_final_render)
		{
			frame.width = current->GetWidth();
			frame.height = current->GetHeight();
			const GSVector4i rect = CalculateDrawSrcRect(current, m_real_size);
			frame.src = {rect.x, rect.y, rect.z, rect.w};
		}
		PineImage::Capture(frame, merged_frame, skipped_final_render);
	}
	// Run length, not just "was blank": the policy below distinguishes a single alternating blank
	// (an interlaced-field artefact, safe to drop) from a run of them (a fade the game is actually
	// drawing, which must be presented).
	if (!skipped_final_render)
		m_consecutive_blank_frames = blank_frame ? (m_consecutive_blank_frames + 1) : 0;

	// Merge counts as a draw, and is not one the game made.
	m_last_draw_n += s_n - draws_before;

#ifdef __ANDROID__
	// Suppress only startup blanks, before the GS has produced any output. Mid-game blank/fade
	// frames must take the normal present path: explicit APIs such as Vulkan need that path to
	// submit the recorded command buffer and finalize texture state for the following frame.
	// See GSPresentationPolicy.h. Ported from sashkinbro/EmuCoreX.
	//
	// ...but never suppress a blank that has an OSD message or a toast on top of it. With Skip BIOS
	// on there is no boot animation, so the game shows a black screen with no GS output for a while,
	// and the RetroAchievements "achievements loaded" toast posts into exactly that window. Skipping
	// the present means EndPresentFrame() — and with it the OSD/notification draw — never runs, so
	// the toast is queued but invisible until something forces a real present (opening the pause
	// menu, which is why it appears there and vanishes on back-out). Presenting a blank with content
	// on it is precisely what the pause menu already does here, and is safe: the swapchain image is
	// acquired and ImGui draws over black.
	const bool skip_blank = ShouldSkipAndroidBlankFrame(
		blank_frame,
		g_gs_device->GetCurrent() != nullptr,
		g_gs_device->GetRenderAPI() == RenderAPI::Vulkan,
		m_consecutive_blank_frames) &&
		!ImGuiManager::HasPresentableOverlayContent();
#else
	constexpr bool skip_blank = false;
#endif

	// Skip presentation when running uncapped while vsync is on. ShouldSkipPresentingFrame()
	// consumes the present-throttle credit when it answers "present", so it belongs last in
	// this disjunction and nowhere else in the function — see its declaration.
	if (skip_frame || skip_blank || g_gs_device->ShouldSkipPresentingFrame())
	{
		if (BeginPresentFrame(true))
			EndPresentFrame();

		if (!skip_frame)
			PerformanceMetrics::OnFrameShown();
	}
	else
	{

		g_perfmon.EndFrame(idle_frame);

		if ((g_perfmon.GetFrame() & 0x1f) == 0)
			g_perfmon.Update();

		// Little bit ugly, but we can't do CAS inside the render pass.
		GSVector4i src_rect;
		GSVector4 src_uv, draw_rect;
		GSTexture* current = g_gs_device->GetCurrent();
		bool metalfx_ran = false;
		if (current && !blank_frame)
		{
			// Libretro: the output canvas is a backbuffer this side sizes, not
			// a real window, so track the merged frame — expanded to the target
			// aspect ratio (the internal-resolution screenshot rule) and
			// clamped to the geometry advertised to the frontend — so internal
			// upscale survives the present pass. Resize before the draw rect
			// below is computed so the whole frame stays consistent.
			//
			// The GL handoff does the same. Its canvas stayed at the 640x448 it
			// started with, so a 512x448 picture was stretched into a 597x448
			// box with bars and handed over at 640x448: the frontend then scaled
			// it a second time, to the wrong shape.
			float max_canvas_width = 0.0f;
			float max_canvas_height = 0.0f;
#ifdef ENABLE_VULKAN
			if (VKLibretro::Active)
			{
				max_canvas_width = static_cast<float>(VKLibretro::kMaxCanvasWidth);
				max_canvas_height = static_cast<float>(VKLibretro::kMaxCanvasHeight);
			}
#endif
#ifdef ENABLE_OPENGL
			if (GLLibretro::Active)
			{
				max_canvas_width = static_cast<float>(GLLibretro::kMaxCanvasWidth);
				max_canvas_height = static_cast<float>(GLLibretro::kMaxCanvasHeight);
			}
#endif
			if (max_canvas_width > 0.0f)
			{
				const float aspect = GetCurrentAspectRatioFloat(GetVideoMode() == GSVideoMode::SDTV_480P);
				float fwidth = static_cast<float>(current->GetWidth());
				float fheight = static_cast<float>(current->GetHeight());
				if (fwidth / fheight >= aspect)
					fheight = fwidth / aspect;
				else
					fwidth = fheight * aspect;
				const float clamp_scale = std::min({1.0f,
					max_canvas_width / fwidth,
					max_canvas_height / fheight});
				const u32 canvas_width = std::max(1, static_cast<int>(std::lround(fwidth * clamp_scale)));
				const u32 canvas_height = std::max(1, static_cast<int>(std::lround(fheight * clamp_scale)));
				if (canvas_width != static_cast<u32>(g_gs_device->GetWindowWidth()) ||
					canvas_height != static_cast<u32>(g_gs_device->GetWindowHeight()))
				{
					g_gs_device->ResizeWindow(canvas_width, canvas_height, g_gs_device->GetWindowScale());
					ImGuiManager::WindowResized();
				}
			}

			src_rect = CalculateDrawSrcRect(current, m_real_size);
			src_uv = GSVector4(src_rect) / GSVector4(current->GetSize()).xyxy();
			const GSVector2i pres_size = g_gs_device->GetPresentationSize();
			draw_rect = CalculateDrawDstRect(pres_size.x, pres_size.y,
				src_rect, current->GetSize(), s_display_alignment, g_gs_device->UsesLowerLeftOrigin(),
				GetVideoMode() == GSVideoMode::SDTV_480P);
			s_last_draw_rect = draw_rect;

			// MetalFX spatial upscale runs before CAS/present. CAS can still sharpen afterward.
			if (GSConfig.Upscaler == GSUpscaler::MetalFXSpatial)
			{
				static bool mfx_log_once = false;
				if (g_gs_device->Features().metalfx_spatial)
				{
					metalfx_ran = g_gs_device->MetalFXUpscale(current, src_rect, draw_rect);
				}
				else if (!mfx_log_once)
				{
					Host::AddIconOSDMessage("MetalFXUnsupported", ICON_FA_TRIANGLE_EXCLAMATION,
						TRANSLATE_SV("GS", "MetalFX upscaling is not available on this system (requires a supported GPU and macOS 13 or iOS 16 or newer)."),
						10.0f);
					mfx_log_once = true;
				}
			}

			// FSR1 runs here for the same reason MetalFX does - its passes are compute, and the
			// present render pass is already open by the time DoBeginPresent runs.
			// It is CAS's `if`, not a second branch beside it: FSR's second pass *is* RCAS, a
			// contrast-adaptive sharpener, so letting CAS run afterward sharpens twice.
			// SGSR sits in the same place and under the same rule as FSR1 below: a single
			// compute pass before the present render pass opens, and inside CAS's `if` rather
			// than beside it, because SGSR sharpens as part of upscaling and letting CAS run
			// afterwards would sharpen twice.
			if (GSConfig.Upscaler == GSUpscaler::SGSR || GSConfig.Upscaler == GSUpscaler::SGSREdge)
			{
				static bool sgsr_log_once = false;
				if (g_gs_device->Features().sgsr)
				{
					const int draw_w = static_cast<int>(std::ceil(draw_rect.z - draw_rect.x));
					const int draw_h = static_cast<int>(std::ceil(draw_rect.w - draw_rect.y));
					if (current->GetWidth() < draw_w && current->GetHeight() < draw_h)
						g_gs_device->SGSRUpscale(current, src_rect, src_uv, draw_rect,
							GSConfig.Upscaler == GSUpscaler::SGSREdge);
				}
				else if (!sgsr_log_once)
				{
					Host::AddIconOSDMessage("SGSRUnsupported", ICON_FA_TRIANGLE_EXCLAMATION,
						TRANSLATE_SV("GS", "SGSR upscaling is not available, your graphics driver does not support the required functionality."),
						10.0f);
					sgsr_log_once = true;
				}
			}

			if (GSConfig.Upscaler == GSUpscaler::FSR1)
			{
				static bool fsr1_log_once = false;
				if (g_gs_device->Features().fsr1)
				{
					const int draw_w = static_cast<int>(std::ceil(draw_rect.z - draw_rect.x));
					const int draw_h = static_cast<int>(std::ceil(draw_rect.w - draw_rect.y));
					if (current->GetWidth() < draw_w && current->GetHeight() < draw_h)
						g_gs_device->FSR1Upscale(current, src_rect, src_uv, draw_rect);
				}
				else if (!fsr1_log_once)
				{
					Host::AddIconOSDMessage("FSR1Unsupported", ICON_FA_TRIANGLE_EXCLAMATION,
						TRANSLATE_SV("GS", "FSR1 upscaling is not available, your graphics driver does not support the required functionality."),
						10.0f);
					fsr1_log_once = true;
				}
			}
			else if (GSConfig.CASMode != GSCASMode::Disabled)
			{
				static bool cas_log_once = false;
				if (g_gs_device->Features().cas_sharpening)
				{
					// sharpen only if the IR is higher than the display resolution, or MetalFX did the resize
					const bool sharpen_only = (metalfx_ran || GSConfig.CASMode == GSCASMode::SharpenOnly ||
					                           (current->GetWidth() > pres_size.x &&
					                            current->GetHeight() > pres_size.y));
					g_gs_device->CAS(current, src_rect, src_uv, draw_rect, sharpen_only);
				}
				else if (!cas_log_once)
				{
					Host::AddIconOSDMessage("CASUnsupported", ICON_FA_TRIANGLE_EXCLAMATION,
						TRANSLATE_SV("GS", "CAS is not available, your graphics driver does not support the required functionality."),
						10.0f);
					cas_log_once = true;
				}
			}
		}

#ifdef __ANDROID__
		// Remote play takes the frame as it will be shown (upscaled and sharpened), before the
		// present pass opens. A blank frame goes out black.
		if (current && !blank_frame)
			g_gs_device->RemotePlayVSync(current, src_uv, RemotePlayArea(draw_rect));
		else
			g_gs_device->RemotePlayVSync(nullptr, GSVector4::zero(), GSVector4::zero());
#endif

		if (BeginPresentFrame(false))
		{
			if (std::exchange(m_picture_since_present, false))
				g_gs_device->NotePresentHasNewPicture();

			if (current && !blank_frame)
			{
				const u64 current_time = Common::Timer::GetCurrentValue();
				const float shader_time = static_cast<float>(Common::Timer::ConvertValueToSeconds(current_time - m_shader_time_start));

				PresentFrameRects(current, src_rect, src_uv, draw_rect, GetVideoMode() == GSVideoMode::SDTV_480P, shader_time,
					metalfx_ran && GSConfig.MetalFXQuality != GSMetalFXQuality::Sharpest);
				// This condition IS "the GS produced a frame this vsync" — every other present
				// path either has no output to draw or redraws the previous one. Frame generation
				// reads it so it does not interpolate motion into frames the game never drew.
				g_gs_device->NotePresentHasNewFrame();
				// Frame generation repeats this blit for its generated frames, so it needs the present
				// to be only that blit: the upscalers and CAS above draw it themselves, a TV shader
				// filters it. A turned present is fine: frame generation turns its frames the same way.
				g_gs_device->NotePresentGeometry(src_rect, draw_rect, GSConfig.LinearPresent != GSPostBilinearMode::Off,
					GSConfig.Upscaler == GSUpscaler::Off && GSConfig.CASMode == GSCASMode::Disabled &&
						s_tv_shader_indices[GSConfig.TVShader] == PresentShader::COPY && !s_sbs_vr &&
						GSConfig.LinearPresent != GSPostBilinearMode::BilinearSharp &&
						!g_gs_device->UsesLowerLeftOrigin());
			}

			EndPresentFrame();

			const float gpu_time = g_gs_device->GetAndResetAccumulatedGPUTime();
			GPUPipelineStatistics gpu_stats = g_gs_device->GetAndResetAccumulatedGPUPipelineStatistics();
			PerformanceMetrics::OnGPUPresent(gpu_time, gpu_stats.vs_invocations, gpu_stats.ps_invocations);
		}

		PerformanceMetrics::OnFrameShown();
	}
}

void GSRenderer::VSync(u32 field, bool registers_written, bool idle_frame)
{
	s_vsync_count++;
	if (PineDraw::Active()) [[unlikely]]
		PineDraw::Field(s_n, g_perfmon.GetFrame(), s_transfer_n, field);
	if (PineImage::Active()) [[unlikely]]
		PineImage::Field(field, !m_show_at_vsync);

	if (GSConfig.ShouldDump(s_n, g_perfmon.GetFrame()))
	{
		if (GSConfig.SaveInfo)
		{
			DumpGSPrivRegs(*m_regs, GetDrawDumpPath("%05lld_f%05lld_vsync_gs_reg.txt", s_n, g_perfmon.GetFrame()));

			DumpDrawInfo(false, false, true);
		}

		if (GSConfig.SaveTransferImages)
			DumpTransferImages();

		if (GSConfig.SaveFrameStats)
		{
			m_perfmon_frame = g_perfmon - m_perfmon_frame;
			m_perfmon_frame.Dump(GetDrawDumpPath("%05lld_f%05lld_frame_stats.txt", s_n, g_perfmon.GetFrame()), GSIsHardwareRenderer());
			m_perfmon_frame = g_perfmon;
		}
	}

	if (m_show_at_vsync)
		ShowField(*m_show_at_vsync);

	m_last_draw_n = s_n;
	m_last_transfer_n = s_transfer_n;

	// Only cap-created skips may defer the maintenance scan. Native 60 FPS,
	// duplicate-frame skips, and manual skips retain master's AgePool() behavior.
	if (!idle_frame)
	{
		if (m_fps_cap_present_skip && GSGetPresentCapRenderSkip())
			g_gs_device->AgePoolAfterPresentCapSkip();
		else
			g_gs_device->AgePool();
	}

	PerformanceMetrics::Update(registers_written, std::exchange(m_new_picture, false));

	// snapshot
	const GSSnapshotAction snapshot_action =
		SelectGSSnapshotAction(!m_snapshot.empty(), m_snapshot_dump_frames, static_cast<bool>(m_dump), m_dump_frames);

	if (!m_snapshot.empty())
	{
		u32 screenshot_width, screenshot_height;
		std::vector<u32> screenshot_pixels;
		const std::string screenshot_path = fmt::format("{}.{}", m_snapshot, GetScreenshotSuffix());

		if (GSConfig.LinearPresent == GSPostBilinearMode::BilinearSharp)
		{
			const GSTexture* current = g_gs_device->GetCurrent();
			const GSVector2i internal_res = GetInternalResolution();

			if (current && (current->GetWidth() > internal_res.x || current->GetHeight() > internal_res.y))
				g_gs_device->Resize(internal_res.x, internal_res.y);
		}

		if (snapshot_action.refuse_dump)
		{
			// The screenshot below still gets written -- it is the part of the request that can
			// be served. Saying so beats leaving the caller to wonder where the dump went.
			Host::AddKeyedOSDMessage("GSDump",
				TRANSLATE_STR("GS", "A GS dump is already recording; only a screenshot was saved."),
				Host::OSD_WARNING_DURATION);
		}

		if (snapshot_action.open_dump)
		{
			m_dump_frames = m_snapshot_dump_frames;
			m_dump_quiet = m_snapshot_quiet;

			// Always, not under UserHacks_ReadTCOnClose: a dump's local memory has to be what
			// the game had, and the hardware renderer keeps drawn targets on the GPU -- only EE
			// uploads, explicit readbacks and constant clears ever reach GS memory. Freeze the
			// state without reading the targets back and every address the hardware drew to is
			// stale residue in the dump, which the software renderer, a console replay (which
			// uploads the dump's memory before it replays) and any memory-honouring hardware
			// path all render faithfully. Sly 3 dumps captured that way held one constant word
			// across a whole 512x224 buffer, and it looked like a scene to everything that read it.
			// On the software renderer this is a no-op, so the call is unconditional here.
			ReadbackTextureCache();

			// The dump replays from this state forward, so it has to be the state a
			// savestate would record here: parse registers from the front object under
			// the split, local memory from the back. m_parse_target->Freeze() is the
			// same call GSfreeze makes, and it drains before serializing.
			freezeData fd = {0, nullptr};
			m_parse_target->Freeze(&fd, true);
			fd.data = new u8[fd.size];
			m_parse_target->Freeze(&fd, false);

			// keep the screenshot relatively small so we don't bloat the dump
			static constexpr u32 DUMP_SCREENSHOT_WIDTH = 640;
			static constexpr u32 DUMP_SCREENSHOT_HEIGHT = 480;
			SaveSnapshotToMemory(DUMP_SCREENSHOT_WIDTH, DUMP_SCREENSHOT_HEIGHT, true, false,
				&screenshot_width, &screenshot_height, &screenshot_pixels);

			const GSPrivRegSet dump_regs = GSGetDumpRegisters();
			std::string_view compression_str;
			if (GSConfig.GSDumpCompression == GSDumpCompressionMethod::Uncompressed)
			{
				m_dump = GSDumpBase::CreateUncompressedDump(m_snapshot, VMManager::GetDiscSerial(),
					VMManager::GetDiscCRC(), screenshot_width, screenshot_height,
					screenshot_pixels.empty() ? nullptr : screenshot_pixels.data(), fd, &dump_regs);
				compression_str = TRANSLATE_SV("GS", "with no compression");
			}
			else if (GSConfig.GSDumpCompression == GSDumpCompressionMethod::LZMA)
			{
				m_dump = GSDumpBase::CreateXzDump(m_snapshot, VMManager::GetDiscSerial(),
					VMManager::GetDiscCRC(), screenshot_width, screenshot_height,
					screenshot_pixels.empty() ? nullptr : screenshot_pixels.data(), fd, &dump_regs);
				compression_str = TRANSLATE_SV("GS", "with LZMA compression");
			}
			else
			{
				m_dump = GSDumpBase::CreateZstDump(m_snapshot, VMManager::GetDiscSerial(),
					VMManager::GetDiscCRC(), screenshot_width, screenshot_height,
					screenshot_pixels.empty() ? nullptr : screenshot_pixels.data(), fd, &dump_regs);
				compression_str = TRANSLATE_SV("GS", "with Zstandard compression");
			}

			delete[] fd.data;

			// Which driver drew this, beside the dump. Never fails the dump.
			GSDriverReport::WriteSidecarForDump(m_snapshot);

			// The dump, the driver report and the screenshot reach the user as one zip. The dump
			// streams to disk now and packs them when it closes, which is the first moment all
			// three are complete.
			m_dump->SetBundle(GSDumpBundle::ZipPath(m_snapshot),
				{GSDriverReport::SidecarPath(m_snapshot), screenshot_path}, m_dump_quiet);

			if (!m_dump_quiet)
			{
				Host::AddKeyedOSDMessage("GSDump",
					fmt::format(TRANSLATE_FS("GS", "Saving {0} GS dump {1} to '{2}'"),
						(m_dump_frames == 1) ? TRANSLATE_SV("GS", "single frame") : TRANSLATE_SV("GS", "multi-frame"), compression_str,
						Path::GetFileName(m_dump->GetFinalPath())),
					Host::OSD_INFO_DURATION);
			}

			s_dump_vsyncs_to_open.store(s_vsync_count - s_dump_request_vsync, std::memory_order_relaxed);
			SetDumpPhase(GSDumpPhase::Recording);
		}

		const bool internal_resolution = (GSConfig.ScreenshotSize >= GSScreenshotSize::InternalResolution);
		const bool aspect_correct = (GSConfig.ScreenshotSize != GSScreenshotSize::InternalResolutionUncorrected);

		if (g_gs_device->GetCurrent() && SaveSnapshotToMemory(
			internal_resolution ? 0 : g_gs_device->GetWindowWidth(),
			internal_resolution ? 0 : g_gs_device->GetWindowHeight(),
			aspect_correct, true,
			&screenshot_width, &screenshot_height, &screenshot_pixels))
		{
			CompressAndWriteScreenshot(screenshot_path,
				screenshot_width, screenshot_height, std::move(screenshot_pixels), !snapshot_action.open_dump, m_snapshot_quiet);
		}
		else if (!m_snapshot_quiet)
		{
			Host::AddIconOSDMessage("GSScreenshot", ICON_FA_CAMERA,
				TRANSLATE_SV("GS", "Failed to render/download screenshot."), Host::OSD_ERROR_DURATION);
		}

		m_snapshot = {};
		m_snapshot_dump_frames = 0;
		m_snapshot_quiet = false;
	}

	// Independent of the request above: a recording takes this frame whether or not a snapshot
	// landed on it. Making these two alternatives is what dropped the frame boundary.
	if (snapshot_action.record_vsync)
	{
		const GSPrivRegSet dump_regs = GSGetDumpRegisters();
		if (m_dump->VSync((dump_regs.CSR.U32[0] & 0x2000) ? 0 : 1, snapshot_action.dump_is_last, &dump_regs))
		{
			// Every frame is in the dump. What follows (writing the screenshot, finishing the
			// compressed stream, building the zip) takes seconds on a handheld and needs no running
			// game, so a poller that wants the game to stop at the recorded frame must not wait for
			// the zip.
			s_dump_vsyncs_to_recorded.store(s_vsync_count - s_dump_request_vsync, std::memory_order_relaxed);
			SetDumpPhase(GSDumpPhase::Packing);
			Console.WriteLn("GSDump: recorded; opened %u vsync(s) and finished %u vsync(s) after the request.",
				s_dump_vsyncs_to_open.load(std::memory_order_relaxed), s_dump_vsyncs_to_recorded.load(std::memory_order_relaxed));

			if (!m_dump_quiet)
			{
				Host::AddKeyedOSDMessage("GSDump",
					fmt::format(TRANSLATE_FS("GS", "Saved GS dump to '{}'."), Path::GetFileName(m_dump->GetFinalPath())),
					Host::OSD_INFO_DURATION);
			}
			// Closes the dump and packs the zip. A failed pack replaces the message above.
			m_dump.reset();
			SetDumpPhase(GSDumpPhase::Done);
		}
		else if (!snapshot_action.dump_is_last)
		{
			m_dump_frames--;
		}
	}

	if (GSConfig.ShouldDump(s_n, g_perfmon.GetFrame()) && GSConfig.SaveTransferImages)
		DumpTransferImages();
}

bool GSRenderer::QueueSnapshot(const std::string& path, const u32 gsdump_frames, bool quiet)
{
	if (!m_snapshot.empty())
		return false;

	// Allows for providing a complete path
	if (path.size() > 4 && StringUtil::EndsWithNoCase(path, ".png"))
		m_snapshot = path.substr(0, path.size() - 4);
	else
		m_snapshot = GSGetBaseSnapshotFilename();

	// this is really gross, but wx we get the snapshot request after shift...
	m_snapshot_dump_frames = gsdump_frames;
	m_snapshot_quiet = quiet;

	// A dump request starts a new status. One that lands on a recording already running is refused
	// at the VSync that serves it and must not reset what that recording reports.
	if (gsdump_frames > 0 && !m_dump)
	{
		s_dump_vsyncs_to_open.store(0, std::memory_order_relaxed);
		s_dump_vsyncs_to_recorded.store(0, std::memory_order_relaxed);
		s_dump_request_vsync = s_vsync_count;
		SetDumpPhase(GSDumpPhase::Queued);
	}
	return true;
}

static std::string GSGetBaseFilename()
{
	std::string filename;

	// append the game serial and title
	if (std::string name(VMManager::GetTitle(true)); !name.empty())
	{
		Path::SanitizeFileName(&name);
		if (name.length() > 219)
			name.resize(219);
		filename += name;
	}
	if (std::string serial = VMManager::GetDiscSerial(); !serial.empty())
	{
		Path::SanitizeFileName(&serial);
		filename += '_';
		filename += serial;
	}

	const time_t cur_time = time(nullptr);
	char local_time[16];

	if (strftime(local_time, sizeof(local_time), "%Y%m%d%H%M%S", localtime(&cur_time)))
	{
		static time_t prev_snap;
		// The variable 'n' is used for labelling the screenshots when multiple screenshots are taken in
		// a single second, we'll start using this variable for naming when a second screenshot request is detected
		// at the same time as the first one. Hence, we're initially setting this counter to 2 to imply that
		// the captured image is the 2nd image captured at this specific time.
		static int n = 2;

		filename += '_';

		if (cur_time == prev_snap)
			filename += fmt::format("{0}_({1})", local_time, n++);
		else
		{
			n = 2;
			filename += fmt::format("{}", local_time);
		}
		prev_snap = cur_time;
	}

	return filename;
}

std::string GSGetBaseSnapshotFilename()
{
	// If organize by game is enabled, use or create a game-specific folder.
	if (GSConfig.OrganizeSnapshotsByGame)
	{
		const bool prefer_english = Host::GetBaseBoolSettingValue("UI", "PreferEnglishGameList", false);
		std::string game_name = VMManager::GetTitle(prefer_english);
		if (!game_name.empty())
		{
			Path::SanitizeFileName(&game_name);
			const std::string game_dir = Path::Combine(EmuFolders::Snapshots, game_name);

			// Make sure the per-game directory exists or that we can successfully create it.
			if (FileSystem::DirectoryExists(game_dir.c_str()) || FileSystem::CreateDirectoryPath(game_dir.c_str(), false))
				return Path::Combine(game_dir, GSGetBaseFilename());
		}
	}

	return Path::Combine(EmuFolders::Snapshots, GSGetBaseFilename());
}

void GSRenderer::StopGSDump(bool close_now)
{
	if (close_now && m_dump)
	{
		SetDumpPhase(GSDumpPhase::Packing);
		m_dump.reset();
		SetDumpPhase(GSDumpPhase::Done);
	}
	m_snapshot = {};
	m_snapshot_dump_frames = 0;
	m_snapshot_quiet = false;
	m_dump_frames = 0;
	// A queued request is dropped; an open dump still closes at its next frame.
	if (!m_dump && s_dump_phase.load(std::memory_order_acquire) == static_cast<u32>(GSDumpPhase::Queued))
		SetDumpPhase(GSDumpPhase::Idle);
}

void GSRenderer::PresentCurrentFrame()
{
	if (BeginPresentFrame(false))
	{
		GSTexture* current = g_gs_device->GetCurrent();
		if (current)
		{
			const GSVector4i src_rect(CalculateDrawSrcRect(current, m_real_size));
			const GSVector4 src_uv(GSVector4(src_rect) / GSVector4(current->GetSize()).xyxy());
			const GSVector2i pres_size = g_gs_device->GetPresentationSize();
			const GSVector4 draw_rect(CalculateDrawDstRect(pres_size.x, pres_size.y,
				src_rect, current->GetSize(), s_display_alignment, g_gs_device->UsesLowerLeftOrigin(),
				GetVideoMode() == GSVideoMode::SDTV_480P));
			s_last_draw_rect = draw_rect;

			const u64 current_time = Common::Timer::GetCurrentValue();
			const float shader_time = static_cast<float>(Common::Timer::ConvertValueToSeconds(current_time - m_shader_time_start));

			PresentFrameRects(current, src_rect, src_uv, draw_rect, GetVideoMode() == GSVideoMode::SDTV_480P, shader_time);
		}

		EndPresentFrame();
	}
}

void GSTranslateWindowToDisplayCoordinates(float window_x, float window_y, float* display_x, float* display_y)
{
	const float draw_width = s_last_draw_rect.z - s_last_draw_rect.x;
	const float draw_height = s_last_draw_rect.w - s_last_draw_rect.y;
	const float rel_x = window_x - s_last_draw_rect.x;
	const float rel_y = window_y - s_last_draw_rect.y;
	if (rel_x < 0 || rel_x > draw_width || rel_y < 0 || rel_y > draw_height)
	{
		*display_x = -1.0f;
		*display_y = -1.0f;
		return;
	}

	*display_x = rel_x / draw_width;
	*display_y = rel_y / draw_height;
}

// Inverse of the above: the window position of a normalized display position (an arcade light gun's
// crosshair).
void GSTranslateDisplayToWindowCoordinates(float display_x, float display_y, float* window_x, float* window_y)
{
	*window_x = s_last_draw_rect.x + display_x * (s_last_draw_rect.z - s_last_draw_rect.x);
	*window_y = s_last_draw_rect.y + display_y * (s_last_draw_rect.w - s_last_draw_rect.y);
}

// Same mapping, but a position off the picture returns coordinates outside [0,1] instead of
// (-1,-1), for an arcade light gun aimed beside the screen.
void GSTranslateWindowToDisplayCoordinatesUnclamped(float window_x, float window_y, float* display_x, float* display_y)
{
	const float draw_width = s_last_draw_rect.z - s_last_draw_rect.x;
	const float draw_height = s_last_draw_rect.w - s_last_draw_rect.y;
	if (draw_width <= 0.0f || draw_height <= 0.0f)
	{
		*display_x = -1.0f;
		*display_y = -1.0f;
		return;
	}

	*display_x = (window_x - s_last_draw_rect.x) / draw_width;
	*display_y = (window_y - s_last_draw_rect.y) / draw_height;
}

void GSSetDisplayAlignment(GSDisplayAlignment alignment)
{
	s_display_alignment = alignment;
}

void GSSetPortraitRenderTopInset(int pixels)
{
	s_portrait_render_top_inset = (pixels > 0) ? pixels : 0;
}

void GSSetPortraitRenderTopAlign(bool enabled)
{
	s_portrait_render_top = enabled;
}

void GSSetLandscapeRenderTopAlign(bool enabled)
{
	s_landscape_render_top = enabled;
}

void GSSetSideBySideVR(bool enabled, int size_percent, int distance_percent, int height_percent)
{
	s_sbs_vr_size = std::clamp(size_percent, 30, 100);
	s_sbs_vr_distance = std::clamp(distance_percent, -100, 100);
	s_sbs_vr_height = std::clamp(height_percent, -100, 100);
	s_sbs_vr = enabled;
}

GSTexture* GSRenderer::LookupPaletteSource(u32 CBP, u32 CPSM, u32 CBW, GSVector2i& offset, float* scale, const GSVector2i& size)
{
	return nullptr;
}

bool GSRenderer::IsIdleFrame() const
{
	return (m_last_draw_n == s_n && m_last_transfer_n == s_transfer_n);
}

bool GSRenderer::SaveSnapshotToMemory(u32 window_width, u32 window_height, bool apply_aspect, bool crop_borders,
	u32* width, u32* height, std::vector<u32>* pixels)
{
	// GV7-2: mid-frame screenshot issues device calls (CreateRenderTarget /
	// StretchRect) on the MTGS thread; the back thread may be mid-draw on the
	// same device. The vsync-path callers are already post-drain (no-op there).
	DrainBackQueue();

	GSTexture* const current = g_gs_device->GetCurrent();
	if (!current)
	{
		*width = 0;
		*height = 0;
		pixels->clear();
		return false;
	}

	const GSVector4i src_rect(CalculateDrawSrcRect(current, m_real_size));
	const GSVector4 src_uv(GSVector4(src_rect) / GSVector4(current->GetSize()).xyxy());

	const bool is_progressive = (GetVideoMode() == GSVideoMode::SDTV_480P);
	GSVector4 draw_rect;
	if (window_width == 0 || window_height == 0)
	{
		if (apply_aspect)
		{
			// use internal resolution of the texture
			const float aspect = GetCurrentAspectRatioFloat(is_progressive);
			const int tex_width = current->GetWidth();
			const int tex_height = current->GetHeight();

			// expand to the larger dimension
			const float tex_aspect = static_cast<float>(tex_width) / static_cast<float>(tex_height);
			if (tex_aspect >= aspect)
				draw_rect = GSVector4(0.0f, 0.0f, static_cast<float>(tex_width), static_cast<float>(tex_width) / aspect);
			else
				draw_rect = GSVector4(0.0f, 0.0f, static_cast<float>(tex_height) * aspect, static_cast<float>(tex_height));
		}
		else
		{
			// uncorrected aspect is only available at internal resolution
			draw_rect = GSVector4(0.0f, 0.0f, static_cast<float>(current->GetWidth()), static_cast<float>(current->GetHeight()));
		}
	}
	else
	{
		draw_rect = CalculateDrawDstRect(window_width, window_height, src_rect, current->GetSize(),
			GSDisplayAlignment::LeftOrTop, false, is_progressive);
	}
	const u32 draw_width = static_cast<u32>(draw_rect.z - draw_rect.x);
	const u32 draw_height = static_cast<u32>(draw_rect.w - draw_rect.y);
	const u32 image_width = crop_borders ? draw_width : std::max(draw_width, window_width);
	const u32 image_height = crop_borders ? draw_height : std::max(draw_height, window_height);

	// We're not expecting screenshots to be fast, so just allocate a download texture on demand.
	GSTexture* rt = g_gs_device->CreateRenderTarget(draw_width, draw_height, GSTexture::Format::Color, false);
	if (rt)
	{
		std::unique_ptr<GSDownloadTexture> dl(g_gs_device->CreateDownloadTexture(draw_width, draw_height, GSTexture::Format::Color));
		if (dl)
		{
			const GSVector4i rc(0, 0, draw_width, draw_height);
			g_gs_device->StretchRect(current, src_uv, rt, GSVector4(rc), ShaderConvert::TRANSPARENCY_FILTER, Biln);
			dl->CopyFromTexture(rc, rt, rc, 0);
			dl->Flush();

			if (dl->Map(rc))
			{
				const u32 pad_x = (image_width - draw_width) / 2;
				const u32 pad_y = (image_height - draw_height) / 2;
				pixels->clear();
				pixels->resize(image_width * image_height, 0);
				*width = image_width;
				*height = image_height;
				StringUtil::StrideMemCpy(pixels->data() + pad_y * image_width + pad_x, image_width * sizeof(u32), dl->GetMapPointer(),
					dl->GetMapPitch(), draw_width * sizeof(u32), draw_height);

				g_gs_device->Recycle(rt);
				return true;
			}
		}

		g_gs_device->Recycle(rt);
	}

	*width = 0;
	*height = 0;
	pixels->clear();
	return false;
}

void DumpGSPrivRegs(const GSPrivRegSet& r, const std::string& filename)
{
	auto fp = FileSystem::OpenManagedCFile(filename.c_str(), "wt");
	if (!fp)
		return;

	for (int i = 0; i < 2; i++)
	{
		if (i == 0 && !r.PMODE.EN1)
			continue;
		if (i == 1 && !r.PMODE.EN2)
			continue;

		std::fprintf(fp.get(), "DISPFB%d: { BP: 0x%05x, BW: %u, PSM: %u, DBX: %u, DBY: %u }\n",
			i,
			r.DISP[i].DISPFB.Block(),
			r.DISP[i].DISPFB.FBW,
			r.DISP[i].DISPFB.PSM,
			r.DISP[i].DISPFB.DBX,
			r.DISP[i].DISPFB.DBY);

		std::fprintf(fp.get(), "DISPLAY%d: { DX: %u, DY: %u, DW: %u, DH: %u, MAGH: %u, MAGV: %u }\n",
			i,
			r.DISP[i].DISPLAY.DX,
			r.DISP[i].DISPLAY.DY,
			r.DISP[i].DISPLAY.DW,
			r.DISP[i].DISPLAY.DH,
			r.DISP[i].DISPLAY.MAGH,
			r.DISP[i].DISPLAY.MAGV);
	}

	std::fprintf(fp.get(), "PMODE: { EN1: %u, EN2: %u, CRTMD: %u, MMOD: %u, AMOD: %u, SLBG: %u, ALP: %u }\n",
		r.PMODE.EN1,
		r.PMODE.EN2,
		r.PMODE.CRTMD,
		r.PMODE.MMOD,
		r.PMODE.AMOD,
		r.PMODE.SLBG,
		r.PMODE.ALP);

	std::fprintf(fp.get(),
		"SMODE1: { CLKSEL: %u, CMOD: %u, EX: %u, GCONT: %u, LC: %u, NVCK: %u, PCK2: %u, PEHS: %u, PEVS: %u, PHS: %u, PRST: %u, PVS: %u, RC: %u, SINT: %u, SLCK: %u, SLCK2: %u, SPML: %u, T1248: %u, VCKSEL: %u, VHP: %u, XPCK: %u }\n",
		r.SMODE1.CLKSEL,
		r.SMODE1.CMOD,
		r.SMODE1.EX,
		r.SMODE1.GCONT,
		r.SMODE1.LC,
		r.SMODE1.NVCK,
		r.SMODE1.PCK2,
		r.SMODE1.PEHS,
		r.SMODE1.PEVS,
		r.SMODE1.PHS,
		r.SMODE1.PRST,
		r.SMODE1.PVS,
		r.SMODE1.RC,
		r.SMODE1.SINT,
		r.SMODE1.SLCK,
		r.SMODE1.SLCK2,
		r.SMODE1.SPML,
		r.SMODE1.T1248,
		r.SMODE1.VCKSEL,
		r.SMODE1.VHP,
		r.SMODE1.XPCK);

	std::fprintf(fp.get(), "SMODE2: { INT: %u, FFMD: %u, DPMS: %u }\n",
		r.SMODE2.INT,
		r.SMODE2.FFMD,
		r.SMODE2.DPMS);

	std::fprintf(fp.get(), "SRFSH: { U32_0: 0x%08x, U32_1: 0x%08x }\n",
		r.SRFSH.U32[0],
		r.SRFSH.U32[1]);

	std::fprintf(fp.get(), "SYNCH1: { U32_0: 0x%08x, U32_1: 0x%08x }\n",
		r.SYNCH1.U32[0],
		r.SYNCH1.U32[1]);

	std::fprintf(fp.get(), "SYNCH2: { U32_0: 0x%08x, U32_1: 0x%08x }\n",
		r.SYNCH2.U32[0],
		r.SYNCH2.U32[1]);

	std::fprintf(fp.get(), "SYNCV: { VBP: %u, VBPE: %u, VDP: %u, VFP: %u, VFPE: %u, VS: %u }\n",
		r.SYNCV.VBP,
		r.SYNCV.VBPE,
		r.SYNCV.VDP,
		r.SYNCV.VFP,
		r.SYNCV.VFPE,
		r.SYNCV.VS);

	std::fprintf(fp.get(), "CSR: { U32_0: 0x%08x, U32_1: 0x%08x }\n",
		r.CSR.U32[0],
		r.CSR.U32[1]);

	std::fprintf(fp.get(), "BGCOLOR: { B: %u, G: %u, R: %u }\n",
		r.BGCOLOR.B,
		r.BGCOLOR.G,
		r.BGCOLOR.R);

	std::fprintf(fp.get(), "EXTBUF: { BP: 0x%05x, BW: %u, FBIN: %u, WFFMD: %u, EMODA: %u, EMODC: %u, WDX: %u, WDY: %u }\n",
		r.EXTBUF.EXBP, r.EXTBUF.EXBW, r.EXTBUF.FBIN, r.EXTBUF.WFFMD,
		r.EXTBUF.EMODA, r.EXTBUF.EMODC, r.EXTBUF.WDX, r.EXTBUF.WDY);

	std::fprintf(fp.get(), "EXTDATA: { SX: %u, SY: %u, SMPH: %u, SMPV: %u, WW: %u, WH: %u }\n",
		r.EXTDATA.SX, r.EXTDATA.SY, r.EXTDATA.SMPH, r.EXTDATA.SMPV, r.EXTDATA.WW, r.EXTDATA.WH);

	std::fprintf(fp.get(), "EXTWRITE: { EN: %u }\n", r.EXTWRITE.WRITE);
}
