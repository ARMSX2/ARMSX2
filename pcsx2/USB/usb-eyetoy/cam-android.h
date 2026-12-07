// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "cam-android-util.h"

#include <vector>

// What the Android app tells the EyeToy's camera and asks of it (native-lib.cpp).
namespace usb_eyetoy::android_api
{
	/// The device's cameras that give a colour picture, in the camera service's order.
	std::vector<CameraInfo> ListCameras();

	/// The screen's turn from the device's natural orientation, in degrees (0, 90, 180 or 270).
	/// A camera built into the device turns with it, and its picture is turned back by this.
	void SetDisplayRotation(int degrees);

	/// Called, from the camera's own thread, when a game starts the EyeToy and the app does not
	/// hold the camera permission: the app asks for it. Once it is given, the camera opens within
	/// a second, with no restart.
	void SetAccessWantedCallback(void (*callback)());
} // namespace usb_eyetoy::android_api
