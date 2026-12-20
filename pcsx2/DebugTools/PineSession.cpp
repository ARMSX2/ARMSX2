// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineSession.h"
#include "common/ARCADE.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineRun.h"
#include "DebugTools/PineArtifacts.h"

#include "Achievements.h"
#include "Catalog/Json.h"
#include "Config.h"
#include "GS/GS.h"
#include "Host.h"
#include "MTGS.h"
#include "Recording/InputRecording.h"
#include "SIO/Pad/PadScript.h"
#include "VMManager.h"

#include "common/SHA256.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <unordered_map>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace PineDebug
{
	namespace
	{
		std::mutex s_mutex;
		bool s_listening = false;
		bool s_legacy = false;
		unsigned s_deferred = 0;
		bool s_local_debugger = false;
		uint64_t s_generation = 0;
		bool s_hardcore = false;

#ifdef ENABLE_PINE_DEBUGGER
		using namespace std::chrono_literals;
		using Clock = std::chrono::steady_clock;
		using rapidjson::Document;
		using rapidjson::Value;

		constexpr size_t MAX_CONTROLS = 512;
		constexpr size_t MAX_JOURNAL = 16 * 1024 * 1024;
		constexpr size_t REPLY_RESERVE = 65000;

		std::string_view String(const Value& value)
		{
			return value.IsString() ? std::string_view(value.GetString(), value.GetStringLength()) : std::string_view();
		}

		uint32_t Number(const Value& object, const char* key)
		{
			const auto it = object.FindMember(key);
			return it != object.MemberEnd() && it->value.IsUint() ? it->value.GetUint() : 0;
		}

		bool ValidTree(const Value& v, unsigned depth)
		{
			if (v.IsString())
				return v.GetStringLength() <= 1024 && String(v).find('\0') == std::string_view::npos;
			if (v.IsUint() || v.IsBool())
				return true;
			if (depth == 0)
				return false;
			if (v.IsArray())
			{
				if (v.Size() > 256)
					return false;
				for (const auto& item : v.GetArray())
					if (!ValidTree(item, depth - 1))
						return false;
				return true;
			}
			if (!v.IsObject() || v.MemberCount() > 256)
				return false;
			std::set<std::string_view> keys;
			for (const auto& member : v.GetObject())
			{
				if (!ValidTree(member.name, depth) || !keys.insert(String(member.name)).second ||
					!ValidTree(member.value, depth - 1))
					return false;
			}
			return true;
		}

		bool Decode(std::string_view json, Document& doc)
		{
			if (json.empty() || json.size() > 65536 || json.find('\0') != std::string_view::npos)
				return false;
			// RapidJSON stores -0 as an unsigned zero. Reject signs outside strings before conversion.
			bool quoted = false;
			for (size_t i = 0; i < json.size(); i++)
			{
				if (quoted && json[i] == '\\')
					i++;
				else if (json[i] == '"')
					quoted = !quoted;
				else if (!quoted && json[i] == '-')
					return false;
			}
			doc.Parse<rapidjson::kParseIterativeFlag | rapidjson::kParseValidateEncodingFlag>(json.data(), json.size());
			return !doc.HasParseError() && doc.IsObject() && ValidTree(doc, 12);
		}

		bool Hex(std::string_view text, size_t length)
		{
			return text.size() == length && text.find_first_not_of("0123456789abcdef") == std::string_view::npos;
		}

		struct Credentials
		{
			std::string instance;
			SHA256Digest::Bytes digest;
			bool disposable = false;

			bool Matches(const Credentials& presented) const
			{
				volatile uint8_t difference = 0;
				for (size_t i = 0; i < digest.size(); i++)
					difference = difference | (digest[i] ^ presented.digest[i]);
				return difference == 0 && instance == presented.instance;
			}
		};

		std::optional<Credentials> CredentialsFrom(const Value& object)
		{
			if (!object.HasMember("instance") || !object.HasMember("key"))
				return {};
			const auto instance = String(object["instance"]);
			const auto key = String(object["key"]);
			if (!Hex(instance, 32) || !Hex(key, 64))
				return {};
			return Credentials{std::string(instance), SHA256Digest::Hash(key.data(), key.size())};
		}

		std::string s_directory;

		// A successful grant consumes the file. Reconnects authenticate against the digest in memory.
		std::optional<Credentials> Descriptor(const Credentials* consume = nullptr)
		{
#ifdef _WIN32
			// No owner/ACL check on this host yet.
			return {};
#else
			struct FD
			{
				int value;
				~FD()
				{
					if (value >= 0)
						close(value);
				}
			};
			if (s_directory.empty())
				return {};
			const FD directory{open(s_directory.c_str(), O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC)};
			struct stat info;
			if (directory.value < 0 || fstat(directory.value, &info) != 0 || info.st_uid != geteuid() ||
				(info.st_mode & (S_IWGRP | S_IWOTH)))
				return {};

			constexpr const char* filename = "pine-debug.json";
			const FD file{openat(directory.value, filename, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
			char text[2048];
			if (file.value < 0 || fstat(file.value, &info) != 0 || !S_ISREG(info.st_mode) ||
				info.st_uid != geteuid() || (info.st_mode & 07777) != 0600 || info.st_nlink != 1 ||
				info.st_size <= 0 || info.st_size > static_cast<off_t>(sizeof(text)) ||
				read(file.value, text, sizeof(text)) != info.st_size)
				return {};

			Document doc;
			if (!Decode({text, static_cast<size_t>(info.st_size)}, doc))
				return {};
			auto credentials = CredentialsFrom(doc);
			if (!credentials || (doc.HasMember("disposable") && !doc["disposable"].IsBool()) ||
				(doc.HasMember("endpoint") && !doc["endpoint"].IsString()) ||
				doc.MemberCount() != 2u + doc.HasMember("disposable") + doc.HasMember("endpoint"))
				return {};
			credentials->disposable = doc.HasMember("disposable") && doc["disposable"].GetBool();
			if (consume)
			{
				struct stat current;
				if (!credentials->Matches(*consume) || credentials->disposable != consume->disposable ||
					fstatat(directory.value, filename, &current, AT_SYMLINK_NOFOLLOW) != 0 ||
					current.st_dev != info.st_dev || current.st_ino != info.st_ino ||
					unlinkat(directory.value, filename, 0) != 0)
					return {};
			}
			return credentials;
#endif
		}

		struct Peer
		{
			uint32_t next = 1;
			bool authenticated = false;
		};

		struct Receipt
		{
			std::string request;
			std::string reply;

			bool Matches(const Value& body) const
			{
				Document original;
				return Catalog::ParseJson(request, &original) && original == body;
			}
		};

		struct Controller
		{
			Credentials credentials;
			std::string description;
			std::vector<Receipt> journal;
			size_t bytes = 0;
			Clock::time_point deadline;
			bool expired = false;
			bool retired = false;
			bool final_close = false;
			bool cleanup_queued = false;
			bool released = false;
		};

		struct Job
		{
			uint64_t peer;
			uint32_t number;
			std::string body;
			std::string reply;
			std::optional<Credentials> grant;
			bool close = false;
			bool cancelled = false;
			bool committing = false;
			bool started = false;
			bool interrupt = false;
			Clock::time_point deadline = Clock::time_point::max();
		};

		// Admission and publication share this lock. Never wait for a CPU callback or call host or
		// machine functions while holding it. Invalidation can run inside a host callback.
		std::condition_variable s_finished;
		bool s_discarding = false;
		bool s_disposable_vm = false;
		std::unordered_map<uint64_t, Peer> s_peers;
		std::unique_ptr<Controller> s_controller;
		std::shared_ptr<Job> s_job;
		bool s_policy_cleanup = false;

#endif
		bool Owned()
		{
#ifdef ENABLE_PINE_DEBUGGER
			if (s_policy_cleanup || s_discarding || s_job || (s_controller && !s_controller->released))
				return true;
#endif
			return s_hardcore;
		}

#ifdef ENABLE_PINE_DEBUGGER
		size_t Connections()
		{
			return std::count_if(s_peers.begin(), s_peers.end(), [](const auto& p) { return p.second.authenticated; });
		}

		std::string ErrorReply(std::string_view error, std::string_view effect = "none")
		{
			return R"({"ok":false,"error":")" + std::string(error) + R"(","effect":")" + std::string(effect) + "\"}";
		}

		std::string WithID(std::string reply, const char* key, uint32_t value)
		{
			if (value)
				reply.insert(1, "\"" + std::string(key) + "\":" + std::to_string(value) + ",");
			return reply;
		}

		std::string HelloReply()
		{
			const Controller& c = *s_controller;
			std::string result = c.expired ? R"({"caps":["result"],"mode":"recovery","state":"closed"})" : c.description;
			if (!c.expired && s_job && s_job->started)
			{
				Document status;
				if (Catalog::ParseJson(result, &status))
				{
					status.RemoveMember("at");
					for (const char* key : {"reason", "cpu", "pc", "word", "entryCrc", "cycle", "engine",
							 "from", "slot", "after", "linkRegister", "linkBefore", "linkAfter", "cause", "epc",
							 "access", "addr", "phase", "instruction", "va", "size", "old", "new"})
						status.RemoveMember(key);
					status["state"].SetString("running");
					result = Catalog::JsonToString(status);
				}
			}
			result.insert(1, R"("v":1,"ok":true,"role":"control","instance":")" + c.credentials.instance +
								 R"(","next":)" + std::to_string(c.journal.size() + 1) + ",");
			return result;
		}

		void Finish(std::string reply)
		{
			if (s_job->number)
			{
				reply = WithID(std::move(reply), "n", s_job->number);
				if (s_controller && !s_controller->retired)
				{
					s_controller->journal[s_job->number - 1].reply = reply;
					s_controller->bytes += reply.size();
				}
			}
			s_job->reply = std::move(reply);
			s_job.reset();
			s_finished.notify_all();
		}

		void Deauthorize()
		{
			for (auto& [id, peer] : s_peers)
				peer.authenticated = false;
		}

		void Revoke()
		{
			if (s_job)
				Finish(ErrorReply("expired", s_job->committing ? "unknown" : "none"));
			Deauthorize();
			if (s_controller)
				Artifacts::Purge(s_controller->credentials.instance);
			s_controller.reset();
		}

		void CheckTime(Clock::time_point now)
		{
			if (!s_controller)
				return;
			if (!s_controller->retired && now < s_controller->deadline)
			{
				// A queued operation can expire without waiting for a guest boundary.
				if (s_job && !s_job->committing && !s_job->started && now >= s_job->deadline)
					Finish(ErrorReply("timeout"));
				return;
			}
			if (!s_controller->expired)
			{
				s_controller->expired = true;
				s_controller->deadline += 60s;
				Artifacts::Purge(s_controller->credentials.instance);
				if (s_job && !s_job->committing && !s_job->started)
					Finish(ErrorReply("expired"));
				if (now < s_controller->deadline)
					return;
			}
			if (s_controller->released)
				return Revoke();
			if (s_controller->retired)
				return;
			// Recovery ends on the clock even if the CPU is still draining work.
			// Keep ownership until cleanup releases the VM.
			Deauthorize();
			s_controller->retired = true;
			s_controller->credentials.instance.clear();
			s_controller->credentials.digest = {};
			s_controller->journal.clear();
		}

		void Fence()
		{
			s_generation++;
			s_policy_cleanup |= s_controller && !s_controller->released;
			Revoke();
		}

		bool AllowedOnCPU(bool disposable)
		{
			const VMState state = VMManager::GetState();
			const auto dump = GSGetDumpStatus().phase;
			return (state == VMState::Running || state == VMState::Paused) &&
			       !Achievements::IsHardcoreModeActive() && !VMManager::IsFrameAdvancing() &&
			       (dump == GSDumpPhase::Idle || dump == GSDumpPhase::Done) &&
			       !g_InputRecording.isActive() && (OwnsScript() || !PadScript::IsBusy()) && (!disposable || IsolatedStorage());
		}

		void RunJob(const std::shared_ptr<Job>& job)
		{
			std::unique_lock lock(s_mutex);
			CheckTime(Clock::now());
			if (s_job != job)
				return;
			const bool disposable = job->grant ? job->grant->disposable : s_controller->credentials.disposable;
			lock.unlock();
			// An accepted legacy settings change can leave a callback on the graphics queue.
			if (job->grant && MTGS::IsOpen())
				MTGS::WaitGS(false);
			const bool allowed = AllowedOnCPU(disposable);
			lock.lock();
			CheckTime(Clock::now());
			if (s_job != job)
				return;
			if (!allowed)
			{
				Finish(ErrorReply("denied"));
				if (s_controller)
				{
					Fence();
					lock.unlock();
					CheckPolicy();
				}
				return;
			}

			if (job->cancelled)
				return Finish(ErrorReply("cancelled"));
			if (job->grant)
			{
				lock.unlock();
				auto description = Describe(disposable);
				lock.lock();
				if (s_job != job)
					return;
				const auto peer = s_peers.find(job->peer);
				if (description.empty() || peer == s_peers.end() || !Descriptor(&*job->grant))
					return Finish(ErrorReply("denied"));
				s_controller = std::make_unique<Controller>();
				s_controller->credentials = *job->grant;
				s_disposable_vm |= job->grant->disposable;
				s_controller->description = std::move(description);
				s_controller->deadline = Clock::now() + 30s;
				peer->second.authenticated = true;
				return Finish(HelloReply());
			}

			const bool run = job->deadline != Clock::time_point::max();
			if (run && Clock::now() >= job->deadline)
				return Finish(ErrorReply("timeout"));
			job->committing = !run;
			job->started = run;
			const auto owner = s_controller->credentials.instance;
			lock.unlock();
			auto reply = Execute(job->body, disposable, owner, job->deadline);
			if (run && reply.empty())
			{
				OnExecutionExit();
				return;
			}
			Document result;
			if (reply.size() > REPLY_RESERVE || !Catalog::ParseJson(reply, &result) || !result.IsObject() ||
				!result.HasMember("ok") || !result["ok"].IsBool())
				reply = ErrorReply("fault", "unknown");
			const bool closed = job->close && result.IsObject() && result.HasMember("ok") &&
			                    result["ok"].IsBool() && result["ok"].GetBool();
			const bool failed = result.IsObject() && result.HasMember("effect") && result["effect"] == "discarded";
			const bool discard = failed || (closed && Dirty());
			auto description = closed ? std::string() : Describe(disposable);
			lock.lock();
			if (s_job != job)
				return;
			Finish(std::move(reply));
			if (failed)
			{
				s_discarding = true;
				CheckTime(s_controller->deadline);
				lock.unlock();
				Host::RequestVMShutdown(false, false, false);
			}
			else if (closed)
			{
				s_discarding = discard;
				Revoke();
				lock.unlock();
				if (discard)
					Host::RequestVMShutdown(false, false, false);
			}
			else if (!description.empty())
				s_controller->description = std::move(description);
			else
				CheckTime(s_controller->deadline);
		}

		std::string Dispatch(std::unique_lock<std::mutex>& lock, std::shared_ptr<Job> job)
		{
			s_job = job;
			lock.unlock();
			VMManager::RunAtExecutionBoundary([job] { RunJob(job); });
			lock.lock();
			const auto timeout = Clock::now() + 5s;
			if (job->deadline < timeout &&
				!s_finished.wait_until(lock, job->deadline, [&job] { return !job->reply.empty(); }))
			{
				lock.unlock();
				Tick();
				lock.lock();
			}
			if (!s_finished.wait_until(lock, timeout, [&job] { return !job->reply.empty(); }))
			{
				if (job->grant)
					Finish(ErrorReply("timeout"));
				else if (job->number)
					return WithID(ErrorReply("pending", "unknown"), "n", job->number);
				else
					return ErrorReply("timeout");
			}
			return job->reply;
		}

		std::string Authenticate(std::unique_lock<std::mutex>& lock, uint64_t id, Peer& peer, const Value& doc)
		{
			if (peer.authenticated || doc.MemberCount() != 4)
				return ErrorReply("invalid");
			const auto now = Clock::now();
			const auto presented = CredentialsFrom(doc);
			auto expected = s_controller ? std::optional(s_controller->credentials) : Descriptor();
			if (!presented || !expected || !expected->Matches(*presented))
			{
				// Only the peer presenting a bad key pays the delay.
				lock.unlock();
				std::this_thread::sleep_for(100ms);
				lock.lock();
				return ErrorReply("denied");
			}
			if (s_controller)
			{
				if (Connections() >= ControlConnections)
					return ErrorReply("busy");
				peer.authenticated = true;
				if (!s_controller->expired && !s_job)
					s_controller->deadline = now + 30s;
				return HelloReply();
			}
			if (s_local_debugger || s_legacy || s_deferred || Owned())
				return ErrorReply("busy");
			auto job = std::make_shared<Job>();
			job->peer = id;
			job->grant = std::move(expected);
			return Dispatch(lock, std::move(job));
		}

		bool Counter(std::string_view text)
		{
			if (text.empty() || (text.size() > 1 && text.front() == '0'))
				return false;
			uint32_t value;
			const auto end = text.data() + text.size();
			const auto result = std::from_chars(text.data(), end, value);
			return result.ec == std::errc() && result.ptr == end;
		}

		bool Schema(const Value& body)
		{
			if (body.HasMember("at"))
			{
				const auto token = String(body["at"]);
				const auto dot = token.find('.');
				if (dot == std::string_view::npos || !Counter(token.substr(0, dot)) || !Counter(token.substr(dot + 1)))
					return false;
			}
			return ValidRequest(body);
		}

		bool Privileged(std::string_view op)
		{
			return op == "load" || op == "edit" || op == "run" || op == "write" || op == "setRegister" || op == "undo" || op == "breakpoint" ||
			       op == "watchpoint" || op == "step" || op == "setPC" || op == "runTo" || op == "armProfile";
		}

		bool Control(std::string_view op)
		{
			return Privileged(op) || op == "pause" || op == "resume" || op == "close";
		}

		bool Query(std::string_view op)
		{
			return op == "pointLog" || std::ranges::find(InspectionOperations, op) != std::end(InspectionOperations);
		}

		std::string Lookup(const Value& doc, bool cancel)
		{
			const auto target = Number(doc, "target");
			if (doc.MemberCount() != 4 || !target || !doc.HasMember("request") || !doc["request"].IsObject())
				return ErrorReply("invalid");
			const Value& body = doc["request"];
			if (body.HasMember("i") || target != Number(body, "n") || !ValidTree(body, 10))
				return ErrorReply("invalid");
			if (target > s_controller->journal.size())
			{
				if (!body.HasMember("op") || !Control(String(body["op"])) || !Schema(body))
					return ErrorReply("invalid");
				return R"({"ok":true,"status":"unknown"})";
			}
			const auto& entry = s_controller->journal[target - 1];
			if (!entry.Matches(body))
				return ErrorReply("conflict");
			if (!cancel)
				return entry.reply.empty() ? R"({"ok":true,"status":"pending"})" :
				                             R"({"ok":true,"status":"done","reply":)" + entry.reply + "}";
			if (!entry.reply.empty() || !s_job || s_job->committing || s_controller->final_close)
				return R"({"ok":true,"status":"tooLate"})";
			if (s_job->started)
				s_job->cancelled = true;
			else
				Finish(ErrorReply("cancelled"));
			return R"({"ok":true,"status":"requested"})";
		}

		std::string Process(std::unique_lock<std::mutex>& lock, uint64_t id, Peer& peer, Document& doc, size_t length)
		{
			const std::string op(String(doc["op"]));
			const auto n = Number(doc, "n");
			const auto fail = [n](std::string_view error) { return WithID(ErrorReply(error), "n", n); };
			if (op == "hello" && !doc.HasMember("n"))
				return Authenticate(lock, id, peer, doc);
			if (!peer.authenticated || !s_controller)
				return fail("denied");
			Controller& c = *s_controller;
			if (c.expired && (op != "result" || Clock::now() >= c.deadline))
				return fail("expired");
			if (doc.HasMember("n") != Control(op) || (!n && doc.HasMember("n")))
				return fail("invalid");
			if (op == "ping")
			{
				if (doc.MemberCount() != 2)
					return fail("invalid");
				c.deadline = Clock::now() + 30s;
				return R"({"ok":true,"leaseMs":30000})";
			}
			if (!c.expired && !s_job)
				c.deadline = Clock::now() + 30s;
			if (op == "result" || op == "cancel")
			{
				auto reply = Lookup(doc, op == "cancel");
				if (op == "cancel" && s_job && s_job->cancelled && s_job->started)
				{
					lock.unlock();
					Tick();
					lock.lock();
				}
				return reply;
			}
			if ((op == "stat" || op == "get") && !doc.HasMember("n"))
			{
				if (!c.credentials.disposable)
					return fail("denied");
				return Artifacts::Serve(c.credentials.instance, doc);
			}

			if (!Control(op) && !Query(op))
				return fail("unsupported");
			if (!c.credentials.disposable && Privileged(op))
				return fail("denied");
			if (n && (length > 16384 || !ValidTree(doc, 10)))
				return fail("invalid");
			doc.RemoveMember("i");
			if (n && n <= c.journal.size())
			{
				const auto& entry = c.journal[n - 1];
				if (!entry.Matches(doc))
					return fail("conflict");
				return entry.reply.empty() ? WithID(ErrorReply("pending", "unknown"), "n", n) : entry.reply;
			}
			if (!Schema(doc))
				return fail("invalid");
			if (s_job)
				return fail("busy");
			auto job = std::make_shared<Job>();
			job->peer = id;
			job->number = n;
			job->body = Catalog::JsonToString(doc);
			job->close = op == "close";
			if (op == "run" || op == "step" || op == "runTo" || op == "resume")
				job->deadline = Clock::now() + std::chrono::milliseconds(doc.HasMember("ms") ? Number(doc, "ms") : 5000);
			if (n)
			{
				if (n != c.journal.size() + 1)
					return fail("sequence");
				const bool full = c.journal.size() >= MAX_CONTROLS || c.bytes + job->body.size() + REPLY_RESERVE > MAX_JOURNAL;
				if (c.final_close || (full && !job->close))
					return fail("quota");
				// The single emergency close cannot be spent on another cancelled receipt.
				c.final_close = full;
				c.bytes += job->body.size();
				c.journal.push_back({job->body, {}});
			}
			return Dispatch(lock, std::move(job));
		}
#endif
	} // namespace

#ifdef ENABLE_PINE_DEBUGGER
	bool IsolatedStorage()
	{
		if (Arcade::IsActive() || EmuConfig.DEV9.EthEnable || EmuConfig.HostFs || EmuConfig.AutosaveOnShutdown || EmuConfig.AutosaveIntervalMinutes || EmuConfig.DEV9.HddEnable)
			return false;
		for (const auto& card : EmuConfig.Mcd)
			if (card.Enabled)
				return false;
		return true;
	}

	bool CanAuthenticate()
	{
		std::lock_guard lock(s_mutex);
		if (!s_listening || s_hardcore || s_policy_cleanup)
			return false;
		const auto now = Clock::now();
		CheckTime(now);
		if (s_controller)
			return !s_controller->retired && Connections() < ControlConnections && now < s_controller->deadline;
		// Authenticate checks competing work and returns busy without consuming the grant.
		return Descriptor().has_value();
	}

	bool Authenticated(uint64_t peer)
	{
		std::lock_guard lock(s_mutex);
		const auto it = s_peers.find(peer);
		return it != s_peers.end() && it->second.authenticated;
	}

	std::string Request(uint64_t peer, std::string_view json)
	{
		Document doc;
		if (!Decode(json, doc) || !doc.HasMember("op") || String(doc["op"]).empty())
			return {};
		const uint32_t id = Number(doc, "i");
		if (!id)
			return {};
		std::unique_lock lock(s_mutex);
		if (!s_listening || s_hardcore || s_policy_cleanup ||
			(s_peers.size() >= StandardConnections + ControlConnections && !s_peers.contains(peer)))
			return {};
		CheckTime(Clock::now());
		auto& connection = s_peers[peer];
		if (id != connection.next)
			return WithID(WithID(ErrorReply("sequence"), "n", Number(doc, "n")), "i", id);
		connection.next++;
		const bool numbered = doc.HasMember("n");
		auto reply = Process(lock, peer, connection, doc, json.size());
		// The journal advances on admission, even when execution later fails a guard.
		const auto current = s_peers.find(peer);
		if (numbered && s_controller && current != s_peers.end() && current->second.authenticated)
			reply = WithID(std::move(reply), "next", static_cast<uint32_t>(s_controller->journal.size() + 1));
		return WithID(std::move(reply), "i", id);
	}

	std::unique_ptr<Artifacts::Job> ReserveEvidence(std::string_view owner, size_t bytes)
	{
		std::lock_guard guard(s_mutex);
		if (!s_controller || s_controller->expired || !s_controller->credentials.disposable ||
			s_controller->credentials.instance != owner)
			return {};
		return Artifacts::Reserve(owner, bytes);
	}

	// CPU owner, after the guest has returned. Intermediate cuts stay private to the job.
	void OnExecutionExit()
	{
		if (!ExecutionActive())
			return;
		std::unique_lock lock(s_mutex);
		CheckTime(Clock::now());
		const auto job = s_job;
		if (!job || !job->started || !s_controller)
			return;
		const char* failure = s_controller->expired ? "expired" :
			job->cancelled ? "cancelled" : Clock::now() >= job->deadline ? "timeout" : nullptr;
		if (!failure && VMManager::GetState() == VMState::Running)
			return;
		job->committing = true;
		lock.unlock();
		auto reply = FinishRun(failure);
		auto description = Describe(true);
		lock.lock();
		if (s_job != job)
			return;
		if (reply.empty())
		{
			job->committing = false;
			return;
		}
		s_controller->description = std::move(description);
		Finish(std::move(reply));
	}

	void Disconnect(uint64_t peer)
	{
		std::lock_guard lock(s_mutex);
		const auto it = s_peers.find(peer);
		if (it == s_peers.end())
			return;
		const bool authenticated = it->second.authenticated;
		s_peers.erase(it);
		if (authenticated && s_controller && !s_controller->expired && Connections() == 0)
			s_controller->deadline = std::min(s_controller->deadline, Clock::now() + 5s);
	}

	void Tick(Clock::time_point now)
	{
		std::unique_lock lock(s_mutex);
		CheckTime(now);
		if (s_controller && s_job && s_job->started && !s_job->interrupt &&
			(s_controller->expired || s_job->cancelled || now >= s_job->deadline))
		{
			s_job->interrupt = true;
			lock.unlock();
			VMManager::RunAtExecutionBoundary(OnExecutionExit);
			return;
		}
		if (!s_controller || !s_controller->expired || s_controller->cleanup_queued || s_job)
			return;
		s_controller->cleanup_queued = true;
		const uint64_t generation = s_generation;
		lock.unlock();
		VMManager::RunAtExecutionBoundary([generation] {
			std::unique_lock guard(s_mutex);
			if (generation != s_generation || !s_controller || !s_controller->cleanup_queued)
				return;
			guard.unlock();
			Cleanup();
			const bool discard = Dirty();
			guard.lock();
			if (generation != s_generation || !s_controller)
				return;
			s_discarding = discard;
			s_controller->released = true;
			guard.unlock();
			if (discard)
				Host::RequestVMShutdown(false, false, false);
		});
	}

	void SetPrivateDirectory(std::string path)
	{
		std::lock_guard lock(s_mutex);
		s_directory = std::move(path);
	}
#endif

	void Startup()
	{
		std::lock_guard lock(s_mutex);
#if defined(ENABLE_PINE_DEBUGGER) && !defined(__ANDROID__)
		if (s_directory.empty())
			s_directory = EmuFolders::Settings;
#endif
		s_listening = true;
		s_hardcore = Achievements::IsHardcoreModeActive();
	}

	void Shutdown()
	{
		std::unique_lock lock(s_mutex);
		s_listening = false;
#ifdef ENABLE_PINE_DEBUGGER
		Fence();
		s_peers.clear();
		lock.unlock();
		CheckPolicy();
#endif
	}

	void RevokeForPolicy()
	{
		std::lock_guard lock(s_mutex);
		s_hardcore = true;
#ifdef ENABLE_PINE_DEBUGGER
		Fence();
#endif
	}

	void CheckPolicy()
	{
		const bool hardcore = Achievements::IsHardcoreModeActive();
		std::unique_lock lock(s_mutex);
		s_hardcore = hardcore;
#ifdef ENABLE_PINE_DEBUGGER
		if (s_controller && (hardcore || (s_controller->credentials.disposable && !IsolatedStorage())))
			Fence();
		if (!s_policy_cleanup)
			return;

		lock.unlock();
		Cleanup();
		const bool discard = Dirty();
		lock.lock();
		s_discarding |= discard;
		s_policy_cleanup = false;
		lock.unlock();
		if (discard)
			Host::RequestVMShutdown(false, false, false);
#endif
	}

	void Invalidate()
	{
		std::unique_lock lock(s_mutex);
		s_generation++;
#ifdef ENABLE_PINE_DEBUGGER
		s_discarding = false;
		s_disposable_vm = false;
		s_policy_cleanup = false;
		// Expiry of a dirty session destroys the VM. Keep its historical receipts through teardown.
		if (s_controller && s_controller->expired)
		{
			if (s_job)
				Finish(ErrorReply("expired", "unknown"));
			s_controller->released = true;
			s_controller->cleanup_queued = true;
		}
		else
			Revoke();
		lock.unlock();
		Reset(VMManager::GetState() == VMState::Shutdown ? ResetScope::Machine : ResetScope::Session);
#endif
	}

	uint64_t Generation()
	{
		std::lock_guard lock(s_mutex);
		return s_generation;
	}

	bool OpenLocalDebugger()
	{
		std::lock_guard lock(s_mutex);
		if (s_local_debugger || Owned())
			return false;
		s_local_debugger = true;
		return true;
	}

	void CloseLocalDebugger()
	{
		std::lock_guard lock(s_mutex);
		s_local_debugger = false;
	}

#ifdef ENABLE_PINE_DEBUGGER
	void PublishState()
	{
		std::lock_guard lock(s_mutex);
		if (s_controller && !s_controller->expired && (!s_job || !s_job->started))
		{
			auto description = Describe(s_controller->credentials.disposable);
			if (!description.empty())
				s_controller->description = std::move(description);
		}
	}
#endif

	bool BeginLegacy(bool mutating)
	{
		std::lock_guard lock(s_mutex);
		if (!s_listening || s_legacy || Owned())
			return false;
#ifdef ENABLE_PINE_DEBUGGER
		if (mutating && (s_disposable_vm || Entry::Internal::Requested() || Descriptor()))
			return false;
#endif
		s_legacy = true;
		return true;
	}

	void EndLegacy()
	{
		std::lock_guard lock(s_mutex);
		s_legacy = false;
	}

	bool BeginDeferred()
	{
		std::lock_guard lock(s_mutex);
		if (!s_listening || Owned() || s_deferred >= 4)
			return false;
		s_deferred++;
		return true;
	}

	void EndDeferred()
	{
		std::lock_guard lock(s_mutex);
		s_deferred--;
	}
} // namespace PineDebug
