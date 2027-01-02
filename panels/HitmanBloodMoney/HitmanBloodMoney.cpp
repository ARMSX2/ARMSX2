// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Hitman: Blood Money (USA, SLUS-21108, CRC 13E1AD6A). One global pointer (g_pGameData) leads to the HUD (ZOSD),
// the equipped weapon display (ZWeaponDisplay), the in-game map (CIngameMap), the player (ZHitman3), and the mission
// controller (ZHM3LevelControl). Moving the health frame, health bar, disguise/tension bar, and weapon display off
// screen and setting ZOSD's compass skip flag to a self-marking value keeps crosshairs, action/pickup/container menus,
// subtitles, and hints on the main screen.

#include "GamePanels/HitmanBloodMoneyFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <zlib.h>

namespace GamePanels
{
	namespace
	{
		// ---- Program verification & globals (SLUS-21108, CRC 0x13E1AD6A) ----

		constexpr struct
		{
			u32 address, word;
		} CODE_WORDS[] = {
			{0x3a45b0, 0x920f0011}, // lbu $15, 0x11($16) (ZOSD::m_bDrawOSD)
			{0x3a46ac, 0x920f0018}, // lbu $15, 0x18($16) (ZOSD::m_bDrawBottomOSD)
			{0x3a48d0, 0x920f0031}, // lbu $15, 0x31($16) (ZOSD::m_bIsM00AndConsole)
		};

		constexpr u32 G_SYS_INTERFACE = 0x4a6fb4;
		constexpr u32 G_GAME_DATA = 0x4a6fc8;
		constexpr u32 G_RENDER_DLL = 0x4a6fcc;
		constexpr u32 G_PRIM_TABLE = 0x4a70c0;
		constexpr u32 G_GEOM_BUFFER = 0x4cf98c;
		constexpr u32 G_ENGINE_DATA = 0x52dd00; // g_pEngineData (verified in SLUS_211.08 ZCHAROBJ::SetTextId)
		constexpr u32 G_DRAW_OSD = 0x5340dc;
		constexpr u32 G_LEVEL_STATS = 0x54a970; // ZHM3LevelControl::m_stats (sStatStruct, 268 bytes)
		constexpr u32 ENGINEDATA_LOCALE_RESOURCES = 0x98;
		constexpr u32 RESCOL_BUFFER = 0x04;

		// Vtable pointers stored at offset 0 of each heap object (vtable symbol + 0x08).
		constexpr u32 VPTR_GAME_DATA = 0x57cb88;
		constexpr u32 VPTR_OSD = 0x578cc0;
		constexpr u32 VPTR_WEAPON_DISPLAY = 0x5799e8;
		constexpr u32 VPTR_GUI = 0x579ba8;
		constexpr u32 VPTR_INGAME_MAP = 0x579038;
		constexpr u32 VPTR_HITMAN = 0x570150;
		constexpr u32 VPTR_ZGROUP = 0x553440;
		constexpr u32 VPTR_ZROOM = 0x556d40;

		// ZSysInterface
		constexpr u32 SYS_LEVEL_TIME = 0x28; // elapsed mission time in 1/1024-second ticks (Engine__Gettime 0x269350)
		constexpr u32 SYS_SCREEN_W = 0x64;
		constexpr u32 SYS_CUTSCENE_MGR = 0x950;
		constexpr u32 CUTSCENE_ACTIVE = 0x300;

		// ZHM3GameData
		constexpr u32 GD_XML_GUI_HOLDER = 0xa1c;
		constexpr u32 GD_HITMAN = 0xa40;
		constexpr u32 GD_LEVEL_CONTROL = 0xa48;
		constexpr u32 GD_OSD = 0xa4c;
		constexpr u32 GD_GUI = 0xa50;
		constexpr u32 GD_INGAME_MAP = 0xa54;
		constexpr u32 GD_LEVEL_LINKING = 0xa58;
		constexpr u32 LINKING_PROFILE_BASE = 0x08;
		constexpr u32 LINKING_PROFILE_IDX = 0x5c04;
		constexpr u32 LINKING_DIFFICULTY = 0x5c0c;
		constexpr u32 LINKING_PROFILE_STRIDE = 0x16f0;
		constexpr u32 LINKING_LEVEL_NUM = 0x64;
		constexpr u32 MAX_PROFILES = 4;
		constexpr u32 MAX_LEVELS = 13;

		// sStatStruct offsets (at G_LEVEL_STATS = 0x54a970, verified from ZRatingSystem::CalculateRating 0x406734)
		constexpr u32 STAT_WITNESSES = 0x3c;
		constexpr u32 STAT_ENEMIES_KILLED = 0x40;
		constexpr u32 STAT_ENEMIES_WOUNDED = 0x48;
		constexpr u32 STAT_POLICE_KILLED = 0x50;
		constexpr u32 STAT_POLICE_WOUNDED = 0x54;
		constexpr u32 STAT_INNOCENTS_KILLED = 0x58;
		constexpr u32 STAT_INNOCENTS_WOUNDED = 0x5c;
		constexpr u32 STAT_TARGETS_KILLED = 0x6c;
		constexpr u32 STAT_SUIT_LEFT = 0xa4;
		constexpr u32 STAT_MAIN_TARGET_NUM = 0xc0;
		constexpr u32 STAT_FRISK_FAILED = 0xc8;
		constexpr u32 STAT_BODIES_FOUND = 0xd0;
		constexpr u32 STAT_TARGET_BODIES_FOUND = 0xd4;
		constexpr u32 STAT_SEDATED_BODIES_FOUND = 0xd8;
		constexpr u32 STAT_BLOOD_TRAILS_FOUND = 0xdc;
		constexpr u32 STAT_CAUGHT_ON_TAPE = 0xec;
		constexpr u32 STAT_CUSTOM_WEAPON_LEFT = 0xf4;

		// Exact ZRatingSystem::m_afRatingCalcIndex table from 0x5b8a98 (34 floats).
		constexpr float RATING_CALC_INDEX[34] = {
			0.0f, 1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 3.25f, 3.5f, 3.75f, 4.0f, 4.13f, 4.25f, 4.38f, 4.5f, 4.63f, 4.75f, 4.88f,
			5.0f, 5.06f, 5.13f, 5.19f, 5.25f, 5.31f, 5.38f, 5.44f, 5.5f, 5.56f, 5.63f, 5.69f, 5.75f, 5.81f, 5.88f, 5.94f, 6.0f,
		};

		// ZOSD
		constexpr u32 OSD_DRAW_OSD = 0x11;
		constexpr u32 OSD_DRAW_INGAME_MENU = 0x14;
		constexpr u32 OSD_DRAW_INVENTORY_MENU = 0x15;
		constexpr u32 OSD_DRAW_CHEATS_MENU = 0x17;
		constexpr u32 OSD_DRAW_WEAPON = 0x19;
		constexpr u32 OSD_M13_ONLY_HEALTH = 0x1f;
		constexpr u32 OSD_INITS_DONE = 0x30;
		constexpr u32 OSD_HIDE_COMPASS = 0x31; // m_bIsM00AndConsole: 0=shown, 1=M00, 2=hidden by panel
		constexpr u32 OSD_WEAPON_POS_X = 0x7c;
		constexpr u32 OSD_WEAPON_SYM_POS_X = 0x88;
		constexpr u32 OSD_WEAPON_DISPLAY = 0x98;
		constexpr u32 OSD_WEAPON_SID = 0xa0;
		constexpr u32 OSD_HITPOINTS = 0xb8;
		constexpr u32 OSD_COMPASS_SCALE = 0x158;
		constexpr u32 OSD_TENSE = 0x160;
		constexpr u32 OSD_DISGUISE = 0x188;
		constexpr u32 OSD_VISIBILITY = 0x190;
		constexpr u32 OSD_SPRITE_INFO = 0x2d8;
		constexpr u32 OSD_HEALTH_BAR_POS_X = 0x390;
		constexpr u32 OSD_HEALTH_BG_POS_X = 0x39c;
		constexpr u32 OSD_TENSE_BAR_POS_X = 0x428;

		constexpr s32 SI_NUM_OF_SPRITES = 17;
		constexpr u32 SPRITE_INFO_SIZE = 12;

		// ZWeaponDisplay (inherits ZSimpleDisplay), ZCHAROBJ & ZLINEOBJ
		constexpr u32 WD_TEXT_FRONT = 0x30; // ZSimpleDisplay::m_pCurrentTextFront (ZCHAROBJ*/ZLINEOBJ*)
		constexpr u32 CHAROBJ_TEXT_PTR = 0x8c; // ZCHAROBJ::m_szTextPtr (ZRTStringObject*)
		constexpr u32 LINEOBJ_TEXT_PTR = 0x9c; // ZLINEOBJ::m_szText (const char*)
		constexpr u32 WD_TOTAL_STRING = 0x5c;
		constexpr u32 WD_BULLETS = 0x98;
		constexpr u32 WD_SPARE = 0x9c;
		constexpr u32 WD_SHOW_WEAPON = 0xa0;
		constexpr u32 WD_SHOW_BULLETS = 0xa1;

		// ZHitman3 & ZGui
		constexpr u32 HITMAN_BASE_GEOM = 0x04;
		constexpr u32 HITMAN_CUTSCENE = 0x88;
		constexpr u32 HITMAN_STATUS_FLAGS = 0x388;
		constexpr u32 HITMAN_DEAD_BIT = 1u << 18;
		constexpr u32 HITMAN_HITPOINTS = 0xf54;     // ZHitman3::m_fHitpoints (verified in SLUS_211.08 0x32305c)
		constexpr u32 HITMAN_MAX_HITPOINTS = 0xf58; // ZHitman3::m_fMaxHitpoints (verified in SLUS_211.08 0x32306c)
		constexpr u32 GUI_MENU_FLAGS = 0x50;
		constexpr u32 GUI_OPEN_MASK = 0x1df; // bits 0..4, 6..8 checked in ZGui::MenusClosed()

		// ZHM3LevelControl
		constexpr u32 LC_TARGETS = 0x1bc; // m_arTargets[6] (ZGEOM refs of contract targets)
		constexpr u32 LC_TARGETS_KILLED_WITH = 0x1d4; // m_arTargetsKilledWith[6] (non-zero once eliminated)
		constexpr u32 LC_OBJ_HIDDEN = 0x2b8;
		constexpr u32 LC_OBJ_COMPLETED = 0x2bc;
		constexpr u32 LC_WITNESSES_COUNT = 0x474 + 0x14;

		// CIngameMap, CMapIconDraw & REFTAB
		constexpr u32 MAP_LEGEND_GROUP = 0x1a8; // m_pLegendGroup (ZGROUP*, bit 3392 / 8)
		constexpr u32 MAP_GROUPS_REFTAB = 0x1b0;
		constexpr u32 MAP_ICON_DRAW = 0x1d0;
		constexpr u32 MAP_ICONS_REFTAB = 0x1d4;
		constexpr u32 MAP_TEXTS_REFTAB = 0x1f0; // m_rtTexts (REFTAB of 0x98-byte SMapText, verified 0x3ab384)
		constexpr u32 MAP_CURRENT_GROUP = 0x2ac;
		constexpr u32 SMAPTEXT_VISIBLE = 0x04;
		constexpr u32 SMAPTEXT_TEXT = 0x05;
		constexpr u32 ICON_DRAW_PRIMS = 0x4b9c;
		constexpr u32 REFTAB_FIRST_BLK = 0x04;
		constexpr u32 REFTAB_POOL_SIZE = 0x0c;
		constexpr u32 REFTAB_COUNT = 0x14;
		constexpr u32 REFTAB_ENTRY_WORDS = 0x18;
		constexpr u32 REFTAB_BLK_NEXT = 0x04;
		constexpr u32 REFTAB_BLK_DATA = 0x10;
		constexpr u32 MOST_ICONS = 256;
		constexpr u32 MOST_MAP_GROUPS = 32;
		constexpr u32 MOST_MAP_LABELS = 32;

		// ZBaseGeom, ZGROUP & ZGeomBuffer
		constexpr u32 BASEGEOM_MAT = 0x00;
		constexpr u32 BASEGEOM_POS = 0x24;
		constexpr u32 BASEGEOM_CEN = 0x30;
		constexpr u32 BASEGEOM_CONTROL = 0x3c; // bit 10 (0x400) = hidden (checked in CIngameMap::IsIconVisible)
		constexpr u32 BASEGEOM_SIZE = 0x40;
		constexpr u32 BASEGEOM_PARENT = 0x50;
		constexpr u32 BASEGEOM_ROOM_LIST = 0x5a; // m_iRoomListNr (u16, 1-based index into ZGeomBuffer + 0x2c)
		constexpr u32 BASEGEOM_NEXT_IDX = 0x5e;
		constexpr u32 BASEGEOM_GEOM = 0x60;
		constexpr u32 BASEGEOM_PRIM = 0x68;
		constexpr u32 GROUP_FIRST_CHILD = 0x3c;
		constexpr u32 GEOMBUF_POOL = 0x0c;
		constexpr u32 GEOMBUF_ROOM_LISTS = 0x2c;
		constexpr u32 ROOM_LIST_STRIDE = 0x1c;
		constexpr u32 POOL_STRIDE = 0x04;
		constexpr u32 POOL_CAP = 0x08;
		constexpr u32 POOL_BASE = 0x0c;
		constexpr u32 POOL_GEN = 0x10;

		// SPrims / SPrimStripsPS2 / ZPrimChunk
		constexpr u32 PRIM_NEXT = 0x08;
		constexpr u32 PRIM_DRAW_MODE = 0x10; // SPrimDrawSetup::lDrawMode (bit 0x4000 = alpha blend)
		constexpr u32 PRIM_DIFFUSE = 0x14;   // SPrimDrawSetup::lDiffuseColor (PS2 GS RGBA 0..0x80)
		constexpr u32 PRIM_VERTICES = 0x20;
		constexpr u32 PRIM_CHUNKS = 0x3c;
		constexpr u32 PRIM_NR_CHUNKS = 0x43;
		constexpr u32 CHUNK_SIZE = 28;
		constexpr int MAP_TEX_SIZE = 768;

		// ZRenderDll & ZTexturePS2
		constexpr u32 RENDER_PRIM_READY = 0x20;
		constexpr u32 RENDER_TEX_READY = 0x30;
		constexpr u32 RENDER_TEX_TABLE = 0xc0;
		constexpr u32 TEX_NAME = 0x14;
		constexpr u32 TEX_COLOR_INFO = 0x44;
		constexpr u32 TEX_PALETTE = 0x48;
		constexpr u32 TEX_PIXELS = 0x4c;

		// Exact screen positions initialized once by ZOSD::InitElementPositions().
		constexpr u32 SHOWN_HEALTH_BG_X = 0x42400000; // 48.0f
		constexpr u32 SHOWN_HEALTH_BAR_X = 0x424c0000; // 51.0f
		constexpr u32 SHOWN_TENSE_BAR_X = 0x42960000; // 75.0f
		constexpr u32 OFF_SCREEN_X = 0x461c4000; // 10000.0f
		constexpr u32 COMPASS_BYTE_MASK = 0x0000ff00;
		constexpr u32 COMPASS_HIDDEN_MARK = 0x00000200; // byte +0x31 = 2 (self-marking; game only writes 0 or 1)

		// Map icon indices (CMapObject::EIconType)
		constexpr s32 ICON_EXIT = 8;
		constexpr s32 ICON_HITMAN = 10;
		constexpr s32 ICON_TARGET = 13;
		constexpr s32 ICON_NONE = 14;
		constexpr s32 ICON_TARGET_DEAD = 18;
		constexpr s32 ICON_OPT_TARGET = 28;
		constexpr s32 ICON_OPT_TARGET_DEAD = 29;
		constexpr s32 ICON_COUNT = 30;

		// Glacier Engine world units are centimetres (100 = 1 m). Matches Kotlin's max zoom corner cutoff (130 m * 1.45 = 188.5 m).
		constexpr float RADAR_MAX_DIST = 18850.0f;
		constexpr float FLOOR_BAND = 260.0f;

		struct State
		{
			u32 sys, gd, osd, wd, gui, hitman, map, lc;
			s32 level;
		};

		bool CodeMatches(const Memory& m)
		{
			for (const auto& check : CODE_WORDS)
			{
				if (m.Read(check.address) != check.word)
					return false;
			}
			return true;
		}

		s32 ReadLevelNum(const Memory& m, u32 gd)
		{
			const u32 base = gd + GD_LEVEL_LINKING + LINKING_PROFILE_BASE;
			const u32 idx = m.Read(base + LINKING_PROFILE_IDX);
			if (idx >= MAX_PROFILES)
				return -1;
			const s32 level = m.Read<s32>(base + idx * LINKING_PROFILE_STRIDE + LINKING_LEVEL_NUM);
			return (level >= 0 && level < static_cast<s32>(MAX_LEVELS)) ? level : -1;
		}

		std::optional<State> FindState(const Memory& m)
		{
			if (!CodeMatches(m))
				return std::nullopt;
			const u32 sys = m.Object(G_SYS_INTERFACE);
			const u32 gd = m.Object(G_GAME_DATA);
			if (!sys || !gd || m.Read(gd) != VPTR_GAME_DATA)
				return std::nullopt;
			const u32 osd = m.Object(gd + GD_OSD);
			const u32 gui = m.Object(gd + GD_GUI);
			const u32 hitman = m.Object(gd + GD_HITMAN);
			if (!osd || m.Read(osd) != VPTR_OSD || !gui || m.Read(gui) != VPTR_GUI || !hitman || m.Read(hitman) != VPTR_HITMAN)
				return std::nullopt;
			const u32 wd = m.Object(osd + OSD_WEAPON_DISPLAY);
			if (!wd || m.Read(wd) != VPTR_WEAPON_DISPLAY)
				return std::nullopt;
			const u32 map = m.Object(gd + GD_INGAME_MAP);
			const u32 valid_map = (map && m.Read(map) == VPTR_INGAME_MAP) ? map : 0;
			const u32 lc = m.Object(gd + GD_LEVEL_CONTROL);
			return State{sys, gd, osd, wd, gui, hitman, valid_map, lc, ReadLevelNum(m, gd)};
		}

		bool MenusClosed(const Memory& m, const State& s)
		{
			if (m.Read(s.gui + GUI_MENU_FLAGS) & GUI_OPEN_MASK)
				return false;
			const u32 holder = m.Object(s.gd + GD_XML_GUI_HOLDER);
			const u32 xml = holder ? m.Object(holder + 4) : 0;
			if (xml && m.Read(xml + 0x31c) != 0)
				return false;
			return true;
		}

		bool IsPlaying(const Memory& m, const State& s)
		{
			if (!m.Read(G_DRAW_OSD) || !m.Read<u8>(s.osd + OSD_INITS_DONE) || !m.Read<u8>(s.osd + OSD_DRAW_OSD))
				return false;
			if (m.Read<u8>(s.osd + OSD_DRAW_INGAME_MENU) || m.Read<u8>(s.osd + OSD_DRAW_INVENTORY_MENU) ||
				m.Read<u8>(s.osd + OSD_DRAW_CHEATS_MENU))
				return false;
			if (!MenusClosed(m, s))
				return false;
			if (m.Read(s.hitman + HITMAN_STATUS_FLAGS) & HITMAN_DEAD_BIT)
				return false;
			if (m.Read<u8>(s.hitman + HITMAN_CUTSCENE))
				return false;
			const u32 cut_mgr = m.Object(s.sys + SYS_CUTSCENE_MGR);
			if (cut_mgr && m.Read(cut_mgr + CUTSCENE_ACTIVE))
				return false;
			return true;
		}

		s32 Share(float value)
		{
			if (!std::isfinite(value) || value <= 0.0f)
				return 0;
			return static_cast<s32>(std::min(value, 1.0f) * 1000.0f + 0.5f);
		}

		struct Transform
		{
			std::array<float, 9> mat;
			std::array<float, 3> pos;
		};

		// Converts Glacier's ZBaseGeom::m_mMat (Row0=Z, Row1=Y, Row2=X; verified from mreset 0x121984 and
		// GetRootPoint_Asm 0x2be600) into standard basis rows: out.mat[0..2]=X, out.mat[3..5]=Y, out.mat[6..8]=Z.
		bool ReadRootTransform(const Memory& m, u32 base_geom, Transform& out)
		{
			if (!base_geom)
				return false;
			std::array<u32, 16> chain{};
			int depth = 0;
			for (u32 cur = base_geom; cur && depth < static_cast<int>(chain.size()); cur = m.Object(cur + BASEGEOM_PARENT))
				chain[depth++] = cur;
			if (depth == 0)
				return false;
			out.mat = {1, 0, 0, 0, 1, 0, 0, 0, 1};
			out.pos = {0, 0, 0};
			for (int i = depth - 1; i >= 0; i--)
			{
				const u32 node = chain[i];
				std::array<float, 9> raw{};
				std::array<float, 3> lp{};
				for (u32 k = 0; k < 9; k++)
					raw[k] = m.Read<float>(node + BASEGEOM_MAT + k * 4);
				for (u32 k = 0; k < 3; k++)
					lp[k] = m.Read<float>(node + BASEGEOM_POS + k * 4);
				if (!std::isfinite(lp[0]) || !std::isfinite(lp[1]) || !std::isfinite(lp[2]) || !std::isfinite(raw[0]) ||
					!std::isfinite(raw[8]))
					return false;
				// Reorder Glacier's {Row0=Z, Row1=Y, Row2=X} into standard {Row0=X, Row1=Y, Row2=Z}.
				const std::array<float, 9> lm = {
					raw[6], raw[7], raw[8],
					raw[3], raw[4], raw[5],
					raw[0], raw[1], raw[2],
				};
				std::array<float, 3> np{};
				for (int c = 0; c < 3; c++)
					np[c] = out.pos[c] + lp[0] * out.mat[c] + lp[1] * out.mat[3 + c] + lp[2] * out.mat[6 + c];
				std::array<float, 9> nm{};
				for (int r = 0; r < 3; r++)
				{
					for (int c = 0; c < 3; c++)
						nm[r * 3 + c] = lm[r * 3 + 0] * out.mat[c] + lm[r * 3 + 1] * out.mat[3 + c] + lm[r * 3 + 2] * out.mat[6 + c];
				}
				out.pos = np;
				out.mat = nm;
			}
			return true;
		}

		u32 GeomRefToBasePtr(const Memory& m, u32 ref)
		{
			if (!ref)
				return 0;
			const u32 geom_buf = m.Object(G_GEOM_BUFFER);
			const u32 pool = geom_buf ? m.Object(geom_buf + GEOMBUF_POOL) : 0;
			if (!pool)
				return 0;
			const u32 stride = m.Read(pool + POOL_STRIDE);
			const u32 base = m.Object(pool + POOL_BASE);
			if (!stride || stride > 0x400 || !base)
				return 0;
			if (ref & 0x40000000u)
			{
				const u32 idx = (ref & 0x3fffffffu) / 0x70u;
				const u32 addr = base + idx * stride;
				return (addr >= 0x100000 && addr <= MEMORY_SIZE - 0x70) ? addr : 0;
			}
			const u32 cap = m.Read(pool + POOL_CAP);
			const u32 gen_table = m.Object(pool + POOL_GEN);
			if (!cap || !gen_table)
				return 0;
			const u32 slot = (ref - 1) % cap;
			const s16 gen = static_cast<s16>((ref - 1) / cap);
			if (m.Read<s16>(gen_table + slot * 2) != gen)
				return 0;
			const u32 addr = base + slot * stride;
			return (addr >= 0x100000 && addr <= MEMORY_SIZE - 0x70) ? addr : 0;
		}

		bool LookupLocaleText(const Memory& m, const char* key, char* out, size_t out_cap);

		void PackFloorName(const Memory& m, u32 str_ptr, s32* dst, u32 max_words)
		{
			if (!str_ptr)
				return;
			char raw[64]{};
			for (size_t i = 0; i + 1 < sizeof(raw) && str_ptr + i < MEMORY_SIZE; i++)
			{
				const u8 ch = m.Read<u8>(str_ptr + static_cast<u32>(i));
				if (ch == 0)
					break;
				raw[i] = static_cast<char>(ch);
			}
			if (!raw[0])
				return;
			char resolved[32]{};
			const char* text = raw;
			if (LookupLocaleText(m, raw, resolved, sizeof(resolved)))
			{
				text = resolved;
			}
			else
			{
				for (const char* q = raw; *q; q++)
					if (*q == '/')
						text = q + 1;
			}
			for (u32 i = 0; i < max_words * 4 - 1 && text[i]; i++)
			{
				const u8 ch = static_cast<u8>(text[i]);
				if (ch < 0x20 || ch > 0x7e)
					continue;
				dst[i / 4] |= static_cast<s32>(static_cast<u32>(ch) << ((i % 4) * 8));
			}
		}

		void PackAsciiString(const Memory& m, u32 str_ptr, s32* dst, u32 max_words)
		{
			if (!str_ptr)
				return;
			for (u32 i = 0; i < max_words * 4 - 1; i++)
			{
				const u8 ch = m.Read<u8>(str_ptr + i);
				if (!ch)
					break;
				if (ch < 0x20 || ch > 0x7e)
					continue;
				dst[i / 4] |= static_cast<s32>(static_cast<u32>(ch) << ((i % 4) * 8));
			}
		}

		u32 ReadTextObjStrPtr(const Memory& m, u32 text_obj)
		{
			if (!text_obj)
				return 0;
			// ZCHAROBJ::m_szTextPtr (+0x8c) points to a ZRTStringObject whose inline ASCII string starts at +0x0c
			// (verified from ZStringMemoryManager::GetStringObject 0x127258).
			const u32 rt_str = m.Object(text_obj + CHAROBJ_TEXT_PTR);
			if (rt_str && rt_str + 0x0c < MEMORY_SIZE - 16)
			{
				const u8 ch = m.Read<u8>(rt_str + 0x0c);
				if (ch >= 0x20 && ch <= 0x7e)
					return rt_str + 0x0c;
			}
			// ZLINEOBJ::m_szText (+0x9c) is a direct char* fallback.
			const u32 p_line = m.Object(text_obj + LINEOBJ_TEXT_PTR);
			if (p_line)
			{
				const u8 ch = m.Read<u8>(p_line);
				if (ch >= 0x20 && ch <= 0x7e)
					return p_line;
			}
			return 0;
		}

		void PackWeaponName(const Memory& m, u32 wd, s32* dst)
		{
			const u32 text_obj = m.Object(wd + WD_TEXT_FRONT);
			u32 str_ptr = ReadTextObjStrPtr(m, text_obj);
			if (!str_ptr)
				str_ptr = m.Object(wd + WD_TOTAL_STRING);
			PackAsciiString(m, str_ptr, dst, HitmanBloodMoneyFrame::NAME_WORDS);
		}

		float CalcStatForRating(u32 count, u32 weight)
		{
			const u32 idx = std::min(count, 33u);
			return RATING_CALC_INDEX[idx] * static_cast<float>(weight);
		}

		// Exact 1:1 port of ZRatingSystem::CalculateRating (0x406734) on ZHM3LevelControl::m_stats (0x54a970).
		// Returns (eViolence << 4) | eNoise where each is 0..6 (0x00 = Silent Assassin).
		s32 CalculateProjectedRating(const Memory& m, const State& s)
		{
			const u32 diff = m.Read(s.gd + GD_LEVEL_LINKING + LINKING_DIFFICULTY);
			const auto stat = [&](u32 off) -> u32 {
				const u32 v = m.Read(G_LEVEL_STATS + off);
				return v < 10000u ? v : 0u;
			};

			float noise = 0.0f;
			noise += CalcStatForRating(stat(STAT_FRISK_FAILED), 6);
			noise += CalcStatForRating(stat(STAT_BLOOD_TRAILS_FOUND), 6);
			const u32 bodies = stat(STAT_BODIES_FOUND) + (diff >= 2 ? stat(STAT_TARGET_BODIES_FOUND) : 0u);
			noise += CalcStatForRating(bodies, 6);
			noise += CalcStatForRating(stat(STAT_SEDATED_BODIES_FOUND), 6);
			noise += CalcStatForRating(stat(STAT_WITNESSES), 8);
			noise += CalcStatForRating(stat(STAT_CAUGHT_ON_TAPE), 10);
			if (diff == 3)
			{
				if (stat(STAT_CUSTOM_WEAPON_LEFT))
					noise += 5.0f;
				if (stat(STAT_SUIT_LEFT))
					noise += 5.0f;
			}
			noise = std::min(noise, 100.0f);
			const s32 e_noise = std::clamp(static_cast<s32>(std::ceil(noise * 0.06f)), 0, 6);

			float violence = 0.0f;
			violence += CalcStatForRating(stat(STAT_INNOCENTS_KILLED), 12);
			violence += CalcStatForRating(stat(STAT_INNOCENTS_WOUNDED), 6);
			violence += CalcStatForRating(stat(STAT_ENEMIES_KILLED), 6);
			violence += CalcStatForRating(stat(STAT_ENEMIES_WOUNDED), 3);
			violence += CalcStatForRating(stat(STAT_POLICE_KILLED), 9);
			violence += CalcStatForRating(stat(STAT_POLICE_WOUNDED), 5);
			violence = std::min(violence, 100.0f);
			const s32 e_violence = std::clamp(static_cast<s32>(std::ceil(violence * 0.06f)), 0, 6);

			return (e_violence << 4) | e_noise;
		}

		// Exact 1:1 port of ZBaseGeom::GetOwnerRoom (0x11e6f4) including GetDynamicParentPtr (0x11ba0c).
		u32 GetOwnerRoomBaseGeom(const Memory& m, u32 bg)
		{
			if (!bg)
				return 0;
			const u32 ctrl = m.Read(bg + BASEGEOM_CONTROL);
			if ((ctrl & 0x40040000u) == 0)
				return 0;
			const u32 geom_buf = m.Object(G_GEOM_BUFFER);
			if (!geom_buf)
				return 0;
			if (ctrl & 0x40000000u)
			{
				const u16 dyn_idx = m.Read<u16>(bg + BASEGEOM_ROOM_LIST);
				const u32 pool = m.Object(geom_buf + GEOMBUF_POOL);
				const u32 pool_base = pool ? m.Object(pool + POOL_BASE) : 0;
				if (!dyn_idx || !pool_base)
					return 0;
				bg = pool_base + static_cast<u32>(dyn_idx - 1) * 0x70u;
				if (bg > MEMORY_SIZE - 0x70u)
					return 0;
			}
			const u16 idx = m.Read<u16>(bg + BASEGEOM_ROOM_LIST);
			const u32 list_base = m.Object(geom_buf + GEOMBUF_ROOM_LISTS);
			if (!idx || !list_base)
				return 0;
			const u32 rl = list_base + static_cast<u32>(idx - 1) * ROOM_LIST_STRIDE;
			if (rl > MEMORY_SIZE - ROOM_LIST_STRIDE || m.Read<u8>(rl + 0x18) == 0)
				return 0;
			const u32 room_geom = m.Object(rl);
			return room_geom ? m.Object(room_geom + 4) : 0;
		}

		// Returns true if bg (or its owner room) has either target_a or target_b in its ZBaseGeom::m_pParent chain.
		// Also rejects any geom under legend_bg in the same single parent walk.
		bool IsIconInActiveGroup(const Memory& m, u32 bg, u32 target_a, u32 target_b, u32 legend_bg)
		{
			if (!bg)
				return false;
			if (legend_bg)
			{
				for (u32 p = bg, d = 0; p && d < 14; p = m.Object(p + BASEGEOM_PARENT), d++)
					if (p == legend_bg)
						return false;
			}
			if (!target_a && !target_b)
				return true;
			const u32 owner_room = GetOwnerRoomBaseGeom(m, bg);
			for (u32 root : {owner_room, bg})
			{
				for (u32 p = root, d = 0; p && d < 16; p = m.Object(p + BASEGEOM_PARENT), d++)
				{
					if (p == target_a || (target_b && p == target_b))
						return true;
				}
			}
			return false;
		}

		// Returns the rMapGroup ZGEOM ref for Hitman's current floor using CIngameMap::FindMapGroup's owner-room + parent walk (0x3abc78).
		u32 FindActiveMapGroup(const Memory& m, u32 map, u32 hitman_bg, const std::array<float, 3>& player_pos, s32& out_idx,
			u32* out_name_ptr = nullptr, u32* out_world_bg = nullptr)
		{
			out_idx = 0;
			if (out_name_ptr)
				*out_name_ptr = 0;
			if (out_world_bg)
				*out_world_bg = 0;
			if (!map)
				return 0;
			const u32 rt = map + MAP_GROUPS_REFTAB;
			const s32 count = m.Read<s32>(rt + REFTAB_COUNT);
			const u32 per_blk = m.Read(rt + REFTAB_POOL_SIZE) & 0x7fffffffu;
			const u32 entry_bytes = m.Read(rt + REFTAB_ENTRY_WORDS) * 4;
			if (count <= 0 || count > static_cast<s32>(MOST_MAP_GROUPS) || !per_blk || entry_bytes < 16 || entry_bytes > 64)
				return 0;

			// Collect Hitman's owner-room + ZBaseGeom ancestor chain (exact match to CIngameMap::FindMapGroup).
			std::array<u32, 24> ancestors{};
			int anc_depth = 0;
			const u32 owner_room = GetOwnerRoomBaseGeom(m, hitman_bg);
			for (u32 p = owner_room; p && anc_depth < 12; p = m.Object(p + BASEGEOM_PARENT))
				ancestors[anc_depth++] = p;
			for (u32 p = hitman_bg; p && anc_depth < static_cast<int>(ancestors.size()); p = m.Object(p + BASEGEOM_PARENT))
				ancestors[anc_depth++] = p;

			u32 best_ref = 0, best_name = 0, best_wbg = 0;
			s32 best_idx = 0;
			int best_anc_rank = 999;

			u32 aabb_ref = 0, aabb_name = 0, aabb_wbg = 0;
			s32 aabb_idx = 0;
			float aabb_vol = 1e30f;

			u32 fallback_ref = 0, fallback_name = 0, fallback_wbg = 0;
			s32 fallback_idx = 0;

			const u32 cur_grp_ptr = m.Object(map + MAP_CURRENT_GROUP);
			u32 blk = m.Object(rt + REFTAB_FIRST_BLK);
			u32 in_blk = 0;
			for (s32 i = 0; i < count && blk; i++)
			{
				const u32 entry = blk + REFTAB_BLK_DATA + in_blk * entry_bytes;
				const u32 r_world = m.Read(entry);
				const u32 r_map = m.Read(entry + 4);
				const u32 name_ptr = m.Object(entry + 8);
				if (++in_blk >= per_blk)
				{
					blk = m.Object(blk + REFTAB_BLK_NEXT);
					in_blk = 0;
				}
				if (!r_map)
					continue;
				const u32 wbg = GeomRefToBasePtr(m, r_world);
				if (!fallback_ref || entry == cur_grp_ptr)
				{
					fallback_ref = r_map;
					fallback_idx = i;
					fallback_name = name_ptr;
					fallback_wbg = wbg;
				}
				if (!wbg)
					continue;
				// 1. Exact parent-chain match (closest ancestor wins, matching CIngameMap::FindMapGroup).
				for (int a = 0; a < anc_depth; a++)
				{
					if (ancestors[a] == wbg && a < best_anc_rank)
					{
						best_anc_rank = a;
						best_ref = r_map;
						best_idx = i;
						best_name = name_ptr;
						best_wbg = wbg;
						break;
					}
				}
				// 2. Fallback AABB match if Hitman isn't parented directly under rWorldGroup.
				Transform wtm;
				if (best_anc_rank == 999 && ReadRootTransform(m, wbg, wtm))
				{
					const float cx = wtm.pos[0] + m.Read<float>(wbg + BASEGEOM_CEN);
					const float cy = wtm.pos[1] + m.Read<float>(wbg + BASEGEOM_CEN + 4);
					const float cz = wtm.pos[2] + m.Read<float>(wbg + BASEGEOM_CEN + 8);
					const float sx = std::abs(m.Read<float>(wbg + BASEGEOM_SIZE)) + 50.0f;
					const float sy = std::abs(m.Read<float>(wbg + BASEGEOM_SIZE + 4)) + 50.0f;
					const float sz = std::abs(m.Read<float>(wbg + BASEGEOM_SIZE + 8)) + 50.0f;
					if (std::isfinite(cx) && std::isfinite(sx) && sx >= 10.0f && sz >= 10.0f &&
						std::abs(player_pos[0] - cx) <= sx && std::abs(player_pos[1] - cy) <= sy && std::abs(player_pos[2] - cz) <= sz)
					{
						const float vol = sx * sy * sz;
						if (vol < aabb_vol)
						{
							aabb_vol = vol;
							aabb_ref = r_map;
							aabb_idx = i;
							aabb_name = name_ptr;
							aabb_wbg = wbg;
						}
					}
				}
			}
			if (best_ref)
			{
				out_idx = best_idx;
				if (out_name_ptr)
					*out_name_ptr = best_name;
				if (out_world_bg)
					*out_world_bg = best_wbg;
				return best_ref;
			}
			if (aabb_ref)
			{
				out_idx = aabb_idx;
				if (out_name_ptr)
					*out_name_ptr = aabb_name;
				if (out_world_bg)
					*out_world_bg = aabb_wbg;
				return aabb_ref;
			}
			out_idx = fallback_idx;
			if (out_name_ptr)
				*out_name_ptr = fallback_name;
			if (out_world_bg)
				*out_world_bg = fallback_wbg;
			return fallback_ref;
		}

		void ReadMapIcons(const Memory& m, const State& s, const Transform& player_tm, u32 active_world_bg, u32 active_map_bg, HitmanBloodMoneyFrame panel)
		{
			if (!s.map)
				return;
			const u32 rt = s.map + MAP_ICONS_REFTAB;
			const s32 count = m.Read<s32>(rt + REFTAB_COUNT);
			const u32 per_blk = m.Read(rt + REFTAB_POOL_SIZE) & 0x7fffffffu;
			const u32 entry_bytes = m.Read(rt + REFTAB_ENTRY_WORDS) * 4;
			if (count <= 0 || count > static_cast<s32>(MOST_ICONS) || !per_blk || entry_bytes < 12 || entry_bytes > 64)
				return;

			const u32 legend_group = m.Object(s.map + MAP_LEGEND_GROUP);
			const u32 legend_bg = legend_group ? m.Object(legend_group + 4) : 0;

			const auto priority = [](s32 icon) { return icon == ICON_TARGET || icon == ICON_OPT_TARGET || icon == ICON_EXIT; };
			s32 replace = HitmanBloodMoneyFrame::MARKS;
			s32 targets_alive = 0, targets_total = 0;
			u32 blk = m.Object(rt + REFTAB_FIRST_BLK);
			u32 in_blk = 0;
			for (s32 i = 0; i < count && blk; i++)
			{
				const u32 entry = blk + REFTAB_BLK_DATA + in_blk * entry_bytes;
				const u32 ref = m.Read(entry);
				const u8 visible = m.Read<u8>(entry + 4);
				const s32 icon = m.Read<s32>(entry + 8);
				if (++in_blk >= per_blk)
				{
					blk = m.Object(blk + REFTAB_BLK_NEXT);
					in_blk = 0;
				}
				if (!visible || icon < 0 || icon >= ICON_COUNT || icon == ICON_NONE)
					continue;
				if (icon == ICON_TARGET || icon == ICON_OPT_TARGET)
				{
					targets_alive++;
					targets_total++;
				}
				else if (icon == ICON_TARGET_DEAD || icon == ICON_OPT_TARGET_DEAD)
				{
					targets_total++;
				}
				if (icon == ICON_HITMAN)
					continue;
				const u32 bg = GeomRefToBasePtr(m, ref);
				if (!bg)
					continue;
				// Match CIngameMap::IsIconVisible (0x3ab704) + FindMapGroup (0x3abd20) in a single parent walk.
				if (m.Read(bg + BASEGEOM_CONTROL) & 0x400u)
					continue;
				if (!IsIconInActiveGroup(m, bg, active_world_bg, active_map_bg, legend_bg))
					continue;
				Transform tm;
				if (!ReadRootTransform(m, bg, tm))
					continue;
				const float dx = tm.pos[0] - player_tm.pos[0];
				const float dy = tm.pos[1] - player_tm.pos[1];
				const float dz = tm.pos[2] - player_tm.pos[2];
				if (dx * dx + dz * dz > RADAR_MAX_DIST * RADAR_MAX_DIST)
					continue;
				s32 slot = panel.nearby();
				if (slot < HitmanBloodMoneyFrame::MARKS)
					panel.nearby()++;
				else
				{
					// Keep targets and exits even when the game lists the guards first.
					if (!priority(icon))
						continue;
					while (replace > 0 && priority(panel.icon(replace - 1)))
						--replace;
					if (replace == 0)
						continue;
					slot = --replace;
				}

				// Exact 1:1 in-game map orientation from 0x5aa5c0 (Camera Right = +X, Camera Up = +Z), in decimetres.
				const s32 rx = std::clamp(static_cast<s32>(std::lround(dx / 10.0f)), -32767, 32767);
				const s32 rz = std::clamp(static_cast<s32>(std::lround(dz / 10.0f)), -32767, 32767);
				// 0 = same floor, 1 = above, 2 = below
				const u32 floor_rel = dy > FLOOR_BAND ? 1u : (dy < -FLOOR_BAND ? 2u : 0u);
				// World facing in degrees clockwise from map North (+Z), where East is +X (Glacier forward is -Z).
				const float fx = -tm.mat[6], fz = -tm.mat[8];
				const s32 deg = (static_cast<s32>(std::lround(std::atan2(fx, fz) * (180.0f / std::numbers::pi_v<float>))) + 360) % 360;

				panel.setRightDm(slot, rx);
				panel.setAheadDm(slot, rz);
				panel.setFacingDeg(slot, deg);
				panel.setFloorRel(slot, floor_rel);
				panel.setIcon(slot, icon);
			}
			panel.targetsAlive() = targets_alive;
			panel.targetsTotal() = targets_total;
		}

		// ---- The reader ----

		bool ReadHitmanBloodMoney(const Memory& m, Frame& f)
		{
			HitmanBloodMoneyFrame panel{f};
			const std::optional<State> s = FindState(m);
			if (!s || !IsPlaying(m, *s))
				return false;

			const float hp = m.Read<float>(s->osd + OSD_HITPOINTS);
			const float tense = m.Read<float>(s->osd + OSD_TENSE);
			const float disguise = m.Read<float>(s->osd + OSD_DISGUISE);
			const float vis = m.Read<float>(s->osd + OSD_VISIBILITY);
			const float compass_scale = m.Read<float>(s->osd + OSD_COMPASS_SCALE);
			if (!std::isfinite(hp) || hp < -0.01f || hp > 1.05f || !std::isfinite(tense) || !std::isfinite(disguise))
				return false;

			const float hm_hp = m.Read<float>(s->hitman + HITMAN_HITPOINTS);
			const float hm_max = m.Read<float>(s->hitman + HITMAN_MAX_HITPOINTS);
			if (std::isfinite(hm_hp) && std::isfinite(hm_max) && hm_max > 0.0f && hm_hp >= 0.0f && hm_hp <= hm_max * 1.05f)
			{
				const s32 scaled = Share(hm_hp / hm_max);
				panel.health() = (hm_hp > 0.0f && scaled == 0) ? 1 : scaled;
			}
			else
			{
				panel.health() = Share(hp);
			}
			panel.capacity() = 1000;
			const s32 level_ticks = m.Read<s32>(s->sys + SYS_LEVEL_TIME);
			panel.missionSeconds() = (level_ticks > 0 && level_ticks < 1024 * 360000) ? (level_ticks >> 10) : 0;

			// Read Hitman's world transform once for map position, heading (-Z forward), floorplan, and radar icons.
			const u32 hitman_bg = m.Object(s->hitman + HITMAN_BASE_GEOM);
			Transform hitman_tm;
			const bool has_hitman_tm = hitman_bg && ReadRootTransform(m, hitman_bg, hitman_tm);
			if (has_hitman_tm && (hitman_tm.mat[6] * hitman_tm.mat[6] + hitman_tm.mat[8] * hitman_tm.mat[8]) > 1e-8f)
			{
				const float rad = std::atan2(-hitman_tm.mat[6], -hitman_tm.mat[8]);
				panel.facing() = (static_cast<s32>(std::lround(rad * (180.0f / std::numbers::pi_v<float>))) + 360) % 360;
			}
			else if (std::isfinite(compass_scale))
			{
				panel.facing() = (static_cast<s32>(std::lround(compass_scale * 180.0f)) % 360 + 360) % 360;
			}

			const s32 sid = m.Read<s32>(s->osd + OSD_WEAPON_SID);
			const bool show_weapon = m.Read<u8>(s->osd + OSD_DRAW_WEAPON) != 0 && m.Read<u8>(s->wd + WD_SHOW_WEAPON) != 0 &&
				sid >= 0 && sid < SI_NUM_OF_SPRITES;
			const bool show_bullets = show_weapon && m.Read<u8>(s->wd + WD_SHOW_BULLETS) != 0;
			panel.selected() = show_weapon ? sid : -1;
			if (show_bullets)
			{
				panel.clip() = std::clamp(m.Read<s32>(s->wd + WD_BULLETS), 0, 9999);
				panel.reserve() = std::clamp(m.Read<s32>(s->wd + WD_SPARE), 0, 9999);
			}
			else
			{
				panel.clip() = -1;
				panel.reserve() = -1;
			}

			const u8 compass_byte = m.Read<u8>(s->osd + OSD_HIDE_COMPASS);
			// M00 sets m_bIsM00AndConsole = 1; panel sets 2 when hiding the compass on other levels.
			panel.setHasCompass(compass_byte != 1);
			panel.setHasWeapon(show_weapon);
			panel.setHasBullets(show_bullets);
			panel.setOnlyHealth(m.Read<u8>(s->osd + OSD_M13_ONLY_HEALTH));

			if (s->lc)
			{
				const s32 witnesses = m.Read<s32>(s->lc + LC_WITNESSES_COUNT);
				panel.witnesses() = (witnesses >= 0 && witnesses < 1000) ? witnesses : 0;
				const u32 hidden = m.Read(s->lc + LC_OBJ_HIDDEN);
				const u32 done = m.Read(s->lc + LC_OBJ_COMPLETED);
				panel.objectivesDone() = std::popcount(done & ~hidden);
			}

			panel.tension() = Share(tense);
			// ZOSD::DrawDisguiseBar (0x3a3920) multiplies OSD_DISGUISE (+0x188, 0..100%) by 0.01f (0x5a9e34).
			panel.suspicion() = Share(disguise * 0.01f);
			panel.visibility() = Share(vis);
			panel.level() = s->level;
			const s32 rating = CalculateProjectedRating(m, *s);
			panel.setNoise(rating & 15);
			panel.setViolence(rating >> 4);
			if (show_weapon)
				PackWeaponName(m, s->wd, panel.weaponName());

			// Live map icons and floorplan group selection relative to Hitman's world transform.
			s32 floor_idx = 0;
			u32 floor_name_ptr = 0;
			u32 active_world_bg = 0;
			if (has_hitman_tm)
			{
				// Exact 1:1 in-game map axes from 0x5aa5c0: East = +X, North = +Z.
				panel.east() = static_cast<s32>(std::lround(hitman_tm.pos[0] / 10.0f));
				panel.north() = static_cast<s32>(std::lround(hitman_tm.pos[2] / 10.0f));
				const u32 active_map_ref = FindActiveMapGroup(m, s->map, hitman_bg, hitman_tm.pos, floor_idx, &floor_name_ptr, &active_world_bg);
				const u32 active_map_bg = GeomRefToBasePtr(m, active_map_ref);
				PackFloorName(m, floor_name_ptr, panel.floorName(), HitmanBloodMoneyFrame::NAME_WORDS);
				ReadMapIcons(m, *s, hitman_tm, active_world_bg, active_map_bg, panel);
			}

			// Prefer authoritative contract target counts from ZHM3LevelControl::m_arTargets[6] + m_stats.lTargetsKilled
			// (m_arTargetsKilledWith[i] can stay 0 for accident kills, whereas CharacterKilled always increments lTargetsKilled).
			s32 lc_total = 0, lc_killed = 0;
			if (s->lc)
			{
				for (u32 i = 0; i < 6; i++)
				{
					if (m.Read(s->lc + LC_TARGETS + i * 4) != 0)
					{
						lc_total++;
						if (m.Read(s->lc + LC_TARGETS_KILLED_WITH + i * 4) != 0)
							lc_killed++;
					}
				}
			}
			const s32 main_targets = m.Read<s32>(G_LEVEL_STATS + STAT_MAIN_TARGET_NUM);
			const s32 targets_killed = std::max<s32>(0, m.Read<s32>(G_LEVEL_STATS + STAT_TARGETS_KILLED));
			const s32 auth_total = lc_total > 0 ? lc_total : ((main_targets > 0 && main_targets <= 16) ? main_targets : 0);
			if (auth_total > 0)
			{
				panel.targetsTotal() = auth_total;
				panel.targetsAlive() = std::max<s32>(0, auth_total - std::max(lc_killed, targets_killed));
			}

			// Scene tracks ONLY level + active floor so weapon swaps never discard/flash the rasterized floorplan map.
			panel.scene() = ((s->level >= 0 ? s->level : 0) + 1) * 64 + floor_idx;

			return true;
		}

		// ---- Hiding the main-screen HUD (data-only, self-marking switches) ----

		std::vector<Switch> HitmanSwitches(const Memory& m)
		{
			const std::optional<State> s = FindState(m);
			if (!s || !m.Read<u8>(s->osd + OSD_INITS_DONE))
				return {};
			const s32 screen_w = m.Read<s32>(s->sys + SYS_SCREEN_W);
			if (screen_w < 320 || screen_w > 1920)
				return {};

			const u32 shown_weapon_x = std::bit_cast<u32>(static_cast<float>(screen_w) - 172.0f);
			const u32 shown_symbol_x = std::bit_cast<u32>(static_cast<float>(screen_w) - 108.0f);
			const u32 proof = s->osd; // vptr word (0x578cc0) identifies this ZOSD instance
			constexpr u32 ALL = ~0u;

			const auto check_float = [&](u32 item_bits, u32 addr, u32 shown, std::vector<Switch>& out) -> bool {
				const u32 cur = m.Read(addr);
				if (cur != shown && cur != OFF_SCREEN_X)
					return false;
				out.push_back({item_bits, addr, ALL, OFF_SCREEN_X, shown, cur == OFF_SCREEN_X, proof});
				return true;
			};

			std::vector<Switch> switches;
			// Health frame, health bar, and disguise/tension bar move together off screen when Health is drawn.
			if (!check_float(Bit(Item::Health), s->osd + OSD_HEALTH_BG_POS_X, SHOWN_HEALTH_BG_X, switches) ||
				!check_float(Bit(Item::Health), s->osd + OSD_HEALTH_BAR_POS_X, SHOWN_HEALTH_BAR_X, switches) ||
				!check_float(Bit(Item::Health), s->osd + OSD_TENSE_BAR_POS_X, SHOWN_TENSE_BAR_X, switches))
				return {};

			// Weapon text/ammo frame and weapon silhouette sprite move off screen when Weapon is drawn.
			if (!check_float(Bit(Item::Weapon), s->osd + OSD_WEAPON_POS_X, shown_weapon_x, switches) ||
				!check_float(Bit(Item::Weapon), s->osd + OSD_WEAPON_SYM_POS_X, shown_symbol_x, switches))
				return {};

			// Compass: ZOSD::DrawBufferViewUpdate skips DrawCompass whenever byte +0x31 is non-zero.
			// Only touch it when byte +0x31 is 0 (shown) or 2 (our self-mark); leave M00's 1 untouched.
			const u32 compass_word_addr = s->osd + OSD_INITS_DONE; // 4-byte aligned (+0x30)
			const u32 compass_bits = m.Read(compass_word_addr) & COMPASS_BYTE_MASK;
			if (compass_bits == 0 || compass_bits == COMPASS_HIDDEN_MARK)
			{
				switches.push_back({Bit(Item::Compass), compass_word_addr, COMPASS_BYTE_MASK, COMPASS_HIDDEN_MARK, 0,
					compass_bits == COMPASS_HIDDEN_MARK, proof});
			}
			return switches;
		}

		// ---- In-game HUD & map-icon texture extraction (ZTexturePS2 in EE RAM) ----

		bool FillTextureFromPrim(const Memory& m, u32 prim_id, Texture& texture)
		{
			const u32 render = m.Object(G_RENDER_DLL);
			if (!render || !m.Read(render + RENDER_PRIM_READY) || !m.Read(render + RENDER_TEX_READY))
				return false;
			if (!prim_id || prim_id >= 0x40000)
				return false;
			const u32 prim = m.Object(G_PRIM_TABLE + prim_id * 4);
			if (!prim)
				return false;
			const u16 tex_id = m.Read<u16>(prim + 4);
			if (!tex_id || tex_id >= 0x1000)
				return false;
			const u32 tex_slot = tex_id >= 0x800 ? static_cast<u32>(tex_id - 0x800) : static_cast<u32>(tex_id);
			const u32 tex = m.Object(render + RENDER_TEX_TABLE + tex_slot * 4);
			if (!tex)
				return false;

			const int width = m.Read<u16>(tex);
			const int height = m.Read<u16>(tex + 2);
			const u32 nr_colors = m.Read(tex + TEX_COLOR_INFO) & 0x1fffu;
			const u32 palette = m.Object(tex + TEX_PALETTE);
			const u32 pixels = m.Object(tex + TEX_PIXELS);
			if (width < 8 || width > 512 || height < 8 || height > 512 || !pixels)
				return false;
			// Require a valid printable texture name in ZTextureBase::m_szName as a sanity check.
			const u8 first_ch = m.Read<u8>(tex + TEX_NAME);
			if (first_ch < 0x20 || first_ch > 0x7e)
				return false;

			texture.width = width;
			texture.height = height;
			texture.pixels = Place(pixels);
			if (palette && nr_colors > 0 && nr_colors <= 16)
			{
				texture.depth = 4;
				texture.layout = Layout::Upload32;
				texture.palette = Place(palette);
			}
			else if (palette && nr_colors > 16 && nr_colors <= 256)
			{
				texture.depth = 8;
				texture.layout = Layout::Upload;
				texture.palette = Place(palette);
			}
			else if (!palette)
			{
				texture.depth = 32;
				texture.layout = Layout::Linear;
				texture.palette = Place(0);
			}
			else
			{
				return false;
			}
			return true;
		}

		bool FindOsdSpriteTexture(std::span<const u8> memory, s32 sid, Texture& texture)
		{
			if (memory.size() < MEMORY_SIZE)
				return false;
			const Memory m{memory.first(MEMORY_SIZE)};
			const std::optional<State> s = FindState(m);
			if (!s || !IsPlaying(m, *s))
				return false;
			if (sid < 0)
				sid = m.Read<s32>(s->osd + OSD_WEAPON_SID);
			if (sid < 0 || sid >= SI_NUM_OF_SPRITES)
				return false;
			const u32 sprite_info = m.Object(s->osd + OSD_SPRITE_INFO);
			if (!sprite_info)
				return false;
			const u32 prim_id = m.Read(sprite_info + static_cast<u32>(sid) * SPRITE_INFO_SIZE);
			return FillTextureFromPrim(m, prim_id, texture);
		}

		constexpr const char* WEAPON_SPRITE_NAMES[SI_NUM_OF_SPRITES] = {
			"weapon0", "weapon1", "weapon2", "weapon3", "weapon4", "weapon5", "weapon6", "weapon7", "weapon8",
			"weapon9", "weapon10", "weapon11", "weapon12", "weapon13", "weapon14", "weapon15", "weapon16",
		};

		constexpr u32 WEAPON_PACK_MAGIC = 0x484d3257u; // "HM2W"

		struct WeaponPackEntry
		{
			s32 sid;
			int width;
			int height;
			int depth;
			u32 layout;
			u32 pix_bytes;
			u32 pal_bytes;
		};

		bool GatherWeaponSprites(std::span<const u8> memory, std::vector<u8>& data)
		{
			if (memory.size() < MEMORY_SIZE)
				return false;
			data.clear();
			const u32 magic = WEAPON_PACK_MAGIC;
			data.insert(data.end(), reinterpret_cast<const u8*>(&magic), reinterpret_cast<const u8*>(&magic) + sizeof(magic));

			u32 count = 0;
			for (s32 sid = 0; sid < SI_NUM_OF_SPRITES; sid++)
			{
				if (sid == 5) // healthbar is published separately
					continue;
				Texture tex{"", 0, 0, 0, Layout::Linear, 0, 0};
				if (!FindOsdSpriteTexture(memory, sid, tex))
					continue;
				const bool is_upload = tex.layout == Layout::Upload || tex.layout == Layout::Upload32;
				const int row_len = is_upload ? std::max(128 / tex.depth, tex.width) : tex.width;
				const size_t pix_bytes = static_cast<size_t>(row_len) * tex.height * tex.depth / 8;
				const size_t pal_bytes = tex.depth == 32 ? 0 : (static_cast<size_t>(4) << tex.depth);
				if (tex.pixels.address > memory.size() || memory.size() - tex.pixels.address < pix_bytes)
					continue;
				if (pal_bytes > 0 && (tex.palette.address > memory.size() || memory.size() - tex.palette.address < pal_bytes))
					continue;

				const WeaponPackEntry entry{sid, tex.width, tex.height, tex.depth, static_cast<u32>(tex.layout),
					static_cast<u32>(pix_bytes), static_cast<u32>(pal_bytes)};
				const u8* hdr = reinterpret_cast<const u8*>(&entry);
				data.insert(data.end(), hdr, hdr + sizeof(entry));
				data.insert(data.end(), memory.begin() + tex.pixels.address, memory.begin() + tex.pixels.address + pix_bytes);
				if (pal_bytes > 0)
					data.insert(data.end(), memory.begin() + tex.palette.address, memory.begin() + tex.palette.address + pal_bytes);
				count++;
			}
			return count > 0;
		}

		bool DrawWeaponSprites(std::span<const u8> data, const Publish& publish)
		{
			if (data.size() < sizeof(u32))
				return false;
			u32 magic = 0;
			std::memcpy(&magic, data.data(), sizeof(magic));
			if (magic != WEAPON_PACK_MAGIC)
				return false;

			bool published = false;
			size_t pos = sizeof(u32);
			while (pos + sizeof(WeaponPackEntry) <= data.size())
			{
				WeaponPackEntry entry{};
				std::memcpy(&entry, data.data() + pos, sizeof(entry));
				pos += sizeof(entry);
				const size_t payload = static_cast<size_t>(entry.pix_bytes) + entry.pal_bytes;
				if (payload > data.size() - pos)
					break;
				if (entry.sid >= 0 && entry.sid < SI_NUM_OF_SPRITES)
				{
					const Texture tex{WEAPON_SPRITE_NAMES[entry.sid], entry.width, entry.height, entry.depth,
						static_cast<Layout>(entry.layout), 0, 0};
					const Bytes pix = data.subspan(pos, entry.pix_bytes);
					const Bytes pal = data.subspan(pos + entry.pix_bytes, entry.pal_bytes);
					if (Decode(tex, pix, pal, publish))
						published = true;
				}
				pos += payload;
			}
			return published;
		}

		constexpr Drawing WEAPONS_DRAWING = {GatherWeaponSprites, DrawWeaponSprites};

		bool FindHealthBarTexture(std::span<const u8> memory, Texture& texture) { return FindOsdSpriteTexture(memory, 5, texture); }

		bool FindMapIconsTexture(std::span<const u8> memory, Texture& texture)
		{
			if (memory.size() < MEMORY_SIZE)
				return false;
			const Memory m{memory.first(MEMORY_SIZE)};
			const std::optional<State> s = FindState(m);
			if (!s || !s->map || !IsPlaying(m, *s))
				return false;
			const u32 draw = m.Object(s->map + MAP_ICON_DRAW);
			const u32 prims = draw ? m.Object(draw + ICON_DRAW_PRIMS) : 0;
			if (!prims)
				return false;
			return FillTextureFromPrim(m, m.Read(prims), texture);
		}

		// ---- 1:1 In-game floorplan software rasterizer (SMapGroup::rMapGroup SPrimStripsPS2 meshes) ----

		constexpr u32 MAP_DATA_MAGIC = 0x484d324du; // "HM2M"

		struct MapDataHeader
		{
			u32 magic;
			u32 tri_count;
			u32 label_count;
			u32 pad;
		};

		struct MapTri
		{
			float x0, z0, x1, z1, x2, z2, y_avg;
			u32 color;
		};

		struct MapLabel
		{
			float east_dm;
			float north_dm;
			char text[24];
		};

		u32 ReadUnalignedU32(const Memory& m, u32 addr)
		{
			if (addr > MEMORY_SIZE - 4)
				return 0;
			return static_cast<u32>(m.Read<u8>(addr)) |
				(static_cast<u32>(m.Read<u8>(addr + 1)) << 8) |
				(static_cast<u32>(m.Read<u8>(addr + 2)) << 16) |
				(static_cast<u32>(m.Read<u8>(addr + 3)) << 24);
		}

		// Exact 1:1 port of ResourceCollection::Lookup (0x14c5a4) + Resource::GetText (0x14c410) in SLUS-21108.
		bool LookupLocaleText(const Memory& m, const char* key, char* out, size_t out_cap)
		{
			if (!key || !key[0] || !out || out_cap < 2)
				return false;
			if (key[0] == '%')
			{
				size_t n = 0;
				while (n + 1 < out_cap && key[n + 1])
				{
					const unsigned char c = static_cast<unsigned char>(key[n + 1]);
					out[n++] = (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : ' ';
				}
				out[n] = '\0';
				return n > 0;
			}

			const u32 eng = m.Object(G_ENGINE_DATA);
			const u32 res_col = eng ? m.Object(eng + ENGINEDATA_LOCALE_RESOURCES) : 0;
			u32 node = res_col ? m.Object(res_col + RESCOL_BUFFER) : 0;
			const char* p = key;
			u32 found_val = 0;

			for (int depth = 0; depth < 16 && node && node < MEMORY_SIZE - 16; depth++)
			{
				while (*p == '/')
					p++;
				size_t seg_len = 0;
				while (p[seg_len] && p[seg_len] != '/')
					seg_len++;
				if (seg_len == 0)
					break;

				const int count = m.Read<u8>(node);
				if (count <= 0)
					break;
				const u32 data_base = static_cast<u32>(count) * 4u - 3u;

				const auto entry_offset = [&](int idx) -> u32 {
					return idx == 0 ? data_base : data_base + ReadUnalignedU32(m, node + 1u + static_cast<u32>(idx - 1) * 4u);
				};
				const auto cmp_entry = [&](u32 str_addr) -> int {
					for (size_t k = 0; k < seg_len; k++)
					{
						if (str_addr + k >= MEMORY_SIZE)
							return -1;
						unsigned char a = m.Read<u8>(str_addr + static_cast<u32>(k));
						unsigned char b = static_cast<unsigned char>(p[k]);
						if (a >= 'A' && a <= 'Z')
							a = static_cast<unsigned char>(a + 32);
						if (b >= 'A' && b <= 'Z')
							b = static_cast<unsigned char>(b + 32);
						if (a != b)
							return static_cast<int>(a) - static_cast<int>(b);
						if (a == 0)
							return 0;
					}
					return 0;
				};

				int lo = 0, len = count;
				while (len > 0)
				{
					const int half = len >> 1;
					const int mid = lo + half;
					const u32 off = entry_offset(mid);
					if (node + off >= MEMORY_SIZE)
						return false;
					if (cmp_entry(node + off) < 0)
					{
						lo = mid + 1;
						len = len - half - 1;
					}
					else
					{
						len = half;
					}
				}
				if (lo >= count)
					break;
				const u32 off = entry_offset(lo);
				if (node + off + seg_len + 2 >= MEMORY_SIZE || cmp_entry(node + off) != 0)
					break;
				const u32 val_ptr = node + off + static_cast<u32>(seg_len) + 1u;
				if (p[seg_len] == '\0')
				{
					found_val = val_ptr;
					break;
				}
				node = val_ptr + 1u;
				p += seg_len + 1;
			}

			if (found_val && found_val + 1 < MEMORY_SIZE && (m.Read<u8>(found_val) & 1u) != 0)
			{
				size_t n = 0;
				for (u32 a = found_val + 1; n + 1 < out_cap && a < MEMORY_SIZE; a++)
				{
					const u8 ch = m.Read<u8>(a);
					if (ch == 0)
						break;
					if (ch >= 0x20 && ch < 0x7f)
						out[n++] = static_cast<char>(ch);
				}
				out[n] = '\0';
				if (n > 0)
					return true;
			}
			return false;
		}

		u32 ResolvePrimPtr(const Memory& m, u32 val)
		{
			if (!val)
				return 0;
			if (val & 0x80000000u)
			{
				const u32 addr = val & 0x7fffffffu;
				return (addr >= 0x100000 && addr < MEMORY_SIZE - 16) ? addr : 0;
			}
			if (val < 0x40000)
				return m.Object(G_PRIM_TABLE + val * 4);
			return 0;
		}

		u32 DecodePs2DiffuseColor(u32 raw, u32 draw_mode)
		{
			// PS2 GS RGBA in SPrimDrawSetup::lDiffuseColor (+0x14): channels are 0..0x80 (128 = 1.0).
			// Walkable rooms use lower alpha (alpha blend bit 0x4000 in lDrawMode) so the dark green grid shows through,
			// while solid walls/buildings are opaque and bright white doors/dividers pop cleanly on top.
			const u32 r = std::min(255u, (raw & 0xffu) * 2u);
			const u32 g = std::min(255u, ((raw >> 8) & 0xffu) * 2u);
			const u32 b = std::min(255u, ((raw >> 16) & 0xffu) * 2u);
			const u32 raw_a = (raw >> 24) & 0xffu;
			if (r == 0 && g == 0 && b == 0 && raw_a == 0)
				return 0xff78827eu;
			const bool blended = (draw_mode & 0x4000u) != 0 || (raw_a > 0 && raw_a < 0x78u);
			const u32 out_a = blended ? std::clamp(raw_a * 2u, 48u, 255u) : 0xffu;
			// Modulate by Blood Money's slate-olive map tint (#949c98) so solid buildings match the PS2 SELECT map.
			const u32 mr = (r * 0x94u) / 255u;
			const u32 mg = (g * 0x9cu) / 255u;
			const u32 mb = (b * 0x98u) / 255u;
			return (out_a << 24) | (mr << 16) | (mg << 8) | mb;
		}

		void DecodeStripPrim(const Memory& m, u32 prim_addr, const Transform& tm, std::vector<MapTri>& tris)
		{
			for (int sub = 0; sub < 32 && prim_addr && tris.size() < 16384; sub++)
			{
				const u8 nr_chunks = m.Read<u8>(prim_addr + PRIM_NR_CHUNKS);
				const u32 chunks_ptr = ResolvePrimPtr(m, m.Read(prim_addr + PRIM_CHUNKS));
				u32 vtx_ptr = ResolvePrimPtr(m, m.Read(prim_addr + PRIM_VERTICES));
				const u32 draw_mode = m.Read(prim_addr + PRIM_DRAW_MODE);
				const u32 color = DecodePs2DiffuseColor(m.Read(prim_addr + PRIM_DIFFUSE), draw_mode);

				if (nr_chunks >= 1 && nr_chunks <= 64 && chunks_ptr && vtx_ptr)
				{
					std::array<float, 256> vx{}, vy{}, vz{};
					for (u32 c = 0; c < nr_chunks && vtx_ptr && tris.size() < 16384; c++)
					{
						const u32 chunk = chunks_ptr + c * CHUNK_SIZE;
						const u8 dma_v = m.Read<u8>(chunk);
						const u8 n_strips = m.Read<u8>(chunk + 2);
						const u8 n_elems = m.Read<u8>(chunk + 3);
						const u32 len_ptr = ResolvePrimPtr(m, m.Read(chunk + 4));
						const float v_scale = m.Read<float>(chunk + 8);
						if (!dma_v || !n_strips || n_elems < 3 || !len_ptr || !std::isfinite(v_scale) || v_scale <= 0.0f)
						{
							vtx_ptr += static_cast<u32>(dma_v) * 16u;
							continue;
						}

						// PS2 VIF STROW (initial R0..R2) + STMOD=2 (delta accumulation) + UNPACK (V4_16 / V4_8 / V3_16 / V3_8 / V4_32).
						s32 rx = m.Read<s32>(vtx_ptr + 0);
						s32 ry = m.Read<s32>(vtx_ptr + 4);
						s32 rz = m.Read<s32>(vtx_ptr + 8);
						const u32 unpack = m.Read(vtx_ptr + 28);
						const u32 cmd = (unpack >> 24) & 0x7fu;
						u32 dp = vtx_ptr + 32;
						const u32 chunk_end = vtx_ptr + static_cast<u32>(dma_v) * 16u;
						u32 decoded = 0;
						for (u32 k = 0; k < n_elems && dp < chunk_end; k++)
						{
							s32 dx = 0, dy = 0, dz = 0;
							if (cmd == 0x6d) // V4_16
							{
								dx = m.Read<s16>(dp);
								dy = m.Read<s16>(dp + 2);
								dz = m.Read<s16>(dp + 4);
								dp += 8;
							}
							else if (cmd == 0x6e) // V4_8
							{
								dx = m.Read<s8>(dp);
								dy = m.Read<s8>(dp + 1);
								dz = m.Read<s8>(dp + 2);
								dp += 4;
							}
							else if (cmd == 0x69) // V3_16
							{
								dx = m.Read<s16>(dp);
								dy = m.Read<s16>(dp + 2);
								dz = m.Read<s16>(dp + 4);
								dp += 6;
							}
							else if (cmd == 0x6a) // V3_8
							{
								dx = m.Read<s8>(dp);
								dy = m.Read<s8>(dp + 1);
								dz = m.Read<s8>(dp + 2);
								dp += 3;
							}
							else if (cmd == 0x6c) // V4_32
							{
								dx = m.Read<s32>(dp);
								dy = m.Read<s32>(dp + 4);
								dz = m.Read<s32>(dp + 8);
								dp += 16;
							}
							else
							{
								break;
							}
							rx += dx;
							ry += dy;
							rz += dz;
							const float lx = static_cast<float>(rx) * v_scale;
							const float ly = static_cast<float>(ry) * v_scale;
							const float lz = static_cast<float>(rz) * v_scale;
							vx[k] = tm.pos[0] + lx * tm.mat[0] + ly * tm.mat[3] + lz * tm.mat[6];
							vy[k] = tm.pos[1] + lx * tm.mat[1] + ly * tm.mat[4] + lz * tm.mat[7];
							vz[k] = tm.pos[2] + lx * tm.mat[2] + ly * tm.mat[5] + lz * tm.mat[8];
							decoded++;
						}

						u32 base = 0;
						for (u32 st = 0; st < n_strips && base < decoded && tris.size() < 16384; st++)
						{
							const u8 slen = m.Read<u8>(len_ptr + st);
							if (slen >= 3 && base + slen <= decoded)
							{
								for (u32 t = 0; t + 2 < slen && tris.size() < 16384; t++)
								{
									const u32 i0 = base + t, i1 = base + t + 1, i2 = base + t + 2;
									// Exact 1:1 in-game map axes from 0x5aa5c0: East = +X, North = +Z.
									tris.push_back({vx[i0], vz[i0], vx[i1], vz[i1], vx[i2], vz[i2],
										(vy[i0] + vy[i1] + vy[i2]) * (1.0f / 3.0f), color});
								}
							}
							base += slen;
						}
						vtx_ptr = chunk_end;
					}
				}
				prim_addr = ResolvePrimPtr(m, m.Read(prim_addr + PRIM_NEXT));
			}
		}

		bool GatherFloorMap(std::span<const u8> memory, std::vector<u8>& data)
		{
			if (memory.size() < MEMORY_SIZE)
				return false;
			const Memory m{memory.first(MEMORY_SIZE)};
			const std::optional<State> s = FindState(m);
			if (!s || !s->map || !IsPlaying(m, *s))
				return false;
			const u32 render = m.Object(G_RENDER_DLL);
			if (!render || !m.Read(render + RENDER_PRIM_READY))
				return false;
			const u32 hitman_bg = m.Object(s->hitman + HITMAN_BASE_GEOM);
			Transform hitman_tm;
			if (!hitman_bg || !ReadRootTransform(m, hitman_bg, hitman_tm))
				return false;

			s32 floor_idx = 0;
			u32 active_world_bg = 0;
			const u32 map_group_ref = FindActiveMapGroup(m, s->map, hitman_bg, hitman_tm.pos, floor_idx, nullptr, &active_world_bg);
			const u32 root_bg = GeomRefToBasePtr(m, map_group_ref);
			const u32 root_extra = root_bg ? m.Object(root_bg + BASEGEOM_GEOM) : 0;
			const u32 geom_buf = m.Object(G_GEOM_BUFFER);
			const u32 pool = geom_buf ? m.Object(geom_buf + GEOMBUF_POOL) : 0;
			const u32 pool_base = pool ? m.Object(pool + POOL_BASE) : 0;
			if (!root_extra || !pool_base)
				return false;

			const u32 first_child = m.Object(root_extra + GROUP_FIRST_CHILD);
			if (!first_child)
				return false;

			std::vector<MapTri> tris;
			tris.reserve(1024);
			std::array<u32, 32> stack{};
			int sp = 0;
			stack[sp++] = first_child;
			int visited = 0;

			while (sp > 0 && visited < 2048 && tris.size() < 16384)
			{
				for (u32 cur = stack[--sp]; cur && visited < 2048 && tris.size() < 16384; visited++)
				{
					// Skip hidden map layers/geoms (bit 10 of m_lControl) so floors never layer on top of each other.
					if ((m.Read(cur + BASEGEOM_CONTROL) & 0x400u) == 0)
					{
						const u32 prim_id = m.Read(cur + BASEGEOM_PRIM);
						if (prim_id > 0 && prim_id < 0x40000)
						{
							Transform tm;
							const u32 prim_addr = m.Object(G_PRIM_TABLE + prim_id * 4);
							if (prim_addr && ReadRootTransform(m, cur, tm))
								DecodeStripPrim(m, prim_addr, tm, tris);
						}
						const u32 extra = m.Object(cur + BASEGEOM_GEOM);
						if (extra && sp < static_cast<int>(stack.size()))
						{
							const u32 vptr = m.Read(extra);
							if (vptr == VPTR_ZGROUP || vptr == VPTR_ZROOM)
							{
								const u32 child = m.Object(extra + GROUP_FIRST_CHILD);
								if (child)
									stack[sp++] = child;
							}
						}
					}
					const u16 next_idx = m.Read<u16>(cur + BASEGEOM_NEXT_IDX);
					cur = (next_idx > 0 && pool_base + static_cast<u32>(next_idx - 1) * 0x70u <= MEMORY_SIZE - 0x70u)
						? pool_base + static_cast<u32>(next_idx - 1) * 0x70u
						: 0;
				}
			}

			if (tris.empty())
				return false;

			// Gather visible room labels for the active floor from CIngameMap::m_rtTexts (+0x1f0, SMapText).
			std::vector<MapLabel> labels;
			const u32 txt_rt = s->map + MAP_TEXTS_REFTAB;
			const s32 txt_count = m.Read<s32>(txt_rt + REFTAB_COUNT);
			const u32 txt_per_blk = m.Read(txt_rt + REFTAB_POOL_SIZE) & 0x7fffffffu;
			const u32 txt_entry_bytes = m.Read(txt_rt + REFTAB_ENTRY_WORDS) * 4;
			if (txt_count > 0 && txt_count <= 256 && txt_per_blk > 0 && txt_entry_bytes >= 0x90 && txt_entry_bytes <= 0x100)
			{
				u32 blk = m.Object(txt_rt + REFTAB_FIRST_BLK);
				u32 in_blk = 0;
				for (s32 i = 0; i < txt_count && blk && labels.size() < MOST_MAP_LABELS; i++)
				{
					const u32 entry = blk + REFTAB_BLK_DATA + in_blk * txt_entry_bytes;
					if (++in_blk >= txt_per_blk)
					{
						blk = m.Object(blk + REFTAB_BLK_NEXT);
						in_blk = 0;
					}
					if (entry + 0x85 >= MEMORY_SIZE || m.Read<u8>(entry + SMAPTEXT_VISIBLE) == 0)
						continue;
					const u32 r_geom = m.Read(entry);
					const u32 bg = GeomRefToBasePtr(m, r_geom);
					if (!bg || !IsIconInActiveGroup(m, bg, active_world_bg, root_bg, 0))
						continue;
					Transform tm;
					if (!ReadRootTransform(m, bg, tm))
						continue;
					char raw_key[96]{};
					for (size_t k = 0; k + 1 < sizeof(raw_key); k++)
					{
						const u8 ch = m.Read<u8>(entry + SMAPTEXT_TEXT + static_cast<u32>(k));
						if (ch == 0)
							break;
						raw_key[k] = static_cast<char>(ch);
					}
					if (!raw_key[0])
						continue;
					MapLabel lbl{};
					lbl.east_dm = tm.pos[0] / 10.0f;
					lbl.north_dm = tm.pos[2] / 10.0f;
					if (!LookupLocaleText(m, raw_key, lbl.text, sizeof(lbl.text)))
					{
						// Fallback: use the trailing segment of the locale key if the .LOC buffer isn't loaded.
						const char* tail = raw_key;
						for (const char* q = raw_key; *q; q++)
							if (*q == '/')
								tail = q + 1;
						size_t n = 0;
						while (n + 1 < sizeof(lbl.text) && tail[n])
						{
							lbl.text[n] = (tail[n] == '_') ? ' ' : tail[n];
							n++;
						}
						lbl.text[n] = '\0';
					}
					if (lbl.text[0])
						labels.push_back(lbl);
				}
			}

			const MapDataHeader hdr{MAP_DATA_MAGIC, static_cast<u32>(tris.size()), static_cast<u32>(labels.size()), 0u};
			data.resize(sizeof(MapDataHeader) + tris.size() * sizeof(MapTri) + labels.size() * sizeof(MapLabel));
			std::memcpy(data.data(), &hdr, sizeof(hdr));
			std::memcpy(data.data() + sizeof(hdr), tris.data(), tris.size() * sizeof(MapTri));
			if (!labels.empty())
				std::memcpy(data.data() + sizeof(hdr) + tris.size() * sizeof(MapTri), labels.data(), labels.size() * sizeof(MapLabel));
			return true;
		}

		bool DrawFloorMap(std::span<const u8> data, const Publish& publish)
		{
			if (data.size() < sizeof(MapDataHeader))
				return false;
			MapDataHeader hdr{};
			std::memcpy(&hdr, data.data(), sizeof(hdr));
			if (hdr.magic != MAP_DATA_MAGIC || hdr.tri_count == 0 || hdr.tri_count > 16384 || hdr.label_count > MOST_MAP_LABELS)
				return false;
			const size_t expected = sizeof(MapDataHeader) + hdr.tri_count * sizeof(MapTri) + hdr.label_count * sizeof(MapLabel);
			if (data.size() < expected)
				return false;

			std::vector<MapTri> tris(hdr.tri_count);
			std::memcpy(tris.data(), data.data() + sizeof(MapDataHeader), hdr.tri_count * sizeof(MapTri));
			std::vector<MapLabel> labels(hdr.label_count);
			if (hdr.label_count > 0)
				std::memcpy(labels.data(), data.data() + sizeof(MapDataHeader) + hdr.tri_count * sizeof(MapTri), hdr.label_count * sizeof(MapLabel));

			float min_x = 1e30f, max_x = -1e30f, min_z = 1e30f, max_z = -1e30f;
			for (const MapTri& t : tris)
			{
				min_x = std::min({min_x, t.x0, t.x1, t.x2});
				max_x = std::max({max_x, t.x0, t.x1, t.x2});
				min_z = std::min({min_z, t.z0, t.z1, t.z2});
				max_z = std::max({max_z, t.z0, t.z1, t.z2});
			}
			const float raw_span = std::max(max_x - min_x, max_z - min_z);
			if (!std::isfinite(raw_span) || raw_span < 50.0f || raw_span > 500000.0f)
				return false;
			const float cx = (min_x + max_x) * 0.5f;
			const float cz = (min_z + max_z) * 0.5f;
			const float span = raw_span * 1.06f;
			const float inv_span = static_cast<float>(MAP_TEX_SIZE) / span;
			const float left = cx - span * 0.5f;
			const float top = cz + span * 0.5f;

			// Painter's order: lower Y bucket (1 cm) first; within the same bucket, draw translucent rooms before opaque walls/doors.
			const auto y_bucket = [](float y) -> s32 {
				return std::isfinite(y) ? static_cast<s32>(std::floor(std::clamp(y, -1e7f, 1e7f))) : 0;
			};
			std::sort(tris.begin(), tris.end(), [&y_bucket](const MapTri& a, const MapTri& b) {
				const s32 ya = y_bucket(a.y_avg);
				const s32 yb = y_bucket(b.y_avg);
				if (ya != yb)
					return ya < yb;
				return (a.color >> 24) < (b.color >> 24);
			});

			std::vector<u32> pixels(static_cast<size_t>(MAP_TEX_SIZE) * MAP_TEX_SIZE, 0);
			const auto edge = [](float ax, float ay, float bx, float by, float px, float py) {
				return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
			};

			for (const MapTri& t : tris)
			{
				const float sx0 = (t.x0 - left) * inv_span;
				const float sy0 = (top - t.z0) * inv_span;
				const float sx1 = (t.x1 - left) * inv_span;
				const float sy1 = (top - t.z1) * inv_span;
				const float sx2 = (t.x2 - left) * inv_span;
				const float sy2 = (top - t.z2) * inv_span;
				const float area = edge(sx0, sy0, sx1, sy1, sx2, sy2);
				if (std::abs(area) < 0.05f)
					continue;
				const int x0 = std::max(0, static_cast<int>(std::floor(std::min({sx0, sx1, sx2}))));
				const int x1 = std::min(MAP_TEX_SIZE - 1, static_cast<int>(std::ceil(std::max({sx0, sx1, sx2}))));
				const int y0 = std::max(0, static_cast<int>(std::floor(std::min({sy0, sy1, sy2}))));
				const int y1 = std::min(MAP_TEX_SIZE - 1, static_cast<int>(std::ceil(std::max({sy0, sy1, sy2}))));
				const float sign = area > 0.0f ? 1.0f : -1.0f;
				const float dx0 = (sy1 - sy0) * sign, dy0 = (sx0 - sx1) * sign;
				const float dx1 = (sy2 - sy1) * sign, dy1 = (sx1 - sx2) * sign;
				const float dx2 = (sy0 - sy2) * sign, dy2 = (sx2 - sx0) * sign;
				const float px0 = static_cast<float>(x0) + 0.5f;
				const float py0 = static_cast<float>(y0) + 0.5f;
				float row_e0 = edge(sx0, sy0, sx1, sy1, px0, py0) * sign;
				float row_e1 = edge(sx1, sy1, sx2, sy2, px0, py0) * sign;
				float row_e2 = edge(sx2, sy2, sx0, sy0, px0, py0) * sign;
				const u32 sa = t.color >> 24;
				const u32 sr = (t.color >> 16) & 0xffu;
				const u32 sg = (t.color >> 8) & 0xffu;
				const u32 sb = t.color & 0xffu;
				for (int y = y0; y <= y1; y++, row_e0 += dy0, row_e1 += dy1, row_e2 += dy2)
				{
					float e0 = row_e0, e1 = row_e1, e2 = row_e2;
					const size_t row = static_cast<size_t>(y) * MAP_TEX_SIZE;
					for (int x = x0; x <= x1; x++, e0 += dx0, e1 += dx1, e2 += dx2)
					{
						if (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f)
						{
							const size_t idx = row + x;
							if (sa >= 250u || (pixels[idx] >> 24) == 0u)
							{
								pixels[idx] = t.color;
							}
							else if (sa > 0u)
							{
								const u32 dst = pixels[idx];
								const u32 da = dst >> 24;
								const u32 inv = 255u - sa;
								const u32 oa = std::min(255u, sa + (da * inv) / 255u);
								const u32 or_ = std::min(255u, (sr * sa + ((dst >> 16) & 0xffu) * inv) / 255u);
								const u32 og = std::min(255u, (sg * sa + ((dst >> 8) & 0xffu) * inv) / 255u);
								const u32 ob = std::min(255u, (sb * sa + (dst & 0xffu) * inv) / 255u);
								pixels[idx] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
							}
						}
					}
				}
			}

			struct MapBounds
			{
				float cx, cz, span, pad;
			};
			if (!PublishNumbers(publish, "mapbounds", std::vector<MapBounds>{{cx, cz, span, 0.0f}}))
				return false;

			// Pack room labels as float records: [count, (east_dm, north_dm, 12x 2-byte ASCII pairs) * count].
			std::vector<float> label_nums;
			label_nums.reserve(1 + labels.size() * 14);
			label_nums.push_back(static_cast<float>(labels.size()));
			for (const MapLabel& lbl : labels)
			{
				label_nums.push_back(lbl.east_dm);
				label_nums.push_back(lbl.north_dm);
				for (int k = 0; k < 12; k++)
				{
					const u32 c0 = static_cast<unsigned char>(lbl.text[k * 2]);
					const u32 c1 = static_cast<unsigned char>(lbl.text[k * 2 + 1]);
					label_nums.push_back(static_cast<float>(c0 | (c1 << 8)));
				}
			}
			PublishNumbers(publish, "maplabels", label_nums);
			return publish("map", MAP_TEX_SIZE, MAP_TEX_SIZE, -1, pixels);
		}

		// ---- Runtime rating names extraction from SCENES/M01/M01_NEWS.ZIP -> M01_news.LOC ----

		bool ReadDiscRange(const SectorReader& read, const DiscFile& file, u32 offset, u32 length, Buffer& out)
		{
			if (!file.sector || offset > file.size || length > file.size - offset)
				return false;
			constexpr u32 SECTOR = 2048;
			const u32 start_sector = file.sector + offset / SECTOR;
			const u32 lead = offset % SECTOR;
			const u32 total = ((lead + length + SECTOR - 1) / SECTOR) * SECTOR;
			Buffer raw(total);
			if (!read(start_sector, raw))
				return false;
			out.assign(raw.begin() + lead, raw.begin() + lead + length);
			return true;
		}

		bool EndsWithCaseInsensitive(std::string_view s, std::string_view suffix)
		{
			if (s.size() < suffix.size())
				return false;
			const size_t base = s.size() - suffix.size();
			for (size_t i = 0; i < suffix.size(); i++)
			{
				if (std::tolower(static_cast<unsigned char>(s[base + i])) != std::tolower(static_cast<unsigned char>(suffix[i])))
					return false;
			}
			return true;
		}

		Buffer ReadZipEntry(const SectorReader& read, const DiscFile& zip, std::string_view name_suffix)
		{
			if (!zip.sector || zip.size < 22)
				return {};
			const u32 tail_len = std::min<u32>(zip.size, 4096u);
			Buffer tail;
			if (!ReadDiscRange(read, zip, zip.size - tail_len, tail_len, tail))
				return {};

			size_t eocd = tail.size();
			for (size_t i = tail.size() - 22 + 1; i-- > 0;)
			{
				if (Word(tail.data() + i) == 0x06054b50u)
				{
					eocd = i;
					break;
				}
			}
			if (eocd == tail.size())
				return {};

			const u32 cd_size = Word(tail.data() + eocd + 12);
			const u32 cd_offset = Word(tail.data() + eocd + 16);
			if (cd_size == 0 || cd_size > 262144u || cd_offset > zip.size || cd_size > zip.size - cd_offset)
				return {};

			Buffer cd;
			if (!ReadDiscRange(read, zip, cd_offset, cd_size, cd))
				return {};

			size_t pos = 0;
			while (pos + 46 <= cd.size())
			{
				if (Word(cd.data() + pos) != 0x02014b50u)
					break;
				const u16 method = static_cast<u16>(cd[pos + 10] | (cd[pos + 11] << 8));
				const u32 comp_size = Word(cd.data() + pos + 20);
				const u32 uncomp_size = Word(cd.data() + pos + 24);
				const u16 name_len = static_cast<u16>(cd[pos + 28] | (cd[pos + 29] << 8));
				const u16 extra_len = static_cast<u16>(cd[pos + 30] | (cd[pos + 31] << 8));
				const u16 comment_len = static_cast<u16>(cd[pos + 32] | (cd[pos + 33] << 8));
				const u32 local_off = Word(cd.data() + pos + 42);
				if (pos + 46 + name_len + extra_len + comment_len > cd.size())
					break;

				const std::string_view entry_name(reinterpret_cast<const char*>(cd.data() + pos + 46), name_len);
				if (EndsWithCaseInsensitive(entry_name, name_suffix))
				{
					if (comp_size > 1024u * 1024u || uncomp_size == 0 || uncomp_size > 4u * 1024u * 1024u)
						return {};
					Buffer lfh;
					if (!ReadDiscRange(read, zip, local_off, 30, lfh) || Word(lfh.data()) != 0x04034b50u)
						return {};
					const u16 l_name = static_cast<u16>(lfh[26] | (lfh[27] << 8));
					const u16 l_extra = static_cast<u16>(lfh[28] | (lfh[29] << 8));
					const u32 data_off = local_off + 30u + l_name + l_extra;
					Buffer compressed;
					if (!ReadDiscRange(read, zip, data_off, comp_size, compressed))
						return {};
					if (method == 0)
						return compressed;
					if (method != 8)
						return {};

					Buffer out(uncomp_size);
					z_stream zs{};
					zs.next_in = compressed.data();
					zs.avail_in = static_cast<uInt>(compressed.size());
					zs.next_out = out.data();
					zs.avail_out = static_cast<uInt>(out.size());
					if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
						return {};
					const int res = inflate(&zs, Z_FINISH);
					const size_t produced = zs.total_out;
					inflateEnd(&zs);
					if (res != Z_STREAM_END && produced != uncomp_size)
						return {};
					out.resize(produced);
					return out;
				}
				pos += 46u + name_len + extra_len + comment_len;
			}
			return {};
		}

		bool PublishHitmanLasting(const SectorReader& read, const Publish& publish)
		{
			const DiscFile zip = FindFile(read, "SCENES/M01/M01_NEWS.ZIP");
			const Buffer loc = ReadZipEntry(read, zip, "M01_news.LOC");
			if (loc.size() < 64)
				return false;

			static constexpr char NEEDLE[] = {'R', 'a', 't', 'i', 'n', 'g', '\0', '\x10'};
			const auto it = std::search(loc.begin(), loc.end(), std::begin(NEEDLE), std::end(NEEDLE));
			if (it == loc.end())
				return false;

			const size_t count_pos = static_cast<size_t>(it - loc.begin()) + sizeof(NEEDLE);
			if (count_pos >= loc.size())
				return false;
			const u32 count = loc[count_pos];
			if (count < 49)
				return false;

			const size_t offs_pos = count_pos + 1;
			const size_t entries_base = offs_pos + static_cast<size_t>(count - 1) * 4u;
			if (entries_base >= loc.size())
				return false;

			std::array<std::string, 49> ratings;
			u32 found = 0;
			for (u32 i = 0; i < count; i++)
			{
				const size_t rel = (i == 0) ? 0u : static_cast<size_t>(Word(loc.data() + offs_pos + (i - 1) * 4u));
				const size_t at = entries_base + rel;
				if (at >= loc.size())
					continue;
				size_t key_end = at;
				while (key_end < loc.size() && loc[key_end] != 0)
					key_end++;
				if (key_end + 2 >= loc.size() || loc[key_end + 1] != 0x09)
					continue;
				const size_t key_len = key_end - at;
				if (key_len != 3 || loc[at + 1] != 'x')
					continue;
				const int v = loc[at] - '0';
				const int n = loc[at + 2] - '0';
				if (v < 0 || v > 6 || n < 0 || n > 6)
					continue;

				const size_t val_start = key_end + 2;
				size_t val_end = val_start;
				while (val_end < loc.size() && loc[val_end] != 0)
					val_end++;
				std::string name;
				name.reserve(val_end - val_start);
				for (size_t k = val_start; k < val_end; k++)
					name.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(loc[k]))));
				if (ratings[v * 7 + n].empty() && !name.empty())
				{
					ratings[v * 7 + n] = std::move(name);
					found++;
				}
			}
			if (found != 49)
				return false;

			struct RatingRow
			{
				float pairs[12];
			};
			std::vector<RatingRow> rows(49);
			for (int i = 0; i < 49; i++)
			{
				const std::string& s = ratings[i];
				for (int k = 0; k < 12; k++)
				{
					const u32 c0 = (k * 2 < static_cast<int>(s.size())) ? static_cast<unsigned char>(s[k * 2]) : 0u;
					const u32 c1 = (k * 2 + 1 < static_cast<int>(s.size())) ? static_cast<unsigned char>(s[k * 2 + 1]) : 0u;
					rows[i].pairs[k] = static_cast<float>(c0 | (c1 << 8));
				}
			}
			return PublishNumbers(publish, "ratings", rows);
		}

		constexpr Drawing MAP_DRAWING = {GatherFloorMap, DrawFloorMap};

		constexpr Texture HITMAN_TEXTURES[] = {
			{"weapons", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &WEAPONS_DRAWING},
			{"healthbar", 0, 0, 8, Layout::Upload, 0, 0, 0, 0, 0, FindHealthBarTexture},
			{"mapicons", 0, 0, 8, Layout::Upload, 0, 0, 0, 0, 0, FindMapIconsTexture},
			{"map", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &MAP_DRAWING},
		};
	} // namespace

	constexpr Panel HitmanBloodMoneyPanel = {
		.read = ReadHitmanBloodMoney,
		.memory = HITMAN_TEXTURES,
		.switches = HitmanSwitches,
		.lasting = PublishHitmanLasting,
	};
} // namespace GamePanels
