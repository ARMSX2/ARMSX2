// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineArtifacts.h"
#include "Catalog/Json.h"
#include "common/SHA256.h"

#include "c4/base64.hpp"
#include "fmt/format.h"
#include <gtest/gtest.h>

namespace
{
	using namespace PineDebug::Artifacts;
	using rapidjson::Document;

	constexpr std::string_view OWNER = "controller";
	constexpr std::string_view OTHER = "other";

	class PineArtifacts : public testing::Test
	{
	protected:
		void TearDown() override
		{
			Purge(OWNER);
			Purge(OTHER);
		}

		static Document Parse(std::string_view json)
		{
			Document doc;
			EXPECT_TRUE(Catalog::ParseJson(json, &doc)) << json;
			return doc;
		}

		static Document Query(std::string_view json, std::string_view owner = OWNER)
		{
			return Parse(Serve(owner, Parse(json)));
		}

		static Document Stat(std::string_view ref, std::string_view owner = OWNER)
		{
			return Query(fmt::format(R"({{"i":1,"op":"stat","ref":"{}"}})", ref), owner);
		}

		static Document Get(std::string_view ref, uint64_t offset, unsigned count = 32768)
		{
			return Query(fmt::format(R"({{"op":"get","ref":"{}","offset":"{}","count":{}}})", ref, offset, count));
		}

		static std::string Download(std::string_view ref)
		{
			std::string bytes;
			for (;;)
			{
				const auto chunk = Get(ref, bytes.size());
				if (!chunk["ok"].GetBool())
					return {};
				const auto& data = chunk["data"];
				std::string part(32768, '\0');
				part.resize(c4::base64_decode({data.GetString(), data.GetStringLength()}, {part.data(), part.size()}));
				bytes += part;
				if (chunk["eof"].GetBool())
					return bytes;
				if (part.empty() || bytes.size() >= 1024 * 1024)
					return {};
			}
		}
	};

	TEST_F(PineArtifacts, HashesThePublishedBytesAndKeepsMetadataImmutable)
	{
		auto job = Reserve(OWNER, 3);
		ASSERT_TRUE(job);
		ASSERT_TRUE(job->Add("snapshot", 4, "ram", {'a', 'b', 'c'}));
		auto metadata = Parse(R"({"v":1,"complete":true,"reason":"done"})");
		const auto ref = job->Publish(metadata);
		ASSERT_FALSE(ref.empty());
		EXPECT_FALSE(metadata.HasMember("files"));
		metadata["v"].SetUint(2);
		EXPECT_TRUE(job->Publish(metadata).empty());
		EXPECT_FALSE(job->Add("receipt", 0, "receipt", {}));
		job.reset();

		const auto bytes = Download(ref);
		ASSERT_FALSE(bytes.empty());
		const auto stat = Stat(ref);
		ASSERT_TRUE(stat["ok"].GetBool());
		EXPECT_FALSE(stat.HasMember("i"));
		EXPECT_EQ(stat["kind"], "manifest");
		EXPECT_EQ(stat["size"].GetString(), std::to_string(bytes.size()));
		EXPECT_EQ(stat["sha"].GetString(), SHA256Digest::HashHex(bytes));
		const auto manifest = Parse(bytes);
		EXPECT_EQ(manifest["v"].GetUint(), 1u);
		ASSERT_EQ(manifest["files"].Size(), 1u);
		const auto& file = manifest["files"][0];
		EXPECT_EQ(file["kind"], "ram");
		EXPECT_EQ(file["role"], "snapshot");
		EXPECT_EQ(file["ordinal"].GetUint(), 4u);
		EXPECT_EQ(file["size"], "3");
		EXPECT_EQ(file["sha"], "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
		const auto id = file["id"].GetString();
		EXPECT_NE(ref, id);
		const auto child = Stat(id);
		EXPECT_EQ(child["sha"], file["sha"]);
		EXPECT_EQ(child["size"], file["size"]);
		EXPECT_EQ(child["kind"], file["kind"]);
		EXPECT_EQ(Download(id), "abc");
		EXPECT_EQ(Get(id, 1, 1)["data"], "Yg==");
		EXPECT_EQ(Get(id, 1)["data"], "YmM=");
	}

	TEST_F(PineArtifacts, ChunksBinaryAndEmptyFilesAtExactOffsets)
	{
		auto job = Reserve(OWNER, 32769);
		ASSERT_TRUE(job);
		std::vector<uint8_t> bytes(32769, 0xff);
		bytes[0] = 0xfb;
		bytes.back() = 0;
		ASSERT_TRUE(job->Add("stream", 0, "stream", std::move(bytes)));
		ASSERT_TRUE(job->Add("events", 0, "events", {}));
		const auto manifest = Parse(Download(job->Publish(Parse("{}"))));
		const auto id = manifest["files"][0]["id"].GetString();
		const auto first = Get(id, 0);
		EXPECT_EQ(first["offset"], "0");
		EXPECT_FALSE(first["eof"].GetBool());
		EXPECT_EQ(first["data"].GetStringLength(), 43692u);
		EXPECT_EQ(Get(id, 0, 3)["data"], "+///");
		EXPECT_EQ(Get(id, 0), first);
		const auto last = Get(id, 32768);
		EXPECT_EQ(last["offset"], "32768");
		EXPECT_EQ(last["data"], "AA==");
		EXPECT_TRUE(last["eof"].GetBool());
		EXPECT_EQ(Get(id, 32769)["data"], "");
		EXPECT_TRUE(Get(id, 32769)["eof"].GetBool());
		EXPECT_EQ(Get(id, 32770)["error"], "invalid");
		EXPECT_EQ(Get(id, UINT64_MAX)["error"], "invalid");
		const auto empty = manifest["files"][1]["id"].GetString();
		EXPECT_EQ(Get(empty, 0)["data"], "");
		EXPECT_TRUE(Get(empty, 0)["eof"].GetBool());
		EXPECT_EQ(Stat(empty)["sha"], "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	}

	TEST_F(PineArtifacts, RejectsMalformedReadsBeforeLookup)
	{
		for (const auto* body : {
				 R"({})", R"({"op":"stat"})", R"({"op":"get","ref":"abc"})",
				 R"({"op":"stat","ref":""})", R"({"op":"stat","ref":"../name"})",
				 R"({"op":"stat","ref":"abc\u0000"})", R"({"op":"stat","ref":42})",
				 R"({"op":"stat","ref":"abc","n":1})", R"({"op":"stat","ref":"abc","i":0})",
				 R"({"op":"stat","ref":"1234567890123456789012345678901234567890123456789"})",
				 R"({"op":"get","ref":"abc","offset":0,"count":1})",
				 R"({"op":"get","ref":"abc","offset":"-1","count":1})",
				 R"({"op":"get","ref":"abc","offset":"+1","count":1})",
				 R"({"op":"get","ref":"abc","offset":"01","count":1})",
				 R"({"op":"get","ref":"abc","offset":"1a","count":1})",
				 R"({"op":"get","ref":"abc","offset":"18446744073709551616","count":1})",
				 R"({"op":"get","ref":"abc","offset":"0","count":true})",
				 R"({"op":"get","ref":"abc","offset":"0","count":0})",
				 R"({"op":"get","ref":"abc","offset":"0","count":32769})",
				 R"({"op":"get","ref":"abc","offset":"0","count":1,"extra":true})"})
		{
			const auto reply = Query(body);
			EXPECT_EQ(reply["error"], "invalid") << body;
			EXPECT_EQ(reply["effect"], "none");
		}
		EXPECT_EQ(Stat("missing_-1")["error"], "unavailable");
	}

	TEST_F(PineArtifacts, ReservationsIncludeManifestAndReleaseUnusedSpace)
	{
#ifdef __ANDROID__
		constexpr size_t limit = 256 * 1024 * 1024;
#else
		constexpr size_t limit = 1024 * 1024 * 1024;
#endif
		constexpr size_t manifest_size = 1024 * 1024;
		EXPECT_FALSE(Reserve("", 0));
		EXPECT_FALSE(Reserve(OWNER, SIZE_MAX));
		EXPECT_FALSE(Reserve(OWNER, limit - manifest_size + 1));
		auto all = Reserve(OWNER, limit - manifest_size);
		ASSERT_TRUE(all);
		EXPECT_FALSE(Reserve(OWNER, 0));
		all.reset();
		all = Reserve(OWNER, limit - manifest_size);
		ASSERT_TRUE(all);
		EXPECT_FALSE(all->Publish(Parse("{}")).empty());
		EXPECT_TRUE(Reserve(OWNER, limit - manifest_size * 2));
	}

	TEST_F(PineArtifacts, RejectsPartialOrAmbiguousPublications)
	{
		auto job = Reserve(OWNER, 1);
		ASSERT_TRUE(job);
		EXPECT_TRUE(job->Add("access", 0, "events", {1}));
		EXPECT_FALSE(job->Add("calls", 0, "calls", {2}));
		EXPECT_TRUE(job->Publish(Parse("{}")).empty());
		job = Reserve(OWNER, 0);
		ASSERT_TRUE(job);
		EXPECT_TRUE(job->Add("snapshot", 1, "ram", {}));
		EXPECT_FALSE(job->Add("snapshot", 1, "ram", {}));
		EXPECT_TRUE(job->Publish(Parse("{}")).empty());
		job = Reserve(OWNER, 0);
		ASSERT_TRUE(job);
		EXPECT_FALSE(job->Add("validity", 1, "ram", {}));
		job = Reserve(OWNER, 0);
		ASSERT_TRUE(job);
		for (unsigned i = 0; i < 256; i++)
			ASSERT_TRUE(job->Add("validity", i, "mapping", {}));
		EXPECT_FALSE(job->Add("validity", 256, "mapping", {}));
		job = Reserve(OWNER, 0);
		ASSERT_TRUE(job);
		EXPECT_TRUE(job->Publish(Parse(R"({"files":[]})")).empty());
		job = Reserve(OWNER, 0);
		ASSERT_TRUE(job);
		EXPECT_TRUE(job->Publish(Parse("{\"body\":\"" + std::string(1024 * 1024, 'x') + "\"}")).empty());
	}

	TEST_F(PineArtifacts, PurgeFencesProducersAndExpiresAllReferences)
	{
		auto pending = Reserve(OWNER, 8);
		ASSERT_TRUE(pending);
		auto done = Reserve(OWNER, 0);
		ASSERT_TRUE(done);
		ASSERT_TRUE(done->Add("receipt", 0, "receipt", {}));
		const auto ref = done->Publish(Parse("{}"));
		const auto manifest = Parse(Download(ref));
		const auto id = manifest["files"][0]["id"].GetString();
		EXPECT_EQ(Stat(ref, OTHER)["error"], "unavailable");
		EXPECT_EQ(Stat(id, OTHER)["error"], "unavailable");
		Purge(OTHER);
		EXPECT_TRUE(Stat(ref)["ok"].GetBool());
		Purge(OWNER);
		EXPECT_EQ(Stat(ref)["error"], "expired");
		EXPECT_EQ(Get(id, 0)["error"], "expired");
		auto fresh = Reserve(OWNER, 0);
		ASSERT_TRUE(fresh);
		EXPECT_TRUE(pending->Publish(Parse("{}")).empty());
		pending.reset();
		const auto next = fresh->Publish(Parse("{}"));
		EXPECT_NE(next, ref);
		EXPECT_TRUE(Stat(next)["ok"].GetBool());
		EXPECT_EQ(Stat(ref)["error"], "expired");
		EXPECT_EQ(Stat(id)["error"], "expired");
	}

	TEST_F(PineArtifacts, MissedDeadlinePublishesOnlyIncompleteEvidence)
	{
		auto job = Reserve(OWNER, 0);
		ASSERT_TRUE(job);
		bool late = false;
		const auto metadata = Parse(R"({"complete":true,"reason":"frames"})");
		const auto ref = job->Publish(metadata, std::chrono::steady_clock::time_point::min(), &late);
		EXPECT_TRUE(late);
		const auto manifest = Parse(Download(ref));
		EXPECT_FALSE(manifest["complete"].GetBool());
		EXPECT_EQ(manifest["reason"], "timeout");
		EXPECT_TRUE(metadata["complete"].GetBool());
	}
} // namespace
