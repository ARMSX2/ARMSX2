// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Pins the self-read road decision (GS/Renderers/Common/GSSelfReadRoadPolicy.h).
//
// A draw that reads the render target it is writing takes one of three roads: clone the target,
// read it in the pass with our own barriers ordering it, or read it in the pass and let the driver
// order it. Which one a device takes used to be four expressions spread over 150 lines of
// GSDeviceVK::CheckFeatures, and reading them in order was the only way to find out.
//
// What these tests are mostly for is the no-change half. The declared-loop road adds a
// third road for ONE part -- Adreno under Turnip, declaring an attachment feedback loop so the
// driver runs the pass untiled with a coherent destination read -- and every other device must come
// out of the function with exactly the bits it had before. None of those devices is the one that
// takes the new road, so "it still works on desktop" cannot be checked by running the new arm.
// Hence a pure function and the old answers pinned here by name.
//
// The header carries the same matrix as static_asserts, which is what actually stops a regression
// compiling. These exist so a failure says which DEVICE moved rather than which line.
//
// Rides gs_vertex_tests -- the policy is header-only constexpr, so it needs no extra linkage.

#include "Config.h"
#include "GS/Renderers/Common/GSFramebufferFetchPolicy.h"
#include "GS/Renderers/Common/GSGPUProfile.h"
#include "GS/Renderers/Common/GSMeasurementOverrides.h"
#include "GS/Renderers/Common/GSSelfReadRoadPolicy.h"

#include <gtest/gtest.h>

namespace
{
	// Adreno on Turnip, shipped: the driver database's UseRenderTargetCopyForFeedback with the
	// override on auto. It advertises both extensions and neither helps it.
	constexpr GSSelfReadRoadInputs TurnipShipped()
	{
		GSSelfReadRoadInputs in;
		in.in_tile_read_available = true;
		in.layout_road_available = true;
		in.roaa_available = true;
		in.rt_self_read_is_broken = true;
		return in;
	}

	// Mali-G615 (RG 477V) at its defaults: exempt from the destination-read deny, barriers on, the
	// in-tile read on, and the layout spelling refused because the rasterization-order extension is
	// present.
	constexpr GSSelfReadRoadInputs MaliDefault()
	{
		GSSelfReadRoadInputs in;
		in.in_tile_read_available = true;
		in.layout_road_available = true;
		in.roaa_available = true;
		return in;
	}

	// A desktop GPU: the feedback-loop-layout extension, no rasterization-order extension, real
	// barriers. This is already the declared-loop SPELLING -- the pipeline create flag fires here
	// every day -- with our barriers doing the ordering.
	constexpr GSSelfReadRoadInputs Desktop()
	{
		GSSelfReadRoadInputs in;
		in.layout_road_available = true;
		return in;
	}

	constexpr GSSelfReadRoadInputs WithArm(GSSelfReadRoadInputs in, GSSelfReadArm arm)
	{
		in.arm = static_cast<u8>(arm);
		return in;
	}

	// The driver database recognising a driver build that was measured to order overlapping
	// self-reads inside a declared feedback loop. Today that is a Turnip build carrying the a6xx
	// feedback-loop fix, and nothing else.
	constexpr GSSelfReadRoadInputs WithDriverFact(GSSelfReadRoadInputs in)
	{
		in.driver_orders_declared_loop = true;
		return in;
	}

	// The other driver fact: the database saying this PART belongs on the declared loop with our
	// own per-draw barriers still doing the ordering. Today that is Turnip on an Adreno 7xx, and
	// nothing else. It claims no ordering, which is the whole difference from the one above.
	constexpr GSSelfReadRoadInputs WithBarrierPreference(GSSelfReadRoadInputs in)
	{
		in.driver_prefers_declared_loop_with_barriers = true;
		return in;
	}
} // namespace

// --- no change off the arm ----------------------------------------------------------------------

TEST(GSSelfReadRoad, TurnipShippedTakesTheCopyRoad)
{
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(TurnipShipped());
	EXPECT_EQ(d.road, GSSelfReadRoad::Copy);
	EXPECT_FALSE(d.texture_barrier);
	EXPECT_FALSE(d.in_tile_read);
	EXPECT_FALSE(d.force_feedback_loop_layout);
	EXPECT_FALSE(d.orders_overlapping_prims);
	EXPECT_FALSE(d.arm_applied);
	EXPECT_FALSE(d.arm_unavailable);
}

TEST(GSSelfReadRoad, TurnipWithBarriersForcedOnKeepsTheDocumentedABRoad)
{
	// OverrideTextureBarriers=1 is the documented way back onto the in-tile road for A/B work and
	// for a driver revision that fixes the read. The declared-loop road must not have taken that away.
	GSSelfReadRoadInputs in = TurnipShipped();
	in.override_texture_barriers = 1;

	const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
	EXPECT_TRUE(d.texture_barrier);
	EXPECT_TRUE(d.in_tile_read);
	EXPECT_EQ(d.road, GSSelfReadRoad::InPassOrdered);
	EXPECT_EQ(d.spelling, GSSelfReadSpelling::InputAttachment);
	EXPECT_FALSE(d.force_feedback_loop_layout);
}

TEST(GSSelfReadRoad, MaliDefaultKeepsTheInTileRead)
{
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(MaliDefault());
	EXPECT_TRUE(d.texture_barrier);
	EXPECT_TRUE(d.in_tile_read);
	EXPECT_EQ(d.road, GSSelfReadRoad::InPassOrdered);
	EXPECT_EQ(d.spelling, GSSelfReadSpelling::InputAttachment);
	EXPECT_FALSE(d.orders_overlapping_prims);
}

TEST(GSSelfReadRoad, DesktopKeepsTheBarrierOrderedLayoutRoad)
{
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(Desktop());
	EXPECT_TRUE(d.texture_barrier);
	EXPECT_FALSE(d.in_tile_read);
	EXPECT_EQ(d.road, GSSelfReadRoad::InPassBarrier);
	EXPECT_EQ(d.spelling, GSSelfReadSpelling::FeedbackLoopLayout);
	EXPECT_FALSE(d.orders_overlapping_prims);
	EXPECT_FALSE(d.force_feedback_loop_layout);
}

TEST(GSSelfReadRoad, BarriersForcedOffIsTheCopyRoadEverywhere)
{
	for (GSSelfReadRoadInputs in : {TurnipShipped(), MaliDefault(), Desktop()})
	{
		in.override_texture_barriers = 0;
		const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
		EXPECT_FALSE(d.texture_barrier);
		EXPECT_FALSE(d.in_tile_read);
		EXPECT_EQ(d.road, GSSelfReadRoad::Copy);
	}
}

// --- the arm ------------------------------------------------------------------------------------

TEST(GSSelfReadRoad, ArmDeclaresTheLoopAndTurnsTheInTileReadOff)
{
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::Declared));
	EXPECT_TRUE(d.arm_applied);
	EXPECT_TRUE(d.texture_barrier);
	EXPECT_TRUE(d.force_feedback_loop_layout);
	EXPECT_EQ(d.spelling, GSSelfReadSpelling::FeedbackLoopLayout);
	EXPECT_EQ(d.road, GSSelfReadRoad::InPassOrdered);
	EXPECT_TRUE(d.orders_overlapping_prims);

	// The in-tile read stays off on purpose. Leaving it on would compile texelFetch into the
	// shader while the render pass skipped its self-dependency and the pipeline carried the
	// rasterization-order blend flag -- two spellings of one read in one binary, which is how the
	// July 2026 arm became unreadable.
	EXPECT_FALSE(d.in_tile_read);
}

TEST(GSSelfReadRoad, ArmTwoDeclaresTheSameLoopAndKeepsTheBarriers)
{
	const GSSelfReadRoadDecision declared =
		DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::Declared));
	const GSSelfReadRoadDecision kept =
		DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::DeclaredKeepBarriers));

	// Everything about the declaration matches; the ordering claim is the whole difference, which
	// is what makes the pair a diagnostic.
	EXPECT_EQ(declared.force_feedback_loop_layout, kept.force_feedback_loop_layout);
	EXPECT_EQ(declared.spelling, kept.spelling);
	EXPECT_EQ(declared.texture_barrier, kept.texture_barrier);
	EXPECT_EQ(declared.in_tile_read, kept.in_tile_read);
	EXPECT_TRUE(declared.orders_overlapping_prims);
	EXPECT_FALSE(kept.orders_overlapping_prims);
	EXPECT_EQ(kept.road, GSSelfReadRoad::InPassBarrier);
}

TEST(GSSelfReadRoad, ArmWithoutTheLayoutExtensionIsInertAndSaysSo)
{
	GSSelfReadRoadInputs in = TurnipShipped();
	in.layout_road_available = false;

	const GSSelfReadRoadDecision d = DecideSelfReadRoad(WithArm(in, GSSelfReadArm::Declared));
	EXPECT_FALSE(d.arm_applied);
	EXPECT_TRUE(d.arm_unavailable);
	EXPECT_EQ(d.road, GSSelfReadRoad::Copy);
	EXPECT_FALSE(d.force_feedback_loop_layout);
}

TEST(GSSelfReadRoad, AnExplicitBarrierOffStillOutranksTheArm)
{
	GSSelfReadRoadInputs in = TurnipShipped();
	in.override_texture_barriers = 0;

	const GSSelfReadRoadDecision d = DecideSelfReadRoad(WithArm(in, GSSelfReadArm::Declared));
	EXPECT_FALSE(d.arm_applied);
	EXPECT_TRUE(d.arm_unavailable);
	EXPECT_FALSE(d.texture_barrier);
}

TEST(GSSelfReadRoad, ArmOffNeverReportsAnythingUnavailable)
{
	for (const GSSelfReadRoadInputs& in : {TurnipShipped(), MaliDefault(), Desktop()})
	{
		const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
		EXPECT_FALSE(d.arm_applied);
		EXPECT_FALSE(d.arm_unavailable);
	}
}

TEST(GSSelfReadRoad, RoadNameNamesBothAxes)
{
	// The device record quotes this string, so it has to distinguish the two spellings of the
	// in-pass read rather than just the road.
	EXPECT_STRNE(GSSelfReadRoadName(DecideSelfReadRoad(MaliDefault())),
		GSSelfReadRoadName(DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::Declared))));
	EXPECT_STRNE(GSSelfReadRoadName(DecideSelfReadRoad(Desktop())),
		GSSelfReadRoadName(DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::Declared))));
	EXPECT_STRNE(GSSelfReadRoadName(DecideSelfReadRoad(TurnipShipped())),
		GSSelfReadRoadName(DecideSelfReadRoad(MaliDefault())));
}

// ---------------------------------------------------------------------------------------------
// The ordering claim is about the DRIVER, not the road.
//
// Declaring a feedback loop buys the layout and the validity relaxation. It does not buy ordering
// between overlapping fragments that sample the attachment they write. Turnip implements that
// ordering anyway (forced sysmem + FLUSH_PER_OVERLAP_AND_OVERWRITE); Honeykrisp advertises the same
// layout extension and has no ordering machinery at all, and moves 70 of 94 corpus cells when the
// claim is made on it.
//
// Note Honeykrisp's inputs are Desktop()'s inputs. That is the point: this is not one odd part, it
// is every device that has the layout extension and no rasterization-order extension -- which is
// most of them, desktop included. They work today because our barriers do the ordering. The claim
// is what removes those barriers, so nothing but an explicit arm may make it.

TEST(GSSelfReadRoad, ArmOffNeverClaimsOrdering)
{
	for (int bits = 0; bits < 16; bits++)
	{
		for (const s8 override_barriers : {s8(-1), s8(0), s8(1)})
		{
			GSSelfReadRoadInputs in;
			in.in_tile_read_available = (bits & 1) != 0;
			in.layout_road_available = (bits & 2) != 0;
			in.roaa_available = (bits & 4) != 0;
			in.rt_self_read_is_broken = (bits & 8) != 0;
			in.override_texture_barriers = override_barriers;

			const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
			EXPECT_FALSE(d.orders_overlapping_prims)
				<< "device bits " << bits << ", override " << int(override_barriers)
				<< ": no combination of extensions earns the ordering claim, because none of them "
				   "promise it";
		}
	}
}

TEST(GSSelfReadRoad, ArmTwoIsArmOneWithoutTheOrderingClaim)
{
	// What makes DeclaredKeepBarriers a usable control: identical in every bit the pass is built from, so a
	// corpus difference between the two arms isolates the ordering and nothing else.
	for (const GSSelfReadRoadInputs& in : {TurnipShipped(), Desktop()})
	{
		const GSSelfReadRoadDecision one = DecideSelfReadRoad(WithArm(in, GSSelfReadArm::Declared));
		const GSSelfReadRoadDecision two =
			DecideSelfReadRoad(WithArm(in, GSSelfReadArm::DeclaredKeepBarriers));

		EXPECT_TRUE(one.orders_overlapping_prims);
		EXPECT_FALSE(two.orders_overlapping_prims);

		EXPECT_EQ(one.spelling, two.spelling);
		EXPECT_EQ(one.texture_barrier, two.texture_barrier);
		EXPECT_EQ(one.in_tile_read, two.in_tile_read);
		EXPECT_EQ(one.force_feedback_loop_layout, two.force_feedback_loop_layout);
		EXPECT_EQ(one.arm_applied, two.arm_applied);
		EXPECT_EQ(one.arm_unavailable, two.arm_unavailable);
	}
}

TEST(GSSelfReadRoad, DesktopShapeTakesTheLayoutSpellingAndOrdersWithBarriers)
{
	// Honeykrisp's shape is this shape. The road is correct here only because the barriers are
	// still being emitted -- which is exactly what the ordering claim would drop.
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(Desktop());
	EXPECT_EQ(d.spelling, GSSelfReadSpelling::FeedbackLoopLayout);
	EXPECT_TRUE(d.texture_barrier);
	EXPECT_FALSE(d.orders_overlapping_prims);
}

// --- the driver fact ------------------------------------------------------------------------------
//
// The road that was measured, reached with no setting touched. What earns it is not an
// extension and not a vendor: it is the driver build saying, in driverInfo, that it is one we
// measured. Everything below is about keeping that narrow -- a device that does not carry the fix
// must come out of this function exactly where it was.

TEST(GSSelfReadRoad, TheDriverFactTakesArmOnesRoadWithNoKeySet)
{
	const GSSelfReadRoadDecision fact = DecideSelfReadRoad(WithDriverFact(TurnipShipped()));
	const GSSelfReadRoadDecision arm1 = DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::Declared));

	// Bit for bit, because GSSelfReadArm::Declared is what was measured and the fact is the claim that
	// measurement licensed. A fact road that differed anywhere would be an unmeasured road.
	EXPECT_EQ(fact.road, arm1.road);
	EXPECT_EQ(fact.spelling, arm1.spelling);
	EXPECT_EQ(fact.texture_barrier, arm1.texture_barrier);
	EXPECT_EQ(fact.in_tile_read, arm1.in_tile_read);
	EXPECT_EQ(fact.force_feedback_loop_layout, arm1.force_feedback_loop_layout);
	EXPECT_EQ(fact.orders_overlapping_prims, arm1.orders_overlapping_prims);
	EXPECT_EQ(fact.loop_declared, arm1.loop_declared);

	EXPECT_EQ(fact.road, GSSelfReadRoad::InPassOrdered);
	EXPECT_TRUE(fact.orders_overlapping_prims);
	EXPECT_TRUE(fact.loop_declared);
}

// The RT-copy workaround is the reason every other Turnip Adreno is on the copy road, and the fact has to
// outrank it or the fixed driver is stuck behind a rule about the broken one.
TEST(GSSelfReadRoad, TheDriverFactOutranksTheRtCopyWorkaround)
{
	const GSSelfReadRoadInputs in = WithDriverFact(TurnipShipped());
	ASSERT_TRUE(in.rt_self_read_is_broken);

	const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
	EXPECT_NE(d.road, GSSelfReadRoad::Copy);
	EXPECT_TRUE(d.texture_barrier);
}

// Nobody asked for an arm, so neither arm diagnostic may fire. arm_unavailable prints an error
// naming a setting the user never set, and arm_applied is what the depth probe used to key on.
TEST(GSSelfReadRoad, TheDriverFactIsNotAnArm)
{
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(WithDriverFact(TurnipShipped()));
	EXPECT_FALSE(d.arm_applied);
	EXPECT_FALSE(d.arm_unavailable);
	EXPECT_TRUE(d.selected_by_driver_fact);
}

// Both levers that stop the arm stop the fact, and they stop it the same way.
TEST(GSSelfReadRoad, TheDriverFactStillLosesToBarriersForcedOff)
{
	GSSelfReadRoadInputs in = WithDriverFact(TurnipShipped());
	in.override_texture_barriers = 0;

	const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
	EXPECT_EQ(d.road, GSSelfReadRoad::Copy);
	EXPECT_FALSE(d.texture_barrier);
	EXPECT_FALSE(d.orders_overlapping_prims);
	EXPECT_FALSE(d.loop_declared);
}

TEST(GSSelfReadRoad, TheDriverFactNeedsTheLayoutExtension)
{
	GSSelfReadRoadInputs in = WithDriverFact(TurnipShipped());
	in.layout_road_available = false;

	// Exactly the answer this device shape gets today, which is the copy road.
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
	const GSSelfReadRoadDecision without = DecideSelfReadRoad([] {
		GSSelfReadRoadInputs base = TurnipShipped();
		base.layout_road_available = false;
		return base;
	}());
	EXPECT_EQ(d.road, without.road);
	EXPECT_EQ(d.spelling, without.spelling);
	EXPECT_EQ(d.texture_barrier, without.texture_barrier);
	EXPECT_EQ(d.orders_overlapping_prims, without.orders_overlapping_prims);
	EXPECT_FALSE(d.loop_declared);
}

// The key still wins where it is set, and DeclaredKeepBarriers is why. It declares the same loop and keeps the
// barriers, so it is the reference picture the ordering claim is measured against; on our own
// driver -- the only one carrying the fact -- it has to stay reachable or there is nothing to
// compare Declared with.
TEST(GSSelfReadRoad, TheKeyStillOutranksTheDriverFact)
{
	const GSSelfReadRoadInputs in = WithDriverFact(TurnipShipped());

	const GSSelfReadRoadDecision two = DecideSelfReadRoad(WithArm(in, GSSelfReadArm::DeclaredKeepBarriers));
	EXPECT_EQ(two.road, GSSelfReadRoad::InPassBarrier);
	EXPECT_FALSE(two.orders_overlapping_prims) << "DeclaredKeepBarriers exists to keep the barriers; the fact must not re-add the claim";
	EXPECT_TRUE(two.arm_applied);
	EXPECT_FALSE(two.selected_by_driver_fact);

	const GSSelfReadRoadDecision one = DecideSelfReadRoad(WithArm(in, GSSelfReadArm::Declared));
	EXPECT_EQ(one.road, GSSelfReadRoad::InPassOrdered);
	EXPECT_TRUE(one.arm_applied);
	EXPECT_FALSE(one.selected_by_driver_fact);
}

// Every other device, with the fact absent -- which is every device that is not running our driver
// build. Same sweep as ArmOffNeverClaimsOrdering, and it is the same guarantee: an extension is
// still never a reason to drop the barriers.
TEST(GSSelfReadRoad, WithoutTheFactNothingChangedAnywhere)
{
	for (int bits = 0; bits < 16; bits++)
	{
		for (const s8 override_barriers : {s8(-1), s8(0), s8(1)})
		{
			GSSelfReadRoadInputs in;
			in.in_tile_read_available = (bits & 1) != 0;
			in.layout_road_available = (bits & 2) != 0;
			in.roaa_available = (bits & 4) != 0;
			in.rt_self_read_is_broken = (bits & 8) != 0;
			in.override_texture_barriers = override_barriers;
			ASSERT_FALSE(in.driver_orders_declared_loop) << "the fact must default to absent";

			const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
			EXPECT_FALSE(d.orders_overlapping_prims)
				<< "device bits " << bits << ", override " << int(override_barriers);
			EXPECT_FALSE(d.loop_declared)
				<< "device bits " << bits << ", override " << int(override_barriers);
			EXPECT_FALSE(d.selected_by_driver_fact)
				<< "device bits " << bits << ", override " << int(override_barriers);
		}
	}
}

// Honeykrisp's shape with the fact set is not a case that can happen -- the fact names a Turnip
// build -- but the function must not have a back door either: what selects the road is the input,
// and on the M2 that input is false, so the M2 is on Desktop()'s answer and stays there.
TEST(GSSelfReadRoad, TheM2ShapeIsUnchangedBecauseItsDriverCarriesNoFact)
{
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(Desktop());
	EXPECT_EQ(d.road, GSSelfReadRoad::InPassBarrier);
	EXPECT_EQ(d.spelling, GSSelfReadSpelling::FeedbackLoopLayout);
	EXPECT_FALSE(d.orders_overlapping_prims);
	EXPECT_FALSE(d.loop_declared);
}

// The banner. A measurement log quotes this line, and the declared road now has two entrances, so the
// two must not print the same phrase -- a record that cannot say what put the machine on the road
// is a record of an unknown configuration.
TEST(GSSelfReadRoad, TheBannerSaysWhichEntranceWasUsed)
{
	const char* by_fact = GSSelfReadRoadName(DecideSelfReadRoad(WithDriverFact(TurnipShipped())));
	const char* by_key =
		GSSelfReadRoadName(DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::Declared)));
	EXPECT_STRNE(by_fact, by_key);
	EXPECT_STRNE(by_fact, GSSelfReadRoadName(DecideSelfReadRoad(Desktop())));
	EXPECT_STRNE(by_fact, GSSelfReadRoadName(DecideSelfReadRoad(TurnipShipped())));

	// Desktop reaches the layout spelling without declaring anything, so its phrase must not gain a
	// reason it did not have.
	EXPECT_STREQ(GSSelfReadRoadName(DecideSelfReadRoad(Desktop())),
		"in-pass, barrier-ordered, declared feedback loop");
}

// --- the barrier-kept preference --------------------------------------------------------------------
//
// The second driver fact, and the one that fixes wrong pixels rather than slow ones. On an Adreno
// 740 the copy road the database puts every Turnip part on draws The Godfather a third wrong
// against software and NASCAR's sky wrong; the declared loop with the barriers kept is correct on
// every scored cell and stable over seven reps, and pays for it only on Splashdown. The barrier-LESS declared road races there, so this fact
// must never reach the ordering claim.

TEST(GSSelfReadRoad, TheBarrierPreferenceTakesArmTwosRoadWithNoKeySet)
{
	const GSSelfReadRoadDecision pref = DecideSelfReadRoad(WithBarrierPreference(TurnipShipped()));
	const GSSelfReadRoadDecision arm2 =
		DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::DeclaredKeepBarriers));

	// Bit for bit, because DeclaredKeepBarriers is the configuration measured on the a740 and the fact is that
	// measurement shipped. A fact road that differed anywhere would be an unmeasured road.
	EXPECT_EQ(pref.road, arm2.road);
	EXPECT_EQ(pref.spelling, arm2.spelling);
	EXPECT_EQ(pref.texture_barrier, arm2.texture_barrier);
	EXPECT_EQ(pref.in_tile_read, arm2.in_tile_read);
	EXPECT_EQ(pref.force_feedback_loop_layout, arm2.force_feedback_loop_layout);
	EXPECT_EQ(pref.orders_overlapping_prims, arm2.orders_overlapping_prims);
	EXPECT_EQ(pref.loop_declared, arm2.loop_declared);

	EXPECT_EQ(pref.road, GSSelfReadRoad::InPassBarrier);
	EXPECT_TRUE(pref.loop_declared);
}

// ⚠️ The bit that separates the two facts. Turnip never emits the sysmem ordering state on a7xx,
// so the barrier-less road there produced up to seven distinct pictures from seven runs on ten of
// sixteen cells. Claiming ordering off this fact would ship that.
TEST(GSSelfReadRoad, TheBarrierPreferenceNeverClaimsOrdering)
{
	EXPECT_FALSE(DecideSelfReadRoad(WithBarrierPreference(TurnipShipped())).orders_overlapping_prims);
	EXPECT_FALSE(DecideSelfReadRoad(WithBarrierPreference(MaliDefault())).orders_overlapping_prims);
	EXPECT_FALSE(DecideSelfReadRoad(WithBarrierPreference(Desktop())).orders_overlapping_prims);

	// Every device shape and every override value, the same sweep the extension guard gets.
	for (int bits = 0; bits < 16; bits++)
	{
		for (const s8 override_barriers : {s8(-1), s8(0), s8(1)})
		{
			GSSelfReadRoadInputs in;
			in.in_tile_read_available = (bits & 1) != 0;
			in.layout_road_available = (bits & 2) != 0;
			in.roaa_available = (bits & 4) != 0;
			in.rt_self_read_is_broken = (bits & 8) != 0;
			in.driver_prefers_declared_loop_with_barriers = true;
			in.override_texture_barriers = override_barriers;

			EXPECT_FALSE(DecideSelfReadRoad(in).orders_overlapping_prims)
				<< "device bits " << bits << ", override " << int(override_barriers);
		}
	}
}

// The workaround is why the a740 is on the copy road today, and the copy road is what draws it
// wrong. The fact has to outrank it or the correct road is unreachable.
TEST(GSSelfReadRoad, TheBarrierPreferenceOutranksTheRtCopyWorkaround)
{
	const GSSelfReadRoadInputs in = WithBarrierPreference(TurnipShipped());
	ASSERT_TRUE(in.rt_self_read_is_broken);

	const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
	EXPECT_NE(d.road, GSSelfReadRoad::Copy);
	EXPECT_TRUE(d.texture_barrier);
}

TEST(GSSelfReadRoad, TheBarrierPreferenceIsNotAnArm)
{
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(WithBarrierPreference(TurnipShipped()));
	EXPECT_FALSE(d.arm_applied);
	EXPECT_FALSE(d.arm_unavailable);
	EXPECT_TRUE(d.selected_by_driver_fact);
}

TEST(GSSelfReadRoad, TheBarrierPreferenceStillLosesToBarriersForcedOff)
{
	GSSelfReadRoadInputs in = WithBarrierPreference(TurnipShipped());
	in.override_texture_barriers = 0;

	const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
	EXPECT_EQ(d.road, GSSelfReadRoad::Copy);
	EXPECT_FALSE(d.texture_barrier);
	EXPECT_FALSE(d.loop_declared);
	EXPECT_FALSE(d.selected_by_driver_fact);
}

// OverrideTextureBarriers=1 is the user's lever back to the in-tile read (Android exposes it), and
// it reaches that road on origin/master. The driver facts are what AUTO picks; an explicit 1 is not
// auto, so on a part carrying either fact it still lands on the in-tile read, bit for bit as it
// does without the fact.
TEST(GSSelfReadRoad, BarriersForcedOnReachTheInTileReadWhateverTheFacts)
{
	GSSelfReadRoadInputs without = TurnipShipped();
	without.override_texture_barriers = 1;
	const GSSelfReadRoadDecision base = DecideSelfReadRoad(without);
	ASSERT_EQ(base.road, GSSelfReadRoad::InPassOrdered);
	ASSERT_EQ(base.spelling, GSSelfReadSpelling::InputAttachment);
	ASSERT_TRUE(base.in_tile_read);

	for (GSSelfReadRoadInputs in : {WithBarrierPreference(TurnipShipped()), WithDriverFact(TurnipShipped())})
	{
		in.override_texture_barriers = 1;
		const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
		EXPECT_EQ(d.road, base.road);
		EXPECT_EQ(d.spelling, base.spelling);
		EXPECT_EQ(d.in_tile_read, base.in_tile_read);
		EXPECT_EQ(d.texture_barrier, base.texture_barrier);
		EXPECT_FALSE(d.force_feedback_loop_layout);
		EXPECT_FALSE(d.orders_overlapping_prims);
		EXPECT_FALSE(d.loop_declared);
		EXPECT_FALSE(d.selected_by_driver_fact);
	}
}

TEST(GSSelfReadRoad, TheBarrierPreferenceNeedsTheLayoutExtension)
{
	GSSelfReadRoadInputs in = WithBarrierPreference(TurnipShipped());
	in.layout_road_available = false;

	GSSelfReadRoadInputs base = TurnipShipped();
	base.layout_road_available = false;

	const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
	const GSSelfReadRoadDecision without = DecideSelfReadRoad(base);
	EXPECT_EQ(d.road, without.road);
	EXPECT_EQ(d.spelling, without.spelling);
	EXPECT_EQ(d.texture_barrier, without.texture_barrier);
	EXPECT_FALSE(d.loop_declared);
	EXPECT_FALSE(d.arm_unavailable) << "nobody asked for an arm, so nothing failed";
}

// The key wins over this fact the same way it wins over the other one. Declared is how the racing
// road got measured on the a740 in the first place, so it has to stay reachable there.
TEST(GSSelfReadRoad, TheKeyStillOutranksTheBarrierPreference)
{
	const GSSelfReadRoadInputs in = WithBarrierPreference(TurnipShipped());

	const GSSelfReadRoadDecision one = DecideSelfReadRoad(WithArm(in, GSSelfReadArm::Declared));
	EXPECT_EQ(one.road, GSSelfReadRoad::InPassOrdered);
	EXPECT_TRUE(one.orders_overlapping_prims);
	EXPECT_TRUE(one.arm_applied);
	EXPECT_FALSE(one.selected_by_driver_fact);

	const GSSelfReadRoadDecision two = DecideSelfReadRoad(WithArm(in, GSSelfReadArm::DeclaredKeepBarriers));
	EXPECT_EQ(two.road, GSSelfReadRoad::InPassBarrier);
	EXPECT_TRUE(two.arm_applied);
	EXPECT_FALSE(two.selected_by_driver_fact);
}

// No part carries both facts -- one is a6xx and the other a7xx -- but the function must not have
// an undefined answer if one ever did. The ordering fact is strictly more: same road, barriers
// dropped.
TEST(GSSelfReadRoad, TheOrderingFactWinsOverTheBarrierPreference)
{
	const GSSelfReadRoadDecision both =
		DecideSelfReadRoad(WithBarrierPreference(WithDriverFact(TurnipShipped())));
	const GSSelfReadRoadDecision ordering_only = DecideSelfReadRoad(WithDriverFact(TurnipShipped()));

	EXPECT_EQ(both.road, ordering_only.road);
	EXPECT_EQ(both.orders_overlapping_prims, ordering_only.orders_overlapping_prims);
	EXPECT_EQ(both.road, GSSelfReadRoad::InPassOrdered);
	EXPECT_TRUE(both.orders_overlapping_prims);
}

// Every device without the preference -- which is every device that is not Turnip on an a7xx.
TEST(GSSelfReadRoad, WithoutThePreferenceNothingChangedAnywhere)
{
	for (int bits = 0; bits < 16; bits++)
	{
		for (const s8 override_barriers : {s8(-1), s8(0), s8(1)})
		{
			GSSelfReadRoadInputs in;
			in.in_tile_read_available = (bits & 1) != 0;
			in.layout_road_available = (bits & 2) != 0;
			in.roaa_available = (bits & 4) != 0;
			in.rt_self_read_is_broken = (bits & 8) != 0;
			in.override_texture_barriers = override_barriers;
			ASSERT_FALSE(in.driver_prefers_declared_loop_with_barriers)
				<< "the preference must default to absent";

			const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
			EXPECT_FALSE(d.loop_declared)
				<< "device bits " << bits << ", override " << int(override_barriers);
			EXPECT_FALSE(d.selected_by_driver_fact)
				<< "device bits " << bits << ", override " << int(override_barriers);
			EXPECT_FALSE(d.force_feedback_loop_layout)
				<< "device bits " << bits << ", override " << int(override_barriers);
		}
	}
}

// The banner. Three entrances onto the declared road now, and a device record that cannot say
// which one it used is a record of an unknown configuration. The two driver facts land on
// different ROADS, so the road name separates them without a third phrase.
TEST(GSSelfReadRoad, TheBannerSeparatesTheBarrierPreferenceFromTheOtherEntrances)
{
	const char* by_preference =
		GSSelfReadRoadName(DecideSelfReadRoad(WithBarrierPreference(TurnipShipped())));

	EXPECT_STREQ(by_preference, "in-pass, barrier-ordered, declared feedback loop (driver fact)");
	EXPECT_STRNE(by_preference,
		GSSelfReadRoadName(DecideSelfReadRoad(WithDriverFact(TurnipShipped()))));
	EXPECT_STRNE(by_preference,
		GSSelfReadRoadName(DecideSelfReadRoad(WithArm(TurnipShipped(), GSSelfReadArm::DeclaredKeepBarriers))));
	// Desktop reaches the same road and the same spelling without declaring anything, so its
	// phrase must not gain a reason it did not have.
	EXPECT_STRNE(by_preference, GSSelfReadRoadName(DecideSelfReadRoad(Desktop())));
	EXPECT_STREQ(GSSelfReadRoadName(DecideSelfReadRoad(Desktop())),
		"in-pass, barrier-ordered, declared feedback loop");
}

// --- the Adreno 8xx parts --------------------------------------------------------------------
//
// The preference reaches the 8xx parts through the driver database, so these tests start from a device
// name and driver id, resolve the profile, and feed its answers into the road decision the way
// GSDeviceVK::CheckFeatures does.
namespace
{
	constexpr u32 kQualcommVendorId = 0x5143u;
	constexpr u32 kQualcommProprietaryId = 8;
	constexpr u32 kMesaTurnipId = 18;

	// Every extension is available whichever driver the profile names, so only the profile's answers
	// decide the road.
	GSSelfReadRoadDecision RoadFromTheDatabase(
		const char* device_name, bool turnip, const char* driver_info = "Mesa 27.0.0-devel")
	{
		MobileDriverContext context;
		context.api = MobileGpuApi::Vulkan;
		context.vendor_id = kQualcommVendorId;
		context.driver_id = turnip ? kMesaTurnipId : kQualcommProprietaryId;
		context.driver_version = turnip ? (27u << 22) : (0x80000000u | (800u << 12) | 46u);
		context.driver_name = turnip ? "turnip Mesa driver" : "Qualcomm Technologies Inc. Adreno Vulkan Driver";
		context.driver_info = driver_info;
		const GpuProfileSelection sel =
			GpuProfileDetector::Resolve("auto", std::string_view(), device_name, context);

		GSSelfReadRoadInputs in;
		in.in_tile_read_available = true;
		in.layout_road_available = true;
		in.roaa_available = true;
		in.rt_self_read_is_broken = sel.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback);
		in.driver_orders_declared_loop = sel.driver.orders_declared_feedback_loop;
		in.driver_prefers_declared_loop_with_barriers = sel.driver.prefers_declared_loop_with_barriers;
		return DecideSelfReadRoad(in);
	}
} // namespace

// Turnip on the Adreno 830 and the other 8xx parts takes the declared loop with our barriers kept and
// takes no copy, with no key set: the road of the 7xx parts, bit for bit.
TEST(GSSelfReadRoad, TurnipOnAdreno8xxTakesTheBarrierKeptDeclaredLoop)
{
	const GSSelfReadRoadDecision a740 = RoadFromTheDatabase("Adreno (TM) 740", true);
	for (const char* device_name : {"Adreno (TM) 830", "Adreno (TM) 830v1", "Adreno (TM) 840", "Adreno (TM) 810"})
	{
		const GSSelfReadRoadDecision d = RoadFromTheDatabase(device_name, true);
		EXPECT_EQ(d.road, GSSelfReadRoad::InPassBarrier) << device_name;
		EXPECT_EQ(d.spelling, GSSelfReadSpelling::FeedbackLoopLayout) << device_name;
		EXPECT_TRUE(d.texture_barrier) << device_name;
		EXPECT_FALSE(d.in_tile_read) << device_name;
		EXPECT_TRUE(d.loop_declared) << device_name;
		EXPECT_TRUE(d.force_feedback_loop_layout) << device_name;
		EXPECT_TRUE(d.selected_by_driver_fact) << device_name;
		// Barriers do the ordering, as on the 7xx parts.
		EXPECT_FALSE(d.orders_overlapping_prims) << device_name;

		EXPECT_EQ(d.road, a740.road) << device_name;
		EXPECT_EQ(d.spelling, a740.spelling) << device_name;
		EXPECT_EQ(d.texture_barrier, a740.texture_barrier) << device_name;
		EXPECT_EQ(d.in_tile_read, a740.in_tile_read) << device_name;
		EXPECT_STREQ(GSSelfReadRoadName(d), GSSelfReadRoadName(a740)) << device_name;
		EXPECT_STREQ(GSSelfReadRoadName(d), "in-pass, barrier-ordered, declared feedback loop (driver fact)")
			<< device_name;
	}
}

// A tagged build on the 830 lands on the same road: no generation claims ordering there.
TEST(GSSelfReadRoad, ATaggedTurnipOnAdreno830TakesTheSameRoad)
{
	const GSSelfReadRoadDecision stock = RoadFromTheDatabase("Adreno (TM) 830v1", true);
	const GSSelfReadRoadDecision tagged =
		RoadFromTheDatabase("Adreno (TM) 830v1", true, "Mesa 27.0.0-devel (git-axfl3-004)");
	EXPECT_EQ(tagged.road, GSSelfReadRoad::InPassBarrier);
	EXPECT_EQ(tagged.road, stock.road);
	EXPECT_EQ(tagged.spelling, stock.spelling);
	EXPECT_EQ(tagged.texture_barrier, stock.texture_barrier);
	EXPECT_FALSE(tagged.orders_overlapping_prims);
}

// The Qualcomm driver on the 830 stays on the copy road even with the loop extensions available: it gets no
// preference from the database, and the copy-road workaround decides.
TEST(GSSelfReadRoad, TheQualcommDriverOnAdreno830StaysOnTheCopyRoad)
{
	const GSSelfReadRoadDecision d = RoadFromTheDatabase("Adreno (TM) 830", false, "");
	EXPECT_EQ(d.road, GSSelfReadRoad::Copy);
	EXPECT_FALSE(d.loop_declared);
	EXPECT_FALSE(d.selected_by_driver_fact);
}

// --- V3DV, and its neighbours off Android ----------------------------------------------------
//
// These start from what a driver reports about itself and go through the device rules, the fetch
// decision and the road decision, wired the way GSDeviceVK::ResolveSelfReadRoad wires them on a
// build that is not Android.
namespace
{
	struct ServedDriver
	{
		const char* name;
		u32 vendor_id;
		u32 driver_id;
		u32 driver_version;
		bool roaa = false;
	};

	constexpr u32 MesaVersion(u32 major, u32 minor, u32 patch)
	{
		return (major << 22) | (minor << 12) | patch;
	}

	constexpr u32 kV3dvId = 19;

	GSSelfReadRoadDecision RoadOffAndroid(const ServedDriver& d, bool fetch_disabled = false)
	{
		MobileDriverContext context;
		context.api = MobileGpuApi::Vulkan;
		context.vendor_id = d.vendor_id;
		context.driver_id = d.driver_id;
		context.driver_version = d.driver_version;
		context.roaa_color_access = d.roaa;
		const GpuProfileSelection sel = GpuProfileDetector::Resolve("auto", std::string_view(), d.name, context);
		const VulkanDeviceRules rules = GpuProfileDetector::ResolveVulkanDeviceRules(sel, context, d.name);

		GSSelfReadRoadInputs in;
		in.layout_road_available = !rules.avoid_feedback_loop_layout;
		in.roaa_available = d.roaa;
		in.rt_self_read_is_broken = sel.driver.UsesWorkaround(DriverWorkaround::UseRenderTargetCopyForFeedback);
		in.in_tile_read_available = DecideVulkanFramebufferFetch(
			{.roaa_available = d.roaa,
				.user_disabled = fetch_disabled,
				.is_mali = d.vendor_id == GpuVendorID::ARM,
				.is_adreno = d.vendor_id == GpuVendorID::Qualcomm,
				.is_broadcom = d.vendor_id == GpuVendorID::Broadcom,
				.broken_destination_read = sel.driver.HasBug(DriverBug::BrokenRoaaDestinationRead),
				.ordered_without_roaa = rules.ordered_input_attachment_read && !in.layout_road_available})
										.enabled;
		return DecideSelfReadRoad(in);
	}
} // namespace

// With and without the rasterization-order extension, which V3DV gained after the tile read.
TEST(GSSelfReadRoad, V3dvReadsInTheTileFromMesa26_3)
{
	for (const u32 version : {MesaVersion(26, 3, 0), MesaVersion(26, 3, 1), MesaVersion(26, 99, 99)})
	{
		for (const bool roaa : {false, true})
		{
			const GSSelfReadRoadDecision d =
				RoadOffAndroid({"V3D 7.1.7.0", GpuVendorID::Broadcom, kV3dvId, version, roaa});
			EXPECT_TRUE(d.in_tile_read) << version << " roaa=" << roaa;
			EXPECT_EQ(d.spelling, GSSelfReadSpelling::InputAttachment) << version << " roaa=" << roaa;
			EXPECT_STREQ(GSSelfReadRoadName(d), "in-pass, driver-ordered, in-tile fetch") << version << " roaa=" << roaa;
		}
	}
}

TEST(GSSelfReadRoad, AnOlderV3dvKeepsItsBarriers)
{
	const GSSelfReadRoadDecision d =
		RoadOffAndroid({"V3D 7.1.7.0", GpuVendorID::Broadcom, kV3dvId, MesaVersion(26, 2, 8)});
	EXPECT_FALSE(d.in_tile_read);
	EXPECT_STREQ(GSSelfReadRoadName(d), "in-pass, barrier-ordered, declared feedback loop");
}

// The extension alone does not earn trust for a Broadcom driver nobody has looked at.
TEST(GSSelfReadRoad, AnotherBroadcomDriverKeepsItsBarriers)
{
	for (const bool roaa : {false, true})
	{
		const GSSelfReadRoadDecision d =
			RoadOffAndroid({"V3D 7.1.7.0", GpuVendorID::Broadcom, 0, MesaVersion(26, 3, 0), roaa});
		EXPECT_FALSE(d.in_tile_read) << "roaa=" << roaa;
		EXPECT_EQ(d.road, GSSelfReadRoad::InPassBarrier) << "roaa=" << roaa;
	}
}

// Disable Framebuffer Fetch puts the barriers back.
TEST(GSSelfReadRoad, TheUserCanTurnTheV3dvTileReadOff)
{
	const GSSelfReadRoadDecision d =
		RoadOffAndroid({"V3D 7.1.7.0", GpuVendorID::Broadcom, kV3dvId, MesaVersion(26, 3, 0)}, true);
	EXPECT_FALSE(d.in_tile_read);
	EXPECT_TRUE(d.texture_barrier);
	EXPECT_STREQ(GSSelfReadRoadName(d), "in-pass, barrier-ordered, input attachment");
}

// The V3DV rule moves no other driver.
TEST(GSSelfReadRoad, OffAndroidEveryOtherDriverKeepsItsRoad)
{
	const struct
	{
		ServedDriver driver;
		const char* road;
	} cases[] = {
		{{"PowerVR C-Series CXTP-48-1536 MC1", GpuVendorID::Imagination, 7, 0x00696bd0u},
			"in-pass, barrier-ordered, input attachment"},
		{{"Mali-G615 MC2", GpuVendorID::ARM, 9, MesaVersion(47, 0, 0), true}, "in-pass, driver-ordered, in-tile fetch"},
		{{"Turnip Adreno (TM) 650", GpuVendorID::Qualcomm, 18, MesaVersion(26, 3, 0), true},
			"copy (clone the target per feedback draw)"},
		{{"Apple M2 Max (G14C B1)", 0x10005u, 26, MesaVersion(26, 3, 0)},
			"in-pass, barrier-ordered, declared feedback loop"},
		{{"AMD Radeon RX 7900 XTX (RADV NAVI31)", GpuVendorID::AMD, 3, MesaVersion(26, 3, 0)},
			"in-pass, barrier-ordered, declared feedback loop"},
	};
	for (const auto& c : cases)
		EXPECT_STREQ(GSSelfReadRoadName(RoadOffAndroid(c.driver)), c.road) << c.driver.name;
}

// --- the experiment arm is a harness global, not a setting ---------------------------------------
//
// It used to load from EmuCore/GS/DeclareAttachmentFeedbackLoop and DeclareDepthFeedbackLoop,
// per-game included. Arm 1 on NVIDIA or AMD drops the barriers and breaks blending, so neither may
// be reachable from an INI. The options struct has no such members, and the harness overrides the
// runner sets default to the shipped decision.

template <typename T>
concept HasColourArmSetting = requires(T t) { t.DeclareAttachmentFeedbackLoop; };
template <typename T>
concept HasDepthArmSetting = requires(T t) { t.DeclareDepthFeedbackLoop; };
static_assert(!HasColourArmSetting<Pcsx2Config::GSOptions>);
static_assert(!HasDepthArmSetting<Pcsx2Config::GSOptions>);

TEST(GSSelfReadRoad, AAA_TheHarnessArmDefaultsOff)
{
	EXPECT_EQ(g_gs_measurement_overrides.self_read_arm, GSSelfReadArm::Off);
	EXPECT_FALSE(g_gs_measurement_overrides.declare_depth_loop);
	EXPECT_FALSE(g_gs_measurement_overrides.Any());

	// Fed through unchanged, desktop Vulkan gets origin/master's road: barriers, the layout
	// spelling, nothing declared.
	GSSelfReadRoadInputs in = Desktop();
	in.arm = static_cast<u8>(g_gs_measurement_overrides.self_read_arm);
	const GSSelfReadRoadDecision d = DecideSelfReadRoad(in);
	EXPECT_EQ(d.road, GSSelfReadRoad::InPassBarrier);
	EXPECT_FALSE(d.loop_declared);
	EXPECT_FALSE(d.orders_overlapping_prims);
}
