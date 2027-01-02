// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "KotlinUI.h"
#include "KotlinBridge.h"
#include "platforms/android/app/src/main/cpp/game_panels.h"

#include "pcsx2/Config.h"
#include "pcsx2/Catalog/Json.h"
#include "pcsx2/GameList.h"
#include "pcsx2/GS.h"
#include "pcsx2/GS/GSHostOverlay.h"
#include "pcsx2/GS/Renderers/Common/GSDevice.h"
#include "pcsx2/Host.h"
#include "pcsx2/INISettingsInterface.h"
#include "pcsx2/ImGui/FullscreenUI.h"
#include "pcsx2/ImGui/ImGuiManager.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/Input/SDLInputSource.h"
#include "pcsx2/MTGS.h"
#include "pcsx2/SIO/Pad/Pad.h"
#include "pcsx2/USB/USB.h"
#include "pcsx2/VMManager.h"

#include "common/Console.h"
#include "common/FPControl.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/StringUtil.h"
#include "common/Threading.h"
#include "common/Timer.h"

#include "IconsFontAwesome.h"
#include "fmt/format.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <mutex>
#include <pthread.h>
#include <sys/mman.h>
#include <utility>
#include <vector>

namespace
{
	/// HostBridge's static methods, in the order of CONTRACT below.
	enum Method : u32
	{
		RUN,
		GPU_INIT,
		GPU_DRAW,
		GPU_SHUTDOWN,
		SOFTWARE_DRAW,
		ON_PRESENTED,
		ON_RESIZE,
		ON_KEY,
		ON_AXES,
		ON_POINTER,
		ON_TEXT,
		ON_DEVICE,
		OPEN_PAUSE_MENU,
		SAVE_STATE_AND_EXIT,
		RESUME_FAILED,
		ADOPT_GAME,
		REQUEST_EXIT,
		PANEL,
		NUM_METHODS,
	};

	struct MethodName
	{
		const char* name;
		const char* signature;
	};

	constexpr MethodName METHODS[NUM_METHODS] = {
		{"run", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;IIFZLjava/lang/String;)V"},
		{"gpuInit", "(JJJJIJJI)Z"},
		{"gpuDraw", "(JIIII)I"},
		{"gpuShutdown", "(Z)V"},
		{"softwareDraw", "(Ljava/nio/ByteBuffer;III)Z"},
		{"onPresented", "(J)V"},
		{"onResize", "(IIF)V"},
		{"onKey", "(IIIIZI)V"},
		{"onAxes", "(IFFFFFFFF)V"},
		{"onPointer", "(IIFFZIF)V"},
		{"onText", "(Ljava/lang/String;)V"},
		{"onDevice", "(ILjava/lang/String;IIZZ)V"},
		{"openPauseMenu", "()V"},
		{"saveStateAndExit", "()V"},
		{"resumeFailed", "()V"},
		{"adoptGame", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Z)V"},
		{"requestExit", "()V"},
		{"panel", "(ZFFZ)[I"},
	};

	/// Compose recurses deeply when it lays out.
	constexpr u32 UI_THREAD_STACK_SIZE = 8 * 1024 * 1024;

	Threading::Thread s_ui_thread;
	bool s_available = false;
	// Set before the UI thread starts. The answer is delivered on the CPU thread.
	std::string s_resume_state;
	std::optional<bool> s_resume_answer;
	std::atomic<KotlinUI::WindowActions> s_window_actions{};
	std::atomic<bool> s_started{false};
	// CPU thread. A direct launch queues the first action until adoptGame has been posted.
	std::optional<Method> s_pending_action;
	bool s_accept_actions = false;

	std::mutex s_state_lock;
	std::condition_variable s_state_cv;
	/// Guarded by s_state_lock.
	bool s_stop = false;
	bool s_run_returned = false;
	JavaVM* s_vm = nullptr;
	jclass s_bridge = nullptr;
	jmethodID s_methods[NUM_METHODS] = {};
	/// Everything above is set, so upcalls can be made. Java is never shut down: that would wait for every
	/// thread of the app, and the process is about to end anyway.
	std::atomic<bool> s_ready{false};

	std::atomic<float> s_refresh_rate{60.0f};

	/// A native thread's attachment to Java, which has to end before the thread does.
	struct Attachment
	{
		JNIEnv* env = nullptr;

		~Attachment()
		{
			if (env)
				s_vm->DetachCurrentThread();
		}
	};

	/// The calling thread's environment, or null while Java does not run. Threads stay attached, as daemons.
	JNIEnv* GetEnv()
	{
		if (!s_ready.load(std::memory_order_acquire))
			return nullptr;

		JNIEnv* env = nullptr;
		if (s_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_8) == JNI_OK)
			return env;

		char name[16] = {};
		pthread_getname_np(pthread_self(), name, sizeof(name));
		JavaVMAttachArgs args = {JNI_VERSION_1_8, name, nullptr};
		static thread_local Attachment attachment;
		if (s_vm->AttachCurrentThreadAsDaemon(reinterpret_cast<void**>(&attachment.env), &args) != JNI_OK)
			return nullptr;
		return attachment.env;
	}

	std::string FromJava(JNIEnv* env, jstring str)
	{
		std::string out;
		if (!str)
			return out;

		// Not GetStringUTFChars: Java's own UTF-8 differs from the real one outside the basic plane.
		const jsize length = env->GetStringLength(str);
		std::vector<jchar> chars(static_cast<size_t>(length));
		env->GetStringRegion(str, 0, length, chars.data());
		out.reserve(chars.size());
		for (size_t i = 0; i < chars.size(); i++)
		{
			char32_t ch = chars[i];
			if (ch >= 0xD800 && ch < 0xDC00 && (i + 1) < chars.size() && chars[i + 1] >= 0xDC00 && chars[i + 1] < 0xE000)
				ch = 0x10000 + ((ch - 0xD800) << 10) + (chars[++i] - 0xDC00);
			StringUtil::EncodeAndAppendUTF8(out, ch);
		}
		return out;
	}

	jstring ToJava(JNIEnv* env, std::string_view str)
	{
		std::vector<jchar> chars;
		chars.reserve(str.size());
		for (size_t pos = 0; pos < str.size();)
		{
			char32_t ch;
			pos += std::max<size_t>(StringUtil::DecodeUTF8(str, pos, &ch), 1);
			if (ch >= 0x10000)
			{
				chars.push_back(static_cast<jchar>(0xD800 + ((ch - 0x10000) >> 10)));
				chars.push_back(static_cast<jchar>(0xDC00 + ((ch - 0x10000) & 0x3FF)));
			}
			else
			{
				chars.push_back(static_cast<jchar>(ch));
			}
		}
		return env->NewString(chars.data(), static_cast<jsize>(chars.size()));
	}

	/// Logs a pending Java exception with its stack and clears it. True if there was one.
	bool TakeException(JNIEnv* env, const char* where)
	{
		if (!env->ExceptionCheck())
			return false;
		Console.ErrorFmt("Kotlin UI: exception in {}", where);
		env->ExceptionDescribe();
		env->ExceptionClear();
		return true;
	}

	/// Makes one upcall: `call` gets the environment, with room for a few local references that are freed
	/// afterwards. The CPU thread's floating point mode is the guest's, which Java must not see.
	template <typename Result, typename Call>
	Result Upcall(Method method, Result failed, const Call& call)
	{
		JNIEnv* const env = GetEnv();
		if (!env)
			return failed;

		FPControlRegisterBackup fpcr(FPControlRegister::GetDefault());
		if (env->PushLocalFrame(16) != 0)
		{
			env->ExceptionClear();
			return failed;
		}
		Result result = call(env, s_methods[method]);
		if (TakeException(env, METHODS[method].name))
			result = failed;
		env->PopLocalFrame(nullptr);
		return result;
	}

	template <typename... Args>
	void UpcallVoid(Method method, Args... args)
	{
		Upcall(method, false, [&](JNIEnv* env, jmethodID id) {
			env->CallStaticVoidMethod(s_bridge, id, args...);
			return true;
		});
	}

	class OverlayClient final : public GSHostOverlay::Client
	{
	public:
		bool CreateGPU(const GSHostOverlay::VulkanDevice& device) override
		{
			return Upcall(GPU_INIT, false, [&](JNIEnv* env, jmethodID id) {
				return env->CallStaticBooleanMethod(s_bridge, id, static_cast<jlong>(device.instance),
						   static_cast<jlong>(device.physical_device), static_cast<jlong>(device.device),
						   static_cast<jlong>(device.queue), static_cast<jint>(device.queue_family),
						   static_cast<jlong>(device.get_instance_proc_addr), static_cast<jlong>(device.get_device_proc_addr),
						   static_cast<jint>(device.api_version)) == JNI_TRUE;
			});
		}

		GSHostOverlay::DrawResult DrawGPU(u64 image, u32 vk_format, u32 vk_usage, u32 width, u32 height) override
		{
			NoteSize(width, height);
			const jint result = Upcall(GPU_DRAW, static_cast<jint>(-1), [&](JNIEnv* env, jmethodID id) {
				return env->CallStaticIntMethod(s_bridge, id, static_cast<jlong>(image), static_cast<jint>(vk_format),
					static_cast<jint>(vk_usage), static_cast<jint>(width), static_cast<jint>(height));
			});
			return (result > 0) ? GSHostOverlay::DrawResult::Drawn :
								  ((result == 0) ? GSHostOverlay::DrawResult::Unchanged : GSHostOverlay::DrawResult::Failed);
		}

		void DestroyGPU(bool device_lost) override
		{
			UpcallVoid(GPU_SHUTDOWN, static_cast<jboolean>(device_lost));
		}

		bool DrawSoftware(u8* pixels, u32 width, u32 height, u32 stride) override
		{
			NoteSize(width, height);
			return Upcall(SOFTWARE_DRAW, false, [&](JNIEnv* env, jmethodID id) {
				const jobject buffer = env->NewDirectByteBuffer(pixels, static_cast<jlong>(stride) * height);
				return buffer && env->CallStaticBooleanMethod(s_bridge, id, buffer, static_cast<jint>(width),
									 static_cast<jint>(height), static_cast<jint>(stride)) == JNI_TRUE;
			});
		}

		void OnPresented() override
		{
			UpcallVoid(ON_PRESENTED, static_cast<jlong>(Common::Timer::GetCurrentValue()));
		}

	private:
		void NoteSize(u32 width, u32 height)
		{
			const float refresh_rate = s_refresh_rate.load(std::memory_order_relaxed);
			if (m_width == width && m_height == height && m_refresh_rate == refresh_rate)
				return;

			m_width = width;
			m_height = height;
			m_refresh_rate = refresh_rate;
			UpcallVoid(ON_RESIZE, static_cast<jint>(width), static_cast<jint>(height), static_cast<jfloat>(refresh_rate));
		}

		u32 m_width = 0;
		u32 m_height = 0;
		float m_refresh_rate = 0.0f;
	};

	OverlayClient s_overlay_client;

	std::string UIDirectory()
	{
		return Path::Combine(EmuFolders::AppRoot, "ui");
	}

	std::string NativeImagePath()
	{
		return Path::Combine(UIDirectory(), "libui.so");
	}

	/// Creates the Java VM on the calling thread and looks up HostBridge.
	JNIEnv* CreateJava(const std::string& ui)
	{
		// Not closed again: a process cannot unload Java.
		void* const lib = dlopen(NativeImagePath().c_str(), RTLD_NOW | RTLD_GLOBAL);
		if (!lib)
		{
			Console.ErrorFmt("Kotlin UI: {}", dlerror());
			return nullptr;
		}

		const auto create = reinterpret_cast<jint (*)(JavaVM**, void**, void*)>(dlsym(lib, "JNI_CreateJavaVM"));
		if (!create)
		{
			Console.ErrorFmt("Kotlin UI: {}", dlerror());
			return nullptr;
		}

		std::string skia = "-Dskiko.library.path=" + Path::Combine(ui, "native");
		JavaVMOption options[] = {{const_cast<char*>("-Xmx192m"), nullptr}, {skia.data(), nullptr}};

		JavaVMInitArgs args = {};
		args.version = JNI_VERSION_1_8;
		args.nOptions = static_cast<jint>(std::size(options));
		args.options = options;
		args.ignoreUnrecognized = JNI_FALSE;

		JNIEnv* env = nullptr;
		if (const jint result = create(&s_vm, reinterpret_cast<void**>(&env), &args); result != JNI_OK)
		{
			Console.ErrorFmt("Kotlin UI: Java did not start (error {}).", result);
			return nullptr;
		}

		const jclass local = env->FindClass("com/armsx2/linux/HostBridge");
		if (!local)
		{
			TakeException(env, "HostBridge");
			return nullptr;
		}
		s_bridge = static_cast<jclass>(env->NewGlobalRef(local));
		for (u32 i = 0; i < NUM_METHODS; i++)
		{
			s_methods[i] = env->GetStaticMethodID(s_bridge, METHODS[i].name, METHODS[i].signature);
			if (!s_methods[i])
			{
				TakeException(env, METHODS[i].name);
				return nullptr;
			}
		}

		if (const jclass native_app = env->FindClass("kr/co/iefriends/pcsx2/NativeApp"))
			KotlinBridge::Bind(env, static_cast<jclass>(env->NewGlobalRef(native_app)));
		return TakeException(env, "NativeApp") ? nullptr : env;
	}

	/// There is no Kotlin UI, or none any more. Has Big Picture take over.
	void FallBackToBigPicture()
	{
		Host::RunOnCPUThread([]() {
			GSHostOverlay::SetPauseMenuHandler(nullptr);
			GSHostOverlay::Unregister();
			s_started.store(false, std::memory_order_release);
			s_accept_actions = false;
			const auto pending = std::exchange(s_pending_action, std::nullopt);
			if (pending == SAVE_STATE_AND_EXIT)
			{
				Host::AddOSDMessage("Could not open the UI to save the game.", 5.0f);
			}
			else if (pending == OPEN_PAUSE_MENU)
			{
				FullscreenUI::OpenPauseMenu();
			}
			else if (!VMManager::HasValidVM() && MTGS::IsOpen())
			{
				MTGS::SetRunIdle(true);
				MTGS::RunOnGSThread([]() {
					if (ImGuiManager::InitializeFullscreenUI())
						FullscreenUI::ReturnToMainWindow();
				});
			}
		});
	}

	bool RunUI(bool library, u32 width, u32 height, const std::string& path, const std::string& serial, const std::string& title)
	{
		const Common::Timer timer;
		const std::string ui = UIDirectory();
		JNIEnv* const env = CreateJava(ui);
		if (!env)
			return false;
		Console.WriteLnFmt("Kotlin UI: Java started in {:.0f} ms.", timer.GetTimeMilliseconds());

		s_ready.store(true, std::memory_order_release);
		GSHostOverlay::Register(&s_overlay_client);

		// These can arrive before `run` has got anywhere. HostBridge only queues them.
		if (!library)
			UpcallVoid(ADOPT_GAME, ToJava(env, path), ToJava(env, serial), ToJava(env, title),
				static_cast<jboolean>(KotlinBridge::UsesExternalLauncher()));
		Host::RunOnCPUThread([]() {
			KotlinUI::Input::SendDevices();
			s_accept_actions = true;
			if (const auto pending = std::exchange(s_pending_action, std::nullopt); pending && VMManager::HasValidVM())
				UpcallVoid(*pending);
		});

		{
			std::lock_guard lock(s_state_lock);
			if (s_stop)
				return true;
		}

		env->CallStaticVoidMethod(s_bridge, s_methods[RUN], ToJava(env, EmuFolders::DataRoot),
			ToJava(env, EmuFolders::Resources), ToJava(env, ui), static_cast<jint>(width), static_cast<jint>(height),
			static_cast<jfloat>(s_refresh_rate.load(std::memory_order_relaxed)), static_cast<jboolean>(library),
			ToJava(env, s_resume_state));
		return !TakeException(env, "run");
	}

	void UIThreadMain(bool library, u32 width, u32 height, const std::string& path, const std::string& serial, const std::string& title)
	{
		Threading::SetNameOfCurrentThread("KotlinUI");

		const bool ok = RunUI(library, width, height, path, serial, title);

		bool stopping;
		{
			std::lock_guard lock(s_state_lock);
			s_run_returned = true;
			stopping = s_stop;
		}
		s_state_cv.notify_all();

		if (!stopping)
		{
			if (ok)
				Host::RequestExitApplication(false);
			else
				FallBackToBigPicture();
		}
		if (s_vm)
			s_vm->DetachCurrentThread();
	}
} // namespace

void KotlinUI::Detect(bool legacy_requested)
{
	s_available = !legacy_requested && FileSystem::FileExists(NativeImagePath().c_str());
}

bool KotlinUI::IsAvailable()
{
	return s_available;
}

void KotlinUI::PrefetchLibrary()
{
#ifdef MADV_POPULATE_READ
	if (!IsAvailable())
		return;

	for (const auto& path : {NativeImagePath(), Path::Combine(UIDirectory(), "native/libskiko-linux-arm64.so")})
	{
		const auto file = FileSystem::MapBinaryFileForRead(path.c_str());
		if (file.empty())
			continue;
		// The loader reads the ELF header on every launch. Skip populating a warm image.
		void* const data = const_cast<u8*>(file.data());
		unsigned char resident = 0;
		if (mincore(data, 1, &resident) == 0 && !(resident & 1))
			madvise(data, file.size(), MADV_POPULATE_READ);
		FileSystem::UnmapFile(file);
	}
#endif
}

void KotlinUI::InstallHooks(WindowActions actions)
{
	s_window_actions.store(actions);
	Input::Install();
	GSHostOverlay::SetPauseMenuHandler([]() { Host::RunOnCPUThread(&KotlinUI::OpenPauseMenu); });
}

bool KotlinUI::Panel::Current() const
{
	return !pixels.empty() && GamePanelHost::IsCurrentFrame(generation, scene);
}

void KotlinUI::Panel::Presented(bool visible) const
{
	GamePanelHost::Presented(generation, scene, visible && Current() ? items : 0);
}

bool KotlinUI::Panel::Update(bool connected, float x, float y, bool held)
{
	const bool changed = Upcall(PANEL, false, [&](JNIEnv* env, jmethodID id) {
		const auto data = static_cast<jintArray>(env->CallStaticObjectMethod(s_bridge, id, connected, x, y, held));
		if (!data)
			return false;
		if (env->GetArrayLength(data) != 3 + WIDTH * HEIGHT)
		{
			pixels.clear();
			return false;
		}
		jint tag[3];
		env->GetIntArrayRegion(data, 0, 3, tag);
		generation = static_cast<u32>(tag[0]);
		scene = tag[1];
		items = static_cast<u32>(tag[2]);
		pixels.resize(WIDTH * HEIGHT);
		env->GetIntArrayRegion(data, 3, WIDTH * HEIGHT, reinterpret_cast<jint*>(pixels.data()));
		return true;
	});
	if (!connected || !Current())
		pixels.clear();
	return changed && !pixels.empty();
}

bool KotlinUI::IsStarted()
{
	return s_started.load(std::memory_order_acquire);
}

bool KotlinUI::HasRun()
{
	return s_ui_thread.Joinable();
}

void KotlinUI::Start(bool library, std::string resume_state)
{
	if (s_started.exchange(true) || s_ui_thread.Joinable())
		return;

	u32 width = 0, height = 0;
	MTGS::RunOnGSThread([&width, &height]() {
		const GSVector2i size = g_gs_device->GetPresentationSize();
		width = static_cast<u32>(size.x);
		height = static_cast<u32>(size.y);
		if (const float rate = g_gs_device->GetWindowInfo().surface_refresh_rate; rate > 0.0f)
			s_refresh_rate.store(rate, std::memory_order_relaxed);
	});
	MTGS::WaitGS(false);

	s_resume_state = std::move(resume_state);
	s_ui_thread.SetStackSize(UI_THREAD_STACK_SIZE);
	s_ui_thread.Start([library, width, height, path = VMManager::GetDiscPath(), serial = VMManager::GetDiscSerial(),
						  title = VMManager::GetTitle(false)]() { UIThreadMain(library, width, height, path, serial, title); });
}

void KotlinUI::StartForPanel()
{
	if (HasRun() || !VMManager::HasValidVM() || !MTGS::IsOpen() || !IsAvailable())
		return;

	// FilePrefs stores a type tag followed by the value. Read the same switch without
	// starting the UI or keeping another copy in the host settings.
	const auto path = Path::Combine(EmuFolders::DataRoot, "ui/ARMSX2.json");
	const auto text = FileSystem::ReadFileToString(path.c_str());
	rapidjson::Document doc;
	if (!text || !Catalog::ParseJson(*text, &doc) || !doc.IsObject())
		return;
	const auto pref = doc.FindMember("secondScreen.enabled");
	if (pref == doc.MemberEnd())
		return;
	const auto& value = pref->value;
	if (value.IsArray() && value.Size() == 2 && value[0] == "b" && value[1].IsTrue())
		Start(false);
}

std::optional<bool> KotlinUI::TakeResumeAnswer()
{
	return std::exchange(s_resume_answer, std::nullopt);
}

void KotlinUI::ResumeFailed()
{
	UpcallVoid(RESUME_FAILED);
}

void KotlinUI::AdoptGame()
{
	Upcall(ADOPT_GAME, false, [](JNIEnv* env, jmethodID id) {
		env->CallStaticVoidMethod(s_bridge, id, ToJava(env, VMManager::GetDiscPath()),
			ToJava(env, VMManager::GetDiscSerial()), ToJava(env, VMManager::GetTitle(false)),
			static_cast<jboolean>(KotlinBridge::UsesExternalLauncher()));
		return true;
	});
}

void KotlinUI::Stop()
{
	if (!s_ui_thread.Joinable())
		return;

	{
		std::lock_guard lock(s_state_lock);
		s_stop = true;
	}
	UpcallVoid(REQUEST_EXIT);

	constexpr std::chrono::seconds limit(5);
	std::unique_lock lock(s_state_lock);
	if (!s_state_cv.wait_for(lock, limit, []() { return s_run_returned; }))
		Console.ErrorFmt("Kotlin UI: the UI thread did not end in {} seconds.", limit.count());
}

void KotlinUI::PollInput()
{
	Input::Poll();
}

void KotlinUI::NoteRefreshRate(float refresh_rate)
{
	if (refresh_rate > 0.0f)
		s_refresh_rate.store(refresh_rate, std::memory_order_relaxed);
}

static void RequestGameAction(Method action)
{
	if (!VMManager::HasValidVM() || s_pending_action)
		return;

	if (s_accept_actions)
	{
		UpcallVoid(action);
		return;
	}

	s_pending_action = action;
	if (action == OPEN_PAUSE_MENU)
		Host::AddIconOSDMessage("KotlinUIStart", ICON_FA_BARS, TRANSLATE_STR("KotlinUI", "Opening the menu..."), 3.0f);
	KotlinUI::Start(false);
}

void KotlinUI::OpenPauseMenu()
{
	RequestGameAction(OPEN_PAUSE_MENU);
}

void KotlinUI::SaveStateAndExit()
{
	RequestGameAction(SAVE_STATE_AND_EXIT);
}

void KotlinUI::OnVMPaused()
{
	FPControlRegisterBackup fpcr(FPControlRegister::GetDefault());
	GetEnv();
	KotlinBridge::OnVMPaused();
}

void KotlinUI::OnVMResumed()
{
	FPControlRegisterBackup fpcr(FPControlRegister::GetDefault());
	GetEnv();
	KotlinBridge::OnVMResumed();
}

void KotlinUI::OnStateLoaded()
{
	FPControlRegisterBackup fpcr(FPControlRegister::GetDefault());
	if (JNIEnv* env = GetEnv())
		KotlinBridge::OnStateLoaded(env);
}

void KotlinUI::OnGameChanged(const std::string& title, const std::string& elf_override, const std::string& disc_path,
	const std::string& disc_serial, u32 disc_crc, u32 current_crc)
{
	// The app's own notices, which a game from the command line gets too. Without the UI's files this is the
	// plain SDL program, which has none.
	if (!IsAvailable())
		return;

	FPControlRegisterBackup fpcr(FPControlRegister::GetDefault());
	GetEnv();
	KotlinBridge::OnGameChanged(title, elf_override, disc_path, disc_serial, disc_crc, current_crc);
}

void KotlinUI::SendKey(int device_id, int source, int key_code, int scan_code, bool down, int repeat)
{
	UpcallVoid(ON_KEY, static_cast<jint>(device_id), static_cast<jint>(source), static_cast<jint>(key_code),
		static_cast<jint>(scan_code), static_cast<jboolean>(down), static_cast<jint>(repeat));
}

void KotlinUI::SendAxes(int device_id, const float (&axes)[6])
{
	// SDL has the d-pad as buttons, so the hat stays at rest.
	UpcallVoid(ON_AXES, static_cast<jint>(device_id), axes[0], axes[1], axes[2], axes[3], axes[4], axes[5], 0.0f, 0.0f);
}

void KotlinUI::SendPointer(int action, int id, float x, float y, bool touch, int buttons, float scroll_y)
{
	UpcallVoid(ON_POINTER, static_cast<jint>(action), static_cast<jint>(id), x, y, static_cast<jboolean>(touch),
		static_cast<jint>(buttons), scroll_y);
}

void KotlinUI::SendText(const char* text)
{
	Upcall(ON_TEXT, false, [text](JNIEnv* env, jmethodID id) {
		env->CallStaticVoidMethod(s_bridge, id, ToJava(env, text));
		return true;
	});
}

void KotlinUI::SendDevice(int device_id, const std::string& name, int vendor, int product, bool nintendo, bool connected)
{
	Upcall(ON_DEVICE, false, [&](JNIEnv* env, jmethodID id) {
		env->CallStaticVoidMethod(s_bridge, id, static_cast<jint>(device_id), ToJava(env, name), static_cast<jint>(vendor),
			static_cast<jint>(product), static_cast<jboolean>(nintendo), static_cast<jboolean>(connected));
		return true;
	});
}

//////////////////////////////////////////////////////////////////////////
// HostBridge's native methods
//////////////////////////////////////////////////////////////////////////

extern "C" {

// System.loadLibrary("emucore") finds this in the program itself and then looks for the native functions there.
JNIEXPORT jint JNICALL JNI_OnLoad_emucore(JavaVM*, void*)
{
	return JNI_VERSION_1_8;
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_setVisible(JNIEnv*, jclass, jboolean visible, jboolean opaque)
{
	const bool was_visible = GSHostOverlay::IsVisible();
	GSHostOverlay::SetVisible(visible == JNI_TRUE, opaque == JNI_TRUE);
	if (was_visible != (visible == JNI_TRUE))
		Host::RunOnCPUThread([]() { KotlinUI::Input::OnVisibilityChanged(GSHostOverlay::IsVisible()); });
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_invalidate(JNIEnv*, jclass)
{
	if (GSHostOverlay::IsVisible())
		GSHostOverlay::RequestPresent();
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_setBaseSetting(
	JNIEnv* env, jclass, jstring j_section, jstring j_key, jstring j_type, jstring j_value)
{
	const std::string section = FromJava(env, j_section);
	const std::string key = FromJava(env, j_key);
	const std::string type = FromJava(env, j_type);
	if (!j_value)
	{
		Host::RemoveBaseSettingValue(section.c_str(), key.c_str());
		return;
	}

	const std::string value = FromJava(env, j_value);
	if (type == "bool")
	{
		Host::SetBaseBoolSettingValue(section.c_str(), key.c_str(), value == "true" || value == "1");
		return;
	}
	if (type == "int")
	{
		if (const std::optional<s32> number = StringUtil::FromChars<s32>(value))
		{
			Host::SetBaseIntSettingValue(section.c_str(), key.c_str(), number.value());
			return;
		}
	}
	else if (type == "float")
	{
		if (const std::optional<float> number = StringUtil::FromChars<float>(value))
		{
			Host::SetBaseFloatSettingValue(section.c_str(), key.c_str(), number.value());
			return;
		}
	}
	else if (type == "string")
	{
		Host::SetBaseStringSettingValue(section.c_str(), key.c_str(), value.c_str());
		return;
	}
	else if (type == "list")
	{
		std::vector<std::string> items;
		for (const std::string_view item : StringUtil::SplitString(value, '\n', true))
			items.emplace_back(item);
		Host::SetBaseStringListSettingValue(section.c_str(), key.c_str(), items);
		return;
	}
	Console.ErrorFmt("Kotlin UI: {}/{} = '{}' is not a {}, not written.", section, key, value, type);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_commitBaseSettings(JNIEnv*, jclass)
{
	Host::CommitBaseSettingChanges();
	Host::RunOnCPUThread([]() { VMManager::ApplySettings(); });
}

static jobjectArray StringArray(JNIEnv* env, const std::vector<std::string>& items)
{
	const jobjectArray array = env->NewObjectArray(static_cast<jsize>(items.size()), env->FindClass("java/lang/String"), nullptr);
	for (size_t i = 0; array && i < items.size(); i++)
	{
		const jstring str = ToJava(env, items[i]);
		env->SetObjectArrayElement(array, static_cast<jsize>(i), str);
		env->DeleteLocalRef(str);
	}
	return array;
}

JNIEXPORT jobjectArray JNICALL Java_com_armsx2_linux_HostBridge_getPlayHistory(JNIEnv* env, jclass)
{
	std::vector<std::string> items;
	GameList::EnumeratePlayedTime([&items](const std::string& serial, std::time_t total, std::time_t last) {
		items.push_back(serial);
		items.push_back(std::to_string(total));
		items.push_back(std::to_string(last));
	});
	return StringArray(env, items);
}

JNIEXPORT jobjectArray JNICALL Java_com_armsx2_linux_HostBridge_getInputProfiles(JNIEnv* env, jclass)
{
	return StringArray(env, Pad::GetInputProfileNames());
}

static bool ValidProfileName(const std::string& name)
{
	return !name.empty() && name != "." && name != ".." && name != "Shared" &&
		name.find_first_of("/\\\r\n") == std::string::npos && name.find('\0') == std::string::npos;
}

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_HostBridge_saveInputProfile(
	JNIEnv* env, jclass, jstring j_name, jboolean overwrite)
{
	const std::string name = FromJava(env, j_name);
	if (!ValidProfileName(name))
		return false;

	INISettingsInterface profile(VMManager::GetInputProfilePath(name));
	const bool exists = !FileSystem::FileIsAbsent(profile.GetFileName().c_str());
	if (exists != (overwrite == JNI_TRUE) || !profile.LoadForEdit())
		return false;
	{
		auto lock = Host::GetSettingsLock();
		const auto* base = Host::Internal::GetBaseSettingsLayer();
		Pad::CopyConfiguration(&profile, *base, true, true, false);
		USB::CopyConfiguration(&profile, *base, true, true);
	}
	if (!profile.Save())
		return false;
	Host::RunOnCPUThread([]() {
		if (VMManager::HasValidVM())
			VMManager::ReloadGameSettings();
	});
	return true;
}

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_HostBridge_loadInputProfile(JNIEnv* env, jclass, jstring j_name)
{
	const std::string name = FromJava(env, j_name);
	if (!ValidProfileName(name))
		return false;

	INISettingsInterface profile(VMManager::GetInputProfilePath(name));
	if (!profile.LoadForEdit())
		return false;
	const auto sections = profile.GetSectionNames();
	if (std::none_of(sections.begin(), sections.end(), [](const std::string& section) {
			return section == "Pad" || section == "InputSources" || section == "USB1" || section == "USB2" ||
				(section.size() == 4 && section.starts_with("Pad") && section[3] >= '1' && section[3] <= '8');
		}))
		return false;
	{
		auto lock = Host::GetSettingsLock();
		auto* base = Host::Internal::GetBaseSettingsLayer();
		Pad::CopyConfiguration(base, profile, true, true, false);
		USB::CopyConfiguration(base, profile, true, true);
	}
	Host::CommitBaseSettingChanges();
	Host::RunOnCPUThread([]() { VMManager::ApplySettings(); });
	return true;
}

JNIEXPORT jstring JNICALL Java_com_armsx2_linux_HostBridge_keyboardName(JNIEnv* env, jclass, jint scan)
{
	return ToJava(env, InputManager::ConvertHostKeyboardCodeToString(scan).value_or(""));
}

JNIEXPORT jobjectArray JNICALL Java_com_armsx2_linux_HostBridge_getMappingDevices(JNIEnv* env, jclass)
{
	std::vector<std::string> devices;
	Host::RunOnCPUThread([&devices]() {
		for (const auto& [id, label] : InputManager::EnumerateDevices())
		{
			if (id.starts_with("SDL-") && !InputManager::GetGenericBindingMapping(id).empty())
				devices.insert(devices.end(), {id, label});
		}
	}, true);
	return StringArray(env, devices);
}

JNIEXPORT jobjectArray JNICALL Java_com_armsx2_linux_HostBridge_getVibrationMotors(JNIEnv* env, jclass)
{
	std::vector<std::string> motors;
	Host::RunOnCPUThread([&motors]() {
		for (const auto key : InputManager::EnumerateMotors())
		{
			std::string name = InputManager::ConvertInputBindingKeyToString(InputBindingInfo::Type::Motor, key);
			if (!name.empty())
				motors.push_back(std::move(name));
		}
	}, true);
	return StringArray(env, motors);
}

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_HostBridge_testRumble(JNIEnv* env, jclass, jstring large, jstring small)
{
	const std::string large_binding = FromJava(env, large);
	const std::string small_binding = FromJava(env, small);
	bool sent = false;
	Host::RunOnCPUThread([&]() {
		auto* source = static_cast<SDLInputSource*>(InputManager::GetInputSourceInterface(InputSourceType::SDL));
		if (source)
			sent = source->TestRumble(large_binding, small_binding);
	}, true);
	return sent;
}

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_HostBridge_mapController(JNIEnv* env, jclass, jint port, jstring j_device)
{
	const std::string device = FromJava(env, j_device);
	if (static_cast<u32>(port) >= Pad::NUM_CONTROLLER_PORTS || !device.starts_with("SDL-"))
		return false;

	bool mapped = false;
	Host::RunOnCPUThread([&]() {
		// The controller may have disconnected while the picker was open.
		auto mapping = InputManager::GetGenericBindingMapping(device);
		if (mapping.empty())
			return;
		{
			auto lock = Host::GetSettingsLock();
			auto* base = Host::Internal::GetBaseSettingsLayer();
			const std::string section = Pad::GetConfigSection(port);
			const auto previous = base->GetKeyValueList(section.c_str());
			if (!Pad::MapControllerWithPauseMenu(*base, port, std::move(mapping)))
			{
				base->SetKeyValueList(section.c_str(), previous);
				return;
			}
		}
		Host::CommitBaseSettingChanges();
		VMManager::ApplySettings();
		mapped = true;
	}, true);
	return mapped;
}

JNIEXPORT jobjectArray JNICALL Java_com_armsx2_linux_HostBridge_getInputOptions(JNIEnv* env, jclass)
{
	// Triples of group, settings key and label. Use the same binding names as the active core.
	std::vector<std::string> items;
	for (const auto& [type, label] : Pad::GetControllerTypeNames())
	{
		items.insert(items.end(), {"Controller", type, label});
		const Pad::ControllerInfo* info = Pad::GetControllerInfoByName(type);
		for (const InputBindingInfo& binding : info->bindings)
		{
			if (!binding.name || !binding.display_name)
				continue;
			if (binding.bind_type == InputBindingInfo::Type::Motor)
				items.insert(items.end(), {std::string(type) + ".motors", binding.name, binding.display_name});
			else if (binding.bind_type == InputBindingInfo::Type::Button || binding.bind_type == InputBindingInfo::Type::HalfAxis)
				items.insert(items.end(), {type, binding.name, binding.display_name});
		}
	}
	// Hosts can share a profile. Filter the editor and search without changing the bindings.
	const auto actions = s_window_actions.load();
	for (const HotkeyInfo* key : InputManager::GetHotkeyList())
	{
		const std::string_view name(key->name);
		if ((!actions.toggle_fullscreen && name == "ToggleFullscreen") ||
			(!actions.mouse_lock && name == "ToggleMouseLock"))
			continue;
		items.insert(items.end(), {"Hotkeys", key->name, key->display_name});
	}
	return StringArray(env, items);
}

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_HostBridge_regionalCircleConfirm(JNIEnv*, jclass)
{
	return FullscreenUI::RegionalCircleConfirm();
}

JNIEXPORT jobjectArray JNICALL Java_com_armsx2_linux_HostBridge_getBaseSettings(JNIEnv* env, jclass)
{
	std::vector<std::string> items;
	{
		auto lock = Host::GetSettingsLock();
		const auto* const base = static_cast<const INISettingsInterface*>(Host::Internal::GetBaseSettingsLayer());
		for (const std::string& section : base->GetSectionNames())
		{
			// One entry per value, so a list repeats its key.
			for (const auto& [key, value] : base->GetKeyValueList(section.c_str()))
			{
				items.push_back(section);
				items.push_back(key);
				items.push_back(value);
			}
		}
	}

	return StringArray(env, items);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_osdMessage(JNIEnv* env, jclass, jstring j_text, jfloat seconds)
{
	// One key: a new message takes the place of the last.
	Host::AddKeyedOSDMessage("KotlinUI", FromJava(env, j_text), seconds);
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_answerResume(JNIEnv*, jclass, jboolean load)
{
	Host::RunOnCPUThread([load]() { s_resume_answer = (load == JNI_TRUE); });
}

JNIEXPORT jboolean JNICALL Java_com_armsx2_linux_HostBridge_hasDesktop(JNIEnv*, jclass)
{
	return s_window_actions.load().desktop ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_returnToDesktop(JNIEnv*, jclass)
{
	Host::RunOnCPUThread([]() {
		if (s_window_actions.load().desktop && VMManager::GetState() == VMState::Shutdown)
			Host::RequestExitBigPicture();
	});
}

JNIEXPORT void JNICALL Java_com_armsx2_linux_HostBridge_exitApp(JNIEnv*, jclass)
{
	Host::RequestExitApplication(false);
}

} // extern "C"
