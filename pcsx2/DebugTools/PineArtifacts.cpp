// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineArtifacts.h"

#include "Catalog/Json.h"
#include "common/SHA256.h"

#include "c4/base64.hpp"
#include "fmt/format.h"

#include <algorithm>
#include <charconv>
#include <map>
#include <mutex>

namespace PineDebug::Artifacts
{
	struct File
	{
		std::string role;
		uint32_t ordinal;
		std::string kind;
		std::string sha;
		std::vector<uint8_t> bytes;
	};

	namespace
	{
		using Clock = std::chrono::steady_clock;
		using Text = std::string_view;
		using rapidjson::Value;
		using Index = std::map<std::string, File, std::less<>>;

		constexpr size_t MIB = 1024 * 1024;
#ifdef __ANDROID__
		constexpr size_t MAX_BYTES = 256 * MIB;
#else
		constexpr size_t MAX_BYTES = 1024 * MIB;
#endif
		constexpr size_t MAX_FILE = 128 * MIB;
		constexpr size_t MAX_MANIFEST = MIB;
		constexpr size_t MAX_JOBS = 512;
		constexpr size_t MAX_FILES = 256;
		constexpr uint32_t MAX_CHUNK = 32768;

		struct Store
		{
			uint64_t first_serial = 0;
			size_t jobs = 0;
			size_t bytes = 0;
			Index files;
		};

		std::mutex s_mutex;
		std::map<std::string, Store, std::less<>> s_stores;
		uint64_t s_last_serial = 0;

		// Serial numbers never repeat, even after the same owner starts a new session.
		// Keep a high-water mark instead of an unbounded list of tombstones. The tag
		// distinguishes stale IDs from unknown ones. Access always uses the owner's index.
		std::string Reference(Text owner, uint64_t serial, size_t index)
		{
			const std::string prefix = fmt::format("{:016x}{:04x}", serial, index);
			return prefix + SHA256Digest::HashHex(fmt::format("{}:{}", owner, prefix)).substr(0, 28);
		}

		bool Expired(Text owner, Text ref, uint64_t first_serial)
		{
			if (ref.size() != 48)
				return false;
			uint64_t serial = 0;
			unsigned index = 0;
			const char* p = ref.data();
			return std::from_chars(p, p + 16, serial, 16).ptr == p + 16 && serial && serial <= s_last_serial &&
			       (!first_serial || serial < first_serial) &&
			       std::from_chars(p + 16, p + 20, index, 16).ptr == p + 20 && index <= MAX_FILES &&
			       ref == Reference(owner, serial, index);
		}

		bool ValidKind(Text role, Text kind)
		{
			return (role == "snapshot" && kind == "ram") || (role == "trace" && kind == "events") ||
			       ((role == "validity" || role == "program") && kind == "mapping") ||
			       ((role == "events" || role == "access" || role == "packet" || role == "series") && kind == "events") ||
			       (role == "product" && (kind == "json" || kind == "image")) ||
			       (role == "shot" && kind == "image") || (role == "state" && kind == "checkpoint") ||
			       (role == kind && (role == "stream" || role == "calls" || role == "receipt"));
		}

		Text String(const Value& value)
		{
			return value.IsString() ? Text(value.GetString(), value.GetStringLength()) : Text();
		}

		bool Decode(const Value& request, Text& ref, uint64_t& offset, uint32_t& count)
		{
			if (!request.IsObject() || !request.HasMember("op") || !request.HasMember("ref"))
				return false;
			const bool numbered = request.HasMember("i");
			if (numbered && (!request["i"].IsUint() || !request["i"].GetUint()))
				return false;
			ref = String(request["ref"]);
			if (ref.empty() || ref.size() > 48 ||
				ref.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_-") != Text::npos)
				return false;
			if (request["op"] == "stat")
				return request.MemberCount() == 2u + numbered;

			if (request["op"] != "get" || request.MemberCount() != 4u + numbered ||
				!request.HasMember("count") || !request["count"].IsUint() || !request.HasMember("offset"))
				return false;
			count = request["count"].GetUint();
			const Text decimal = String(request["offset"]);
			if (!count || count > MAX_CHUNK || decimal.empty() || decimal.size() > 20 ||
				(decimal.front() == '0' && decimal.size() > 1))
				return false;
			const auto end = decimal.data() + decimal.size();
			const auto parsed = std::from_chars(decimal.data(), end, offset);
			return parsed.ec == std::errc() && parsed.ptr == end;
		}

		std::string Error(Text code)
		{
			return fmt::format(R"({{"ok":false,"error":"{}","effect":"none"}})", code);
		}
	} // namespace

	std::unique_ptr<Job> Reserve(Text owner, size_t attachment_bytes)
	{
		if (owner.empty() || owner.size() > 1024 || attachment_bytes > MAX_BYTES - MAX_MANIFEST)
			return {};
		std::lock_guard lock(s_mutex);
		if (s_last_serial == UINT64_MAX)
			return {};
		auto& store = s_stores[std::string(owner)];
		const size_t charge = attachment_bytes + MAX_MANIFEST;
		if (store.jobs == MAX_JOBS || charge > MAX_BYTES - store.bytes)
			return {};
		auto job = std::unique_ptr<Job>(new Job(owner, ++s_last_serial, attachment_bytes));
		if (store.jobs++ == 0)
			store.first_serial = s_last_serial;
		store.bytes += charge;
		return job;
	}

	Job::Job(Text owner, uint64_t serial, size_t attachment_bytes)
		: m_owner(owner)
		, m_serial(serial)
		, m_reserved(attachment_bytes + MAX_MANIFEST)
		, m_remaining(attachment_bytes)
	{
	}

	Job::~Job()
	{
		if (!m_serial)
			return;
		std::lock_guard lock(s_mutex);
		const auto it = s_stores.find(m_owner);
		if (it == s_stores.end() || m_serial < it->second.first_serial)
			return;
		it->second.bytes -= m_reserved;
		if (--it->second.jobs == 0)
			s_stores.erase(it);
	}

	bool Job::Add(Text role, uint32_t ordinal, Text kind, std::vector<uint8_t> bytes)
	{
		if (!m_serial || m_failed || m_files.size() == MAX_FILES || !ValidKind(role, kind) ||
			bytes.size() > MAX_FILE || bytes.size() > m_remaining ||
			std::any_of(m_files.begin(), m_files.end(), [&](const File& f) { return f.role == role && f.ordinal == ordinal; }))
		{
			m_failed = true;
			return false;
		}

		// Producers can grow buffers geometrically. Never retain unused capacity beyond the reservation.
		if (bytes.size() < bytes.capacity())
			bytes.shrink_to_fit();
		if (bytes.capacity() > m_remaining)
		{
			m_failed = true;
			return false;
		}
		m_remaining -= bytes.capacity();
		m_files.push_back({std::string(role), ordinal, std::string(kind),
			SHA256Digest::HashHex(bytes.data(), bytes.size()), std::move(bytes)});
		return true;
	}

	std::string Job::Publish(const Value& metadata, Clock::time_point deadline, bool* timed_out)
	{
		if (timed_out)
			*timed_out = false;
		if (!m_serial || m_failed || !metadata.IsObject() || metadata.HasMember("files") || metadata.HasMember("key"))
			return {};
		m_failed = true;

		// Stage all child records before entering the publication lock. Readers can never
		// observe an attachment without its manifest or a manifest with missing attachments.
		rapidjson::Document manifest;
		auto& alloc = manifest.GetAllocator();
		manifest.CopyFrom(metadata, alloc);
		Index staged;
		Value records(rapidjson::kArrayType);
		for (auto& file : m_files)
		{
			auto id = Reference(m_owner, m_serial, staged.size() + 1);
			Value record(rapidjson::kObjectType);
			record.AddMember("id", Value(id.c_str(), alloc), alloc);
			record.AddMember("kind", Value(file.kind.c_str(), alloc), alloc);
			record.AddMember("size", Value(std::to_string(file.bytes.size()).c_str(), alloc), alloc);
			record.AddMember("sha", Value(file.sha.c_str(), alloc), alloc);
			record.AddMember("role", Value(file.role.c_str(), alloc), alloc);
			record.AddMember("ordinal", file.ordinal, alloc);
			records.PushBack(record, alloc);
			staged.emplace(std::move(id), std::move(file));
		}
		manifest.AddMember("files", records, alloc);
		const auto ref = Reference(m_owner, m_serial, 0);
		bool late = false;
		for (;;)
		{
			if (Clock::now() >= deadline)
			{
				late = true;
				if (timed_out)
					*timed_out = true;
				manifest.RemoveMember("complete");
				manifest.RemoveMember("reason");
				manifest.AddMember("complete", false, alloc);
				manifest.AddMember("reason", "timeout", alloc);
			}
			const std::string json = Catalog::JsonToString(manifest);
			if (json.size() > MAX_MANIFEST)
				return {};
			File root{"", 0, "manifest", SHA256Digest::HashHex(json), {json.begin(), json.end()}};

			std::lock_guard lock(s_mutex);
			const auto it = s_stores.find(m_owner);
			if (it == s_stores.end() || m_serial < it->second.first_serial)
				return {};
			// Time spent hashing the manifest and waiting for publication counts too.
			if (!late && Clock::now() >= deadline)
				continue;
			auto& store = it->second;
			store.bytes -= m_remaining + MAX_MANIFEST - json.size();
			store.files.merge(staged);
			store.files.emplace(ref, std::move(root));
			m_serial = 0;
			return ref;
		}
	}

	std::string Serve(Text owner, const Value& request)
	{
		Text ref;
		uint64_t offset = 0;
		uint32_t count = 0;
		if (!Decode(request, ref, offset, count))
			return Error("invalid");

		std::lock_guard lock(s_mutex);
		const auto it = s_stores.find(owner);
		if (it == s_stores.end())
			return Error(Expired(owner, ref, 0) ? "expired" : "unavailable");
		const auto& store = it->second;
		const auto item = store.files.find(ref);
		if (item == store.files.end())
			return Error(Expired(owner, ref, store.first_serial) ? "expired" : "unavailable");

		const auto& file = item->second;
		const auto& bytes = file.bytes;
		if (!count)
			return fmt::format(R"({{"ok":true,"size":"{}","sha":"{}","kind":"{}"}})", bytes.size(), file.sha, file.kind);
		if (offset > bytes.size())
			return Error("invalid");
		const size_t remaining = bytes.size() - static_cast<size_t>(offset);
		const size_t n = std::min<size_t>(count, remaining);
		std::string data(((n + 2) / 3) * 4, '\0');
		if (n)
			c4::base64_encode({data.data(), data.size()}, {bytes.data() + offset, n});
		return fmt::format(R"({{"ok":true,"offset":"{}","data":"{}","eof":{}}})", offset, data, n == remaining);
	}

	void Purge(Text owner)
	{
		// Release large buffers after dropping the index lock.
		decltype(s_stores)::node_type retired;
		std::lock_guard lock(s_mutex);
		const auto it = s_stores.find(owner);
		if (it != s_stores.end())
			retired = s_stores.extract(it);
	}
} // namespace PineDebug::Artifacts
