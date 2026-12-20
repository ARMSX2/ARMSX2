// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <optional>
#include <string>
#include <string_view>

namespace PineDebug::Entry
{
	struct BootWords
	{
		u32 pc, before, after;
	};

	struct Evidence
	{
		u32 pc, word, crc;
		u64 cycle;
		bool compiled;
		std::optional<BootWords> boot = {};
	};

	// Register the runner before initialization. For cold boots, arm while the
	// new VM is paused. Finish outside Execute(). Evidence expires on resume.
	void ConfigureRunner(bool stop_at_entry);
	std::string_view Binary();
	bool Arm();
	bool Finish();
	const Evidence* Get();
	void Clear();

	namespace Internal
	{
#ifdef ENABLE_PINE_DEBUGGER
		bool IsRunner();
#else
		constexpr bool IsRunner() { return false; }
#endif
		bool Requested();
		void ApplySettings();
		std::optional<u32> EntryWord();
		bool OnEntryCompiling(std::optional<BootWords> boot);

		class Gate
		{
		public:
			bool Arm(std::string path, u32 crc, bool already_loaded);
			void Bind(std::string_view path, u32 crc, u32 entry, std::optional<BootWords> boot = {});
			bool AllowDispatch(const Evidence& current);
			const Evidence* Get() const;
			bool Waiting() const { return m_state == State::Waiting; }

		private:
			enum class State : u8 { Idle, Waiting, Bound, Hit, Failed };
			State m_state = State::Idle;
			std::string m_path;
			Evidence m_entry{};
		};
	} // namespace Internal
} // namespace PineDebug::Entry
