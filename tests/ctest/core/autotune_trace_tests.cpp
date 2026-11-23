// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// AutoTuneController against the windows of real trials recorded on devices (MQ65, SD865, RG477V). Each table is a
// slice of one run's trace: the four windows that triggered the diagnosis, the four of the baseline (the last one
// carries the start of the trial), and the windows that followed, undo and settling included, so a trial that is
// looked at for longer sees what the device saw. The numbers are the trace's, unedited.
//
// The first-round tables are fed to a controller built with the settle that round ran under (3 s for the light
// levers).

#include <gtest/gtest.h>

#include "AutoTune/AutoTuneController.h"

#include <cmath>
#include <cstddef>
#include <vector>

namespace
{
	using Kind = AutoTuneAction::Kind;

	// One row of an AutoTuneTrace file.
	struct TraceWindow
	{
		double seconds, speed, late, ee, mtgs, gsb, mtvu, iop, gpu;
		int gpu_timer;
		double wait_gs, ee_ms, gs_ms, gsb_ms, gpu_ms;
	};

	AutoTuneWindow ToWindow(const TraceWindow& t)
	{
		AutoTuneWindow w;
		w.usable = true;
		w.seconds = t.seconds;
		w.speed_pct = t.speed;
		w.late_frame_ratio = t.late;
		w.ee_pct = t.ee;
		w.mtgs_pct = t.mtgs;
		w.gs_back_pct = t.gsb;
		w.mtvu_pct = t.mtvu;
		w.iop_pct = t.iop;
		w.gpu_pct = t.gpu;
		w.has_gpu_timer = t.gpu_timer != 0;
		w.ee_wait_gs_ratio = t.wait_gs;
		w.ee_ms = t.ee_ms;
		w.mtgs_ms = t.gs_ms;
		w.gs_back_ms = t.gsb_ms;
		w.gpu_ms = t.gpu_ms;
		return w;
	}

	// The default policy with the 3 s settle the first-round traces were recorded under.
	AutoTunePolicy RoundOnePolicy()
	{
		AutoTunePolicy policy;
		policy.settle_seconds = 3.0;
		return policy;
	}

	class TraceRig
	{
	public:
		explicit TraceRig(const AutoTunePolicy& policy = RoundOnePolicy())
			: ctl(policy)
		{
			// Nothing but the lever a test is about is on offer: native resolution, no readbacks to give up, the
			// lowest blending, no IOP thread or governor.
			state.hw_renderer = true;
			state.resolution = 1.0;
			state.download_mode = AutoTuneDownloadMode::Disabled;
			state.blending_level = 0;
		}

		AutoTuneController ctl;
		AutoTuneLeverState state;
		std::vector<AutoTuneAction> actions; // everything the controller said except None
		std::vector<size_t> action_at; // how many table windows had been fed when each of them came
		size_t fed = 0;

		void WarmUp()
		{
			AutoTuneWindow good;
			good.usable = true;
			good.speed_pct = 100.0;
			for (int i = 0; i < 20; i++)
				ctl.OnWindow(good, state);
		}

		// The GS thread's waits on the GPU per vsync, for traces recorded before the column existed.
		double gpu_waits_per_frame = 0.0;

		AutoTuneAction Feed(const TraceWindow& t)
		{
			AutoTuneWindow w = ToWindow(t);
			w.gpu_waits_per_frame = gpu_waits_per_frame;
			const AutoTuneAction a = ctl.OnWindow(w, state);
			fed++;
			if (a.kind != Kind::None)
			{
				actions.push_back(a);
				action_at.push_back(fed);
			}
			return a;
		}

		template <size_t N>
		void Feed(const TraceWindow (&rows)[N])
		{
			for (const TraceWindow& t : rows)
				Feed(t);
		}

		const AutoTuneAction* First(Kind kind) const
		{
			for (const AutoTuneAction& a : actions)
			{
				if (a.kind == kind)
					return &a;
			}
			return nullptr;
		}

		// How many table windows had been fed when `action` (a pointer into `actions`) came.
		size_t At(const AutoTuneAction* action) const { return action_at[static_cast<size_t>(action - actions.data())]; }

		size_t Count(Kind kind) const
		{
			size_t n = 0;
			for (const AutoTuneAction& a : actions)
				n += (a.kind == kind);
			return n;
		}
	};

	// RG477V Shadow of the Colossus at 5x, resolution 5x -> 4x, then the 5x windows after the undo
	const TraceWindow kSotcResolution4[] = {
		// seconds speed late   ee  mtgs  gsb mtvu  iop  gpu tmr wait_gs  ee_ms  gs_ms gsb_ms gpu_ms
		{0.535, 87.4, 0.750, 48.0, 27.8, 0.0, 28.1, 0.0, 0.0, 0, 0.511, 9.16, 5.32, 0.00, 0.00},
		{0.501, 86.5, 0.731, 47.9, 26.8, 0.0, 28.4, 0.0, 0.0, 0, 0.514, 9.24, 5.17, 0.00, 0.00},
		{0.502, 86.4, 0.769, 46.8, 26.6, 0.0, 27.2, 0.0, 0.0, 0, 0.523, 9.04, 5.13, 0.00, 0.00},
		{0.516, 84.1, 0.808, 46.5, 32.4, 0.0, 27.0, 0.0, 0.0, 0, 0.527, 9.22, 6.44, 0.00, 0.00},
		{0.522, 89.6, 0.643, 50.1, 28.7, 0.0, 28.8, 0.0, 0.0, 0, 0.494, 9.33, 5.35, 0.00, 0.00},
		{0.521, 89.6, 0.679, 49.2, 29.1, 0.0, 29.4, 0.0, 0.0, 0, 0.499, 9.15, 5.42, 0.00, 0.00},
		{0.505, 85.9, 0.769, 44.8, 27.2, 0.0, 26.3, 0.0, 0.0, 0, 0.545, 8.70, 5.28, 0.00, 0.00},
		{0.519, 83.6, 0.808, 43.0, 25.3, 0.0, 24.4, 0.0, 0.0, 0, 0.551, 8.59, 5.04, 0.00, 0.00},  // trial starts
		{0.510, 94.8, 0.148, 54.9, 37.2, 0.0, 30.0, 0.0, 0.0, 0, 0.223, 9.66, 6.54, 0.00, 0.00},
		{0.500, 100.1, 0.000, 64.7, 40.1, 0.0, 31.9, 0.0, 0.0, 0, 0.000, 10.79, 6.69, 0.00, 0.00},
		{0.501, 100.0, 0.000, 65.0, 40.5, 0.0, 32.6, 0.0, 0.0, 0, 0.000, 10.84, 6.76, 0.00, 0.00},
		{0.500, 100.0, 0.000, 64.3, 37.3, 0.0, 31.5, 0.0, 0.0, 0, 0.000, 10.73, 6.22, 0.00, 0.00},
		{0.501, 100.0, 0.000, 62.6, 36.6, 0.0, 29.1, 0.0, 0.0, 0, 0.000, 10.45, 6.11, 0.00, 0.00},
		{0.500, 100.0, 0.000, 64.0, 39.6, 0.0, 32.4, 0.0, 0.0, 0, 0.000, 10.68, 6.61, 0.00, 0.00},
		{0.512, 74.9, 0.400, 60.4, 40.4, 0.0, 39.4, 0.0, 0.0, 0, 0.258, 13.44, 9.00, 0.00, 0.00},
		{0.506, 75.8, 0.870, 60.1, 44.2, 0.0, 41.6, 0.0, 0.0, 0, 0.376, 13.24, 9.72, 0.00, 0.00},
		{0.500, 93.3, 0.385, 58.8, 42.1, 0.0, 35.5, 0.0, 0.0, 0, 0.239, 10.50, 7.52, 0.00, 0.00},
		{0.501, 99.9, 0.000, 63.5, 40.6, 0.0, 32.6, 0.0, 0.0, 0, 0.000, 10.60, 6.77, 0.00, 0.00},
		{0.500, 100.0, 0.000, 64.5, 38.8, 0.0, 34.2, 0.0, 0.0, 0, 0.010, 10.77, 6.47, 0.00, 0.00},
		{0.503, 72.9, 0.625, 60.9, 40.5, 0.0, 42.9, 0.0, 0.0, 0, 0.326, 13.92, 9.26, 0.00, 0.00},
		{0.520, 77.0, 0.958, 54.4, 43.7, 0.0, 41.4, 0.0, 0.0, 0, 0.451, 11.79, 9.47, 0.00, 0.00},
		{0.521, 76.9, 1.000, 46.3, 40.6, 0.0, 38.3, 0.0, 0.0, 0, 0.533, 10.04, 8.80, 0.00, 0.00},  // traced: revert
		{0.515, 55.0, 0.765, 35.9, 32.3, 0.0, 27.0, 0.0, 0.0, 0, 0.516, 10.89, 9.80, 0.00, 0.00},
		{0.512, 52.2, 1.000, 32.3, 27.8, 0.0, 24.8, 0.0, 0.0, 0, 0.675, 10.34, 8.88, 0.00, 0.00},
		{0.515, 51.9, 1.000, 31.5, 28.3, 0.0, 24.4, 0.0, 0.0, 0, 0.681, 10.14, 9.10, 0.00, 0.00},
		{0.514, 51.9, 1.000, 32.7, 27.8, 0.0, 24.9, 0.0, 0.0, 0, 0.670, 10.51, 8.94, 0.00, 0.00},
		{0.512, 52.1, 1.000, 31.8, 27.1, 0.0, 24.4, 0.0, 0.0, 0, 0.679, 10.19, 8.69, 0.00, 0.00},
		{0.507, 52.7, 1.000, 33.0, 28.1, 0.0, 25.4, 0.0, 0.0, 0, 0.667, 10.43, 8.90, 0.00, 0.00},
		{0.513, 52.0, 1.000, 32.0, 27.9, 0.0, 24.8, 0.0, 0.0, 0, 0.677, 10.27, 8.95, 0.00, 0.00},
		{0.515, 51.8, 1.000, 32.3, 27.3, 0.0, 25.1, 0.0, 0.0, 0, 0.671, 10.41, 8.79, 0.00, 0.00},
		{0.508, 52.5, 1.000, 33.2, 28.2, 0.0, 25.4, 0.0, 0.0, 0, 0.665, 10.54, 8.97, 0.00, 0.00},
		{0.510, 52.3, 1.000, 32.4, 27.6, 0.0, 25.2, 0.0, 0.0, 0, 0.672, 10.33, 8.80, 0.00, 0.00},
		{0.515, 51.9, 1.000, 32.3, 27.3, 0.0, 25.0, 0.0, 0.0, 0, 0.670, 10.38, 8.79, 0.00, 0.00},
		{0.518, 51.5, 1.000, 31.7, 27.0, 0.0, 24.4, 0.0, 0.0, 0, 0.683, 10.27, 8.74, 0.00, 0.00},
		{0.511, 52.3, 1.000, 32.3, 27.4, 0.0, 24.8, 0.0, 0.0, 0, 0.673, 10.30, 8.75, 0.00, 0.00},
		{0.507, 52.6, 1.000, 33.3, 28.4, 0.0, 26.3, 0.0, 0.0, 0, 0.664, 10.55, 9.01, 0.00, 0.00},  // traced: start
		{0.518, 12.9, 0.750, 7.9, 29.3, 7.1, 6.0, 0.0, 0.0, 0, 0.920, 10.26, 37.97, 9.24, 0.00},
		{0.516, 55.0, 1.000, 31.8, 17.1, 26.0, 24.6, 0.0, 0.0, 0, 0.675, 9.65, 5.19, 7.88, 0.00},
		{0.510, 55.6, 1.000, 32.2, 17.0, 26.2, 24.6, 0.0, 0.0, 0, 0.674, 9.67, 5.10, 7.88, 0.00},
	};

	// The windows of the same trial from the heavier part of the scene (EE about 13 ms where the rest has about
	// 10.5): the speed 4x gives once the game has got heavier.
	const TraceWindow kSotcHeavyAt4x[] = {
		{0.512, 74.9, 0.400, 60.4, 40.4, 0.0, 39.4, 0.0, 0.0, 0, 0.258, 13.44, 9.00, 0.00, 0.00},
		{0.506, 75.8, 0.870, 60.1, 44.2, 0.0, 41.6, 0.0, 0.0, 0, 0.376, 13.24, 9.72, 0.00, 0.00},
		{0.503, 72.9, 0.625, 60.9, 40.5, 0.0, 42.9, 0.0, 0.0, 0, 0.326, 13.92, 9.26, 0.00, 0.00},
		{0.520, 77.0, 0.958, 54.4, 43.7, 0.0, 41.4, 0.0, 0.0, 0, 0.451, 11.79, 9.47, 0.00, 0.00},
		{0.521, 76.9, 1.000, 46.3, 40.6, 0.0, 38.3, 0.0, 0.0, 0, 0.533, 10.04, 8.80, 0.00, 0.00},
	};

	// MQ65 Black, blending Basic -> Minimum (GameDB forces the download mode, so it is the only lever)
	const TraceWindow kBlackBlending[] = {
		// seconds speed late   ee  mtgs  gsb mtvu  iop  gpu tmr wait_gs  ee_ms  gs_ms gsb_ms gpu_ms
		{0.539, 68.2, 0.682, 77.7, 94.6, 0.0, 37.4, 0.0, 71.8, 1, 0.195, 19.02, 23.15, 0.00, 35.14},
		{0.544, 67.5, 0.955, 77.5, 94.0, 0.0, 37.0, 0.0, 71.3, 1, 0.201, 19.15, 23.23, 0.00, 35.22},
		{0.536, 68.4, 0.818, 77.6, 94.5, 0.0, 36.9, 0.0, 71.8, 1, 0.188, 18.91, 23.03, 0.00, 35.02},
		{0.545, 67.3, 0.636, 75.4, 93.0, 0.0, 35.8, 0.0, 70.6, 1, 0.218, 18.70, 23.07, 0.00, 35.00},
		{0.510, 65.5, 0.850, 76.0, 90.4, 0.0, 34.5, 0.0, 68.9, 1, 0.214, 19.35, 23.04, 0.00, 35.12},
		{0.539, 68.0, 0.864, 78.6, 94.1, 0.0, 35.6, 0.0, 71.4, 1, 0.183, 19.27, 23.07, 0.00, 35.03},
		{0.503, 66.4, 0.850, 73.6, 90.6, 0.0, 33.9, 0.0, 69.4, 1, 0.238, 18.51, 22.76, 0.00, 34.90},
		{0.534, 68.8, 0.773, 76.7, 93.8, 0.0, 34.8, 0.0, 72.0, 1, 0.198, 18.60, 22.75, 0.00, 34.92},  // trial starts
		{0.955, 7.0, 0.750, 7.8, 94.2, 0.0, 3.1, 0.0, 7.3, 1, 0.917, 18.74, 225.04, 0.00, 34.94},
		{0.506, 72.5, 0.727, 82.9, 93.6, 0.0, 38.0, 0.0, 65.5, 1, 0.138, 19.09, 21.54, 0.00, 30.18},
		{0.501, 69.9, 0.500, 88.6, 89.2, 0.0, 34.4, 0.0, 59.2, 1, 0.043, 21.15, 21.30, 0.00, 29.66},
		{0.510, 68.7, 0.818, 80.6, 93.4, 0.0, 37.6, 0.0, 63.0, 1, 0.167, 19.56, 22.69, 0.00, 29.23},
		{0.512, 71.7, 0.636, 80.8, 92.3, 0.0, 37.1, 0.0, 62.5, 1, 0.164, 18.81, 21.49, 0.00, 29.10},
		{0.508, 72.2, 0.682, 82.9, 93.0, 0.0, 37.1, 0.0, 63.0, 1, 0.140, 19.16, 21.47, 0.00, 29.11},
		{0.511, 71.9, 0.682, 82.9, 92.2, 0.0, 36.8, 0.0, 62.3, 1, 0.108, 19.25, 21.39, 0.00, 28.94},
		{0.504, 72.9, 0.682, 85.7, 94.5, 0.0, 37.4, 0.0, 63.9, 1, 0.106, 19.62, 21.62, 0.00, 29.24},
		{0.542, 73.9, 0.583, 82.4, 94.3, 0.0, 37.5, 0.0, 64.4, 1, 0.139, 18.61, 21.30, 0.00, 29.10},
		{0.544, 73.6, 0.833, 79.4, 92.6, 0.0, 37.1, 0.0, 63.8, 1, 0.175, 18.00, 21.00, 0.00, 28.92},  // traced: keep
		{0.529, 63.1, 0.600, 67.9, 80.0, 0.0, 30.5, 0.0, 54.1, 1, 0.298, 17.94, 21.13, 0.00, 28.58},
		{0.521, 70.4, 0.636, 80.1, 93.2, 0.0, 36.0, 0.0, 73.5, 1, 0.173, 18.98, 22.08, 0.00, 34.80},
		{0.518, 70.8, 0.727, 80.6, 92.1, 0.0, 36.6, 0.0, 61.9, 1, 0.163, 18.99, 21.69, 0.00, 29.17},
		{0.506, 72.5, 0.727, 84.0, 93.9, 0.0, 37.1, 0.0, 63.4, 1, 0.120, 19.33, 21.60, 0.00, 29.17},
		{0.546, 73.3, 0.750, 81.3, 93.3, 0.0, 36.7, 0.0, 63.6, 1, 0.158, 18.49, 21.23, 0.00, 28.94},
		{0.542, 73.9, 0.458, 85.5, 94.2, 0.0, 36.7, 0.0, 64.2, 1, 0.087, 19.31, 21.27, 0.00, 29.01},
		{0.536, 74.7, 0.667, 79.3, 94.0, 0.0, 37.3, 0.0, 65.0, 1, 0.179, 17.71, 20.99, 0.00, 29.04},
		{0.536, 74.7, 0.833, 79.6, 93.9, 0.0, 37.6, 0.0, 65.0, 1, 0.176, 17.78, 20.98, 0.00, 29.02},
		{0.501, 73.3, 0.818, 79.2, 92.6, 0.0, 36.9, 0.0, 63.9, 1, 0.184, 18.04, 21.08, 0.00, 29.11},
		{0.542, 73.9, 0.708, 79.2, 93.7, 0.0, 37.4, 0.0, 64.3, 1, 0.170, 17.89, 21.17, 0.00, 29.04},  // traced: exhausted
		{0.543, 73.7, 0.792, 78.4, 93.5, 0.0, 37.2, 0.0, 64.1, 1, 0.189, 17.74, 21.16, 0.00, 29.02},
		{0.538, 74.4, 0.708, 78.3, 94.1, 0.0, 37.3, 0.0, 64.8, 1, 0.190, 17.54, 21.10, 0.00, 29.07},
	};

	// MQ65 OutRun 2006, car select: download mode Accurate -> Asynchronous
	const TraceWindow kOutRunDownloadMode[] = {
		// seconds speed late   ee  mtgs  gsb mtvu  iop  gpu tmr wait_gs  ee_ms  gs_ms gsb_ms gpu_ms
		{0.503, 71.5, 1.000, 34.9, 63.1, 0.0, 13.7, 0.0, 42.2, 1, 0.629, 9.76, 17.64, 0.00, 11.79},
		{0.500, 71.9, 1.000, 34.8, 62.5, 0.0, 13.2, 0.0, 42.3, 1, 0.630, 9.69, 17.38, 0.00, 11.75},
		{0.509, 70.7, 1.000, 34.5, 61.2, 0.0, 12.9, 0.0, 41.5, 1, 0.619, 9.77, 17.31, 0.00, 11.75},
		{0.513, 70.2, 1.000, 35.0, 61.7, 0.0, 13.2, 0.0, 41.1, 1, 0.609, 9.98, 17.59, 0.00, 11.71},
		{0.507, 71.0, 1.000, 34.9, 61.2, 0.0, 13.1, 0.0, 41.5, 1, 0.617, 9.82, 17.24, 0.00, 11.67},
		{0.508, 70.9, 1.000, 35.0, 61.2, 0.0, 12.9, 0.0, 41.4, 1, 0.603, 9.87, 17.27, 0.00, 11.69},
		{0.513, 70.1, 1.000, 34.9, 60.2, 0.0, 12.9, 0.0, 40.8, 1, 0.599, 9.95, 17.16, 0.00, 11.64},
		{0.521, 69.1, 1.000, 34.1, 60.0, 0.0, 12.6, 0.0, 40.6, 1, 0.631, 9.87, 17.39, 0.00, 11.74},  // trial starts
		{0.501, 91.8, 0.042, 58.2, 87.5, 0.0, 16.0, 0.0, 52.4, 1, 0.064, 12.69, 19.07, 0.00, 11.43},
		{0.508, 102.5, 0.000, 61.9, 82.8, 0.0, 17.2, 0.0, 61.4, 1, 0.000, 12.08, 16.16, 0.00, 11.99},
		{0.500, 99.9, 0.000, 62.0, 79.8, 0.0, 18.1, 0.0, 59.2, 1, 0.000, 12.41, 15.96, 0.00, 11.85},
		{0.503, 99.4, 0.000, 60.4, 77.7, 0.0, 17.3, 0.0, 57.8, 1, 0.000, 12.14, 15.62, 0.00, 11.63},
		{0.517, 100.5, 0.000, 62.1, 80.2, 0.0, 17.6, 0.0, 59.3, 1, 0.000, 12.36, 15.95, 0.00, 11.79},
		{0.519, 100.1, 0.000, 60.0, 78.6, 0.0, 16.9, 0.0, 59.4, 1, 0.000, 11.98, 15.69, 0.00, 11.86},
		{0.500, 99.9, 0.000, 61.6, 80.0, 0.0, 17.5, 0.0, 60.1, 1, 0.000, 12.32, 16.01, 0.00, 12.03},
		{0.501, 99.8, 0.000, 61.3, 79.0, 0.0, 17.4, 0.0, 60.0, 1, 0.000, 12.29, 15.82, 0.00, 12.01},
		{0.519, 100.2, 0.000, 61.8, 79.7, 0.0, 17.2, 0.0, 60.0, 1, 0.000, 12.34, 15.90, 0.00, 11.97},
		{0.500, 99.9, 0.000, 61.7, 79.8, 0.0, 17.7, 0.0, 59.8, 1, 0.000, 12.35, 15.97, 0.00, 11.96},  // traced: keep
		{0.501, 99.9, 0.000, 61.1, 78.8, 0.0, 17.0, 0.0, 59.5, 1, 0.001, 12.24, 15.78, 0.00, 11.91},
		{0.503, 99.4, 0.000, 61.8, 80.0, 0.0, 17.2, 0.0, 59.7, 1, 0.000, 12.43, 16.11, 0.00, 12.02},
		{0.516, 100.8, 0.000, 60.7, 80.3, 0.0, 16.5, 0.0, 60.0, 1, 0.000, 12.05, 15.95, 0.00, 11.91},
		{0.503, 99.3, 0.000, 61.1, 77.5, 0.0, 17.3, 0.0, 58.0, 1, 0.000, 12.30, 15.60, 0.00, 11.67},
		{0.517, 100.6, 0.000, 60.3, 78.8, 0.0, 16.2, 0.0, 58.4, 1, 0.000, 11.99, 15.67, 0.00, 11.61},
		{0.503, 99.4, 0.000, 60.9, 78.3, 0.0, 17.6, 0.0, 58.7, 1, 0.000, 12.26, 15.75, 0.00, 11.81},
	};

	// RG477V Spider-Man 3 after a relaunch: from the start of the session (warm-up included) to 6 s after the second message
	const TraceWindow kSm3Relaunch[] = {
		// seconds speed late   ee  mtgs  gsb mtvu  iop  gpu tmr wait_gs  ee_ms  gs_ms gsb_ms gpu_ms
		{0.516, 64.7, 0.200, 44.8, 2.9, 0.4, 0.1, 0.0, 0.0, 0, 0.000, 11.57, 0.75, 0.10, 0.00},
		{0.502, 99.6, 0.033, 23.8, 3.1, 0.6, 0.0, 0.0, 0.0, 0, 0.004, 3.98, 0.53, 0.11, 0.00},
		{0.516, 16.2, 0.857, 54.5, 10.7, 65.0, 20.8, 0.0, 0.0, 0, 0.683, 56.29, 11.05, 67.04, 0.00},
		{0.501, 53.3, 0.938, 31.2, 27.0, 66.7, 27.0, 0.0, 0.0, 0, 0.645, 9.78, 8.45, 20.88, 0.00},
		{0.512, 75.0, 0.870, 43.6, 35.7, 90.5, 29.4, 0.0, 0.0, 0, 0.562, 9.70, 7.93, 20.14, 0.00},
		{0.519, 74.0, 0.913, 41.2, 37.0, 92.1, 29.9, 0.0, 0.0, 0, 0.587, 9.29, 8.35, 20.77, 0.00},
		{0.513, 74.7, 0.870, 44.5, 36.2, 91.9, 30.0, 0.0, 0.0, 0, 0.548, 9.94, 8.07, 20.52, 0.00},
		{0.508, 75.6, 0.826, 43.5, 36.4, 90.9, 30.4, 0.0, 0.0, 0, 0.549, 9.61, 8.03, 20.07, 0.00},
		{0.505, 72.7, 0.955, 41.3, 36.1, 91.5, 30.3, 0.0, 0.0, 0, 0.584, 9.48, 8.28, 21.00, 0.00},
		{0.511, 75.1, 0.870, 43.2, 36.3, 91.4, 30.0, 0.0, 0.0, 0, 0.562, 9.59, 8.06, 20.30, 0.00},
		{0.507, 72.4, 0.909, 40.6, 36.2, 92.4, 29.9, 0.0, 0.0, 0, 0.593, 9.36, 8.34, 21.28, 0.00},
		{0.514, 74.7, 0.826, 42.4, 36.8, 92.1, 30.2, 0.0, 0.0, 0, 0.572, 9.47, 8.23, 20.57, 0.00},
		{0.503, 72.9, 0.955, 41.3, 36.3, 92.8, 29.3, 0.0, 0.0, 0, 0.584, 9.44, 8.31, 21.24, 0.00},
		{0.506, 72.5, 0.909, 41.0, 35.0, 89.0, 29.0, 0.0, 0.0, 0, 0.589, 9.44, 8.06, 20.48, 0.00},
		{0.511, 71.9, 0.864, 42.0, 36.6, 92.2, 29.7, 0.0, 0.0, 0, 0.565, 9.76, 8.49, 21.40, 0.00},
		{0.519, 70.7, 0.955, 40.5, 36.0, 90.3, 29.2, 0.0, 0.0, 0, 0.593, 9.55, 8.50, 21.31, 0.00},
		{0.523, 73.4, 0.870, 41.5, 35.6, 90.0, 29.2, 0.0, 0.0, 0, 0.583, 9.42, 8.08, 20.45, 0.00},
		{0.510, 71.9, 0.909, 41.6, 36.7, 93.3, 30.6, 0.0, 0.0, 0, 0.581, 9.66, 8.51, 21.63, 0.00},
		{0.501, 73.3, 0.864, 40.8, 36.6, 91.4, 28.6, 0.0, 0.0, 0, 0.591, 9.29, 8.34, 20.81, 0.00},
		{0.504, 72.8, 0.955, 41.5, 36.8, 93.7, 30.1, 0.0, 0.0, 0, 0.584, 9.52, 8.44, 21.48, 0.00},
		{0.520, 70.6, 0.955, 41.3, 36.8, 91.2, 30.2, 0.0, 0.0, 0, 0.587, 9.75, 8.69, 21.54, 0.00},
		{0.514, 74.6, 0.870, 42.3, 36.0, 90.7, 29.2, 0.0, 0.0, 0, 0.570, 9.46, 8.06, 20.30, 0.00},
		{0.513, 71.6, 0.909, 40.5, 36.0, 91.8, 29.4, 0.0, 0.0, 0, 0.593, 9.45, 8.39, 21.40, 0.00},
		{0.515, 71.2, 0.955, 39.5, 35.8, 91.7, 29.3, 0.0, 0.0, 0, 0.603, 9.26, 8.39, 21.49, 0.00},
		{0.508, 75.5, 0.826, 43.3, 35.8, 91.1, 29.7, 0.0, 0.0, 0, 0.542, 9.57, 7.92, 20.13, 0.00},  // traced: exhausted
		{0.515, 71.2, 0.909, 41.2, 36.3, 92.4, 30.5, 0.0, 0.0, 0, 0.587, 9.64, 8.50, 21.64, 0.00},
		{0.508, 72.2, 0.955, 40.4, 36.9, 93.5, 30.0, 0.0, 0.0, 0, 0.596, 9.33, 8.52, 21.60, 0.00},
		{0.528, 63.2, 0.950, 37.7, 33.1, 85.0, 27.3, 0.0, 0.0, 0, 0.618, 9.93, 8.73, 22.42, 0.00},
		{0.520, 64.1, 0.900, 39.5, 34.1, 84.7, 26.7, 0.0, 0.0, 0, 0.593, 10.28, 8.86, 22.03, 0.00},  // traced: exhausted
		{0.512, 71.7, 0.955, 40.8, 37.3, 93.2, 29.5, 0.0, 0.0, 0, 0.588, 9.49, 8.68, 21.68, 0.00},
		{0.510, 68.7, 0.952, 39.3, 35.9, 89.8, 28.8, 0.0, 0.0, 0, 0.607, 9.53, 8.70, 21.79, 0.00},
		{0.521, 70.5, 0.955, 40.4, 35.9, 92.5, 28.5, 0.0, 0.0, 0, 0.589, 9.56, 8.48, 21.88, 0.00},
		{0.506, 69.2, 0.952, 40.8, 35.5, 90.8, 28.9, 0.0, 0.0, 0, 0.590, 9.84, 8.57, 21.90, 0.00},
		{0.514, 71.4, 0.955, 40.7, 36.8, 94.1, 29.6, 0.0, 0.0, 0, 0.589, 9.51, 8.60, 21.99, 0.00},
		{0.504, 72.9, 0.864, 42.1, 35.9, 90.2, 28.5, 0.0, 0.0, 0, 0.557, 9.64, 8.22, 20.65, 0.00},
		{0.502, 69.8, 0.857, 39.7, 35.9, 91.9, 28.1, 0.0, 0.0, 0, 0.600, 9.49, 8.57, 21.96, 0.00},
		{0.515, 71.3, 0.818, 40.3, 36.6, 94.1, 29.6, 0.0, 0.0, 0, 0.556, 9.43, 8.57, 22.03, 0.00},
	};

	// SD865 Spider-Man 3, the night scene, download mode Asynchronous, 1x, blending Basic: the GS thread saturated and no
	// wait on the GPU in any window (the gpu_waits column read 0.00). The last row is where No Readbacks was tried; it was
	// kept from one look (94.6% -> 100.1%) and saved to the game's settings.
	const TraceWindow kSm3NightNoReadbacks[] = {
		// seconds speed late   ee  mtgs  gsb mtvu  iop  gpu tmr wait_gs  ee_ms  gs_ms gsb_ms gpu_ms
		{0.513, 97.6, 0.200, 66.7, 99.0, 0.0, 71.9, 0.0, 50.0, 1, 0.287, 11.40, 16.92, 0.00, 9.15},
		{0.505, 99.1, 0.100, 67.9, 98.3, 0.0, 69.6, 0.0, 51.2, 1, 0.271, 11.43, 16.54, 0.00, 9.58},
		{0.518, 96.7, 0.200, 64.4, 98.9, 0.0, 68.7, 0.0, 49.5, 1, 0.348, 11.11, 17.06, 0.00, 9.14},
		{0.508, 95.3, 0.172, 65.6, 98.9, 0.0, 67.9, 0.0, 48.8, 1, 0.303, 11.49, 17.32, 0.00, 9.17},
		{0.501, 93.3, 0.429, 60.7, 98.7, 0.0, 65.8, 0.0, 47.7, 1, 0.390, 10.85, 17.65, 0.00, 9.19},
		{0.500, 93.4, 0.214, 61.4, 98.9, 0.0, 65.9, 0.0, 47.8, 1, 0.364, 10.97, 17.67, 0.00, 9.20},
		{0.508, 92.0, 0.250, 60.2, 98.9, 0.0, 65.2, 0.0, 47.1, 1, 0.392, 10.92, 17.93, 0.00, 9.20},
		{0.502, 96.4, 0.276, 61.8, 98.8, 0.0, 66.1, 0.0, 47.4, 1, 0.322, 10.70, 17.09, 0.00, 9.15},
		{0.512, 94.6, 0.207, 60.6, 98.8, 0.0, 66.8, 0.0, 50.5, 1, 0.354, 10.68, 17.43, 0.00, 9.58},
		{0.512, 94.4, 0.241, 60.7, 98.9, 0.0, 63.2, 0.0, 48.6, 1, 0.364, 10.73, 17.49, 0.00, 9.58},
		{0.519, 90.0, 0.393, 56.9, 98.9, 0.0, 62.3, 0.0, 46.0, 1, 0.393, 10.54, 18.34, 0.00, 9.19},
		{0.508, 98.5, 0.133, 65.0, 98.9, 0.0, 68.6, 0.0, 50.7, 1, 0.252, 11.01, 16.75, 0.00, 9.55},
		{0.512, 94.5, 0.345, 60.6, 98.9, 0.0, 64.4, 0.0, 46.7, 1, 0.376, 10.71, 17.47, 0.00, 9.21},
		{0.510, 94.8, 0.310, 62.7, 98.9, 0.0, 68.3, 0.0, 52.8, 1, 0.363, 11.03, 17.42, 0.00, 9.98},
		{0.506, 95.6, 0.310, 61.3, 98.1, 0.0, 65.1, 0.0, 46.9, 1, 0.317, 10.70, 17.12, 0.00, 9.13},
		{0.507, 92.1, 0.286, 59.6, 98.8, 0.0, 64.8, 0.0, 49.3, 1, 0.283, 10.81, 17.91, 0.00, 9.62},
		{0.502, 96.5, 0.276, 62.4, 98.9, 0.0, 68.2, 0.0, 49.4, 1, 0.371, 10.79, 17.10, 0.00, 9.17},
	};
} // namespace

TEST(AutoTuneTrace, TheGameGettingHeavierDuringATrialIsNotARememberedRejection)
{
	// Shadow of the Colossus on the RG477V at 5x, 86% speed. Resolution 5x -> 4x runs at 100% for the settle
	// and the first windows, and then the game gets heavier: EE time per frame rises from 10.5 to 13.5 ms and the
	// speed drops to 73 ... 77%. Against the 86% baseline that reads as a loss, with the windows in two tight
	// lumps (so the median-based noise is small), but the loss is the scene, not the step. It must not be
	// written to the game's file as "resolution 4x did not help".
	TraceRig rig;
	rig.state.resolution = 5.0;
	rig.WarmUp();
	rig.Feed(kSotcResolution4);

	const AutoTuneAction* start = rig.First(Kind::StartTrial);
	ASSERT_NE(start, nullptr);
	EXPECT_EQ(start->lever, AutoTuneLever::Resolution);
	EXPECT_EQ(start->value, 4.0);
	EXPECT_EQ(start->bottleneck, AutoTuneBottleneck::Gpu) << "no GPU timer: the EE blocked on the GS";

	const AutoTuneAction* revert = rig.First(Kind::Revert);
	ASSERT_NE(revert, nullptr);
	EXPECT_EQ(revert->lever, AutoTuneLever::Resolution);
	EXPECT_FALSE(revert->measured) << "not written to the game's file";
	EXPECT_TRUE(revert->inconclusive);
	EXPECT_TRUE(revert->retry) << "to be measured again against a fresh baseline";
}

TEST(AutoTuneTrace, AfterTheDriftTheStepIsMeasuredAgainAgainstAFreshBaselineAndKept)
{
	TraceRig rig;
	rig.state.resolution = 5.0;
	rig.WarmUp();
	rig.Feed(kSotcResolution4);

	// The undone trial is not in the session's list of failures, so the same step is tried again against a
	// baseline taken in the heavy scene (52%).
	ASSERT_EQ(rig.Count(Kind::StartTrial), 2u);
	const AutoTuneAction& again = rig.actions[rig.actions.size() - 1];
	ASSERT_EQ(again.kind, Kind::StartTrial);
	EXPECT_EQ(again.lever, AutoTuneLever::Resolution);
	EXPECT_EQ(again.value, 4.0);
	EXPECT_NEAR(again.speed_before, 52.0, 1.0);

	// The trace has no 4x windows of the heavy scene beyond the ones it measured; those are what the retry sees.
	for (int i = 0; i < 20; i++)
		rig.Feed(kSotcHeavyAt4x[static_cast<size_t>(i) % (sizeof(kSotcHeavyAt4x) / sizeof(kSotcHeavyAt4x[0]))]);
	const AutoTuneAction* keep = rig.First(Kind::Keep);
	ASSERT_NE(keep, nullptr) << "77% against 52% is a clear gain";
	EXPECT_EQ(keep->lever, AutoTuneLever::Resolution);
	EXPECT_GT(keep->gain, 0.40);
	EXPECT_EQ(rig.Count(Kind::Revert), 1u);
}

TEST(AutoTuneTrace, BasicToMinimumIsStillTriedAndKeptWhereTheGsThreadIsTheLimit)
{
	// Black on the MQ65: the GS thread is the limit (MTGS at 94%). Minimum blending cuts the GS thread's time and
	// the speed rises.
	TraceRig rig;
	rig.state.blending_level = 1;
	rig.WarmUp();
	rig.Feed(kBlackBlending);

	const AutoTuneAction* start = rig.First(Kind::StartTrial);
	ASSERT_NE(start, nullptr);
	EXPECT_EQ(start->lever, AutoTuneLever::Blending);
	EXPECT_EQ(start->value, 0.0);
	EXPECT_EQ(start->bottleneck, AutoTuneBottleneck::GsCpu);

	const AutoTuneAction* keep = rig.First(Kind::Keep);
	ASSERT_NE(keep, nullptr);
	EXPECT_EQ(keep->lever, AutoTuneLever::Blending);
	EXPECT_GT(keep->gain, 0.05);
}

TEST(AutoTuneTrace, AReadbackStallGetsTheDownloadModeFirst)
{
	// OutRun 2006 on the MQ65: the EE waits on the GS 60% of the time while MTGS is at 61% and the GPU at 41%.
	// That reads as the GPU, and a readback stall is cured by the download mode (Asynchronous). It goes first.
	// The trace has no GPU-wait column; a readback stall that Asynchronous cures is one the GS thread waits on, so the
	// windows are given what a game that reads back in each frame it draws counts.
	TraceRig rig;
	rig.gpu_waits_per_frame = 0.5;
	rig.state.download_mode = AutoTuneDownloadMode::Accurate;
	rig.state.blending_level = 1;
	rig.WarmUp();
	rig.Feed(kOutRunDownloadMode);

	const AutoTuneAction* start = rig.First(Kind::StartTrial);
	ASSERT_NE(start, nullptr);
	EXPECT_EQ(start->bottleneck, AutoTuneBottleneck::Gpu);
	EXPECT_EQ(start->lever, AutoTuneLever::DownloadMode);
	EXPECT_EQ(start->value, static_cast<double>(AutoTuneDownloadMode::Asynchronous));

	const AutoTuneAction* keep = rig.First(Kind::Keep);
	ASSERT_NE(keep, nullptr);
	EXPECT_GT(keep->gain, 0.30);
	EXPECT_EQ(rig.Count(Kind::StartTrial), 1u) << "and nothing else had to be tried first";
}

TEST(AutoTuneTrace, AGsThreadThatWaitsOnNoReadbackIsNotOfferedNoReadbacks)
{
	// The download mode has nothing to remove here. What the GS thread's class has left is the blending's step to Minimum.
	TraceRig rig;
	rig.state.download_mode = AutoTuneDownloadMode::Asynchronous;
	rig.state.blending_level = 1;
	rig.WarmUp();
	rig.Feed(kSm3NightNoReadbacks);

	const AutoTuneAction* start = rig.First(Kind::StartTrial);
	ASSERT_NE(start, nullptr);
	EXPECT_EQ(start->bottleneck, AutoTuneBottleneck::GsCpu);
	EXPECT_EQ(start->lever, AutoTuneLever::Blending);
	EXPECT_EQ(start->value, 0.0);
}

TEST(AutoTuneTrace, NothingLeftToTryIsSaidOnceEvenWhenTheClassFlipsNearTheSaturationLine)
{
	// Spider-Man 3 on the RG477V: the back thread is on, every download mode and the blending are known not to
	// help, so there is nothing to try. The back thread sits at 91-94% of a core against the 90% line; two
	// windows at 85% pull the four-window mean under it and the class flips from GS (CPU) to GPU. The "nothing
	// left to try" message must still be said once, not again after the flip.
	// The warm-up is 10.4 s so that it ends at the 21st window of the trace, as it did in the recorded session.
	AutoTunePolicy policy = RoundOnePolicy();
	policy.warmup_seconds = 10.4;
	TraceRig rig(policy);
	rig.state.download_mode = AutoTuneDownloadMode::Accurate;
	rig.state.blending_level = 1;
	rig.state.rejected = {{AutoTuneLever::DownloadMode, static_cast<double>(AutoTuneDownloadMode::Asynchronous)},
		{AutoTuneLever::DownloadMode, static_cast<double>(AutoTuneDownloadMode::NoReadbacks)},
		{AutoTuneLever::DownloadMode, static_cast<double>(AutoTuneDownloadMode::Disabled)}, {AutoTuneLever::Blending, 0.0}};
	rig.Feed(kSm3Relaunch);

	ASSERT_EQ(rig.Count(Kind::Exhausted), 1u);
	EXPECT_EQ(rig.First(Kind::Exhausted)->bottleneck, AutoTuneBottleneck::GsCpu);
	EXPECT_EQ(rig.Count(Kind::StartTrial), 0u);
}
