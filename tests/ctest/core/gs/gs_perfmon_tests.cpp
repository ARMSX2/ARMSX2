// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The GS counters (GSPerfMon): what a reader sees of them across the 32-frame averaging window, the
// names they are written under, and the statistics files of the draw dump.

#include "gs_hw_draw_harness.h"

#include "GS/GSPerfMon.h"
#include "GS/GSUtil.h"
#include "GS/Renderers/HW/GSBurstMemo.h"
#include "GS/Renderers/SW/GSVertexSW.h"

#include "common/FileSystem.h"
#include "common/Path.h"

#include <map>
#include <set>
#include <string>

using namespace GSHWDrawHarness;

namespace
{
	double DrawsBetween(GSPerfMon after, const GSPerfMon& before)
	{
		return (after - before).GetCounter(GSPerfMon::Draw);
	}
} // namespace

// A present hook or a dump reads the counters once a frame and subtracts what it read the frame
// before. The averages may be taken anywhere between the two readings.
TEST(GSPerfMon, TwoReadingsAroundAnUpdateDifferByWhatWasCounted)
{
	GSPerfMon pm;
	pm.Put(GSPerfMon::Draw, 10);
	const GSPerfMon first = pm;

	// The update falls between the frame's draws and the reading.
	pm.Put(GSPerfMon::Draw, 3);
	pm.EndFrame(false);
	pm.Update();
	const GSPerfMon second = pm;
	EXPECT_EQ(DrawsBetween(second, first), 3.0);

	// The update came before the frame's draws.
	pm.Put(GSPerfMon::Draw, 4);
	EXPECT_EQ(DrawsBetween(pm, second), 4.0);
}

TEST(GSPerfMon, TheAveragesCoverTheDrawnFramesSinceTheLastUpdate)
{
	GSPerfMon pm;
	for (int i = 0; i < 4; i++)
	{
		pm.Put(GSPerfMon::Draw, 10);
		pm.EndFrame(false);
	}
	pm.Update();
	EXPECT_EQ(pm.Get(GSPerfMon::Draw), 10.0);

	// Two frames, one of them idle.
	pm.Put(GSPerfMon::Draw, 6);
	pm.EndFrame(false);
	pm.EndFrame(true);
	pm.Update();
	EXPECT_EQ(pm.Get(GSPerfMon::Draw), 6.0);

	// Only idle frames: the last averages stay, and what was counted belongs to no later window.
	pm.Put(GSPerfMon::Draw, 100);
	pm.EndFrame(true);
	pm.Update();
	EXPECT_EQ(pm.Get(GSPerfMon::Draw), 6.0);
	pm.Put(GSPerfMon::Draw, 8);
	pm.EndFrame(false);
	pm.Update();
	EXPECT_EQ(pm.Get(GSPerfMon::Draw), 8.0);
}

TEST(GSPerfMon, EveryCounterHasANameOfItsOwn)
{
	for (const bool hw : {false, true})
	{
		SCOPED_TRACE(hw ? "hardware" : "software");
		std::set<std::string> names;
		const int count = hw ? GSPerfMon::CounterLastHW : GSPerfMon::CounterLastSW;
		for (int i = 0; i < count; i++)
		{
			const char* const name = GSUtil::GetPerfMonCounterName(static_cast<GSPerfMon::counter_t>(i), hw);
			ASSERT_NE(name, nullptr) << "counter " << i;
			EXPECT_STRNE(name, "") << "counter " << i;
			EXPECT_TRUE(names.insert(name).second) << "counter " << i << " is a second " << name;
		}
	}
	EXPECT_STREQ(GSUtil::GetPerfMonCounterName(GSPerfMon::SwPaletteBlockCopies, true), "SwPaletteBlockCopies");
}

namespace
{
	class GSStatsFiles : public Fixture
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			m_dir = Path::Combine(::testing::TempDir(), "gs_stats_files");
			FileSystem::RecursiveDeleteDirectory(m_dir.c_str());
			ASSERT_TRUE(FileSystem::CreateDirectoryPath(m_dir.c_str(), true));

			GSConfig.HWDumpDirectory = m_dir;
			GSConfig.SWDumpDirectory = m_dir;
			GSConfig.DumpGSData = true;
			g_perfmon.Reset();
		}

		void TearDown() override
		{
			Fixture::TearDown();
			g_perfmon.Reset();
			FileSystem::RecursiveDeleteDirectory(m_dir.c_str());
		}

		void Sprites(int count)
		{
			for (int i = 0; i < count; i++)
			{
				Packet p;
				Environment(p, 0, PSMCT32);
				p.Vertex(0, 0, 0, 0, 0);
				p.Vertex(64 << 4, 64 << 4, 0, 0, 0);
				GIFRegPRIM prim = {};
				prim.PRIM = GS_SPRITE;
				p.Send(*m_gs, prim);
			}
		}

		// A sprite copied from a texture into a frame one page wide, which the copy road draws. The burst it makes ends
		// at the next draw that reaches the GPU.
		void Copy()
		{
			Packet p;
			Environment(p, 0x40, PSMCT32);
			GIFReg r = {};
			r.FRAME.FBP = 0x40;
			r.FRAME.FBW = 1;
			r.FRAME.PSM = PSMCT32;
			p.Reg(GIF_A_D_REG_FRAME_1, r);
			Texture(p, 0x1000, PSMCT32);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(8 << 4, 8 << 4, 0, 8 << 4, 8 << 4);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = 1;
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		// A frame of `draws` sprites, up to and including what showing its field does to the counters.
		void Frame(int draws)
		{
			Sprites(draws);
			m_gs->SubmitVsync(0, false, std::nullopt);
			g_perfmon.EndFrame(false);
			if ((g_perfmon.GetFrame() & 0x1f) == 0)
				g_perfmon.Update();
		}

		// The Draw line of every file whose name ends in `suffix`, in the order of the names, which
		// start with the zero-padded draw number.
		std::vector<std::string> DrawLines(const char* suffix)
		{
			FileSystem::FindResultsArray files;
			FileSystem::FindFiles(m_dir.c_str(), (std::string("*") + suffix).c_str(), FILESYSTEM_FIND_FILES, &files);
			std::map<std::string, std::string> lines;
			for (const FILESYSTEM_FIND_DATA& file : files)
			{
				const std::string text = FileSystem::ReadFileToString(file.FileName.c_str()).value_or("");
				const size_t pos = text.find("\nDraw: ");
				lines[file.FileName] = (pos == std::string::npos) ? text : text.substr(pos + 1, text.find('\n', pos + 1) - pos - 1);
			}
			std::vector<std::string> ret;
			for (const auto& [name, line] : lines)
				ret.push_back(line);
			return ret;
		}

		std::string m_dir;
	};
} // namespace

TEST_F(GSStatsFiles, AFramesFileCountsThatFrame)
{
	// From frame 30, over the update after frame 31.
	GSConfig.SaveFrameStats = true;
	GSConfig.SaveFrameStart = 30;
	BringUp();
	for (int i = 0; i < 30; i++)
		Frame(1);
	for (const int draws : {2, 3, 4, 5})
		Frame(draws);

	EXPECT_EQ(DrawLines("_frame_stats.txt"), (std::vector<std::string>{"Draw: 2", "Draw: 3", "Draw: 4", "Draw: 5"}));
}

TEST_F(GSStatsFiles, ADrawsFileCountsThatDraw)
{
	GSConfig.SaveDrawStats = true;
	GSConfig.SaveFrameStart = 30;
	BringUp();
	for (int i = 0; i < 34; i++)
		Frame(2);

	EXPECT_EQ(DrawLines("_draw_stats.txt"), std::vector<std::string>(8, "Draw: 1"));
}

// Switched on in a running game, as the debug settings page does.
TEST_F(GSStatsFiles, TheFirstDrawAfterDrawStatisticsAreSwitchedOnCountsAlone)
{
	BringUp();
	Frame(5);

	const Pcsx2Config::GSOptions old_config = GSConfig;
	GSConfig.SaveDrawStats = true;
	m_gs->UpdateSettings(old_config);
	Frame(2);

	EXPECT_EQ(DrawLines("_draw_stats.txt"), std::vector<std::string>(2, "Draw: 1"));
}

// Dumping switched on after the draw statistics were. The burst memo stands in for a repeated copy only while nothing
// is dumped, and such a draw does not take the counts the next draw's file starts from.
TEST_F(GSStatsFiles, TheFirstDrawAfterDumpingIsSwitchedOnCountsAlone)
{
	GSConfig.UpscaleMultiplier = 1.0f;
	GSConfig.UserHacks_CPUSpriteRenderBW = 2;
	GSConfig.UserHacks_CPUSpriteRenderLevel = 2;
	GSConfig.DumpGSData = false;
	GSConfig.SaveDrawStats = true;
	GSVertexSW::InitStatic();
	BringUp();
	GSBurstMemo::ResetStats();
	for (int i = 0; i < 3; i++)
	{
		Sprites(1);
		Copy();
	}
	ASSERT_GT(GSBurstMemo::GlobalStats().hit_draws, 0u);

	const Pcsx2Config::GSOptions old_config = GSConfig;
	GSConfig.DumpGSData = true;
	m_gs->UpdateSettings(old_config);
	Frame(2);

	EXPECT_EQ(DrawLines("_draw_stats.txt"), std::vector<std::string>(2, "Draw: 1"));
}
