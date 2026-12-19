// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace PineWire
{
	using Bytes = std::vector<uint8_t>;
	using View = std::span<const uint8_t>;

	constexpr uint32_t MaxRequest = 650000;
	constexpr uint32_t MaxReply = 450000;
	constexpr uint32_t MaxJson = 65536;
	constexpr uint8_t Version = 1;

	enum Opcode : uint8_t
	{
		MsgRead8 = 0,
		MsgRead16,
		MsgRead32,
		MsgRead64,
		MsgWrite8 = 4,
		MsgWrite16,
		MsgWrite32,
		MsgWrite64,
		MsgVersion = 8,
		MsgSaveState,
		MsgLoadState,
		MsgTitle,
		MsgID = 0x0c,
		MsgUUID,
		MsgGameVersion,
		MsgStatus,
		MsgGetStats = 0x10,
		MsgGetSetting,
		MsgSetSetting,
		MsgFrameAdvance,
		MsgGSDump = 0x14,
		MsgGetEffectiveSetting,
		MsgUIScreenshot,
		MsgUIOpenPage,
		MsgUIWaitFrames = 0x18,
		MsgPadSet,
		MsgPadScript,
		MsgPadRecord,
		MsgPadStatus = 0x1c,
		MsgPlacement,
		MsgDebug
	};

	inline uint64_t Read(View bytes)
	{
		uint64_t result = 0;
		for (size_t i = 0; i < bytes.size(); i++)
			result |= uint64_t{bytes[i]} << (8 * i);
		return result;
	}

	inline void Append(Bytes& bytes, uint64_t value, size_t width)
	{
		for (size_t i = 0; i < width; i++)
			bytes.push_back(static_cast<uint8_t>(value >> (8 * i)));
	}

	inline Bytes Failure()
	{
		return {5, 0, 0, 0, 0xff};
	}

	inline Bytes DebugReply(std::string_view body)
	{
		if (body.empty() || body.size() > MaxJson)
			return Failure();
		Bytes out;
		out.reserve(body.size() + 6);
		Append(out, body.size() + 6, 4);
		out.push_back(0);
		out.push_back(Version);
		out.insert(out.end(), body.begin(), body.end());
		return out;
	}

	// Commands borrow their strings and UI argument bytes from the request until dispatch completes.
	struct Command
	{
		Opcode op;
		uint8_t action = 0, source = 0;
		uint32_t number = 0; // address, slot or frame count
		uint64_t value = 0;
		View args;
		std::array<std::string_view, 3> text = {};

		uint32_t Width() const { return 1u << (op & 3); }
	};

	struct Packet
	{
		std::vector<Command> commands;
		std::string_view json;
		bool only_version = true;
		bool mutating = false;
	};

	inline std::optional<Packet> Decode(View input, size_t version_length)
	{
		if (input.empty() || input.size() > MaxRequest - 4)
			return std::nullopt;

		Packet packet;
		if (input.front() == MsgDebug)
		{
			if (input.size() < 3 || input.size() > MaxJson + 2 || input[1] != Version)
				return std::nullopt;
			packet.json = {reinterpret_cast<const char*>(input.data() + 2), input.size() - 2};
			packet.only_version = false;
			return packet;
		}

		auto take = [&input](size_t width, auto& number) {
			if (input.size() < width)
				return false;
			number = Read(input.first(width));
			input = input.subspan(width);
			return true;
		};
		auto string = [&input, &take](std::string_view& text) {
			uint32_t size;
			if (!take(4, size) || size > input.size())
				return false;
			text = {reinterpret_cast<const char*>(input.data()), size};
			input = input.subspan(size);
			return true;
		};

		// Reserve fixed replies and every length and terminator up front. Variable strings are
		// checked again with their actual lengths when produced by the CPU or UI.
		size_t remaining = MaxReply - 5;
		size_t variable = 0;
		while (!input.empty())
		{
			// Enough for a request packed entirely with Read8, even with no writes.
			if (packet.commands.size() >= MaxRequest / 5)
				return std::nullopt;
			Command& cmd = packet.commands.emplace_back();
			cmd.op = static_cast<Opcode>(input.front());
			packet.only_version &= cmd.op == MsgVersion;
			input = input.subspan(1);
			const View args = input;
			size_t reply = 5;
			switch (cmd.op)
			{
				case MsgRead8:
				case MsgRead16:
				case MsgRead32:
				case MsgRead64:
				case MsgWrite8:
				case MsgWrite16:
				case MsgWrite32:
				case MsgWrite64:
					if (!take(4, cmd.number) || (cmd.op >= MsgWrite8 && !take(cmd.Width(), cmd.value)))
						return std::nullopt;
					reply = cmd.op >= MsgWrite8 ? 0 : cmd.Width();
					break;
				case MsgVersion:
					reply += version_length;
					break;
				case MsgSaveState:
				case MsgLoadState:
					if (!take(1, cmd.number))
						return std::nullopt;
					reply = 0;
					break;
				case MsgTitle:
				case MsgID:
				case MsgGameVersion:
				case MsgGetStats:
				case MsgPadStatus:
					break;
				case MsgUUID:
					reply += 8;
					break;
				case MsgStatus:
					reply = 4;
					break;
				case MsgGetSetting:
				case MsgGetEffectiveSetting:
				case MsgSetSetting:
					if (!string(cmd.text[0]) || !string(cmd.text[1]) ||
						(cmd.op == MsgSetSetting && !string(cmd.text[2])))
						return std::nullopt;
					break;
				case MsgFrameAdvance:
					reply = 0;
					break;
				case MsgGSDump:
					if (!take(4, cmd.number) || !string(cmd.text[0]))
						return std::nullopt;
					break;
				case MsgUIScreenshot:
					if (!string(cmd.text[0]) || !take(4, cmd.number))
						return std::nullopt;
					break;
				case MsgUIWaitFrames:
					if (!take(4, cmd.number) || !take(4, cmd.value))
						return std::nullopt;
					break;
				case MsgPadScript:
				case MsgPadRecord:
					if (!take(1, cmd.action) || !take(1, cmd.source))
						return std::nullopt;
					[[fallthrough]];
				case MsgUIOpenPage:
				case MsgPadSet:
				case MsgPlacement:
					if (!string(cmd.text[0]))
						return std::nullopt;
					break;
				default:
					return std::nullopt;
			}
			if (reply > remaining)
				return std::nullopt;
			remaining -= reply;
			cmd.args = args.first(args.size() - input.size());
			packet.mutating |= (cmd.op >= MsgWrite8 && cmd.op <= MsgWrite64) ||
				cmd.op == MsgSaveState || cmd.op == MsgLoadState || cmd.op == MsgSetSetting ||
				(cmd.op >= MsgFrameAdvance && cmd.op != MsgGetEffectiveSetting &&
					cmd.op != MsgUIWaitFrames && cmd.op != MsgPadStatus);
			// Reserve space before side effects. Include JSON escaping of echoed arguments.
			if (reply == 5 && cmd.op != MsgVersion)
				variable += (cmd.op == MsgGetStats ? 32768 : 8192) + 6 * cmd.args.size();
		}
		if (packet.mutating && packet.commands.size() > 1 && variable > remaining)
			return std::nullopt;
		return packet;
	}
} // namespace PineWire
