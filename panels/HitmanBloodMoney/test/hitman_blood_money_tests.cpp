// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Hitman: Blood Money (USA, SLUS-21108): telemetry reader, HUD switches, radar marks, and weapon texture extraction.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::HitmanBloodMoney;

	// Independent word offsets for checking the reader's output.
	constexpr u32 HITMAN_FLAGS = 0, HITMAN_TENSION = 1, HITMAN_DISGUISE = 2, HITMAN_VISIBILITY = 3;
	constexpr u32 HITMAN_LEVEL = 4, HITMAN_WITNESSES = 5, HITMAN_TARGETS_ALIVE = 6, HITMAN_TARGETS_TOTAL = 7;
	constexpr u32 HITMAN_OBJ_DONE = 8, HITMAN_WEAPON_NAME = 10, HITMAN_WEAPON_NAME_WORDS = 6, HITMAN_RATING = 16;
	constexpr u32 HITMAN_HAS_COMPASS = 1, HITMAN_HAS_WEAPON = 2, HITMAN_HAS_BULLETS = 4;

	// Synthetic heap addresses in 32 MB EE RAM.
	constexpr u32 SYS = 0x1000000;
	constexpr u32 CUT_MGR = 0x1002000;
	constexpr u32 GD = 0x1010000;
	constexpr u32 XML_HOLDER = 0x1018000;
	constexpr u32 XML_GUI = 0x1019000;
	constexpr u32 OSD = 0x1020000;
	constexpr u32 WD = 0x1024000;
	constexpr u32 GUI = 0x1028000;
	constexpr u32 HITMAN = 0x1030000;
	constexpr u32 HITMAN_BG = 0x1032000;
	constexpr u32 CAM = 0x1034000;
	constexpr u32 CAM_BG = 0x1036000;
	constexpr u32 MAP = 0x1040000;
	constexpr u32 MAP_BLK = 0x1044000;
	constexpr u32 LC = 0x1050000;
	constexpr u32 GEOM_BUF = 0x1060000;
	constexpr u32 GEOM_POOL = 0x1061000;
	constexpr u32 GEOM_BASE = 0x1062000;
	constexpr u32 GEOM_GEN = 0x1068000;
	constexpr u32 WEAPON_STR = 0x1070000;
	constexpr u32 SPRITE_INFO = 0x1072000;
	constexpr u32 RENDER_DLL = 0x1080000;
	constexpr u32 PRIM_OBJ = 0x1084000;
	constexpr u32 TEX_OBJ = 0x1088000;
	constexpr u32 TEX_PAL = 0x1090000;
	constexpr u32 TEX_PIX = 0x1094000;

	constexpr u32 GEOM_STRIDE = 0x70;
	constexpr u32 GEOM_CAP = 32;

	void PutString(GuestMemory& mem, u32 addr, const char* s)
	{
		std::memcpy(&mem.Bytes()[addr], s, std::strlen(s) + 1);
	}

	void PutIdentityTransform(GuestMemory& mem, u32 bg, float x, float y, float z, float yaw_deg = 0.0f)
	{
		const float rad = yaw_deg * (3.14159265f / 180.0f);
		const float c = std::cos(rad), s = std::sin(rad);
		// Glacier m_mMat stores Row0=Z-basis, Row1=Y-basis, Row2=X-basis (verified from mreset 0x121984).
		const float mat[9] = {s, 0.0f, c, 0.0f, 1.0f, 0.0f, c, 0.0f, -s};
		for (u32 i = 0; i < 9; i++)
			mem.Put(bg + i * 4, mat[i]);
		mem.Put(bg + 0x24, x);
		mem.Put(bg + 0x28, y);
		mem.Put(bg + 0x2c, z);
		mem.Put(bg + 0x50, 0u);
	}

	void PutMapIcon(GuestMemory& mem, u32 index, u32 ref_slot, u8 visible, s32 icon_type, float x, float y, float z, float yaw_deg = 0.0f)
	{
		const u32 ref = ref_slot + 1; // generation 0, slot ref_slot
		mem.Put<s16>(GEOM_GEN + ref_slot * 2, 0);
		PutIdentityTransform(mem, GEOM_BASE + ref_slot * GEOM_STRIDE, x, y, z, yaw_deg);
		const u32 entry = MAP_BLK + 0x10 + index * 12;
		mem.Put(entry + 0, ref);
		mem.Put<u8>(entry + 4, visible);
		mem.Put<s32>(entry + 8, icon_type);
	}

	std::string UnpackWeaponName(const Frame& f)
	{
		std::string out;
		for (u32 w = 0; w < HITMAN_WEAPON_NAME_WORDS; w++)
		{
			const u32 word = static_cast<u32>(f[Points + HITMAN_WEAPON_NAME + w]);
			for (u32 b = 0; b < 4; b++)
			{
				const char ch = static_cast<char>((word >> (b * 8)) & 0xff);
				if (!ch)
					return out;
				out.push_back(ch);
			}
		}
		return out;
	}

	GuestMemory VintageYear()
	{
		GuestMemory mem;
		// Verified SLUS-21108 code words
		mem.Put(0x3a45b0, 0x920f0011u);
		mem.Put(0x3a46ac, 0x920f0018u);
		mem.Put(0x3a48d0, 0x920f0031u);

		// Globals
		mem.Put(0x4a6fb4, SYS);
		mem.Put(0x4a6fc8, GD);
		mem.Put(0x4a6fcc, RENDER_DLL);
		mem.Put(0x4cf98c, GEOM_BUF);
		mem.Put(0x5340dc, 1u);

		// ZSysInterface
		mem.Put<s32>(SYS + 0x28, 263 * 1024); // 04:23 elapsed mission time
		mem.Put<s32>(SYS + 0x64, 640);
		mem.Put(SYS + 0x950, CUT_MGR);
		mem.Put(CUT_MGR + 0x300, 0u);

		// ZHM3GameData
		mem.Put(GD, 0x57cb88u);
		mem.Put(GD + 0xa1c, XML_HOLDER);
		mem.Put(XML_HOLDER + 4, XML_GUI);
		mem.Put(XML_GUI + 0x31c, 0u);
		mem.Put(GD + 0xa40, HITMAN);
		mem.Put(GD + 0xa48, LC);
		mem.Put(GD + 0xa4c, OSD);
		mem.Put(GD + 0xa50, GUI);
		mem.Put(GD + 0xa54, MAP);
		// Profile 0 -> mission 2 (A Vintage Year)
		mem.Put(GD + 0xa58 + 0x08 + 0x5c04, 0u);
		mem.Put<s32>(GD + 0xa58 + 0x08 + 0x64, 2);

		// ZOSD
		mem.Put(OSD, 0x578cc0u);
		mem.Put<u8>(OSD + 0x11, 1); // m_bDrawOSD
		mem.Put<u8>(OSD + 0x12, 1); // m_bDrawSubtitles
		mem.Put<u8>(OSD + 0x13, 1); // m_bDrawCrosshairs
		mem.Put<u8>(OSD + 0x19, 1); // m_bDrawWeaponDisplay
		mem.Put<u8>(OSD + 0x1c, 1); // m_bDrawActionMenu
		mem.Put<u8>(OSD + 0x30, 1); // m_bInitsDone
		mem.Put<u8>(OSD + 0x31, 0); // m_bIsM00AndConsole (compass shown)
		mem.Put(OSD + 0x38, CAM);
		mem.Put(OSD + 0x7c, 468.0f); // 640 - 172
		mem.Put(OSD + 0x88, 532.0f); // 640 - 108
		mem.Put(OSD + 0x98, WD);
		mem.Put<s32>(OSD + 0xa0, 2); // SI_W_PISTOL_COSTUM
		mem.Put(OSD + 0xb8, 0.78f); // Health 780/1000
		mem.Put(OSD + 0x158, 0.5f);
		mem.Put(OSD + 0x160, 0.35f); // Tension 350/1000
		mem.Put(OSD + 0x188, 42.0f); // Disguise 42% (0..100 -> 420/1000)
		mem.Put(OSD + 0x190, 0.15f); // Visibility 150/1000
		mem.Put(OSD + 0x2d8, SPRITE_INFO);
		mem.Put(OSD + 0x390, 51.0f);
		mem.Put(OSD + 0x39c, 48.0f);
		mem.Put(OSD + 0x428, 75.0f);

		// ZWeaponDisplay
		mem.Put(WD, 0x5799e8u);
		PutString(mem, WEAPON_STR, "SILVERBALLER");
		mem.Put(WD + 0x5c, WEAPON_STR);
		mem.Put<s32>(WD + 0x98, 7);
		mem.Put<s32>(WD + 0x9c, 49);
		mem.Put<u8>(WD + 0xa0, 1);
		mem.Put<u8>(WD + 0xa1, 1);

		// ZGui
		mem.Put(GUI, 0x579ba8u);
		mem.Put(GUI + 0x50, 0u);

		// ZHitman3 & main camera (Glacier world units = cm; looking North: -row2 = (0, 0, 1))
		mem.Put(HITMAN, 0x570150u);
		mem.Put(HITMAN + 0x04, HITMAN_BG);
		mem.Put<u8>(HITMAN + 0x88, 0);
		mem.Put(HITMAN + 0x388, 0u);
		PutIdentityTransform(mem, HITMAN_BG, 1000.0f, 0.0f, 2000.0f);

		mem.Put(CAM + 0x04, CAM_BG);
		PutIdentityTransform(mem, CAM_BG, 1000.0f, 200.0f, 1800.0f, 180.0f);

		// ZHM3LevelControl
		mem.Put<u8>(LC + 0x1b0, 0); // tape not stolen
		mem.Put(LC + 0x2b8, 0u);
		mem.Put(LC + 0x2bc, 0b101u); // 2 objectives completed
		mem.Put<s32>(LC + 0x474 + 0x14, 1); // 1 witness
		mem.Put(LC + 0x520, 0x1234u); // CCTV security device exists

		// ZGeomBuffer pool
		mem.Put(GEOM_BUF + 0x0c, GEOM_POOL);
		mem.Put(GEOM_POOL + 0x04, GEOM_STRIDE);
		mem.Put(GEOM_POOL + 0x08, GEOM_CAP);
		mem.Put(GEOM_POOL + 0x0c, GEOM_BASE);
		mem.Put(GEOM_POOL + 0x10, GEOM_GEN);

		// CIngameMap icons: Hitman (skipped), living Target ahead, dead Target, Guard right+above, hidden Guard (skipped)
		mem.Put(MAP, 0x579038u);
		mem.Put(MAP + 0x1d4 + 0x04, MAP_BLK);
		mem.Put(MAP + 0x1d4 + 0x0c, 16u);
		mem.Put<s32>(MAP + 0x1d4 + 0x14, 5);
		mem.Put(MAP + 0x1d4 + 0x18, 3u); // 12 bytes per SIconInstance
		PutMapIcon(mem, 0, 0, 1, 10, 1000.0f, 0.0f, 2000.0f); // Hitman (self)
		PutMapIcon(mem, 1, 1, 1, 13, 1000.0f, 0.0f, 3500.0f); // Target 15m North
		PutMapIcon(mem, 2, 2, 1, 18, 500.0f, -400.0f, 2000.0f); // Dead Target 5m West, below
		PutMapIcon(mem, 3, 3, 1, 11, 2200.0f, 450.0f, 2000.0f); // Enemy 12m East, above
		PutMapIcon(mem, 4, 4, 0, 11, 1000.0f, 0.0f, 2500.0f); // Hidden enemy

		return mem;
	}
} // namespace

TEST(HitmanBloodMoney, IdentifiesUSADiscAndReadsTelemetryAndRadar)
{
	EXPECT_EQ(Identify("SLUS-21108", 0x13E1AD6A), GAME);
	EXPECT_EQ(Identify("SLUS-21108", 0x13E1AD6B), Game::None);
	EXPECT_EQ(Identify("SLES-53028", 0x13E1AD6A), Game::None);

	const GuestMemory mem = VintageYear();
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 780);
	EXPECT_EQ(f[Capacity], 1000);
	EXPECT_EQ(f[Facing], 180); // Identity matrix: Glacier forward (-Z) points South (0, 0, -1)
	EXPECT_EQ(f[Selected], 2);
	EXPECT_EQ(f[Clip], 7);
	EXPECT_EQ(f[Reserve], 49);
	EXPECT_EQ(f[Points + HITMAN_TENSION], 350);
	EXPECT_EQ(f[Points + HITMAN_DISGUISE], 420);
	EXPECT_EQ(f[Points + HITMAN_VISIBILITY], 150);
	EXPECT_EQ(f[Points + HITMAN_LEVEL], 2);
	EXPECT_EQ(f[Points + HITMAN_WITNESSES], 1);
	EXPECT_EQ(f[Points + HITMAN_TARGETS_ALIVE], 1);
	EXPECT_EQ(f[Points + HITMAN_TARGETS_TOTAL], 2);
	EXPECT_EQ(f[Points + HITMAN_OBJ_DONE], 2);
	EXPECT_EQ(UnpackWeaponName(f), "SILVERBALLER");

	const u32 flags = static_cast<u32>(f[Points + HITMAN_FLAGS]);
	EXPECT_TRUE(flags & HITMAN_HAS_COMPASS);
	EXPECT_TRUE(flags & HITMAN_HAS_WEAPON);
	EXPECT_TRUE(flags & HITMAN_HAS_BULLETS);
	EXPECT_EQ(f[LapTime], 263);

	// 3 visible non-Hitman icons in 1:1 map space (East = +X, North = +Z):
	// Target (dx=0, dz=+15m -> East=0, North=+150, same floor), Dead Target (dx=-5m, dz=0 -> East=-50, North=0, below),
	// Enemy (dx=+12m, dz=0 -> East=+120, North=0, above)
	ASSERT_EQ(f[Nearby], 3);
	EXPECT_EQ(PointX(f[Crowd + 0]), 0);
	EXPECT_EQ(PointY(f[Crowd + 0]), 150);
	EXPECT_EQ(f[Crowd + 1] & 0x3f, 13); // Target
	EXPECT_EQ((f[Crowd + 1] >> 6) & 3, 0); // same floor

	EXPECT_EQ(PointX(f[Crowd + 2]), -50);
	EXPECT_EQ(PointY(f[Crowd + 2]), 0);
	EXPECT_EQ(f[Crowd + 3] & 0x3f, 18); // TargetDead
	EXPECT_EQ((f[Crowd + 3] >> 6) & 3, 2); // below

	EXPECT_EQ(PointX(f[Crowd + 4]), 120);
	EXPECT_EQ(PointY(f[Crowd + 4]), 0);
	EXPECT_EQ(f[Crowd + 5] & 0x3f, 11); // Enemy
	EXPECT_EQ((f[Crowd + 5] >> 6) & 3, 1); // above
}

TEST(HitmanBloodMoney, HandlesMeleeNoBulletsAndHardcore)
{
	GuestMemory mem = VintageYear();
	mem.Put<u8>(WD + 0xa1, 0); // no bullets (e.g. Fiber Wire)
	PutString(mem, WEAPON_STR, "FIBER WIRE");
	mem.Put<s32>(OSD + 0xa0, 9); // SI_CLOSECOMBAT
	mem.Put<u8>(LC + 0x1b0, 1); // CCTV tape stolen

	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Clip], -1);
	EXPECT_EQ(f[Reserve], -1);
	EXPECT_EQ(UnpackWeaponName(f), "FIBER WIRE");
	EXPECT_FALSE(static_cast<u32>(f[Points + HITMAN_FLAGS]) & HITMAN_HAS_BULLETS);

	// Hardcore mode disables sampling completely.
	const Frame hc = Sample(GAME, mem.Bytes(), true);
	EXPECT_EQ(hc[Valid], 0);
}

TEST(HitmanBloodMoney, RejectsMenusCutscenesDeathAndBadPointers)
{
	const GuestMemory good = VintageYear();
	ExpectRejected(good, GAME, 0x3a45b0, 0u, "mismatched code word");
	ExpectRejected(good, GAME, GD, 0x123456u, "wrong ZHM3GameData vptr");
	ExpectRejected(good, GAME, OSD, 0x123456u, "wrong ZOSD vptr");
	ExpectRejected(good, GAME, 0x5340dc, 0u, "global OSD disabled");
	ExpectRejected(good, GAME, OSD + 0x30, u8{0}, "OSD not initialized");
	ExpectRejected(good, GAME, OSD + 0x11, u8{0}, "m_bDrawOSD off");
	ExpectRejected(good, GAME, OSD + 0x14, u8{1}, "ingame pause menu open");
	ExpectRejected(good, GAME, OSD + 0x15, u8{1}, "inventory menu open");
	ExpectRejected(good, GAME, GUI + 0x50, 0x08u, "map window open in ZGui");
	ExpectRejected(good, GAME, XML_GUI + 0x31c, 1u, "XML menu open");
	ExpectRejected(good, GAME, HITMAN + 0x388, 1u << 18, "Hitman dead");
	ExpectRejected(good, GAME, HITMAN + 0x88, u8{1}, "Hitman in cutscene");
	ExpectRejected(good, GAME, CUT_MGR + 0x300, 1u, "cutscene manager active");
	ExpectRejected(good, GAME, OSD + 0xb8, NOT_A_NUMBER, "NaN health");
}

TEST(HitmanBloodMoney, MovesSelectedHudOffScreenAndRestoresCleanly)
{
	const GuestMemory good = VintageYear();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	ExpectItemsComeBackWithout(GAME, good.Bytes(), 0x4a6fc8, 0u);
	ExpectNothingIsWrittenTo(GAME, good.Bytes(), 0x4a6fc8, {OSD});

	// Verify selective hiding keeps crosshairs, subtitles, and action menu untouched.
	std::vector<u8> ram = good.Bytes();
	OwnDisplay display;
	const u32 want = Bit(Item::Health) | Bit(Item::Weapon) | Bit(Item::Compass);
	ASSERT_TRUE(display.Update(GAME, ram, want, false));

	const auto read_u32 = [&](u32 addr) {
		u32 v;
		std::memcpy(&v, &ram[addr], 4);
		return v;
	};
	EXPECT_EQ(read_u32(OSD + 0x39c), 0x461c4000u); // Health BG off screen
	EXPECT_EQ(read_u32(OSD + 0x390), 0x461c4000u); // Health bar off screen
	EXPECT_EQ(read_u32(OSD + 0x428), 0x461c4000u); // Disguise/tense bar off screen
	EXPECT_EQ(read_u32(OSD + 0x7c), 0x461c4000u); // Weapon display off screen
	EXPECT_EQ(read_u32(OSD + 0x88), 0x461c4000u); // Weapon sprite off screen
	EXPECT_EQ(ram[OSD + 0x30], 1u); // m_bInitsDone intact
	EXPECT_EQ(ram[OSD + 0x31], 2u); // compass self-mark
	EXPECT_EQ(ram[OSD + 0x12], 1u); // subtitles untouched
	EXPECT_EQ(ram[OSD + 0x13], 1u); // crosshair untouched
	EXPECT_EQ(ram[OSD + 0x1c], 1u); // action menu untouched

	// Save-state reload with items already hidden restores original HUD cleanly.
	OwnDisplay reloaded = AfterLoading();
	ASSERT_TRUE(reloaded.Update(GAME, ram, 0, false));
	EXPECT_EQ(ram, good.Bytes());
}

TEST(HitmanBloodMoney, LeavesM00CompassAndUnrecognizedCodeUntouched)
{
	// On M00, m_bIsM00AndConsole is natively 1; panel must not overwrite it to 2 or restore it to 0.
	GuestMemory m00 = VintageYear();
	m00.Put<u8>(OSD + 0x31, 1);
	std::vector<u8> ram = m00.Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, ram, Bit(Item::Health) | Bit(Item::Weapon) | Bit(Item::Compass), false));
	EXPECT_EQ(ram[OSD + 0x31], 1u);
	ASSERT_TRUE(display.Update(GAME, ram, 0, false));
	EXPECT_EQ(ram[OSD + 0x31], 1u);
	EXPECT_EQ(ram, m00.Bytes());

	// Unrecognized code word prevents any HUD writes.
	GuestMemory wrong = VintageYear();
	wrong.Put(0x3a48d0, 0u);
	std::vector<u8> untouched = wrong.Bytes();
	OwnDisplay d2;
	EXPECT_FALSE(d2.Update(GAME, untouched, ~0u, false));
	EXPECT_EQ(untouched, wrong.Bytes());
}

TEST(HitmanBloodMoney, FindsAndDecodesWeaponTextureFromMemory)
{
	GuestMemory mem = VintageYear();
	// Sprite info for SI_W_PISTOL_COSTUM (sid=2) -> prim_id 10 -> tex_id 5 -> ZTexturePS2 (32x32 32-bit linear)
	mem.Put(SPRITE_INFO + 2 * 12, 10u);
	mem.Put(0x4a70c0 + 10 * 4, PRIM_OBJ);
	mem.Put<u16>(PRIM_OBJ + 4, 5u);
	mem.Put(RENDER_DLL + 0x20, 1u);
	mem.Put(RENDER_DLL + 0x30, 1u);
	mem.Put(RENDER_DLL + 0xc0 + 5 * 4, TEX_OBJ);

	mem.Put<u16>(TEX_OBJ + 0, 16);
	mem.Put<u16>(TEX_OBJ + 2, 16);
	PutString(mem, TEX_OBJ + 0x14, "OSD_PISTOL");
	mem.Put(TEX_OBJ + 0x44, 0u);
	mem.Put(TEX_OBJ + 0x48, 0u); // 32-bit linear RGBA
	mem.Put(TEX_OBJ + 0x4c, TEX_PIX);
	for (u32 i = 0; i < 16 * 16; i++)
		mem.Put(TEX_PIX + i * 4, 0x80332211u); // PS2 alpha 0x80 -> 0xff

	auto shots = TexturesInMemory(GAME, AllParts(GAME));
	CaptureMain(shots, mem.Bytes());
	std::string published_name;
	int pw = 0, ph = 0;
	const Parts got = PublishTextures(shots, [&](const char* name, int w, int h, int, const std::vector<u32>& pixels) {
		published_name = name;
		pw = w;
		ph = h;
		return !pixels.empty();
	});
	EXPECT_NE(got, 0u);
	EXPECT_EQ(published_name, "weapon2");
	EXPECT_EQ(pw, 16);
	EXPECT_EQ(ph, 16);

	// Weapon 3 wasn't resident when weapon 2 was published. Retry just the missing parts.
	mem.Put<s32>(OSD + 0xa0, 3);
	mem.Put(SPRITE_INFO + 3 * 12, 10u);
	shots = TexturesInMemory(GAME, AllParts(GAME) & ~got);
	CaptureMain(shots, mem.Bytes());
	std::vector<std::string> names;
	const Parts next = PublishTextures(shots, [&](const char* name, int, int, int, const std::vector<u32>&) {
		names.emplace_back(name);
		return true;
	});
	EXPECT_EQ(names, std::vector<std::string>{"weapon3"});
	EXPECT_NE(next, 0u);
	EXPECT_EQ(next & got, 0u);
}

TEST(HitmanBloodMoney, SkipsOnlyTheMarkerWithANonfiniteTransform)
{
	GuestMemory mem = VintageYear();
	mem.Put(GEOM_BASE + 3 * GEOM_STRIDE + 7 * 4, 0x7fc00000u);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 2);
}

TEST(HitmanBloodMoney, PreservesLateTargetsAndExitsWhenTheRadarIsFull)
{
	GuestMemory mem = VintageYear();
	mem.Put(MAP + 0x1d4 + 0x0c, 256u);
	mem.Put<s32>(MAP + 0x1d4 + 0x14, 194);
	for (u32 i = 0; i < 192; i++)
		PutMapIcon(mem, i, 1, 1, 11, 1000, 0, 2100);
	PutMapIcon(mem, 192, 2, 1, 13, 13500, 0, 2000); // 125 metres east
	PutMapIcon(mem, 193, 3, 1, 8, 1000, 0, 4000);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 192);
	bool target = false, exit = false;
	for (int i = 0; i < f[Nearby]; i++)
	{
		const s32 kind = f[Crowd + i * 2 + 1] & 63;
		target |= kind == 13 && PointX(f[Crowd + i * 2]) == 1250;
		exit |= kind == 8 && PointY(f[Crowd + i * 2]) == 200;
	}
	EXPECT_TRUE(target);
	EXPECT_TRUE(exit);
}

TEST(HitmanBloodMoney, ReadsTheScoringCurveFromTheRunningGame)
{
	GuestMemory mem = VintageYear();
	mem.Put(0x54a970 + 0x3c, 1u);
	EXPECT_EQ(mem.Read(GAME)[Points + HITMAN_RATING], 0xff);
	mem.Put<float>(0x5b8a98 + 4, 5.0f);
	EXPECT_EQ(mem.Read(GAME)[Points + HITMAN_RATING], 3);
}

TEST(HitmanBloodMoney, CalculatesExactProjectedRatingFromStats)
{
	GuestMemory mem = VintageYear();
	mem.Put<float>(0x5b8a98 + 4, 1.0f);
	// Clean run -> Silent Assassin (eViolence=0, eNoise=0 -> 0x00)
	EXPECT_EQ(mem.Read(GAME)[Points + HITMAN_RATING], 0x00);

	// 1 witness (weight 8 -> 8.0 * 0.06 = 0.48 -> ceil = 1) -> Professional (0x01)
	mem.Put(0x54a970 + 0x3c, 1u);
	EXPECT_EQ(mem.Read(GAME)[Points + HITMAN_RATING], 0x01);

	// 1 innocent killed (weight 12 -> 12.0 * 0.06 = 0.72 -> ceil = 1) -> Specialist (0x11)
	mem.Put(0x54a970 + 0x58, 1u);
	EXPECT_EQ(mem.Read(GAME)[Points + HITMAN_RATING], 0x11);

	// Authoritative contract target counts from m_stats (e.g. Death of a Showman = 1 main target, ignoring tutorial icons).
	mem.Put<s32>(0x54a970 + 0xc0, 1); // lMainTargetNumber = 1
	mem.Put<s32>(0x54a970 + 0x6c, 0); // lTargetsKilled = 0
	const Frame m00_alive = mem.Read(GAME);
	EXPECT_EQ(m00_alive[Points + HITMAN_TARGETS_TOTAL], 1);
	EXPECT_EQ(m00_alive[Points + HITMAN_TARGETS_ALIVE], 1);

	mem.Put<s32>(0x54a970 + 0x6c, 1); // lTargetsKilled = 1
	const Frame m00_clear = mem.Read(GAME);
	EXPECT_EQ(m00_clear[Points + HITMAN_TARGETS_TOTAL], 1);
	EXPECT_EQ(m00_clear[Points + HITMAN_TARGETS_ALIVE], 0);

	// ZWeaponDisplay::m_pCurrentTextFront -> ZCHAROBJ::m_szTextPtr -> ZRTStringObject (+0x0c inline ASCII).
	constexpr u32 CHAR_OBJ = 0x195000;
	constexpr u32 RT_STR = 0x195200;
	mem.Put(RT_STR + 0, 0x00010058u); // header byte 0x58 ('X') must be skipped
	PutString(mem, RT_STR + 0x0c, "FIBER WIRE");
	mem.Put(WD + 0x30, CHAR_OBJ);
	mem.Put(CHAR_OBJ + 0x8c, RT_STR);
	EXPECT_EQ(UnpackWeaponName(mem.Read(GAME)), "FIBER WIRE");
}

TEST(HitmanBloodMoney, RasterizesFloorplanFromSMapGroupMeshes)
{
	GuestMemory mem = VintageYear();
	mem.Put(RENDER_DLL + 0x20, 1u);

	// Add a 1-entry m_rtGroups REFTAB on MAP (+0x1b0) pointing to a ZGROUP (slot 6) with 1 child quad mesh (slot 7).
	constexpr u32 GRP_BLK = 0x190000;
	constexpr u32 MAP_ZGRP = 0x191000;
	constexpr u32 MAP_PRIM = 0x192000;
	constexpr u32 MAP_CHUNKS = 0x192100;
	constexpr u32 MAP_LEN = 0x192200;
	constexpr u32 MAP_VTX = 0x192300;

	mem.Put(MAP + 0x1b0 + 0x04, GRP_BLK);
	mem.Put(MAP + 0x1b0 + 0x0c, 16u);
	mem.Put(MAP + 0x1b0 + 0x14, 1u);
	mem.Put(MAP + 0x1b0 + 0x18, 4u); // 16-byte SMapGroup
	mem.Put(GRP_BLK + 0x10 + 0, 7u); // rWorldGroup (unused fallback)
	mem.Put(GRP_BLK + 0x10 + 4, 7u); // rMapGroup -> pool slot 6 (ref = 7)

	const u32 root_bg = GEOM_BASE + 6 * GEOM_STRIDE;
	const u32 child_bg = GEOM_BASE + 7 * GEOM_STRIDE;
	mem.Put<s16>(GEOM_GEN + 6 * 2, 0);
	PutIdentityTransform(mem, root_bg, 0.0f, 0.0f, 0.0f);
	mem.Put(root_bg + 0x60, MAP_ZGRP);
	mem.Put(MAP_ZGRP + 0x00, 0x553440u); // VPTR_ZGROUP
	mem.Put(MAP_ZGRP + 0x3c, child_bg);

	PutIdentityTransform(mem, child_bg, 0.0f, 0.0f, 0.0f);
	mem.Put(child_bg + 0x68, 20u); // m_lPrim = 20
	mem.Put(0x4a70c0 + 20 * 4, MAP_PRIM);

	// SPrimStripsPS2 with 1 chunk, 1 strip of 4 vertices (10m x 10m room floor slab).
	mem.Put(MAP_PRIM + 0x14, 0x80404040u); // grey diffuse
	mem.Put(MAP_PRIM + 0x20, 0x80000000u | MAP_VTX);
	mem.Put(MAP_PRIM + 0x3c, 0x80000000u | MAP_CHUNKS);
	mem.Put<u8>(MAP_PRIM + 0x43, 1);

	mem.Put<u8>(MAP_CHUNKS + 0, 4); // 4 qwords = 64 bytes
	mem.Put<u8>(MAP_CHUNKS + 2, 1); // 1 strip
	mem.Put<u8>(MAP_CHUNKS + 3, 4); // 4 elems
	mem.Put(MAP_CHUNKS + 4, 0x80000000u | MAP_LEN);
	mem.Put<float>(MAP_CHUNKS + 8, 10.0f); // vScale = 10 cm
	mem.Put<u8>(MAP_LEN + 0, 4);

	// STROW = (0, 0, 0), STMOD=2, UNPACK V4_16 (0x6d) with 4 delta vertices forming a 1000cm x 1000cm quad.
	mem.Put<s32>(MAP_VTX + 0, 0);
	mem.Put<s32>(MAP_VTX + 4, 0);
	mem.Put<s32>(MAP_VTX + 8, 0);
	mem.Put(MAP_VTX + 24, 0x05000002u);
	mem.Put(MAP_VTX + 28, 0x6d048037u);
	// v0=(0,0,0), v1=(100,0,0), v2=(0,0,100), v3=(100,0,100) via deltas
	mem.Put<s16>(MAP_VTX + 32, 0); mem.Put<s16>(MAP_VTX + 34, 0); mem.Put<s16>(MAP_VTX + 36, 0);
	mem.Put<s16>(MAP_VTX + 40, 100); mem.Put<s16>(MAP_VTX + 42, 0); mem.Put<s16>(MAP_VTX + 44, 0);
	mem.Put<s16>(MAP_VTX + 48, -100); mem.Put<s16>(MAP_VTX + 50, 0); mem.Put<s16>(MAP_VTX + 52, 100);
	mem.Put<s16>(MAP_VTX + 56, 100); mem.Put<s16>(MAP_VTX + 58, 0); mem.Put<s16>(MAP_VTX + 60, 0);

	auto shots = TexturesInMemory(GAME, AllParts(GAME));
	CaptureMain(shots, mem.Bytes());
	bool got_map = false, got_bounds = false;
	int opaque = 0;
	PublishTextures(shots, [&](const char* name, int w, int h, int, const std::vector<u32>& pixels) {
		if (std::string_view(name) == "map")
		{
			got_map = (w == 768 && h == 768);
			for (u32 px : pixels)
				if (px != 0)
					opaque++;
		}
		else if (std::string_view(name) == "mapbounds")
		{
			got_bounds = (w == 8 && h == 1);
		}
		return true;
	});
	EXPECT_TRUE(got_map);
	EXPECT_TRUE(got_bounds);
	EXPECT_GT(opaque, 100000);
}

static void CheckRatingsArchive(bool deflated)
{
	// Build a minimal synthetic M01_news.LOC containing a 49-entry Rating section.
	std::vector<u8> loc;
	const auto push_str = [&](const std::string& s) { loc.insert(loc.end(), s.begin(), s.end()); loc.push_back(0); };
	const auto push_u32 = [&](std::vector<u8>& v, u32 x) {
		v.push_back(x & 0xff);
		v.push_back((x >> 8) & 0xff);
		v.push_back((x >> 16) & 0xff);
		v.push_back((x >> 24) & 0xff);
	};
	const auto push_u16 = [&](std::vector<u8>& v, u16 x) {
		v.push_back(x & 0xff);
		v.push_back((x >> 8) & 0xff);
	};

	std::vector<u8> entries;
	std::vector<u32> offsets;
	for (int v = 0; v < 7; v++)
	{
		for (int n = 0; n < 7; n++)
		{
			if (v != 0 || n != 0)
				offsets.push_back(static_cast<u32>(entries.size()));
			std::string key = std::to_string(v) + "x" + std::to_string(n);
			entries.insert(entries.end(), key.begin(), key.end());
			entries.push_back(0);
			entries.push_back(0x09);
			std::string val = (v == 0 && n == 0) ? "Silent Assassin" : ((v == 0 && n == 1) ? "Professional" : ("Rank " + key));
			entries.insert(entries.end(), val.begin(), val.end());
			for (int z = 0; z < 5; z++)
				entries.push_back(0);
		}
	}
	push_str("Header");
	push_str("Rating");
	loc.push_back(0x10);
	loc.push_back(49);
	for (u32 off : offsets)
		push_u32(loc, off);
	loc.insert(loc.end(), entries.begin(), entries.end());

	// For method 8, wrap the text in one final uncompressed DEFLATE block.
	std::vector<u8> payload;
	if (deflated)
	{
		payload.push_back(1);
		push_u16(payload, static_cast<u16>(loc.size()));
		push_u16(payload, static_cast<u16>(~loc.size()));
	}
	payload.insert(payload.end(), loc.begin(), loc.end());
	std::vector<u8> zip;
	const std::string entry_name = "Scenes/M01/M01_news.LOC";
	// Local file header
	push_u32(zip, 0x04034b50u);
	push_u16(zip, 20);
	push_u16(zip, 0);
	push_u16(zip, deflated ? 8 : 0);
	push_u16(zip, 0);
	push_u16(zip, 0);
	push_u32(zip, 0);
	push_u32(zip, static_cast<u32>(payload.size()));
	push_u32(zip, static_cast<u32>(loc.size()));
	push_u16(zip, static_cast<u16>(entry_name.size()));
	push_u16(zip, 0);
	zip.insert(zip.end(), entry_name.begin(), entry_name.end());
	const size_t data_at = zip.size();
	zip.insert(zip.end(), payload.begin(), payload.end());
	const u32 cd_off = static_cast<u32>(zip.size());
	// Central directory header
	push_u32(zip, 0x02014b50u);
	push_u16(zip, 20);
	push_u16(zip, 20);
	push_u16(zip, 0);
	push_u16(zip, deflated ? 8 : 0);
	push_u16(zip, 0);
	push_u16(zip, 0);
	push_u32(zip, 0);
	push_u32(zip, static_cast<u32>(payload.size()));
	push_u32(zip, static_cast<u32>(loc.size()));
	push_u16(zip, static_cast<u16>(entry_name.size()));
	push_u16(zip, 0);
	push_u16(zip, 0);
	push_u16(zip, 0);
	push_u16(zip, 0);
	push_u32(zip, 0);
	push_u32(zip, 0); // local header offset
	zip.insert(zip.end(), entry_name.begin(), entry_name.end());
	const u32 cd_size = static_cast<u32>(zip.size()) - cd_off;
	// End of central directory
	push_u32(zip, 0x06054b50u);
	push_u16(zip, 0);
	push_u16(zip, 0);
	push_u16(zip, 1);
	push_u16(zip, 1);
	push_u32(zip, cd_size);
	push_u32(zip, cd_off);
	push_u16(zip, 0);

	// Minimal ISO 9660 disc image: PVD@16, root@17, SCENES@18, M01@19, M01_NEWS.ZIP@20.
	constexpr u32 SEC = 2048;
	const u32 zip_sectors = (static_cast<u32>(zip.size()) + SEC - 1) / SEC;
	std::vector<u8> disc((20u + zip_sectors) * SEC, 0);
	auto put_u32le = [&](u32 off, u32 val) { std::memcpy(&disc[off], &val, 4); };
	auto put_dir_entry = [&](u32 sec, u32 off, const char* name, u32 target_sec, u32 size, u8 flags) {
		const u8 nlen = static_cast<u8>(std::strlen(name));
		const u8 rec_len = static_cast<u8>((33 + nlen + 1) & ~1);
		u8* p = &disc[sec * SEC + off];
		p[0] = rec_len;
		std::memcpy(p + 2, &target_sec, 4);
		std::memcpy(p + 10, &size, 4);
		p[25] = flags;
		p[32] = nlen;
		std::memcpy(p + 33, name, nlen);
	};

	std::memcpy(&disc[16 * SEC + 1], "CD001", 5);
	put_u32le(16 * SEC + 156 + 2, 17);
	put_u32le(16 * SEC + 156 + 10, SEC);
	put_dir_entry(17, 0, "SCENES", 18, SEC, 2);
	put_dir_entry(18, 0, "M01", 19, SEC, 2);
	put_dir_entry(19, 0, "M01_NEWS.ZIP;1", 20, static_cast<u32>(zip.size()), 0);
	std::memcpy(&disc[20 * SEC], zip.data(), zip.size());

	const SectorReader reader = [&](u32 sector, std::span<u8> dest) -> bool {
		const size_t start = static_cast<size_t>(sector) * SEC;
		if (start > disc.size() || dest.size() > disc.size() - start)
			return false;
		std::memcpy(dest.data(), disc.data() + start, dest.size());
		return true;
	};

	bool got_ratings = false;
	std::string first_rating;
	ASSERT_TRUE(PublishDisc(GAME, reader, [&](const char* name, int w, int h, int, const std::vector<u32>& pixels) {
		if (std::string_view(name) == "ratings")
		{
			got_ratings = (w == 24 && h == 49 && pixels.size() == 24u * 49u);
			for (int k = 0; k < 12; k++)
			{
				const u32 bits = ((pixels[k * 2] & 0xffffu) << 16) | (pixels[k * 2 + 1] & 0xffffu);
				float fval = 0.0f;
				std::memcpy(&fval, &bits, 4);
				const int pair = static_cast<int>(std::lround(fval));
				const char c0 = static_cast<char>(pair & 0xff);
				const char c1 = static_cast<char>((pair >> 8) & 0xff);
				if (!c0)
					break;
				first_rating.push_back(c0);
				if (!c1)
					break;
				first_rating.push_back(c1);
			}
		}
		return true;
	}, 0, LASTING_PART));
	EXPECT_TRUE(got_ratings);
	EXPECT_EQ(first_rating, "SILENT ASSASSIN");

	const Publish accept = [](const char*, int, int, int, const std::vector<u32>&) { return true; };
	put_u32le(20 * SEC + cd_off + 24, static_cast<u32>(loc.size() + 1));
	EXPECT_FALSE(PublishDisc(GAME, reader, accept, 0, LASTING_PART));
	if (deflated)
	{
		put_u32le(20 * SEC + cd_off + 24, static_cast<u32>(loc.size()));
		disc[20 * SEC + data_at] = 0; // All bytes arrived, but no final block.
		EXPECT_FALSE(PublishDisc(GAME, reader, accept, 0, LASTING_PART));
	}
}

TEST(HitmanBloodMoney, ExtractsRatingNamesFromM01NewsLocOnDisc)
{
	CheckRatingsArchive(false);
	CheckRatingsArchive(true);
}
