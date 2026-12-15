// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "IopThread/SharedWord.h"
#include "SIO/Pad/PadButtons.h"
#include "SIO/Pad/PadTypes.h"

#include "StateWrapper.h"

#include <array>

namespace PadScript
{
	struct PadFrame;
}

class PadBase
{
public:
	// How many commands the pad should pretend to be ejected for.
	// Since changing pads in the UI or ejecting a multitap is instant,
	// this simulates the time it would take for a human to plug in the pad.
	// That gives games a chance to see a pad get inserted rather than the
	// pad's type magically changing from one frame to the next.
	size_t ejectTicks = 0;

protected:
	// The pad input fields (this array, and `analogs`, `dial` and `whammy` in the pad types) are written by the
	// host thread at vsync and read by the IOP's SIO2 pad commands, which run on the IOP thread when there is one.
	// They are relaxed atomics: the same ldr and str as a plain field.
	std::array<SharedWord::Relaxed<u8>, 32> rawInputs = {};
	PadButtons buttons;
	u8 unifiedSlot;
	bool isInConfig = false;
	Pad::Mode currentMode = Pad::Mode::NOT_SET;
	Pad::Command currentCommand = Pad::Command::NOT_SET;
	size_t commandBytesReceived = 0;
	bool analogLight = false;
	bool analogLocked = false;

	/// The buttons for the byte of a poll that is being answered, active low. The first byte that carries buttons
	/// reads them, and the rest of the poll answers from that read.
	u32 PollButtons();

private:
	u32 polledButtons = 0xffffffffu;
	u64 lastPollCycle = 0; // psxRegs.cycle

public: // Public members
	PadBase(u8 unifiedSlot, size_t ejectTicks = 0);
	virtual ~PadBase();

	void SoftReset();
	void FullReset();

	virtual Pad::ControllerType GetType() const = 0;
	virtual const Pad::ControllerInfo& GetInfo() const = 0;

	virtual void Set(u32 index, float value) = 0;
	virtual void SetRawAnalogs(const std::tuple<u8, u8> left, const std::tuple<u8, u8> right) = 0;
	virtual void SetRawPressureButton(u32 index, const std::tuple<bool, u8> value) = 0;
	virtual void SetAxisScale(float deadzone, float scale) = 0;
	virtual void SetDiagonalScaleCorrection(bool enabled) = 0;
	virtual float GetVibrationScale(u32 motor) const = 0;
	virtual void SetVibrationScale(u32 motor, float scale) = 0;
	virtual float GetPressureModifier() const = 0;
	virtual void SetPressureModifier(float mod) = 0;
	virtual void SetButtonDeadzone(float deadzone) = 0;
	virtual void SetAnalogInvertL(bool x, bool y) = 0;
	virtual void SetAnalogInvertR(bool x, bool y) = 0;
	virtual float GetEffectiveInput(u32 index) const = 0;
	virtual u8 GetRawInput(u32 index) const = 0;
	virtual std::tuple<u8, u8> GetRawLeftAnalog() const = 0;
	virtual std::tuple<u8, u8> GetRawRightAnalog() const = 0;
	virtual u32 GetButtons() const = 0;
	virtual u8 GetPressure(u32 index) const = 0;
	virtual bool IsAnalogLightEnabled() const = 0;
	virtual bool IsAnalogLocked() const = 0;

	/// Drops the presses the guest has not read yet.
	void ForgetUnreadPresses() { buttons.ForgetUnread(); }

	/// The player's own input, whether or not the pad is held, as the guest would read it now. It counts as a read:
	/// a recording holds the pad in what it captures. False for a pad type that cannot be held.
	virtual bool CapturePlayerInput(PadScript::PadFrame* out) { return false; }
	/// From now on the game reads `state` instead of the player's input; nullptr gives the player's input back.
	/// Called where the IOP runs (see PadScript.h). A pad type that cannot be held ignores it.
	virtual void SetHeldInput(const PadScript::PadFrame* state) {}

	virtual bool Freeze(StateWrapper& sw);

	virtual u8 SendCommandByte(u8 commandByte) = 0;
};
