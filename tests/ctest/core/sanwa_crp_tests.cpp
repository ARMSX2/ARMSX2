// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Replays Hi-Touch's transcripts (sanwa_crp/*.jsonl, copied from Hi-Touch's
// internal/proto/testdata) against the native core: every tx byte and every side effect
// must match, in order, and nothing may be left unasserted.

#include "DEV9/ACSanwaCrp.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

using namespace ACSanwaCrp;

namespace
{
	struct Event
	{
		std::string kind;
		std::vector<u8> data;
		Tracks tracks;
	};

	struct FakeFx final : Effects
	{
		Tracks card;
		std::vector<Event> events;

		bool ReadCard(Tracks& t) override
		{
			t = card;
			return true;
		}
		void WriteCard(const Tracks& t) override { events.push_back({"write", {}, t}); }
		void QueuePrintImage(std::span<const u8> d) override { events.push_back({"image", {d.begin(), d.end()}, {}}); }
		void QueuePrintLine(std::span<const u8> d) override { events.push_back({"line", {d.begin(), d.end()}, {}}); }
		void RegisterFont(std::span<const u8> d) override { events.push_back({"font", {d.begin(), d.end()}, {}}); }
		void Erase(u8 b, u8 e) override { events.push_back({"erase", {b, e}, {}}); }
		std::time_t Now() override { return 1783600496; } // fixed clock
	};

	// The transcripts are flat one-line JSON objects: just pull a field out by name.
	std::string Field(const std::string& line, const char* key)
	{
		const std::string k = std::string("\"") + key + "\":";
		size_t p = line.find(k);
		if (p == std::string::npos)
			return {};
		p += k.size();
		if (line[p] == '"')
			return line.substr(p + 1, line.find('"', p + 1) - p - 1);
		if (line[p] == '[')
			return line.substr(p + 1, line.find(']', p) - p - 1);
		const size_t e = line.find_first_of(",}", p);
		return line.substr(p, e - p);
	}

	std::vector<u8> Hex(const std::string& s)
	{
		std::vector<u8> out;
		for (size_t i = 0; i < s.size();)
		{
			if (s[i] == ' ')
			{
				i++;
				continue;
			}
			out.push_back(static_cast<u8>(std::stoul(s.substr(i, 2), nullptr, 16)));
			i += 2;
		}
		return out;
	}

	Tracks FromFill(const std::string& fill)
	{
		Tracks t;
		for (size_t i = 0; i < fill.size() && i < NUM_TRACKS; i++)
			if (fill[i] != '-')
				t[i].assign(TRACK_SIZE, static_cast<u8>(fill[i]));
		return t;
	}

	void Replay(const std::filesystem::path& path)
	{
		SCOPED_TRACE(path.filename().string());
		std::ifstream f(path);
		ASSERT_TRUE(f.good());

		FakeFx fx;
		std::unique_ptr<Core> core;
		auto make = [&](const std::string& mech) {
			Mech m = Mech::C1231LR;
			if (mech == "C1231BR")
				m = Mech::C1231BR;
			core = std::make_unique<Core>(m, fx);
		};
		std::vector<u8> rx, pending;
		size_t next_effect = 0;
		std::string line;
		int n = 0;
		while (std::getline(f, line))
		{
			n++;
			if (line.empty() || line[0] == '#')
				continue;
			SCOPED_TRACE("line " + std::to_string(n) + " " + Field(line, "note"));
			if (line.find("\"meta\"") != std::string::npos)
			{
				const std::string mech = Field(line, "mech");
				make(mech.empty() ? "C1231LR" : mech);
				continue;
			}
			if (!core)
				make("C1231LR");

			if (const std::string ev = Field(line, "event"); !ev.empty())
			{
				if (ev == "card")
					fx.card = FromFill(Field(line, "fill"));
				else if (ev == "insert")
					core->SetInserted(true);
				else if (ev == "dispenser-empty")
					core->SetDispenserEmpty(true);
				else if (ev == "dispenser-full")
					core->SetDispenserEmpty(false);
				else
					FAIL() << "unknown event " << ev;
			}
			else if (const std::string eff = Field(line, "effect"); !eff.empty())
			{
				ASSERT_LT(next_effect, fx.events.size()) << "want " << eff << " effect, the core produced none";
				const Event& got = fx.events[next_effect++];
				ASSERT_EQ(got.kind, eff);
				if (eff == "erase")
				{
					EXPECT_EQ(got.data[0], std::stoi(Field(line, "begin")));
					EXPECT_EQ(got.data[1], std::stoi(Field(line, "end")));
				}
				else if (eff == "write")
				{
					Tracks want = FromFill(Field(line, "tracks"));
					if (const std::string hex = Field(line, "hex"); !hex.empty())
					{
						const std::vector<u8> raw = Hex(hex);
						want = {};
						for (size_t i = 0; i < raw.size() / TRACK_SIZE && i < NUM_TRACKS; i++)
							want[i].assign(raw.begin() + i * TRACK_SIZE, raw.begin() + (i + 1) * TRACK_SIZE);
					}
					for (size_t i = 0; i < NUM_TRACKS; i++)
						EXPECT_EQ(got.tracks[i], want[i]) << "track " << i + 1;
				}
				else
					EXPECT_EQ(got.data, Hex(Field(line, "hex")));
			}
			else if (Field(line, "dir") == "rx")
			{
				const std::vector<u8> b = Hex(Field(line, "hex"));
				rx.insert(rx.end(), b.begin(), b.end());
				core->Feed(rx, pending);
			}
			else if (Field(line, "dir") == "tx")
			{
				const std::vector<u8> want = Hex(Field(line, "hex"));
				ASSERT_GE(pending.size(), want.size());
				std::vector<bool> skip(want.size());
				const std::string sk = Field(line, "skip");
				for (size_t p = 0; p < sk.size();)
				{
					size_t e = sk.find(',', p);
					skip[std::stoul(sk.substr(p, e - p))] = true;
					p = (e == std::string::npos) ? sk.size() : e + 1;
				}
				for (size_t i = 0; i < want.size(); i++)
					if (!skip[i])
						EXPECT_EQ(pending[i], want[i]) << "byte " << i;
				pending.erase(pending.begin(), pending.begin() + want.size());
			}
			else
				FAIL() << "unrecognised line";
		}
		EXPECT_TRUE(pending.empty()) << pending.size() << " unasserted tx bytes";
		EXPECT_TRUE(rx.empty()) << rx.size() << " unconsumed rx bytes";
		EXPECT_EQ(next_effect, fx.events.size()) << "unasserted side effects";
	}
} // namespace

// A finished eject must not take the next card with it: Dragon Chronicle's PRINT TEST right
// after its CARD DISPENSER TEST got "CARD R/W PRINTER ERROR" when the first command after the
// eject threw out the card that had been put in since.
TEST(SanwaCrp, NextCardSurvivesFinishedEject)
{
	FakeFx fx;
	fx.card[0].assign(69, 0x41);
	Core core(Mech::C1231LR, fx);
	std::vector<u8> rx, tx;
	const auto send = [&](std::vector<u8> payload) {
		payload.insert(payload.begin() + 1, {0x30, 0x30, 0x30}); // the host's status bytes
		const u8 count = static_cast<u8>(payload.size() + 2);
		u8 sum = count ^ 0x03;
		for (u8 b : payload)
			sum ^= b;
		rx.push_back(0x02);
		rx.push_back(count);
		rx.insert(rx.end(), payload.begin(), payload.end());
		rx.push_back(0x03);
		rx.push_back(sum);
		core.Feed(rx, tx);
	};
	const auto enq = [&](int n) {
		for (int i = 0; i < n; i++)
		{
			rx.push_back(0x05);
			core.Feed(rx, tx);
		}
	};

	core.SetInserted(true);
	send({0x20});
	enq(2);
	ASSERT_TRUE(core.HasCardInMech());
	send({0x80}); // eject, and the player takes the card
	enq(10);
	ASSERT_FALSE(core.HasCardInMech());
	const size_t writes = std::count_if(fx.events.begin(), fx.events.end(), [](const Event& e) { return e.kind == "write"; });

	core.SetInserted(true); // the next card goes in
	enq(2);
	ASSERT_TRUE(core.HasCardInMech());
	send({0x7D, 0x00, 0x01}); // erase
	enq(5);
	EXPECT_TRUE(core.HasCardInMech());
	EXPECT_EQ(std::count_if(fx.events.begin(), fx.events.end(), [](const Event& e) { return e.kind == "write"; }), writes);
	EXPECT_TRUE(std::any_of(fx.events.begin(), fx.events.end(), [](const Event& e) { return e.kind == "erase"; }));
}

TEST(SanwaCrp, GoldenTranscripts)
{
#ifdef CORE_TEST_DATA_DIR
	const std::filesystem::path dir = std::filesystem::path(CORE_TEST_DATA_DIR) / "sanwa_crp";
#else
	const std::filesystem::path dir = std::filesystem::path(__FILE__).parent_path() / "sanwa_crp";
#endif
	ASSERT_TRUE(std::filesystem::is_directory(dir)) << "missing test data: " << dir.string();
	int count = 0;
	for (const auto& e : std::filesystem::directory_iterator(dir))
	{
		if (e.path().extension() != ".jsonl")
			continue;
		Replay(e.path());
		count++;
	}
	EXPECT_EQ(count, 11);
}
