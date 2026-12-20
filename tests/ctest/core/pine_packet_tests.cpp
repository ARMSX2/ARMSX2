// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PinePacket.h"
#include "GS/GSState.h"

#include <gtest/gtest.h>
#include <rapidjson/document.h>
#include <array>
#include <cstring>
#include <string_view>

namespace
{
	namespace Packet = PinePacket;

	class PacketGS final : public GSState
	{
		GSPrivRegSet regs{};

	public:
		explicit PacketGS(u32 prim)
		{
			m_regs = &regs;
			auto& ctx = m_env.CTXT[0];
			ctx.FRAME.FBW = 8;
			ctx.FRAME.PSM = PSMCT32;
			ctx.ZBUF.PSM = PSMZ32;
			ctx.ZBUF.ZMSK = 1;
			ctx.SCISSOR.SCAX1 = ctx.SCISSOR.SCAY1 = 511;
			ctx.UpdateScissor();
			m_env.PRIM.PRIM = prim;
			UpdateContext();
			ResetHandlers();
			UpdateVertexKick();
		}

		void Draw() override {}
		void FinishDraw() { Flush(GSFlushReason::CONTEXTCHANGE); }
	};

	class PinePacketTest : public ::testing::Test
	{
	protected:
		alignas(16) std::array<u8, 256> memory{}, path1{}, path2{}, path3{}, fifo{}, vu{};
		std::array<u8, 16384> micro{};
		Packet::Internal::Layout layout{};

		void SetUp() override
		{
			layout.paths = {path1, path2, path3, fifo};
			layout.ram = memory;
			layout.vu = vu;
			layout.micro = micro;
		}

		void TearDown() override { Packet::Cancel(); }

		bool Begin(u32 first = 0, u32 count = 1, Packet::Limits limits = {4096, 65536, 256})
		{
			return Packet::Internal::Begin(layout, first, count, limits);
		}

		bool BeginSources(u32 first = 0)
		{
			Packet::Limits limits{4096, 65536, 256};
			limits.sources = true;
			return Begin(first, 1, limits);
		}

		void Feed(PacketGS& gs, u32 offset, u32 bytes)
		{
			std::memcpy(path3.data(), memory.data() + offset, bytes);
			Packet::Copy(2, 0, memory.data() + offset, bytes);
			gs.Transfer<3>(path3.data(), bytes / 16);
		}

		static std::vector<rapidjson::Document> Decode(const Packet::Result& result)
		{
			std::vector<rapidjson::Document> rows;
			std::string_view rest(reinterpret_cast<const char*>(result.events.data()), result.events.size());
			while (!rest.empty())
			{
				const size_t n = rest.find('\n');
				if (n == rest.npos)
				{
					ADD_FAILURE() << "unterminated event";
					break;
				}
				auto& row = rows.emplace_back();
				row.Parse(rest.data(), n);
				if (row.HasParseError() || !row.IsObject())
				{
					ADD_FAILURE() << "invalid JSON";
					break;
				}
				EXPECT_EQ(row["id"].GetUint(), rows.size());
				for (auto& parent : row["parents"].GetArray())
				{
					EXPECT_GT(parent.GetUint(), 0u);
					EXPECT_LT(parent.GetUint(), rows.size());
				}
				rest.remove_prefix(n + 1);
			}
			EXPECT_EQ(rows.size(), result.retained);
			return rows;
		}

		// Empty expectations denote a draw with at least one inherited vertex.
		void CheckSources(const std::vector<std::vector<u32>>& expected)
		{
			Packet::Field();
			const auto result = Packet::End();
			ASSERT_TRUE(result.complete);
			u32 candidates = 0;
			std::vector<std::vector<u32>> actual;
			for (const auto& row : Decode(result))
			{
				if (row["kind"] == "draw")
				{
					ASSERT_LT(actual.size(), expected.size());
					const bool inherited = expected[actual.size()].empty();
					EXPECT_STREQ(row["ancestry"].GetString(), inherited ? "candidates" : "submitted");
					candidates += inherited;
					actual.emplace_back();
				}
				else if (row["kind"] == "indices")
				{
					ASSERT_FALSE(actual.empty());
					const bool inherited = expected[actual.size() - 1].empty();
					for (const auto& v : row["vertices"].GetArray())
					{
						ASSERT_EQ(v.Size(), inherited ? 4u : 5u);
						if (!inherited)
							actual.back().push_back(v[4].GetUint());
					}
				}
			}
			EXPECT_EQ(result.ambiguous, candidates);
			EXPECT_EQ(actual, expected);
		}
	};

	TEST_F(PinePacketTest, SubmittedSourcesRejectSkippedFields)
	{
		EXPECT_FALSE(BeginSources(1));
	}

	TEST_F(PinePacketTest, SubmittedPackedSuppressesDuplicateAndResumes)
	{
		auto gs = std::make_unique<PacketGS>(GS_POINTLIST);
		ASSERT_TRUE(BeginSources());
		memory[0] = 3;
		memory[7] = 0x20;
		memory[8] = 0x51; // RGBAQ, XYZ2
		for (u32 offset : {32u, 64u, 96u})
			memory[offset] = memory[offset + 4] = 64;
		memory[32 + 13] = 0x80; // ADC suppresses only this point.
		Feed(*gs, 0, 32);
		ASSERT_TRUE(Packet::Sources());
		Feed(*gs, 32, 16); // End exactly on a loop boundary, with more loops pending.
		Feed(*gs, 48, 64);
		gs->FinishDraw();
		CheckSources({{64, 96}});
	}

	TEST_F(PinePacketTest, SubmittedRegisterListAndAddressDataUseActualPayloads)
	{
		auto gs = std::make_unique<PacketGS>(GS_POINTLIST);
		ASSERT_TRUE(BeginSources());
		memory[0] = 3;
		memory[7] = 0x14;
		memory[8] = GIF_REG_XYZF2;
		memory[48] = 1;
		memory[55] = 0x10;
		memory[56] = GIF_REG_A_D;
		memory[72] = GIF_A_D_REG_XYZ2;
		for (u32 offset : {16u, 24u, 32u, 64u})
			memory[offset] = memory[offset + 2] = 64;
		Feed(*gs, 0, 80);
		gs->FinishDraw();
		CheckSources({{16, 24, 32, 64}});
	}

	TEST_F(PinePacketTest, SubmittedStripCompactsAndCarriesAcrossDraws)
	{
		auto gs = std::make_unique<PacketGS>(GS_TRIANGLESTRIP);
		ASSERT_TRUE(BeginSources());
		memory[0] = 4;
		memory[7] = 0x10;
		memory[8] = GIF_REG_XYZ2;
		memory[16] = memory[32] = memory[48 + 4] = memory[64] = memory[64 + 4] = 128;
		memory[48 + 13] = 0x80;
		Feed(*gs, 0, 80);
		gs->FinishDraw();
		memory[0] = 1;
		memory[16] = 192;
		Feed(*gs, 0, 32);
		gs->FinishDraw();
		CheckSources({{32, 48, 64}, {48, 64, 96}});
	}

	TEST_F(PinePacketTest, SubmittedFanInheritsOnlyObservedVertices)
	{
		auto gs = std::make_unique<PacketGS>(GS_TRIANGLEFAN);
		memory[0] = 1;
		memory[7] = 0x10;
		memory[8] = GIF_REG_XYZ2;
		Feed(*gs, 0, 32);
		ASSERT_TRUE(BeginSources());
		memory[0] = 2;
		memory[16] = memory[32 + 4] = 128;
		Feed(*gs, 0, 48);
		gs->FinishDraw();
		memory[0] = 1;
		Feed(*gs, 0, 32);
		gs->FinishDraw();
		CheckSources({{}, {}});
	}

	TEST_F(PinePacketTest, SubmittedFanKeepsTheAnchorAndLastRimVertex)
	{
		auto gs = std::make_unique<PacketGS>(GS_TRIANGLEFAN);
		ASSERT_TRUE(BeginSources());
		memory[0] = 4;
		memory[7] = 0x10;
		memory[8] = GIF_REG_XYZF2;
		memory[16] = memory[20] = memory[36] = memory[64] = 64;
		memory[32] = memory[48] = memory[52] = memory[68] = 192;
		Feed(*gs, 0, 80);
		gs->FinishDraw();
		memory[0] = 1;
		memory[16] = 192;
		Feed(*gs, 0, 32);
		gs->FinishDraw();
		CheckSources({{16, 32, 48, 16, 48, 64}, {16, 64, 96}});
	}

	TEST_F(PinePacketTest, SubmittedRequiresIndexedPayloadAndMatchingSlot)
	{
		ASSERT_TRUE(BeginSources());
		path3[0] = 1;
		path3[7] = 0x20;
		path3[8] = 0x51;
		Packet::Consume(path3.data(), 48, false, 3);
		Packet::Tag(path3.data());
		GSVertex vertex{};
		const u16 slot = 0;
		const auto draw = [&](u32 serial, u32 offset) {
			Packet::Vertex(slot, path3.data() + offset);
			Packet::Draw(serial, GS_POINTLIST, 0, 0, 1, &slot, &vertex, 1);
		};
		draw(1, 32);
		draw(2, 16); // Same bytes, but this is RGBAQ.
		draw(3, 33);
		vertex.XYZ.X = 1;
		draw(4, 32);
		CheckSources({{32}, {}, {}, {}});
		EXPECT_FALSE(Packet::Sources());
		ASSERT_TRUE(BeginSources());
		vertex.XYZ.X = 0;
		Packet::Draw(5, GS_POINTLIST, 0, 0, 1, &slot, &vertex, 1);
		CheckSources({{}});
	}

	TEST_F(PinePacketTest, SplitAndRelocatedPhysicalOrigins)
	{
		ASSERT_TRUE(Begin());
		Packet::Copy(3, 0, memory.data() + 32, 32);
		Packet::Move(3, 16, 16);
		Packet::Copy(2, 32, fifo.data(), 16);
		Packet::Copy(2, 48, memory.data() + 64, 16);
		Packet::Move(2, 32, 32);
		Packet::Consume(path3.data(), 32, false, 3);
		Packet::Field();
		auto result = Packet::End();
		EXPECT_TRUE(result.complete);
		EXPECT_EQ(result.unjoined, 0u);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 9u);
		EXPECT_EQ(rows[1]["delta"].GetUint(), 16u);
		EXPECT_EQ(rows[1]["parents"][0].GetUint(), 1u);
		EXPECT_EQ(rows[2]["parents"][0].GetUint(), 2u);
		EXPECT_EQ(rows[6]["parents"][0].GetUint(), 5u);
		EXPECT_EQ(rows[7]["parents"][0].GetUint(), 6u);
		EXPECT_EQ(rows[7]["offset"].GetUint(), 16u);
		EXPECT_EQ(rows.back()["offset"].GetUint(), 32u);
	}

	TEST_F(PinePacketTest, OverlappingMovesAndWordOverwrite)
	{
		ASSERT_TRUE(Begin());
		Packet::Copy(1, 0, memory.data(), 64);
		Packet::Copy(1, 20, memory.data() + 100, 4);
		Packet::Move(1, 16, 48);
		Packet::Consume(path2.data(), 48, false, 3);
		Packet::Field();
		auto result = Packet::End();
		ASSERT_TRUE(result.complete);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 9u);
		EXPECT_EQ(rows[2]["delta"].GetUint(), 16u);
		EXPECT_EQ(rows[3]["parents"][0].GetUint(), 2u);
		EXPECT_EQ(rows[4]["delta"].GetUint(), 24u);
		EXPECT_EQ(rows[5]["size"].GetUint(), 4u);
		EXPECT_EQ(rows[6]["size"].GetUint(), 4u);
		EXPECT_EQ(rows[7]["size"].GetUint(), 40u);
	}

	TEST_F(PinePacketTest, SplitTagRetainsRawRegistersAndResumes)
	{
		ASSERT_TRUE(Begin());
		path2[0] = 1;
		path2[7] = 0x10;
		path2[8] = 0xf5;
		path2[15] = 0xab;
		path2[16] = 10;
		path2[20] = 20;
		Packet::Copy(1, 0, memory.data(), 4);
		Packet::Copy(1, 4, memory.data() + 4, 28);
		Packet::Consume(path2.data(), 16, false, 3);
		Packet::Tag(path2.data());
		path2[8] = 5;
		Packet::Consume(path2.data() + 16, 16, true, 3);
		Packet::Field();
		auto result = Packet::End();
		ASSERT_TRUE(result.complete);
		ASSERT_EQ(result.stream.size(), 32u);
		EXPECT_EQ(result.stream[8], 0xf5);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 8u);
		EXPECT_STREQ(rows[4]["raw"].GetString(), "0100000000000010f5000000000000ab");
		ASSERT_EQ(rows[4]["parents"].Size(), 2u);
		EXPECT_EQ(rows[4]["parents"][0].GetUint(), 3u);
		EXPECT_EQ(rows[4]["parents"][1].GetUint(), 4u);
		EXPECT_EQ(rows[6]["parents"][0].GetUint(), 5u);
		const auto& vertex = rows[6]["xyz"][0];
		EXPECT_EQ(vertex[0].GetUint(), 16u);
		EXPECT_EQ(vertex[1].GetUint(), 10u);
		EXPECT_EQ(vertex[2].GetUint(), 20u);
	}

	TEST_F(PinePacketTest, DuplicateCandidatesAndChunkedIndices)
	{
		ASSERT_TRUE(Begin());
		path3[0] = path3[32] = 1;
		path3[7] = 0x10;
		path3[8] = 14;
		path3[24] = 5;
		path3[39] = 0x14;
		path3[40] = 13;
		path3[16] = path3[48] = 10;
		path3[18] = path3[50] = 20;
		Packet::Copy(2, 0, memory.data(), 64);
		Packet::Consume(path3.data(), 64, false, 3);
		Packet::Tag(path3.data());
		Packet::Tag(path3.data() + 32);
		GSVertex vertices[2]{};
		vertices[1].XYZ.X = 10;
		vertices[1].XYZ.Y = 20;
		vertices[1].XYZ.Z = 30;
		u16 indices[49]{};
		indices[48] = 1;
		Packet::Draw(7, 0, 0, 0, 49, indices, vertices, 2);
		Packet::Field();
		auto result = Packet::End();
		EXPECT_TRUE(result.complete);
		EXPECT_EQ(result.ambiguous, 1u);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 10u);
		EXPECT_EQ(rows[3]["xyz"][0][0].GetUint(), 16u);
		EXPECT_EQ(rows[5]["xyz"][0][0].GetUint(), 48u);
		EXPECT_EQ(rows[5]["xyz"][0][2].GetUint(), 20u);
		EXPECT_STREQ(rows[6]["ancestry"].GetString(), "candidates");
		EXPECT_EQ(rows[7]["vertices"].Size(), 48u);
		EXPECT_EQ(rows[8]["first"].GetUint(), 48u);
		EXPECT_EQ(rows[8]["parents"][0].GetUint(), 7u);
		EXPECT_EQ(rows[8]["vertices"][0][3].GetUint(), 30u);
	}

	TEST_F(PinePacketTest, WindowsDoNotInheritUnobservedProvenance)
	{
		EXPECT_FALSE(Begin(599, 2));
		EXPECT_FALSE(Begin(0, 0));
		ASSERT_TRUE(Begin(1, 1));
		EXPECT_FALSE(Begin());
		Packet::Copy(2, 0, memory.data(), 16);
		Packet::Field();
		Packet::Consume(path3.data(), 16, false, 3);
		Packet::Field();
		EXPECT_FALSE(Packet::Active());
		Packet::Field();
		auto result = Packet::End();
		EXPECT_TRUE(result.complete);
		EXPECT_EQ(result.fields, 1u);
		EXPECT_EQ(result.unjoined, 16u);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 2u);
		EXPECT_FALSE(rows[0]["joined"].GetBool());
		EXPECT_TRUE(rows[0]["parents"].Empty());
		ASSERT_TRUE(Begin());
		Packet::Copy(2, 0, memory.data(), 16);
		Packet::Cancel();
		ASSERT_TRUE(Begin());
		Packet::Consume(path3.data(), 16, true, 3);
		Packet::Field();
		result = Packet::End();
		EXPECT_EQ(result.unjoined, 16u);
		EXPECT_FALSE(result.complete);
		rows = Decode(result);
		ASSERT_EQ(rows.size(), 3u);
		EXPECT_STREQ(rows[1]["reason"].GetString(), "missingHeader");
	}

	TEST_F(PinePacketTest, QuotasRetainOnlyCompleteRows)
	{
		const Packet::Limits limits[] = {{16, 4096, 1}, {16, 1, 32}, {15, 4096, 32}};
		for (auto limit : limits)
		{
			ASSERT_TRUE(Begin(0, 1, limit));
			Packet::Consume(path1.data(), 16, false, 3);
			Packet::Field();
			EXPECT_FALSE(Packet::Active());
			auto result = Packet::End();
			EXPECT_FALSE(result.complete);
			EXPECT_TRUE(result.overflow);
			EXPECT_EQ(result.lost, 1u);
			EXPECT_EQ(result.firstGap, result.retained + 1);
			EXPECT_EQ(result.seen, result.retained + 1);
			EXPECT_EQ(result.stream.size(), limit.events == 1 ? 16u : 0u);
			Decode(result);
		}
	}

	TEST_F(PinePacketTest, DirectAndKickRetainOnlyObservedDependencies)
	{
		ASSERT_TRUE(Begin());
		Packet::Chain(2, 0x100, 3, 0x30000001, 0xc0);
		Packet::Direct(0x51000002, 4);
		Packet::Copy(1, 0, memory.data() + 192, 16);
		Packet::Upload(memory.data(), 64, 0x6c040000, 16, 0, false);
		Packet::Launch(32);
		Packet::Kick(64, 240);
		Packet::Copy(0, 0, vu.data() + 240, 16);
		Packet::Copy(0, 16, vu.data(), 16);
		Packet::Consume(path1.data(), 32, false, 3);
		Packet::Field();
		auto result = Packet::End();
		EXPECT_TRUE(result.complete);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 42u);
		EXPECT_STREQ(rows[0]["reference"].GetString(), "000000c0");
		EXPECT_STREQ(rows[1]["cmd"].GetString(), "51000002");
		EXPECT_FALSE(rows[1].HasMember("accessThrough"));
		EXPECT_EQ(rows[1]["part"].GetUint(), 16u);
		EXPECT_EQ(rows[1]["chain"].GetUint(), 1u);
		EXPECT_EQ(rows[2]["chain"].GetUint(), 1u);
		EXPECT_TRUE(rows[3]["parents"].Empty());
		EXPECT_EQ(rows[3]["sha"].GetStringLength(), 64u);
		for (u32 i = 0; i < 32; ++i)
		{
			EXPECT_EQ(rows[i + 4]["parents"][0].GetUint(), 4u);
			EXPECT_EQ(rows[i + 4]["offset"].GetUint(), i * 512);
			EXPECT_EQ(rows[i + 4]["bytes"].GetStringLength(), 1024u);
		}
		EXPECT_EQ(rows[36]["parents"][0].GetUint(), 4u);
		EXPECT_EQ(rows[37]["parents"][0].GetUint(), 37u);
		EXPECT_EQ(rows[38]["parents"][0].GetUint(), 37u);
		EXPECT_STREQ(rows[37]["addr"].GetString(), "000000f0");
		EXPECT_STREQ(rows[38]["addr"].GetString(), "00000000");
	}

	TEST_F(PinePacketTest, MicroprogramDeltaAndObservedLanes)
	{
		ASSERT_TRUE(Begin());
		EXPECT_FALSE(Packet::VuActive());
		Packet::VuAccess(vu.data(), 0, 0x01010000, false);
		Packet::Field();
		EXPECT_EQ(Packet::End().retained, 1u);
		ASSERT_TRUE(Begin(0, 1, {4096, 65536, 256, true}));
		EXPECT_TRUE(Packet::VuActive());
		Packet::Launch(0);
		Packet::Launch(0);
		micro[512] = 0xfc;
		Packet::Launch(8);
		vu.fill(0xdd);
		Packet::VuAccess(vu.data() + 16, 8, 0x00210000, false);
		Packet::VuAccess(vu.data(), 16, 0x09010000, false, true);
		Packet::VuAccess(vu.data(), 24, 0x03410000, true);
		Packet::Field();
		EXPECT_FALSE(Packet::VuActive());
		auto result = Packet::End();
		ASSERT_TRUE(result.complete);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 40u);
		EXPECT_STREQ(rows[0]["sha"].GetString(), rows[33]["sha"].GetString());
		EXPECT_STRNE(rows[0]["sha"].GetString(), rows[34]["sha"].GetString());
		EXPECT_EQ(rows[35]["offset"].GetUint(), 512u);
		EXPECT_EQ(std::string_view(rows[35]["bytes"].GetString()).substr(0, 2), "fc");
		EXPECT_EQ(rows[36]["parents"][0].GetUint(), 35u);
		EXPECT_STREQ(rows[36]["value"].GetString(), "000000000000000000000000dddddddd");
		EXPECT_STREQ(rows[37]["value"].GetString(), "dddd0000000000000000000000000000");
		EXPECT_STREQ(rows[38]["kind"].GetString(), "vuStore");
		EXPECT_STREQ(rows[38]["value"].GetString(), "dddddddd00000000dddddddd00000000");
	}

	TEST_F(PinePacketTest, InvalidDrawIndexKeepsEarlierRecords)
	{
		ASSERT_TRUE(Begin());
		const u16 indices[] = {1};
		Packet::Draw(1, 0, 0, 0, 1, indices, nullptr, 1);
		Packet::Field();
		auto result = Packet::End();
		EXPECT_FALSE(result.complete);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 3u);
		EXPECT_STREQ(rows[1]["reason"].GetString(), "invalidVertexIndex");
	}

	TEST_F(PinePacketTest, VuMemoryWindowCountsOnlyObservedLaunches)
	{
		EXPECT_FALSE(Begin(0, 1, {4096, 65536, 256, true, 0, 0}));
		EXPECT_FALSE(Begin(0, 1, {4096, 65536, 256, false, 1, 1}));
		ASSERT_TRUE(Begin(1, 1, {4096, 65536, 256, true, 1, 1}));
		Packet::Launch(0);
		Packet::Field();
		EXPECT_FALSE(Packet::VuActive());
		Packet::VuAccess(vu.data(), 0, 0x01010000, false);
		Packet::Launch(0);
		EXPECT_FALSE(Packet::VuActive());
		Packet::VuAccess(vu.data(), 0, 0x01010000, false);
		Packet::Launch(16);
		EXPECT_TRUE(Packet::VuActive());
		Packet::VuAccess(vu.data(), 16, 0x01010000, false);
		Packet::Launch(32);
		EXPECT_FALSE(Packet::VuActive());
		Packet::VuAccess(vu.data(), 32, 0x01010000, false);
		Packet::Field();
		auto result = Packet::End();
		EXPECT_TRUE(result.complete);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 37u);
		EXPECT_STREQ(rows[33]["kind"].GetString(), "launch");
		EXPECT_STREQ(rows[34]["kind"].GetString(), "vuLoad");
		EXPECT_STREQ(rows[34]["pc"].GetString(), "00000010");
		EXPECT_EQ(rows[34]["parents"][0].GetUint(), 34u);
		EXPECT_STREQ(rows[35]["kind"].GetString(), "launch");
	}

	TEST_F(PinePacketTest, MicroprogramQuotaStopsBeforeMemoryObservations)
	{
		ASSERT_TRUE(Begin(0, 1, {4096, 65536, 4, true, 0, 1}));
		Packet::Launch(0);
		EXPECT_FALSE(Packet::Active());
		EXPECT_FALSE(Packet::VuActive());
		Packet::VuAccess(vu.data(), 0, 0x01010000, false);
		auto result = Packet::End();
		EXPECT_FALSE(result.complete);
		EXPECT_TRUE(result.overflow);
		EXPECT_EQ(result.retained, 4u);
		EXPECT_EQ(result.firstGap, 5u);
		Decode(result);
	}

	TEST_F(PinePacketTest, OnlyTheCopiedHalfOfATransferredTagHasAnOrigin)
	{
		ASSERT_TRUE(Begin());
		std::array<u8, 16> masked{};
		Packet::TagPayload(masked.data() + 8, memory.data() + 24);
		Packet::Copy(1, 0, masked.data(), 8);
		Packet::Copy(1, 8, masked.data() + 8, 8);
		Packet::Upload(masked.data() + 12, 4, 0x60010000, 0, 0, false);
		Packet::Consume(path2.data(), 16, false, 3);
		Packet::Field();
		auto result = Packet::End();
		EXPECT_EQ(result.unjoined, 8u);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 6u);
		EXPECT_STREQ(rows[0]["backing"].GetString(), "unknown");
		EXPECT_STREQ(rows[1]["backing"].GetString(), "ee.ram");
		EXPECT_STREQ(rows[1]["addr"].GetString(), "00000018");
		EXPECT_STREQ(rows[2]["addr"].GetString(), "0000001c");
	}

	TEST_F(PinePacketTest, UnmappedTransferAndUnseenPacketStartRemainGaps)
	{
		ASSERT_TRUE(Begin());
		Packet::Consume(memory.data(), 16, false, 3);
		Packet::Tag(memory.data());
		Packet::Field();
		auto result = Packet::End();
		EXPECT_FALSE(result.complete);
		EXPECT_EQ(result.unjoined, 16u);
		auto rows = Decode(result);
		ASSERT_EQ(rows.size(), 4u);
		EXPECT_STREQ(rows[0]["reason"].GetString(), "unmappedTransfer");
		EXPECT_EQ(rows[1]["path"].GetUint(), 0u);
		EXPECT_EQ(rows[2]["parents"][0].GetUint(), 2u);
	}
}
