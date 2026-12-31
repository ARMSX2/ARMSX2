// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "Config.h"
#include "SaveState.h"
#include "IopCounters.h"

#include <memory>

struct Pcsx2Config;

class AudioStream;

namespace SPU2
{
/// PS2/Native Sample Rate.
static constexpr u32 SAMPLE_RATE = 48000;

/// PSX Mode Sample Rate.
static constexpr u32 PSX_SAMPLE_RATE = 44100;

/// Open/close, call at VM startup/shutdown.
bool Open();
void Close();

/// Reset, rebooting VM or going into PSX mode.
void Reset(bool psxmode);

/// Identifies any configuration changes and applies them.
void CheckForConfigChanges(const Pcsx2Config& old_config);

/// Returns the current output volume, irrespective of the configuration.
u32 GetOutputVolume();

/// Directly updates the output volume without going through the configuration.
void SetOutputVolume(u32 volume);

/// Sets up muting and unmuting and reports success or failure.
bool SetOutputMuted(const bool muted);

/// Returns true if the output is muted (distinct from 0%).
bool IsOutputMuted();

/// Swaps the final stereo output channels (L<->R) for devices forced into
/// reverse-landscape (flipped physical speakers, e.g. Clamp pad).
void SetSwapChannels(bool swap);

/// Returns true if the final stereo output is L<->R swapped.
bool IsSwapChannels();

/// Updates the current volume based on running state.
void UpdateOutputVolume();

/// Saves the current volume based on running state.
void SaveOutputVolume();

/// Pauses/resumes the output stream.
void SetOutputPaused(bool paused);

/// When suppressed, SetOutputPaused() is a no-op so the audio device stays
/// running across a transient VM park (e.g. settings-apply), preventing the
/// OS from reclaiming the low-latency stream during a long park.
void SetOutputPauseSuppressed(bool suppressed);

/// While the app is in the background, a paused VM pauses its output even when
/// suppressed. Takes effect at the next UpdateOutputPaused() or pause edge.
void SetOutputBackgrounded(bool backgrounded);

/// Brings the output stream in line with the VM state and the two flags above.
/// CPU thread only.
void UpdateOutputPaused();

/// Clears output buffers in no-sync mode, prevents long delays after fast forwarding.
void OnTargetSpeedChanged();

/// The standard volume is for normal play at any nominal speed, synced to the host refresh or not.
/// Turbo, slow motion, unlimited and fast boot (the nominal mode at target speed 0) use the
/// fast-forward volume.
constexpr bool UsesStandardVolume(LimiterModeType mode, float target_speed)
{
	return mode == LimiterModeType::Nominal && target_speed > 0.0f;
}

/// Re-applies the volume after a limiter mode change that left the target speed as it was.
void OnVolumeSlotChanged();

/// Returns true if we're currently running in PSX mode.
bool IsRunningPSXMode();

/// Returns the current sample rate the SPU2 is operating at.
u32 GetConsoleSampleRate();

	// libretro: direct access to the output stream so the frontend can pull
	// mixed frames from retro_run.
	AudioStream* GetOutputStream();
} // namespace SPU2

void SPU2write(u32 mem, u16 value);
u16 SPU2read(u32 mem);

void SPU2async();
s32 SPU2freeze(FreezeAction mode, freezeData* data);
// The decoded ADPCM block each voice is partway through, which SPU2freeze leaves out. Load after SPU2freeze.
s32 SPU2freezeVoiceBlocks(FreezeAction mode, freezeData* data);

#ifdef PCSX2_RECOMPILER_TESTS
// ee_divtrace::FingerprintIop: the block SPU2freeze(Save) writes, with the host
// pointers in it turned into offsets. Read-only on the SPU2. See the definition.
void SPU2freezeForFingerprint(std::vector<u8>& out);
#endif

// Partial restore from a legacy-format (AetherSX2-era) SPU2 block, whose tail
// cannot be replayed. See the definition for what is and is not kept.
s32 SPU2freezeLegacy(const void* data, size_t size);

void SPU2readDMA4Mem(u16* pMem, u32 size);
void SPU2writeDMA4Mem(u16* pMem, u32 size);
void SPU2interruptDMA4();
void SPU2interruptDMA7();
void SPU2readDMA7Mem(u16* pMem, u32 size);
void SPU2writeDMA7Mem(u16* pMem, u32 size);

extern u64 lClocks;

extern void CounterUpdate(u32 DMAICounter);
// With can_owe, samples nothing can notice yet wait for spu2MixOwed(). Call that before looking at or changing the SPU2.
extern void TimeUpdate(u64 cClocks, bool can_owe = false);
extern void spu2MixOwed();
extern void SPU2_FastWrite(u32 rmem, u16 value);

