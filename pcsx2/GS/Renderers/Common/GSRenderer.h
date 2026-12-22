// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSFieldShow.h"
#include "GS/GSState.h"
#include "GS/MultiISA.h"
#include "GS/Renderers/Common/GSFieldShiftDetector.h"
#include "GS/Renderers/Common/GSPresentationPolicy.h"
#include <memory>
#include <optional>
#include <string>

MULTI_ISA_DEF(class GSSwPrimRenderFunctions;)

class GSRenderer : public GSState
{
	// The software prim render reads the drawing state through a GSRenderer reference, so its
	// friendship has to sit here and not on one derived renderer: any hardware renderer can
	// send draws down that road.
	MULTI_ISA_FRIEND(GSSwPrimRenderFunctions)

private:
	enum class MergeMode
	{
		Full,
		SkipFinalComposition,
		InterlaceHistoryOnly,
	};

	template <MergeMode mode>
	bool Merge(int field);
	bool BeginPresentFrame(bool frame_skip);
	void EndPresentFrame();

	u64 m_shader_time_start = 0;

	std::string m_snapshot;
	/// What the queued request asked for, 0 for a screenshot only. Distinct from m_dump_frames on
	/// purpose: a request must never reach into a recording that is already running.
	u32 m_snapshot_dump_frames = 0;
	/// The queued request asked for no OSD messages; copied to m_dump_quiet when its dump opens.
	bool m_snapshot_quiet = false;
	bool m_dump_quiet = false;
	/// Frames the open dump still owes. Owned by the recording, set once when it is created.
	u32 m_dump_frames = 0;
	u32 m_skipped_duplicate_frames = 0;
	/// Frame Skip's place in its round, counted in fields duplicate skipping keeps; 0 is presented. GS thread only.
	u32 m_manual_frameskip_phase = 0;
	/// The max-presented-FPS cap. GS thread only.
	GSPresentCap m_present_cap;
	// Tracking draw counters for idle frame detection.
	u64 m_last_draw_n = 0;
	u64 m_last_transfer_n = 0;

	/// The field SubmitVsync() was told to show at its packet.
	std::optional<GSFieldShow::Field> m_show_at_vsync;
	/// A new picture was shown since the last vsync packet.
	bool m_new_picture = false;
	/// A field with a new picture was shown since the last present.
	bool m_picture_since_present = false;
	/// The presented-FPS cap left out the last show.
	bool m_fps_cap_present_skip = false;

	/// Length of the current run of blank (nothing-to-merge) frames, reset by the first frame that
	/// produces output. Feeds ShouldSkipAndroidBlankFrame — a lone alternating blank is an
	/// interlaced-field artefact, while a RUN of them is a real fade the game is drawing. GS thread
	/// only. Ported alongside the presentation policy from sashkinbro/EmuCoreX.
	u32 m_consecutive_blank_frames = 0;

	/// Whether this title moves its projection half a display line between fields. Only consulted
	/// where the field render is presented directly (integer upscale of 2 or more), where that
	/// shift is the only correction the merge still makes. GS thread only.
	GSFieldShiftDetector m_field_shift;

	/// A movie is playing while the IPU has decoded a picture within the last VIDEO_MERGES merges:
	/// the decode count last seen, and the merges left. GS thread only.
	static constexpr int VIDEO_MERGES = 30;
	u32 m_video_decode_count = 0;
	int m_video_merges_left = 0;

protected:
	GSVector2i m_real_size{0, 0};

	virtual GSTexture* GetOutput(int i, float& scale, int& y_offset) = 0;
	virtual GSTexture* GetFeedbackOutput(float& scale) { return nullptr; }

public:
	GSRenderer();
	virtual ~GSRenderer();

	virtual void Reset(bool hardware_reset) override;

	virtual void Destroy();

	/// Hands the device back everything this renderer holds from it, for a device that is destroyed
	/// and replaced under a renderer that stays (GSreopen after a device loss). Anything kept would be
	/// used later with the new device, which does not own it.
	virtual void ReleaseDeviceObjects();

	/// The field-shift detector, for tests.
	GSFieldShiftDetector& GetFieldShiftDetector() { return m_field_shift; }

	virtual void UpdateRenderFixes();

	/// What belongs to every vsync packet: ageing, the counts behind the speed, snapshots and dumps.
	virtual void VSync(u32 field, bool registers_written, bool idle_frame);
	virtual void PreparePacingTransfer() {}
	/// Merges and presents a field, at its packet or later (GSFieldShow). Behind a drain of the back queue.
	virtual void ShowField(const GSFieldShow::Field& show);
	void SubmitVsync(u32 field, bool registers_written, const std::optional<GSFieldShow::Field>& show);
	void ExecVsyncRecord(const GSBackQueue::VsyncRecord& rec) override;
	virtual bool CanUpscale() { return false; }
	virtual float GetUpscaleMultiplier() { return 1.0f; }
	virtual float GetTextureScaleFactor() { return 1.0f; }
	GSVector2i GetInternalResolution();
	float GetModXYOffset();

	virtual GSTexture* LookupPaletteSource(u32 CBP, u32 CPSM, u32 CBW, GSVector2i& offset, float* scale, const GSVector2i& size);

	bool IsIdleFrame() const;

	bool SaveSnapshotToMemory(u32 window_width, u32 window_height, bool apply_aspect, bool crop_borders,
		u32* width, u32* height, std::vector<u32>* pixels);

	// False if a snapshot is already queued and this request was dropped.
	bool QueueSnapshot(const std::string& path, const u32 gsdump_frames, bool quiet = false);
	// True while a dump is open and taking frames. A queued snapshot does not count: the
	// dump is not created until the VSync that services it.
	bool IsDumpRecording() const { return static_cast<bool>(m_dump); }
	void StopGSDump(bool close_now = false);
	void PresentCurrentFrame();
};

extern std::unique_ptr<GSRenderer> g_gs_renderer;
