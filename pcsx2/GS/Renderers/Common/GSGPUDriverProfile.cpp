// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Mobile GPU driver-bug database, ported from EmuCoreX (sashkinbro) with his approval.
// Adapted only where our enums differ; the rule table itself is his work.

#include "GS/Renderers/Common/GSGPUProfilePrivate.h"

#include <array>
#include <cctype>
#include <limits>

namespace GpuProfileDetail
{
namespace
{
// VkDriverId values, duplicated so this file needs no Vulkan headers and serves the GL tests.
constexpr u32 DRIVER_ID_IMAGINATION_PROPRIETARY = 7;
constexpr u32 DRIVER_ID_QUALCOMM_PROPRIETARY = 8;
constexpr u32 DRIVER_ID_ARM_PROPRIETARY = 9;
constexpr u32 DRIVER_ID_MESA_TURNIP = 18;
constexpr u32 DRIVER_ID_MESA_V3DV = 19;
constexpr u32 DRIVER_ID_MESA_PANVK = 20;
constexpr u32 DRIVER_ID_IMAGINATION_OPEN_SOURCE_MESA = 25;
constexpr u32 DRIVER_ID_MESA_HONEYKRISP = 26;

constexpr u64 Bug(DriverBug bug)
{
	return u64{1} << static_cast<u8>(bug);
}

constexpr u64 Workaround(DriverWorkaround workaround)
{
	return u64{1} << static_cast<u8>(workaround);
}

struct VersionBound
{
	u16 major = 0;
	u16 minor = 0;
	u16 patch = 0;
	u32 build = 0;
};

/// Whether a row is skipped for malisx2, our own Vulkan driver for Mali. malisx2 reports Arm's
/// vendorID, driverID and r44p1 revision on purpose, so rows written for Arm's blob match it; a
/// row that describes a defect of that blob and not of our driver says so here.
enum class Malisx2Exemption : u8
{
	/// The row applies to malisx2 like any other driver.
	None,
	/// Skipped for malisx2 whatever it advertises.
	Always,
	/// Skipped for malisx2 only when it advertises rasterization-order colour attachment access
	/// (MobileDriverContext::roaa_color_access). Without it the row keeps applying.
	WithRoaaColorAccess,
};

struct DriverRule
{
	const char* id;
	MobileGpuApi api = MobileGpuApi::Unknown;
	RuntimeGpuProfile vendor = RuntimeGpuProfile::Unknown;
	MobileGpuDriver driver = MobileGpuDriver::Unknown;
	MobileGpuArchitecture architecture = MobileGpuArchitecture::Unknown;
	u16 model_min = 0;
	u16 model_max = 0;
	u32 exact_raw_version = 0;
	VersionBound min_version;
	VersionBound max_version_exclusive;
	u32 min_android_sdk = 0;
	u32 max_android_sdk = 0;
	bool match_unknown_version = false;
	u64 bugs = 0;
	u64 workarounds = 0;
	/// Match only on a MediaTek SoC (Dimensity/Helio, or a bare mtNNNN part number).
	bool mediatek_soc_only = false;
	/// Lowercase substring that, when present in the hints (SoC and board identity), makes this
	/// rule NOT match. Used to exempt one measured part from a family-wide rule. One-directional:
	/// a device can narrow a rule but never widen it.
	const char* hint_exclude = nullptr;
	/// Lowercase substring that must be present in the hints for this rule to match. Only for a
	/// preference about one measured part; a defect should use a version or model bound instead.
	const char* hint_require = nullptr;
	/// A matched row is recorded in MobileDriverProfile::matched_rules and exempted_rules, and its
	/// bugs and workarounds are not applied.
	Malisx2Exemption exempt_malisx2 = Malisx2Exemption::None;
};

/// The SoC hint for the Anbernic RG 477V in the spelling Android ("mt6897") and the Linux
/// device tree ("mediatek,mt6897") share. Three rules key on it: the two destination-read
/// exemptions and the Vulkan preference, which depends on them. One constant keeps them in step.
constexpr const char* MEASURED_SOC_MT6897 = "mt6897";

constexpr int CompareVersion(const MobileDriverVersion& lhs, VersionBound rhs)
{
	if (lhs.major != rhs.major)
		return (lhs.major < rhs.major) ? -1 : 1;
	if (lhs.minor != rhs.minor)
		return (lhs.minor < rhs.minor) ? -1 : 1;
	if (lhs.patch != rhs.patch)
		return (lhs.patch < rhs.patch) ? -1 : 1;
	if (lhs.build != rhs.build)
		return (lhs.build < rhs.build) ? -1 : 1;
	return 0;
}

constexpr bool HasVersionBound(VersionBound bound)
{
	return bound.major != 0 || bound.minor != 0 || bound.patch != 0 || bound.build != 0;
}

static bool ParseUnsigned(std::string_view text, size_t start, u16* value, size_t* end)
{
	if (start >= text.size() || !std::isdigit(static_cast<unsigned char>(text[start])))
		return false;

	u32 parsed = 0;
	size_t pos = start;
	while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])))
	{
		parsed = parsed * 10 + static_cast<u32>(text[pos++] - '0');
		if (parsed > std::numeric_limits<u16>::max())
			return false;
	}

	*value = static_cast<u16>(parsed);
	*end = pos;
	return true;
}

static bool ParseUnsigned32(std::string_view text, size_t start, u32* value, size_t* end)
{
	if (start >= text.size() || !std::isdigit(static_cast<unsigned char>(text[start])))
		return false;

	u64 parsed = 0;
	size_t pos = start;
	while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos])))
	{
		parsed = parsed * 10 + static_cast<u32>(text[pos++] - '0');
		if (parsed > std::numeric_limits<u32>::max())
			return false;
	}

	*value = static_cast<u32>(parsed);
	*end = pos;
	return true;
}

static MobileDriverVersion ParseOpenGLDriverVersion(std::string_view version_string,
	RuntimeGpuProfile vendor)
{
	MobileDriverVersion version;
	const std::string lowered = ToLowerASCII(version_string);

	// ARM strings commonly contain "r54p1"; this is the only portion that has stable ordering.
	if (vendor == RuntimeGpuProfile::Mali)
	{
		for (size_t r = lowered.find('r'); r != std::string::npos; r = lowered.find('r', r + 1))
		{
			size_t end = r + 1;
			u16 release = 0;
			if (!ParseUnsigned(lowered, r + 1, &release, &end))
				continue;

			u16 patch = 0;
			if (end < lowered.size() && lowered[end] == 'p')
			{
				size_t patch_end = end + 1;
				ParseUnsigned(lowered, end + 1, &patch, &patch_end);
			}

			version.major = release;
			version.minor = patch;
			version.known = true;
			return version;
		}
	}

	// Imagination strings use the form "OpenGL ES 3.2 build 1.9@4850625". The branch and
	// change ID, rather than the leading GLES version, are the ordered driver identity.
	if (vendor == RuntimeGpuProfile::PowerVR)
	{
		const size_t marker = lowered.find("build ");
		if (marker == std::string::npos)
			return version;

		size_t end = marker + 6;
		u16 major = 0;
		if (!ParseUnsigned(lowered, end, &major, &end) || end >= lowered.size() || lowered[end] != '.')
			return version;

		u16 minor = 0;
		if (!ParseUnsigned(lowered, end + 1, &minor, &end))
			return version;

		u32 build = 0;
		if (end < lowered.size() && lowered[end] == '@')
		{
			size_t build_end = end + 1;
			if (!ParseUnsigned32(lowered, end + 1, &build, &build_end))
				return version;
		}

		version.major = major;
		version.minor = minor;
		version.build = build;
		version.known = true;
		return version;
	}

	// Qualcomm strings commonly contain "V@0502".
	size_t start = 0;
	if (vendor == RuntimeGpuProfile::Adreno)
	{
		const size_t marker = lowered.find("v@");
		if (marker != std::string::npos)
			start = marker + 2;
	}

	for (size_t pos = start; pos < lowered.size(); pos++)
	{
		u16 major = 0;
		size_t end = pos;
		if (!ParseUnsigned(lowered, pos, &major, &end))
			continue;

		u16 minor = 0;
		u16 patch = 0;
		if (end < lowered.size() && lowered[end] == '.')
		{
			size_t minor_end = end + 1;
			ParseUnsigned(lowered, end + 1, &minor, &minor_end);
			if (minor_end < lowered.size() && lowered[minor_end] == '.')
			{
				size_t patch_end = minor_end + 1;
				ParseUnsigned(lowered, minor_end + 1, &patch, &patch_end);
			}
		}

		version.major = major;
		version.minor = minor;
		version.patch = patch;
		version.known = true;
		return version;
	}

	return version;
}

static MobileDriverVersion ParseVulkanDriverVersion(const MobileDriverContext& context,
	MobileGpuDriver driver)
{
	MobileDriverVersion version;
	version.raw = context.driver_version;
	if (context.driver_version == 0)
		return version;

	const u32 raw = context.driver_version;
	version.major = static_cast<u16>(raw >> 22);
	version.minor = static_cast<u16>((raw >> 12) & 0x3ff);
	version.patch = static_cast<u16>(raw & 0xfff);

	if (driver == MobileGpuDriver::QualcommProprietary && (raw & 0x80000000u) == 0)
	{
		// Older Qualcomm releases used an undocumented, non-orderable encoding.
		version.known = false;
		version.major = 0;
		version.minor = 0;
		version.patch = 0;
		return version;
	}

	if (driver == MobileGpuDriver::ArmProprietary &&
		(version.patch != 0 || version.major > 100))
	{
		// Old Mali Vulkan releases placed a source hash in driverVersion.
		version.known = false;
		version.legacy_hash = true;
		version.major = 0;
		version.minor = 0;
		version.patch = 0;
		return version;
	}

	version.known = true;
	return version;
}

// Our own Turnip builds identify themselves in driverInfo. Mesa appends MESA_GIT_SHA1_OVERRIDE
// to the version, so a build tagged `axfl1-005` reports "Mesa 26.1.2 (git-axfl1-005)". A tag
// `axfl<G>-` means the build carries generation <G> (decimal, from 1) of the declared-feedback-loop
// ordering fix. Older tags such as `armsx2-001` deliberately do not match; some lack the fix.
//
// A false positive would drop the barriers that keep other drivers correct, so the parse is
// strict: token boundary before `git-`, at least one digit, nonzero value, trailing hyphen.
// Release-tarball distro drivers carry no git sha and cannot match.
static u32 ParseFixGeneration(std::string_view driver_info)
{
	constexpr std::string_view TAG_PREFIX = "git-axfl";
	// Bounds the accumulator on strings that are not a tag.
	constexpr size_t MAX_DIGITS = 4;

	const std::string lowered = ToLowerASCII(driver_info);
	for (size_t at = lowered.find(TAG_PREFIX); at != std::string::npos;
		at = lowered.find(TAG_PREFIX, at + 1))
	{
		if (at > 0 && std::isalnum(static_cast<unsigned char>(lowered[at - 1])))
			continue;

		size_t pos = at + TAG_PREFIX.size();
		u32 generation = 0;
		size_t digits = 0;
		while (pos < lowered.size() && digits < MAX_DIGITS &&
			   std::isdigit(static_cast<unsigned char>(lowered[pos])))
		{
			generation = generation * 10 + static_cast<u32>(lowered[pos++] - '0');
			digits++;
		}

		if (digits == 0 || generation == 0 || pos >= lowered.size() || lowered[pos] != '-')
			continue;

		return generation;
	}

	return 0;
}

// The Adreno parts on which Turnip takes the declared feedback loop with our per-draw barriers kept
// (MobileDriverProfile::prefers_declared_loop_with_barriers): on 7xx the 730 and up, the 725 and the
// 722, and every 8xx part.
//
// 7xx: the 740, the 722 and the 730 have been run. The 750 is in as the 740's neighbour in Mesa's
// freedreno table. The 725 is Turnip's name for chip 0x07030002, the GPU of the Snapdragon 8+ Gen 1 (the
// kernel calls it Adreno730v3; the Qualcomm driver says 730) and of the 7+ Gen 2. Turnip gives it the
// 730's device entry plus one command-buffer-start erratum, so it is in as the 730's sibling. Neither
// SoC has been run. On the 730 (Snapdragon 8 Gen 1) the copy road drew a frame of The Godfather with
// the walls dark and the room offset, the indoor flicker 7+ Gen 2 users reported, where this road drew
// what the software renderer draws; and at 2x it cost 37% frame time on Stuntman, 23% on Dragon Ball Z
// Budokai Tenkaichi 3 and 17% on God of War II (dump replays).
// The 722 (Snapdragon 7 Gen 4) is an a7xx generation 1 part derived from the 730, and
// Turnip runs it through the same CHIP == A7XX paths as the 740. A pass that declares the loop is not
// tiled, so the 722's smaller GMEM does not enter those draws. The road this rule replaces, the
// render-target copy, draws primitives that overlap within one draw wrong on any part.
//
// 8xx: only the 830 (Snapdragon 8 Elite) has been run. On it the declared loop with our barriers draws
// the same pixels as the copy road on all 22 dumps of a replay corpus, and cuts the render passes and
// copies a frame (Sly 3 at 2x: 19 passes and 6 copies against 65 and 32; Stuntman at 2x: 18 and 7
// against 860 and 432). That is CPU time on a part whose replay is limited by the GS thread: in
// interleaved replays at 2x the GS thread took 0.29 ms less a frame on Sly 3 (2.9%) and 2.86 ms less on
// Stuntman (29%), and the frame time moved with it. Those are dump replays on one device, not play.
// The other 8xx parts run through the same a8xx code in Turnip, so the rule covers all of them and is
// withdrawn for a part if a report shows it drawing wrong.
//
// Not in the list: the 702, which Mesa's freedreno table files as an a6xx-family part, and the 710
// and 720. None have been run.
static constexpr bool PrefersDeclaredLoopWithBarriers(MobileGpuArchitecture architecture, u16 model)
{
	switch (architecture)
	{
		case MobileGpuArchitecture::Adreno7xx: return model >= 730 || model == 725 || model == 722;
		case MobileGpuArchitecture::Adreno8xx: return true;
		default: return false;
	}
}

// The Adreno 6xx parts on which Turnip takes the barrier-kept declared loop for the destination-alpha
// draws only (MobileDriverProfile::prefers_declared_loop_for_destination_alpha). Only the 613 (RG 55G1)
// has been run. On the render-target copy road a destination-alpha draw that cannot ride a barrier
// builds its stencil from the target in a pass of its own, so every such draw ends the pass twice:
// Stuntman issues about 1,070 a frame, 2,170 passes against 18 with the loop. The loop for every
// self-read (the preference of the 7xx and 8xx parts) rendered Black, OutRun, Katamari and Shadow of the Colossus
// differently from run to run on this part, with the barriers kept; the copy road was stable.
//
// Not in the list: the 610 and the other gen1 parts, which have not been run on this road, and the gen2
// and later parts (TrustsGeneration1OrderingOnA6xx), which take the ordering fact with a tagged build and
// the copy road without one.
static constexpr bool PrefersDestinationAlphaLoopOnA6xx(u16 model)
{
	return model == 613;
}

// The Adreno 7xx parts on which a generation-2 Turnip build is trusted to order the declared loop
// with no barrier from us (MobileDriverProfile::orders_declared_feedback_loop): the 730 and up and the
// 725. The 722 is NOT in this list, although it is in the one above. On the 730 the driver-ordered road
// drew the same frames as the barrier-kept one, within two levels, on eight dumps; the 725 is in as its
// sibling.
//
// On the 722, with our barriers dropped and the driver's ordering trusted, NASCAR Thunder 2002 and
// Splashdown render differently from the barrier-kept frames and differently from run to run. With the
// barriers kept the frames are stable. It reproduced on two driver builds, so it is the part and not one
// build; the cause is not known. The 722 therefore keeps our barriers under a generation-2 tag. The
// Adreno 610 behaved the same under the generation-1 build, hence the bound on that claim below.
static constexpr bool TrustsGeneration2OrderingOnA7xx(u16 model)
{
	return model >= 730 || model == 725;
}

// The Adreno 6xx parts on which a generation-1 Turnip build is trusted to order the declared loop: the
// ones Mesa's freedreno table files as a6xx gen2, gen3 or gen4. Measured correct on the 650 (gen3). The
// 610 (gen1_low) renders the declared road differently from run to run, so gen1 and gen1_low stay on
// the copy road: 605, 608, 610, 612, 613, 615, 616, 618, 619, 620 and 630.
//
// The bound follows the generation, not the model number: the 644 (Snapdragon 7 Gen 1, "A662" in
// kgsl) and the 643 are gen4 like the 660, and the 621 and 623 are gen3 like the 650. The driver change
// behind generation 1 emits for every CHIP == A6XX part. Only the 650 has been run; the rest are in as
// its generation siblings.
static constexpr bool TrustsGeneration1OrderingOnA6xx(u16 model)
{
	switch (model)
	{
		case 621: case 623: case 640: case 643: case 644: case 650:
		case 660: case 663: case 680: case 690:
			return true;
		default:
			return false;
	}
}

static MobileGpuDriver DetectDriver(const GpuProfileSelection& selection,
	const MobileDriverContext& context, std::string_view lowered_hints)
{
	switch (context.driver_id)
	{
		case DRIVER_ID_ARM_PROPRIETARY: return MobileGpuDriver::ArmProprietary;
		case DRIVER_ID_MESA_PANVK: return MobileGpuDriver::MesaPanVK;
		case DRIVER_ID_QUALCOMM_PROPRIETARY: return MobileGpuDriver::QualcommProprietary;
		case DRIVER_ID_MESA_TURNIP: return MobileGpuDriver::MesaTurnip;
		case DRIVER_ID_IMAGINATION_PROPRIETARY: return MobileGpuDriver::ImaginationProprietary;
		case DRIVER_ID_IMAGINATION_OPEN_SOURCE_MESA: return MobileGpuDriver::MesaPowerVR;
		default: break;
	}

	const std::string driver_hints = ToLowerASCII(
		std::string(context.driver_name) + " " + std::string(context.driver_info) + " " +
		std::string(lowered_hints));
	if (ContainsAny(driver_hints, {"turnip", "freedreno"}))
		return MobileGpuDriver::MesaTurnip;
	if (ContainsAny(driver_hints, {"panvk", "panfrost"}))
		return MobileGpuDriver::MesaPanVK;
	if (ContainsAny(driver_hints, {"pvr mesa", "powervr mesa"}))
		return MobileGpuDriver::MesaPowerVR;
	if (ContainsAny(driver_hints, {"angle"}))
		return MobileGpuDriver::Angle;

	// With no explicit driver ID, Vulkan and native GLES vendor IDs identify the proprietary stack.
	switch (selection.runtime_profile)
	{
		case RuntimeGpuProfile::Mali:
			return MobileGpuDriver::ArmProprietary;
		case RuntimeGpuProfile::Adreno:
			return MobileGpuDriver::QualcommProprietary;
		case RuntimeGpuProfile::PowerVR:
			return MobileGpuDriver::ImaginationProprietary;
		default:
			return MobileGpuDriver::Unknown;
	}
}

static bool RuleMatches(const DriverRule& rule, const GpuProfileSelection& selection,
	const MobileDriverContext& context, const MobileDriverProfile& profile,
	std::string_view lowered_hints)
{
	if (rule.hint_exclude != nullptr && lowered_hints.find(rule.hint_exclude) != std::string_view::npos)
		return false;
	if (rule.hint_require != nullptr && lowered_hints.find(rule.hint_require) == std::string_view::npos)
		return false;
	if (rule.mediatek_soc_only && !selection.is_mediatek_soc)
		return false;
	if (rule.api != MobileGpuApi::Unknown && rule.api != profile.api)
		return false;
	if (rule.vendor != RuntimeGpuProfile::Unknown && rule.vendor != selection.runtime_profile)
		return false;
	if (rule.driver != MobileGpuDriver::Unknown && rule.driver != profile.driver)
		return false;
	if (rule.architecture != MobileGpuArchitecture::Unknown &&
		rule.architecture != selection.gpu.architecture)
	{
		return false;
	}
	if ((rule.model_min != 0 || rule.model_max != 0) &&
		(selection.gpu.model_number < rule.model_min || selection.gpu.model_number > rule.model_max))
	{
		return false;
	}
	if (rule.exact_raw_version != 0 && profile.version.raw != rule.exact_raw_version)
		return false;
	if (rule.min_android_sdk != 0 && context.android_sdk < rule.min_android_sdk)
		return false;
	if (rule.max_android_sdk != 0 && context.android_sdk > rule.max_android_sdk)
		return false;

	const bool has_version_range =
		HasVersionBound(rule.min_version) || HasVersionBound(rule.max_version_exclusive);
	if (has_version_range && !profile.version.known)
		return rule.match_unknown_version;
	if (HasVersionBound(rule.min_version) && CompareVersion(profile.version, rule.min_version) < 0)
		return false;
	if (HasVersionBound(rule.max_version_exclusive) &&
		CompareVersion(profile.version, rule.max_version_exclusive) >= 0)
	{
		return false;
	}
	return true;
}

// Whether a row that matched is skipped because the driver is malisx2. Runs after RuleMatches, so
// the row is recorded as matched either way.
static bool IsExemptForMaliSX2(const DriverRule& rule, const MobileDriverContext& context)
{
	if (rule.exempt_malisx2 == Malisx2Exemption::None ||
		!GpuProfileDetector::IsMaliSX2Driver(context.driver_info))
	{
		return false;
	}
	return rule.exempt_malisx2 != Malisx2Exemption::WithRoaaColorAccess || context.roaa_color_access;
}

// Sources and upstream revisions are mirrored in docs/gpu-driver-database.json. A known bug is
// not automatically an active workaround: expensive fallbacks stay off until they have a bounded,
// tested condition.
static constexpr std::array<DriverRule, 39> s_driver_rules = {{
	{"gl-arm-buffer-stream", MobileGpuApi::OpenGL, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenBufferStreaming) | Bug(DriverBug::BrokenUnsynchronizedMapping) |
			Bug(DriverBug::BrokenVectorBitwiseAnd) | Bug(DriverBug::BrokenVSync),
		Workaround(DriverWorkaround::ScalarizeVectorBitwiseAnd)},
	{"gl-arm-g57-fifo", MobileGpuApi::OpenGL, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 57, 57, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenVSync), Workaround(DriverWorkaround::ForceFifoPresent)},
	// Deliberately NO GL rule for r44p1 in-tile render-target self-read. Do not "complete the
	// pair" with the Vulkan rule below. On GLES, fetch and texture barrier are one capability, so
	// gating it turns every self-referential draw into an RT copy plus a tile flush, which made
	// games unplayable (Shadow of the Colossus 30 -> 7 fps on an RG 477V). The fetch path does
	// corrupt some content on this driver (MGS3); users who need correct output use Vulkan, where
	// the RT copy is an ordinary image copy. A rule re-added here also flips Auto to Vulkan via
	// GSUtil::AndroidAutoPrefersVulkan, which reads this table.
	//
	// MT6897 (Dimensity 8300, Mali-G615 MC6) keeps its working GL fetch path, but Auto is sent to
	// Vulkan because its exemption from the destination-read denies below lets Vulkan read the
	// target in tile memory, which measured faster. A preference, not a defect: no bug bit. Stated
	// as a rule so it keys on the same SoC hint as the exemptions.
	{"gl-mt6897-prefer-vulkan", MobileGpuApi::OpenGL, RuntimeGpuProfile::Mali,
		MobileGpuDriver::Unknown, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		0, Workaround(DriverWorkaround::PreferVulkanRenderer), false, nullptr, MEASURED_SOC_MT6897},
	{"gl-qualcomm-compiler", MobileGpuApi::OpenGL, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::QualcommProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenBufferStreaming) | Bug(DriverBug::BrokenNegatedBoolean) |
			Bug(DriverBug::BrokenPrimitiveRestart),
		Workaround(DriverWorkaround::RewriteBooleanNegation)},
	{"gl-powervr-driver", MobileGpuApi::OpenGL, RuntimeGpuProfile::PowerVR,
		MobileGpuDriver::ImaginationProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenBufferStreaming), 0},
	{"gl-powervr-bitwise-before-1-8-4693462", MobileGpuApi::OpenGL, RuntimeGpuProfile::PowerVR,
		MobileGpuDriver::ImaginationProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0,
		{}, {1, 8, 0, 4693462}, 0, 0, true,
		Bug(DriverBug::BrokenBitwiseOpNegation),
		Workaround(DriverWorkaround::StoreBitwiseNegationInTemporary)},
	// Upstream keys this on a PowerVR Series5 architecture we do not carry; the 500-599 model
	// range selects SGX 5xx just as narrowly.
	{"gl-powervr-sgx-tall-mipmap", MobileGpuApi::OpenGL, RuntimeGpuProfile::PowerVR,
		MobileGpuDriver::ImaginationProprietary, MobileGpuArchitecture::PowerVR, 500, 599, 0,
		{}, {}, 0, 0, false, Bug(DriverBug::BrokenGenerateMipmapTallTexture),
		Workaround(DriverWorkaround::GenerateMipmapManuallyForTallTextures)},
	{"gl-android-shader-serialization", MobileGpuApi::OpenGL, RuntimeGpuProfile::Unknown,
		MobileGpuDriver::Unknown, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 1, 0, false,
		Bug(DriverBug::BrokenMultithreadedShaderCompilation), 0},
	{"vk-android-shader-serialization", MobileGpuApi::Vulkan, RuntimeGpuProfile::Unknown,
		MobileGpuDriver::Unknown, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 1, 0, false,
		Bug(DriverBug::BrokenMultithreadedShaderCompilation), 0},
	{"vk-arm-proprietary", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenPrimitiveRestart) | Bug(DriverBug::BrokenPushDescriptors) |
			Bug(DriverBug::BrokenAttachmentFeedbackLoopLayout) | Bug(DriverBug::BrokenVectorBitwiseAnd),
		Workaround(DriverWorkaround::UseDescriptorSets) |
			Workaround(DriverWorkaround::DisableAttachmentFeedbackLoopLayout) |
			Workaround(DriverWorkaround::ScalarizeVectorBitwiseAnd)},
	// Arm's Mali driver before r30 segfaults compiling any pipeline that queries an image size.
	{"vk-arm-image-query-before-r30", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {30, 0, 0},
		0, 0, false, Bug(DriverBug::BrokenImageQuery),
		Workaround(DriverWorkaround::PassTextureSizeInUniform)},
	// Slow cached readback (from Dolphin's BUG_SLOW_CACHED_READBACK_MEMORY) measured backwards on
	// r44p1 / Mali-G615: a non-coherent cached type with explicit invalidates beat the coherent
	// map about 12x per readback. That does not prove it wrong on older parts, so the preference
	// is split around exactly [r44p1, r44p2), the measured revision; everything else keeps the
	// coherent preference.
	{"vk-arm-slow-cached-readback-before-r44p1", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {44, 1, 0},
		0, 0, true, Bug(DriverBug::SlowCachedReadbackMemory),
		Workaround(DriverWorkaround::PreferCoherentReadback)},
	{"vk-arm-slow-cached-readback-after-r44p1", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {44, 2, 0}, {},
		0, 0, false, Bug(DriverBug::SlowCachedReadbackMemory),
		Workaround(DriverWorkaround::PreferCoherentReadback)},
	{"vk-arm-empty-renderpass", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0xaa9c4b29u, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenEmptyRenderPass), 0},
	{"vk-arm-constant-load-r32-r39", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {32, 0, 0}, {40, 0, 0},
		0, 0, false, Bug(DriverBug::BrokenConstantLoad), 0},
	{"vk-arm-midgard-uniform-indexing", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::MaliMidgard, 830, 880, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenUniformIndexing), Workaround(DriverWorkaround::RewriteUniformIndexing)},
	{"vk-arm-imageless-r38", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {38, 0, 0}, {38, 2, 0},
		0, 0, false, Bug(DriverBug::BrokenImagelessFramebuffer), 0},
	{"vk-arm-extended-dynamic-before-r44p1", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {44, 1, 0},
		0, 0, true, Bug(DriverBug::BrokenExtendedDynamicState), 0},
	{"vk-arm-dynamic-rendering-before-r52", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {52, 0, 0},
		0, 0, true, Bug(DriverBug::BrokenDynamicRendering), 0},
	// r44p1 on Vulkan loses the device (VK_ERROR_DEVICE_LOST at vkWaitForFences) under the
	// in-tile self-read: a crash gate, not a perf trade. Disabling only the feedback-loop layout is
	// not enough (r44p1 does not advertise VK_EXT_attachment_feedback_loop_layout); the fatal read
	// is the ROAA/barrier one, and only reading a separate copy survives.
	//
	// MT6897 is exempt on measurement: its r44p1 runs the in-tile read with no device loss or stale
	// content, where the founding report (Motorola Edge 60 Pro, also r44p1) crashed on nearly every
	// game. No version bound separates the two blobs, so the exemption is per SoC.
	//
	// malisx2 reports r44p1 on purpose but is not Arm's blob, and the device loss is the blob's.
	// It is exempt without condition: a malisx2 build that cannot do the in-tile read (no
	// rasterization-order access) falls to the barrier road, which the driver supports.
	//
	// The other half of the r44p1 workaround, the Vulkan device not using the feedback-loop layout,
	// is VulkanDeviceRules::avoid_feedback_loop_layout below.
	{"vk-arm-r44p1-attachment-self-read", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {44, 1, 0}, {44, 2, 0},
		0, 0, false,
		Bug(DriverBug::BrokenSubpassFeedback) | Bug(DriverBug::BrokenAttachmentFeedbackLoopLayout),
		Workaround(DriverWorkaround::UseRenderTargetCopyForFeedback), false, MEASURED_SOC_MT6897, nullptr,
		Malisx2Exemption::Always},
	// ROAA destination-read deny list. These parts advertise rasterization-order attachment
	// access and return zero or stale destination colour through it (black or missing textures,
	// not a crash), so the renderer uses the per-primitive texture-barrier path instead.
	//
	// The MediaTek rule is a vendor-wide guess (from sashkinbro/EmuCoreX), not a per-driver fact,
	// and it is costly where wrong: Mali reports dualSrcBlend=false, so every SRC1 draw is
	// software-blended and needs a barrier per primitive. EmuCore/GS/ForceMaliFramebufferFetch lets
	// a user on another MediaTek part lift it. MT6897 is exempt: measured, and the read is correct.
	//
	// Both ROAA rows describe Arm's blob. malisx2 is exempt from them once it advertises the access
	// itself; a malisx2 pack that does not keeps the rows and gets the barrier road.
	{"vk-mediatek-mali-roaa-destination-read", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::Unknown, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenRoaaDestinationRead), 0, true, MEASURED_SOC_MT6897, nullptr,
		Malisx2Exemption::WithRoaaColorAccess},
	// Mali-G57 across SoC vendors, so keyed on the model rather than the SoC.
	{"vk-arm-g57-roaa-destination-read", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::Unknown, MobileGpuArchitecture::Unknown, 57, 57, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenRoaaDestinationRead), 0, false, nullptr, nullptr,
		Malisx2Exemption::WithRoaaColorAccess},
	// BrokenPushDescriptorsAfterRunDraw: after a run-program draw, later draws that push their textures sample the wrong
	// texture (NFS Underground 2's background drawn as its glyph sheet). Binding allocated sets instead, or the run
	// program off, draws right; Turnip on the same Adreno 722 draws the same command stream right. Measured on
	// 512.800.73; the reports span Adreno 610 to 840 and 512.615 to 512.842, so no version or model bound.
	{"vk-qualcomm-proprietary", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::QualcommProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenPrimitiveRestart) | Bug(DriverBug::BrokenProvokingVertex) |
			Bug(DriverBug::BrokenSubpassFeedback) |
			Bug(DriverBug::BrokenAttachmentFeedbackLoopLayout) |
			Bug(DriverBug::BrokenReversedDepthRange) | Bug(DriverBug::SlowCachedReadbackMemory) |
			Bug(DriverBug::SlowOptimalImageToBufferCopy) | Bug(DriverBug::BrokenPushDescriptorsAfterRunDraw),
		Workaround(DriverWorkaround::DisableProvokingVertex) |
			Workaround(DriverWorkaround::PreferCoherentReadback) |
			Workaround(DriverWorkaround::UseRenderTargetCopyForFeedback)},
	// Turnip's first HOST_COHERENT type is write-combined, so VKStreamBuffer's rings land there.
	// On Adreno 610 taking the cached non-coherent type plus a clean per commit cut GS-thread time
	// by 20-30% on streaming-heavy titles, output unchanged.
	//
	// Measured on one part only, and must not be widened by memory-table shape: on Mali-G615
	// (MT6897), which also lacks a cached coherent type, the same trade lost on every title. Whether
	// the clean is cheaper than write-combined stores is a CPU/cache property, not visible in the
	// memory table. Other low-tier Adreno 6xx are candidates to measure, not to include. Adreno 650
	// offers a cached coherent type and lost on it too. Turnip only: the proprietary driver's memory
	// table has not been examined.
	{"vk-turnip-a610-cached-stream-rings", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::MesaTurnip, MobileGpuArchitecture::Unknown, 610, 610, 0, {}, {}, 0, 0, false,
		0, Workaround(DriverWorkaround::PreferCachedStreamRingMemory)},
	// Turnip does not share the Qualcomm driver's other defects but has the same broken
	// render-target self-read, so it needs its own rule (vk-qualcomm-proprietary keys on the
	// proprietary driver). Issue #442: with an HD texture pack, Tales of the Abyss loses its 2D text
	// once the RT self-read engages. On Turnip + Adreno 650 both in-pass forms (subpassLoad input
	// attachment and feedback-loop-layout texelFetch) drop the content; a separate RT copy is
	// correct. Hence both bug bits and the copy workaround.
	//
	// Model bounds are 0/0, so this covers every Adreno on Turnip, though the evidence is Adreno 650
	// only; narrowing it would have no better evidence. Where a part has been measured on the
	// declared feedback loop, orders_declared_feedback_loop / prefers_declared_loop_with_barriers
	// outrank this rule in GSSelfReadRoadPolicy.h, because the copy road renders wrong there.
	{"vk-turnip-attachment-self-read", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::MesaTurnip, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenSubpassFeedback) | Bug(DriverBug::BrokenAttachmentFeedbackLoopLayout),
		Workaround(DriverWorkaround::UseRenderTargetCopyForFeedback)},
	// Turnip sometimes applies VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR as if the blend constant
	// were zero, while ONE_MINUS_SRC1_COLOR in the same pass is correct. Visible as Katamari
	// Damacy's ball saturating to white. The submitted state is correct (confirmed in a capture);
	// re-emitting the constant before each draw changes nothing, and identical draw streams replay
	// right or wrong depending on run history.
	//
	// No version bound either way: seen on Adreno 610, 650 and 740 across every Mesa tested up to
	// 26.3-devel, while the Qualcomm driver on the same 740 is correct. Upstream has no fix to bound
	// the top at.
	{"vk-turnip-blend-constant-ignored", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::MesaTurnip, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenBlendConstant), 0},
	// On Turnip a draw that samples with the hardware's lod (implicit derivatives), merged into one host draw with
	// draws that sample another way, gets some pixels wrong, and differently from one replay to the next: the run
	// machine's mixed runs moved Spider-Man 3's lighting on an Adreno 613 at Minimum blending and a few pixels at
	// Basic, while a run with one kind of sampling was exact and repeatable. Keeping helper invocations alive, taking
	// the derivatives before any branch, or one sampling call with a lod query did not help; the driver-level cause
	// is not known. malisx2 and the M2 draw mixed runs exactly, so they keep them.
	//
	// Model bounds 0/0: the evidence is the 613 alone, and the 650 runs the same compiler.
	{"vk-turnip-mixed-sampling-derivatives", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::MesaTurnip, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenMixedSamplingDerivatives), 0},
	// Under Turnip the GPU stalls when a run draw samples many textures through the filtered sampler; fetching avoids
	// the sampler. Measured on the Adreno 650: the same run draws with every sample a texelFetch did not stall, and a
	// group that sampled at most four textures through the sampler did not either. So a run group samples at most four
	// textures through the sampler, and past them a small row whose texture has one level is filtered by hand from
	// texelFetch while a large one starts the next group (GSRunsPolicy::PlaceRow).
	//
	// The 613 and the 722 under Turnip ran the same draws without stalling. The other Adreno 6xx parts have not been
	// run; they are covered because their GPU-loss rate rose with the release that introduced run draws, and they
	// share the 650's driver paths. The 613 is left out as measured clean, and the 7xx and 8xx parts are not covered.
	// A row takes one model range, so the 6xx parts are two rows, either side of the 613.
	{"vk-turnip-a6xx-run-sampling-stall-below-a613", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::MesaTurnip, MobileGpuArchitecture::Adreno6xx, 600, 612, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::StallsOnFilteredRunSampling), 0},
	{"vk-turnip-a6xx-run-sampling-stall-above-a613", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::MesaTurnip, MobileGpuArchitecture::Adreno6xx, 614, 699, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::StallsOnFilteredRunSampling), 0},
	// Turnip below Mesa 26.2 hangs the GPU on A6XX_EARLY_Z_LATE_Z + a D32_SFLOAT_S8_UINT
	// depth-stencil attachment + a fragment shader that can discard. With a stencil buffer every
	// depth target is D32S8, and GSDeviceVK::SetupDATE's stencil pre-pass is that draw, so the first
	// DATE draw loses the device. Fixed upstream in 26.2 ("tu/a6xx: Work around D32S8 EARLY_Z_LATE_Z
	// hang", MR !41858, demotes to LATE_Z); not in any 26.1.x.
	//
	// Turnip only: the proprietary driver was never tested for this. vk-adreno5xx-depth-stencil
	// declares BrokenDepthStencilDiscard on its own evidence and deliberately does not take this
	// workaround.
	{"vk-turnip-d32s8-early-z-late-z-hang", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::MesaTurnip, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {26, 2, 0},
		0, 0, true, Bug(DriverBug::BrokenDepthStencilDiscard),
		Workaround(DriverWorkaround::DisableStencilBuffer)},
	{"vk-qualcomm-pre-adreno8-readback", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::QualcommProprietary, MobileGpuArchitecture::Unknown, 200, 799, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::SlowOptimalImageToBufferCopy),
		Workaround(DriverWorkaround::UseStagingImageForReadback)},
	{"vk-adreno5xx-depth-stencil", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::QualcommProprietary, MobileGpuArchitecture::Adreno5xx, 500, 599, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenDepthStencilDiscard) | Bug(DriverBug::BrokenColorWriteMaskWithDepthTest),
		Workaround(DriverWorkaround::EmulateColorWriteMask)},
	{"vk-qualcomm-dynamic-rendering-before-512-801", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::QualcommProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {512, 801, 0},
		0, 0, true, Bug(DriverBug::BrokenDynamicRendering), 0},
	{"vk-qualcomm-imageless-before-512-806", MobileGpuApi::Vulkan, RuntimeGpuProfile::Adreno,
		MobileGpuDriver::QualcommProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {512, 806, 0},
		0, 0, true, Bug(DriverBug::BrokenImagelessFramebuffer), 0},
	{"vk-powervr-proprietary", MobileGpuApi::Vulkan, RuntimeGpuProfile::PowerVR,
		MobileGpuDriver::ImaginationProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenPushDescriptors) | Bug(DriverBug::BrokenAttachmentFeedbackLoopLayout) |
			Bug(DriverBug::Broken16BitTextureFormats) |
			Bug(DriverBug::BrokenDynamicRendering) | Bug(DriverBug::BrokenImagelessFramebuffer) |
			Bug(DriverBug::BrokenPrimitiveTopologyDynamicState) |
			Bug(DriverBug::BrokenGraphicsPipelineLibrary),
		Workaround(DriverWorkaround::UseDescriptorSets) |
			Workaround(DriverWorkaround::DisableAttachmentFeedbackLoopLayout)},
	{"vk-powervr-clear-loadop-1-7-to-1-10", MobileGpuApi::Vulkan, RuntimeGpuProfile::PowerVR,
		MobileGpuDriver::ImaginationProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0,
		{1, 7, 0}, {1, 10, 0}, 0, 0, false, Bug(DriverBug::BrokenClearLoadOpRenderPass),
		Workaround(DriverWorkaround::AvoidClearLoadOpRenderPass)},
	{"vk-powervr-old-swapchain-width", MobileGpuApi::Vulkan, RuntimeGpuProfile::PowerVR,
		MobileGpuDriver::ImaginationProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		0, Workaround(DriverWorkaround::AlignSwapchainWidthTo32)},
	{"vk-powervr-primitive-topology", MobileGpuApi::Vulkan, RuntimeGpuProfile::PowerVR,
		MobileGpuDriver::ImaginationProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {}, {}, 0, 0, false,
		Bug(DriverBug::BrokenPrimitiveTopologyDynamicState), 0},
	{"vk-arm-jm-r46-r50-extended-dynamic", MobileGpuApi::Vulkan, RuntimeGpuProfile::Mali,
		MobileGpuDriver::ArmProprietary, MobileGpuArchitecture::Unknown, 0, 0, 0, {46, 0, 0}, {51, 0, 0},
		0, 0, false, Bug(DriverBug::BrokenExtendedDynamicState), 0},
}};
// MobileDriverProfile::matched_rules is one bit per row.
static_assert(s_driver_rules.size() <= 64);
} // namespace

MobileDriverProfile ResolveDriverProfile(const GpuProfileSelection& selection,
	const MobileDriverContext& context, std::string_view lowered_hints)
{
	MobileDriverProfile profile;
	profile.api = context.api;
	profile.driver = DetectDriver(selection, context, lowered_hints);
	profile.driver_name = context.driver_name.empty() ? std::string() : std::string(context.driver_name);
	profile.version = (context.api == MobileGpuApi::Vulkan) ?
		ParseVulkanDriverVersion(context, profile.driver) :
		ParseOpenGLDriverVersion(context.api_version_string, selection.runtime_profile);
	profile.version.raw = context.driver_version;

	if (selection.runtime_profile != RuntimeGpuProfile::Unknown)
		profile.confidence = selection.gpu.recognized ?
			DriverProfileConfidence::Model : DriverProfileConfidence::Vendor;
	if (profile.driver != MobileGpuDriver::Unknown)
		profile.confidence = DriverProfileConfidence::Driver;
	if (profile.version.known)
		profile.confidence = DriverProfileConfidence::DriverVersion;

	// Two driver facts that do not come from the rule table. Both default false, so an
	// unmeasured driver keeps its current road.
	//
	// Ordering: Turnip with a fix-generation tag. Generation 1 changes emission for A6XX only, so it
	// is trusted on the Adreno 6xx parts TrustsGeneration1OrderingOnA6xx names, Mesa's a6xx gen2 and
	// later; on Adreno 610 the declared road renders inconsistently run to run while the copy road is
	// stable, so the gen1 parts keep their barriers and copy road. Generation 2 adds the A7XX half (the per-overlap prim mode and the per-draw flush for a
	// declared loop) and is trusted on the parts TrustsGeneration2OrderingOnA7xx names, the 730 and
	// up and the 725. The 722 is on the declared-loop preference below but not here: without our
	// barriers it renders unstably. A Qualcomm driver cannot carry a Mesa git tag.
	profile.declared_loop_fix_generation = ParseFixGeneration(context.driver_info);
	const bool tagged_turnip_vk = (context.api == MobileGpuApi::Vulkan) && (profile.driver == MobileGpuDriver::MesaTurnip);
	const bool a6xx_fix = (profile.declared_loop_fix_generation >= 1) &&
		                  (selection.gpu.architecture == MobileGpuArchitecture::Adreno6xx) &&
		                  TrustsGeneration1OrderingOnA6xx(selection.gpu.model_number);
	const bool a7xx_fix = (profile.declared_loop_fix_generation >= 2) &&
		                  (selection.gpu.architecture == MobileGpuArchitecture::Adreno7xx) &&
		                  TrustsGeneration2OrderingOnA7xx(selection.gpu.model_number);
	profile.orders_declared_feedback_loop = tagged_turnip_vk && (a6xx_fix || a7xx_fix);
	// The a7xx half orders a draw against earlier draws; within a draw it orders overlapping
	// primitives only for a pipeline that requests rasterization-order access.
	profile.declared_loop_orders_overlap_on_request = tagged_turnip_vk && a7xx_fix && !a6xx_fix;

	// The a7xx and a8xx preference is about the part, not the build, so it needs no tag: on Adreno 740
	// the declared loop with our barriers is correct and stable where the copy road renders wrong, and on
	// the 830 it draws what the copy road draws with fewer passes. Limited to the parts
	// PrefersDeclaredLoopWithBarriers names. It claims no ordering: the 8xx parts get no
	// orders_declared_feedback_loop, since the generation-2 half of the driver fix is a7xx code.
	profile.prefers_declared_loop_with_barriers =
		(context.api == MobileGpuApi::Vulkan) && (profile.driver == MobileGpuDriver::MesaTurnip) &&
		PrefersDeclaredLoopWithBarriers(selection.gpu.architecture, selection.gpu.model_number);
	profile.prefers_declared_loop_for_destination_alpha =
		(context.api == MobileGpuApi::Vulkan) && (profile.driver == MobileGpuDriver::MesaTurnip) &&
		(selection.gpu.architecture == MobileGpuArchitecture::Adreno6xx) &&
		PrefersDestinationAlphaLoopOnA6xx(selection.gpu.model_number);

	for (size_t row = 0; row < s_driver_rules.size(); row++)
	{
		const DriverRule& rule = s_driver_rules[row];
		if (std::string_view(rule.id) == "vk-powervr-old-swapchain-width" &&
			(profile.version.raw == 0 || profile.version.raw >= 0x00582558u))
		{
			continue;
		}
		if (std::string_view(rule.id) == "vk-qualcomm-pre-adreno8-readback" &&
			(selection.gpu.architecture == MobileGpuArchitecture::Adreno8xx ||
				selection.gpu.architecture == MobileGpuArchitecture::AdrenoX ||
				selection.gpu.architecture == MobileGpuArchitecture::Unknown))
		{
			continue;
		}
		if (std::string_view(rule.id) == "vk-arm-midgard-uniform-indexing" &&
			(!profile.version.legacy_hash ||
				(selection.gpu.model_number != 830 && selection.gpu.model_number != 860 &&
					selection.gpu.model_number != 880)))
		{
			continue;
		}
		if (std::string_view(rule.id) == "vk-arm-jm-r46-r50-extended-dynamic" &&
			context.max_draw_indirect_count > 1)
		{
			continue;
		}
		if (!RuleMatches(rule, selection, context, profile, lowered_hints))
			continue;

		profile.matched_rules |= u64{1} << row;
		if (IsExemptForMaliSX2(rule, context))
		{
			profile.exempted_rules |= u64{1} << row;
			continue;
		}
		profile.bugs |= rule.bugs;
		profile.workarounds |= rule.workarounds;
		profile.matched_rule_count++;
	}

	// Applied last so no rule filter drops it, and outside matched_rule_count, which counts
	// database matches only.
	profile.bugs |= GpuProfileDetector::GetForcedBugs();

	profile.conservative_fallback =
		(selection.runtime_profile == RuntimeGpuProfile::Unknown || profile.driver == MobileGpuDriver::Unknown);
	return profile;
}
} // namespace GpuProfileDetail

namespace
{
u64 s_forced_driver_bugs = 0;
}

void GpuProfileDetector::SetForcedBugs(u64 mask)
{
	s_forced_driver_bugs = mask;
}

u64 GpuProfileDetector::GetForcedBugs()
{
	return s_forced_driver_bugs;
}

u32 GpuProfileDetector::DriverRuleCount()
{
	return static_cast<u32>(GpuProfileDetail::s_driver_rules.size());
}

const char* GpuProfileDetector::DriverRuleId(u32 row)
{
	return (row < GpuProfileDetail::s_driver_rules.size()) ? GpuProfileDetail::s_driver_rules[row].id : nullptr;
}

u32 GpuProfileDetector::ParseDeclaredLoopFixGeneration(std::string_view driver_info)
{
	return GpuProfileDetail::ParseFixGeneration(driver_info);
}

VulkanDeviceRules GpuProfileDetector::ResolveVulkanDeviceRules(const GpuProfileSelection& selection,
	const MobileDriverContext& context, std::string_view device_name)
{
	using namespace GpuProfileDetail;

	const bool mali = (context.vendor_id == GpuVendorID::ARM);
	const bool adreno = (context.vendor_id == GpuVendorID::Qualcomm);
	const bool qualcomm_driver = (context.driver_id == DRIVER_ID_QUALCOMM_PROPRIETARY);
	const bool turnip = (context.driver_id == DRIVER_ID_MESA_TURNIP);
	const bool honeykrisp = (context.driver_id == DRIVER_ID_MESA_HONEYKRISP);
	const bool panvk = (context.driver_id == DRIVER_ID_MESA_PANVK);
	const auto name_has = [device_name](std::string_view part) {
		return device_name.find(part) != std::string_view::npos;
	};

	VulkanDeviceRules rules;
	rules.broken_timestamp_queries = mali && name_has("Mali-G615") &&
	                                 !(GpuProfileDetector::IsMaliSX2Driver(context.driver_info) && context.host_query_reset);
	// Matched on the driverInfo string, not the parsed revision the rule table uses, and without the
	// table's MT6897 exemption. MT6897's r44p1 does not advertise the layout extension, so the two
	// agree on every r44p1 device seen.
	//
	// Imagination's driver: the database row vk-powervr-proprietary declares
	// DisableAttachmentFeedbackLoopLayout, and this is the switch that makes it take effect. Keyed on
	// the driver ID, so Mesa's PowerVR driver is left alone.
	const bool imagination_proprietary =
		(context.vendor_id == GpuVendorID::Imagination) && (context.driver_id == DRIVER_ID_IMAGINATION_PROPRIETARY);
	// V3DV compiles a subpassLoad of the pass's colour attachment to a tile buffer read from Mesa 26.3.0 on, and to a
	// texture read before that. Mesa packs driverVersion as VK_MAKE_VERSION.
	const bool v3dv_tile_read =
		(context.driver_id == DRIVER_ID_MESA_V3DV) && context.driver_version >= ((26u << 22) | (3u << 12));
	rules.avoid_feedback_loop_layout = (mali && context.driver_info.find("r44p1") != std::string_view::npos) ||
	                                   imagination_proprietary || v3dv_tile_read;
	// The Mali crash is in Arm's blob. malisx2 reports Arm's identity but is our own driver, and is
	// trusted with push descriptors once it advertises as many as the backend binds; a build without
	// the extension, or with fewer, keeps the avoid. PanVK isn't the blob, so it keeps push descriptors.
	rules.exempt_malisx2_push_descriptors = mali && GpuProfileDetector::IsMaliSX2Driver(context.driver_info) &&
	                                        context.max_push_descriptors >= VULKAN_PUSH_DESCRIPTORS_REQUIRED;
	rules.avoid_push_descriptors = (mali && !panvk && !rules.exempt_malisx2_push_descriptors) ||
	                               (adreno && !qualcomm_driver && !turnip);
	rules.broken_provoking_vertex = adreno && qualcomm_driver;
	rules.broken_colormask_with_depth =
		adreno && !turnip && (context.device_id < 0x06000000u || context.driver_version < 0x801EA000u);
	rules.broken_mad_deinterlace = mali && name_has("Mali-G57");
	rules.adreno8xx_proprietary =
		adreno && qualcomm_driver && selection.gpu.architecture == MobileGpuArchitecture::Adreno8xx;
	rules.self_read_costs_measured = turnip || honeykrisp;
	rules.barrier_road_measured = honeykrisp;
	// The in-tile read without the extension, on the same drivers the layout avoid names above. Both
	// are needed: the ordering holds for subpassLoad, not for a sampler read of the attachment.
	rules.ordered_input_attachment_read =
		(imagination_proprietary || v3dv_tile_read) && rules.avoid_feedback_loop_layout;
	rules.skip_readback_spin = mali;
	return rules;
}
