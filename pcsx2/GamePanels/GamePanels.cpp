// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/Panel.h"

#include <algorithm>
#include <optional>
#include <utility>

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
			{"SLUS-20915", 0xAA31B5BF, Game::SnakeEaterOriginal, SNAKE_EATER_ORIGINAL_PANEL},
			{"SLES-82013", 0x086273D2, Game::SnakeEaterEurope, SNAKE_EATER_EUROPE_PANEL},
			{"SLUS-20435", 0xFDB4D261, Game::ArmoredCore3, ARMORED_CORE_3_PANEL},
			{"SLUS-21008", 0xFA7E3081, Game::Katamari, KATAMARI_PANEL},
			{"SLUS-21050", 0xBEBF8793, Game::Burnout3, BURNOUT_3_PANEL},
			{"SCUS-97328", 0x77E61C8A, Game::GranTurismo4, GRAN_TURISMO_4_PANEL},
			{"SCES-51719", 0x44A61C8F, Game::GranTurismo4Europe, GRAN_TURISMO_4_EUROPE_PANEL},
			{"SCUS-97472", 0xC19A374E, Game::Colossus, COLOSSUS_PANEL},
			{"SCUS-97353", 0x45FE0CC4, Game::RatchetClank3, RATCHET_CLANK_3_PANEL},
			{"SLUS-21552", 0x29873A0C, Game::SpiderMan3, SPIDER_MAN_3_PANEL},
			{"SLES-54723", 0x0C881B25, Game::SpiderMan3, SPIDER_MAN_3_PANEL},
			{"SCUS-97490", 0x0643F90C, Game::RogueGalaxy, ROGUE_GALAXY_PANEL},
			{"SLUS-21207", 0xF4715852, Game::DragonQuest8, DRAGON_QUEST_8_PANEL},
			{"SCUS-97399", 0xD6385328, Game::GodOfWar, GOD_OF_WAR_PANEL},
			{"SLUS-21134", 0x013E349D, Game::ResidentEvil4, RESIDENT_EVIL_4_PANEL},
			{"SLUS-21503", 0x6FB69282, Game::GodHand, GOD_HAND_PANEL},
			{"SLUS-21376", 0x5C891FF1, Game::Black, BLACK_PANEL},
			{"SLES-54030", 0xCAA04879, Game::BlackEurope, BLACK_EUROPE_PANEL},
			{"SLUS-20312", 0xBB3D833A, Game::FinalFantasyX, FINAL_FANTASY_X_PANEL},
			{"SLUS-20851", 0x39B574F0, Game::AceCombat5, ACE_COMBAT_5_PANEL},
			{"SLUS-20144", 0xBFBBB524, Game::SonsOfLiberty, SONS_OF_LIBERTY_PANEL},
			{"SLES-50383", 0xA630B37E, Game::SonsOfLibertyEurope, SONS_OF_LIBERTY_EUROPE_PANEL},
			{"SLUS-20554", 0xC539049D, Game::Substance, SUBSTANCE_PANEL},
			{"SLUS-21111", 0x41F4A178, Game::Scarface, SCARFACE_PANEL},
			{"SLES-54182", 0x301A1B6E, Game::ScarfaceEurope, SCARFACE_EUROPE_PANEL},
			{"SLUS-21065", 0xF5C7B45F, Game::Underground2, UNDERGROUND_2_PANEL},
			{"SLUS-21267", 0x270F8C03, Game::MostWanted, MOST_WANTED_PANEL},
			{"SLUS-21351", 0x0518D274, Game::MostWantedBlack, MOST_WANTED_BLACK_PANEL},
			{"SLUS-21087", 0x455DD546, Game::ShaolinMonks, SHAOLIN_MONKS_PANEL},
			{"SLES-53524", 0x3D02E0BF, Game::ShaolinMonksEurope, SHAOLIN_MONKS_EUROPE_PANEL},
			{"SLUS-20964", 0x0BED0AF9, Game::DevilMayCry3, DEVIL_MAY_CRY_3_PANEL},
			{"SLUS-21361", 0x25FC361B, Game::DevilMayCry3Special, DEVIL_MAY_CRY_3_SPECIAL_PANEL},
			{"SCUS-97464", 0x8BC95883, Game::Sly3, SLY_3_PANEL},
			{"SCES-53409", 0x8164C614, Game::Sly3Europe, SLY_3_EUROPE_PANEL},
			{"SCUS-97265", 0x9184AAF1, Game::Jak2, JAK_2_PANEL},
			{"SCUS-97265", 0x9E84AAF1, Game::Jak2, JAK_2_PANEL},
			{"SCUS-97330", 0x644CFD03, Game::Jak3, JAK_3_PANEL},
			{"SCES-52460", 0x12804727, Game::Jak3Europe, JAK_3_EUROPE_PANEL},
			{"SLUS-20462", 0x4C2D1E6D, Game::WipeoutFusion, WIPEOUT_FUSION_PANEL},
			{"SLUS-21419", 0x44A5FA15, Game::DirgeOfCerberus, DIRGE_OF_CERBERUS_PANEL},
			{"SCUS-97198", 0xC77AF2CA, Game::SlyCooper, SLY_COOPER_PANEL},
			{"SCES-50917", 0xDA3DD765, Game::SlyRaccoon, SLY_RACCOON_PANEL},
			{"SLUS-20370", 0x0F6B6315, Game::KingdomHearts, KINGDOM_HEARTS_PANEL},
			{"SLUS-21782", 0xDEDC3B71, Game::Persona4, PERSONA_4_PANEL},
			{"SLUS-21782", 0xDE61647A, Game::Persona4, PERSONA_4_PANEL},
			{"SLUS-20565", 0x90E66BC5, Game::ChampionsOfNorrath, CHAMPIONS_OF_NORRATH_PANEL},
			{"SLUS-20565", 0xB0C64BE5, Game::ChampionsOfNorrath, CHAMPIONS_OF_NORRATH_PANEL}, // with other texts
			{"SLES-52325", 0x75D86958, Game::ChampionsOfNorrathEurope, CHAMPIONS_OF_NORRATH_EUROPE_PANEL},
			{"SLES-52373", 0xD18EF711, Game::ChampionsOfNorrathSpain, CHAMPIONS_OF_NORRATH_SPAIN_PANEL},
			{"SLUS-20035", 0x773A8DAB, Game::DarkAlliance, DARK_ALLIANCE_PANEL},
			{"SLUS-20675", 0xB0859096, Game::DarkAlliance2, DARK_ALLIANCE_2_PANEL},
			{"SLUS-20811", 0xCB99CD12, Game::Underground, UNDERGROUND_PANEL},
			{"SLUS-21493", 0x7841A89E, Game::Carbon, CARBON_PANEL},
			{"SLUS-21801", 0x7029F4DB, Game::Undercover, UNDERCOVER_PANEL},
			{"SLUS-21374", 0x960C7892, Game::UltimateAlliance, ULTIMATE_ALLIANCE_PANEL},
			{"SLUS-21026", 0xAE1F3139, Game::ModernCombat, MODERN_COMBAT_PANEL},
			{"SLUS-21426", 0x5E843024, Game::CallOfDuty3, CALL_OF_DUTY_3_PANEL},
			{"SLUS-21115", 0x21068223, Game::Okami, OKAMI_PANEL},
			{"SLUS-21452", 0xCC96CE93, Game::ValkyrieProfile2, VALKYRIE_PROFILE_2_PANEL},
			{"SLPM-66419", 0x774DE8E2, Game::ValkyrieProfile2Japan, VALKYRIE_PROFILE_2_JAPAN_PANEL},
			{"SLUS-21386", 0x14FE77F7, Game::TalesOfTheAbyss, TALES_OF_THE_ABYSS_PANEL},
			{"SCUS-97429", 0x3091E6FB, Game::JakX, JAK_X_PANEL},
			{"SLUS-20216", 0x79B8A95F, Game::DevilMayCry, DEVIL_MAY_CRY_PANEL},
			{"SLUS-20484", 0x08995DEE, Game::DevilMayCry2, DEVIL_MAY_CRY_2_PANEL}, // Dante's disc
			{"SLUS-20627", 0x08995DEE, Game::DevilMayCry2, DEVIL_MAY_CRY_2_PANEL}, // Lucia's disc
			{"SLUS-21029", 0x4A0E5B3A, Game::MidnightClub3, MIDNIGHT_CLUB_3_PANEL},
			{"SLUS-21029", 0x0DD3417A, Game::MidnightClub3Later, MIDNIGHT_CLUB_3_LATER_PANEL},
			{"SLUS-21251", 0x45DEB7AC, Game::FlatOut2, FLATOUT_2_PANEL},
			{"SLES-53998", 0x03F8D7E0, Game::OutRun2006, OUTRUN_2006_PANEL},
			{"SLUS-21152", 0xD382C164, Game::DigitalDevilSaga2, DIGITAL_DEVIL_SAGA_2_PANEL},
			{"SLUS-20587", 0x7566BFB0, Game::Driver3, DRIVER_3_PANEL},
			{"SLUS-21106", 0x1118ACD0, Game::TrueCrime, TRUE_CRIME_PANEL},
			{"SLUS-20694", 0x6BF11378, Game::Onimusha3, ONIMUSHA_3_PANEL},
			{"SLUS-21180", 0xFE44479E, Game::OnimushaDawn, ONIMUSHA_DAWN_PANEL},
			{"SLUS-21362", 0xFFDE85E9, Game::OnimushaDawn, ONIMUSHA_DAWN_PANEL},
			{"SLUS-21385", 0xD850707E, Game::Godfather, GODFATHER_PANEL},
			{"SLUS-21406", 0xD850707E, Game::Godfather, GODFATHER_PANEL}, // Limited Edition
			{"SLES-53967", 0x9C5C1478, Game::GodfatherEurope, GODFATHER_EUROPE_PANEL},
			{"SLUS-20763", 0x36802E57, Game::BeyondGoodAndEvil, BEYOND_GOOD_AND_EVIL_PANEL},
			{"SLUS-21244", 0x2ADBA7BC, Game::FatalFrame3, FATAL_FRAME_3_PANEL},
			{"SLES-53825", 0x23B754F4, Game::ProjectZero3, PROJECT_ZERO_3_PANEL},
			{"SLUS-20469", 0x6D1276AB, Game::Xenosaga, XENOSAGA_PANEL},
			{"SLUS-20250", 0x76CBC428, Game::Stuntman, STUNTMAN_PANEL},
			{"SLUS-21221", 0xC0AC5781, Game::MagnaCarta, MAGNA_CARTA_PANEL},
			{"SLUS-20776", 0xE2DFCE12, Game::SpiderMan2, SPIDER_MAN_2_PANEL},
			{"SLES-52372", 0x6B68932C, Game::SpiderMan2Europe, SPIDER_MAN_2_EUROPE_PANEL},
			{"SLUS-20870", 0xFDD12792, Game::UltimateSpiderMan, ULTIMATE_SPIDER_MAN_PANEL},
			{"SLUS-20066", 0xA880AE9B, Game::HalfLife, HALF_LIFE_PANEL},
			{"SLES-50504", 0xF9E3CF90, Game::HalfLifeEurope, HALF_LIFE_EUROPE_PANEL},
			{"SLUS-21785", 0xE01F57EC, Game::LegoBatman, LEGO_BATMAN_PANEL},
			{"SLUS-20909", 0x8CFAB4EA, Game::CrashTwinsanity, CRASH_TWINSANITY_PANEL},
			{"SLES-52568", 0x1510E1D1, Game::CrashTwinsanityEurope, CRASH_TWINSANITY_EUROPE_PANEL},
			{"SLUS-20709", 0x24280F22, Game::SinTzu, SIN_TZU_PANEL},
			{"SLUS-20770", 0x4CE187F6, Game::ReturnOfTheKing, RETURN_OF_THE_KING_PANEL},
			{"SCUS-97199", 0xCE4933D0, Game::RatchetClank, RATCHET_CLANK_PANEL},
			{"SLPM-66675", 0xFAF99301, Game::KingdomHearts2, KINGDOM_HEARTS_2_PANEL},
			{"SCUS-97177", 0x5AE01D98, Game::DownhillDomination, DOWNHILL_DOMINATION_PANEL},
			{"SLUS-20732", 0x9679D44C, Game::Drakengard, DRAKENGARD_PANEL},
			{"SLUS-21343", 0x7A5B4F80, Game::SamuraiChamploo, SAMURAI_CHAMPLOO_PANEL},
			{"SLUS-21198", 0x57EB973A, Game::BatmanBegins, BATMAN_BEGINS_PANEL},
			{"SLUS-20718", 0x78FF4E3B, Game::SonicHeroes, SONIC_HEROES_PANEL},
			{"SLUS-21846", 0xFB236A46, Game::SonicUnleashed, SONIC_UNLEASHED_PANEL},
			{"SLUS-21642", 0xD04516EE, Game::SonicRiders, SONIC_RIDERS_PANEL},
			{"SLUS-20336", 0x015CB6F4, Game::SpiderMan2002, SPIDER_MAN_2002_PANEL},
			{"SCKA-20057", 0xE12A4CFA, Game::EverybodysGolf4, EVERYBODYS_GOLF_4_PANEL},
			{"SCUS-97401", 0xD7F42600, Game::HotShotsGolfFore, HOT_SHOTS_GOLF_FORE_PANEL},
			{"SLUS-20685", 0xBDD9F5E1, Game::ApeEscape2, APE_ESCAPE_2_PANEL},
			{"SLUS-21613", 0x3B0ADBEF, Game::Manhunt2, MANHUNT_2_PANEL},
			{"SLES-54819", 0x887AD3A0, Game::Manhunt2Europe, MANHUNT_2_EUROPE_PANEL},
			{"SLUS-21388", 0x7C006C52, Game::Sopranos, SOPRANOS_PANEL},
			{"SLPS-25088", 0x658597E2, Game::FinalFantasyXInternational, FINAL_FANTASY_X_INTERNATIONAL_PANEL},
			{"SLUS-20312", 0xF0800C1E, Game::FinalFantasyXEarlier, FINAL_FANTASY_X_EARLIER_PANEL},
			{"SCES-54206", 0x44A8A22A, Game::GodOfWar2Europe, GOD_OF_WAR_2_EUROPE_PANEL},
			{"SCES-53133", 0xFB0E6D72, Game::GodOfWarEurope, GOD_OF_WAR_EUROPE_PANEL},
			{"SLES-53702", 0x6BA2F6B9, Game::ResidentEvil4Europe, RESIDENT_EVIL_4_EUROPE_PANEL},
			{"SLES-52541", 0xA1B3F232, Game::SanAndreasEurope, SAN_ANDREAS_EUROPE_PANEL},
			{"SLES-52541", 0xB440A8FE, Game::SanAndreasEurope2, SAN_ANDREAS_EUROPE_2_PANEL},
			{"SLUS-20552", 0x20B19E49, Game::ViceCityEarlier, VICE_CITY_EARLIER_PANEL},
			{"SLES-51061", 0x26954C46, Game::ViceCityEurope, VICE_CITY_EUROPE_PANEL},
			{"SLUS-21267", 0x0518D275, Game::MostWantedBlack, MOST_WANTED_BLACK_PANEL}, // with the serial of the normal edition
			{"SLES-52725", 0x0197EBD0, Game::Underground2Europe, UNDERGROUND_2_EUROPE_PANEL},
			{"SLES-53557", 0x692CBA8E, Game::MostWantedEurope, MOST_WANTED_EUROPE_PANEL},
			{"SLES-53559", 0xCA2A1B04, Game::MostWantedEurope, MOST_WANTED_EUROPE_PANEL},
			{"SLES-53857", 0x805C3B3A, Game::MostWantedEurope, MOST_WANTED_EUROPE_PANEL}, // the Black Edition
			{"SLES-53558", 0x1FA82CDF, Game::MostWantedEurope2, MOST_WANTED_EUROPE_2_PANEL},
			{"SLES-51967", 0xFDA10318, Game::Underground, UNDERGROUND_PANEL}, // with everything where the US program has it
			{"SLUS-21494", 0x52565480, Game::CarbonCollectors, CARBON_COLLECTORS_PANEL},
			{"SLES-54321", 0xECCEEC09, Game::CarbonEurope, CARBON_EUROPE_PANEL},
			{"SLES-54492", 0xC2909885, Game::CarbonEuropeCollectors, CARBON_EUROPE_COLLECTORS_PANEL},
			{"SLES-54324", 0x26DFEE66, Game::CarbonRussian, CARBON_RUSSIAN_PANEL},
			{"SLUS-21355", 0x60A42FF5, Game::MidnightClub3Remix, MIDNIGHT_CLUB_3_REMIX_PANEL},
			{"SLUS-21355", 0x10BF5792, Game::MidnightClub3Remix, MIDNIGHT_CLUB_3_REMIX_PANEL}, // an altered copy of it
			{"SLES-53717", 0x208183AF, Game::MidnightClub3RemixEurope, MIDNIGHT_CLUB_3_REMIX_EUROPE_PANEL},
			{"SLES-52202", 0x73671EFD, Game::DownhillDominationEurope, DOWNHILL_DOMINATION_EUROPE_PANEL},
			{"SLES-53729", 0x0BC3B265, Game::ModernCombatEurope, MODERN_COMBAT_EUROPE_PANEL},
			{"SLES-55380", 0x8C913264, Game::SonicUnleashedEurope, SONIC_UNLEASHED_EUROPE_PANEL},
			{"SLES-54167", 0x247F025E, Game::CallOfDuty3Europe, CALL_OF_DUTY_3_EUROPE_PANEL},
			{"SLES-52584", 0x75BECC18, Game::Burnout3Europe, BURNOUT_3_EUROPE_PANEL},
			{"SLES-54490", 0xDE9722A5, Game::GodHandEurope, GOD_HAND_EUROPE_PANEL},
			{"SLES-53038", 0x7ADCB24A, Game::DevilMayCry3Europe, DEVIL_MAY_CRY_3_EUROPE_PANEL},
			{"SLES-54186", 0x18C9343F, Game::DevilMayCry3SpecialEurope, DEVIL_MAY_CRY_3_SPECIAL_EUROPE_PANEL},
			{"SLUS-21678", 0x428113C2, Game::Tenkaichi3, TENKAICHI_3_PANEL},
			{"SLES-54945", 0xA422BB13, Game::Tenkaichi3Europe, TENKAICHI_3_EUROPE_PANEL},
			{"SLPS-25815", 0xF28D21F1, Game::SparkingMeteor, SPARKING_METEOR_PANEL},
			{"SLUS-20001", 0x67454C1E, Game::TekkenTag, TEKKEN_TAG_PANEL},
			{"SCES-50001", 0xD07E8F35, Game::TekkenTagEurope, TEKKEN_TAG_EUROPE_PANEL},
			{"SLPS-20015", 0x06979F19, Game::TekkenTagJapan, TEKKEN_TAG_JAPAN_PANEL},
			{"SCUS-97167", 0x2D368982, Game::PaRappa2, PARAPPA_2_PANEL},
			{"SCES-50408", 0x326339BF, Game::PaRappa2Europe, PARAPPA_2_EU_PANEL},
			{"SLUS-20238", 0x103B5706, Game::WrathOfCortex, WRATH_OF_CORTEX_PANEL},
			{"SLUS-20238", 0x5188ABCA, Game::WrathOfCortexRevised, WRATH_OF_CORTEX_REVISED_PANEL},
			{"SLUS-21778", 0xCDE9832D, Game::Dokapon, DOKAPON_PANEL},
			{"SLUS-21269", 0x28703748, Game::Bully, BULLY_PANEL},
			{"SLUS-21003", 0x6FF45DB2, Game::Nascar, NASCAR_PANEL},
			{"SLUS-21242", 0xD224D348, Game::BurnoutRevenge, BURNOUT_REVENGE_PANEL},
			{"SLES-53507", 0x7E83CC5B, Game::BurnoutRevengeEurope, BURNOUT_REVENGE_EUROPE_PANEL},
			{"SLUS-20998", 0x2A4B60EB, Game::Budokai3, BUDOKAI_3_PANEL},
			{"SLUS-20787", 0x9B85B093, Game::SmackDown, SMACK_DOWN_PANEL},
			{"SLES-52036", 0xF418F2EC, Game::SmackDownEurope, SMACK_DOWN_EUROPE_PANEL},
			{"SLUS-20388", 0x339A0B8C, Game::FatalFrame, FATAL_FRAME_PANEL},
			{"SLUS-21757", 0x436D2C83, Game::KungFuPanda, KUNG_FU_PANDA_PANEL},
			{"SLUS-21672", 0xA46E2D44, Game::GuitarHero, GUITAR_HERO_PANEL},
			{"SLUS-21436", 0x34C62B5C, Game::JustCause, JUST_CAUSE_PANEL},
			{"SLES-54137", 0x5CC61637, Game::JustCauseEurope, JUST_CAUSE_EUROPE_PANEL},
			{"SLUS-20362", 0x1D2818AF, Game::HotPursuit, HOT_PURSUIT_PANEL},
			{"SLPS-25100", 0x26173F9A, Game::TekkenFour, TEKKEN_FOUR_PANEL},
			{"SLUS-21022", 0x6B17B39F, Game::WarriorWithin, WARRIOR_WITHIN_PANEL},
			{"SLES-52822", 0x105CC366, Game::WarriorWithinEurope, WARRIOR_WITHIN_EUROPE_PANEL},
			{"SLES-55671", 0xCB325472, Game::Fifa14, FIFA_14_PANEL},
			{"SLES-55672", 0xCB325472, Game::Fifa14, FIFA_14_PANEL},
			{"SLPS-25529", 0x4E811100, Game::Ultraman, ULTRAMAN_PANEL},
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

	Frame Sample(Game game, std::span<const u8> memory, bool hardcore, s32 last_scene)
	{
		Frame frame{};
		const Panel* panel = FindPanel(game);
		if (hardcore || !panel)
			return frame;
		if (panel->side_by_side)
			frame[Scene] = last_scene;
		// A reader that gives up half way must not leave values behind.
		if (memory.size() < MEMORY_SIZE || !panel->read(Memory{memory.first(MEMORY_SIZE)}, frame))
			frame = {};
		else
			frame[Valid] = 1;
		frame[Id] = static_cast<s32>(game);
		return frame;
	}

	std::vector<Switch> FixedSwitches(const Memory& m, std::span<const Switch> words)
	{
		std::vector<Switch> switches(words.begin(), words.end());
		for (Switch& s : switches)
		{
			const u32 value = m.Read(s.address) & s.bits;
			if (value != s.shown && value != s.hidden)
				return {};
			s.marked = value == s.hidden;
		}
		return switches;
	}

	bool OwnDisplay::Update(Game game, std::span<u8> memory, u32 items, bool hardcore)
	{
		if (hardcore)
			items = 0;
		if (!items && m_taken.empty() && !m_look_for_marks)
			return false;
		const Panel* panel = FindPanel(game);
		if (!panel || !panel->switches || memory.size() < MEMORY_SIZE)
			return false;
		const Memory m{memory.first(MEMORY_SIZE)};
		const std::vector<Switch> switches = panel->switches(m);
		if (!switches.empty())
			m_look_for_marks = false;

		std::optional<bool> readable;
		const auto has_gauges = [&]() {
			if (!readable)
			{
				Frame frame{};
				readable = panel->readable ? panel->readable(m) : panel->read(m, frame);
			}
			return *readable;
		};
		bool wrote = false;
		const auto write = [&](u32 address, u32 bits, u32 value) {
			const u32 word = m.Read(address), changed = (word & ~bits) | value;
			std::memcpy(memory.data() + address, &changed, sizeof(changed));
			wrote |= changed != word;
		};
		const auto turn = [&](const Switch& s, u32 value) {
			write(s.address, s.bits, value);
			for (const Nudge& n : s.nudges)
			{
				if (n.address && n.address % sizeof(u32) == 0 && n.address <= MEMORY_SIZE - sizeof(u32))
					write(n.address, n.bits, n.value);
			}
		};
		const auto is_same = [](const auto& a, const auto& b) { return a.address == b.address && a.bits == b.bits; };

		std::vector<Taken> taken;
		for (const Switch& s : switches)
		{
			// What is read outside of the memory is 0, which can look like something that shows.
			if (s.address % sizeof(u32) || s.address > MEMORY_SIZE - sizeof(u32))
				continue;
			const u32 value = m.Read(s.address) & s.bits;
			bool off = s.marked || (value == s.hidden && std::ranges::any_of(m_taken, [&](const Taken& t) { return is_same(t, s); }));
			if ((items & s.items) == s.items)
			{
				// Also when the game has written its own value again.
				if (value != s.hidden && has_gauges())
				{
					turn(s, s.hidden);
					off = true;
				}
			}
			else if (off)
			{
				turn(s, s.shown);
				off = false;
			}
			if (off)
			{
				const u32 proof = s.proof ? s.proof : s.address;
				taken.push_back({s.items, s.address, s.bits, s.hidden, s.shown, proof, m.Read(proof)});
			}
		}
		// The game can be without a switch that it had before: while it loads something, or because the object is gone.
		for (const Taken& t : m_taken)
		{
			if (std::ranges::any_of(switches, [&](const Switch& s) { return is_same(t, s); }) ||
				(m.Read(t.address) & t.bits) != t.hidden || m.Read(t.proof) != t.proven)
				continue;
			if ((items & t.items) == t.items)
				taken.push_back(t);
			else
				write(t.address, t.bits, t.shown);
		}
		m_taken = std::move(taken);
		return wrote;
	}
} // namespace GamePanels
