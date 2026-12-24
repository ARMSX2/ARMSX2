// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The driver-bug database's identity parsing, pinned against real device strings.
//
// The table matches rules on a PARSED driver version, not on a substring of the driver string. That
// is the whole point -- "before r44p1" and "exactly r44p1" are orderable questions a substring
// search cannot ask -- but it means a rule silently matches nothing when the parse does not produce
// the version the rule is written against. A gate that stops firing puts the affected device back
// on the faulting path with no diagnostic, which is strictly worse than the hand-rolled substring
// test it replaced.
//
// So every driver identity we key a rule on gets pinned here from the exact strings the device
// reports, captured from an emulog rather than reconstructed by hand.

#include "GS/GSUtil.h"
#include "GS/Renderers/Common/GSGPUProfile.h"
#include "GS/Renderers/Common/GSRunsPolicy.h"

#include <gtest/gtest.h>

#include <bitset>
#include <string>

namespace
{
// Anbernic RG 477V -- Mali-G615 MC6, MediaTek MT6897, Arm proprietary blob r44p1. This is the
// device behind the r44p1 self-read rules: the Vulkan copy-path gate that remains, and the GL
// gate that was deliberately lifted (both tests below pin their respective directions).
constexpr const char* kMaliR44p1GlVendor = "ARM";
constexpr const char* kMaliR44p1GlRenderer = "Mali-G615 MC6";
constexpr const char* kMaliR44p1GlVersion = "OpenGL ES 3.2 v1.r44p1-01eac0.030c4a3fb15fe65f485fb565f5e1b688";

// VkPhysicalDeviceDriverProperties reports Arm's revision in the packed Vulkan encoding, so an
// r44p1 blob arrives as major 44, minor 1, patch 0. DRIVER_ID_ARM_PROPRIETARY is 9.
constexpr u32 kArmDriverId = 9;
constexpr u32 kMaliVendorId = 0x13B5u;
constexpr u32 PackVulkanVersion(u32 major, u32 minor, u32 patch)
{
	return (major << 22) | (minor << 12) | patch;
}

GpuProfileSelection ResolveGL(const char* vendor, const char* renderer, const char* version,
	std::string_view platform_hints = std::string_view())
{
	MobileDriverContext context;
	context.api = MobileGpuApi::OpenGL;
	context.driver_name = renderer;
	context.api_version_string = version;
	context.platform_hints = platform_hints;
	return GpuProfileDetector::Resolve("auto", vendor, renderer, context);
}

GpuProfileSelection ResolveMaliVK(const char* device_name, u32 packed_version,
	std::string_view platform_hints = std::string_view(), std::string_view driver_info = std::string_view(),
	bool roaa_color_access = false)
{
	MobileDriverContext context;
	context.api = MobileGpuApi::Vulkan;
	context.vendor_id = kMaliVendorId;
	context.driver_id = kArmDriverId;
	context.driver_version = packed_version;
	context.driver_name = "ARM proprietary";
	context.driver_info = driver_info;
	context.platform_hints = platform_hints;
	context.roaa_color_access = roaa_color_access;
	return GpuProfileDetector::Resolve("auto", std::string_view(), device_name, context);
}

// What the platform actually reports for the SoC, in both spellings the resolver can see it in.
// Android hands over system properties (ro.soc.model / ro.board.platform); a Linux handheld has no
// property service, so the identity comes from the device tree's compatible list. Passing them in
// through MobileDriverContext::platform_hints exercises the same string the real device produces
// without depending on the machine the test runs on.
constexpr const char* kMt6897AndroidHints = "ro.soc.manufacturer=Mediatek | ro.soc.model=MT6897 | "
										   "ro.board.platform=mt6897";
constexpr const char* kMt6897LinuxHints = "anbernic,rg477v mediatek,mt6897";
// Arm's driverInfo for an r44p1 blob: "v1.r<release>p<patch>-<build>.<hash>". Not malisx2's.
constexpr const char* kMaliR44p1DriverInfo = "v1.r44p1-01eac0.abc";
// malisx2's driverInfo: Arm's "v1.r44p1-" revision text, then our own name. The old packs say
// "libmali" where this says "malisx2". Every other field it reports (vendorID, driverID, 44.1.0) is
// Arm's, so the rows written for the r44p1 blob see it.
constexpr const char* kMaliSX2DriverInfo = "v1.r44p1-malisx2.0.2.s0123abcd";
constexpr const char* kMaliSX2OldPackDriverInfo = "v1.r44p1-libmali.0.1.s0123abcd";
// A MediaTek part that is NOT the one we measured: the deny list still applies there.
constexpr const char* kOtherMediaTekHints = "ro.soc.manufacturer=Mediatek | ro.soc.model=MT6985 | "
										   "ro.board.platform=mt6985";

// The RG 477V's own hint string, read off the device over adb on 2026-09-03 and written out in
// full: every ro.* property GSGPUProfile.cpp's BuildHints asks for, in the order it asks for them,
// joined the way AppendHint joins them, with the ones the device leaves empty dropped. The
// constants above are shortened by hand to the part a rule keys on; this one is the whole string
// the app's probe actually hands the resolver, so a property renamed, dropped or reordered on the
// Android side is caught here instead of on the device.
//
// ro.build.fingerprint is deliberately not in it -- BuildHints does not read that property, and a
// hint the resolver never sees would make this pin claim coverage it does not have. Recorded here
// instead, since it is the one string that identifies the exact build the strings came off:
// alps/vext_k6897v1_64/k6897v1_64:14/UP1A.231005.007/V654202605290319:user/test-keys.
//
// Worth seeing in the full string: three properties carry "mt6897" and the board does not.
// ro.product.board is k6897v1_64 -- the part number without the vendor prefix -- so a device that
// reported only its board would not satisfy the rule.
constexpr const char* kRg477vDeviceHints2026_09_03 =
	"ro.soc.manufacturer=Mediatek | ro.soc.model=MT6897 | ro.board.platform=mt6897 | "
	"ro.hardware=mt6897 | ro.product.board=k6897v1_64";
// The same device with one thing changed: a different MediaTek part, spelled through the same five
// properties. Nothing about the GPU or the driver moves, which is the point -- the steering is a
// statement about a measured SoC, and this is the nearest neighbour that was not measured.
constexpr const char* kMt6895BoardHints2026_09_03 =
	"ro.soc.manufacturer=Mediatek | ro.soc.model=MT6895 | ro.board.platform=mt6895 | "
	"ro.hardware=mt6895 | ro.product.board=k6895v1_64";

// The table row with this id, as the bit index MobileDriverProfile::matched_rules uses.
u32 RowOf(const char* id)
{
	for (u32 row = 0; row < GpuProfileDetector::DriverRuleCount(); row++)
	{
		if (std::string_view(GpuProfileDetector::DriverRuleId(row)) == id)
			return row;
	}
	ADD_FAILURE() << "no rule row named " << id;
	return 0;
}

bool DeniesRoaaDestinationRead(const GpuProfileSelection& sel)
{
	return sel.driver.HasBug(DriverBug::BrokenRoaaDestinationRead);
}

bool TakesTheRenderTargetCopyPath(const GpuProfileSelection& sel)
{
	return sel.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback);
}

bool DatabasePrefersVulkan(const GpuProfileSelection& sel)
{
	return sel.driver.UsesWorkaround(DriverWorkaround::PreferVulkanRenderer);
}

// The Auto renderer decision itself, run the way the Android app runs it -- the GL strings the
// device reports, plus the SoC hint the platform would have supplied. Android passes no hints and
// lets the resolver read the system properties; the tests pass them so a device can be pinned from
// a desktop.
bool AutoPrefersVulkan(const char* vendor, const char* renderer, const char* version,
	std::string_view platform_hints = std::string_view())
{
	return GSUtil::AndroidAutoPrefersVulkan(vendor, renderer, version, platform_hints);
}
} // namespace

// The GL string carries the Arm driver revision in its vendor-specific tail ("v1.r44p1-..."), and
// that tail -- not the leading GLES version -- is the ordered driver identity. Reading "3.2" out of
// "OpenGL ES 3.2" would make every Arm GL rule match on the API version instead, so a rule written
// for r44p1 would match nothing while a rule written for "before r44p1" would match every Mali
// device ever made.
TEST(GSGpuDriverProfile, MaliOpenGLVersionComesFromTheArmRevisionNotTheGlesVersion)
{
	const GpuProfileSelection sel = ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion);

	EXPECT_EQ(sel.runtime_profile, RuntimeGpuProfile::Mali);
	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::ArmProprietary);
	EXPECT_TRUE(sel.driver.version.known);
	EXPECT_EQ(sel.driver.version.major, 44);
	EXPECT_EQ(sel.driver.version.minor, 1);
}

// r44p1 on GL keeps the ARM framebuffer-fetch path DELIBERATELY -- the 2.6.6.5 rule that put it
// on the copy path collapsed SotC 30 -> 7 fps on the RG 477V and users downgraded en masse to
// 2.6.6.4, whose gate was inert; the full account sits above the GL rules in the database. This
// test pins the restoration: a rule quietly re-matching this device would re-ship the collapse,
// and (via GSUtil::AndroidAutoPrefersVulkan) silently reroute Auto to Vulkan too.
TEST(GSGpuDriverProfile, MaliR44p1KeepsTheInTileReadOnOpenGL)
{
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(
		ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion)));
}

// On Vulkan the same read is a device loss, not a corruption trade, so the copy path stays. The
// risk this asserts against is a parsed-version rule matching nothing while looking healthy -- no
// log line, no assertion, the device just quietly runs the path that kills it. So assert the
// outcome from the real device's packed version, not merely that the version parsed.
TEST(GSGpuDriverProfile, MaliR44p1TakesTheRenderTargetCopyPathOnVulkan)
{
	EXPECT_TRUE(TakesTheRenderTargetCopyPath(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0))));
}

// The coherent-readback preference (Dolphin's slow-cached-readback story) was measured
// BACKWARDS on r44p1/G615 (2026-08-17, crossing-cost probe: cached wins ~12x per readback,
// explicit invalidate included), so exactly the measured revision drops the workaround and
// every other revision — unknown versions included, which resolve as "old" — keeps it. This
// pins both directions: a rule drifting wide re-ships a 12x readback tax on the one Mali we
// measure; a rule drifting narrow silently changes memory types on hardware nobody measured.
TEST(GSGpuDriverProfile, MaliCoherentReadbackPreferenceIsVersionGatedAroundR44p1)
{
	const auto prefers_coherent = [](const GpuProfileSelection& sel) {
		return sel.driver.UsesWorkaround(DriverWorkaround::PreferCoherentReadback);
	};
	EXPECT_FALSE(prefers_coherent(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0))));
	EXPECT_TRUE(prefers_coherent(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 0, 0))));
	EXPECT_TRUE(prefers_coherent(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(43, 0, 0))));
	EXPECT_TRUE(prefers_coherent(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 2, 0))));
	EXPECT_TRUE(prefers_coherent(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(46, 0, 0))));
}

// The other half of the claim, and the one a too-broad rule breaks silently: the copy path costs
// real performance, so every Arm blob that is NOT r44p1 must keep the in-tile read. r44p0 and r44p2
// bracket the window; r38 and r52 are the neighbouring revisions other rules already key on.
TEST(GSGpuDriverProfile, NeighbouringMaliRevisionsKeepTheInTileRead)
{
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 0, 0))));
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 2, 0))));
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(ResolveMaliVK("Mali-G610", PackVulkanVersion(38, 1, 0))));
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(ResolveMaliVK("Mali-G715", PackVulkanVersion(52, 0, 0))));
}

// Same on the GL side, where the revision is read out of the version string's vendor tail. A
// Mali-G615 on a good blob is the case that must not regress: it is the same chip as the RG 477V.
TEST(GSGpuDriverProfile, OtherMaliOpenGLRevisionsKeepTheInTileRead)
{
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(
		ResolveGL("ARM", "Mali-G615 MC6", "OpenGL ES 3.2 v1.r44p0-01eac0.deadbeefdeadbeefdeadbeefdeadbeef")));
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(
		ResolveGL("ARM", "Mali-G615 MC6", "OpenGL ES 3.2 v1.r45p1-01eac0.deadbeefdeadbeefdeadbeefdeadbeef")));
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(
		ResolveGL("ARM", "Mali-G57 MC2", "OpenGL ES 3.2 v1.r32p1-01eac0.deadbeefdeadbeefdeadbeefdeadbeef")));
}

// The exemption, and the whole point of step 2.2: the RG 477V's SoC is excluded from the r44p1
// crash rule, so at default settings it keeps the in-tile read instead of the render-target copy.
// The rule was written from a Motorola Edge 60 Pro; this device runs the same nominal driver
// revision and does not fault, so the exclusion is per SoC rather than per version. Both spellings
// of the SoC identity are pinned because the two runner paths see different ones.
TEST(GSGpuDriverProfile, Mt6897IsExemptFromTheR44p1SelfReadRule)
{
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(
		ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kMt6897AndroidHints)));
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(
		ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kMt6897LinuxHints)));
}

// The other half, and the one an over-eager exclusion breaks silently: every OTHER r44p1 device
// still takes the copy path. A hint_exclude that matched too much would put the founding device
// back on the read that loses it.
TEST(GSGpuDriverProfile, OtherR44p1DevicesStillTakeTheRenderTargetCopyPath)
{
	EXPECT_TRUE(TakesTheRenderTargetCopyPath(
		ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kOtherMediaTekHints)));
	EXPECT_TRUE(TakesTheRenderTargetCopyPath(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0),
		"ro.product.manufacturer=motorola | ro.product.model=edge 60 pro")));
	EXPECT_TRUE(TakesTheRenderTargetCopyPath(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0))));
}

// The MediaTek ROAA deny list, which used to be an inline vendor test in the Vulkan backend. Same
// scope as before on every part except the measured one.
TEST(GSGpuDriverProfile, MediaTekMaliDeniesTheRoaaDestinationReadExceptOnMt6897)
{
	EXPECT_TRUE(DeniesRoaaDestinationRead(
		ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kOtherMediaTekHints)));
	EXPECT_FALSE(DeniesRoaaDestinationRead(
		ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kMt6897AndroidHints)));
	EXPECT_FALSE(DeniesRoaaDestinationRead(
		ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kMt6897LinuxHints)));
}

// A Mali part on a SoC that is not MediaTek was never on the deny list and must not join it now --
// the inline test this replaced asked IsMediaTekSoC(), and the rule has to be exactly as narrow.
TEST(GSGpuDriverProfile, NonMediaTekMaliKeepsTheRoaaDestinationRead)
{
	EXPECT_FALSE(DeniesRoaaDestinationRead(ResolveMaliVK("Mali-G715", PackVulkanVersion(46, 0, 0),
		"ro.soc.manufacturer=Samsung | ro.board.platform=s5e9925")));
	EXPECT_FALSE(DeniesRoaaDestinationRead(ResolveMaliVK("Mali-G610", PackVulkanVersion(38, 1, 0))));
}

// Mali-G57 is denied on its model number, across SoC vendors, which is what the inline
// deviceName search did. Neighbouring models must not be caught by it.
TEST(GSGpuDriverProfile, MaliG57DeniesTheRoaaDestinationReadOnAnySoC)
{
	EXPECT_TRUE(DeniesRoaaDestinationRead(ResolveMaliVK("Mali-G57 MC2", PackVulkanVersion(32, 1, 0))));
	EXPECT_TRUE(DeniesRoaaDestinationRead(
		ResolveMaliVK("Mali-G57 MC2", PackVulkanVersion(32, 1, 0), kMt6897AndroidHints)));
	EXPECT_FALSE(DeniesRoaaDestinationRead(ResolveMaliVK("Mali-G52 MC2", PackVulkanVersion(32, 1, 0))));
	EXPECT_FALSE(DeniesRoaaDestinationRead(ResolveMaliVK("Mali-G77 MC9", PackVulkanVersion(32, 1, 0))));
}

// Arm's Mali driver before r30 crashes on pipelines that query an image size, so its shaders take
// sizes from uniforms. Vulkan only; GL uses a different compiler.
TEST(GSGpuDriverProfile, MaliBeforeR30TakesTextureSizesFromUniforms)
{
	const GpuProfileSelection r29 = ResolveMaliVK("Mali-G52", PackVulkanVersion(29, 1, 0));
	EXPECT_TRUE(r29.driver.HasBug(DriverBug::BrokenImageQuery));
	EXPECT_TRUE(r29.driver.UsesWorkaround(DriverWorkaround::PassTextureSizeInUniform));

	for (const u32 version : {PackVulkanVersion(30, 0, 0), PackVulkanVersion(32, 1, 0), PackVulkanVersion(44, 1, 0)})
	{
		const GpuProfileSelection later = ResolveMaliVK("Mali-G52", version);
		EXPECT_FALSE(later.driver.HasBug(DriverBug::BrokenImageQuery));
		EXPECT_FALSE(later.driver.UsesWorkaround(DriverWorkaround::PassTextureSizeInUniform));
	}

	EXPECT_FALSE(ResolveGL("ARM", "Mali-G52", "OpenGL ES 3.2 v1.g29p1-12eac0.d6e9c0f8499d70cc285f3f0ca2ede780")
					 .driver.UsesWorkaround(DriverWorkaround::PassTextureSizeInUniform));
}

// The deny list is a Vulkan rule about rasterization-order attachment access. The GL backend's
// fetch comes from GL_ARM_shader_framebuffer_fetch, which is a different mechanism on a different
// code path, and GSUtil::AndroidAutoPrefersVulkan asks the table through the GL path -- so a
// Vulkan-only rule leaking into it would silently reroute Auto for every MediaTek Mali device.
TEST(GSGpuDriverProfile, TheRoaaDenyListDoesNotReachTheOpenGLPath)
{
	MobileDriverContext context;
	context.api = MobileGpuApi::OpenGL;
	context.driver_name = kMaliR44p1GlRenderer;
	context.api_version_string = kMaliR44p1GlVersion;
	context.platform_hints = kOtherMediaTekHints;
	const GpuProfileSelection sel =
		GpuProfileDetector::Resolve("auto", kMaliR44p1GlVendor, kMaliR44p1GlRenderer, context);

	EXPECT_FALSE(DeniesRoaaDestinationRead(sel));
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(sel));
}

// ---------------------------------------------------------------------------------------------
// Turnip's D32S8 EARLY_Z_LATE_Z hang, and the version window that ends it.
//
// The gate this pins used to be `if (is_adreno) stencil_buffer = false;` in
// GSDeviceVK::CheckFeatures -- vendor-wide and driver-unbounded. Round 20260903-0135 turned it
// into a fact (A650 / turnip 26.1.2, 8 of 8 titles lost the device, devcoredump latching
// Z_MODE = A6XX_EARLY_Z_LATE_Z with DEPTH6_32 + SEPARATE_STENCIL) and Mesa a70d2af590d / MR !41858
// ended it in 26.2, so the clause became a driver rule with a version window.
//
// Both edges are load-bearing. Too wide and a fixed driver keeps paying the PrimID DATE road for
// a bug it no longer has; too narrow and an A650 on 26.1.x goes back to hanging the GPU within
// seconds of the first DATE draw, with no diagnostic beyond a kernel hangcheck.
namespace
{
// DRIVER_ID_MESA_TURNIP is 18, DRIVER_ID_QUALCOMM_PROPRIETARY is 8. Turnip reports Mesa's own
// version in driverVersion, so 26.1.2 arrives as major 26, minor 1, patch 2 (raw 0x06801002).
constexpr u32 kTurnipDriverId = 18;
constexpr u32 kQualcommProprietaryDriverId = 8;
constexpr u32 kAdrenoVendorId = 0x5143u;

GpuProfileSelection ResolveAdrenoVK(const char* device_name, u32 driver_id, const char* driver_name,
	u32 packed_version)
{
	MobileDriverContext context;
	context.api = MobileGpuApi::Vulkan;
	context.vendor_id = kAdrenoVendorId;
	context.driver_id = driver_id;
	context.driver_version = packed_version;
	context.driver_name = driver_name;
	return GpuProfileDetector::Resolve("auto", std::string_view(), device_name, context);
}

bool KillsTheStencilBuffer(const GpuProfileSelection& sel)
{
	return sel.driver.UsesWorkaround(DriverWorkaround::DisableStencilBuffer);
}
} // namespace

// The device the round ran on, at the version it ran at. This is the "did the rule stop firing"
// guard: nothing else turns the stencil buffer off on an A650, so a rule that quietly matches
// nothing puts the device straight back on the state that wedges it.
TEST(GSGpuDriverProfile, TurnipBefore26_2KillsTheStencilBufferOnAdreno650)
{
	const GpuProfileSelection sel =
		ResolveAdrenoVK("Adreno (TM) 650", kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2));

	EXPECT_EQ(sel.runtime_profile, RuntimeGpuProfile::Adreno);
	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip);
	EXPECT_TRUE(sel.driver.version.known);
	EXPECT_EQ(sel.driver.version.major, 26);
	EXPECT_EQ(sel.driver.version.minor, 1);
	EXPECT_TRUE(sel.driver.HasBug(DriverBug::BrokenDepthStencilDiscard));
	EXPECT_TRUE(KillsTheStencilBuffer(sel));
}

// The upper edge. 26.2.0 is the first release carrying a70d2af590d, so it is the first release
// that gets its stencil buffer -- and with it the one-quad stencil DATE road -- back.
TEST(GSGpuDriverProfile, TurnipFrom26_2KeepsTheStencilBuffer)
{
	EXPECT_FALSE(KillsTheStencilBuffer(
		ResolveAdrenoVK("Adreno (TM) 650", kTurnipDriverId, "turnip", PackVulkanVersion(26, 2, 0))));
	EXPECT_FALSE(KillsTheStencilBuffer(
		ResolveAdrenoVK("Adreno (TM) 650", kTurnipDriverId, "turnip", PackVulkanVersion(26, 3, 0))));
	EXPECT_FALSE(KillsTheStencilBuffer(
		ResolveAdrenoVK("Adreno (TM) 750", kTurnipDriverId, "turnip", PackVulkanVersion(27, 0, 0))));
}

// Older turnip is inside the window too, and a turnip that reports no usable version resolves as
// "old" (match_unknown_version), because the failure mode on the wrong side of that guess is a
// GPU hang rather than a slower DATE path.
TEST(GSGpuDriverProfile, OlderAndUnversionedTurnipStayInsideTheWindow)
{
	EXPECT_TRUE(KillsTheStencilBuffer(
		ResolveAdrenoVK("Adreno (TM) 650", kTurnipDriverId, "turnip", PackVulkanVersion(25, 3, 6))));
	EXPECT_TRUE(KillsTheStencilBuffer(
		ResolveAdrenoVK("Adreno (TM) 650", kTurnipDriverId, "turnip", 0)));
}

// The narrowing this rule makes, stated so it cannot happen by accident. The founding commit
// (05998bc5c4) left the kill on the Adreno vendor ID and said why in its own notes: turnip was the
// only Adreno driver we shipped against. The blob was never tested for this hang, the decoded
// evidence is entirely turnip's, and an untested driver does not inherit another driver's bug --
// so the proprietary stack keeps its stencil buffer. If a blob device ever reproduces the hang it
// gets its own rule with its own evidence, not a widened version of this one.
TEST(GSGpuDriverProfile, ProprietaryQualcommKeepsItsStencilBuffer)
{
	const GpuProfileSelection sel = ResolveAdrenoVK(
		"Adreno (TM) 650", kQualcommProprietaryDriverId, "Qualcomm", 0x801EA000u);

	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::QualcommProprietary);
	EXPECT_FALSE(KillsTheStencilBuffer(sel));
}

// ---------------------------------------------------------------------------------------------
// The stream rings' memory preference, which is the other half of GSStreamRingMemoryPolicy: the
// policy asks the database whether the write-combined road is worth leaving here, and this rule is
// the answer for the one part where that was measured.

namespace
{
	bool PrefersCachedStreamRings(const GpuProfileSelection& sel)
	{
		return sel.driver.UsesWorkaround(DriverWorkaround::PreferCachedStreamRingMemory);
	}
} // namespace

// The MQ65's A610 on Turnip: the part the round measured, and the only part that claims this.
TEST(GSGpuDriverProfile, TurnipOnAdreno610PrefersCachedStreamRingMemory)
{
	const GpuProfileSelection sel =
		ResolveAdrenoVK("Adreno (TM) 610", kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2));

	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip);
	EXPECT_TRUE(PrefersCachedStreamRings(sel));
}

// Every other Adreno on the same driver does not, and the A650 is the interesting one: it HAS a
// cached coherent type, the policy used to take that road on the strength of the table alone, and
// the keyless confirmation round then measured it losing legosw +6.16% and ac5 +5.54% on that
// part. So it claims nothing here and stays write-combined. The low tiers next to the 610 -- 605,
// 608, 612, 618, 619, 620 -- are unmeasured, and "no cached coherent type" is precisely the
// argument that failed on Mali, so they are candidates to measure rather than devices to
// include.
TEST(GSGpuDriverProfile, OtherAdrenoPartsMakeNoStreamRingMemoryClaim)
{
	for (const char* device : {"Adreno (TM) 608", "Adreno (TM) 619", "Adreno (TM) 650", "Adreno (TM) 750"})
	{
		const GpuProfileSelection sel =
			ResolveAdrenoVK(device, kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2));
		EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip);
		EXPECT_FALSE(PrefersCachedStreamRings(sel)) << device;
	}
}

// The blob on the same silicon does not inherit it: nobody has read its memory table, and its
// cache maintenance is not turnip's.
TEST(GSGpuDriverProfile, ProprietaryQualcommMakesNoStreamRingMemoryClaim)
{
	const GpuProfileSelection sel =
		ResolveAdrenoVK("Adreno (TM) 610", kQualcommProprietaryDriverId, "Qualcomm", 0x801EA000u);

	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::QualcommProprietary);
	EXPECT_FALSE(PrefersCachedStreamRings(sel));
}

// The RG 477V, which is why the rule is one part wide. Its Mali-G615 has no cached coherent type
// either -- the same shape as the A610 -- and taking its cached non-coherent type made every title
// in the suite slower, +2.6% to +12.4%, scaling with the flush count. A rule keyed on "no cached
// coherent type" would have shipped that regression.
TEST(GSGpuDriverProfile, MaliMakesNoStreamRingMemoryClaim)
{
	EXPECT_FALSE(PrefersCachedStreamRings(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0))));
	EXPECT_FALSE(PrefersCachedStreamRings(ResolveMaliVK("Mali-G610", PackVulkanVersion(38, 1, 0))));
}

// ---------------------------------------------------------------------------------------------
// Turnip ignoring the blend constant, and why the rule has no version bound at either end.
//
// A CONST_COLOR / INV_CONST_COLOR blend factor is applied as if the constant were zero on some
// draws, so the term it scales survives at full strength. Katamari Damacy's ball is the visible
// case. The reach is what these tests pin: two Adreno generations, every Mesa we have, and the
// proprietary blob on the same silicon correct.

namespace
{
bool IgnoresTheBlendConstant(const GpuProfileSelection& sel)
{
	return sel.driver.HasBug(DriverBug::BrokenBlendConstant);
}
} // namespace

// The three parts it was reproduced on. The a740 on 26.3.0-devel is the one that fixes the top of
// the window open: it is the newest Turnip anybody here can run, and it is still wrong.
TEST(GSGpuDriverProfile, TurnipIgnoresTheBlendConstantOnEveryAdrenoAndEveryMesa)
{
	EXPECT_TRUE(IgnoresTheBlendConstant(
		ResolveAdrenoVK("Adreno (TM) 650", kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2))));
	EXPECT_TRUE(IgnoresTheBlendConstant(
		ResolveAdrenoVK("Adreno (TM) 610", kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2))));
	EXPECT_TRUE(IgnoresTheBlendConstant(
		ResolveAdrenoVK("Adreno (TM) 740", kTurnipDriverId, "turnip", PackVulkanVersion(26, 2, 99))));

	// And parts and versions nobody has run, in both directions. A source check of the 259 Turnip
	// commits between 26.1.2 and main found no blend-constant fix and no change to either the factor
	// mapping or the constant emission, so there is nothing that would justify an upper bound; an
	// older Mesa has no claim to being better either.
	EXPECT_TRUE(IgnoresTheBlendConstant(
		ResolveAdrenoVK("Adreno (TM) 750", kTurnipDriverId, "turnip", PackVulkanVersion(27, 0, 0))));
	EXPECT_TRUE(IgnoresTheBlendConstant(
		ResolveAdrenoVK("Adreno (TM) 630", kTurnipDriverId, "turnip", PackVulkanVersion(24, 0, 0))));
}

// The Qualcomm blob renders Katamari correctly on the same Adreno 740, which is what makes this the
// driver's rather than the hardware's. So it claims nothing here, and neither does a GPU on another
// vendor's stack.
TEST(GSGpuDriverProfile, NobodyElseIgnoresTheBlendConstant)
{
	EXPECT_FALSE(IgnoresTheBlendConstant(
		ResolveAdrenoVK("Adreno (TM) 740", kQualcommProprietaryDriverId, "Qualcomm", 0x801EA000u)));
	EXPECT_FALSE(IgnoresTheBlendConstant(
		ResolveAdrenoVK("Adreno (TM) 650", kQualcommProprietaryDriverId, "Qualcomm", 0x801EA000u)));
	EXPECT_FALSE(IgnoresTheBlendConstant(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0))));
	EXPECT_FALSE(IgnoresTheBlendConstant(ResolveMaliVK("Mali-G610", PackVulkanVersion(38, 1, 0))));
}

// ---------------------------------------------------------------------------------------------
// Turnip's derivatives beside other draws in one host draw: the run machine keeps one sampling call a run there, and
// only there. Measured wrong on Turnip with an Adreno 613; malisx2 (G57, G615) and the M2 were exact with mixed runs.

TEST(GSGpuDriverProfile, OnlyTurnipKeepsOneSamplingCallPerRun)
{
	const auto mixed_wrong = [](const GpuProfileSelection& sel) { return sel.driver.HasBug(DriverBug::BrokenMixedSamplingDerivatives); };
	EXPECT_TRUE(mixed_wrong(ResolveAdrenoVK("Adreno (TM) 613", kTurnipDriverId, "turnip", PackVulkanVersion(27, 0, 0))));
	EXPECT_TRUE(mixed_wrong(ResolveAdrenoVK("Adreno (TM) 650", kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2))));
	EXPECT_TRUE(mixed_wrong(ResolveAdrenoVK("Adreno (TM) 740", kTurnipDriverId, "turnip", PackVulkanVersion(26, 2, 99))));
	EXPECT_FALSE(mixed_wrong(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0))));
	EXPECT_FALSE(mixed_wrong(ResolveMaliVK("Mali-G57 MC2", PackVulkanVersion(44, 1, 0))));
	EXPECT_FALSE(mixed_wrong(
		ResolveAdrenoVK("Adreno (TM) 740", kQualcommProprietaryDriverId, "Qualcomm", 0x801EA000u)));
}

// ---------------------------------------------------------------------------------------------
// The Adreno 650 under Turnip stalls when a run draw samples many textures through the filtered sampler; there the run
// program fetches single-level textures. The 613 and the 722 under Turnip did not stall, so they keep the sampler. The
// other Adreno 6xx parts under Turnip fetch too: their GPU-loss rate rose with the run draws, and they run the 650's
// driver paths. Every other driver keeps the sampler.

TEST(GSGpuDriverProfile, TurnipOnAdreno6xxExceptThe613FetchesInRuns)
{
	const auto fetches = [](const GpuProfileSelection& sel) { return sel.driver.HasBug(DriverBug::StallsOnFilteredRunSampling); };
	const auto turnip = [](const char* name, u32 major = 26, u32 minor = 1, u32 patch = 2) {
		return ResolveAdrenoVK(name, kTurnipDriverId, "turnip", PackVulkanVersion(major, minor, patch));
	};

	// The measured part, then every other 6xx model the tables name. 612 and 615 sit either side of the 613, 695 is
	// the top of the table.
	EXPECT_TRUE(fetches(turnip("Adreno (TM) 650")));
	EXPECT_TRUE(fetches(turnip("Turnip Adreno (TM) 650", 26, 3, 0)));
	for (const char* name : {"Adreno (TM) 605", "Adreno (TM) 610", "Adreno (TM) 612", "Adreno (TM) 615", "Adreno (TM) 616",
			 "Adreno (TM) 618", "Adreno (TM) 619", "Adreno (TM) 620", "Adreno (TM) 630", "Adreno (TM) 640",
			 "Adreno (TM) 642", "Adreno (TM) 643", "Adreno (TM) 644", "Adreno (TM) 660", "Adreno (TM) 675",
			 "Adreno (TM) 680", "Adreno (TM) 685", "Adreno (TM) 690", "Adreno (TM) 695"})
	{
		EXPECT_TRUE(fetches(turnip(name))) << name;
	}

	// The 613 ran clean, and the 7xx and 8xx parts are not 6xx.
	for (const char* name : {"Adreno (TM) 613", "Adreno (TM) 702", "Adreno (TM) 722", "Adreno (TM) 740", "Adreno (TM) 750",
			 "Adreno (TM) 830"})
	{
		EXPECT_FALSE(fetches(turnip(name, 26, 2, 99))) << name;
	}

	// The stock Qualcomm driver and the Mali drivers keep the sampler.
	for (const char* name : {"Adreno (TM) 610", "Adreno (TM) 640", "Adreno (TM) 650", "Adreno (TM) 660"})
	{
		EXPECT_FALSE(fetches(ResolveAdrenoVK(name, kQualcommProprietaryDriverId, "Qualcomm", 0x801EA000u))) << name;
	}
	EXPECT_FALSE(fetches(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0))));
	EXPECT_FALSE(fetches(ResolveMaliVK("Mali-G57 MC2", PackVulkanVersion(44, 1, 0))));
}

// ---------------------------------------------------------------------------------------------
// On Qualcomm's driver the draws after a run draw sample the wrong texture where their textures are pushed, so the
// run program is off there. Measured on 512.800.73 (Adreno 722); the reports span Adreno 610 to 840 and 512.615 to
// 512.842, so the rule takes every version and part. Turnip on the same Duo draws the same command stream right and
// keeps the run program, as does every other driver.

TEST(GSGpuDriverProfile, OnlyQualcommsDriverDrawsWithoutTheRunProgram)
{
	const auto runs = [](const GpuProfileSelection& sel) { return GSRunsPolicy::DriverDrawsRuns(sel.driver); };
	// The Duo's stock driver as its emulog reports it (raw 0x80320049), and both ends of the reports' range.
	EXPECT_FALSE(runs(ResolveAdrenoVK("Adreno (TM) 722", kQualcommProprietaryDriverId, "Qualcomm", 0x80320049u)));
	EXPECT_FALSE(runs(ResolveAdrenoVK("Adreno (TM) 610", kQualcommProprietaryDriverId, "Qualcomm",
		PackVulkanVersion(512, 615, 0))));
	EXPECT_FALSE(runs(ResolveAdrenoVK("Adreno (TM) 840", kQualcommProprietaryDriverId, "Qualcomm",
		PackVulkanVersion(512, 842, 0))));
	EXPECT_FALSE(runs(ResolveAdrenoVK("Adreno (TM) 650", kQualcommProprietaryDriverId, "Qualcomm", 0x801EA000u)));

	// Turnip as our packs report it (26.99.99), on the same 722 and the other Adreno parts.
	EXPECT_TRUE(runs(ResolveAdrenoVK("Turnip Adreno (TM) 722", kTurnipDriverId, "turnip", PackVulkanVersion(26, 99, 99))));
	EXPECT_TRUE(runs(ResolveAdrenoVK("Adreno (TM) 650", kTurnipDriverId, "turnip", PackVulkanVersion(26, 99, 99))));
	EXPECT_TRUE(runs(ResolveAdrenoVK("Adreno (TM) 613", kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2))));
	EXPECT_TRUE(runs(ResolveAdrenoVK("Adreno (TM) 740", kTurnipDriverId, "turnip", PackVulkanVersion(27, 0, 0))));
	EXPECT_TRUE(runs(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kMt6897AndroidHints, kMaliSX2DriverInfo)));
	EXPECT_TRUE(runs(ResolveMaliVK("Mali-G57 MC2", PackVulkanVersion(44, 1, 0))));
	EXPECT_TRUE(runs(ResolveMaliVK("Mali-G610", PackVulkanVersion(38, 1, 0))));
}

// ---------------------------------------------------------------------------------------------
// The Auto renderer on the MT6897, and the rule that steers it.
//
// Auto sent this device to OpenGL for as long as it has existed, and correctly so: its GL driver
// runs GL_ARM_shader_framebuffer_fetch, and the Vulkan side was denied the in-tile destination
// read by two rules above, which left every source-alpha blend copying the render target. Both
// denies now exempt this SoC, so the Vulkan road reads the destination in tile memory and a full
// 22-dump device round came out 21 of 22 titles under budget at p95 (geometric mean frame time
// 6.17 ms against 7.93 before). That makes Vulkan the better default here, and the two facts are
// one decision -- so the steering rule keys on the SAME SoC hint as the exemptions do.
//
// The failure this pins is drift between them: an exemption narrowed or a hint respelled on one
// side and not the other leaves the device on the renderer whose fast path it no longer has, and
// nothing in a log or a frame says so.

// The rule is a preference, not a defect: no bug bit, no copy path, and it is declared on the
// OPENGL side because the Auto decision is made from GL strings before any Vulkan device exists.
TEST(GSGpuDriverProfile, Mt6897CarriesTheVulkanPreferenceOnTheOpenGLPath)
{
	const GpuProfileSelection android =
		ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion, kMt6897AndroidHints);
	const GpuProfileSelection linux_dt =
		ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion, kMt6897LinuxHints);

	EXPECT_TRUE(DatabasePrefersVulkan(android));
	EXPECT_TRUE(DatabasePrefersVulkan(linux_dt));
	// The GL road it leaves behind is untouched: no bug claimed, no render-target copy imposed.
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(android));
	EXPECT_FALSE(DeniesRoaaDestinationRead(android));
}

// The exclusion half. A hint_require that matched too loosely would move every MediaTek Mali
// device -- or every Mali device -- to a renderer none of them was measured on.
TEST(GSGpuDriverProfile, OtherMaliPartsCarryNoVulkanPreference)
{
	EXPECT_FALSE(DatabasePrefersVulkan(
		ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion, kOtherMediaTekHints)));
	EXPECT_FALSE(DatabasePrefersVulkan(
		ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion)));
	// The rule is keyed on the vendor as well as the SoC, and both keys carry weight: a part that
	// is not Mali does not inherit the preference even standing on the measured chipset.
	EXPECT_FALSE(DatabasePrefersVulkan(
		ResolveGL("Qualcomm", "Adreno (TM) 650", "OpenGL ES 3.2 V@0676.0", kMt6897AndroidHints)));
}

// And the Vulkan path never sees it: the rule answers a question only the GL-side resolution is
// ever asked, and a copy of it on the Vulkan side would be a second place for the two to disagree.
TEST(GSGpuDriverProfile, TheVulkanPreferenceDoesNotReachTheVulkanPath)
{
	EXPECT_FALSE(DatabasePrefersVulkan(
		ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kMt6897AndroidHints)));
}

// The decision as the app makes it, end to end. Both SoC spellings resolve Auto to Vulkan.
TEST(GSGpuDriverProfile, AutoResolvesToVulkanOnMt6897)
{
	EXPECT_TRUE(AutoPrefersVulkan(
		kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion, kMt6897AndroidHints));
	EXPECT_TRUE(AutoPrefersVulkan(
		kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion, kMt6897LinuxHints));
}

// A Mali that malisx2 does not drive keeps OpenGL: the arch 6 Bifrost parts (G71, G72), Midgard, and the
// G620 and G625, each the name of two chips. The GL fetch path is the fast one there, and none of these were
// measured on Vulkan.
TEST(GSGpuDriverProfile, AutoStaysOnOpenGLForTheMaliPartsMalisx2DoesNotDrive)
{
	for (const char* renderer : {"Mali-G71 MP20", "Mali-G71 MP2", "Mali-G72 MP12", "Mali-G72 MP3", "Mali-G620", "Mali-G620 MC4", "Mali-G625", "Mali-G625 MC2",
			 "Mali-T880 MP12"})
	{
		EXPECT_FALSE(AutoPrefersVulkan(kMaliR44p1GlVendor, renderer, kMaliR44p1GlVersion)) << renderer;
		EXPECT_STREQ(GSUtil::AndroidAutoRendererReason(), "no rule steers this device to Vulkan") << renderer;
		// A MediaTek SoC that was not measured makes no difference to a part the architecture rule
		// does not cover.
		EXPECT_FALSE(AutoPrefersVulkan(kMaliR44p1GlVendor, renderer, kMaliR44p1GlVersion, kOtherMediaTekHints))
			<< renderer;
	}
}

// Auto runs Vulkan on Mali Valhall v9 (G57, G68, G77, G78), v10 (G310, G510, G610, G710) and v11
// (G615, G715, Immortalis included), whatever the GL driver revision and with no SoC hint to go on. The answer comes from
// the GL strings alone, so it cannot depend on which Vulkan driver is installed -- Arm's or our
// malisx2 pack -- because no Vulkan device exists when Auto is decided.
TEST(GSGpuDriverProfile, AutoResolvesToVulkanOnMaliValhallV9V10AndV11)
{
	struct Case
	{
		const char* renderer;
		const char* expected_reason;
	};
	const Case cases[] = {
		{"Mali-G57 MC2", "Auto runs Vulkan on the Mali-G57 MC2, which malisx2 drives"},
		{"Mali-G68 MC4", "Auto runs Vulkan on the Mali-G68 MC4, which malisx2 drives"},
		{"Mali-G77 MC9", "Auto runs Vulkan on the Mali-G77 MC9, which malisx2 drives"},
		{"Mali-G78 MC14", "Auto runs Vulkan on the Mali-G78 MC14, which malisx2 drives"},
		{"Mali-G310 MC2", "Auto runs Vulkan on the Mali-G310 MC2, which malisx2 drives"},
		{"Mali-G510 MC4", "Auto runs Vulkan on the Mali-G510 MC4, which malisx2 drives"},
		{"Mali-G610 MC6", "Auto runs Vulkan on the Mali-G610 MC6, which malisx2 drives"},
		{"Mali-G710 MC10", "Auto runs Vulkan on the Mali-G710 MC10, which malisx2 drives"},
		{"Mali-G615 MC2", "Auto runs Vulkan on the Mali-G615 MC2, which malisx2 drives"},
		{"Mali-G715 MC7", "Auto runs Vulkan on the Mali-G715 MC7, which malisx2 drives"},
		{"Mali-G715-Immortalis MC11", "Auto runs Vulkan on the Immortalis-G715 MC11, which malisx2 drives"},
	};
	// Four Arm GL revisions, old to new. Arm's revision is not a term of this rule.
	for (const char* version :
		{"OpenGL ES 3.2 v1.r32p1-01eac0.deadbeefdeadbeefdeadbeefdeadbeef", kMaliR44p1GlVersion,
			"OpenGL ES 3.2 v1.r46p0-01eac0.deadbeefdeadbeefdeadbeefdeadbeef",
			"OpenGL ES 3.2 v1.r52p0-01eac0.deadbeefdeadbeefdeadbeefdeadbeef"})
	{
		for (const Case& c : cases)
		{
			EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, c.renderer, version)) << c.renderer << " " << version;
			EXPECT_STREQ(GSUtil::AndroidAutoRendererReason(), c.expected_reason) << c.renderer;
			// An SoC the database has no opinion on does not change it either.
			EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, c.renderer, version, kOtherMediaTekHints))
				<< c.renderer << " " << version;
		}
	}
}

// Every Valhall name, and every arch 12 and 13 name, a user can meet, in the two places it comes from: Arm's stock GL_RENDERER (MC<n>, or MP<n> on some phones) and the bare and MC<n> names
// our malisx2 Vulkan driver reports. Auto keys on the GL string alone, but each name is pinned so that none of them
// parses as the wrong architecture.
TEST(GSGpuDriverProfile, AutoResolvesToVulkanForEveryKnownName)
{
	for (const char* renderer : {"Mali-G57", "Mali-G57 MC2", "Mali-G57 MC4", "Mali-G57 MC6", "Mali-G68",
			 "Mali-G68 MC4", "Mali-G77 MC7", "Mali-G77 MC9", "Mali-G78", "Mali-G78 MC14", "Mali-G78 MP14",
			 "Mali-G78AE", "Mali-G78AE MC10", "Mali-G310", "Mali-G510 MC2", "Mali-G610", "Mali-G610 MC4",
			 "Mali-G710", "Mali-G710 MP7",
			 "Mali-G615", "Mali-G615 MC6", "Mali-G715", "Mali-G715 MC7", "Mali-G715-Immortalis MC11",
			 "Mali-G720", "Mali-G720 MC7", "Mali-G720-Immortalis MC12", "Immortalis-G720 MC12",
			 "Mali-G725", "Mali-G725 MC6", "Mali-G925-Immortalis MC12", "Immortalis-G925 MC11"})
	{
		EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, renderer, kMaliR44p1GlVersion)) << renderer;
		EXPECT_NE(std::string(GSUtil::AndroidAutoRendererReason()).find("which malisx2 drives"), std::string::npos)
			<< renderer << ": " << GSUtil::AndroidAutoRendererReason();
	}
}

// Parts whose names sit one digit away from a part Auto runs on Vulkan. Each pair is decided by the
// whole model number, so a prefix match (G71 inside G715, G31 inside G310, G51 inside G510, G72
// inside G720) or a near miss (G720 against G710) would send one of them the wrong way.
TEST(GSGpuDriverProfile, AutoDecidesByTheWholeMaliModelNumber)
{
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G610 MC6", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G615 MC6", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G710 MC10", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G715 MC10", kMaliR44p1GlVersion));
	EXPECT_FALSE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G71 MP8", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G720 MC7", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G725 MC7", kMaliR44p1GlVersion));
	EXPECT_FALSE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G625 MC2", kMaliR44p1GlVersion));
	// Midgard parts with the number of a part that malisx2 drives.
	EXPECT_FALSE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-T620", kMaliR44p1GlVersion));
	EXPECT_FALSE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-T720", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G31 MP2", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G310 MC2", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G51 MP4", kMaliR44p1GlVersion));
	EXPECT_FALSE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G72 MP12", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G76 MC4", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G52 MC2", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G57 MC2", kMaliR44p1GlVersion));
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Mali-G510 MC4", kMaliR44p1GlVersion));
	// The Immortalis name written with the brand first, as a tool that rebuilds the name would.
	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, "Immortalis-G715 MC11", kMaliR44p1GlVersion));
}

// Nothing outside Mali moves. Adreno keeps its own reason (a model number that happens to match a
// Mali one must not change who answered), and a GPU that is not identified at all stays on OpenGL.
TEST(GSGpuDriverProfile, TheMaliArchitectureRuleLeavesOtherVendorsAlone)
{
	EXPECT_TRUE(AutoPrefersVulkan("Qualcomm", "Adreno (TM) 615", "OpenGL ES 3.2 V@0676.0"));
	EXPECT_NE(std::string(GSUtil::AndroidAutoRendererReason()).find("Adreno"), std::string::npos);

	EXPECT_FALSE(AutoPrefersVulkan("Imagination Technologies", "PowerVR Rogue GE8320", "OpenGL ES 3.2 build 1.9@4850625"));
	EXPECT_STREQ(GSUtil::AndroidAutoRendererReason(), "no rule steers this device to Vulkan");
	EXPECT_FALSE(AutoPrefersVulkan("Samsung Electronics", "Samsung Xclipse 920", "OpenGL ES 3.2"));
	EXPECT_FALSE(AutoPrefersVulkan("", "", ""));
	EXPECT_STREQ(GSUtil::AndroidAutoRendererReason(), "no rule steers this device to Vulkan");
}

// The Bifrost parts of arch 7 run Vulkan under Auto, the owner's choice of 2026-11-12, in every
// form their names take: Arm's GL_RENDERER (bare, MC<n>, MP<n>) and Mesa's name for the G52 of arch
// minor 4 ("G52 r1"). The arch 6 parts (G71, G72) do not.
TEST(GSGpuDriverProfile, AutoResolvesToVulkanOnTheBifrostArch7Parts)
{
	for (const char* renderer : {"Mali-G31", "Mali-G31 MP2", "Mali-G51", "Mali-G51 MP4", "Mali-G52", "Mali-G52 MC2",
			 "Mali-G52 MC3", "Mali-G52 MP2", "Mali-G52 r1", "Mali-G76", "Mali-G76 MC4", "Mali-G76 MP10"})
	{
		EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, renderer, kMaliR44p1GlVersion)) << renderer;
		EXPECT_NE(std::string(GSUtil::AndroidAutoRendererReason()).find("which malisx2 drives"),
			std::string::npos)
			<< renderer << ": " << GSUtil::AndroidAutoRendererReason();
	}
}

// The list on its own, against the numbers beside it.
TEST(GSGpuDriverProfile, TheModelsThatMalisx2Drives)
{
	for (u16 model : {31, 51, 52, 57, 68, 76, 77, 78, 310, 510, 610, 615, 710, 715, 720, 725, 925})
		EXPECT_TRUE(GSUtil::IsMalisx2Model(model)) << model;
	for (u16 model : {0, 1, 71, 72, 620, 625})
		EXPECT_FALSE(GSUtil::IsMalisx2Model(model)) << model;
}

// Adreno was steered to Vulkan long before any of this and must still be, for its own reason. The
// risk is ordering: a new term added ahead of the vendor test that answered first would change
// which reason the log reports for a device whose answer did not change.
TEST(GSGpuDriverProfile, AutoStillResolvesToVulkanOnAdrenoForItsOwnReason)
{
	EXPECT_TRUE(AutoPrefersVulkan("Qualcomm", "Adreno (TM) 650", "OpenGL ES 3.2 V@0676.0"));
	EXPECT_NE(std::string(GSUtil::AndroidAutoRendererReason()).find("Adreno"), std::string::npos);

	EXPECT_TRUE(AutoPrefersVulkan(
		kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion, kMt6897AndroidHints));
	EXPECT_NE(std::string(GSUtil::AndroidAutoRendererReason()).find("SoC"), std::string::npos);
}

// ---------------------------------------------------------------------------------------------
// The RG 477V as it actually reports itself, 2026-09-03.
//
// The six cases above were written from an emulog and pin the rule's logic. These two pin the
// device: the GL strings dumpsys SurfaceFlinger prints and the whole ro.* hint string the app's
// JNI probe builds, both verbatim, fed through the same two entry points the app uses. The
// hand-shortened constants and the real ones agree today; if a property is renamed on the Android
// side, or BuildHints stops asking for one, only this pair notices.
//
// The end-to-end launch on the device was not run to confirm this. The debug applicationId equals
// the shipping one, so installing a test build replaces the user's install, and a side-by-side
// package would need the BIOS and a game copied into its own private storage before it could get
// as far as a renderer decision.

// GL vendor "ARM", renderer "Mali-G615 MC6", version "...v1.r44p1-01eac0.030c4a3fb15fe65f485fb565f5e1b688",
// with the device's five non-empty SoC properties: the preference rule matches, and Auto says
// Vulkan for the database's reason rather than for one of the other two.
TEST(GSGpuDriverProfile, Rg477vAdbStrings20260903ResolveAutoToVulkan)
{
	const GpuProfileSelection with_soc = ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer,
		kMaliR44p1GlVersion, kRg477vDeviceHints2026_09_03);
	const GpuProfileSelection without_soc =
		ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion);

	EXPECT_EQ(with_soc.runtime_profile, RuntimeGpuProfile::Mali);
	EXPECT_TRUE(with_soc.is_mediatek_soc);

	// gl-mt6897-prefer-vulkan is the only rule in the table that declares PreferVulkanRenderer, so
	// the bit names the rule. The count says it is an ADDITIONAL match rather than a rule that
	// changed what it claims -- no GL rule excludes this SoC, so the same strings without the hint
	// match everything this one does bar the new rule.
	EXPECT_TRUE(DatabasePrefersVulkan(with_soc));
	EXPECT_EQ(with_soc.driver.matched_rule_count, without_soc.driver.matched_rule_count + 1);

	// It stays a preference: no defect claimed against the GL driver it steers away from.
	EXPECT_FALSE(TakesTheRenderTargetCopyPath(with_soc));
	EXPECT_FALSE(DeniesRoaaDestinationRead(with_soc));

	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion,
		kRg477vDeviceHints2026_09_03));
	// Which of the three terms answered matters as much as the answer: this device is not an
	// Adreno, and its GL driver reads the render target in tile memory perfectly well.
	EXPECT_STREQ(GSUtil::AndroidAutoRendererReason(), "the driver database prefers Vulkan on this SoC");
}

// The same strings with the SoC changed to a part nobody measured. The database's SoC-keyed
// preference does not travel with the SoC, so the database rule stays off and the match count stays
// level. Auto still says Vulkan, because malisx2 drives the G615;
// the reason says so, instead of crediting the database.
TEST(GSGpuDriverProfile, Rg477vAdbStrings20260903OnAnMt6895BoardResolvesToVulkanForMalisx2)
{
	const GpuProfileSelection other_soc = ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer,
		kMaliR44p1GlVersion, kMt6895BoardHints2026_09_03);
	const GpuProfileSelection without_soc =
		ResolveGL(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion);

	EXPECT_EQ(other_soc.runtime_profile, RuntimeGpuProfile::Mali);
	EXPECT_TRUE(other_soc.is_mediatek_soc);

	EXPECT_FALSE(DatabasePrefersVulkan(other_soc));
	EXPECT_EQ(other_soc.driver.matched_rule_count, without_soc.driver.matched_rule_count);

	EXPECT_TRUE(AutoPrefersVulkan(kMaliR44p1GlVendor, kMaliR44p1GlRenderer, kMaliR44p1GlVersion,
		kMt6895BoardHints2026_09_03));
	EXPECT_STREQ(GSUtil::AndroidAutoRendererReason(), "Auto runs Vulkan on the Mali-G615 MC6, which malisx2 drives");
}

// The forced-bug override, which is how a test harness reaches a workaround road on a machine
// whose driver does not have the defect. It replaces a settings key, so what has to hold is that
// it is invisible until set, that it survives the rule loop (a bug nothing in the database grants
// on this device still arrives set), and that it does not pretend to be a database match.
TEST(GSGpuDriverProfile, ForcedBugsRideOnTopOfTheDatabaseAndAreNotCountedAsRules)
{
	// Qualcomm's own blob, not Turnip: the only rule granting BrokenBlendConstant keys on
	// MesaTurnip, so on this device the bit can only have come from the override.
	const auto resolve = [] {
		return ResolveAdrenoVK(
			"Adreno (TM) 650", kQualcommProprietaryDriverId, "Qualcomm", PackVulkanVersion(512, 615, 0));
	};

	const GpuProfileSelection clean = resolve();
	EXPECT_EQ(GpuProfileDetector::GetForcedBugs(), 0u);
	EXPECT_FALSE(clean.driver.HasBug(DriverBug::BrokenBlendConstant));

	GpuProfileDetector::SetForcedBugs(GpuProfileDetector::BugMask(DriverBug::BrokenBlendConstant));
	const GpuProfileSelection forced = resolve();
	EXPECT_TRUE(forced.driver.HasBug(DriverBug::BrokenBlendConstant));
	// Everything the database did say is untouched, and the forced bit is not a match.
	EXPECT_EQ(forced.driver.matched_rule_count, clean.driver.matched_rule_count);
	EXPECT_EQ(forced.driver.workarounds, clean.driver.workarounds);
	EXPECT_EQ(forced.driver.bugs, clean.driver.bugs | GpuProfileDetector::BugMask(DriverBug::BrokenBlendConstant));

	GpuProfileDetector::SetForcedBugs(0);
	EXPECT_FALSE(resolve().driver.HasBug(DriverBug::BrokenBlendConstant));
}

// ---------------------------------------------------------------------------------------------
// The declared-feedback-loop ordering fact, and the build tag it is parsed out of.
//
// This is the one fact in the database that is not a rule-table match, and it is the one whose
// consequence is dropping barriers rather than adding work. Everything else in this file guards a
// rule that stops firing; these guard a rule that fires when it should not, which is the direction
// that renders wrong instead of slow.
//
// The tag: our Turnip builds pass MESA_GIT_SHA1_OVERRIDE, which Mesa pastes onto the package
// version, so a build tagged `axfl1-005` reports driverInfo "Mesa 26.1.2 (git-axfl1-005)". A stock
// distro Turnip is built from a release tarball and reports plain "Mesa 26.1.2" with no git sha at
// all. The convention and the build register are in
// README.ARMSX2.md in github.com/bmdhacks/armsx2-turnip.
namespace
{
	constexpr const char* kFixedTurnipDriverInfo = "Mesa 26.1.2 (git-axfl1-005)";
	constexpr const char* kStockTurnipDriverInfo = "Mesa 26.1.2";

	GpuProfileSelection ResolveAdrenoVKWithInfo(const char* device_name, u32 driver_id,
		const char* driver_name, u32 packed_version, const char* driver_info)
	{
		MobileDriverContext context;
		context.api = MobileGpuApi::Vulkan;
		context.vendor_id = kAdrenoVendorId;
		context.driver_id = driver_id;
		context.driver_version = packed_version;
		context.driver_name = driver_name;
		context.driver_info = driver_info;
		return GpuProfileDetector::Resolve("auto", std::string_view(), device_name, context);
	}

	bool OrdersDeclaredLoop(const GpuProfileSelection& sel)
	{
		return sel.driver.orders_declared_feedback_loop;
	}
} // namespace

TEST(GSGpuDriverProfile, TheFixTagParsesToItsGeneration)
{
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration(kFixedTurnipDriverInfo), 1u);
	// Any generation, and the tag does not have to sit at the end of the string.
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (git-axfl7-012)"), 7u);
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 27.0.0 (git-axfl12-a) extra"), 12u);
	// Mesa emits it lowercase; accepting either spelling costs nothing and removes a way to be
	// wrong for a reason nobody would look for.
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (GIT-AXFL3-001)"), 3u);
}

TEST(GSGpuDriverProfile, AMalformedFixTagIsNoTagAtAll)
{
	// Generation 0 is not a generation: the convention counts from 1, so a 0 is a build tagged by
	// something that is not this convention.
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (git-axfl0-005)"), 0u);
	// No digit at all, and the prefix on its own.
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (git-axfl-005)"), 0u);
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (git-axfl)"), 0u);
	// The convention puts a hyphen after the generation; without it this is somebody's branch name
	// that happens to start the same way.
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (git-axfl1)"), 0u);
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (git-axfl2beta-1)"), 0u);
	// The tag has to start a token. A longer word that ends in "git-axfl1-" is not our tag.
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (notgit-axfl1-005)"), 0u);
	// The tags that predate the convention, which are exactly the builds that do NOT have the fix.
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration("Mesa 26.1.2 (git-armsx2-003)"), 0u);
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration(kStockTurnipDriverInfo), 0u);
	EXPECT_EQ(GpuProfileDetector::ParseDeclaredLoopFixGeneration(std::string_view()), 0u);
}

// A well-formed tag first, then everything that has to be true besides the tag. The device the
// fix was measured on: SD865 / Adreno 650 / Turnip, carrying a generation-1 build.
TEST(GSGpuDriverProfile, ATaggedTurnipOnAdreno6xxOrdersTheDeclaredLoop)
{
	const GpuProfileSelection sel = ResolveAdrenoVKWithInfo("Adreno (TM) 650", kTurnipDriverId,
		"turnip", PackVulkanVersion(26, 1, 2), kFixedTurnipDriverInfo);

	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip);
	EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno6xx);
	EXPECT_EQ(sel.driver.declared_loop_fix_generation, 1u);
	EXPECT_TRUE(OrdersDeclaredLoop(sel));
	// The fact is not a rule, so it must not look like one.
	EXPECT_EQ(sel.driver.matched_rule_count,
		ResolveAdrenoVKWithInfo("Adreno (TM) 650", kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2),
			kStockTurnipDriverInfo)
			.driver.matched_rule_count);
}

// The stock driver on the same device, which is what every user has until they install the pack.
TEST(GSGpuDriverProfile, StockTurnipMakesNoOrderingClaim)
{
	EXPECT_FALSE(OrdersDeclaredLoop(ResolveAdrenoVKWithInfo("Adreno (TM) 650", kTurnipDriverId,
		"turnip", PackVulkanVersion(26, 1, 2), kStockTurnipDriverInfo)));
	// And it keeps the workaround that puts it on the copy road, because that rule is about the
	// driver it was measured on and this is that driver.
	EXPECT_TRUE(ResolveAdrenoVKWithInfo("Adreno (TM) 650", kTurnipDriverId, "turnip",
		PackVulkanVersion(26, 1, 2), kStockTurnipDriverInfo)
			.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback));
}

// a7xx is measured separately and the driver patch behind generation 1 changes emission for
// CHIP == A6XX only, so a tagged build on an a740 carries nothing to trust. The tag still parses --
// it IS one of our builds -- and the claim is still refused.
TEST(GSGpuDriverProfile, ATaggedTurnipOnAdreno7xxMakesNoOrderingClaim)
{
	const GpuProfileSelection sel = ResolveAdrenoVKWithInfo("Adreno (TM) 740", kTurnipDriverId,
		"turnip", PackVulkanVersion(26, 1, 2), kFixedTurnipDriverInfo);

	EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx);
	EXPECT_EQ(sel.driver.declared_loop_fix_generation, 1u);
	EXPECT_FALSE(OrdersDeclaredLoop(sel));
}

// The older a6xx parts. On an Adreno 610 (MQ65) a generation-1 build renders the declared road
// differently from run to run -- 5 of 24 dumps, visible in
// play on Metal Gear Solid 3 -- while the same build's copy road and stock Turnip are stable. So
// the fact stays off every part Mesa's freedreno table files as a6xx gen1 or gen1_low.
TEST(GSGpuDriverProfile, ATaggedTurnipOnAnA6xxGen1PartMakesNoOrderingClaim)
{
	for (const char* device : {"Adreno (TM) 605", "Adreno (TM) 608", "Adreno (TM) 610", "Adreno (TM) 612",
			 "Adreno (TM) 613", "Adreno (TM) 615", "Adreno (TM) 616", "Adreno (TM) 618", "Adreno (TM) 619",
			 "Adreno (TM) 620", "Adreno (TM) 630"})
	{
		const GpuProfileSelection sel = ResolveAdrenoVKWithInfo(device, kTurnipDriverId,
			"turnip", PackVulkanVersion(26, 1, 2), kFixedTurnipDriverInfo);

		EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno6xx) << device;
		EXPECT_EQ(sel.driver.declared_loop_fix_generation, 1u) << device;
		EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device;
	}
}

// The fact follows Mesa's generation, not the model number. The Adreno 644 (Snapdragon 7 Gen 1) is
// a6xx gen4 like the 660 and sits below 650 by number only; a bound at 650 put it on the copy road.
TEST(GSGpuDriverProfile, ATaggedTurnipOnAnA6xxGen2OrLaterPartOrdersTheDeclaredLoop)
{
	for (const char* device : {"Adreno (TM) 621", "Adreno (TM) 623", "Adreno (TM) 640", "Adreno (TM) 643",
			 "Adreno (TM) 644", "Turnip Adreno (TM) 644", "Adreno (TM) 650", "Adreno (TM) 660",
			 "Adreno (TM) 663", "Adreno (TM) 680", "Adreno (TM) 690"})
	{
		const GpuProfileSelection sel = ResolveAdrenoVKWithInfo(device, kTurnipDriverId,
			"turnip", PackVulkanVersion(27, 0, 0), "Mesa 27.0.0-devel (git-axfl3-007)");

		EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno6xx) << device;
		EXPECT_TRUE(OrdersDeclaredLoop(sel)) << device;
	}

	// The same parts on stock Turnip still make no claim.
	EXPECT_FALSE(OrdersDeclaredLoop(ResolveAdrenoVKWithInfo("Adreno (TM) 644", kTurnipDriverId,
		"turnip", PackVulkanVersion(27, 0, 0), kStockTurnipDriverInfo)));
}

// A non-Turnip driver reporting the tag. It cannot happen -- the blob has no Mesa git sha - so if
// it does, the string is not what we think it is and the safe reading is "not our build".
TEST(GSGpuDriverProfile, ANonTurnipDriverCarryingTheTagMakesNoOrderingClaim)
{
	const GpuProfileSelection sel = ResolveAdrenoVKWithInfo("Adreno (TM) 650",
		kQualcommProprietaryDriverId, "Qualcomm", PackVulkanVersion(512, 615, 0), kFixedTurnipDriverInfo);

	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::QualcommProprietary);
	EXPECT_EQ(sel.driver.declared_loop_fix_generation, 1u);
	EXPECT_FALSE(OrdersDeclaredLoop(sel));
}

// Mali under PanVK carrying the tag: same answer, one step further out. The claim names an Adreno
// fix, so no other vendor can inherit it however its driver string reads.
TEST(GSGpuDriverProfile, AMaliDriverCarryingTheTagMakesNoOrderingClaim)
{
	MobileDriverContext context;
	context.api = MobileGpuApi::Vulkan;
	context.vendor_id = kMaliVendorId;
	context.driver_id = kArmDriverId;
	context.driver_version = PackVulkanVersion(44, 1, 0);
	context.driver_name = "ARM proprietary";
	context.driver_info = kFixedTurnipDriverInfo;

	const GpuProfileSelection sel =
		GpuProfileDetector::Resolve("auto", std::string_view(), "Mali-G615 MC6", context);
	EXPECT_EQ(sel.runtime_profile, RuntimeGpuProfile::Mali);
	EXPECT_FALSE(OrdersDeclaredLoop(sel));
}

// The OpenGL path never reaches this road -- the declaration is a Vulkan pipeline create flag and
// an image layout -- so the fact is refused there whatever the strings say.
TEST(GSGpuDriverProfile, TheOrderingClaimDoesNotReachTheOpenGLPath)
{
	MobileDriverContext context;
	context.api = MobileGpuApi::OpenGL;
	context.driver_name = "Turnip Adreno (TM) 650";
	context.driver_info = kFixedTurnipDriverInfo;
	context.api_version_string = "OpenGL ES 3.2 Mesa 26.1.2";

	const GpuProfileSelection sel =
		GpuProfileDetector::Resolve("auto", "freedreno", "Adreno (TM) 650", context);
	EXPECT_EQ(sel.driver.declared_loop_fix_generation, 1u);
	EXPECT_FALSE(OrdersDeclaredLoop(sel));
}

// ---------------------------------------------------------------------------------------------
// The barrier-kept preference: Turnip on an Adreno 7xx or 8xx belongs on the declared feedback loop
// with the per-draw barriers KEPT.
//
// Unlike the ordering fact above, this one needs no build tag. It is a fact about the PART, not
// about a build: on an a740 both our pack build and upstream main draw the declared-with-barriers
// road correct on every scored cell and stable over 7 reps, while the copy road the driver
// database puts them on draws The Godfather a third wrong and NASCAR's sky wrong. The barrier-less road races there, so the two facts are genuinely
// different claims and only one of them applies per part.
namespace
{
	bool PrefersDeclaredLoopWithBarriers(const GpuProfileSelection& sel)
	{
		return sel.driver.prefers_declared_loop_with_barriers;
	}

	GpuProfileSelection ResolveTurnipVK(const char* device_name, const char* driver_info)
	{
		return ResolveAdrenoVKWithInfo(
			device_name, kTurnipDriverId, "turnip", PackVulkanVersion(26, 1, 2), driver_info);
	}
} // namespace

// The device this was measured on (a740), its neighbours, the 725 (Turnip's name for chip 0x07030002,
// the Snapdragon 8+ Gen 1 and 7+ Gen 2, which the kernel calls Adreno730v3) and the 722 (an a730
// derivative, stable on this road when run on the Duo). Stock Turnip with no tag still earns the
// preference: the fact is about the part, not the driver build.
TEST(GSGpuDriverProfile, StockTurnipOnAdreno7xxPrefersTheDeclaredLoopWithBarriers)
{
	for (const char* device_name :
		{"Adreno (TM) 740", "Adreno (TM) 750", "Adreno (TM) 730", "Adreno (TM) 725", "Turnip Adreno (TM) 725",
			"Adreno (TM) 722"})
	{
		const GpuProfileSelection sel = ResolveTurnipVK(device_name, kStockTurnipDriverInfo);
		EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx) << device_name;
		EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip) << device_name;
		EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(sel)) << device_name;
		// And no tag, so no ordering claim. Being on the declared road is not being ordered.
		EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name;
	}
}

// The Adreno 830 (Snapdragon 8 Elite) is the one 8xx part this was run on; the rule covers every 8xx
// part, listed in the table or not. Stock Turnip with no tag earns it, as on the 7xx parts, and claims
// no ordering: the ordering fix has no 8xx build.
TEST(GSGpuDriverProfile, StockTurnipOnAdreno8xxPrefersTheDeclaredLoopWithBarriers)
{
	// "830v1" is the name Turnip reports on the 830.
	for (const char* device_name : {"Adreno (TM) 830", "Adreno (TM) 830v1", "Turnip Adreno (TM) 830",
			 "Adreno (TM) 840", "Adreno (TM) 825", "Adreno (TM) 829", "Adreno (TM) 810", "Adreno (TM) 850"})
	{
		const GpuProfileSelection sel = ResolveTurnipVK(device_name, kStockTurnipDriverInfo);
		EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno8xx) << device_name;
		EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip) << device_name;
		EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(sel)) << device_name;
		EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name;
		EXPECT_FALSE(sel.driver.declared_loop_orders_overlap_on_request) << device_name;
		// The workaround stays set; the road policy is where the preference outranks it.
		EXPECT_TRUE(sel.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback)) << device_name;
	}
}

// The Qualcomm driver is not on this road on any part, 8xx included.
TEST(GSGpuDriverProfile, TheQualcommDriverOnAdreno8xxGetsNoPreference)
{
	for (const char* device_name : {"Adreno (TM) 830", "Adreno (TM) 840"})
	{
		for (const char* driver_info : {kStockTurnipDriverInfo, kFixedTurnipDriverInfo})
		{
			const GpuProfileSelection sel = ResolveAdrenoVKWithInfo(device_name, kQualcommProprietaryDriverId,
				"Qualcomm", PackVulkanVersion(512, 800, 46), driver_info);
			EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno8xx) << device_name;
			EXPECT_EQ(sel.driver.driver, MobileGpuDriver::QualcommProprietary) << device_name;
			EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel)) << device_name << " " << driver_info;
			EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name << " " << driver_info;
			EXPECT_TRUE(TakesTheRenderTargetCopyPath(sel)) << device_name << " " << driver_info;
		}
	}
}

// The declaration is a Vulkan pipeline flag and an image layout, so freedreno on an 8xx part under
// OpenGL never takes it.
TEST(GSGpuDriverProfile, TheAdreno8xxPreferenceDoesNotReachTheOpenGLPath)
{
	MobileDriverContext context;
	context.api = MobileGpuApi::OpenGL;
	context.driver_name = "Turnip Adreno (TM) 830";
	context.api_version_string = "OpenGL ES 3.2 Mesa 27.0.0";

	const GpuProfileSelection sel =
		GpuProfileDetector::Resolve("auto", "freedreno", "Adreno (TM) 830", context);
	EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno8xx);
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel));
}

// Only the 730 and up, the 725 and the 722. The table files the 702, 710 and 720 as 7xx too, but none
// was run, and Mesa's freedreno device table treats the 702 as an a6xx-family part. They keep the
// RT-copy workaround and no declared loop.
TEST(GSGpuDriverProfile, TurnipOnAdreno702To720DoesNotGetTheA7xxPreference)
{
	for (const char* device_name : {"Adreno (TM) 702", "Adreno (TM) 710", "Adreno (TM) 720"})
	{
		const GpuProfileSelection sel = ResolveTurnipVK(device_name, kStockTurnipDriverInfo);
		EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx) << device_name;
		EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip) << device_name;
		EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel)) << device_name;
		EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name;
		EXPECT_TRUE(sel.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback)) << device_name;
		EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(ResolveTurnipVK(device_name, kFixedTurnipDriverInfo)))
			<< device_name << " (tagged)";
	}
}

// a6xx is the ordering fact's part, not this one's. Turnip on an a650 keeps the copy road unless
// it carries the tag, which is exactly where the ordering fact left it.
TEST(GSGpuDriverProfile, TurnipOnAdreno6xxDoesNotGetTheA7xxPreference)
{
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(ResolveTurnipVK("Adreno (TM) 650", kStockTurnipDriverInfo)));
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(ResolveTurnipVK("Adreno (TM) 650", kFixedTurnipDriverInfo)));
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(ResolveTurnipVK("Adreno (TM) 630", kStockTurnipDriverInfo)));
}

// The Adreno 613 (RG 55G1) takes the declared loop for its destination-alpha draws only: on the copy
// road every stencil-one draw builds its stencil in a pass of its own. Stock and tagged builds alike;
// never the full barrier-kept loop (unstable run to run on this part) and never the ordering claim.
TEST(GSGpuDriverProfile, TurnipOnAdreno613TakesTheDestinationAlphaLoopOnly)
{
	for (const char* device_name : {"Adreno (TM) 613", "Turnip Adreno (TM) 613"})
	{
		for (const char* driver_info : {kStockTurnipDriverInfo, kFixedTurnipDriverInfo})
		{
			const GpuProfileSelection sel = ResolveTurnipVK(device_name, driver_info);
			EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno6xx) << device_name;
			EXPECT_EQ(sel.gpu.model_number, 613) << device_name;
			EXPECT_TRUE(sel.driver.prefers_declared_loop_for_destination_alpha) << device_name << " " << driver_info;
			EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel)) << device_name << " " << driver_info;
			EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name << " " << driver_info;
			EXPECT_TRUE(sel.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback)) << device_name;
		}
	}
}

// The other a6xx parts, and every a7xx part, do not take it.
TEST(GSGpuDriverProfile, TheDestinationAlphaLoopIsThe613sAlone)
{
	for (const char* device_name : {"Adreno (TM) 610", "Adreno (TM) 618", "Adreno (TM) 619", "Adreno (TM) 630",
			 "Adreno (TM) 650", "Adreno (TM) 722", "Adreno (TM) 740"})
	{
		const GpuProfileSelection sel = ResolveTurnipVK(device_name, kFixedTurnipDriverInfo);
		EXPECT_FALSE(sel.driver.prefers_declared_loop_for_destination_alpha) << device_name;
	}
	for (const char* device_name : {"Adreno (TM) 610", "Adreno (TM) 618", "Adreno (TM) 619", "Adreno (TM) 630"})
	{
		const GpuProfileSelection sel = ResolveTurnipVK(device_name, kFixedTurnipDriverInfo);
		EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel)) << device_name;
		EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name;
		EXPECT_TRUE(sel.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback)) << device_name;
	}
}

// The two facts are measured on different drivers on different parts, so no part may hold both.
// A tagged build on an a740 gets the preference like any other Turnip and the ordering claim from
// nobody -- the tag buys ordering, and ordering is what a7xx does not have.
TEST(GSGpuDriverProfile, ATaggedTurnipOnAdreno7xxGetsThePreferenceAndNotTheOrderingClaim)
{
	const GpuProfileSelection sel = ResolveTurnipVK("Adreno (TM) 740", kFixedTurnipDriverInfo);
	EXPECT_EQ(sel.driver.declared_loop_fix_generation, 1u);
	EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(sel));
	EXPECT_FALSE(OrdersDeclaredLoop(sel));
}

// Generation 2 carries the a7xx half of the fix: the driver orders a declared loop on A7XX too.
// On the 730 and up and the 725 that buys the ordering claim, alongside the preference, and the road
// policy lets the ordering fact win (same road, barriers dropped). The 722 is not in this list: see
// TheAdreno722KeepsItsBarriersUnderAGeneration2Turnip.
namespace
{
	constexpr const char* kGen2TurnipDriverInfo = "Mesa 26.3.0-devel (git-axfl2-001)";
}

TEST(GSGpuDriverProfile, AGeneration2TurnipOnAdreno7xxOrdersTheDeclaredLoop)
{
	for (const char* device_name : {"Adreno (TM) 740", "Adreno (TM) 750", "Adreno (TM) 730", "Adreno (TM) 725"})
	{
		const GpuProfileSelection sel = ResolveTurnipVK(device_name, kGen2TurnipDriverInfo);
		EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx) << device_name;
		EXPECT_EQ(sel.driver.declared_loop_fix_generation, 2u) << device_name;
		EXPECT_TRUE(OrdersDeclaredLoop(sel)) << device_name;
		EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(sel)) << device_name;
		// Within a draw, the a7xx half orders overlapping primitives only for a pipeline that asks.
		EXPECT_TRUE(sel.driver.declared_loop_orders_overlap_on_request) << device_name;
	}
}

// Generation 2 keeps generation 1's a6xx claim: the a6xx half of the driver is unchanged.
TEST(GSGpuDriverProfile, AGeneration2TurnipOnAdreno650StillOrdersTheDeclaredLoop)
{
	EXPECT_TRUE(OrdersDeclaredLoop(ResolveTurnipVK("Adreno (TM) 650", kGen2TurnipDriverInfo)));
	// The a6xx half orders every declared-loop draw by itself; nothing is left to request.
	EXPECT_FALSE(ResolveTurnipVK("Adreno (TM) 650", kGen2TurnipDriverInfo).driver.declared_loop_orders_overlap_on_request);
	EXPECT_FALSE(ResolveTurnipVK("Adreno (TM) 740", kFixedTurnipDriverInfo).driver.declared_loop_orders_overlap_on_request);
	EXPECT_FALSE(OrdersDeclaredLoop(ResolveTurnipVK("Adreno (TM) 610", kGen2TurnipDriverInfo)));
}

// A generation-2 tag does not reach the a7xx parts below 730 other than the 725. The 702, 710 and 720
// were never run; the 722 was, and its output was not stable with the barriers dropped
// (TheAdreno722KeepsItsBarriersUnderAGeneration2Turnip).
TEST(GSGpuDriverProfile, AGeneration2TurnipOnAdreno702To722MakesNoOrderingClaim)
{
	for (const char* device_name : {"Adreno (TM) 702", "Adreno (TM) 710", "Adreno (TM) 720", "Adreno (TM) 722"})
	{
		const GpuProfileSelection sel = ResolveTurnipVK(device_name, kGen2TurnipDriverInfo);
		EXPECT_EQ(sel.driver.declared_loop_fix_generation, 2u) << device_name;
		EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name;
	}
}

namespace
{
	// The build the 830 was run on.
	constexpr const char* kAxfl3TurnipDriverInfo = "Mesa 27.0.0-devel (git-axfl3-004)";
}

// Turnip names chip 0x07030002 "725" on the Snapdragon 8+ Gen 1 and 7+ Gen 2, where the Qualcomm driver
// on the 8+ Gen 1 says "730". Under our generation-3 pack it gets what the 730 gets: the declared loop,
// ordered by the driver, with in-draw ordering on request.
TEST(GSGpuDriverProfile, OurTurnipOnTheAdreno725TakesThe730Road)
{
	const GpuProfileSelection sel = ResolveTurnipVK("Turnip Adreno (TM) 725", kAxfl3TurnipDriverInfo);
	EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx);
	EXPECT_EQ(sel.gpu.model_number, 725u);
	EXPECT_EQ(sel.driver.declared_loop_fix_generation, 3u);
	EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(sel));
	EXPECT_TRUE(OrdersDeclaredLoop(sel));
	EXPECT_TRUE(sel.driver.declared_loop_orders_overlap_on_request);
}

// A tag of any generation leaves an 8xx part where stock Turnip puts it. The ordering claim needs the a7xx
// half of the fix, which is a generation-2 change to a7xx code, so no generation earns it on an 8xx part;
// the preference holds for each.
TEST(GSGpuDriverProfile, ATaggedTurnipOnAdreno8xxGetsThePreferenceAndNotTheOrderingClaim)
{
	for (const char* driver_info : {kFixedTurnipDriverInfo, kGen2TurnipDriverInfo, kAxfl3TurnipDriverInfo})
	{
		for (const char* device_name : {"Adreno (TM) 830v1", "Adreno (TM) 840"})
		{
			const GpuProfileSelection sel = ResolveTurnipVK(device_name, driver_info);
			EXPECT_GE(sel.driver.declared_loop_fix_generation, 1u) << device_name << " " << driver_info;
			EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(sel)) << device_name << " " << driver_info;
			EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name << " " << driver_info;
			EXPECT_FALSE(sel.driver.declared_loop_orders_overlap_on_request) << device_name << " " << driver_info;
		}
	}
}

// The tag cannot be carried by the blob; if a string says so anyway, it is not our build.
TEST(GSGpuDriverProfile, TheQualcommBlobCarryingAGeneration2TagMakesNoOrderingClaim)
{
	const GpuProfileSelection sel = ResolveAdrenoVKWithInfo("Adreno (TM) 740",
		kQualcommProprietaryDriverId, "Qualcomm", PackVulkanVersion(512, 780, 0), kGen2TurnipDriverInfo);
	EXPECT_EQ(sel.driver.declared_loop_fix_generation, 2u);
	EXPECT_FALSE(OrdersDeclaredLoop(sel));
}

// The Qualcomm blob on the same a740. Its only in-pass road is the input attachment with barriers,
// which was measured right on The Godfather and wrong on Splashdown; nothing here was measured on
// it and the declared road is not its road.
TEST(GSGpuDriverProfile, TheQualcommBlobOnAdreno7xxGetsNoPreference)
{
	const GpuProfileSelection sel = ResolveAdrenoVKWithInfo("Adreno (TM) 740",
		kQualcommProprietaryDriverId, "Qualcomm", PackVulkanVersion(512, 780, 0), kStockTurnipDriverInfo);

	EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx);
	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::QualcommProprietary);
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel));
}

// The OpenGL path cannot declare anything -- the declaration is a Vulkan pipeline create flag and
// an image layout -- so freedreno on an a740 is refused for the same reason the tag is.
TEST(GSGpuDriverProfile, TheA7xxPreferenceDoesNotReachTheOpenGLPath)
{
	MobileDriverContext context;
	context.api = MobileGpuApi::OpenGL;
	context.driver_name = "Turnip Adreno (TM) 740";
	context.api_version_string = "OpenGL ES 3.2 Mesa 26.1.2";

	const GpuProfileSelection sel =
		GpuProfileDetector::Resolve("auto", "freedreno", "Adreno (TM) 740", context);
	EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx);
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel));
}

// Mali is not an Adreno however its strings read.
TEST(GSGpuDriverProfile, MaliGetsNoA7xxPreference)
{
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(ResolveMaliVK("Mali-G615 MC6", PackVulkanVersion(44, 1, 0))));
}

// The a740 still carries the RT-copy workaround in the table. The database is not where that gets
// resolved -- the road policy is, and it is where the fact outranks the workaround. Keeping the
// bit is what lets a device that loses the layout extension fall back to the copy road.
TEST(GSGpuDriverProfile, TheA7xxPreferenceDoesNotClearTheRtCopyWorkaround)
{
	EXPECT_TRUE(ResolveTurnipVK("Adreno (TM) 740", kStockTurnipDriverInfo)
			.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback));
}

// The Adreno 722 (Snapdragon 7 Gen 4, Retroid Pocket Duo) is an a7xx generation 1 part derived from
// the 730 and is on the barrier-kept declared-loop road under Turnip. It is not on the generation-2
// ordering claim: on the Duo with the barriers dropped, frames differed from the barrier-kept ones and
// from run to run; with the barriers kept every dump was stable. These tests pin the 740's rows and
// bits on every driver, the preference on every Turnip build, the ordering claim on none, and nothing
// for the model numbers beside it.

// Turnip's own name for the part is "Adreno (TM) 722" or "Turnip Adreno (TM) 722" depending on its
// device table; the driver ID, not the name, says it is Turnip.
TEST(GSGpuDriverProfile, TheAdreno722ResolvesAsARecognisedAdreno7xxOnTurnip)
{
	for (const char* device_name : {"Adreno (TM) 722", "Turnip Adreno (TM) 722"})
	{
		const GpuProfileSelection sel = ResolveTurnipVK(device_name, kStockTurnipDriverInfo);
		EXPECT_EQ(sel.runtime_profile, RuntimeGpuProfile::Adreno) << device_name;
		EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx) << device_name;
		EXPECT_EQ(sel.gpu.model_number, 722) << device_name;
		EXPECT_TRUE(sel.gpu.recognized) << device_name;
		EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip) << device_name;
	}
}

// Stock, generation-1 and generation-2 Turnip all give the 722 the barrier-kept declared loop and no
// ordering claim.
TEST(GSGpuDriverProfile, TheAdreno722TakesTheBarrierKeptDeclaredLoopForEachTurnipGeneration)
{
	const GpuProfileSelection stock = ResolveTurnipVK("Adreno (TM) 722", kStockTurnipDriverInfo);
	EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(stock));
	EXPECT_FALSE(OrdersDeclaredLoop(stock));

	const GpuProfileSelection gen1 = ResolveTurnipVK("Adreno (TM) 722", kFixedTurnipDriverInfo);
	EXPECT_EQ(gen1.driver.declared_loop_fix_generation, 1u);
	EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(gen1));
	EXPECT_FALSE(OrdersDeclaredLoop(gen1));

	const GpuProfileSelection gen2 = ResolveTurnipVK("Adreno (TM) 722", kGen2TurnipDriverInfo);
	EXPECT_EQ(gen2.driver.declared_loop_fix_generation, 2u);
	EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(gen2));
	EXPECT_FALSE(OrdersDeclaredLoop(gen2));
	EXPECT_FALSE(gen2.driver.declared_loop_orders_overlap_on_request);
}

// Under a generation-2 tag the 740 gets the ordering claim and the 722 does not. The tag still parses
// on the 722, so the log reports it, but the profile does not trust it there.
TEST(GSGpuDriverProfile, TheAdreno722KeepsItsBarriersUnderAGeneration2Turnip)
{
	const GpuProfileSelection a722 = ResolveTurnipVK("Adreno (TM) 722", kGen2TurnipDriverInfo);
	const GpuProfileSelection a740 = ResolveTurnipVK("Adreno (TM) 740", kGen2TurnipDriverInfo);
	EXPECT_EQ(a722.driver.declared_loop_fix_generation, 2u);
	EXPECT_EQ(a740.driver.declared_loop_fix_generation, 2u);
	EXPECT_TRUE(OrdersDeclaredLoop(a740));
	EXPECT_FALSE(OrdersDeclaredLoop(a722));
	EXPECT_FALSE(a722.driver.declared_loop_orders_overlap_on_request);
	EXPECT_TRUE(PrefersDeclaredLoopWithBarriers(a722));
	// A later generation tag does not change that: the bound is the model, not the tag.
	EXPECT_FALSE(OrdersDeclaredLoop(
		ResolveTurnipVK("Adreno (TM) 722", "Mesa 26.3.0-devel (git-axfl3-001)")));
}

// The 722 takes exactly the table rows, bugs and workarounds the 740 does, and the same road bits
// except the generation-2 ordering claim (TheAdreno722KeepsItsBarriersUnderAGeneration2Turnip), on
// Turnip at each generation and on the Qualcomm blob. A row keyed on a model range or an
// architecture that the 722 fell outside would show here as a difference.
TEST(GSGpuDriverProfile, TheAdreno722MatchesTheAdreno740OnEveryDriver)
{
	for (const char* info : {kStockTurnipDriverInfo, kFixedTurnipDriverInfo, kGen2TurnipDriverInfo})
	{
		const GpuProfileSelection a722 = ResolveTurnipVK("Adreno (TM) 722", info);
		const GpuProfileSelection a740 = ResolveTurnipVK("Adreno (TM) 740", info);
		EXPECT_EQ(a722.driver.matched_rules, a740.driver.matched_rules) << info;
		EXPECT_EQ(a722.driver.bugs, a740.driver.bugs) << info;
		EXPECT_EQ(a722.driver.workarounds, a740.driver.workarounds) << info;
		EXPECT_EQ(a722.driver.prefers_declared_loop_with_barriers, a740.driver.prefers_declared_loop_with_barriers)
			<< info;
		if (std::string_view(info) != kGen2TurnipDriverInfo)
		{
			EXPECT_EQ(a722.driver.orders_declared_feedback_loop, a740.driver.orders_declared_feedback_loop)
				<< info;
			EXPECT_EQ(a722.driver.declared_loop_orders_overlap_on_request,
				a740.driver.declared_loop_orders_overlap_on_request)
				<< info;
		}
	}

	const GpuProfileSelection blob722 = ResolveAdrenoVKWithInfo("Adreno (TM) 722",
		kQualcommProprietaryDriverId, "Qualcomm", PackVulkanVersion(512, 780, 0), kStockTurnipDriverInfo);
	const GpuProfileSelection blob740 = ResolveAdrenoVKWithInfo("Adreno (TM) 740",
		kQualcommProprietaryDriverId, "Qualcomm", PackVulkanVersion(512, 780, 0), kStockTurnipDriverInfo);
	EXPECT_EQ(blob722.driver.matched_rules, blob740.driver.matched_rules);
	EXPECT_EQ(blob722.driver.bugs, blob740.driver.bugs);
	EXPECT_EQ(blob722.driver.workarounds, blob740.driver.workarounds);
}

// The Qualcomm blob has no declared-loop road on the 722 either, and keeps the copy workaround the
// blob's rule gives every Adreno.
TEST(GSGpuDriverProfile, TheQualcommBlobOnTheAdreno722GetsNoPreferenceAndKeepsTheCopyWorkaround)
{
	const GpuProfileSelection sel = ResolveAdrenoVKWithInfo("Adreno (TM) 722",
		kQualcommProprietaryDriverId, "Qualcomm", PackVulkanVersion(512, 780, 0), kGen2TurnipDriverInfo);

	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::QualcommProprietary);
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel));
	EXPECT_FALSE(OrdersDeclaredLoop(sel));
	EXPECT_TRUE(TakesTheRenderTargetCopyPath(sel));
}

// The declaration is a Vulkan pipeline flag and an image layout, so the OpenGL path never takes it.
TEST(GSGpuDriverProfile, TheAdreno722OnTheOpenGLPathGetsNoPreference)
{
	MobileDriverContext context;
	context.api = MobileGpuApi::OpenGL;
	context.driver_name = "Turnip Adreno (TM) 722";
	context.api_version_string = "OpenGL ES 3.2 Mesa 26.3.0";

	const GpuProfileSelection sel =
		GpuProfileDetector::Resolve("auto", "freedreno", "Adreno (TM) 722", context);
	EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx);
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel));
}

// The rule names the 722 exactly. Model numbers near it, which no shipping part uses, are unlisted
// 7xx parts and take nothing from either claim.
TEST(GSGpuDriverProfile, TheNumbersBesideTheAdreno722GetNoA7xxRule)
{
	for (const char* device_name :
		{"Adreno (TM) 712", "Adreno (TM) 721", "Adreno (TM) 723", "Adreno (TM) 724", "Adreno (TM) 729"})
	{
		for (const char* info : {kStockTurnipDriverInfo, kGen2TurnipDriverInfo})
		{
			const GpuProfileSelection sel = ResolveTurnipVK(device_name, info);
			EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno7xx) << device_name;
			EXPECT_FALSE(sel.gpu.recognized) << device_name;
			EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel)) << device_name << " " << info;
			EXPECT_FALSE(OrdersDeclaredLoop(sel)) << device_name << " " << info;
		}
	}
}

// ---------------------------------------------------------------------------------------------
// The Anbernic RG 55G1: an Adreno 613 that Qualcomm's stock driver names "Adreno (TM) A12".
//
// Turnip names the part 613, and both drivers report Vulkan deviceID 0x06010300, the 613's chip id.
// Under the old name parse the stock driver read the marketing name as model 12, an unknown
// architecture, and so missed every row bounded by a model range. The part must take exactly the
// rows, bugs, workarounds and road bits an "Adreno (TM) 613" takes, on each driver. Device strings
// read off the device on 2026-10-23 (the stock driver's vkjson, and Turnip); the Turnip
// driverVersion was not recorded and is Mesa 27.0.0's packing.
namespace
{
	constexpr u32 kAdreno613ChipId = 0x06010300u;
	constexpr u32 kRg55g1StockDriverVersion = 0x8026705Bu;
	constexpr const char* kRg55g1StockDriverName = "Qualcomm Technologies Inc. Adreno Vulkan Driver";
	constexpr const char* kRg55g1StockDriverInfo = "Driver Build: a63fb93269, I16b8254a37, 1724729505";
	constexpr const char* kRg55g1TurnipDriverInfo = "Mesa 27.0.0-devel (git-axfl2-004)";

	GpuProfileSelection ResolveRg55g1VK(const char* device_name, bool turnip)
	{
		MobileDriverContext context;
		context.api = MobileGpuApi::Vulkan;
		context.vendor_id = kAdrenoVendorId;
		context.device_id = kAdreno613ChipId;
		context.driver_id = turnip ? kTurnipDriverId : kQualcommProprietaryDriverId;
		context.driver_version = turnip ? PackVulkanVersion(27, 0, 0) : kRg55g1StockDriverVersion;
		context.driver_name = turnip ? "turnip Mesa driver" : kRg55g1StockDriverName;
		context.driver_info = turnip ? kRg55g1TurnipDriverInfo : kRg55g1StockDriverInfo;
		return GpuProfileDetector::Resolve("auto", std::string_view(), device_name, context);
	}

	void ExpectSameDriverProfile(const GpuProfileSelection& a, const GpuProfileSelection& b, const char* what)
	{
		EXPECT_EQ(a.gpu.architecture, b.gpu.architecture) << what;
		EXPECT_EQ(a.gpu.model_number, b.gpu.model_number) << what;
		EXPECT_EQ(a.gpu.recognized, b.gpu.recognized) << what;
		EXPECT_EQ(a.driver.driver, b.driver.driver) << what;
		EXPECT_EQ(a.driver.matched_rules, b.driver.matched_rules)
			<< what << ": " << GpuProfileDetector::DescribeMatchedRules(a.driver) << " vs "
			<< GpuProfileDetector::DescribeMatchedRules(b.driver);
		EXPECT_EQ(a.driver.bugs, b.driver.bugs) << what;
		EXPECT_EQ(a.driver.workarounds, b.driver.workarounds) << what;
		EXPECT_EQ(a.driver.orders_declared_feedback_loop, b.driver.orders_declared_feedback_loop) << what;
		EXPECT_EQ(a.driver.prefers_declared_loop_with_barriers, b.driver.prefers_declared_loop_with_barriers) << what;
		EXPECT_EQ(a.gs_tuning.pooled_targets, b.gs_tuning.pooled_targets) << what;
		EXPECT_EQ(a.gs_tuning.target_age, b.gs_tuning.target_age) << what;
		EXPECT_EQ(a.gs_tuning.texture_age, b.gs_tuning.texture_age) << what;
	}
} // namespace

TEST(GSGpuDriverProfile, TheRg55g1StockDriverTakesTheAdreno613sRows)
{
	const GpuProfileSelection a12 = ResolveRg55g1VK("Adreno (TM) A12", false);
	const GpuProfileSelection a613 = ResolveRg55g1VK("Adreno (TM) 613", false);
	EXPECT_EQ(a12.gpu.model_number, 613);
	EXPECT_EQ(a12.gpu.architecture, MobileGpuArchitecture::Adreno6xx);
	EXPECT_EQ(a12.driver.driver, MobileGpuDriver::QualcommProprietary);
	ExpectSameDriverProfile(a12, a613, "stock");

	// The row the marketing name used to miss: bounded to Adreno 200-799 on the Qualcomm driver.
	EXPECT_TRUE(a12.driver.matched_rules & (u64{1} << RowOf("vk-qualcomm-pre-adreno8-readback")));
	// The driver-wide road is unchanged: the Qualcomm driver keeps the render-target copy and makes no
	// declared-loop claim on any Adreno.
	EXPECT_TRUE(TakesTheRenderTargetCopyPath(a12));
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(a12));
	EXPECT_FALSE(OrdersDeclaredLoop(a12));
}

// Turnip already named the part 613; pinned so the stock-driver fix cannot move it.
TEST(GSGpuDriverProfile, TheRg55g1TurnipTakesTheAdreno613sRows)
{
	const GpuProfileSelection sel = ResolveRg55g1VK("Turnip Adreno (TM) 613", true);
	EXPECT_EQ(sel.gpu.model_number, 613);
	EXPECT_EQ(sel.driver.driver, MobileGpuDriver::MesaTurnip);
	EXPECT_EQ(sel.driver.declared_loop_fix_generation, 2u);
	ExpectSameDriverProfile(sel, ResolveRg55g1VK("Adreno (TM) 613", true), "turnip");

	// Below the 650 the fix generation earns no ordering claim, and the 613 is not the 610 the
	// cached stream rings were measured on. The copy road stays, with the destination-alpha draws alone
	// in a declared loop (TurnipOnAdreno613TakesTheDestinationAlphaLoopOnly).
	EXPECT_TRUE(TakesTheRenderTargetCopyPath(sel));
	EXPECT_FALSE(OrdersDeclaredLoop(sel));
	EXPECT_FALSE(PrefersDeclaredLoopWithBarriers(sel));
	EXPECT_TRUE(sel.driver.prefers_declared_loop_for_destination_alpha);
	EXPECT_FALSE(sel.driver.UsesWorkaround(DriverWorkaround::PreferCachedStreamRingMemory));
}

// The Android Auto renderer decision reads the GL strings, which carry the marketing name. The
// device's GL_VERSION was not recorded; no row here depends on it.
TEST(GSGpuDriverProfile, TheRg55g1OpenGLStringsResolveAsTheAdreno613)
{
	const GpuProfileSelection sel = ResolveGL("Qualcomm", "Adreno (TM) A12", "OpenGL ES 3.2");
	EXPECT_EQ(sel.runtime_profile, RuntimeGpuProfile::Adreno);
	EXPECT_EQ(sel.gpu.model_number, 613);
	EXPECT_EQ(sel.gpu.architecture, MobileGpuArchitecture::Adreno6xx);
	EXPECT_TRUE(AutoPrefersVulkan("Qualcomm", "Adreno (TM) A12", "OpenGL ES 3.2"));
}

// ---------------------------------------------------------------------------------------------
// Which rows matched, by id. The log used to carry only a count and two bit masks, so nobody could
// tell from an emulog which rule had fired. The ids below are the table's own strings.

// A Mali-G57 on Arm's r44p1 blob, no SoC hint. Every Arm Vulkan row that keys on the driver, the
// r44p1 window, the pre-r52 dynamic-rendering bound or the G57 model matches; the rows that key on
// another revision, a MediaTek SoC or an Android SDK do not. The r44p1 revision sits on the edge of
// three version bounds ("before r44p1", "after r44p1", the r44p1 window), so this also pins which
// side of each the packed 44.1.0 falls on.
TEST(GSGpuDriverProfile, MatchedRulesNameEveryRowThatFiredOnAMaliG57R44p1)
{
	const GpuProfileSelection sel =
		ResolveMaliVK("Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), kMaliR44p1DriverInfo);

	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(sel.driver),
		"vk-arm-proprietary, vk-arm-dynamic-rendering-before-r52, vk-arm-r44p1-attachment-self-read, "
		"vk-arm-g57-roaa-destination-read");
	EXPECT_EQ(sel.driver.matched_rule_count, 4u);
	EXPECT_EQ(static_cast<u32>(std::bitset<64>(sel.driver.matched_rules).count()), sel.driver.matched_rule_count);
}

// The MT6897 exemptions: both the r44p1 self-read row and the MediaTek ROAA row reject this SoC in
// their own conditions, so neither is in the record.
TEST(GSGpuDriverProfile, MatchedRulesLeaveOutTheR44p1RowOnAnMt6897)
{
	const GpuProfileSelection sel = ResolveMaliVK(
		"Mali-G57", PackVulkanVersion(44, 1, 0), kMt6897AndroidHints, kMaliR44p1DriverInfo);

	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(sel.driver),
		"vk-arm-proprietary, vk-arm-dynamic-rendering-before-r52, vk-arm-g57-roaa-destination-read");
	EXPECT_EQ(sel.driver.matched_rule_count, 3u);
}

// A MediaTek part that is not the measured one: the same device as the first test, plus the
// vendor-wide ROAA row the MT6897 exemption exists to dodge.
TEST(GSGpuDriverProfile, MatchedRulesIncludeTheMediaTekRoaaRowOnAnUnmeasuredSoc)
{
	const GpuProfileSelection sel = ResolveMaliVK(
		"Mali-G57", PackVulkanVersion(44, 1, 0), kOtherMediaTekHints, kMaliR44p1DriverInfo);

	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(sel.driver),
		"vk-arm-proprietary, vk-arm-dynamic-rendering-before-r52, vk-arm-r44p1-attachment-self-read, "
		"vk-mediatek-mali-roaa-destination-read, vk-arm-g57-roaa-destination-read");
}

// Nothing matched is a sentence, not an empty line, so a log reader can tell "no rows" from "the
// log line was cut off". The default profile has matched nothing; so does a driver nothing names.
TEST(GSGpuDriverProfile, MatchedRulesSaysNoneWhenNothingMatched)
{
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(MobileDriverProfile{}), "none");

	MobileDriverContext context;
	context.api = MobileGpuApi::Vulkan;
	context.vendor_id = 0x10005u;
	context.driver_id = 26;
	context.driver_version = PackVulkanVersion(25, 3, 0);
	const GpuProfileSelection sel =
		GpuProfileDetector::Resolve("auto", std::string_view(), "Apple M2 Max (G14C B1)", context);
	EXPECT_EQ(sel.driver.matched_rule_count, 0u);
	EXPECT_EQ(sel.driver.matched_rules, 0u);
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(sel.driver), "none");
}

// A bit set outside the table has no id to print. It is skipped rather than read past the end of
// the table.
TEST(GSGpuDriverProfile, MatchedRulesIgnoresABitPastTheEndOfTheTable)
{
	MobileDriverProfile profile;
	profile.matched_rules = u64{1} << 63;
	ASSERT_GT(64u, GpuProfileDetector::DriverRuleCount());
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(profile), "none");
}

// The id is the key a log reader greps for, so two rows sharing one would make the line ambiguous.
TEST(GSGpuDriverProfile, EveryRuleHasADistinctNonEmptyId)
{
	const u32 count = GpuProfileDetector::DriverRuleCount();
	ASSERT_GT(count, 0u);
	ASSERT_LE(count, 64u);
	for (u32 i = 0; i < count; i++)
	{
		const char* id = GpuProfileDetector::DriverRuleId(i);
		ASSERT_NE(id, nullptr);
		EXPECT_NE(std::string_view(id), std::string_view()) << "row " << i;
		for (u32 j = i + 1; j < count; j++)
			EXPECT_STRNE(id, GpuProfileDetector::DriverRuleId(j)) << "rows " << i << " and " << j;
	}
	EXPECT_EQ(GpuProfileDetector::DriverRuleId(count), nullptr);
}

TEST(GSGpuDriverProfile, BugAndWorkaroundNamesComeFromTheSameTablesAsTheDriverReport)
{
	EXPECT_EQ(GpuProfileDetector::DescribeBugs(0), "none");
	EXPECT_EQ(GpuProfileDetector::DescribeWorkarounds(0), "none");

	// In enum order, whatever order the bits were set in.
	const u64 two_bugs = GpuProfileDetector::BugMask(DriverBug::BrokenRoaaDestinationRead) |
	                     GpuProfileDetector::BugMask(DriverBug::BrokenBufferStreaming);
	EXPECT_EQ(GpuProfileDetector::DescribeBugs(two_bugs),
		std::string(GpuProfileDetector::BugToString(DriverBug::BrokenBufferStreaming)) + ", " +
			GpuProfileDetector::BugToString(DriverBug::BrokenRoaaDestinationRead));
	const u64 two_workarounds = (u64{1} << static_cast<u8>(DriverWorkaround::PreferCachedStreamRingMemory)) |
	                            (u64{1} << static_cast<u8>(DriverWorkaround::UseDescriptorSets));
	EXPECT_EQ(GpuProfileDetector::DescribeWorkarounds(two_workarounds),
		std::string(GpuProfileDetector::WorkaroundToString(DriverWorkaround::UseDescriptorSets)) + ", " +
			GpuProfileDetector::WorkaroundToString(DriverWorkaround::PreferCachedStreamRingMemory));

	// A bit past the last enumerator names nothing.
	EXPECT_EQ(GpuProfileDetector::DescribeBugs(u64{1} << 63), "none");

	// What the resolver recorded for the G57 device, named: the same set the masks carry.
	const GpuProfileSelection sel =
		ResolveMaliVK("Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), kMaliR44p1DriverInfo);
	const std::string bugs = GpuProfileDetector::DescribeBugs(sel.driver.bugs);
	EXPECT_NE(bugs.find("BrokenSubpassFeedback"), std::string::npos);
	EXPECT_NE(bugs.find("BrokenRoaaDestinationRead"), std::string::npos);
	const std::string workarounds = GpuProfileDetector::DescribeWorkarounds(sel.driver.workarounds);
	EXPECT_NE(workarounds.find("UseRenderTargetCopyForFeedback"), std::string::npos);
}

// The identity predicate lives in the profile layer, because the rule resolvers key on it and the
// driver report that also uses it sits above them. The report's own wrapper has its own test.
TEST(GSGpuDriverProfile, IsMaliSX2DriverMatchesEitherSpellingInDriverInfo)
{
	EXPECT_TRUE(GpuProfileDetector::IsMaliSX2Driver("v1.r44p1-malisx2.0.2.s0123abcd"));
	EXPECT_TRUE(GpuProfileDetector::IsMaliSX2Driver("v1.r44p1-libmali.0.1.s0123abcd"));

	// Arm's own r44p1 shares the revision text but not the name.
	EXPECT_FALSE(GpuProfileDetector::IsMaliSX2Driver(kMaliR44p1DriverInfo));
	EXPECT_FALSE(GpuProfileDetector::IsMaliSX2Driver("Mesa 26.1.2 (git-axfl2-001)"));
	EXPECT_FALSE(GpuProfileDetector::IsMaliSX2Driver(""));
}

// malisx2 against the rows written for Arm's r44p1 blob.

// vk-arm-r44p1-attachment-self-read puts the device on the render-target copy road because the
// blob loses the device under an in-tile self-read. That is a defect of Arm's blob, not of our
// driver, so malisx2 is exempt without condition. The stock blob on the same device and revision is
// the control: it keeps the row.
TEST(GSGpuDriverProfile, MaliSX2DoesNotTakeTheR44p1SelfReadRowsCopyRoad)
{
	const GpuProfileSelection stock =
		ResolveMaliVK("Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), kMaliR44p1DriverInfo);
	EXPECT_TRUE(TakesTheRenderTargetCopyPath(stock));
	EXPECT_TRUE(stock.driver.HasBug(DriverBug::BrokenSubpassFeedback));

	for (const char* info : {kMaliSX2DriverInfo, kMaliSX2OldPackDriverInfo})
	{
		const GpuProfileSelection sel =
			ResolveMaliVK("Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), info);
		EXPECT_FALSE(TakesTheRenderTargetCopyPath(sel)) << info;
		EXPECT_FALSE(sel.driver.HasBug(DriverBug::BrokenSubpassFeedback)) << info;
	}
}

// The exempted row is still a matched row: the log and the report show that it fired and was
// skipped, which is not the same as the row never matching. Only the applied rows are counted.
TEST(GSGpuDriverProfile, MaliSX2ExemptedRowIsMatchedAndExemptButNotCounted)
{
	const GpuProfileSelection stock =
		ResolveMaliVK("Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), kMaliR44p1DriverInfo);
	EXPECT_EQ(stock.driver.exempted_rules, 0u);
	EXPECT_EQ(stock.driver.matched_rule_count, 4u);

	const GpuProfileSelection sel =
		ResolveMaliVK("Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), kMaliSX2DriverInfo);
	const u64 self_read = u64{1} << RowOf("vk-arm-r44p1-attachment-self-read");
	EXPECT_NE(sel.driver.matched_rules & self_read, 0u);
	EXPECT_EQ(sel.driver.exempted_rules, self_read);
	EXPECT_EQ(sel.driver.matched_rule_count, 3u);
	EXPECT_EQ(static_cast<u32>(std::bitset<64>(sel.driver.matched_rules & ~sel.driver.exempted_rules).count()),
		sel.driver.matched_rule_count);
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(sel.driver),
		"vk-arm-proprietary, vk-arm-dynamic-rendering-before-r52, "
		"vk-arm-r44p1-attachment-self-read (exempt: malisx2), vk-arm-g57-roaa-destination-read");

	// Without the ROAA flag, the destination-read row still applies to malisx2.
	EXPECT_TRUE(DeniesRoaaDestinationRead(sel));
}

// On the MT6897 the row's own SoC exclusion already keeps it from matching, so there is nothing for
// the exemption to record.
TEST(GSGpuDriverProfile, MaliSX2OnAnMt6897HasNoExemptedRowToRecord)
{
	const GpuProfileSelection sel = ResolveMaliVK(
		"Mali-G57", PackVulkanVersion(44, 1, 0), kMt6897AndroidHints, kMaliSX2DriverInfo);
	EXPECT_EQ(sel.driver.exempted_rules, 0u);
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(sel.driver).find("exempt"), std::string::npos);
}

// The destination-read rows and malisx2. Both deny the in-tile read on parts where Arm's blob
// returns stale colour through it. malisx2 is exempt from them only when it advertises the access
// itself; a pack that does not keeps the rows.

TEST(GSGpuDriverProfile, MaliSX2G57KeepsTheDestinationReadRowUnlessItAdvertisesRoaa)
{
	const GpuProfileSelection without_roaa = ResolveMaliVK(
		"Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), kMaliSX2DriverInfo, false);
	EXPECT_TRUE(DeniesRoaaDestinationRead(without_roaa));
	EXPECT_EQ(without_roaa.driver.exempted_rules, u64{1} << RowOf("vk-arm-r44p1-attachment-self-read"));
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(without_roaa.driver),
		"vk-arm-proprietary, vk-arm-dynamic-rendering-before-r52, "
		"vk-arm-r44p1-attachment-self-read (exempt: malisx2), vk-arm-g57-roaa-destination-read");

	const GpuProfileSelection with_roaa = ResolveMaliVK(
		"Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), kMaliSX2DriverInfo, true);
	EXPECT_FALSE(DeniesRoaaDestinationRead(with_roaa));
	EXPECT_EQ(with_roaa.driver.exempted_rules,
		(u64{1} << RowOf("vk-arm-r44p1-attachment-self-read")) |
			(u64{1} << RowOf("vk-arm-g57-roaa-destination-read")));
	EXPECT_EQ(with_roaa.driver.matched_rule_count, 2u);
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(with_roaa.driver),
		"vk-arm-proprietary, vk-arm-dynamic-rendering-before-r52, "
		"vk-arm-r44p1-attachment-self-read (exempt: malisx2), "
		"vk-arm-g57-roaa-destination-read (exempt: malisx2)");
}

// The same device and revision on Arm's blob is not exempt whatever the flag says: the flag only
// completes a condition that malisx2 has to meet first.
TEST(GSGpuDriverProfile, TheStockBlobKeepsTheDestinationReadRowsWhateverRoaaSays)
{
	const GpuProfileSelection g57 = ResolveMaliVK(
		"Mali-G57", PackVulkanVersion(44, 1, 0), std::string_view(), kMaliR44p1DriverInfo, true);
	EXPECT_TRUE(DeniesRoaaDestinationRead(g57));
	EXPECT_EQ(g57.driver.exempted_rules, 0u);

	const GpuProfileSelection mediatek = ResolveMaliVK(
		"Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kOtherMediaTekHints, kMaliR44p1DriverInfo, true);
	EXPECT_TRUE(DeniesRoaaDestinationRead(mediatek));
	EXPECT_EQ(mediatek.driver.exempted_rules, 0u);
}

TEST(GSGpuDriverProfile, MaliSX2OnAnUnmeasuredMediaTekIsExemptFromTheMediaTekRowWithRoaa)
{
	const GpuProfileSelection without_roaa = ResolveMaliVK(
		"Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kOtherMediaTekHints, kMaliSX2DriverInfo, false);
	EXPECT_TRUE(DeniesRoaaDestinationRead(without_roaa));
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(without_roaa.driver),
		"vk-arm-proprietary, vk-arm-dynamic-rendering-before-r52, "
		"vk-arm-r44p1-attachment-self-read (exempt: malisx2), vk-mediatek-mali-roaa-destination-read");

	const GpuProfileSelection with_roaa = ResolveMaliVK(
		"Mali-G615 MC6", PackVulkanVersion(44, 1, 0), kOtherMediaTekHints, kMaliSX2DriverInfo, true);
	EXPECT_FALSE(DeniesRoaaDestinationRead(with_roaa));
	EXPECT_EQ(GpuProfileDetector::DescribeMatchedRules(with_roaa.driver),
		"vk-arm-proprietary, vk-arm-dynamic-rendering-before-r52, "
		"vk-arm-r44p1-attachment-self-read (exempt: malisx2), "
		"vk-mediatek-mali-roaa-destination-read (exempt: malisx2)");
	EXPECT_EQ(with_roaa.driver.matched_rule_count, 2u);

	// A G57 on the same SoC meets both rows, and both are exempt.
	const GpuProfileSelection g57 = ResolveMaliVK(
		"Mali-G57", PackVulkanVersion(44, 1, 0), kOtherMediaTekHints, kMaliSX2DriverInfo, true);
	EXPECT_FALSE(DeniesRoaaDestinationRead(g57));
	EXPECT_EQ(g57.driver.matched_rule_count, 2u);
}
