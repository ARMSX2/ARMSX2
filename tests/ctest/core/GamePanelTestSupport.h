// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shared by the tests of the second screen's gauge readers, which read memory made up here: one frame that holds together
// for each kind of game, then the same frame with one thing wrong at a time.

#pragma once

#include "GamePanels/GamePanels.h"

#include <gtest/gtest.h>

#include <cstring>
#include <limits>
#include <vector>

namespace GamePanelTest
{
	using namespace GamePanels;

	constexpr u32 MEMORY_SIZE = 0x2000000;

	class GuestMemory
	{
	public:
		template <typename T>
		void Put(u32 addr, T value)
		{
			std::memcpy(&m_bytes[addr], &value, sizeof(value));
		}

		std::vector<u8>& Bytes() { return m_bytes; }
		const std::vector<u8>& Bytes() const { return m_bytes; }
		Frame Read(Game game) const { return Sample(game, m_bytes, false); }

	private:
		std::vector<u8> m_bytes = std::vector<u8>(MEMORY_SIZE);
	};

	inline s16 PointX(s32 point) { return static_cast<s16>(point >> 16); }
	inline s16 PointY(s32 point) { return static_cast<s16>(point); }

	/// An invalid frame carries the game and nothing it read before giving up.
	inline void ExpectInvalid(const GuestMemory& mem, Game game, const char* what)
	{
		Frame expected{};
		expected[Id] = static_cast<s32>(game);
		EXPECT_EQ(mem.Read(game), expected) << what;
	}

	/// Changes one value of a frame that was valid and expects the reader to refuse it.
	template <typename T>
	void ExpectRejected(const GuestMemory& good, Game game, u32 addr, T value, const char* what)
	{
		GuestMemory bad = good;
		bad.Put(addr, value);
		ExpectInvalid(bad, game, what);
	}

	/// For a frame of each game with something to take off its screen: the reader says the same without it, or the panel
	/// would come and go, and afterwards the memory is as it was.
	inline void ExpectTheReaderDoesNotNotice(Game game, std::vector<u8> memory)
	{
		const std::vector<u8> before = memory;
		const Frame frame = Sample(game, memory, false);
		ASSERT_EQ(frame[Valid], 1);
		OwnDisplay display;
		ASSERT_TRUE(display.Update(game, memory, ~0u, false));
		EXPECT_EQ(Sample(game, memory, false), frame);
		EXPECT_FALSE(display.Update(game, memory, ~0u, false));
		EXPECT_TRUE(display.Update(game, memory, 0, false));
		EXPECT_EQ(memory, before);
	}

	/// As after loading a state that was saved with items off the screen.
	inline OwnDisplay AfterLoading()
	{
		OwnDisplay display;
		display.OnStateLoaded();
		return display;
	}

	/// Changes a word that the game's items are found by, while they are off its screen. They have to come back all the same,
	/// and with them a state that is saved then.
	inline void ExpectItemsComeBackWithout(Game game, std::vector<u8> memory, u32 address, u32 value)
	{
		SCOPED_TRACE(testing::Message() << "game " << static_cast<int>(game) << std::hex << " " << address);
		std::vector<u8> expected = memory;
		std::memcpy(&expected[address], &value, sizeof(value));
		OwnDisplay display;
		ASSERT_TRUE(display.Update(game, memory, ~Bit(Item::Other), false));
		std::memcpy(&memory[address], &value, sizeof(value));
		EXPECT_FALSE(display.Update(game, memory, ~Bit(Item::Other), false)) << "the panel still draws them";
		EXPECT_TRUE(display.Update(game, memory, 0, false));
		EXPECT_EQ(memory, expected);
		EXPECT_FALSE(display.Update(game, memory, 0, false));
	}

	/// What is off the screen belongs to an object of the game. Changes the word that shows which one it is, together with the
	/// one that all are found by, and expects that nothing is written to the memory any more.
	inline void ExpectNothingIsWrittenTo(Game game, std::vector<u8> memory, u32 list, std::initializer_list<u32> objects)
	{
		SCOPED_TRACE(static_cast<int>(game));
		OwnDisplay display;
		ASSERT_TRUE(display.Update(game, memory, ~Bit(Item::Other), false));
		std::memset(&memory[list], 0, 4);
		for (const u32 object : objects)
			memory[object] ^= 0x55;
		const std::vector<u8> before = memory;
		EXPECT_FALSE(display.Update(game, memory, 0, false));
		EXPECT_EQ(memory, before);
	}

	constexpr float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
	constexpr u32 PLAYER = 0x00800000;

	/// Used by the tests of what all readers share too, as the shortest of these.
	inline GuestMemory GodOfWar2Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x2d85e4, PLAYER);
		mem.Put<u32>(0x2d8734, PLAYER);
		mem.Put(PLAYER - 0x388, 74.6f);
		mem.Put(0x2d8748, 74.6f);
		mem.Put(0x2d874c, 120.0f);
		mem.Put(0x2d8750, 0.0f);
		mem.Put(0x2d8754, 100.0f);
		mem.Put<u32>(0x2d8760, 12345);
		mem.Put<u8>(0x335876, 10);
		mem.Put<u8>(0x335877, 200);
		mem.Put<u32>(0x335834, 0x200);
		mem.Put(0x335848, 55.0f);
		return mem;
	}
} // namespace GamePanelTest
