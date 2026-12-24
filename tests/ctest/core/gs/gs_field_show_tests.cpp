// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// When a field is shown (GS/GSFieldShow.h): at its packet in a game that swaps buffers, after the copy in a game that
// copies each picture into the one buffer on show. The rule by itself, then the GS parser feeding it.

#include "gs_hw_draw_harness.h"
#include "gs_write_stamp_drivers.h"

#include "GS/GSFieldShow.h"

#include <gtest/gtest.h>

namespace
{
	using namespace GSHWDrawHarness;
	using Pages = GSFieldShow::Pages;

	// 512x448 in 32 bits: 8 pages across, 14 down.
	constexpr Pages BUFFER_A = {0, 111};
	constexpr Pages BUFFER_B = {112, 223};
	constexpr Pages ELSEWHERE = {224, 335};

	bool Packet1(GSFieldShow& show, const Pages& shown, u32 field = 0)
	{
		return show.OnPacket(field, &shown, 1, false, true);
	}

	// A packet as GS.cpp handles it: the field before is shown if it still has to be, the new one now if it can be.
	// Returns the number of shows.
	int Field(GSFieldShow& show, const Pages& shown)
	{
		int shows = 0;
		if (show.IsDue())
		{
			show.Take();
			shows++;
		}
		if (Packet1(show, shown))
		{
			show.Take();
			shows++;
		}
		return shows;
	}

	// A provisional field whose vblank handler changed a display register after the packet: from here on the handler is known
	// to do so, and the provisional fields of the next eight packets wait for their vblank end. Its shows are taken.
	void AmendedField(GSFieldShow& show, const Pages& shown, u32 field = 0)
	{
		if (show.OnPacket(field, &shown, 1, false, true, true))
			show.Take();
		if (show.OnRegisters(field, &shown, 1, true, true, PSMCT32))
			show.Take();
		if (show.IsDue())
			show.Take();
	}

	// A show object that has seen the game copy a whole picture into BUFFER_A.
	GSFieldShow CopyingGame()
	{
		GSFieldShow show;
		Field(show, BUFFER_A);
		show.OnDraw(BUFFER_A, true, true, false);
		show.OnDraw(ELSEWHERE, true, true, false);
		EXPECT_TRUE(show.IsDue()); // the copy came after the show
		show.Take();
		return show;
	}
} // namespace

TEST(GSFieldShow, ASwapIsShownAtThePacket)
{
	GSFieldShow show;
	for (int i = 0; i < 4; i++)
	{
		EXPECT_TRUE(Packet1(show, (i & 1) ? BUFFER_B : BUFFER_A));
		EXPECT_TRUE(show.Take().new_picture);
		EXPECT_FALSE(show.OnDraw((i & 1) ? BUFFER_A : BUFFER_B, true, true, false));
		EXPECT_FALSE(show.IsDue());
	}
}

TEST(GSFieldShow, ARepeatedSwapBufferIsShownAtThePacketAndIsNotNew)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	EXPECT_TRUE(Packet1(show, BUFFER_A));
	EXPECT_FALSE(show.Take().new_picture);
}

TEST(GSFieldShow, ACopyIsShownBeforeTheNextDrawElsewhere)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, BUFFER_A, 1));
	EXPECT_FALSE(show.OnDraw(BUFFER_A, true, true, false));
	EXPECT_TRUE(show.OnDraw(ELSEWHERE, true, true, false));
	const GSFieldShow::Field field = show.Take();
	EXPECT_EQ(field.field, 1u);
	EXPECT_TRUE(field.new_picture);
	// Once a field.
	EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
	EXPECT_FALSE(show.IsDue());
}

// The vblank handler turns a circuit off, clears the buffer that was on show, and swaps, with the clear between the
// writes. The packet went at the clear, with no new picture: the field waits for the vblank end and is shown with the
// swap, and the clear is not drawing over what is shown.
TEST(GSFieldShow, AProvisionalFieldIsShownWithTheRegistersOfTheVblankEnd)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	AmendedField(show, BUFFER_A);
	EXPECT_FALSE(show.OnPacket(0, &BUFFER_A, 1, true, true, true));
	EXPECT_TRUE(show.IsProvisional());
	EXPECT_FALSE(show.OnDrawOf(BUFFER_A, 0, PSMCT32, PSMCT32, false, false));
	EXPECT_FALSE(show.OnPacketEnd());
	EXPECT_TRUE(show.OnRegisters(0, &BUFFER_B, 1, true, true, PSMCT32));
	EXPECT_FALSE(show.IsProvisional());
	const GSFieldShow::Field field = show.Take();
	EXPECT_TRUE(field.new_picture);
	EXPECT_TRUE(field.registers_changed);

	// The next field has the same registers and nothing new: a duplicate.
	EXPECT_TRUE(Packet1(show, BUFFER_B));
	EXPECT_FALSE(show.Take().new_picture);
}

// A change of registers alone, with nothing written after the packet, is shown when the vblank ends.
TEST(GSFieldShow, AProvisionalFieldWithoutANewPictureIsShownAtTheVblankEnd)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	AmendedField(show, BUFFER_A);
	EXPECT_FALSE(show.OnPacket(0, &BUFFER_A, 1, true, true, true));
	EXPECT_TRUE(show.OnRegisters(0, &BUFFER_A, 1, true, false, PSMCT32));
	const GSFieldShow::Field field = show.Take();
	EXPECT_FALSE(field.new_picture);
	EXPECT_TRUE(field.registers_changed);
}

// A swap before the data: the field is shown at its packet, as any other, and the vblank end changes nothing.
TEST(GSFieldShow, AProvisionalFieldWithANewPictureIsShownAtThePacket)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	EXPECT_TRUE(show.OnPacket(0, &BUFFER_B, 1, true, true, true));
	EXPECT_TRUE(show.Take().new_picture);
	EXPECT_FALSE(show.OnDrawOf(BUFFER_A, 0, PSMCT32, PSMCT32, true, false));
	EXPECT_FALSE(show.OnRegisters(0, &BUFFER_B, 1, true, false, PSMCT32));
	EXPECT_FALSE(show.IsDue());
}

// Shown at its packet with a new buffer, then the vblank handler put another one on show: the field is shown again, with
// what it has when the vblank ends.
TEST(GSFieldShow, AFieldShownBeforeItsVblankEndIsShownAgainWithItsRegisters)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	EXPECT_TRUE(show.OnPacket(1, &BUFFER_B, 1, true, true, true));
	show.Take();
	EXPECT_FALSE(show.OnDrawOf(BUFFER_A, 0, PSMCT32, PSMCT32, true, false));
	EXPECT_TRUE(show.OnRegisters(1, &ELSEWHERE, 1, true, true, PSMCT32));
	const GSFieldShow::Field field = show.Take();
	EXPECT_EQ(field.field, 1u);
	EXPECT_TRUE(field.new_picture);
	EXPECT_FALSE(show.IsDue());
}

// Shown at its packet with a new buffer, then the handler wrote another register: the field is shown again with it, and
// as no new picture, since the buffer is the one it was shown with and nothing was drawn into it.
TEST(GSFieldShow, AFieldShownBeforeItsVblankEndIsNoNewPictureWhenShownAgainWithTheSameBuffer)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	EXPECT_TRUE(show.OnPacket(1, &BUFFER_B, 1, true, true, true));
	EXPECT_TRUE(show.Take().new_picture);
	EXPECT_FALSE(show.OnDrawOf(BUFFER_A, 0, PSMCT32, PSMCT32, true, false));
	EXPECT_TRUE(show.OnRegisters(1, &BUFFER_B, 1, true, true, PSMCT32));
	const GSFieldShow::Field field = show.Take();
	EXPECT_FALSE(field.new_picture);
	EXPECT_TRUE(field.registers_changed);
	EXPECT_FALSE(show.IsDue());
}

// The swap after the packet changed the FIELD the picture goes with: the field is shown with the one of the vblank end.
TEST(GSFieldShow, AProvisionalFieldIsShownWithTheFieldOfItsVblankEnd)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	AmendedField(show, BUFFER_A);
	EXPECT_FALSE(show.OnPacket(0, &BUFFER_A, 1, true, true, true));
	EXPECT_TRUE(show.OnRegisters(1, &BUFFER_B, 1, true, true, PSMCT32));
	EXPECT_EQ(show.Take().field, 1u);
}

// The handler clears the buffer on show with a textured draw before it swaps: judged against the packet's buffer, that
// looks like a complete copy, but the field is not shown before the vblank end, and then once, with the swap.
TEST(GSFieldShow, ACopyIntoTheBufferAProvisionalPacketShowsWaitsForTheVblankEnd)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	AmendedField(show, BUFFER_A);
	EXPECT_FALSE(show.OnPacket(0, &BUFFER_A, 1, true, true, true));
	EXPECT_FALSE(show.OnDrawOf(BUFFER_A, 0, PSMCT32, PSMCT32, true, false));
	EXPECT_FALSE(show.OnPacketEnd());
	EXPECT_FALSE(show.OnDrawOf(ELSEWHERE, 0, PSMCT32, PSMCT32, true, false));
	EXPECT_TRUE(show.OnRegisters(0, &BUFFER_B, 1, true, true, PSMCT32));
	EXPECT_TRUE(show.Take().new_picture);
	EXPECT_FALSE(show.IsDue());
}

// A copy game's copy is complete inside the vblank, after the handler changed a display register: the field is shown
// when the vblank ends.
TEST(GSFieldShow, ACopyCompleteWhileProvisionalIsShownAtTheVblankEnd)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	AmendedField(show, BUFFER_A);
	show.OnDraw(BUFFER_A, true, true, false);
	show.OnDraw(ELSEWHERE, true, true, false);
	if (show.IsDue())
		show.Take();
	EXPECT_FALSE(show.OnPacket(1, &BUFFER_A, 1, false, true, true));
	EXPECT_FALSE(show.OnDrawOf(BUFFER_A, 0, PSMCT32, PSMCT32, true, false));
	EXPECT_FALSE(show.OnPacketEnd());
	EXPECT_TRUE(show.OnRegisters(1, &BUFFER_A, 1, false, false, PSMCT32));
	EXPECT_TRUE(show.Take().new_picture);
}

// The shown buffer does not start at page 0. In a field after the first, a textured draw into its last pages alone is not
// a copy of the whole picture.
TEST(GSFieldShow, ADrawIntoTheEndOfABufferNotAtPageZeroIsNoCopy)
{
	GSFieldShow show;
	Field(show, BUFFER_B);
	show.OnDraw(BUFFER_B, true, true, false);
	show.OnDraw(ELSEWHERE, true, true, false);
	EXPECT_TRUE(show.IsDue());
	show.Take();
	EXPECT_FALSE(Packet1(show, BUFFER_B, 1));
	EXPECT_FALSE(show.OnDraw({BUFFER_B.last - 7, BUFFER_B.last}, true, true, false));
	EXPECT_FALSE(show.OnPacketEnd());
	EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
	EXPECT_TRUE(show.IsDue());
}

// The same with no display register changed when the packet went: the handler has left the display as it was, and the
// field is shown when its copy is complete, as one whose packet went before the vblank. The vblank end with the same
// registers shows nothing more.
TEST(GSFieldShow, ACopyCompleteWhileProvisionalWithNothingChangedIsShownAtItsPacketEnd)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(show.OnPacket(1, &BUFFER_A, 1, false, true, true));
	EXPECT_FALSE(show.OnDrawOf(BUFFER_A, 0, PSMCT32, PSMCT32, true, false));
	EXPECT_TRUE(show.OnPacketEnd());
	const GSFieldShow::Field field = show.Take();
	EXPECT_EQ(field.field, 1u);
	EXPECT_TRUE(field.new_picture);
	EXPECT_FALSE(show.OnRegisters(1, &BUFFER_A, 1, false, false, PSMCT32));
	EXPECT_FALSE(show.IsDue());
}

// The handler changed the display after its data once and then leaves it alone: the provisional fields of the seven
// packets after the amend wait for their vblank end, and the eighth is shown at its packet again.
TEST(GSFieldShow, TheHoldEndsEightPacketsAfterTheLastAmend)
{
	GSFieldShow show;
	Field(show, BUFFER_B);
	AmendedField(show, BUFFER_B);
	for (u32 i = 1; i < 8; i++)
	{
		EXPECT_FALSE(show.OnPacket(i & 1, &BUFFER_B, 1, false, true, true)) << i;
		EXPECT_TRUE(show.OnRegisters(i & 1, &BUFFER_B, 1, false, false, PSMCT32)) << i;
		EXPECT_EQ(show.Take().field, i & 1) << i;
	}
	EXPECT_TRUE(show.OnPacket(0, &BUFFER_B, 1, false, true, true));
	show.Take();
	EXPECT_FALSE(show.OnRegisters(0, &BUFFER_B, 1, false, false, PSMCT32));
	EXPECT_FALSE(show.IsDue());
}

// A handler that changes the display after its data every few fields. Within seven fields of an amend the next amend is
// waited for and its field shown once. Eight fields or more apart, each amended field is shown at its packet with the
// registers of the field before and again at its vblank end, and the seven fields after it wait for nothing.
TEST(GSFieldShow, AnAmendEighthFieldOrRarerIsShownTwice)
{
	for (const u32 period : {7u, 8u, 9u})
	{
		SCOPED_TRACE(period);
		GSFieldShow show;
		Field(show, BUFFER_A);
		AmendedField(show, BUFFER_A);
		for (u32 i = 1; i <= period * 3; i++)
		{
			const bool amended = (i % period) == 0;
			int shows = 0;
			if (show.OnPacket(i & 1, &BUFFER_A, 1, false, true, true))
			{
				show.Take();
				shows++;
			}
			const int at_packet = shows;
			if (show.OnRegisters(i & 1, &BUFFER_A, 1, amended, amended, PSMCT32))
			{
				EXPECT_FALSE(show.Take().new_picture) << i;
				shows++;
			}
			EXPECT_FALSE(show.IsDue()) << i;
			// Packets since the last amend: i % period, or the whole period at an amend.
			const bool waited = amended ? period < 8 : (i % period) < 8;
			EXPECT_EQ(at_packet, waited ? 0 : 1) << i;
			EXPECT_EQ(shows, (amended && period >= 8) ? 2 : 1) << i;
		}
	}
}

// A packet sent before the vblank is a field like any other: it counts towards the eight.
TEST(GSFieldShow, PacketsBeforeTheVblankCountTowardsTheHold)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	AmendedField(show, BUFFER_A);
	for (u32 i = 1; i < 8; i++)
	{
		EXPECT_TRUE(show.OnPacket(i & 1, &BUFFER_A, 1, false, true)) << i;
		show.Take();
	}
	EXPECT_TRUE(show.OnPacket(0, &BUFFER_A, 1, false, true, true));
	show.Take();
	EXPECT_FALSE(show.OnRegisters(0, &BUFFER_A, 1, false, false, PSMCT32));
}

// A load starts the game afresh: nothing is known of its handler, and its first provisional field is shown at its packet.
TEST(GSFieldShow, ALoadForgetsTheAmend)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	AmendedField(show, BUFFER_A);
	EXPECT_FALSE(show.OnPacket(1, &BUFFER_A, 1, false, true, true));
	show.Reset();
	Field(show, BUFFER_A);
	EXPECT_TRUE(show.OnPacket(1, &BUFFER_A, 1, false, true, true));
	show.Take();
	EXPECT_FALSE(show.OnRegisters(1, &BUFFER_A, 1, false, false, PSMCT32));
}

// Shown at its copy's packet end, then the handler changed a register after the packet: shown again, and not as a new
// picture, since nothing was drawn after the first show.
TEST(GSFieldShow, ACopyShownEarlyAndAmendedIsNoNewPictureTheSecondTime)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(show.OnPacket(1, &BUFFER_A, 1, false, true, true));
	EXPECT_FALSE(show.OnDrawOf(BUFFER_A, 0, PSMCT32, PSMCT32, true, false));
	EXPECT_TRUE(show.OnPacketEnd());
	EXPECT_TRUE(show.Take().new_picture);
	EXPECT_TRUE(show.OnRegisters(1, &BUFFER_A, 1, true, true, PSMCT32));
	const GSFieldShow::Field field = show.Take();
	EXPECT_FALSE(field.new_picture);
	EXPECT_TRUE(field.registers_changed);
}

TEST(GSFieldShow, ACopyIsShownWhenNothingMoreIsQueued)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	EXPECT_FALSE(show.OnPacketEnd());
	show.OnDraw(BUFFER_A, true, true, false);
	EXPECT_TRUE(show.OnPacketEnd());
}

// One of our games copies in 14 strips, each with a frame base of its own.
TEST(GSFieldShow, ACopyInStripsIsShownAfterTheLastOne)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	for (int strip = 0; strip < 14; strip++)
	{
		EXPECT_FALSE(show.OnDraw({strip * 8, strip * 8 + 7}, true, true, false));
		EXPECT_EQ(show.OnPacketEnd(), strip == 13);
	}
	EXPECT_TRUE(show.OnDraw(ELSEWHERE, true, true, false));
}

TEST(GSFieldShow, PartOfAPictureIsNotShownBeforeTheNextPacket)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	show.OnDraw({0, 55}, true, true, false);
	EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
	EXPECT_FALSE(show.OnPacketEnd());
	EXPECT_TRUE(show.IsDue());
	EXPECT_TRUE(show.Take().new_picture);
}

TEST(GSFieldShow, AFieldWithoutACopyWaitsForTheNextPacketAndIsNotNew)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, BUFFER_A, 1));
	EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
	EXPECT_FALSE(show.OnPacketEnd());
	EXPECT_TRUE(show.IsDue());
	const GSFieldShow::Field field = show.Take();
	EXPECT_EQ(field.field, 1u);
	EXPECT_FALSE(field.new_picture);
	// The game still copies.
	EXPECT_FALSE(Packet1(show, BUFFER_A, 0));
}

TEST(GSFieldShow, AlphaWrittenAfterASwapIsNoCopy)
{
	GSFieldShow show;
	for (int i = 0; i < 4; i++)
	{
		const Pages& shown = (i & 1) ? BUFFER_B : BUFFER_A;
		EXPECT_TRUE(Packet1(show, shown));
		show.Take();
		EXPECT_FALSE(show.OnDraw(shown, false, true, false));
		EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
		EXPECT_FALSE(show.IsDue());
	}
}

TEST(GSFieldShow, AnotherOffsetIntoTheSameBufferIsNoSwap)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, {8, 119}));
	show.Take();
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	EXPECT_FALSE(show.Take().new_picture);
}

TEST(GSFieldShow, AGameThatStopsCopyingAndSwapsIsShownAtThePacketAgain)
{
	GSFieldShow show = CopyingGame();
	EXPECT_EQ(Field(show, BUFFER_A), 0);
	// The first swaps: one show a field, the first a field late.
	EXPECT_EQ(Field(show, BUFFER_B), 2);
	EXPECT_EQ(Field(show, BUFFER_A), 1);
}

// The second copy of a field is shown too, with the next packet.
TEST(GSFieldShow, TwoCopiesInAFieldAreBothShown)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	show.OnDraw(BUFFER_A, true, true, false);
	EXPECT_TRUE(show.OnDraw(ELSEWHERE, true, true, false));
	show.Take();
	show.OnDraw(BUFFER_A, true, true, false);
	EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
	EXPECT_TRUE(show.IsDue());
	EXPECT_TRUE(show.Take().new_picture);
	// And is no reason to distrust the next one.
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	show.OnDraw(BUFFER_A, true, true, false);
	EXPECT_TRUE(show.OnDraw(ELSEWHERE, true, true, false));
}

// A game that goes on drawing over the copy: its fields wait for the next packet.
TEST(GSFieldShow, DrawingAfterTheCopyMakesTheFieldsWait)
{
	GSFieldShow show = CopyingGame();
	for (int i = 0; i < 5; i++)
	{
		EXPECT_FALSE(Packet1(show, BUFFER_A));
		show.OnDraw(BUFFER_A, true, true, false);
		const bool shown = show.OnDraw(ELSEWHERE, true, true, false);
		EXPECT_EQ(shown, i == 0);
		if (shown)
			show.Take();
		show.OnDraw({100, 101}, true, true, false);
		EXPECT_TRUE(show.IsDue());
		EXPECT_TRUE(show.Take().new_picture);
	}
}

// It goes on for as long as the game does: whether a copy is found before what is drawn over it is a matter of timing.
// Fields without a draw elsewhere after the copy say nothing either way.
TEST(GSFieldShow, TheFieldsWaitUntilTheGameSwaps)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	show.OnDraw(BUFFER_A, true, true, false);
	EXPECT_TRUE(show.OnPacketEnd());
	show.Take();
	show.OnDraw({100, 101}, true, true, false);
	for (int i = 0; i < 1000; i++)
	{
		ASSERT_TRUE(show.IsDue());
		show.Take();
		ASSERT_FALSE(Packet1(show, BUFFER_A));
		show.OnDraw(BUFFER_A, true, true, false);
		ASSERT_FALSE(show.OnPacketEnd()) << i;
	}

	// Two swaps and a copy: a game that copies again is taken for another one.
	Field(show, BUFFER_B);
	Field(show, BUFFER_A);
	show.OnDraw(BUFFER_A, true, true, false);
	Field(show, BUFFER_A);
	show.OnDraw(BUFFER_A, true, true, false);
	EXPECT_TRUE(show.OnPacketEnd());
}

// The game stops drawing over its copies: a field in which it drew elsewhere after the copy and nothing over it.
TEST(GSFieldShow, TheFieldsWaitNoLongerOnceACopyIsLeftAlone)
{
	GSFieldShow show = CopyingGame();
	for (int i = 0; i < 2; i++) // drawn over in two fields
	{
		EXPECT_FALSE(Packet1(show, BUFFER_A));
		show.OnDraw(BUFFER_A, true, true, false);
		show.OnPacketEnd();
		show.OnDraw({100, 101}, true, true, false);
		if (show.IsDue())
			show.Take();
	}
	for (const bool drawn_over : {true, false})
	{
		SCOPED_TRACE(drawn_over);
		EXPECT_FALSE(Packet1(show, BUFFER_A));
		show.OnDraw(BUFFER_A, true, true, false);
		EXPECT_FALSE(show.OnPacketEnd());
		EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
		if (drawn_over)
			show.OnDraw({100, 101}, true, true, false);
		EXPECT_TRUE(show.IsDue());
		show.Take();
	}
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	show.OnDraw(BUFFER_A, true, true, false);
	EXPECT_TRUE(show.OnPacketEnd());
}

// A game that draws its picture right into the buffer on show, in layers that each cover it.
TEST(GSFieldShow, WholeLayersInEveryFieldMakeTheFieldsWait)
{
	GSFieldShow show = CopyingGame();
	for (int i = 0; i < 6; i++)
	{
		EXPECT_FALSE(Packet1(show, BUFFER_A));
		show.OnDraw(BUFFER_A, true, true, false);
		const bool shown = show.OnPacketEnd();
		EXPECT_EQ(shown, i < 2);
		if (shown)
			show.Take();
		show.OnDraw(BUFFER_A, true, true, false);
		EXPECT_FALSE(show.OnPacketEnd() && i >= 2);
		EXPECT_TRUE(show.IsDue());
		show.Take();
	}
}

TEST(GSFieldShow, AFlatFillIsNoCopy)
{
	GSFieldShow show = CopyingGame();
	EXPECT_FALSE(Packet1(show, BUFFER_A));
	show.OnDraw(BUFFER_A, true, false, false);
	EXPECT_FALSE(show.OnPacketEnd());
	EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
	EXPECT_TRUE(show.IsDue());
	EXPECT_TRUE(show.Take().new_picture);
}

TEST(GSFieldShow, AnUploadIntoTheShownBufferWaitsForTheNextPacket)
{
	GSFieldShow show;
	Field(show, BUFFER_A);
	show.OnTransfer(BUFFER_A);
	EXPECT_EQ(Field(show, BUFFER_A), 1);
	show.OnTransfer(BUFFER_A);
	EXPECT_FALSE(show.OnPacketEnd());
	EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
	EXPECT_TRUE(show.IsDue());
	EXPECT_TRUE(show.Take().new_picture);
}

TEST(GSFieldShow, EveryFieldIsShownAtItsPacketWhereNoneMayWait)
{
	GSFieldShow show = CopyingGame();
	for (int i = 0; i < 3; i++)
	{
		EXPECT_TRUE(show.OnPacket(0, &BUFFER_A, 1, false, false));
		EXPECT_EQ(show.Take().new_picture, i > 0);
		show.OnDraw(BUFFER_A, true, true, false);
		EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
		EXPECT_FALSE(show.OnPacketEnd());
		EXPECT_FALSE(show.IsDue());
	}
}

TEST(GSFieldShow, AScreenThatIsOffIsShownAtThePacket)
{
	GSFieldShow show = CopyingGame();
	EXPECT_TRUE(show.OnPacket(0, nullptr, 0, true, true));
	EXPECT_TRUE(show.Take().new_picture);
	EXPECT_TRUE(show.OnPacket(0, nullptr, 0, false, true));
	EXPECT_FALSE(show.Take().new_picture);
}

// The packet went before the game's swap: the next picture is drawn into the buffer the packet has on show.
TEST(GSFieldShow, DrawingAfterALateSwapIsNoCopy)
{
	for (const bool copied_before : {false, true})
	{
		SCOPED_TRACE(copied_before);
		GSFieldShow show;
		Field(show, BUFFER_A);
		if (copied_before)
			show = CopyingGame();
		if (Packet1(show, BUFFER_A))
			show.Take();
		if (show.IsDue())
			EXPECT_FALSE(show.Take().new_picture);
		show.OnLateSwap();
		show.OnDraw(BUFFER_A, true, true, false);
		EXPECT_FALSE(show.OnDraw(ELSEWHERE, true, true, false));
		EXPECT_FALSE(show.OnPacketEnd());
		EXPECT_FALSE(show.IsDue());
		// The next packet has the swap.
		EXPECT_TRUE(Packet1(show, BUFFER_B));
		EXPECT_TRUE(show.Take().new_picture);
	}
}

TEST(GSFieldShow, WrapsAroundTheEndOfMemory)
{
	GSFieldShow show;
	const Pages high = {448, 559};
	Field(show, high);
	show.OnTransfer({0, 7}); // pages 512 to 519
	EXPECT_TRUE(show.IsDue());
}

TEST(GSFieldShow, WhatCountsAsColour)
{
	// 32 bits on 32 bits: everything but alpha.
	EXPECT_TRUE(GSFieldShow::WritesShownColour(0x00000000, PSMCT32, PSMCT32));
	EXPECT_TRUE(GSFieldShow::WritesShownColour(0xFF000000, PSMCT32, PSMCT24));
	EXPECT_FALSE(GSFieldShow::WritesShownColour(0x00FFFFFF, PSMCT32, PSMCT32));
	// Alpha reached through a 16 bit view of a 32 bit buffer.
	EXPECT_FALSE(GSFieldShow::WritesShownColour(0x00003FFF, PSMCT16, PSMCT32));
	EXPECT_TRUE(GSFieldShow::WritesShownColour(0x00000000, PSMCT16, PSMCT32));
	// 16 bits on 16 bits: the low bits of a channel are not stored.
	EXPECT_TRUE(GSFieldShow::WritesShownColour(0x00000000, PSMCT16S, PSMCT16S));
	EXPECT_FALSE(GSFieldShow::WritesShownColour(0x00F8F8F8, PSMCT16, PSMCT16));
}

namespace
{
	// Logs each show with the number of draws that ran before it.
	class ShowRenderer final : public GSRendererHW
	{
	public:
		struct Show
		{
			u32 field;
			bool new_picture;
			u64 draws;
			GSVector4i framebuffer;
			u32 scanmask;
			bool offset_changed; // what automatic deinterlacing takes for a game that deinterlaces
		};

		void ShowField(const GSFieldShow::Field& show) override
		{
			GSVector4i& r = PCRTCDisplays.PCRTCDisplays[1].framebufferRect;
			const GSState::GSPCRTCRegs::PCRTCDisplay& d = PCRTCDisplays.PCRTCDisplays[0];
			m_shows.push_back({show.field, show.new_picture, s_n - m_shows.size(), r, m_scanmask_used, d.prevFramebufferOffsets.y != d.framebufferOffsets.y});
			// What a merge does to the state it reads. It counts as a draw.
			s_n++;
			r = r - r.xyxy();
			if (m_scanmask_used)
				m_scanmask_used--;
		}

		std::vector<Show> m_shows;
	};

	// The parameter: whether the GS thread is split, with the draws on a thread of their own.
	class GSFieldShowStream : public Fixture, public ::testing::WithParamInterface<bool>
	{
	protected:
		void TearDown() override
		{
			g_gs_front.reset();
			Fixture::TearDown();
		}

		void BringUpStream()
		{
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.BackThread = GetParam();
			GSConfig.BackThreadResolved = GetParam();
			auto device = std::make_unique<CaptureDevice>();
			device->m_api = GetParam() ? RenderAPI::Vulkan : RenderAPI::None;
			m_device = device.get();
			g_gs_device = std::move(device);
			ASSERT_TRUE(g_gs_device->Create(GSVSyncMode::Disabled, false));

			m_priv_regs = std::make_unique<GSPrivRegSet>();
			std::memset(m_priv_regs.get(), 0, sizeof(GSPrivRegSet));
			// NTSC, interlaced, 640x448 in FRAME mode, circuit 2.
			m_priv_regs->SMODE1.CMOD = 2;
			m_priv_regs->SMODE1.LC = 32;
			m_priv_regs->SMODE2.INT = 1;
			m_priv_regs->SYNCV.VFP = 1;
			m_priv_regs->PMODE.EN2 = 1;
			m_priv_regs->DISP[1].DISPFB.FBW = 10;
			m_priv_regs->DISP[1].DISPLAY.MAGH = 3;
			m_priv_regs->DISP[1].DISPLAY.DW = 2559;
			m_priv_regs->DISP[1].DISPLAY.DH = 447;

			auto renderer = std::make_unique<ShowRenderer>();
			m_renderer = renderer.get();
			g_gs_renderer = std::move(renderer);
			g_gs_renderer->SetRegsMem(reinterpret_cast<u8*>(m_priv_regs.get()));
			g_gs_renderer->ResetPCRTC();
			ASSERT_EQ(g_gs_renderer->IsBackThreadRunning(), GetParam());
			if (GetParam())
			{
				g_gs_front = std::make_unique<GSFrontState>(m_renderer);
				g_gs_front->SetRegsMem(reinterpret_cast<u8*>(m_priv_regs.get()));
				g_gs_front->ResetPCRTC();
			}
			GSreset(true);
		}

		// As the MTGS thread does it, with CSR's FIELD in the registers. A provisional packet went with the game's data
		// inside the vblank.
		void Vsync(u32 field, u32 fbp, bool provisional = false)
		{
			GSFinishField();
			m_priv_regs->DISP[1].DISPFB.FBP = fbp;
			m_priv_regs->CSR.U32[0] = field ? 0 : 0x2000;
			GSvsync(field, false, true, provisional);
		}

		// The vblank of a provisional packet ends, with the registers in m_priv_regs.
		static void VblankEnd() { GSVblankEnd(false); }

		// A provisional field whose handler draws into `drawn` and then changes PMODE: from here on the handler is known to
		// change the display after its data.
		void AmendingVblank(u32 field, u32 fbp, u32 drawn)
		{
			Vsync(field, fbp, true);
			Draw(drawn);
			GSPacketEnd();
			m_priv_regs->PMODE.ALP ^= 0x40;
			VblankEnd();
		}

		void Draw(u32 fbp, u32 fbmsk = 0, int width = 640, int height = 448)
		{
			Packet p;
			Environment(p, fbp, PSMCT32);
			Texture(p, 0x3000, PSMCT32);
			GIFReg r = {};
			r.FRAME.FBP = fbp;
			r.FRAME.FBW = 10;
			r.FRAME.PSM = PSMCT32;
			r.FRAME.FBMSK = fbmsk;
			p.Reg(GIF_A_D_REG_FRAME_1, r);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(width << 4, height << 4, 0, 512 << 4, 512 << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			prim.FST = 1;
			p.Queue(g_gs_front ? static_cast<GSState&>(*g_gs_front) : *g_gs_renderer, prim);
		}

		// Eight 16x16 blocks at line `y` of the 640 pixel wide buffer SHOWN, each with its own transfer, whole or in two
		// slices. BITBLTBUF has the next buffer before the data comes: a transfer keeps the one it began with.
		void UploadBlocks(int y, u32 psm, bool sliced)
		{
			GSState& gs = g_gs_front ? static_cast<GSState&>(*g_gs_front) : *g_gs_renderer;
			const u32 qwords = static_cast<u32>(GSWriteStamps::Upload::Size(psm, 16, 16) / 16);
			for (int i = 0; i < 8; i++)
			{
				GSWriteStamps::Upload upload(gs, SHOWN * GS_BLOCKS_PER_PAGE, 10, psm, i * 16, y, 16, 16);
				Packet next;
				GIFReg r = {};
				r.BITBLTBUF.DBP = 0x3000;
				r.BITBLTBUF.DBW = 10;
				r.BITBLTBUF.DPSM = psm;
				next.Reg(GIF_A_D_REG_BITBLTBUF, r);
				next.Send(gs, GIFRegPRIM{});
				if (sliced)
					upload.Data(qwords / 2);
				upload.Data(sliced ? qwords - qwords / 2 : qwords);
			}
		}

		static constexpr u32 SHOWN = 0x00;
		static constexpr u32 SPARE = 0x8C;
		ShowRenderer* m_renderer = nullptr;
	};

	INSTANTIATE_TEST_SUITE_P(, GSFieldShowStream, ::testing::Bool(),
		[](const ::testing::TestParamInfo<bool>& split) { return split.param ? "Split" : "OneThread"; });
} // namespace

TEST_P(GSFieldShowStream, ACopyingGameIsShownAfterTheCopyAndBeforeTheNextFrame)
{
	BringUpStream();
	for (u32 i = 0; i < 4; i++)
	{
		Vsync(i & 1, SHOWN);
		Draw(SHOWN);
		Draw(SPARE);
		Draw(SPARE, 0xFF000000);
	}

	// The first copy was not expected and is shown with the packet after it, whose own field waits.
	ASSERT_EQ(m_renderer->m_shows.size(), 5u);
	EXPECT_EQ(m_renderer->m_shows[0].draws, 0u);
	EXPECT_EQ(m_renderer->m_shows[1].draws, 2u);
	for (u32 i = 1; i < 4; i++)
	{
		const ShowRenderer::Show& show = m_renderer->m_shows[i + 1];
		EXPECT_EQ(show.field, i & 1);
		EXPECT_TRUE(show.new_picture);
		EXPECT_EQ(show.draws, i * 3 + 1);
	}
}

// The end of the copy's GIF packet is a point in the game's timing; the next frame's first draw may come much later.
TEST_P(GSFieldShowStream, ACopyIsShownAtTheEndOfItsPacket)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Draw(SHOWN);
	Draw(SPARE);
	for (u32 i = 1; i < 4; i++)
	{
		Vsync(i & 1, SHOWN);
		const size_t before = m_renderer->m_shows.size();
		Draw(SHOWN);
		EXPECT_EQ(m_renderer->m_shows.size(), before) << i;
		GSPacketEnd();
		ASSERT_EQ(m_renderer->m_shows.size(), before + 1) << i;
		EXPECT_EQ(m_renderer->m_shows.back().draws, i * 2 + 1);
		EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
		GSPacketEnd();
		Draw(SPARE);
		EXPECT_EQ(m_renderer->m_shows.size(), before + 1) << i;
	}
}

TEST_P(GSFieldShowStream, ACopyStillInTheVertexBufferIsShownWhenTheRingIsDrained)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Draw(SHOWN);
	Vsync(1, SHOWN);
	const size_t before = m_renderer->m_shows.size();
	GSRingDrained();
	EXPECT_EQ(m_renderer->m_shows.size(), before);
	Draw(SHOWN);
	EXPECT_EQ(m_renderer->m_shows.size(), before);
	GSRingDrained();
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_EQ(m_renderer->m_shows.back().draws, 2u);
	GSRingDrained();
	EXPECT_EQ(m_renderer->m_shows.size(), before + 1);
}

// The field can be shown with the next frame's first draw in the vertex buffer, left open there past a point that is not
// drawn. A palette load still makes that draw first, where without the point it leaves it, also in the field after.
TEST_P(GSFieldShowStream, AShowKeepsADrawOpenPastAPoint)
{
	BringUpStream();
	GSState& gs = g_gs_front ? static_cast<GSState&>(*g_gs_front) : *g_gs_renderer;
	Vsync(0, SHOWN);
	Draw(SHOWN);
	for (const bool point : {true, false})
	{
		SCOPED_TRACE(point);
		Vsync(1, SHOWN);
		Draw(SHOWN);
		Draw(SPARE);
		if (point)
		{
			Packet p;
			p.Vertex(2000 << 4, 0, 0, 0, 0);
			p.Queue(gs, GIFRegPRIM{});
		}
		const size_t before = m_renderer->m_shows.size();
		GSPacketEnd();
		EXPECT_EQ(m_renderer->m_shows.size(), before + 1);
		EXPECT_TRUE(gs.HasPendingDraw());
		Packet palette;
		GIFReg r = {};
		r.TEX0.PSM = PSMT8;
		r.TEX0.CBP = 0x2C00 + point; // the same palette is not loaded twice
		r.TEX0.CLD = 1;
		palette.Reg(GIF_A_D_REG_TEX0_1, r);
		palette.Queue(gs, GIFRegPRIM{});
		EXPECT_EQ(gs.HasPendingDraw(), !point);
	}
}

// The GS thread is ahead of the EE: every copy is found in the vertex buffer, and is flushed later.
TEST_P(GSFieldShowStream, EveryCopyInTheVertexBufferIsShownWhenTheRingIsDrained)
{
	BringUpStream();
	for (u32 i = 0; i < 8; i++)
	{
		Vsync(i & 1, SHOWN);
		const size_t before = m_renderer->m_shows.size();
		Draw(SHOWN);
		GSRingDrained();
		EXPECT_EQ(m_renderer->m_shows.size(), before + (i > 0)) << i;
		GSRingDrained();
		Draw(SPARE);
		GSRingDrained();
		EXPECT_EQ(m_renderer->m_shows.size(), before + (i > 0)) << i;
	}
}

TEST_P(GSFieldShowStream, AFieldWithoutACopyIsShownWithItsOwnFieldAtTheNextPacket)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Draw(SHOWN);
	Vsync(1, SHOWN);
	Draw(SPARE);
	Draw(SPARE, 0xFF000000);
	const size_t before = m_renderer->m_shows.size();
	Vsync(0, SHOWN);
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_EQ(m_renderer->m_shows.back().field, 1u);
	EXPECT_FALSE(m_renderer->m_shows.back().new_picture);
}

TEST_P(GSFieldShowStream, ASwappingGameIsShownAtThePacket)
{
	BringUpStream();
	for (u32 i = 0; i < 4; i++)
	{
		Vsync(i & 1, (i & 1) ? SPARE : SHOWN);
		ASSERT_EQ(m_renderer->m_shows.size(), i + 1);
		EXPECT_EQ(m_renderer->m_shows.back().field, i & 1);
		EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
		// Alpha into the buffer on show, a point at its corner, then the next picture into the other one.
		Draw((i & 1) ? SPARE : SHOWN, 0x00FFFFFF);
		Draw((i & 1) ? SPARE : SHOWN, 0, 2, 2);
		Draw((i & 1) ? SHOWN : SPARE);
	}
	EXPECT_EQ(m_renderer->m_shows.size(), 4u);
}

// The game clears the buffer on show before it swaps, and the field's packet went with the clear.
TEST_P(GSFieldShowStream, ALateSwapDoesNotShowWhatWasDrawnOver)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Vsync(1, SPARE);
	const size_t before = m_renderer->m_shows.size();
	Draw(SPARE);
	GSLateSwap();
	Draw(SPARE);
	Draw(SHOWN);
	EXPECT_EQ(m_renderer->m_shows.size(), before);
	Vsync(0, SHOWN);
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_EQ(m_renderer->m_shows.back().field, 0u);
	EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
}

// A field that still waits has not been on the screen at all.
TEST_P(GSFieldShowStream, ALateSwapShowsAFieldThatWaits)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Draw(SHOWN);
	Vsync(1, SHOWN);
	const size_t before = m_renderer->m_shows.size();
	GSLateSwap();
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_EQ(m_renderer->m_shows.back().field, 1u);
	GSLateSwap();
	EXPECT_EQ(m_renderer->m_shows.size(), before + 1);
}

// Each show merges with the rectangles and the SCANMSK count of the parser, not with what the last merge left.
TEST_P(GSFieldShowStream, EveryShowOfAFieldHasTheStateOfItsPacket)
{
	BringUpStream();
	m_priv_regs->DISP[1].DISPFB.DBY = 32;
	m_priv_regs->DISP[1].DISPLAY.DH = 382;
	Vsync(0, SHOWN);
	Draw(SHOWN);
	Vsync(1, SHOWN);

	Packet p;
	GIFReg r = {};
	r.SCANMSK.MSK = 2;
	p.Reg(GIF_A_D_REG_SCANMSK, r);
	GIFRegPRIM prim = {};
	prim.PRIM = GS_SPRITE;
	p.Queue(g_gs_front ? static_cast<GSState&>(*g_gs_front) : *g_gs_renderer, prim);

	Draw(SHOWN);
	Draw(SPARE); // the copy is shown
	Draw(SHOWN); // and drawn to again
	Vsync(0, SHOWN);
	const auto& shows = m_renderer->m_shows;
	ASSERT_GE(shows.size(), 4u);
	const size_t n = shows.size();
	EXPECT_EQ(shows[n - 2].scanmask, 2u);
	EXPECT_EQ(shows[n - 1].scanmask, 1u);
	for (const ShowRenderer::Show& show : shows)
	{
		EXPECT_EQ(show.framebuffer.y, 32);
		EXPECT_EQ(show.framebuffer.x, 0);
	}
}

// A game whose display offset alternates with the field deinterlaces itself, and automatic deinterlacing tells that from the
// offset changing between merges. There is one merge a field whether the game swaps or copies, so it changes at every one.
TEST_P(GSFieldShowStream, EveryFieldIsMergedOnceAndSeesItsOwnDisplayOffset)
{
	for (const bool copies : {false, true})
	{
		SCOPED_TRACE(copies);
		BringUpStream();
		m_priv_regs->PMODE.EN1 = 1;
		m_priv_regs->DISP[0] = m_priv_regs->DISP[1];
		m_renderer->m_shows.clear();
		for (u32 i = 0; i < 12; i++)
		{
			const u32 fbp = (copies || (i & 2)) ? SHOWN : SPARE;
			m_priv_regs->DISP[0].DISPFB.DBY = i & 1;
			m_priv_regs->DISP[0].DISPFB.FBP = fbp;
			Vsync(i & 1, fbp);
			if (copies && !(i & 1))
				Draw(SHOWN);
			Draw(300);
			GSPacketEnd();
		}
		m_priv_regs->DISP[0].DISPFB.DBY = 0;
		Vsync(0, copies ? SHOWN : SPARE);
		const auto& shows = m_renderer->m_shows;
		ASSERT_EQ(shows.size(), 13u);
		for (size_t i = 2; i < shows.size(); i++)
		{
			EXPECT_TRUE(shows[i].offset_changed) << i;
			EXPECT_NE(shows[i].field, shows[i - 1].field) << i;
		}
		TearDown();
		SetUp();
	}
}

// The other circuit reads another buffer and is off.
TEST_P(GSFieldShowStream, ACircuitThatIsOffDoesNotCount)
{
	BringUpStream();
	m_priv_regs->PMODE.U64 = 0xFFA5;
	m_priv_regs->DISP[0] = m_priv_regs->DISP[1];
	m_priv_regs->DISP[1].DISPFB.U64 = 0;
	m_priv_regs->DISP[1].DISPLAY.U64 = 0;
	m_priv_regs->DISP[0].DISPFB.FBP = SPARE;
	Vsync(0, 0);
	Draw(SPARE);
	Vsync(1, 0);
	const size_t before = m_renderer->m_shows.size();
	Draw(SPARE);
	EXPECT_EQ(m_renderer->m_shows.size(), before);
	GSRingDrained();
	EXPECT_EQ(m_renderer->m_shows.size(), before + 1);
}

// The shown rectangle starts 32 lines into the buffer. Drawing above and below it is not drawing on the screen.
TEST_P(GSFieldShowStream, OnlyTheShownLinesCount)
{
	BringUpStream();
	m_priv_regs->DISP[1].DISPFB.DBY = 32;
	m_priv_regs->DISP[1].DISPLAY.DH = 382;
	Vsync(0, SHOWN);
	Draw(SHOWN, 0, 640, 32);
	Draw(130, 0, 640, 32); // lines 416 to 447
	Draw(SPARE);
	Draw(SPARE, 0xFF000000);
	Vsync(1, SHOWN);
	EXPECT_EQ(m_renderer->m_shows.size(), 2u);
	EXPECT_FALSE(m_renderer->m_shows.back().new_picture);
	Draw(120, 0, 640, 32); // lines 384 to 415
	Draw(SPARE);
	Vsync(0, SHOWN);
	EXPECT_EQ(m_renderer->m_shows.size(), 3u);
	EXPECT_EQ(m_renderer->m_shows.back().field, 1u);
	EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
}

// What the draws take for the buffer on show is the one of the field before: a swapping game draws into it.
TEST_P(GSFieldShowStream, DrawsSeeTheRegistersOfTheFieldBefore)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Vsync(1, SPARE);
	EXPECT_EQ(static_cast<u32>(GSGetRegistersBefore().DISP[1].DISPFB.FBP), SHOWN);
	EXPECT_EQ(static_cast<u32>(GSGetDumpRegisters().DISP[1].DISPFB.FBP), SHOWN);
	Vsync(0, SPARE);
	EXPECT_EQ(static_cast<u32>(GSGetRegistersBefore().DISP[1].DISPFB.FBP), SPARE);
}

// A handler that changed the display after its data a field ago sends data, then swaps, inside the vblank: one show, at
// the vblank end, with the new buffer.
TEST_P(GSFieldShowStream, ASwapAfterTheDataInTheVblankIsShownOnceAtTheVblankEnd)
{
	BringUpStream();
	Vsync(0, SHOWN);
	AmendingVblank(1, SHOWN, SPARE);
	const size_t before = m_renderer->m_shows.size();
	Vsync(0, SHOWN, true);
	Draw(300);
	GSPacketEnd();
	EXPECT_EQ(m_renderer->m_shows.size(), before);
	m_priv_regs->DISP[1].DISPFB.FBP = SPARE;
	VblankEnd();
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_EQ(m_renderer->m_shows.back().field, 0u);
	EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
	Vsync(1, SPARE);
	EXPECT_EQ(m_renderer->m_shows.size(), before + 2);
	EXPECT_FALSE(m_renderer->m_shows.back().new_picture);
}

// The last draw of the finished picture is still in the vertex buffer when the vblank ends with the swap to it: the GS
// thread is behind and takes the vblank end right after the packet, or the vblank's data draws nothing. The draw is from
// before the packet, not one over the picture just put on show, so the next field does not wait for a copy: every field
// is shown in its own vblank, once but for the first, with that draw in it.
TEST_P(GSFieldShowStream, ADrawFromBeforeThePacketIsNoDrawOverThePictureTheVblankEndShows)
{
	for (const bool data : {false, true})
	{
		SCOPED_TRACE(data);
		BringUpStream();
		Vsync(0, SHOWN);
		const auto& shows = m_renderer->m_shows;
		for (u32 i = 1; i <= 8; i++)
		{
			const u32 finished = (i & 1) ? SPARE : SHOWN;
			Draw(finished);
			const size_t before = shows.size();
			Vsync(i & 1, (i & 1) ? SHOWN : SPARE, true);
			if (data)
				GSPacketEnd();
			m_priv_regs->DISP[1].DISPFB.FBP = finished;
			VblankEnd();
			EXPECT_EQ(shows.size(), before + (i == 1 ? 2 : 1)) << i;
			EXPECT_EQ(shows.back().field, i & 1) << i;
			EXPECT_TRUE(shows.back().new_picture) << i;
			EXPECT_EQ(shows.back().draws, i) << i;
		}
		TearDown();
		SetUp();
	}
}

// A handler that swaps, or turns its only circuit off, then sends data and then writes display registers again, in every
// field. The first such field is shown at its packet and again with the last writes. Each one after it is shown once, at
// its vblank end, and not at its packet with half of the handler's registers.
TEST_P(GSFieldShowStream, ASwapBeforeTheDataWaitsForAHandlerThatWritesAfterIt)
{
	for (const bool turns_off : {false, true})
	{
		SCOPED_TRACE(turns_off);
		BringUpStream();
		Vsync(0, SHOWN);
		const auto& shows = m_renderer->m_shows;
		for (u32 i = 1; i <= 8; i++)
		{
			const u32 finished = (i & 1) ? SPARE : SHOWN;
			Draw(finished);
			const size_t before = shows.size();
			m_priv_regs->PMODE.EN2 = !turns_off;
			Vsync(i & 1, finished, true);
			Draw((i & 1) ? SHOWN : SPARE);
			GSPacketEnd();
			m_priv_regs->PMODE.EN2 = 1;
			m_priv_regs->PMODE.ALP = (i & 1) ? 0x40 : 0;
			VblankEnd();
			EXPECT_EQ(shows.size(), before + (i == 1 ? 2 : 1)) << i;
			EXPECT_EQ(shows.back().field, i & 1) << i;
			EXPECT_EQ(shows.back().new_picture, i != 1 || turns_off) << i;
		}
		TearDown();
		SetUp();
	}
}

// Shown at its swap, then the handler changed PMODE after its data: shown again, and not as a new picture.
TEST_P(GSFieldShowStream, AFieldShownAtItsSwapIsShownAgainAfterAWriteAsNoNewPicture)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Draw(SPARE);
	const size_t before = m_renderer->m_shows.size();
	Vsync(1, SPARE, true);
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
	Draw(SHOWN);
	m_priv_regs->PMODE.ALP = 0x80;
	VblankEnd();
	ASSERT_EQ(m_renderer->m_shows.size(), before + 2);
	EXPECT_EQ(m_renderer->m_shows.back().field, 1u);
	EXPECT_FALSE(m_renderer->m_shows.back().new_picture);
	Vsync(0, SHOWN);
	EXPECT_EQ(m_renderer->m_shows.size(), before + 3);
	EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
}

// A savestate is loaded while a field waits for its vblank end. The vblank end that comes after the load shows nothing;
// the next field is shown as usual, once.
TEST_P(GSFieldShowStream, AVblankEndAfterALoadShowsNothing)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Draw(SPARE);
	Vsync(1, SHOWN, true);
	GSreset(true);
	const size_t before = m_renderer->m_shows.size();
	m_priv_regs->DISP[1].DISPFB.FBP = SPARE;
	VblankEnd();
	GSPacketEnd();
	EXPECT_EQ(m_renderer->m_shows.size(), before);
	Vsync(0, SPARE);
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_EQ(m_renderer->m_shows.back().field, 0u);
}

// A copying game whose handler changed the display after its data a field ago. The copy is complete inside the vblank,
// and the game draws over it before the vblank ends: one show, after the vblank end, with both draws in it.
TEST_P(GSFieldShowStream, ACopyDrawnOverInTheVblankIsShownOnceWithTheDrawOver)
{
	BringUpStream();
	Vsync(1, SHOWN);
	Draw(SHOWN);
	Draw(SPARE);
	AmendingVblank(0, SHOWN, SHOWN);
	Draw(SPARE);
	Vsync(1, SHOWN, true);
	const size_t before = m_renderer->m_shows.size();
	const u64 drawn = m_renderer->m_shows.back().draws;
	Draw(SHOWN);
	GSPacketEnd();
	Draw(SHOWN);
	GSPacketEnd();
	EXPECT_EQ(m_renderer->m_shows.size(), before);
	VblankEnd();
	GSPacketEnd();
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_EQ(m_renderer->m_shows.back().field, 1u);
	EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
	EXPECT_EQ(m_renderer->m_shows.back().draws, drawn + 2); // the two draws into the shown buffer are one batch
	Draw(SPARE);
	Vsync(0, SHOWN, true);
	EXPECT_EQ(m_renderer->m_shows.size(), before + 1);
}

// A game that pans or filters flicker by moving the display offset after its data, every field. The first such field
// went with the field before's offset, as any packet does, and is shown again with its own. From then on the handler is
// known to change the display after its data, and each field is shown once, at its vblank end, with its own offset.
TEST_P(GSFieldShowStream, AnOffsetWrittenAfterTheDataIsInItsFieldsShow)
{
	BringUpStream();
	m_priv_regs->DISP[1].DISPLAY.DH = 382;
	Vsync(0, SHOWN);
	const size_t before = m_renderer->m_shows.size();
	for (u32 i = 1; i <= 8; i++)
	{
		Vsync(i & 1, SHOWN, true);
		Draw(300);
		GSPacketEnd();
		m_priv_regs->DISP[1].DISPFB.DBY = (i & 1) ? 1 : 0;
		VblankEnd();
		ASSERT_EQ(m_renderer->m_shows.size(), before + i + 1) << i;
		const ShowRenderer::Show& show = m_renderer->m_shows.back();
		EXPECT_EQ(show.field, i & 1) << i;
		EXPECT_EQ(show.framebuffer.y, static_cast<int>(i & 1)) << i;
		EXPECT_FALSE(show.new_picture) << i;
	}
}


// The same swap with nothing changed before the data: the packet has the display of the field before and is shown at
// once, as it would be without the vblank; the swap at the vblank end is shown in the same field, as a new picture.
TEST_P(GSFieldShowStream, ASwapAfterTheDataWithNothingChangedBeforeIsShownAgainInItsField)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Draw(SPARE);
	const size_t before = m_renderer->m_shows.size();
	Vsync(1, SHOWN, true);
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_FALSE(m_renderer->m_shows.back().new_picture);
	Draw(300);
	GSPacketEnd();
	m_priv_regs->DISP[1].DISPFB.FBP = SPARE;
	VblankEnd();
	ASSERT_EQ(m_renderer->m_shows.size(), before + 2);
	EXPECT_EQ(m_renderer->m_shows.back().field, 1u);
	EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
}

// A copying game whose handler sends its copy inside the vblank and changes no display register: the field is shown at
// the end of the copy's packet, as without the vblank, not when the EE gets to the vblank end.
TEST_P(GSFieldShowStream, ACopyInTheVblankWithNothingChangedIsShownAtItsPacketEnd)
{
	BringUpStream();
	Vsync(0, SHOWN);
	Draw(SHOWN);
	Draw(SPARE);
	Vsync(1, SHOWN, true); // the field before is shown here again, with its copy
	const size_t before = m_renderer->m_shows.size();
	Draw(SHOWN);
	GSPacketEnd();
	ASSERT_EQ(m_renderer->m_shows.size(), before + 1);
	EXPECT_EQ(m_renderer->m_shows.back().field, 1u);
	EXPECT_TRUE(m_renderer->m_shows.back().new_picture);
	VblankEnd();
	GSPacketEnd();
	EXPECT_EQ(m_renderer->m_shows.size(), before + 1);
}

// A film decoded straight into the one buffer on show, a block at a time. Every other field has blocks for the lines on
// show and is a new picture; the fields between have blocks for the lines below them and are repeats. It is the same
// whether a block arrives in one piece or in slices.
TEST_P(GSFieldShowStream, BlocksUploadedIntoTheShownBufferAreANewPicture)
{
	for (const bool sliced : {true, false})
	{
		SCOPED_TRACE(sliced ? "in slices" : "in one piece");
		BringUpStream();
		Vsync(0, SHOWN);
		Vsync(1, SHOWN);
		const auto& shows = m_renderer->m_shows;
		for (u32 i = 0; i < 8; i++)
		{
			const bool picture = !(i & 1);
			const size_t before = shows.size();
			UploadBlocks(picture ? 32 : 480, PSMCT32, sliced);
			Vsync(i & 1, SHOWN);
			EXPECT_EQ(shows.size(), before + 1) << i;
			EXPECT_EQ(shows.back().new_picture, picture) << i;
		}
		TearDown();
		SetUp();
	}
}

// Textures kept in the alpha of the buffer on show, which is not seen: the field is a repeat, and is shown at its packet
// as in any game that does not draw into the shown buffer.
TEST_P(GSFieldShowStream, AnUploadIntoTheAlphaOfTheShownBufferIsNoNewPicture)
{
	for (const u32 psm : {PSMT8H, PSMT4HL, PSMT4HH})
	{
		for (const bool sliced : {true, false})
		{
			SCOPED_TRACE(psm);
			SCOPED_TRACE(sliced ? "in slices" : "in one piece");
			BringUpStream();
			Vsync(0, SHOWN);
			const auto& shows = m_renderer->m_shows;
			for (u32 i = 1; i <= 4; i++)
			{
				const size_t before = shows.size();
				UploadBlocks(32, psm, sliced);
				Vsync(i & 1, SHOWN);
				EXPECT_EQ(shows.size(), before + 1) << i;
				EXPECT_EQ(shows.back().field, i & 1) << i;
				EXPECT_FALSE(shows.back().new_picture) << i;
			}
			TearDown();
			SetUp();
		}
	}
}
