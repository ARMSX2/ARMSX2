// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Three kinds of thread meet here. The emulator thread owns main memory and s_game and does all the reading of both.
// The graphics thread copies textures out of GS memory. The app's threads ask: its UI thread takes the last sample
// (read), and a worker of its own loads pictures (load), which waits for the two copies and then decodes them itself.
// Every sample and every request carries the generation it belongs to, and one from an older generation is dropped.

#include "PrecompiledHeader.h"

#include "game_panels.h"

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"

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

#include <jni.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

using namespace GamePanels;

namespace
{
	constexpr std::chrono::milliseconds SAMPLE_INTERVAL{50};
	constexpr std::chrono::seconds COPY_TIMEOUT{3};
	constexpr u32 SECTOR_SIZE = 2048;
	// InputIsoFile puts a sector's user data here, whatever the image's own sector size.
	constexpr u32 SECTOR_DATA = 24;

	Game s_game = Game::None; // emulator thread only
	u32 s_program = 0; // the checksum of the program that runs, or 0 for none; emulator thread only
	// The serial of the disc if its program has no panel by its checksum. It may be an altered copy of one that has.
	std::string s_unknown; // emulator thread only
	std::atomic<u32> s_generation{1};
	std::atomic<bool> s_sample_wanted{false};
	std::mutex s_frame_mutex;
	Frame s_frame{};
	std::atomic<s32> s_scene{0}; // of the last sample that had gauges

	std::atomic<u32> s_drawn_items{0}; // a bit for each Item that the gauges on the second screen draw now
	u32 s_presented_generation = 0; // under s_frame_mutex, zero for Android's untagged draws
	s32 s_presented_scene = 0;
	OwnDisplay s_own_display; // emulator thread only

	struct CopyRequest
	{
		std::vector<Snapshot> shots;
		std::string disc_path;
		double held_up = 0; // how long the emulator thread took, in milliseconds
		std::promise<bool> done;
	};

	/// Whether pictures are still wanted for the scene that they were asked for in.
	bool IsCurrent(u32 generation, s32 scene)
	{
		return generation == s_generation.load() && scene == s_scene.load();
	}

	/// Emulator thread. Copies what is in main memory and has the graphics thread copy the rest.
	void CopyTextures(const std::shared_ptr<CopyRequest>& request, Game game, u32 generation, s32 scene)
	{
		if (!IsCurrent(generation, scene) || game != s_game || !VMManager::HasValidVM() || !eeMem ||
			Achievements::IsHardcoreModeActive())
		{
			request->done.set_value(false);
			return;
		}
		request->disc_path = VMManager::GetDiscPath();
		const Common::Timer timer;
		CaptureMain(request->shots, eeMem->Main);
		request->held_up = timer.GetTimeMilliseconds();
		if (!NeedsGraphicsMemory(request->shots))
		{
			request->done.set_value(true);
			return;
		}
		if (!MTGS::IsOpen())
		{
			request->done.set_value(false);
			return;
		}
		MTGS::RunOnGSThread([request, generation, scene]() {
			const bool current = IsCurrent(generation, scene) && g_gs_renderer;
			if (current)
			{
				// Transfers still queued for the back thread write to this memory. This copies what the GS memory
				// holds in main memory anyway; nothing is read back from the GPU.
				GSDrainBackQueue();
				CaptureGraphics(request->shots, {g_gs_renderer->m_mem.vm8(), GSLocalMemory::m_vmsize});
			}
			request->done.set_value(current);
		});
	}
} // namespace

bool GamePanelHost::IsCurrentFrame(u32 generation, s32 scene)
{
	return IsCurrent(generation, scene);
}

void GamePanelHost::Presented(u32 generation, s32 scene, u32 items)
{
	std::lock_guard lock(s_frame_mutex);
	if (items && !IsCurrent(generation, scene))
		return;
	s_presented_generation = generation;
	s_presented_scene = scene;
	s_drawn_items.store(items);
}

void GamePanelHost::OnGameChanged(std::string_view elf_override, std::string_view disc_serial, u32 current_crc)
{
	// By the program that runs. It need not be the one that the disc starts with, which in True Crime: New York City only starts
	// the game's own.
	Game game = elf_override.empty() ? Identify(disc_serial, current_crc) : Game::None;
	const bool unknown = elf_override.empty() && game == Game::None;
	// The same program again, out of a state or from its start: what it is a copy of is known already.
	if (unknown && current_crc != 0 && current_crc == s_program && disc_serial == s_unknown)
		game = s_game;
	// With another disc in the drive, or none, the same program runs on without a panel. Otherwise there is a new program in
	// memory, or the same one from its start.
	if (game != s_game)
	{
		if (current_crc != 0 && current_crc == s_program && eeMem)
			s_own_display.PutBack(s_game, eeMem->Main);
		// An idle page can request disc art before the first valid sample sets the scene.
		s_scene.store(0);
	}
	s_own_display = {};
	s_game = game;
	s_program = current_crc;
	// Memory does not have this program yet when it is told of while a state is loaded, so Update looks.
	s_unknown = unknown ? disc_serial : std::string_view();
	s_generation++;
}

void GamePanelHost::OnStateLoading()
{
	s_generation++;
}

void GamePanelHost::OnStateLoaded()
{
	s_own_display.OnStateLoaded();
}

void GamePanelHost::OnStateSaving()
{
	if (eeMem)
		s_own_display.PutBack(s_game, eeMem->Main);
}

void GamePanelHost::OnVMDestroyed()
{
	s_drawn_items.store(0);
	s_sample_wanted.store(false, std::memory_order_relaxed);
	s_game = Game::None;
	s_scene.store(0);
	s_program = 0;
	s_unknown.clear();
	s_generation++;
	s_own_display = {};
}

void GamePanelHost::Update()
{
	// While a program is loaded, what is in memory is no longer the last one and not yet the next.
	u32 items = s_drawn_items.load();
#ifndef __ANDROID__
	if (items)
	{
		std::lock_guard lock(s_frame_mutex);
		items = IsCurrent(s_presented_generation, s_presented_scene) ? s_drawn_items.load() : 0;
	}
#endif
	if (s_game != Game::None && s_own_display.HasWork(items) && eeMem && VMManager::HasValidVM() && VMManager::Internal::HasBootedELF())
		s_own_display.Update(s_game, eeMem->Main, items, Achievements::IsHardcoreModeActive());

	if (!s_sample_wanted.load(std::memory_order_relaxed))
		return;
	static std::chrono::steady_clock::time_point s_next;
	const auto now = std::chrono::steady_clock::now();
	if (now < s_next)
		return;
	s_next = now + SAMPLE_INTERVAL;
	if (VMManager::GetState() != VMState::Running || !VMManager::Internal::HasBootedELF() || !eeMem)
		return;

	// Until it is one that is known: some programs unpack themselves first, or load the part that matters later.
	if (s_game == Game::None && !s_unknown.empty())
	{
		s_game = IdentifyCopy(s_unknown, eeMem->Main);
		if (s_game != Game::None)
			Console.WriteLn("Second screen: this is an altered copy of a supported disc, %s", s_unknown.c_str());
	}
	Frame frame = Sample(s_game, eeMem->Main, Achievements::IsHardcoreModeActive(), s_scene.load());
	frame[Generation] = static_cast<s32>(s_generation.load());
	// The app holds the lock only to copy a frame. If it does so right now, the next call has another chance.
	if (std::unique_lock lock(s_frame_mutex, std::try_to_lock); lock.owns_lock())
	{
		s_frame = frame;
		if (frame[Valid])
			s_scene.store(frame[Scene]);
		s_sample_wanted.store(false, std::memory_order_relaxed);
	}
}

// The names of the games that have a panel, in the order of the numbers that the frames and load() have for them.
extern "C" JNIEXPORT jobjectArray JNICALL Java_com_armsx2_gamepanel_GamePanelNative_games(JNIEnv* env, jobject)
{
	const std::span<const char* const> names = GameNames();
	const jclass string = env->FindClass("java/lang/String");
	const jobjectArray array = env->NewObjectArray(static_cast<jsize>(names.size()), string, nullptr);
	for (jsize i = 0; array && i < static_cast<jsize>(names.size()); i++)
	{
		const jstring name = env->NewStringUTF(names[i]);
		env->SetObjectArrayElement(array, i, name);
		env->DeleteLocalRef(name);
	}
	return array;
}

// Copies the last sample into `output` and asks for the next one. All zero when there is none of this generation.
extern "C" JNIEXPORT void JNICALL Java_com_armsx2_gamepanel_GamePanelNative_read(JNIEnv* env, jobject, jintArray output)
{
	Frame frame;
	{
		std::lock_guard lock(s_frame_mutex);
		frame = s_frame;
	}
	if (static_cast<u32>(frame[Generation]) != s_generation.load())
		frame = {};
	s_sample_wanted.store(true, std::memory_order_relaxed);
	if (env->GetArrayLength(output) >= static_cast<jsize>(frame.size()))
		env->SetIntArrayRegion(output, 0, static_cast<jsize>(frame.size()), frame.data());
}

// What the gauges on the second screen draw of the game's own display, a bit for each Item. The emulator thread takes
// these items off the game's screen where it can, and puts the others back.
extern "C" JNIEXPORT void JNICALL Java_com_armsx2_gamepanel_GamePanelNative_draws(JNIEnv*, jobject, jint items)
{
	s_drawn_items.store(static_cast<u32>(items));
}

// Loads the wanted parts of a game's pictures, handing each picture to receiver.accept() on this thread. Returns the
// wanted parts that are still missing. Called on a worker of the app's: it can wait for the emulator and read the disc.
// The load for the next scene does not wait for this one. So that the two do not share the disc for long, this one stops
// at the next sector or picture once a sample has another scene.
extern "C" JNIEXPORT jint JNICALL Java_com_armsx2_gamepanel_GamePanelNative_load(
	JNIEnv* env, jobject, jint id, jint generation_id, jint scene, jint wanted_parts, jobject receiver)
{
	const Game game = static_cast<Game>(id);
	const u32 generation = static_cast<u32>(generation_id);
	const Parts wanted = static_cast<Parts>(wanted_parts) & AllParts(game);
	if (!wanted)
		return 0;
	const Common::Timer timer;

	// Shared with the other threads, which may finish with it after this one has stopped waiting.
	const auto request = std::make_shared<CopyRequest>();
	request->shots = TexturesInMemory(game, wanted);
	std::future<bool> done = request->done.get_future();
	Host::RunOnCPUThread([request, game, generation, scene]() { CopyTextures(request, game, generation, scene); });
	if (done.wait_for(COPY_TIMEOUT) != std::future_status::ready || !done.get())
		return static_cast<jint>(wanted);

	const jmethodID accept = env->GetMethodID(env->GetObjectClass(receiver), "accept", "(Ljava/lang/String;III[I)V");
	if (!accept)
		return static_cast<jint>(wanted);
	const Publish publish = [&](const char* name, int width, int height, int tile, const std::vector<u32>& pixels) {
		if (!IsCurrent(generation, scene) || env->ExceptionCheck())
			return false;
		if (pixels.empty() && (!width || height)) // only asks whether to go on
			return true;
		const jstring j_name = env->NewStringUTF(name);
		const jintArray j_pixels = j_name ? env->NewIntArray(static_cast<jsize>(pixels.size())) : nullptr;
		if (j_pixels)
		{
			env->SetIntArrayRegion(j_pixels, 0, static_cast<jsize>(pixels.size()), reinterpret_cast<const jint*>(pixels.data()));
			env->CallVoidMethod(receiver, accept, j_name, width, height, tile, j_pixels);
			env->DeleteLocalRef(j_pixels);
		}
		if (j_name)
			env->DeleteLocalRef(j_name);
		return !env->ExceptionCheck();
	};

	Parts published = 0;
	// Opening a .gz image can mean reading all of it to make its index, and nothing can stop that.
	if ((wanted & (DISC_PART | LASTING_PART)) && !StringUtil::EndsWithNoCase(request->disc_path, ".gz"))
	{
		// A second reader of the image, because the emulated drive may be in the middle of a read with its own.
		InputIsoFile image;
		Error error;
		if (!request->disc_path.empty() && image.Open(request->disc_path, &error, true))
		{
			const SectorReader read = [&](u32 sector, std::span<u8> dest) {
				std::array<u8, CD_FRAMESIZE_RAW + SECTOR_DATA> buffer;
				for (; !dest.empty(); sector++)
				{
					if (!IsCurrent(generation, scene) || sector >= image.GetBlockCount() ||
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
				if ((wanted & part) && PublishDisc(game, read, publish, scene, part))
					published |= part;
			}
		}
	}
	published |= PublishTextures(request->shots, publish);
	if (published || (wanted & (DISC_PART | LASTING_PART)))
	{
		Console.WriteLn("Second screen: pictures %x of %x loaded for %d in %.0f ms, %.2f ms of it on the emulator thread", published,
			wanted, id, timer.GetTimeMilliseconds(), request->held_up);
	}
	return static_cast<jint>(wanted & ~published);
}
