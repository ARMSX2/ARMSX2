// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GS.h"
#include "GS/GSExtra.h"
#include "GS/GSUtil.h"
#include "MultiISA.h"
#include "common/StringUtil.h"

#include <array>
#include <string>

#include "GS/Renderers/Common/GSGPUProfile.h"
#include "common/Console.h"


#ifdef ENABLE_VULKAN
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#endif

#ifdef _WIN32
#include "common/RedtapeWindows.h"
#include <d3dcommon.h>
#include <dxgi.h>
#include <VersionHelpers.h>
#include "GS/Renderers/DX11/D3D.h"
#include <wil/com.h>
#endif

namespace {
struct GSUtilMaps
{
	u32 CompatibleBitsField[64][2] = {};
	u32 SharedBitsField[64][2] = {};
	u32 SwizzleField[64][2] = {};

	constexpr GSUtilMaps()
	{
		for (int i = 0; i < 64; i++)
		{
			CompatibleBitsField[i][i >> 5] |= 1U << (i & 0x1f);
		}

		CompatibleBitsField[PSMCT32][PSMCT24 >> 5] |= 1 << (PSMCT24 & 0x1f);
		CompatibleBitsField[PSMCT24][PSMCT32 >> 5] |= 1 << (PSMCT32 & 0x1f);
		CompatibleBitsField[PSMCT16][PSMCT16S >> 5] |= 1 << (PSMCT16S & 0x1f);
		CompatibleBitsField[PSMCT16S][PSMCT16 >> 5] |= 1 << (PSMCT16 & 0x1f);
		CompatibleBitsField[PSMZ32][PSMZ24 >> 5] |= 1 << (PSMZ24 & 0x1f);
		CompatibleBitsField[PSMZ24][PSMZ32 >> 5] |= 1 << (PSMZ32 & 0x1f);
		CompatibleBitsField[PSMZ16][PSMZ16S >> 5] |= 1 << (PSMZ16S & 0x1f);
		CompatibleBitsField[PSMZ16S][PSMZ16 >> 5] |= 1 << (PSMZ16 & 0x1f);

		for (int i = 0; i < 64; i++)
		{
			SwizzleField[i][i >> 5] |= 1U << (i & 0x1f);
		}

		SwizzleField[PSMCT32][PSMCT24 >> 5] |= 1 << (PSMCT24 & 0x1f);
		SwizzleField[PSMCT24][PSMCT32 >> 5] |= 1 << (PSMCT32 & 0x1f);
		SwizzleField[PSMT8H][PSMCT32 >> 5] |= 1 << (PSMCT32 & 0x1f);
		SwizzleField[PSMCT32][PSMT8H >> 5] |= 1 << (PSMT8H & 0x1f);
		SwizzleField[PSMT4HL][PSMCT32 >> 5] |= 1 << (PSMCT32 & 0x1f);
		SwizzleField[PSMCT32][PSMT4HL >> 5] |= 1 << (PSMT4HL & 0x1f);
		SwizzleField[PSMT4HH][PSMCT32 >> 5] |= 1 << (PSMCT32 & 0x1f);
		SwizzleField[PSMCT32][PSMT4HH >> 5] |= 1 << (PSMT4HH & 0x1f);
		SwizzleField[PSMZ32][PSMZ24 >> 5] |= 1 << (PSMZ24 & 0x1f);
		SwizzleField[PSMZ24][PSMZ32 >> 5] |= 1 << (PSMZ32 & 0x1f);

		SharedBitsField[PSMCT24][PSMT8H >> 5] |= 1 << (PSMT8H & 0x1f);
		SharedBitsField[PSMCT24][PSMT4HL >> 5] |= 1 << (PSMT4HL & 0x1f);
		SharedBitsField[PSMCT24][PSMT4HH >> 5] |= 1 << (PSMT4HH & 0x1f);
		SharedBitsField[PSMZ24][PSMT8H >> 5] |= 1 << (PSMT8H & 0x1f);
		SharedBitsField[PSMZ24][PSMT4HL >> 5] |= 1 << (PSMT4HL & 0x1f);
		SharedBitsField[PSMZ24][PSMT4HH >> 5] |= 1 << (PSMT4HH & 0x1f);
		SharedBitsField[PSMT8H][PSMCT24 >> 5] |= 1 << (PSMCT24 & 0x1f);
		SharedBitsField[PSMT8H][PSMZ24 >> 5] |= 1 << (PSMZ24 & 0x1f);
		SharedBitsField[PSMT4HL][PSMCT24 >> 5] |= 1 << (PSMCT24 & 0x1f);
		SharedBitsField[PSMT4HL][PSMZ24 >> 5] |= 1 << (PSMZ24 & 0x1f);
		SharedBitsField[PSMT4HL][PSMT4HH >> 5] |= 1 << (PSMT4HH & 0x1f);
		SharedBitsField[PSMT4HH][PSMCT24 >> 5] |= 1 << (PSMCT24 & 0x1f);
		SharedBitsField[PSMT4HH][PSMZ24 >> 5] |= 1 << (PSMZ24 & 0x1f);
		SharedBitsField[PSMT4HH][PSMT4HL >> 5] |= 1 << (PSMT4HL & 0x1f);
	}
};
}

static constexpr const GSUtilMaps s_maps;

const char* GSUtil::GetATSTName(u32 atst)
{
	static constexpr const char* names[] = {
		"NEVER", "ALWAYS", "LESS", "LEQUAL", "EQUAL", "GEQUAL", "GREATER", "NOTEQUAL" };
	return (atst < std::size(names)) ? names[atst] : "";
}

const char* GSUtil::GetAFAILName(u32 afail)
{
	static constexpr const char* names[] = {"KEEP", "FB_ONLY", "ZB_ONLY", "RGB_ONLY"};
	return (afail < std::size(names)) ? names[afail] : "";
}

const char* GSUtil::GetWMName(u32 wm)
{
	static constexpr const char* names[] = {"REPEAT", "CLAMP", "REGION_CLAMP", "REGION_REPEAT"};
	return (wm < std::size(names)) ? names[wm] : "";
}

const char* GSUtil::GetZTSTName(u32 ztst)
{
	static constexpr const char* names[] = {
		"NEVER", "ALWAYS", "GEQUAL", "GREATER"};
	return (ztst < std::size(names)) ? names[ztst] : "";
}

const char* GSUtil::GetPrimName(u32 prim)
{
	static constexpr const char* names[] = {
		"POINT", "LINE", "LINESTRIP", "TRIANGLE", "TRIANGLESTRIP", "TRIANGLEFAN", "SPRITE", "INVALID"};
	return (prim < std::size(names)) ? names[prim] : "";
}

const char* GSUtil::GetPrimClassName(u32 primclass)
{
	static constexpr const char* names[] = {
		"POINT", "LINE", "TRIANGLE", "SPRITE", "INVALID"};
	return (primclass < std::size(names)) ? names[primclass] : "";
}

const char* GSUtil::GetMMAGName(u32 mmag)
{
	static constexpr const char* names[] = {"NEAREST", "LINEAR"};
	return (mmag < std::size(names)) ? names[mmag] : "";
}

const char* GSUtil::GetMMINName(u32 mmin)
{
	static constexpr const char* names[8] = {"NEAREST", "LINEAR", "NEAREST_MIPMAP_NEAREST", "NEAREST_MIPMAP_LINEAR",
		"LINEAR_MIPMAP_NEAREST", "LINEAR_MIPMAP_LINEAR"};
	return (mmin < std::size(names)) ? names[mmin] : "";
}

const char* GSUtil::GetMTBAName(u32 mtba)
{
	static constexpr const char* names[] = {"MIPTBP1", "AUTO"};
	return (mtba < std::size(names)) ? names[mtba] : "";
}

const char* GSUtil::GetLCMName(u32 lcm)
{
	static constexpr const char* names[] = {"Formula", "K"};
	return (lcm < std::size(names)) ? names[lcm] : "";
}

const char* GSUtil::GetSCANMSKName(u32 scanmsk)
{
	static constexpr const char* names[] = {"Normal", "Reserved", "Even prohibited", "Odd prohibited"};
	return (scanmsk < std::size(names)) ? names[scanmsk] : "";
}

const char* GSUtil::GetDATMName(u32 datm)
{
	static constexpr const char* names[] = {"0 pass", "1 pass"};
	return (datm < std::size(names)) ? names[datm] : "";
}

const char* GSUtil::GetTFXName(u32 tfx)
{
	static constexpr const char* names[] = {"MODULATE", "DECAL", "HIGHLIGHT", "HIGHLIGHT2"};
	return (tfx < std::size(names)) ? names[tfx] : "";
}

const char* GSUtil::GetTCCName(u32 tcc)
{
	static constexpr const char* names[] = {"RGB", "RGBA"};
	return (tcc < std::size(names)) ? names[tcc] : "";
}

const char* GSUtil::GetACName(u32 ac)
{
	static constexpr const char* names[] = {"PRMODE", "PRIM"};
	return (ac < std::size(names)) ? names[ac] : "";
}

const char* GSUtil::GetPerfMonCounterName(GSPerfMon::counter_t counter, bool hw)
{
	if (hw)
	{
		static constexpr const char* names_hw[] = {
			"Prim",
			"Draw",
			"DrawCalls",
			"Readbacks",
			"Swizzle",
			"Unswizzle",
			"TextureCopies",
			"TextureUploads",
			"Barriers",
			"RenderPasses",
			"TextureCopiesROV",
			"DrawCallsROV",
			"BarriersROV",
			"TCTargetHit",
			"TCTargetMiss",
			"TCSourceHit",
			"TCSourceMiss",
			"HashCacheHit",
			"HashCacheMiss",
			"PipelineSwitches",
			"GpuBlockingWaits",
			"RenderPassAreaPixels",
			"NativeTexelGridDraws",
			"SpriteEdgeClampDraws",
			"SwPaletteBlockCopies"
		};
		static_assert(std::size(names_hw) == GSPerfMon::CounterLastHW, "A counter has no name.");
		return counter < std::size(names_hw) ? names_hw[counter] : "";
	}
	else
	{
		static constexpr const char* names_sw[] = {
			"Prim",
			"Draw",
			"DrawCalls",
			"Readbacks",
			"Swizzle",
			"Unswizzle",
			"Fillrate",
			"SyncPoint"
		};
		static_assert(std::size(names_sw) == GSPerfMon::CounterLastSW, "A counter has no name.");
		return counter < std::size(names_sw) ? names_sw[counter] : "";
	}
}

const u32* GSUtil::HasSharedBitsPtr(u32 dpsm)
{
	return s_maps.SharedBitsField[dpsm];
}

bool GSUtil::HasSharedBits(u32 spsm, const u32* RESTRICT ptr)
{
	return (ptr[spsm >> 5] & (1 << (spsm & 0x1f))) == 0;
}

// Pixels can NOT coexist in the same 32bits of space.
// Example: Using PSMT8H or PSMT4HL/HH with CT24 would fail this check.
bool GSUtil::HasSharedBits(u32 spsm, u32 dpsm)
{
	return (s_maps.SharedBitsField[dpsm][spsm >> 5] & (1 << (spsm & 0x1f))) == 0;
}

// Pixels can NOT coexist in the same 32bits of space.
// Example: Using PSMT8H or PSMT4HL/HH with CT24 would fail this check.
// SBP and DBO must match.
bool GSUtil::HasSharedBits(u32 sbp, u32 spsm, u32 dbp, u32 dpsm)
{
	return ((sbp ^ dbp) | (s_maps.SharedBitsField[dpsm][spsm >> 5] & (1 << (spsm & 0x1f)))) == 0;
}

// Shares bit depths, only detects 16/24/32 bit formats.
// 24/32bit cross compatible, 16bit compatbile with 16bit.
bool GSUtil::HasCompatibleBits(u32 spsm, u32 dpsm)
{
	return (s_maps.CompatibleBitsField[spsm][dpsm >> 5] & (1 << (dpsm & 0x1f))) != 0;
}

bool GSUtil::HasSameSwizzleBits(u32 spsm, u32 dpsm)
{
	return (s_maps.SwizzleField[spsm][dpsm >> 5] & (1 << (dpsm & 0x1f))) != 0;
}

u32 GSUtil::GetChannelMask(u32 spsm)
{
	switch (spsm)
	{
		case PSMCT24:
		case PSMZ24:
			return 0x7;
		case PSMT8H:
		case PSMT4HH: // This sucks, I'm sorry, but we don't have a way to do half channels
		case PSMT4HL: // So uuhh TODO I guess.
			return 0x8;
		default:
			return 0xf;
	}
}

u32 GSUtil::GetChannelMask(u32 spsm, u32 fbmsk)
{
	u32 mask = GetChannelMask(spsm);
	mask &= ((fbmsk & 0xFF) == 0xFF) ? (~0x1 & 0xf) : 0xf;
	mask &= ((fbmsk & 0xFF00) == 0xFF00) ? (~0x2 & 0xf) : 0xf;
	mask &= ((fbmsk & 0xFF0000) == 0xFF0000) ? (~0x4 & 0xf) : 0xf;
	mask &= ((fbmsk & 0xFF000000) == 0xFF000000) ? (~0x8 & 0xf) : 0xf;
	return mask;
}

#if defined(__ANDROID__)
// Set by the Android app from the GL strings (NativeApp.setAutoRendererGpuStrings): true steers the
// Auto renderer resolution to Vulkan HW; false keeps OpenGL HW. See AndroidAutoPrefersVulkan.
bool g_gs_android_prefer_vk = false;
#endif

// Kept for the log line in GetPreferredRenderer. The steering decision is made at app startup,
// before the log file is open, so logging it at the point of decision prints into nothing -- which
// is how a silent renderer choice ends up in a bug report as "it just picked OpenGL".
static std::string s_android_gl_renderer;
static std::string s_android_gl_version;
static const char* s_android_auto_reason = "no rule steers this device to Vulkan";
// Backs s_android_auto_reason when the reason names the device, which a string literal cannot.
static std::string s_android_auto_reason_text;

const char* GSUtil::AndroidAutoRendererReason()
{
	return s_android_auto_reason;
}

bool GSUtil::MaliValhallArchPrefersVulkan(u32 valhall_arch)
{
	// Every Valhall arch runs Vulkan by default: v9, v10 and v11. Bifrost is decided per part by
	// MaliBifrostModelPrefersVulkan.
	return valhall_arch == 9 || valhall_arch == 10 || valhall_arch == 11;
}

bool GSUtil::MaliBifrostModelPrefersVulkan(u16 model_number)
{
	// The owner's choice (2026-11-12): the arch 7 parts, the Bifrost parts malisx2 drives, run
	// Vulkan by default. The arch 6 parts (G71, G72) keep OpenGL, whose framebuffer fetch is their
	// fast path.
	return model_number == 31 || model_number == 51 || model_number == 52 || model_number == 76;
}

bool GSUtil::AndroidAutoPrefersVulkan(std::string_view gl_vendor, std::string_view gl_renderer,
	std::string_view gl_version, std::string_view platform_hints)
{
	s_android_gl_renderer = gl_renderer;
	s_android_gl_version = gl_version;
	s_android_auto_reason = "no rule steers this device to Vulkan";

	// Both questions are asked of the driver database rather than of substrings, so the set of
	// affected devices lives in the one table that already models them and a future bad blob is a
	// table row rather than another rule here.
	//
	// "auto" rather than GSConfig.AndroidGpuProfileOverride deliberately: this runs at app startup,
	// before the settings are loaded, so reading config here would sample a default-constructed
	// value and look like it worked.
	MobileDriverContext driver_context;
	driver_context.api = MobileGpuApi::OpenGL;
	driver_context.driver_name = gl_renderer;
	driver_context.api_version_string = gl_version;
	driver_context.platform_hints = platform_hints;
	const GpuProfileSelection selection =
		GpuProfileDetector::Resolve("auto", gl_vendor, gl_renderer, driver_context);

	// Adreno: Vulkan is the tile-memory framebuffer-fetch fast path, and the GL blob is the weaker
	// of the two. This is the original rule, now keyed on the resolved profile instead of a
	// case-sensitive search for "Adreno" in GL_RENDERER.
	if (selection.runtime_profile == RuntimeGpuProfile::Adreno)
	{
		s_android_auto_reason = "Adreno reads the render target in tile memory on Vulkan";
		return true;
	}

	// A part the database says is simply faster on Vulkan. Not a GL defect -- the device's GL
	// driver works, it is the weaker of its two roads. Today that is the MT6897, whose Vulkan side
	// reads the destination in tile memory because the same table exempts it from the two
	// destination-read denies; the rule keys on the same SoC hint as those exemptions, so the
	// renderer choice and the fetch policy move together or not at all.
	if (selection.driver.UsesWorkaround(DriverWorkaround::PreferVulkanRenderer))
	{
		s_android_auto_reason = "the driver database prefers Vulkan on this SoC";
		return true;
	}

	// Any driver whose GL cannot do an in-tile attachment self-read. On a tiler that is not a mild
	// fallback: framebuffer fetch and the texture barrier are one capability there (GLES has no
	// ARB/NV barrier), so losing fetch loses both, and every self-referential draw -- not just
	// accurate blending -- round-trips the tile to main memory. Vulkan reaches the same copy-based
	// concept with an ordinary image copy and no tile flush. Measured on a Mali-G615 r44p1
	// (Anbernic RG 477V) with Shadow of the Colossus: 7 fps on GL against ~30 on Vulkan, same
	// device, same settings. Sending those devices to GL by default is what made 2.6.6.5 unplayable
	// on them.
	if (selection.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback))
	{
		s_android_auto_reason = "this GL driver cannot read the render target in tile memory";
		return true;
	}

	// Mali Valhall v9, v10 and v11 by architecture, whichever Vulkan driver is installed. Nothing here
	// looks at the Vulkan driver: Auto is decided from the system GL strings before a Vulkan device
	// exists, and those are Arm's whether the user loads our malisx2 pack or not. Placed after the
	// rules above so a device they already decide keeps the reason they report.
	if (selection.runtime_profile == RuntimeGpuProfile::Mali)
	{
		const u32 valhall_arch = GpuProfileDetector::MaliValhallArch(selection.gpu.architecture);
		if (MaliValhallArchPrefersVulkan(valhall_arch))
		{
			s_android_auto_reason_text = StringUtil::StdStringFromFormat(
				"%s is Valhall v%u, which Auto runs on Vulkan", selection.gpu.name.c_str(), valhall_arch);
			s_android_auto_reason = s_android_auto_reason_text.c_str();
			return true;
		}
		if (selection.gpu.architecture == MobileGpuArchitecture::MaliBifrost &&
			MaliBifrostModelPrefersVulkan(selection.gpu.model_number))
		{
			s_android_auto_reason_text = StringUtil::StdStringFromFormat(
				"%s is Bifrost arch 7, which Auto runs on Vulkan", selection.gpu.name.c_str());
			s_android_auto_reason = s_android_auto_reason_text.c_str();
			return true;
		}
	}

	return false;
}

GSRendererType GSUtil::GetPreferredRenderer()
{
	// Memorize the value, so we don't keep re-querying it.
	static GSRendererType preferred_renderer = GSRendererType::Auto;
	if (preferred_renderer == GSRendererType::Auto)
	{
#if defined(__APPLE__)
		// Mac: Prefer Metal hardware.
		preferred_renderer = GSRendererType::Metal;
#elif defined(_WIN32) && defined(ARCH_ARM64)
		// Default to DX12 on Windows-on-ARM.
		preferred_renderer = GSRendererType::DX12;
#elif defined(_WIN32)
		// Use D3D device info to select renderer.
		preferred_renderer = D3D::GetPreferredRenderer();
#elif defined(__ANDROID__)
		// Android: Auto resolves to Vulkan HW on Adreno (the tile-memory framebuffer-fetch fast
		// path), on any device whose GL driver cannot read the render target in-tile, and on every
		// Mali of arch 7 (Bifrost G31/G51/G52/G76), 9, 10 and 11 (Valhall), the parts malisx2
		// drives. OpenGL HW elsewhere (the arch 6 Bifrost parts and Midgard run
		// GL_ARM_shader_framebuffer_fetch, which is the fast path there; that was the reason Bifrost
		// stayed on OpenGL until the owner chose Vulkan for arch 7 on 2026-11-12; Xclipse has no
		// working VK fbfetch). The app sets g_gs_android_prefer_vk from AndroidAutoPrefersVulkan before the
		// GS starts. This only steers Auto — an explicit Vulkan/OpenGL/SW pick still wins.
#if defined(ENABLE_VULKAN) && defined(ENABLE_OPENGL)
		preferred_renderer = g_gs_android_prefer_vk ? GSRendererType::VK : GSRendererType::OGL;
		// Logged here rather than where it was decided: the decision happens at app startup, before
		// the log file exists. A renderer chosen silently is one nobody can diagnose from a report.
		Console.WriteLn("Android: Auto renderer -> %s, %s (GL_RENDERER='%s' GL_VERSION='%s').",
			g_gs_android_prefer_vk ? "Vulkan" : "OpenGL", AndroidAutoRendererReason(),
			s_android_gl_renderer.c_str(), s_android_gl_version.c_str());
#elif defined(ENABLE_OPENGL)
		preferred_renderer = GSRendererType::OGL;
#elif defined(ENABLE_VULKAN)
		preferred_renderer = GSRendererType::VK;
#else
		preferred_renderer = GSRendererType::SW;
#endif
#else
		// Linux: Prefer Vulkan if the driver isn't buggy.
#if defined(ENABLE_VULKAN)
		if (GSDeviceVK::IsSuitableDefaultRenderer())
			preferred_renderer = GSRendererType::VK;
#endif

			// Otherwise, whatever is available.
	if (preferred_renderer == GSRendererType::Auto) // If it's still auto, VK wasn't selected.
#if defined(ENABLE_OPENGL)
		preferred_renderer = GSRendererType::OGL;
#elif defined(ENABLE_VULKAN)
		preferred_renderer = GSRendererType::VK;
#else
		preferred_renderer = GSRendererType::SW;
#endif
#endif
	}

	return preferred_renderer;
}

const char* GSUtil::GetPSMName(int psm)
{
	switch (psm)
	{
		// Normal color
		case PSMCT32:  return "C_32";
		case PSMCT24:  return "C_24";
		case PSMCT16:  return "C_16";
		case PSMCT16S: return "C_16S";

		// Palette color
		case PSMT8:    return "P_8";
		case PSMT4:    return "P_4";
		case PSMT8H:   return "P_8H";
		case PSMT4HL:  return "P_4HL";
		case PSMT4HH:  return "P_4HH";

		// Depth
		case PSMZ32:   return "Z_32";
		case PSMZ24:   return "Z_24";
		case PSMZ16:   return "Z_16";
		case PSMZ16S:  return "Z_16S";

		case PSGPU24:  return "PS24";

		default:break;
	}
	return "BAD_PSM";
}

bool GSUtil::IsValidPSM(int psm)
{
	switch (psm)
	{
		case PSMCT32:
		case PSMCT24:
		case PSMCT16:
		case PSMCT16S:
		case PSMT8:
		case PSMT4:
		case PSMT8H:
		case PSMT4HL:
		case PSMT4HH:
		case PSMZ32:
		case PSMZ24:
		case PSMZ16:
		case PSMZ16S:
		case PSGPU24:
			return true;
		default:
			return false;
	}
}