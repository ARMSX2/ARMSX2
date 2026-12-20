// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Host/AudioStream.h"
#include "Host/OboeRecovery.h"
#include "IopThread/IopThreadVm.h"
#include "SPU2/spu2.h"

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/Error.h"

#include "oboe/Oboe.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace {
	// A late callback can wake the owner, but only the current stream's
	// signal is inspected. Oboe keeps this signal alive independently.
	std::atomic<bool> s_error_pending{false};
	// A wakeup hint only. The current owner checks its own deadline under the stream lock.
	using Clock = OboeRecovery::Clock;
	std::atomic<Clock::time_point> s_retry_at{};

	struct StreamError final : oboe::AudioStreamErrorCallback
	{
		std::atomic<oboe::Result> result{oboe::Result::OK};

		bool onError(oboe::AudioStream*, oboe::Result error) override
		{
			// Keep the first failure even if a disconnect follows the timeout.
			oboe::Result expected = oboe::Result::OK;
			if (result.compare_exchange_strong(expected, error, std::memory_order_release))
				s_error_pending.store(true, std::memory_order_release);
			return true; // The owner closes the stream.
		}
	};

	class OboeAudioStream final : public AudioStream, oboe::AudioStreamDataCallback
	{
	public:
		OboeAudioStream(u32 sample_rate, const AudioStreamParameters& parameters);
		~OboeAudioStream() override;

		void SetPaused(bool paused) override;

		bool Initialize(bool stretch_enabled);
		bool Open();
		bool Start();
		void Stop();
		void Close();

		oboe::DataCallbackResult onAudioReady(oboe::AudioStream* p_audioStream,
			void* p_audioData, int32_t p_numFrames) override;

	private:
		void HandleOutputError() override;
		void Recover();

		std::recursive_mutex m_lock;
		bool m_playing = false;
		OboeRecovery m_recovery;
		bool m_use_opensles = false;
		std::shared_ptr<StreamError> m_error;
		std::shared_ptr<oboe::AudioStream> m_stream;

		// Performance mode the stream is (re)opened with. Starts at LowLatency;
		// Initialize() downgrades it to None if the device refuses the fast path
		// (some Adreno/AAudio devices fail requestStart() with ErrorDisconnected
		// at boot). Reopening reuses the mode that worked.
		oboe::PerformanceMode m_perf_mode = oboe::PerformanceMode::LowLatency;
	};
} // namespace

oboe::DataCallbackResult OboeAudioStream::onAudioReady(oboe::AudioStream* p_audioStream,
	void* p_audioData, int32_t p_numFrames)
{
	// A disconnect retry is only successful once the device asks for audio.
	m_recovery.AudioReady();

	// ReadFrames() allocas up to the request size, so keep each read bounded.
	SampleType* out = static_cast<SampleType*>(p_audioData);
	for (u32 left = (out != nullptr) ? static_cast<u32>(p_numFrames) : 0; left > 0;)
	{
		const u32 frames = std::min<u32>(left, 2048);
		ReadFrames(out, frames);
		out += frames * m_output_channels;
		left -= frames;
	}
	return oboe::DataCallbackResult::Continue;
}

void AudioStream::PollOboeError()
{
	const auto retry_at = s_retry_at.load(std::memory_order_acquire);
	if (retry_at != Clock::time_point{} && Clock::now() >= retry_at)
		s_retry_at.store({}, std::memory_order_relaxed);
	else if (!s_error_pending.load(std::memory_order_acquire))
		return;
	s_error_pending.exchange(false, std::memory_order_acq_rel);

	// The IOP can replace the stream. Hold it before looking up the owner
	// or taking the stream lock, and keep it held while clearing the ring.
	IopThread::VmHold hold(IopThread::HoldKind::Emulation);
	if (AudioStream* stream = SPU2::GetOutputStream())
		stream->HandleOutputError();
}

void OboeAudioStream::HandleOutputError()
{
	const std::lock_guard<std::recursive_mutex> guard(m_lock);
	if (!m_paused && m_recovery.Due(Clock::now()))
	{
		Recover();
		return;
	}
	if (!m_stream || !m_error)
		return;
	const oboe::Result error = m_error->result.load(std::memory_order_acquire);
	if (error == oboe::Result::OK)
		return;

	Console.Error("(Oboe) ErrorCB %d", static_cast<int>(error));
	const bool fast_aaudio = m_stream->getAudioApi() == oboe::AudioApi::AAudio &&
		m_stream->getPerformanceMode() == oboe::PerformanceMode::LowLatency;
	Close();

	using Failure = OboeRecovery::Failure;
	const auto failure = error == oboe::Result::ErrorTimeout ? Failure::Timeout :
		error == oboe::Result::ErrorDisconnected ? Failure::Disconnect : Failure::Other;
	if (!m_recovery.Begin(failure))
	{
		Console.Error("(Oboe) No further automatic retry.");
		return;
	}
	if (failure == Failure::Timeout)
	{
		if (fast_aaudio && !m_parameters.android_recording_compatible && !m_parameters.android_use_opensles)
			m_use_opensles = true;
		Console.WriteLn("(Oboe) Timeout, retrying once on %s.", m_use_opensles ? "OpenSL ES" : "the selected route");
	}

	Recover();
}

void OboeAudioStream::Recover()
{
	m_recovery.Attempt([this] {
		EmptyBuffer();
		if (Open() && (m_paused || Start()))
			return true;
		Close();
		Console.Error("(Oboe) Audio recovery failed.");
		return false;
	});
	if (m_paused)
		m_recovery.Pause();
	else if (m_recovery.Deadline() != Clock::time_point{})
		s_retry_at.store(m_recovery.Deadline(), std::memory_order_release);
}

bool OboeAudioStream::Initialize(bool stretch_enabled)
{
	static constexpr const std::array<SampleReader, static_cast<size_t>(AudioExpansionMode::Count)> sample_readers = {{
		&StereoSampleReaderImpl,
		&SampleReaderImpl<AudioExpansionMode::StereoLFE,
			READ_CHANNEL_FRONT_LEFT, READ_CHANNEL_FRONT_RIGHT, READ_CHANNEL_LFE>,
		&SampleReaderImpl<AudioExpansionMode::Quadraphonic,
			READ_CHANNEL_FRONT_LEFT, READ_CHANNEL_FRONT_RIGHT,
			READ_CHANNEL_REAR_LEFT, READ_CHANNEL_REAR_RIGHT>,
		&SampleReaderImpl<AudioExpansionMode::QuadraphonicLFE,
			READ_CHANNEL_FRONT_LEFT, READ_CHANNEL_FRONT_RIGHT, READ_CHANNEL_LFE,
			READ_CHANNEL_REAR_LEFT, READ_CHANNEL_REAR_RIGHT>,
		&SampleReaderImpl<AudioExpansionMode::Surround51,
			READ_CHANNEL_FRONT_LEFT, READ_CHANNEL_FRONT_RIGHT, READ_CHANNEL_FRONT_CENTER,
			READ_CHANNEL_LFE, READ_CHANNEL_REAR_LEFT, READ_CHANNEL_REAR_RIGHT>,
		&SampleReaderImpl<AudioExpansionMode::Surround71,
			READ_CHANNEL_FRONT_LEFT, READ_CHANNEL_FRONT_RIGHT, READ_CHANNEL_FRONT_CENTER,
			READ_CHANNEL_LFE, READ_CHANNEL_SIDE_LEFT, READ_CHANNEL_SIDE_RIGHT,
			READ_CHANNEL_REAR_LEFT, READ_CHANNEL_REAR_RIGHT>,
	}};
	BaseInitialize(sample_readers[static_cast<size_t>(m_parameters.expansion_mode)], stretch_enabled);

	// Resilient open: some devices (seen on Adreno/AAudio) refuse a low-latency /
	// fast-path output stream at boot and fail requestStart() with
	// ErrorDisconnected — the audio device was reclaimed the instant we tried to
	// start it. Rather than fall straight to permanent silent null output, retry,
	// and if the fast path keeps failing drop to the most compatible
	// PerformanceMode::None (shared slow-path) stream before giving up.
	static constexpr oboe::PerformanceMode kModes[] = {
		oboe::PerformanceMode::LowLatency,
		oboe::PerformanceMode::None,
	};
	// Recording compatible: start at None. LowLatency lets AAudio take Qualcomm's MMAP fast
	// path, which writes past the mixer that AudioPlaybackCapture taps: the game is audible on
	// the device and missing from a screen recording, with no error anywhere, and whether MMAP
	// is granted varies per run. None keeps the stream on the mixer, which is capturable.
	if (m_parameters.android_recording_compatible)
		Console.WriteLn("(Oboe) Recording compatible: opening with performance mode None.");
	for (const oboe::PerformanceMode mode : kModes)
	{
		if (mode == oboe::PerformanceMode::LowLatency && m_parameters.android_recording_compatible)
			continue;
		m_perf_mode = mode;
		for (int attempt = 0; attempt < 2; attempt++)
		{
			if (Open() && Start())
			{
				if (mode != oboe::PerformanceMode::LowLatency || attempt != 0)
					Console.WriteLn("(Oboe) Audio stream opened with performance mode %d (attempt %d).",
						static_cast<int>(mode), attempt);
				return true;
			}
			// Open() failed, or Open() succeeded but Start() failed: tear the
			// half-open stream down before the next attempt / mode, then pause
			// briefly to let a transient device-reclaim settle.
			Close();
			std::this_thread::sleep_for(std::chrono::milliseconds(60));
		}
		Console.Warning("(Oboe) performance mode %d failed; trying a more compatible mode...",
			static_cast<int>(mode));
	}
	Console.Error("(Oboe) All open/start attempts failed; audio will be silent.");
	return false;
}

bool OboeAudioStream::Open()
{
	const std::lock_guard<std::recursive_mutex> guard(m_lock);

	oboe::AudioStreamBuilder builder;
	builder.setDirection(oboe::Direction::Output);
	builder.setPerformanceMode(m_perf_mode);
	// Opt-in legacy OpenSL ES output. AAudio's low-latency fast path is the one
	// Android silently reclaims when the stream sits idle (e.g. the in-game pause
	// menu), which then forces a full Close/Open stream rebuild on resume — the
	// ~1s hitch users see toggling fast-forward through the menu, and the cause of
	// audio dying a few seconds into a pause (#333). OpenSL ES is a higher-latency
	// buffer-queue path Android does NOT aggressively reclaim, so pause→resume
	// stays a cheap requestPause/requestStart with no rebuild. Off by default; the
	// trade is a little more output latency.
	if (m_parameters.android_use_opensles || m_use_opensles)
		builder.setAudioApi(oboe::AudioApi::OpenSLES);
	builder.setSharingMode(oboe::SharingMode::Shared);
	builder.setFormat(oboe::AudioFormat::Float);
	builder.setSampleRate(m_sample_rate);
	builder.setChannelCount(m_output_channels);
	builder.setDeviceId(oboe::kUnspecified);
	// No fixed callback size: Oboe's block adapter would drain 2048 frames (~43 ms) from a ring
	// that targets 50 ms in one go, and Bluetooth routes pull in irregular bursts, so two such
	// drains close together run the ring dry. Native bursts drain it as the device consumes.
	builder.setBufferCapacityInFrames(2048 * 2);
	builder.setDataCallback(this);
	m_error = std::make_shared<StreamError>();
	builder.setErrorCallback(m_error);

	Console.WriteLn("(Oboe) Opening stream...");
	oboe::Result result = builder.openStream(m_stream);
	if (result != oboe::Result::OK)
	{
		Console.Error("(Oboe) openStream() failed: %d", result);
		return false;
	}
	// ReadFrames() writes m_output_channels samples per frame into the callback buffer.
	if (m_stream->getChannelCount() != m_output_channels)
	{
		Console.Error("(Oboe) Stream opened with %d channels, need %d", m_stream->getChannelCount(), static_cast<int>(m_output_channels));
		m_stream->close();
		m_stream.reset();
		return false;
	}
	return true;
}

bool OboeAudioStream::Start()
{
	const std::lock_guard<std::recursive_mutex> guard(m_lock);
	if (m_playing)
		return true;
	// No stream after a reopen whose Open() failed. The resume path below rebuilds it.
	if (!m_stream)
		return false;

	Console.WriteLn("(Oboe) Starting stream...");

	oboe::Result result = m_stream->requestStart();
	if (result != oboe::Result::OK)
	{
		Console.Error("(Oboe) requestStart() failed: %d", result);
		return false;
	}
	m_playing = true;
	return true;
}

void OboeAudioStream::Stop()
{
	const std::lock_guard<std::recursive_mutex> guard(m_lock);
	if (!m_playing)
		return;

	Console.WriteLn("(Oboe) Stopping stream...");

	oboe::Result result = m_stream->requestStop();
	if (result != oboe::Result::OK)
		Console.Error("(Oboe) requestStop() failed: %d", result);

	m_playing = false;
}

void OboeAudioStream::Close()
{
	const std::lock_guard<std::recursive_mutex> guard(m_lock);
	Console.WriteLn("(Oboe) Closing stream...");
	if (m_playing)
		Stop();
	if (m_stream)
	{
		m_stream->close();
		m_stream.reset();
	}
	m_error.reset();
}

void OboeAudioStream::SetPaused(bool paused)
{
	const std::lock_guard<std::recursive_mutex> guard(m_lock);
	using Action = OboeRecovery::PauseAction;
	const Action action = OboeRecovery::OnSetPaused(m_paused, paused, m_stream != nullptr);
	if (action == Action::None)
		return;

	// Resume may run before PollOboeError. Let the replacement start
	// instead of issuing a start on the failed stream.
	if (!paused && m_error && m_error->result.load(std::memory_order_acquire) != oboe::Result::OK)
	{
		m_paused = false;
		return;
	}

	if (action == Action::Pause)
	{
		m_recovery.Pause();
		if (m_stream)
		{
			oboe::Result result = m_stream->requestPause();
			if (result != oboe::Result::OK)
			{
				// Stop it instead: left running it plays silence and keeps the device awake. Start()
				// restarts a stopped stream the same as a paused one.
				Console.Error("(Oboe) requestPause() failed: %d, stopping instead", result);
				result = m_stream->requestStop();
				if (result != oboe::Result::OK)
					Console.Error("(Oboe) requestStop() failed: %d", result);
			}
		}
		// Mark not-playing even if requestPause() failed, so the paused/
		// playing bookkeeping can't desync and strand a later resume.
		m_playing = false;
	}
	else
	{
		// Always issue requestStart on resume, even after a failed pause.
		m_playing = false;
		if (!Start())
		{
			// requestStart() failing here means the OS took the device away while we
			// were parked: Android reclaims an idle low-latency stream after a few
			// seconds, so just sitting in the in-game menu (issue #333) — or
			// backgrounding, or a call/BT switch — left audio dead for the rest of
			// the session. A paused stream never runs its data callback, so onError()
			// CANNOT fire for this; the resume is the only place that can notice.
			Console.Error(action == Action::Rebuild ? "(Oboe) No output stream on resume; reopening it..." :
													  "(Oboe) requestStart() on resume failed; reopening stream...");
			Close();
			if (Open() && Start())
			{
				// A quick retry still pending would open a second stream over this one.
				m_recovery.Pause();
			}
			else
			{
				Close();
				Console.Error("(Oboe) Failed to reopen the stream on resume.");
			}
		}
	}
	m_paused = paused;
}

OboeAudioStream::OboeAudioStream(u32 sample_rate, const AudioStreamParameters& parameters)
	: AudioStream(sample_rate, parameters)
{
}

OboeAudioStream::~OboeAudioStream()
{
	Close();
}

std::unique_ptr<AudioStream> AudioStream::CreateOboeAudioStream(u32 sample_rate,
	const AudioStreamParameters& parameters, bool stretch_enabled, Error* error)
{
	std::unique_ptr<OboeAudioStream> stream = std::make_unique<OboeAudioStream>(sample_rate, parameters);
	if (!stream->Initialize(stretch_enabled))
		stream.reset();
	return stream;
}
