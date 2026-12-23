// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A pad or a USB device is swapped, or closed with the VM, on the CPU thread. On Android the player's input
// comes in on a thread of its own, so the swap has to wait for an input that is inside the old device, and an
// input that comes later must find the new one or none.

#include "Host.h"
#include "SIO/Pad/Pad.h"
#include "SIO/Pad/PadDualshock2.h"
#include "StubHostTasks.h"
#include "USB/USB.h"
#include "USB/deviceproxy.h"
#include "USB/usb-pad/usb-trance-vibrator.h"

#include "common/MemorySettingsInterface.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <span>
#include <thread>
#include <vector>

namespace
{
	// Stops the input thread inside a device until the test lets it go.
	class Stop
	{
	public:
		void Here()
		{
			if (m_used.exchange(true))
				return;
			m_reached.set_value();
			m_go.get_future().wait();
		}
		void Reached() { m_reached.get_future().wait(); }
		void Go() { m_go.set_value(); }

	private:
		std::atomic<bool> m_used{false};
		std::promise<void> m_reached, m_go;
	};

	// Runs `input` until `stop`, then `swap`, which must not get through before the input does.
	void ExpectSwapWaitsForInput(Stop& stop, const std::function<void()>& input, const std::function<void()>& swap)
	{
		std::thread input_thread(input);
		stop.Reached();
		std::future<void> swapped = std::async(std::launch::async, swap);
		EXPECT_EQ(swapped.wait_for(std::chrono::milliseconds(200)), std::future_status::timeout)
			<< "the device was replaced with an input inside it";
		stop.Go();
		input_thread.join();
		swapped.wait();
	}

	class PadSwap : public testing::Test
	{
	protected:
		void SetUp() override
		{
			Pad::LoadConfig(MemorySettingsInterface{});
			ASSERT_EQ(Pad::GetPad(0)->GetType(), Pad::ControllerType::DualShock2);
			// The Analog button words a message about the light, which is where the input is stopped.
			StubHost::SetTranslationHook([this] { stop.Here(); });
		}

		void TearDown() override
		{
			StubHost::ClearTranslations();
			EmuConfig.Pad = saved;
			Pad::Shutdown();
		}

		static void PressAnalog() { Pad::SetControllerState(0, PadDualshock2::PAD_ANALOG, 1.0f); }

		const Pcsx2Config::PadOptions saved = EmuConfig.Pad;
		Stop stop;
	};
} // namespace

TEST_F(PadSwap, AChangeOfTypeWaitsForAPress)
{
	ExpectSwapWaitsForInput(stop, PressAnalog, [] {
		EmuConfig.Pad.Ports[0].Type = Pad::ControllerType::Guitar;
		Pad::LoadConfig(MemorySettingsInterface{});
	});
	EXPECT_EQ(Pad::GetPad(0)->GetType(), Pad::ControllerType::Guitar);
}

TEST_F(PadSwap, ClosingThePadsWaitsForAPress)
{
	ExpectSwapWaitsForInput(stop, PressAnalog, Pad::Shutdown);
	EXPECT_EQ(Pad::GetPad(0), nullptr);
	Pad::SetControllerState(0, PadDualshock2::PAD_CROSS, 1.0f); // finds no pad
}

namespace
{
	// A USB device that notes what it is told, and stops there when asked to.
	class NotingDevice final : public DeviceProxy
	{
	public:
		explicit NotingDevice(const char* name)
			: m_name(name)
		{
		}

		const char* Name() const override { return m_name; }
		const char* TypeName() const override { return m_name; }
		const char* IconName() const override { return ""; }
		USBDevice* CreateDevice(SettingsInterface& si, u32 port, u32 subtype) const override
		{
			USBDevice* const dev = usb_pad::TranceVibratorDevice().CreateDevice(si, port, subtype);
			free_device = dev->klass.unrealize;
			dev->klass.unrealize = [](USBDevice* gone) {
				USB::SetDeviceBindValue(0, 99, 1.0f); // a press while the device is taken apart finds none
				free_device(gone);
			};
			return dev;
		}
		std::span<const InputBindingInfo> Bindings(u32 subtype) const override
		{
			return (subtype < bindings.size()) ? bindings[subtype] : std::span<const InputBindingInfo>();
		}
		void SetBindingValue(USBDevice* dev, u32 bind, float value) const override
		{
			if (stop)
				stop->Here();
			pressed.push_back(bind);
		}

		std::vector<std::span<const InputBindingInfo>> bindings; // by subtype
		mutable std::vector<u32> pressed;
		Stop* stop = nullptr;
		static inline void (*free_device)(USBDevice*) = nullptr;

	private:
		const char* m_name;
	};

	class UsbSwap : public testing::Test
	{
	protected:
		void SetUp() override
		{
			StubHost::BaseSettings();
			USBinit();
			RegisterDevice::instance().Add(DEVTYPE_GUNCON2, gun = new NotingDevice("gun"));
			RegisterDevice::instance().Add(DEVTYPE_HIDKEYBOARD, keyboard = new NotingDevice("keyboard"));
			EmuConfig.USB = {};
			EmuConfig.USB.Ports[0].DeviceType = DEVTYPE_GUNCON2;
			ASSERT_TRUE(USBopen());
			open = true;
		}

		void TearDown() override
		{
			if (open)
				USBclose();
			USBshutdown();
			EmuConfig.USB = saved;
		}

		void Plug(DeviceType type, u32 subtype = 0)
		{
			const Pcsx2Config old_config(EmuConfig);
			EmuConfig.USB.Ports[0].DeviceType = type;
			EmuConfig.USB.Ports[0].DeviceSubtype = subtype;
			USB::CheckForConfigChanges(old_config);
		}

		const Pcsx2Config::USBOptions saved = EmuConfig.USB;
		NotingDevice* gun = nullptr;
		NotingDevice* keyboard = nullptr;
		bool open = false;
		Stop stop;
	};
} // namespace

TEST_F(UsbSwap, AChangeOfDeviceWaitsForAPress)
{
	gun->stop = &stop;
	ExpectSwapWaitsForInput(stop, [] { USB::SetDeviceBindValue(0, 7, 1.0f); }, [this] { Plug(DEVTYPE_HIDKEYBOARD); });
	EXPECT_EQ(gun->pressed, std::vector<u32>{7});
	USB::SetDeviceBindValue(0, 8, 1.0f);
	EXPECT_EQ(gun->pressed, std::vector<u32>{7}) << "the gun is unplugged";
	EXPECT_EQ(keyboard->pressed, std::vector<u32>{8});
}

TEST_F(UsbSwap, ClosingTheDevicesWaitsForAPress)
{
	gun->stop = &stop;
	open = false;
	ExpectSwapWaitsForInput(stop, [] { USB::SetDeviceBindValue(0, 7, 1.0f); }, USBclose);
	USB::SetDeviceBindValue(0, 8, 1.0f); // finds no device
	EXPECT_EQ(gun->pressed, std::vector<u32>{7});
}

TEST_F(UsbSwap, AControllerButtonWorksWhatThePluggedInDeviceHasOnIt)
{
	static constexpr InputBindingInfo gun_binds[] = {
		{"Aim", "Aim", nullptr, InputBindingInfo::Type::Pointer, 2, GenericInputBinding::Cross},
		{"Trigger", "Trigger", nullptr, InputBindingInfo::Type::Button, 13, GenericInputBinding::Cross},
		{"Up", "Up", nullptr, InputBindingInfo::Type::HalfAxis, 4, GenericInputBinding::DPadUp},
	};
	static constexpr InputBindingInfo other_gun_binds[] = {
		{"Trigger", "Trigger", nullptr, InputBindingInfo::Type::Button, 9, GenericInputBinding::Cross},
	};
	gun->bindings = {gun_binds, other_gun_binds};

	USB::SetDeviceButtonValue(0, GenericInputBinding::Cross, 1.0f);
	USB::SetDeviceButtonValue(0, GenericInputBinding::DPadUp, 1.0f);
	USB::SetDeviceButtonValue(0, GenericInputBinding::Circle, 1.0f);
	USB::SetDeviceButtonValue(1, GenericInputBinding::Cross, 1.0f); // an empty port
	EXPECT_EQ(gun->pressed, (std::vector<u32>{13, 4}));

	Plug(DEVTYPE_GUNCON2, 1);
	USB::SetDeviceButtonValue(0, GenericInputBinding::Cross, 1.0f);
	EXPECT_EQ(gun->pressed, (std::vector<u32>{13, 4, 9}));

	// The keyboard has nothing on a controller button, and does not get the gun's.
	Plug(DEVTYPE_HIDKEYBOARD);
	USB::SetDeviceButtonValue(0, GenericInputBinding::Cross, 1.0f);
	EXPECT_TRUE(keyboard->pressed.empty());
	EXPECT_EQ(gun->pressed.size(), 3u);
}

TEST_F(UsbSwap, ASwapWaitsForAControllerButtonToo)
{
	static constexpr InputBindingInfo binds[] = {
		{"Trigger", "Trigger", nullptr, InputBindingInfo::Type::Button, 13, GenericInputBinding::Cross},
	};
	gun->bindings = {binds};
	gun->stop = &stop;
	ExpectSwapWaitsForInput(
		stop, [] { USB::SetDeviceButtonValue(0, GenericInputBinding::Cross, 1.0f); }, [this] { Plug(DEVTYPE_NONE); });
	EXPECT_EQ(gun->pressed, std::vector<u32>{13});
}
