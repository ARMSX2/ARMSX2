// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "SPU2/defs.h"
#include "SPU2/spu2.h" // hopefully temporary, until I resolve lClocks depdendency
#include "IopMem.h"

#include <cstddef>
#include <cstring>

namespace SPU2Savestate
{
	// Arbitrary ID to identify SPU2 saves.
	static constexpr u32 SAVE_ID = 0x1227521;

	// versioning for saves.
	// Increment this when changes to the savestate system are made.
	static constexpr u32 SAVE_VERSION = 0x000e;

	static void wipe_the_cache()
	{
		memset(pcm_cache_data, 0, pcm_BlockCount * sizeof(PcmCacheEntry));
	}
} // namespace SPU2Savestate

struct SPU2Savestate::DataBlock
{
	u32 spu2id;          // SPU2 state identifier lets ZeroGS/PeopsSPU2 know this isn't their state)
	u8 unkregs[0x10000]; // SPU2 raw register memory
	u8 mem[0x200000];    // SPU2 raw sample memory

	u32 version; // SPU2 version identifier
	V_Core Cores[2];
	V_SPDIF Spdif;
	u16 OutPos;
	u16 InputPos;
	u32 Cycles;
	u64 lClocks;
	int PlayMode;
};

s32 SPU2Savestate::FreezeIt(DataBlock& spud)
{
	spud.spu2id = SAVE_ID;
	spud.version = SAVE_VERSION;

	memcpy(spud.unkregs, spu2regs, sizeof(spud.unkregs));
	memcpy(spud.mem, _spu2mem, sizeof(spud.mem));

	memcpy(spud.Cores, Cores, sizeof(Cores));
	memcpy(&spud.Spdif, &Spdif, sizeof(Spdif));

	// Convert pointers to offsets so we can safely restore them when loading.
	// We use -1 for null, and anything else as an offset from iop memory.
#define FIX_POINTER(x) \
	if (!(x)) \
	{ \
		x = reinterpret_cast<decltype(x)>(-1); \
	} \
	else \
	{ \
		pxAssert(reinterpret_cast<const u8*>((x)) >= iopPhysMem(0) && reinterpret_cast<const u8*>((x)) < iopPhysMem(0) + Ps2MemSize::ExposedIopRam); \
		x = reinterpret_cast<decltype(x)>(reinterpret_cast<const u8*>((x)) - iopPhysMem(0)); \
	}

	for (u32 i = 0; i < 2; i++)
	{
		V_Core& core = spud.Cores[i];
		FIX_POINTER(core.DMAPtr);
		FIX_POINTER(core.DMARPtr);
	}

#undef FIX_POINTER

	spud.OutPos = OutPos;
	spud.InputPos = InputPos;
	spud.Cycles = Cycles;
	spud.lClocks = lClocks;
	spud.PlayMode = PlayMode;

	// note: Don't save the cache.  PCSX2 doesn't offer a safe method of predicting
	// the required size of the savestate prior to saving, plus this is just too
	// "implementation specific" for the intended spec of a savestate.  Let's just
	// force the user to rebuild their cache instead.

	return 0;
}

#ifdef PCSX2_RECOMPILER_TESTS
// Test-only, for ee_divtrace::FingerprintIop. Fills 'out' with the block
// SPU2freeze(Save) writes, with the one process-dependent part made stable:
// V_Voice::SBuffer is a raw pointer into pcm_cache_data that FreezeIt copies
// as it is (ThawIt rebuilds it from NextA), so it moves with ASLR. It becomes
// the byte offset into pcm_cache_data, or ~0 for null. DMAPtr/DMARPtr are
// already offsets after FreezeIt. Nothing is mixed or run: TimeUpdate and the
// ADPCM cache are not touched.
void SPU2freezeForFingerprint(std::vector<u8>& out)
{
	out.assign(sizeof(SPU2Savestate::DataBlock), 0);
	auto& spud = *reinterpret_cast<SPU2Savestate::DataBlock*>(out.data());
	SPU2Savestate::FreezeIt(spud);

	const u8* const cache_lo = reinterpret_cast<const u8*>(pcm_cache_data);
	const u8* const cache_hi = cache_lo + sizeof(pcm_cache_data);
	for (V_Core& core : spud.Cores)
	{
		for (V_Voice& vc : core.Voices)
		{
			const u8* const p = reinterpret_cast<const u8*>(vc.SBuffer);
			uptr v;
			if (!p)
				v = ~static_cast<uptr>(0);
			else if (p >= cache_lo && p < cache_hi)
				v = static_cast<uptr>(p - cache_lo);
			else
				v = ~static_cast<uptr>(1); // not in the cache: keep it distinct from null
			vc.SBuffer = reinterpret_cast<s16*>(v);
		}
	}
}
#endif

s32 SPU2Savestate::ThawIt(DataBlock& spud)
{
	// A state does not say whether an interrupt waits for the end of a DMA. One that waits now is of the game so far.
	ClearIrqCallDMA();

	if (spud.spu2id != SAVE_ID || spud.version < SAVE_VERSION)
	{
		fprintf(stderr, "\n*** SPU2 Warning:\n");
		if (spud.spu2id == SAVE_ID)
			fprintf(stderr, "\tSavestate version is from an older version of PCSX2.\n");
		else
			fprintf(stderr, "\tThe savestate you are trying to load is incorrect or corrupted.\n");

		fprintf(stderr,
				"\tAudio may not recover correctly.  Save your game to memorycard, reset,\n\n"
				"\tand then continue from there.\n\n");

		// Do *not* reset the cores.
		// We'll need some "hints" as to how the cores should be initialized, and the
		// only way to get that is to use the game's existing core settings and hope
		// they kinda match the settings for the savestate (IRQ enables and such).

		// adpcm cache : Clear all the cache flags and buffers.

		wipe_the_cache();
	}
	else
	{
		memcpy(spu2regs, spud.unkregs, sizeof(spud.unkregs));
		memcpy(_spu2mem, spud.mem, sizeof(spud.mem));

		memcpy(Cores, spud.Cores, sizeof(Cores));
		memcpy(&Spdif, &spud.Spdif, sizeof(Spdif));

		// Reverse the pointer offset from above.
#define FIX_POINTER(x) \
	if ((x) == reinterpret_cast<decltype(x)>(-1)) \
	{ \
		x = nullptr; \
	} \
	else \
	{ \
		pxAssert(reinterpret_cast<size_t>((x)) <= 0x1fffff); \
		x = reinterpret_cast<decltype(x)>(iopPhysMem(0) + reinterpret_cast<size_t>((x))); \
	}

		for (u32 i = 0; i < 2; i++)
		{
			V_Core& core = Cores[i];
			FIX_POINTER(core.DMAPtr);
			FIX_POINTER(core.DMARPtr);
		}

#undef FIX_POINTER

		OutPos = spud.OutPos;
		InputPos = spud.InputPos;
		Cycles = spud.Cycles;
		lClocks = spud.lClocks;
		PlayMode = spud.PlayMode;

		wipe_the_cache();

		// Go through the V_Voice structs and recalculate SBuffer pointer from
		// the NextA setting.

		for (int c = 0; c < 2; c++)
		{
			for (int v = 0; v < 24; v++)
			{
				const int cacheIdx = Cores[c].Voices[v].NextA / pcm_WordsPerBlock;
				Cores[c].Voices[v].SBuffer = pcm_cache_data[cacheIdx].Sampledata;
			}
		}
	}
	return 0;
}

s32 SPU2Savestate::SizeIt()
{
	return sizeof(DataBlock);
}

// A voice that is partway through an ADPCM block plays it from pcm_cache_data, which the SPU2 block leaves out and
// ThawIt wipes, so after a load it would play the rest of that block as silence. This keeps each voice's block, or
// that it has none. It is a state entry of its own: a state without it loads as before.
namespace
{
	struct VoiceBlocks
	{
		u32 version;
		u32 line[2][V_Core::NumVoices]; // index into pcm_cache_data, or ~0 for no block
		s16 samples[2][V_Core::NumVoices][pcm_DecodedSamplesPerBlock];
	};
	constexpr u32 VOICE_BLOCKS_VERSION = 1;
	constexpr u32 NO_BLOCK = ~0u;
} // namespace

s32 SPU2freezeVoiceBlocks(FreezeAction mode, freezeData* data)
{
	if (mode == FreezeAction::Size)
	{
		data->size = sizeof(VoiceBlocks);
		return 0;
	}
	if (!data->data || data->size < static_cast<int>(sizeof(VoiceBlocks)))
		return -1;

	VoiceBlocks& vb = *reinterpret_cast<VoiceBlocks*>(data->data);
	if (mode == FreezeAction::Save)
	{
		std::memset(&vb, 0, sizeof(vb));
		vb.version = VOICE_BLOCKS_VERSION;
	}
	else if (vb.version != VOICE_BLOCKS_VERSION)
	{
		return 0;
	}

	for (int c = 0; c < 2; c++)
	{
		for (u32 v = 0; v < V_Core::NumVoices; v++)
		{
			V_Voice& vc = Cores[c].Voices[v];
			if (mode == FreezeAction::Save)
			{
				vb.line[c][v] = NO_BLOCK;
				if (!vc.SBuffer)
					continue;
				const auto* entry = reinterpret_cast<const PcmCacheEntry*>(
					reinterpret_cast<const u8*>(vc.SBuffer) - offsetof(PcmCacheEntry, Sampledata));
				vb.line[c][v] = static_cast<u32>(entry - pcm_cache_data);
				std::memcpy(vb.samples[c][v], vc.SBuffer, sizeof(vb.samples[c][v]));
			}
			else if (vb.line[c][v] < static_cast<u32>(pcm_BlockCount))
			{
				PcmCacheEntry& entry = pcm_cache_data[vb.line[c][v]];
				std::memcpy(entry.Sampledata, vb.samples[c][v], sizeof(entry.Sampledata));
				vc.SBuffer = entry.Sampledata;
			}
			else
			{
				vc.SBuffer = nullptr;
			}
		}
	}
	return 0;
}
