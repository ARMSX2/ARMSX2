// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Altered copies of a supported disc: which program is in memory when its checksum is not known.

#include "GamePanels/Panel.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	using Code = std::array<u32, 16>;

	/// Instructions made up here. The last one is set so that the checksum of them all is the program's.
	Code CodeOf(const KnownProgram& program)
	{
		Code code;
		for (u32 i = 0; i < code.size(); i++)
			code[i] = 0x24840000 + i * 0x1357;
		ForceChecksum({reinterpret_cast<u8*>(code.data()), sizeof(code)}, program.checksum);
		return code;
	}

	void Load(GuestMemory& mem, const KnownProgram& program, const Code& code)
	{
		for (u32 i = 0; i < code.size(); i++)
			mem.Put(program.places[i], code[i]);
	}
} // namespace

TEST(Copies, EveryProgramIsKnownByItsInstructions)
{
	GuestMemory mem;
	for (const KnownProgram& program : KnownPrograms())
	{
		const Game game = Identify(program.serial, program.crc);
		EXPECT_NE(game, Game::None) << program.serial << " has an entry and no row";
		Load(mem, program, CodeOf(program));
		EXPECT_EQ(IdentifyCopy(program.serial, mem.Bytes()), game) << program.serial;
		Load(mem, program, {});
	}
}

TEST(Copies, OneInstructionThatDiffersIsEnoughToRefuseIt)
{
	GuestMemory mem;
	for (const KnownProgram& program : KnownPrograms())
	{
		const Code code = CodeOf(program);
		Load(mem, program, code);
		for (u32 i = 0; i < code.size(); i++)
		{
			mem.Put(program.places[i], code[i] + 4); // as when what it uses lies a word farther on
			EXPECT_EQ(IdentifyCopy(program.serial, mem.Bytes()), Game::None) << program.serial << " place " << i;
			mem.Put(program.places[i], code[i]);
		}
		Load(mem, program, {});
	}
}

TEST(Copies, EveryPlaceIsAnInstructionOfItsOwn)
{
	for (const KnownProgram& program : KnownPrograms())
	{
		u32 last = 0x100000 - sizeof(u32); // where programs begin
		for (const u32 place : program.places)
		{
			EXPECT_GT(place, last) << program.serial;
			EXPECT_EQ(place % sizeof(u32), 0u) << program.serial;
			EXPECT_LE(place, 0x2000000 - sizeof(u32)) << program.serial;
			last = place;
		}
	}
}

TEST(Copies, OnlyADiscWithTheSameSerialIsCompared)
{
	const auto programs = KnownPrograms();
	const auto program = std::ranges::find(programs, "SCUS-97399", &KnownProgram::serial);
	ASSERT_NE(program, programs.end());
	GuestMemory mem;
	Load(mem, *program, CodeOf(*program));
	EXPECT_EQ(IdentifyCopy("SCUS-97399", mem.Bytes()), Game::GodOfWar);
	EXPECT_EQ(IdentifyCopy("SCUS-97481", mem.Bytes()), Game::None);
	EXPECT_EQ(IdentifyCopy("SCUS-9739", mem.Bytes()), Game::None);
	EXPECT_EQ(IdentifyCopy("", mem.Bytes()), Game::None);
}

TEST(Copies, NothingIsTakenBeforeTheProgramIsInMemory)
{
	GuestMemory mem;
	for (const KnownProgram& program : KnownPrograms())
	{
		EXPECT_EQ(IdentifyCopy(program.serial, mem.Bytes()), Game::None) << program.serial;
		EXPECT_EQ(IdentifyCopy(program.serial, {}), Game::None) << program.serial;
	}
}

TEST(Copies, TwoRevisionsOfOneSerialAreToldApart)
{
	const auto programs = KnownPrograms();
	GuestMemory mem;
	const auto expect = [&](const char* serial, u32 crc, Game game) {
		const auto program = std::ranges::find_if(programs, [&](const KnownProgram& p) { return p.serial == serial && p.crc == crc; });
		ASSERT_NE(program, programs.end()) << serial;
		Load(mem, *program, CodeOf(*program));
		EXPECT_EQ(IdentifyCopy(serial, mem.Bytes()), game) << serial;
		Load(mem, *program, {});
	};
	expect("SLUS-20946", 0x399A49CA, Game::SanAndreas);
	expect("SLUS-20946", 0x2C6BE434, Game::SanAndreas3);
	expect("SLUS-21029", 0x4A0E5B3A, Game::MidnightClub3);
	expect("SLUS-21029", 0x0DD3417A, Game::MidnightClub3Later);
	expect("SLUS-20312", 0xBB3D833A, Game::FinalFantasyX);
	expect("SLUS-20312", 0xF0800C1E, Game::FinalFantasyXEarlier);
	expect("SLUS-21267", 0x270F8C03, Game::MostWanted);
	expect("SLUS-21267", 0x0518D275, Game::MostWantedBlack);
}
