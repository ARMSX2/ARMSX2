// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Profile
		{
			std::string_view serial;
			u32 crc;
			Game game;
			const Panel& panel;
		};

		constexpr Profile PROFILES[] = {
			{"SLUS-20062", 0x5E115FB6, Game::LibertyCity, LIBERTY_CITY_PANEL},
			{"SLUS-20552", 0x248E6126, Game::ViceCity, VICE_CITY_PANEL},
			{"SLUS-20946", 0x399A49CA, Game::SanAndreas, SAN_ANDREAS_PANEL},
			{"SLUS-20946", 0x2C6BE434, Game::SanAndreas3, SAN_ANDREAS_3_PANEL},
			{"SLUS-21423", 0x7EA439F5, Game::LibertyStories, LIBERTY_STORIES_PANEL},
			{"SCUS-97481", 0x2F123FD8, Game::GodOfWar2, GOD_OF_WAR_2_PANEL},
			{"SLUS-21359", 0x053D2239, Game::SnakeEater, SNAKE_EATER_PANEL},
			{"SLUS-20435", 0xFDB4D261, Game::ArmoredCore3, ARMORED_CORE_3_PANEL},
			{"SLUS-21008", 0xFA7E3081, Game::Katamari, KATAMARI_PANEL},
			{"SLUS-21050", 0xBEBF8793, Game::Burnout3, BURNOUT_3_PANEL},
			{"SCUS-97328", 0x77E61C8A, Game::GranTurismo4, GRAN_TURISMO_4_PANEL},
			{"SCUS-97472", 0xC19A374E, Game::Colossus, COLOSSUS_PANEL},
		};
	} // namespace

	Game Identify(std::string_view serial, u32 crc)
	{
		for (const Profile& profile : PROFILES)
		{
			if (profile.crc == crc && profile.serial == serial)
				return profile.game;
		}
		return Game::None;
	}

	const Panel* FindPanel(Game game)
	{
		for (const Profile& profile : PROFILES)
		{
			if (profile.game == game)
				return &profile.panel;
		}
		return nullptr;
	}

	Frame Sample(Game game, std::span<const u8> memory, bool hardcore)
	{
		Frame frame{};
		const Panel* panel = FindPanel(game);
		if (hardcore || !panel)
			return frame;
		// A reader that gives up half way must not leave values behind.
		if (memory.size() < MEMORY_SIZE || !panel->read(Memory{memory.first(MEMORY_SIZE)}, frame))
			frame = {};
		else
			frame[Valid] = 1;
		frame[Id] = static_cast<s32>(game);
		return frame;
	}
} // namespace GamePanels
