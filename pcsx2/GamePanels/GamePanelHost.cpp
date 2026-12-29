// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "PrecompiledHeader.h"

#include "GamePanels/GamePanelHost.h"

#include "Achievements.h"
#include "CDVD/IsoFileFormats.h"
#include "GS/GS.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "Host.h"
#include "MTGS.h"
#include "MemoryTypes.h"
#include "VMManager.h"

#include "common/Console.h"
#include "common/Error.h"
#include "common/StringUtil.h"
#include "common/Timer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace GamePanels::Host
{
	namespace
	{
		constexpr std::chrono::milliseconds SAMPLE_INTERVAL{50};
		constexpr std::chrono::seconds COPY_TIMEOUT{3};
		constexpr u32 SECTOR_SIZE = 2048;
		constexpr u32 SECTOR_DATA = 24;

		Game s_game = Game::None;
		u32 s_program = 0;
		std::string s_unknown;
		std::atomic<bool> s_active{false};
		std::atomic<bool> s_restore_once{false};
		std::atomic<u64> s_cancel_token{0};
		std::atomic<u32> s_generation{1};
		std::atomic<bool> s_sample_wanted{false};
		std::mutex s_frame_mutex;
		Frame s_frame{};
		std::atomic<s32> s_scene{0};

		std::atomic<u32> s_drawn_items{0};
		OwnDisplay s_own_display;

		struct CopyRequest
		{
			std::vector<Snapshot> shots;
			std::string disc_path;
			double held_up = 0;
			std::mutex mutex;
			std::condition_variable cv;
			bool finished = false;
			bool ok = false;

			void Complete(bool result)
			{
				{
					std::lock_guard lock(mutex);
					ok = result;
					finished = true;
				}
				cv.notify_all();
			}

			bool Wait(std::chrono::seconds timeout, u64 token)
			{
				const auto deadline = std::chrono::steady_clock::now() + timeout;
				std::unique_lock lock(mutex);
				while (!finished)
				{
					if (s_cancel_token.load(std::memory_order_acquire) != token)
						return false;
					if (cv.wait_until(lock, std::min(deadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(50))) ==
					    std::cv_status::timeout)
					{
						if (std::chrono::steady_clock::now() >= deadline)
							return false;
					}
				}
				return ok && s_cancel_token.load(std::memory_order_acquire) == token;
			}
		};

		bool IsCurrent(u32 generation, s32 scene, u64 token)
		{
			return generation == s_generation.load() && scene == s_scene.load() &&
			       s_cancel_token.load(std::memory_order_acquire) == token;
		}

		void CopyTextures(const std::shared_ptr<CopyRequest>& request, Game game, u32 generation, s32 scene, u64 token)
		{
			if (!IsCurrent(generation, scene, token) || game != s_game || !VMManager::HasValidVM() || !eeMem ||
				Achievements::IsHardcoreModeActive())
			{
				request->Complete(false);
				return;
			}
			request->disc_path = VMManager::GetDiscPath();
			const Common::Timer timer;
			CaptureMain(request->shots, eeMem->Main);
			request->held_up = timer.GetTimeMilliseconds();
			if (!NeedsGraphicsMemory(request->shots))
			{
				request->Complete(true);
				return;
			}
			if (!MTGS::IsOpen())
			{
				request->Complete(false);
				return;
			}
			MTGS::RunOnGSThread([request, generation, scene, token]() {
				const bool current = IsCurrent(generation, scene, token) && g_gs_renderer;
				if (current)
				{
					GSDrainBackQueue();
					CaptureGraphics(request->shots, {g_gs_renderer->m_mem.vm8(), GSLocalMemory::m_vmsize});
				}
				request->Complete(current);
			});
		}
	} // namespace

	void SetActive(bool active)
	{
		const bool was_active = s_active.exchange(active, std::memory_order_acq_rel);
		if (!active)
		{
			s_drawn_items.store(0, std::memory_order_relaxed);
			s_sample_wanted.store(false, std::memory_order_relaxed);
			s_cancel_token.fetch_add(1, std::memory_order_acq_rel);
			if (was_active)
				s_restore_once.store(true, std::memory_order_release);
		}
		else
		{
			s_restore_once.store(false, std::memory_order_release);
		}
	}

	bool IsActive()
	{
		return s_active.load(std::memory_order_acquire);
	}

	void CancelLoads()
	{
		s_cancel_token.fetch_add(1, std::memory_order_acq_rel);
	}

	void OnGameChanged(std::string_view elf_override, std::string_view disc_serial, u32 current_crc)
	{
		Game game = elf_override.empty() ? Identify(disc_serial, current_crc) : Game::None;
		const bool unknown = elf_override.empty() && game == Game::None;
		if (unknown && current_crc != 0 && current_crc == s_program && disc_serial == s_unknown)
			game = s_game;
		if (s_active.load(std::memory_order_acquire) && game != s_game && current_crc != 0 && current_crc == s_program && eeMem)
			s_own_display.PutBack(s_game, eeMem->Main);
		s_own_display = {};
		s_game = game;
		s_program = current_crc;
		s_unknown = unknown ? std::string(disc_serial) : std::string();
		s_generation++;
	}

	void OnStateLoading()
	{
		s_generation++;
	}

	void OnStateLoaded()
	{
		if (s_active.load(std::memory_order_acquire))
			s_own_display.OnStateLoaded();
	}

	void OnStateSaving()
	{
		if ((s_active.load(std::memory_order_acquire) || s_restore_once.load(std::memory_order_acquire)) && eeMem)
			s_own_display.PutBack(s_game, eeMem->Main);
	}

	void OnVMDestroyed()
	{
		s_game = Game::None;
		s_program = 0;
		s_unknown.clear();
		s_drawn_items.store(0, std::memory_order_relaxed);
		s_sample_wanted.store(false, std::memory_order_relaxed);
		s_restore_once.store(false, std::memory_order_release);
		s_cancel_token.fetch_add(1, std::memory_order_acq_rel);
		s_generation++;
		s_own_display = {};
	}

	void Update()
	{
		if (!s_active.load(std::memory_order_acquire))
		{
			if (s_restore_once.exchange(false, std::memory_order_acq_rel) &&
				s_game != Game::None && eeMem && VMManager::HasValidVM() && VMManager::Internal::HasBootedELF())
			{
				s_own_display.Update(s_game, eeMem->Main, 0, Achievements::IsHardcoreModeActive());
			}
			return;
		}

		if (s_game != Game::None && eeMem && VMManager::HasValidVM() && VMManager::Internal::HasBootedELF())
			s_own_display.Update(s_game, eeMem->Main, s_drawn_items.load(std::memory_order_relaxed), Achievements::IsHardcoreModeActive());

		if (!s_sample_wanted.load(std::memory_order_relaxed))
			return;

		static std::chrono::steady_clock::time_point s_next;
		const auto now = std::chrono::steady_clock::now();
		if (now < s_next)
			return;
		s_next = now + SAMPLE_INTERVAL;

		if (VMManager::GetState() != VMState::Running || !VMManager::Internal::HasBootedELF() || !eeMem)
			return;

		if (s_game == Game::None && !s_unknown.empty())
		{
			s_game = IdentifyCopy(s_unknown, eeMem->Main);
			if (s_game != Game::None)
				Console.WriteLn("Second screen: this is an altered copy of a supported disc, %s", s_unknown.c_str());
		}

		Frame frame = Sample(s_game, eeMem->Main, Achievements::IsHardcoreModeActive(), s_scene.load());
		frame[Generation] = static_cast<s32>(s_generation.load());
		if (std::unique_lock lock(s_frame_mutex, std::try_to_lock); lock.owns_lock())
		{
			s_frame = frame;
			if (frame[Valid])
				s_scene.store(frame[Scene]);
			s_sample_wanted.store(false, std::memory_order_relaxed);
		}
	}

	void Read(Frame& output)
	{
		Frame frame;
		{
			std::lock_guard lock(s_frame_mutex);
			frame = s_frame;
		}
		if (static_cast<u32>(frame[Generation]) != s_generation.load())
			frame = {};
		s_sample_wanted.store(true, std::memory_order_relaxed);
		output = frame;
	}

	void SetDrawnItems(u32 items)
	{
		s_drawn_items.store(items, std::memory_order_relaxed);
	}

	Parts LoadPictures(Game game, u32 generation, s32 scene, Parts wanted_parts, const Publish& publish)
	{
		const Parts wanted = wanted_parts & AllParts(game);
		if (!wanted)
			return 0;

		const Common::Timer timer;
		const u64 token = s_cancel_token.load(std::memory_order_acquire);
		const auto request = std::make_shared<CopyRequest>();
		request->shots = TexturesInMemory(game, wanted);
		::Host::RunOnCPUThread([request, game, generation, scene, token]() { CopyTextures(request, game, generation, scene, token); });
		if (!request->Wait(COPY_TIMEOUT, token))
			return wanted;

		const Publish checked_publish = [&](const char* name, int width, int height, int tile, const std::vector<u32>& pixels) {
			if (!IsCurrent(generation, scene, token))
				return false;
			if (pixels.empty() && (!width || height))
				return true;
			return publish(name, width, height, tile, pixels);
		};

		Parts published = 0;
		if ((wanted & (DISC_PART | LASTING_PART)) && !StringUtil::EndsWithNoCase(request->disc_path, ".gz"))
		{
			InputIsoFile image;
			Error error;
			if (!request->disc_path.empty() && image.Open(request->disc_path, &error, true))
			{
				const SectorReader read = [&](u32 sector, std::span<u8> dest) {
					std::array<u8, CD_FRAMESIZE_RAW + SECTOR_DATA> buffer;
					for (; !dest.empty(); sector++)
					{
						if (!IsCurrent(generation, scene, token) || sector >= image.GetBlockCount() ||
							image.ReadSync(buffer.data(), sector) < static_cast<int>(SECTOR_SIZE))
							return false;
						const size_t size = std::min<size_t>(SECTOR_SIZE, dest.size());
						std::memcpy(dest.data(), &buffer[SECTOR_DATA], size);
						dest = dest.subspan(size);
					}
					return true;
				};
				for (const Parts part : {DISC_PART, LASTING_PART})
				{
					if ((wanted & part) && PublishDisc(game, read, checked_publish, scene, part))
						published |= part;
				}
			}
		}

		published |= PublishTextures(request->shots, checked_publish);
		if (published || (wanted & (DISC_PART | LASTING_PART)))
		{
			Console.WriteLn("Second screen: pictures %x of %x loaded for %d in %.0f ms, %.2f ms of it on the emulator thread",
				published, wanted, static_cast<int>(game), timer.GetTimeMilliseconds(), request->held_up);
		}
		return wanted & ~published;
	}
} // namespace GamePanels::Host
