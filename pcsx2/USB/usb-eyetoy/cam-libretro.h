// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <cstddef>
#include <cstdint>

// The EyeToy's camera in a libretro core: the picture comes from the frontend
// (RETRO_ENVIRONMENT_GET_CAMERA_INTERFACE), never from a webcam the core opens.
//
// Two threads meet here. The frontend's thread hands over raw frames
// (PushFrame, from the core's frame_raw_framebuffer callback, which the
// frontend calls around retro_run) and asks whether the camera should be
// running (Wanted, to call the interface's start/stop from retro_run, the only
// place libretro.h allows them). The CPU/IOP thread's VideoDevice takes the
// latest frame, scales it to the size the game set on the OV519, and
// compresses it the way the game asked for.
namespace usb_eyetoy::libretro_camera
{
	// The size the core asks the frontend for. The EyeToy's games read 320x240
	// (or 640x480, scaled up from it); a frontend that drew 640x480 for every
	// frame would pay four times as much for a picture the game mostly shrinks.
	static constexpr unsigned kRequestWidth = 320;
	static constexpr unsigned kRequestHeight = 240;

	// Frontend thread. XRGB8888, top row first. A frame of another size than
	// the one asked for is still taken: it is scaled like any other.
	void PushFrame(const uint32_t* buffer, unsigned width, unsigned height, size_t pitch);

	// Whether an EyeToy has its camera open: a game started it. The frontend
	// thread starts and stops the frontend's camera to follow this.
	bool Wanted();

	// Frames pushed and frames a game took, for the log.
	uint64_t FramesPushed();
	uint64_t FramesTaken();

	// The frontend's camera went away (unload): forget the last frame.
	void Reset();
} // namespace usb_eyetoy::libretro_camera
