// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The SingStar adapter has a microphone for each player. A save state remembers which of them were there when it was
// made, and it can be loaded with others plugged in.

#include "SaveState.h"
#include "StateWrapper.h"
#include "USB/qemu-usb/qusb.h"
#include "USB/usb-mic/audiodev.h"
#include "USB/usb-mic/usb-mic.h"

#include "common/MemorySettingsInterface.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#ifdef PCSX2_RECOMPILER_TESTS
namespace
{
	constexpr s16 kVoiceA = 3000;
	constexpr s16 kVoiceB = 9000;
	constexpr s16 kRight = 500; // what a stereo microphone hears louder on the right

	// Hears one level all the time.
	class SteadyMicrophone final : public AudioDevice
	{
	public:
		SteadyMicrophone(u32 channels, s16 voice)
			: AudioDevice(AUDIODIR_SOURCE, channels)
			, m_voice(voice)
		{
		}

		uint32_t GetBuffer(int16_t* buff, uint32_t frames) override
		{
			for (u32 i = 0; i < frames * mChannels; i++)
				buff[i] = static_cast<s16>(m_voice + (i % mChannels) * kRight);
			return frames;
		}
		uint32_t SetBuffer(int16_t*, uint32_t frames) override { return frames; }
		bool GetFrames(uint32_t* size) override
		{
			*size = 1000;
			return true;
		}
		void SetResampling(int) override {}
		bool Start() override { return true; }
		void Stop() override {}

	private:
		s16 m_voice;
	};

	struct PluggedIn
	{
		const char* player1;
		const char* player2;
		// What the game hears in each channel, and which of the state's two volumes it hears that at.
		std::array<s16, 2> voices;
		std::array<int, 2> volumes;
		MicMode mode;
	};

	constexpr PluggedIn kPluggedIn[] = {
		{"A", "B", {kVoiceA, kVoiceB}, {0, 1}, MIC_MODE_SEPARATE},
		{"A", "", {kVoiceA, 0}, {0, 0}, MIC_MODE_SINGLE},
		{"", "B", {0, kVoiceB}, {0, 0}, MIC_MODE_SINGLE},
		{"A", "A", {kVoiceA, kVoiceA + kRight}, {0, 0}, MIC_MODE_SHARED}, // one for both
	};

	USBDevice* Plug(const usb_mic::MicrophoneDevice& type, const PluggedIn& plugged)
	{
		AudioDevice::SetCreateDeviceForTests(
			[](AudioDir, u32 channels, const std::string& name) -> std::unique_ptr<AudioDevice> {
				return std::make_unique<SteadyMicrophone>(channels, name == "A" ? kVoiceA : kVoiceB);
			});
		MemorySettingsInterface settings;
		settings.SetStringValue("USB1", "singstar_player1_device_name", plugged.player1);
		settings.SetStringValue("USB1", "singstar_player2_device_name", plugged.player2);
		USBDevice* const device = type.CreateDevice(settings, 0, usb_mic::MIC_SINGSTAR);
		AudioDevice::SetCreateDeviceForTests(nullptr);
		return device;
	}

	// The adapter's part of a save state, field by field, as every version has written it.
	std::vector<u8> State(MicMode mode, std::array<u8, 2> volumes)
	{
		StateWrapper::VectorMemoryStream stream;
		StateWrapper writer(&stream, StateWrapper::Mode::Write, g_SaveVersion);
		s32 interface_setting = 2; // both channels
		u32 saved_mode = mode;
		s8 altset = 0;
		bool mute = false;
		std::array<u32, 2> rates = {48000, 48000};
		std::array<u8, 2> low_half_of_first_rate = {48000 & 0xff, 48000 >> 8}; // written twice
		writer.DoMarker("SINGSTARMICState");
		writer.Do(&interface_setting);
		writer.Do(&saved_mode);
		writer.Do(&altset);
		writer.Do(&mute);
		writer.DoPODArray(volumes.data(), volumes.size());
		writer.DoPODArray(low_half_of_first_rate.data(), low_half_of_first_rate.size());
		writer.DoPODArray(rates.data(), rates.size());
		return stream.GetBuffer();
	}

	bool Load(const usb_mic::MicrophoneDevice& type, USBDevice* device, const std::vector<u8>& state)
	{
		StateWrapper::ReadOnlyMemoryStream stream(state.data(), static_cast<u32>(state.size()));
		StateWrapper reader(&stream, StateWrapper::Mode::Read, g_SaveVersion);
		return type.Freeze(device, reader) && stream.GetPosition() == state.size();
	}

	std::vector<u8> Save(const usb_mic::MicrophoneDevice& type, USBDevice* device)
	{
		StateWrapper::VectorMemoryStream stream;
		StateWrapper writer(&stream, StateWrapper::Mode::Write, g_SaveVersion);
		return type.Freeze(device, writer) ? stream.GetBuffer() : std::vector<u8>();
	}

	// One packet: 1 ms of both channels. False when a sample is not `expected`.
	bool Hears(USBDevice* device, std::array<s16, 2> expected)
	{
		std::array<s16, 48 * 2> samples;
		USBPacket packet = {};
		packet.pid = USB_TOKEN_IN;
		packet.buffer_ptr = reinterpret_cast<u8*>(samples.data());
		packet.buffer_size = sizeof(samples);
		device->klass.handle_data(device, &packet);
		if (packet.status != USB_RET_SUCCESS || packet.actual_length != sizeof(samples))
		{
			std::fprintf(stderr, "a packet of %d bytes, status %d\n", packet.actual_length, packet.status);
			return false;
		}
		for (size_t i = 0; i < samples.size(); i++)
		{
			if (samples[i] != expected[i % 2])
			{
				std::fprintf(stderr, "channel %zu hears %d, not %d\n", i % 2, samples[i], expected[i % 2]);
				return false;
			}
		}
		return true;
	}

	// Whether the game hears the microphones in `plugged`, at the state's volumes, after a load of a state saved in `mode`.
	// A state saved then has the mode of these microphones.
	bool HearsAfterLoad(const PluggedIn& plugged, MicMode mode)
	{
		constexpr std::array<u8, 2> volumes = {200, 100};
		std::array<s16, 2> expected;
		for (size_t i = 0; i < expected.size(); i++)
			expected[i] = static_cast<s16>(plugged.voices[i] * volumes[plugged.volumes[i]] / 255);

		const usb_mic::MicrophoneDevice type;
		USBDevice* const device = Plug(type, plugged);
		if (!device || !Load(type, device, State(mode, volumes)))
		{
			std::fprintf(stderr, "%s\n", device ? "the state does not load" : "no device");
			return false;
		}
		if (Save(type, device) != State(plugged.mode, volumes))
		{
			std::fprintf(stderr, "the state saved after it is another\n");
			return false;
		}
		const bool hears = Hears(device, expected);
		device->klass.unrealize(device);
		return hears;
	}
} // namespace

// Each load is in a child process, because a game that listens to a microphone that is not there crashes.
TEST(UsbMicrophone, ALoadedStateListensToTheMicrophonesThatArePluggedIn)
{
	GTEST_FLAG_SET(death_test_style, "threadsafe");
	for (const PluggedIn& plugged : kPluggedIn)
	{
		for (const MicMode saved_in : {MIC_MODE_SINGLE, MIC_MODE_SEPARATE, MIC_MODE_SHARED})
		{
			EXPECT_EXIT(std::_Exit(HearsAfterLoad(plugged, saved_in) ? 0 : 1), ::testing::ExitedWithCode(0), "")
				<< "microphones '" << plugged.player1 << "' and '" << plugged.player2 << "', saved in mode " << saved_in;
		}
	}
}
#endif
