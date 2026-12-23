// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Achievements.h"
#include "BuildVersion.h"
#include "CDVD/CDVD.h"
#include "COP0.h"
#include "Cache.h"
#include "Config.h"
#include "Counters.h"
#include "DebugTools/Breakpoints.h"
#include "DebugTools/PineCheckpoint.h"
#include "DebugTools/SymbolImporter.h"
#include "Elfheader.h"
#include "GS.h"
#include "GS/GS.h"
#include "Host.h"
#include "IopThread/IopThreadVm.h"
#include "MTGS.h"
#include "MTVU.h"
#include "Patch.h"
#include "R3000A.h"
#include "SIO/Multitap/MultitapProtocol.h"
#include "SIO/Pad/Pad.h"
#include "SIO/Sio.h"
#include "SIO/Sio0.h"
#include "SIO/Sio2.h"
#include "SPU2/spu2.h"
#include "SaveState.h"
#include "DEV9/ACJV.h"
#include "DEV9/ACRAM.h"
#include "DEV9/ACSRAM.h"
#include "DEV9/DEV9.h"
#include "common/ARCADE.h"
#include "SaveStateLegacy.h"
#include "StateWrapper.h"
#include "USB/USB.h"
#include "VMManager.h"
#include "VUmicro.h"
#include "ps2/BiosTools.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/ScopedGuard.h"
#include "common/StringUtil.h"
#include "common/ZipHelpers.h"

#include "IconsFontAwesome.h"
#include "fmt/format.h"

#include <algorithm>
#include <array>
#include <csetjmp>
#include <set>
#include <png.h>

using namespace R5900;

static tlbs s_tlb_backup[std::size(tlb)];
static bool s_partly_loaded = false;

static void PreLoadPrep()
{
	// ensure everything is in sync before we start overwriting stuff.
	if (THREAD_VU1)
		vu1Thread.WaitVU();
	MTGS::WaitGS(false);

	// The hard disk would write into the loaded memory otherwise.
	DEV9reset();

	// backup current TLBs, since we're going to overwrite them all. After a load that failed part way, the TLBs are the
	// ones of that state, and the ones that are mapped are still in the backup.
	if (!s_partly_loaded)
		std::memcpy(s_tlb_backup, tlb, sizeof(s_tlb_backup));

	// clear protected pages, since we don't want to fault loading EE memory
	mmap_ResetBlockTracking();

	VMManager::Internal::ClearCPUExecutionCaches();
}

static void PostLoadPrep()
{
	resetCache();
//	WriteCP0Status(cpuRegs.CP0.n.Status.val);
	RestoreTLBMappings(s_tlb_backup);

	if (EmuConfig.Gamefixes.GoemonTlbHack) GoemonPreloadTlb();
	CBreakPoints::SetSkipFirst(BREAKPOINT_EE, 0);
	CBreakPoints::SetSkipFirst(BREAKPOINT_IOP, 0);

	ResetVSyncRate();

	// The recent VI writes behind the VU branch hazard are not in the state.
	std::memset(VU0.VIWrites, 0, sizeof(VU0.VIWrites));
	std::memset(VU1.VIWrites, 0, sizeof(VU1.VIWrites));

	// The state brought its own EE cycle counter and IOP slice books.
	IopThread::ResyncClocks();

	vu1StateLoaded(); // starts VU1, so all that VU1 has must be loaded

	if (VMManager::Internal::HasBootedELF())
		R5900SymbolImporter.OnElfLoadedInMemory();
}

// --------------------------------------------------------------------------------------
//  SaveStateBase  (implementations)
// --------------------------------------------------------------------------------------
SaveStateBase::SaveStateBase(VmStateBuffer& memblock)
	: m_memory(memblock)
	, m_version(g_SaveVersion)
	, m_vu1_thread(THREAD_VU1)
{
}

void SaveStateBase::PrepBlock(int size)
{
	if (m_error)
		return;

	const int end = m_idx + size;
	if (IsSaving())
	{
		if (static_cast<u32>(end) >= m_memory.size())
			m_memory.resize(static_cast<u32>(end));
	}
	else
	{
		if (m_memory.size() < static_cast<u32>(end))
		{
			Console.Error("(SaveStateBase) Buffer overflow in PrepBlock(), expected %d got %zu", end, m_memory.size());
			m_error = true;
		}
	}
}

bool SaveStateBase::FreezeTag(const char* src)
{
	if (m_error)
		return false;

	char tagspace[32];
	pxAssertMsg(std::strlen(src) < (sizeof(tagspace) - 1), "Tag name exceeds the allowed length");

	std::memset(tagspace, 0, sizeof(tagspace));
	StringUtil::Strlcpy(tagspace, src, sizeof(tagspace));
	Freeze(tagspace);

	if (std::strcmp(tagspace, src) != 0)
	{
		Console.Error(fmt::format("Savestate data corruption detected while reading tag: {}", src));
		m_error = true;
		return false;
	}

	return true;
}

bool SaveStateBase::FreezeBios()
{
	if (!FreezeTag("BIOS"))
		return false;

	// Check the BIOS, and issue a warning if the bios for this state
	// doesn't match the bios currently being used (chances are it'll still
	// work fine, but some games are very picky).

	u32 bioscheck = BiosChecksum;
	char biosdesc[256];
	std::memset(biosdesc, 0, sizeof(biosdesc));
	StringUtil::Strlcpy(biosdesc, BiosDescription, sizeof(biosdesc));

	Freeze(bioscheck);
	Freeze(biosdesc);

	if (bioscheck != BiosChecksum)
	{
		Console.Error("\n  Warning: BIOS Version Mismatch, savestate may be unstable!");
		Console.Error(
			"    Current BIOS:   %s (crc=0x%08x)\n"
			"    Savestate BIOS: %s (crc=0x%08x)\n",
			BiosDescription.c_str(), BiosChecksum,
			biosdesc, bioscheck
		);
	}

	return IsOkay();
}

bool SaveStateBase::FreezeInternals(Error* error)
{
	// Print this until the MTVU problem in gifPathFreeze is taken care of (rama)
	if (THREAD_VU1)
		Console.Warning("MTVU speedhack is enabled, saved states may not be stable");

	if (!vmFreeze())
		return false;

	// Second Block - Various CPU Registers and States
	// -----------------------------------------------
	if (!FreezeTag("cpuRegs"))
		return false;

	Freeze(cpuRegs);		// cpu regs + COP0
	Freeze(psxRegs);		// iop regs

	fpuRegistersWire fpu_wire;
	if (IsSaving())
		fpuRegsToWire(fpu_wire);
	Freeze(fpu_wire);
	if (IsLoading())
		fpuRegsFromWire(fpu_wire);

	Freeze(tlb);			// tlbs
	if (IsSaving())
		Freeze(cachedTlbs);
	else
		FreezeSkip(sizeof(cachedTlbs)); // Rebuilt from tlb after loading.
	Freeze(AllowParams1);	//OSDConfig written (Fast Boot)
	Freeze(AllowParams2);

	// Third Block - Cycle Timers and Events
	// -------------------------------------
	if (!FreezeTag("Cycles"))
		return false;

	Freeze(EEsCycle);
	Freeze(EEoCycle);
	Freeze(nextDeltaCounter);
	Freeze(nextStartCounter);
	Freeze(psxNextStartCounter);
	Freeze(psxNextDeltaCounter);

	// Fourth Block - EE-related systems
	// ---------------------------------
	if (!FreezeTag("EE-Subsystems"))
		return false;

	bool okay = rcntFreeze();
	okay = okay && memFreeze(error);
	okay = okay && gsFreeze();
	okay = okay && vuMicroFreeze();
	okay = okay && vuJITFreeze();
	okay = okay && vif0Freeze();
	okay = okay && vif1Freeze();
	okay = okay && sifFreeze();
	okay = okay && ipuFreeze();
	okay = okay && ipuDmaFreeze();
	okay = okay && gifFreeze();
	okay = okay && gifDmaFreeze();
	okay = okay && sprFreeze();
	okay = okay && mtvuFreeze();
	if (!okay)
		return false;

	// Fifth Block - iop-related systems
	// ---------------------------------
	if (!FreezeTag("IOP-Subsystems"))
		return false;

	FreezeMem(iopMem->Sif, sizeof(iopMem->Sif));		// iop's sif memory (not really needed, but oh well)

	okay = okay && psxRcntFreeze();

	// TODO: move all the others over to StateWrapper too...
	if (!okay)
		return false;
	{
		// This is horrible. We need to move the rest over...
		std::optional<StateWrapper::VectorMemoryStream> save_stream;
		std::optional<StateWrapper::ReadOnlyMemoryStream> load_stream;
		if (IsSaving())
			save_stream.emplace();
		else
			load_stream.emplace(&m_memory[m_idx], static_cast<int>(m_memory.size()) - m_idx);

		StateWrapper sw(IsSaving() ? static_cast<StateWrapper::IStream*>(&save_stream.value()) :
									 static_cast<StateWrapper::IStream*>(&load_stream.value()),
			IsSaving() ? StateWrapper::Mode::Write : StateWrapper::Mode::Read, g_SaveVersion);

		okay = okay && g_Sio0.DoState(sw);
		okay = okay && g_Sio2.DoState(sw);
		okay = okay && g_MultitapArr.at(0).DoState(sw);
		okay = okay && g_MultitapArr.at(1).DoState(sw);

		if (!okay || !sw.IsGood())
			return false;

		if (IsSaving())
		{
			FreezeMem(const_cast<u8*>(save_stream->GetBuffer().data()), save_stream->GetPosition());
		}
		else
		{
			const int new_idx = m_idx + static_cast<int>(load_stream->GetPosition());
			if (static_cast<size_t>(new_idx) >= m_memory.size())
				return false;

			m_idx = new_idx;
		}
	}

	okay = okay && cdrFreeze();
	okay = okay && cdvdFreeze();

	// technically this is HLE BIOS territory, but we don't have enough such stuff
	// to merit an HLE Bios sub-section... yet.
	okay = okay && deci2Freeze();

	okay = okay && InputRecordingFreeze();

	okay = okay && handleFreeze(); //file handles

	return okay;
}


// --------------------------------------------------------------------------------------
//  memSavingState (implementations)
// --------------------------------------------------------------------------------------
// uncompressed to/from memory state saves implementation

memSavingState::memSavingState(VmStateBuffer& save_to)
	: SaveStateBase(save_to)
{
}

// Saving of state data
void memSavingState::FreezeMem(void* data, int size)
{
	if (!size) return;

	const int new_size = m_idx + size;
	if (static_cast<u32>(new_size) > m_memory.size())
		m_memory.resize(static_cast<u32>(new_size));

	std::memcpy(&m_memory[m_idx], data, size);
	m_idx += size;
}

// --------------------------------------------------------------------------------------
//  memLoadingState  (implementations)
// --------------------------------------------------------------------------------------
memLoadingState::memLoadingState(const VmStateBuffer& load_from)
	: SaveStateBase(const_cast<VmStateBuffer&>(load_from))
{
}

// Loading of state data from a memory buffer...
void memLoadingState::FreezeMem( void* data, int size )
{
	if (static_cast<u32>(m_idx + size) > m_memory.size())
		m_error = true;

	if (m_error)
	{
		std::memset(data, 0, size);
		return;
	}

	const u8* const src = &m_memory[m_idx];
	m_idx += size;
	std::memcpy(data, src, size);
}

static const char* EntryFilename_StateVersion = "PCSX2 Savestate Version.id";
static const char* EntryFilename_Screenshot = "Screenshot.png";
static const char* EntryFilename_InternalStructures = "PCSX2 Internal Structures.dat";
static constexpr u32 STATE_PCSX2_VERSION_SIZE = 32;

struct SysState_Component
{
	const char* name;
	int (*freeze)(FreezeAction, freezeData*);
};

static int SysState_MTGSFreeze(FreezeAction mode, freezeData* fP)
{
	MTGS::FreezeData sstate = { fP, 0 };
	MTGS::Freeze(mode, sstate);
	return sstate.retval;
}

static constexpr SysState_Component SPU2_{ "SPU2", SPU2freeze };
static constexpr SysState_Component SPU2VoiceBlocks_{ "SPU2 voice blocks", SPU2freezeVoiceBlocks };
static constexpr SysState_Component GS{ "GS", SysState_MTGSFreeze };

// Whether what was read of an entry is what was saved. A read that meets damage part way returns the bytes before it, like
// one that meets the end, and the checksum is only compared once the end is reached. The read after it fails for both.
static bool EntryIsIntact(zip_file_t* zf)
{
	u8 next;
	return zip_fread(zf, &next, sizeof(next)) >= 0;
}

// Reads an entry of any size. Returns nothing if it is damaged.
static std::optional<std::vector<u8>> ReadWholeEntry(zip_file_t* zf)
{
	std::optional<std::vector<u8>> data(ReadBinaryFileInZip(zf));
	if (data.has_value() && !EntryIsIntact(zf))
		data.reset();
	return data;
}

// `entry_size`, when non-zero, sizes the read from the state file's entry
// rather than from the component. That is what a legacy block needs: it is
// whatever size its era wrote, and the component's own version check is what
// arbitrates it.
static bool SysState_ComponentFreezeIn(zip_file_t* zf, SysState_Component comp, u32 entry_size = 0)
{
	if (!zf)
		return true;

	freezeData fP = { 0, nullptr };
	if (entry_size > 0)
	{
		fP.size = static_cast<int>(entry_size);
		Console.WriteLn("  Loading %s (legacy format, %d bytes)", comp.name, fP.size);
	}
	else
	{
		if (comp.freeze(FreezeAction::Size, &fP) != 0)
			fP.size = 0;

		Console.WriteLn("  Loading %s", comp.name);
	}

	std::unique_ptr<u8[]> data;
	if (fP.size > 0)
	{
		data = std::make_unique<u8[]>(fP.size);
		fP.data = data.get();

		if (zip_fread(zf, data.get(), fP.size) != static_cast<zip_int64_t>(fP.size) || !EntryIsIntact(zf))
		{
			Console.Error(fmt::format("* {}: Failed to decompress save data", comp.name));
			return false;
		}
	}

	if (comp.freeze(FreezeAction::Load, &fP) != 0)
	{
		Console.Error(fmt::format("* {}: Failed to load freeze data", comp.name));
		return false;
	}

	return true;
}

static bool SysState_ComponentFreezeOut(SaveStateBase& writer, SysState_Component comp)
{
	freezeData fP = {};
	if (comp.freeze(FreezeAction::Size, &fP) != 0)
	{
		Console.Error(fmt::format("* {}: Failed to get freeze size", comp.name));
		return false;
	}

	if (fP.size == 0)
		return true;

	const int size = fP.size;
	writer.PrepBlock(size);

	Console.WriteLn("  Saving %s", comp.name);

	fP.data = writer.GetBlockPtr();
	if (comp.freeze(FreezeAction::Save, &fP) != 0)
	{
		Console.Error(fmt::format("* {}: Failed to save freeze data", comp.name));
		return false;
	}

	writer.CommitBlock(size);
	return true;
}

static bool SysState_ComponentFreezeInNew(zip_file_t* zf, const char* name, bool(*do_state_func)(StateWrapper&))
{
	// TODO: We could decompress on the fly here for a little bit more speed.
	std::vector<u8> data;
	if (zf)
	{
		std::optional<std::vector<u8>> optdata(ReadWholeEntry(zf));
		if (optdata.has_value())
			data = std::move(optdata.value());
	}

	StateWrapper::ReadOnlyMemoryStream stream(data.empty() ? nullptr : data.data(), data.size());
	StateWrapper sw(&stream, StateWrapper::Mode::Read, g_SaveVersion);

	return do_state_func(sw);
}

static bool SysState_ComponentFreezeOutNew(SaveStateBase& writer, const char* name, u32 reserve, bool (*do_state_func)(StateWrapper&))
{
	StateWrapper::VectorMemoryStream stream(reserve);
	StateWrapper sw(&stream, StateWrapper::Mode::Write, g_SaveVersion);

	if (!do_state_func(sw))
		return false;

	const int size = static_cast<int>(stream.GetBuffer().size());
	if (size > 0)
	{
		writer.PrepBlock(size);
		std::memcpy(writer.GetBlockPtr(), stream.GetBuffer().data(), size);
		writer.CommitBlock(size);
	}

	return true;
}

// --------------------------------------------------------------------------------------
//  BaseSavestateEntry
// --------------------------------------------------------------------------------------
class BaseSavestateEntry
{
protected:
	BaseSavestateEntry() = default;

public:
	virtual ~BaseSavestateEntry() = default;

	virtual const char* GetFilename() const = 0;
	virtual bool FreezeIn(zip_file_t* zf) const = 0;
	virtual bool FreezeOut(SaveStateBase& writer) const = 0;
	virtual bool IsRequired() const = 0;
	virtual bool ValidCheckpointSize(u64) const { return true; }

	// Whether this entry can be carried over from a legacy-format
	// (AetherSX2-era) save state. When it cannot, the component keeps the
	// state it booted with, and the entry is not required to be present.
	virtual bool SupportsLegacy() const { return true; }

	// Whether this entry is written at all. A component that exists only some of the time (the arcade
	// board) leaves no entry behind when it isn't there, so other states keep their layout.
	virtual bool IsInUse() const { return true; }

	// Loads the entry from a legacy-format state. `size` is the entry's actual
	// size, which for components whose block changed size is not today's.
	virtual bool FreezeInLegacy(zip_file_t* zf, u32 size) const { return FreezeIn(zf); }
};

class MemorySavestateEntry : public BaseSavestateEntry
{
protected:
	MemorySavestateEntry() {}
	virtual ~MemorySavestateEntry() = default;

public:
	bool FreezeIn(zip_file_t* zf) const override;
	bool FreezeOut(SaveStateBase& writer) const override;
	bool IsRequired() const override { return true; }
	bool ValidCheckpointSize(u64 size) const override { return size == GetDataSize(); }

protected:
	virtual u8* GetDataPtr() const = 0;
	virtual u32 GetDataSize() const = 0;
};

// Reads a block of memory. An entry that ends early is loaded as far as it goes. One that is damaged is an error.
static bool ReadMemoryEntry(zip_file_t* zf, const char* filename, u8* data, u32 size)
{
	const s64 bytes_read = zip_fread(zf, data, size);
	if (bytes_read < 0 || !EntryIsIntact(zf))
	{
		Console.Error("* %s: Failed to decompress save data", filename);
		return false;
	}

	if (bytes_read != static_cast<s64>(size))
	{
		Console.WriteLn(Color_Yellow, " '%s' is incomplete (expected 0x%x bytes, loading only 0x%x bytes)",
			filename, size, static_cast<u32>(bytes_read));
	}

	return true;
}

bool MemorySavestateEntry::FreezeIn(zip_file_t* zf) const
{
	return ReadMemoryEntry(zf, GetFilename(), GetDataPtr(), GetDataSize());
}

bool MemorySavestateEntry::FreezeOut(SaveStateBase& writer) const
{
	writer.FreezeMem(GetDataPtr(), GetDataSize());
	return writer.IsOkay();
}

// --------------------------------------------------------------------------------------
//  SavestateEntry_* (EmotionMemory, IopMemory, etc)
// --------------------------------------------------------------------------------------
// Implementation Rationale:
//  The address locations of PS2 virtual memory components is fully dynamic, so we need to
//  resolve the pointers at the time they are requested (eeMem, iopMem, etc).  Thusly, we
//  cannot use static struct member initializers -- we need virtual functions that compute
//  and resolve the addresses on-demand instead... --air

class SavestateEntry_EmotionMemory final : public MemorySavestateEntry
{
public:
	~SavestateEntry_EmotionMemory() override = default;

	const char* GetFilename() const override { return "eeMemory.bin"; }
	u8* GetDataPtr() const override { return eeMem->Main; }
	uint GetDataSize() const override { return Ps2MemSize::ExposedRam; }

	virtual bool FreezeIn(zip_file_t* zf) const override
	{
		return MemorySavestateEntry::FreezeIn(zf);
	}
};

class SavestateEntry_IopMemory final : public MemorySavestateEntry
{
public:
	~SavestateEntry_IopMemory() override = default;

	const char* GetFilename() const override { return "iopMemory.bin"; }
	u8* GetDataPtr() const override { return iopMem->Main; }
	uint GetDataSize() const override { return Ps2MemSize::ExposedIopRam; }
};

// --------------------------------------------------------------------------------------
//  Namco System 246/256 arcade board (PCSX2x6)
// --------------------------------------------------------------------------------------
// Written only in an arcade session, so a console's savestates have none of these entries, and read only
// in one: a state missing them (an older arcade one) resets the board's memory instead.
class ArcadeSavestateEntry : public BaseSavestateEntry
{
public:
	bool IsRequired() const override { return false; }
	bool SupportsLegacy() const override { return false; }
	bool IsInUse() const override { return Arcade::IsActive(); }

	bool FreezeIn(zip_file_t* zf) const override
	{
		u8* const data = GetDataPtr();
		const u32 size = GetDataSize();
		if (!Arcade::IsActive() || !data || size == 0)
			return true;
		if (!zf)
		{
			Reset();
			return true;
		}
		return ReadMemoryEntry(zf, GetFilename(), data, size);
	}

	bool FreezeOut(SaveStateBase& writer) const override
	{
		u8* const data = GetDataPtr();
		const u32 size = GetDataSize();
		if (data && size != 0)
			writer.FreezeMem(data, size);
		return writer.IsOkay();
	}

protected:
	virtual u8* GetDataPtr() const = 0;
	virtual u32 GetDataSize() const = 0;
	virtual void Reset() const { std::memset(GetDataPtr(), 0, GetDataSize()); }
};

class SavestateEntry_ACRAM final : public ArcadeSavestateEntry
{
public:
	const char* GetFilename() const override { return "ACRAM.bin"; }

protected:
	u8* GetDataPtr() const override { return ACRAM::GetBuffer(); }
	u32 GetDataSize() const override { return static_cast<u32>(ACRAM_MAX_SIZE); }
	void Reset() const override { ACRAM::Clear(); } // a fresh allocation, not 128MB of memset
};

class SavestateEntry_ACSRAM final : public ArcadeSavestateEntry
{
public:
	const char* GetFilename() const override { return "ACSRAM.bin"; }

protected:
	u8* GetDataPtr() const override { return ACSRAM::buffer; }
	u32 GetDataSize() const override { return static_cast<u32>(ACSRAM_MAX_SIZE); }
};

class SavestateEntry_JVSState final : public ArcadeSavestateEntry
{
public:
	const char* GetFilename() const override { return "jvs_state.bin"; } // the coin counters (PCSX2x6)

protected:
	u8* GetDataPtr() const override { return reinterpret_cast<u8*>(ACJV::coin); }
	u32 GetDataSize() const override { return static_cast<u32>(sizeof(ACJV::coin)); }
};

class SavestateEntry_HwRegs final : public MemorySavestateEntry
{
public:
	~SavestateEntry_HwRegs() override = default;

	const char* GetFilename() const override { return "eeHwRegs.bin"; }
	u8* GetDataPtr() const override { return eeHw; }
	uint GetDataSize() const override { return sizeof(eeHw); }
};

class SavestateEntry_IopHwRegs final : public MemorySavestateEntry
{
public:
	~SavestateEntry_IopHwRegs() = default;

	const char* GetFilename() const override { return "iopHwRegs.bin"; }
	u8* GetDataPtr() const override { return iopHw; }
	uint GetDataSize() const override { return sizeof(iopHw); }
};

class SavestateEntry_Scratchpad final : public MemorySavestateEntry
{
public:
	~SavestateEntry_Scratchpad() = default;

	const char* GetFilename() const override { return "Scratchpad.bin"; }
	u8* GetDataPtr() const override { return eeMem->Scratch; }
	uint GetDataSize() const override { return sizeof(eeMem->Scratch); }
};

class SavestateEntry_VU0mem final : public MemorySavestateEntry
{
public:
	~SavestateEntry_VU0mem() = default;

	const char* GetFilename() const override { return "vu0Memory.bin"; }
	u8* GetDataPtr() const override { return vuRegs[0].Mem; }
	uint GetDataSize() const override { return VU0_MEMSIZE; }
};

class SavestateEntry_VU1mem final : public MemorySavestateEntry
{
public:
	~SavestateEntry_VU1mem() = default;

	const char* GetFilename() const override { return "vu1Memory.bin"; }
	u8* GetDataPtr() const override { return vuRegs[1].Mem; }
	uint GetDataSize() const override { return VU1_MEMSIZE; }
};

class SavestateEntry_VU0prog final : public MemorySavestateEntry
{
public:
	~SavestateEntry_VU0prog() = default;

	const char* GetFilename() const override { return "vu0MicroMem.bin"; }
	u8* GetDataPtr() const override { return vuRegs[0].Micro; }
	uint GetDataSize() const override { return VU0_PROGSIZE; }
};

class SavestateEntry_VU1prog final : public MemorySavestateEntry
{
public:
	~SavestateEntry_VU1prog() = default;

	const char* GetFilename() const override { return "vu1MicroMem.bin"; }
	u8* GetDataPtr() const override { return vuRegs[1].Micro; }
	uint GetDataSize() const override { return VU1_PROGSIZE; }
};

class SavestateEntry_SPU2 final : public BaseSavestateEntry
{
public:
	~SavestateEntry_SPU2() override = default;

	const char* GetFilename() const override { return "SPU2.bin"; }
	bool FreezeIn(zip_file_t* zf) const override { return SysState_ComponentFreezeIn(zf, SPU2_); }
	bool FreezeOut(SaveStateBase& writer) const override { return SysState_ComponentFreezeOut(writer, SPU2_); }
	bool IsRequired() const override { return true; }

	// The block's self-version never moved while its tail was re-laid-out, so
	// it cannot go through the normal reader; SPU2freezeLegacy maps that era's
	// layout across instead. It is read whole, because the layout is a fixed
	// size that the mapper checks for itself.
	bool FreezeInLegacy(zip_file_t* zf, u32 /*size*/) const override
	{
		const std::optional<std::vector<u8>> data(ReadWholeEntry(zf));
		if (!data.has_value())
			return false;

		Console.WriteLn("  Loading SPU2 (legacy format, %zu bytes)", data->size());
		return SPU2freezeLegacy(data->data(), data->size()) == 0;
	}
};

class SavestateEntry_SPU2VoiceBlocks final : public BaseSavestateEntry
{
public:
	const char* GetFilename() const override { return "SPU2VoiceBlocks.bin"; }
	bool FreezeIn(zip_file_t* zf) const override { return SysState_ComponentFreezeIn(zf, SPU2VoiceBlocks_); }
	bool FreezeOut(SaveStateBase& writer) const override { return SysState_ComponentFreezeOut(writer, SPU2VoiceBlocks_); }
	bool IsRequired() const override { return false; }
	bool SupportsLegacy() const override { return false; }
};

class SavestateEntry_USB final : public BaseSavestateEntry
{
public:
	~SavestateEntry_USB() override = default;

	const char* GetFilename() const override { return "USB.bin"; }
	bool FreezeIn(zip_file_t* zf) const override { return SysState_ComponentFreezeInNew(zf, "USB", &USB::DoState); }
	bool FreezeOut(SaveStateBase& writer) const override { return SysState_ComponentFreezeOutNew(writer, "USB", 16 * 1024, &USB::DoState); }
	bool IsRequired() const override { return false; }

	// Legacy states predate the StateWrapper stream this reads.
	bool SupportsLegacy() const override { return false; }
};

class SavestateEntry_PAD final : public BaseSavestateEntry
{
public:
	~SavestateEntry_PAD() override = default;

	const char* GetFilename() const override { return "PAD.bin"; }
	bool FreezeIn(zip_file_t* zf) const override { return SysState_ComponentFreezeInNew(zf, "PAD", &Pad::Freeze); }
	bool FreezeOut(SaveStateBase& writer) const override { return SysState_ComponentFreezeOutNew(writer, "PAD", 16 * 1024, &Pad::Freeze); }
	bool IsRequired() const override { return true; }

	// Legacy states hold a raw struct that predates the StateWrapper stream
	// this reads; the pads keep the type and mode they booted with.
	bool SupportsLegacy() const override { return false; }
};

class SavestateEntry_GS final : public BaseSavestateEntry
{
public:
	~SavestateEntry_GS() override = default;

	const char* GetFilename() const override { return "GS.bin"; }
	bool FreezeIn(zip_file_t* zf) const override { return SysState_ComponentFreezeIn(zf, GS); }
	bool FreezeOut(SaveStateBase& writer) const override { return SysState_ComponentFreezeOut(writer, GS); }
	bool IsRequired() const override { return true; }

	// GS blocks carry their own version, which Defrost still understands back
	// through the legacy eras; only the size has to come from the entry.
	bool FreezeInLegacy(zip_file_t* zf, u32 size) const override { return SysState_ComponentFreezeIn(zf, GS, size); }
};

class SaveStateEntry_Achievements final : public BaseSavestateEntry
{
	~SaveStateEntry_Achievements() override = default;

	const char* GetFilename() const override { return "Achievements.bin"; }
	bool FreezeIn(zip_file_t* zf) const override
	{
		if (!Achievements::IsActive())
			return true;

		std::optional<std::vector<u8>> data;
		if (zf)
			data = ReadWholeEntry(zf);

		if (data.has_value())
			Achievements::LoadState(data.value());
		else
			Achievements::LoadState(std::span<const u8>());

		return true;
	}

	bool FreezeOut(SaveStateBase& writer) const override
	{
		if (!Achievements::IsActive())
			return true;

		Achievements::SaveState(writer);
		return writer.IsOkay();
	}

	bool IsRequired() const override { return false; }

	// No legacy-era state file carries achievement data.
	bool SupportsLegacy() const override { return false; }
};

// (cpuRegs, iopRegs, VPU/GIF/DMAC structures should all remain as part of a larger unified
//  block, since they're all PCSX2-dependent and having separate files in the archie for them
//  would not be useful).
//

static const std::unique_ptr<BaseSavestateEntry> SavestateEntries[] = {
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_EmotionMemory),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_IopMemory),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_ACRAM),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_ACSRAM),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_JVSState),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_HwRegs),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_IopHwRegs),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_Scratchpad),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_VU0mem),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_VU1mem),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_VU0prog),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_VU1prog),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_SPU2),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_SPU2VoiceBlocks), // after SPU2, which wipes the cache
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_USB),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_PAD),
	std::unique_ptr<BaseSavestateEntry>(new SavestateEntry_GS),
	std::unique_ptr<BaseSavestateEntry>(new SaveStateEntry_Achievements),
};

bool SaveState_IsPartlyLoaded()
{
	return s_partly_loaded;
}

void SaveState_OnMachineReset()
{
	s_partly_loaded = false;
}

std::unique_ptr<ArchiveEntryList> SaveState_DownloadState(Error* error)
{
	if (s_partly_loaded)
	{
		Error::SetString(error, TRANSLATE_STR("SaveState", "The last save state did not load completely, so the game has to be reset first."));
		return nullptr;
	}

	std::unique_ptr<ArchiveEntryList> destlist = std::make_unique<ArchiveEntryList>();
	destlist->GetBuffer().resize(1024 * 1024 * 64);

	memSavingState saveme(destlist->GetBuffer());
	ArchiveEntry internals(EntryFilename_InternalStructures);
	internals.SetDataIndex(saveme.GetCurrentPos());

	if (!saveme.FreezeBios())
	{
		Error::SetString(error, "FreezeBios() failed");
		return nullptr;
	}

	if (!saveme.FreezeInternals(error))
	{
		if (!error || !error->IsValid())
			Error::SetString(error, "FreezeInternals() failed");

		return nullptr;
	}

	internals.SetDataSize(saveme.GetCurrentPos() - internals.GetDataIndex());
	destlist->Add(internals);

	for (const std::unique_ptr<BaseSavestateEntry>& entry : SavestateEntries)
	{
		if (!entry->IsInUse())
			continue;

		uint startpos = saveme.GetCurrentPos();
		if (!entry->FreezeOut(saveme))
		{
			Error::SetString(error, fmt::format("FreezeOut() failed for {}.", entry->GetFilename()));
			destlist.reset();
			break;
		}

		destlist->Add(
			ArchiveEntry(entry->GetFilename())
				.SetDataIndex(startpos)
				.SetDataSize(saveme.GetCurrentPos() - startpos));
	}

	return destlist;
}

std::unique_ptr<SaveStateScreenshotData> SaveState_SaveScreenshot()
{
	static constexpr u32 SCREENSHOT_WIDTH = 640;
	static constexpr u32 SCREENSHOT_HEIGHT = 480;

	u32 width, height;
	std::vector<u32> pixels;
	if (!MTGS::SaveMemorySnapshot(SCREENSHOT_WIDTH, SCREENSHOT_HEIGHT, true, false, &width, &height, &pixels))
	{
		// saving failed for some reason, device lost?
		return nullptr;
	}

	std::unique_ptr<SaveStateScreenshotData> data = std::make_unique<SaveStateScreenshotData>();
	data->width = width;
	data->height = height;
	data->pixels = std::move(pixels);
	return data;
}

static bool SaveState_CompressScreenshot(SaveStateScreenshotData* data, zip_t* zf)
{
	zip_error_t ze = {};
	zip_source_t* const zs = zip_source_buffer_create(nullptr, 0, 0, &ze);
	if (!zs)
		return false;

	if (zip_source_begin_write(zs) != 0)
	{
		zip_source_free(zs);
		return false;
	}

	ScopedGuard zs_free([zs]() { zip_source_free(zs); });

	png_structp png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	png_infop info_ptr = nullptr;
	if (!png_ptr)
		return false;

	ScopedGuard cleanup([&png_ptr, &info_ptr]() {
		if (png_ptr)
			png_destroy_write_struct(&png_ptr, info_ptr ? &info_ptr : nullptr);
	});

	info_ptr = png_create_info_struct(png_ptr);
	if (!info_ptr)
		return false;

	if (setjmp(png_jmpbuf(png_ptr)))
		return false;

	png_set_write_fn(png_ptr, zs, [](png_structp png_ptr, png_bytep data_ptr, png_size_t size) {
		zip_source_write(static_cast<zip_source_t*>(png_get_io_ptr(png_ptr)), data_ptr, size);
	}, [](png_structp png_ptr) {});
	png_set_compression_level(png_ptr, 5);
	png_set_IHDR(png_ptr, info_ptr, data->width, data->height, 8, PNG_COLOR_TYPE_RGBA,
		PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
	png_write_info(png_ptr, info_ptr);

	for (u32 y = 0; y < data->height; ++y)
	{
		// ensure the alpha channel is set to opaque
		u32* row = &data->pixels[y * data->width];
		for (u32 x = 0; x < data->width; x++)
			row[x] |= 0xFF000000u;

		png_write_row(png_ptr, reinterpret_cast<png_bytep>(row));
	}

	png_write_end(png_ptr, nullptr);

	if (zip_source_commit_write(zs) != 0)
		return false;

	const s64 file_index = zip_file_add(zf, EntryFilename_Screenshot, zs, 0);
	if (file_index < 0)
		return false;

	// png is already compressed, no point doing it twice
	zip_set_file_compression(zf, file_index, ZIP_CM_STORE, 0);

	// source is now owned by the zip file for later compression
	zs_free.Cancel();
	return true;
}

static bool SaveState_ReadScreenshot(zip_t* zf, u32* out_width, u32* out_height, std::vector<u32>* out_pixels)
{
	auto zff = zip_fopen_managed(zf, EntryFilename_Screenshot, 0);
	if (!zff)
		return false;

	png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	if (!png_ptr)
		return false;

	png_infop info_ptr = png_create_info_struct(png_ptr);
	if (!info_ptr)
	{
		png_destroy_read_struct(&png_ptr, nullptr, nullptr);
		return false;
	}

	ScopedGuard cleanup([&png_ptr, &info_ptr]() {
		png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
	});

	if (setjmp(png_jmpbuf(png_ptr)))
		return false;

	png_set_read_fn(png_ptr, zff.get(), [](png_structp png_ptr, png_bytep data_ptr, png_size_t size) {
		zip_fread(static_cast<zip_file_t*>(png_get_io_ptr(png_ptr)), data_ptr, size);
	});

	png_read_info(png_ptr, info_ptr);

	png_uint_32 width = 0;
	png_uint_32 height = 0;
	int bitDepth = 0;
	int colorType = -1;
	if (png_get_IHDR(png_ptr, info_ptr, &width, &height, &bitDepth, &colorType, nullptr, nullptr, nullptr) != 1 ||
		width == 0 || height == 0)
	{
		return false;
	}

	const png_uint_32 bytesPerRow = png_get_rowbytes(png_ptr, info_ptr);
	std::vector<u8> rowData(bytesPerRow);

	*out_width = width;
	*out_height = height;
	out_pixels->resize(width * height);

	for (u32 y = 0; y < height; y++)
	{
		png_read_row(png_ptr, static_cast<png_bytep>(rowData.data()), nullptr);

		const u8* row_ptr = rowData.data();
		u32* out_ptr = &out_pixels->at(y * width);
		if (colorType == PNG_COLOR_TYPE_RGB)
		{
			for (u32 x = 0; x < width; x++)
			{
				u32 pixel = static_cast<u32>(*(row_ptr)++);
				pixel |= static_cast<u32>(*(row_ptr)++) << 8;
				pixel |= static_cast<u32>(*(row_ptr)++) << 16;
				*(out_ptr++) = pixel | 0xFF000000u; // make opaque
			}
		}
		else if (colorType == PNG_COLOR_TYPE_RGBA)
		{
			for (u32 x = 0; x < width; x++)
			{
				u32 pixel;
				std::memcpy(&pixel, row_ptr, sizeof(u32));
				row_ptr += sizeof(u32);
				*(out_ptr++) = pixel | 0xFF000000u; // make opaque
			}
		}
	}

	return true;
}

// --------------------------------------------------------------------------------------
//  CompressThread_VmState
// --------------------------------------------------------------------------------------
static bool SaveState_AddToZip(zip_t* zf, ArchiveEntryList* srclist, SaveStateScreenshotData* screenshot)
{
	u32 compression = ZIP_CM_DEFAULT;
	u32 compression_level = 0;

	if (EmuConfig.Savestate.CompressionType == SavestateCompressionMethod::Zstandard)
	{
		compression = ZIP_CM_ZSTD;

		if (EmuConfig.Savestate.CompressionRatio == SavestateCompressionLevel::Low)
			compression_level = 1;
		else if (EmuConfig.Savestate.CompressionRatio == SavestateCompressionLevel::Medium)
			compression_level = 3;
		else if (EmuConfig.Savestate.CompressionRatio == SavestateCompressionLevel::High)
			compression_level = 10;
		else if (EmuConfig.Savestate.CompressionRatio == SavestateCompressionLevel::VeryHigh)
			compression_level = 22;
	}
	else if (EmuConfig.Savestate.CompressionType == SavestateCompressionMethod::Deflate)
	{
		compression = ZIP_CM_DEFLATE;
		if (EmuConfig.Savestate.CompressionRatio == SavestateCompressionLevel::Low)
			compression_level = 1;
		else if (EmuConfig.Savestate.CompressionRatio == SavestateCompressionLevel::Medium)
			compression_level = 5;
		else if (EmuConfig.Savestate.CompressionRatio == SavestateCompressionLevel::High)
			compression_level = 7;
		else if (EmuConfig.Savestate.CompressionRatio == SavestateCompressionLevel::VeryHigh)
			compression_level = 9;
	}
	else if (EmuConfig.Savestate.CompressionType == SavestateCompressionMethod::Uncompressed)
	{
		compression = ZIP_CM_STORE;
		compression_level = 0;
	}

	// version indicator
	{
		struct VersionIndicator
		{
			u32 save_version;
			char version[STATE_PCSX2_VERSION_SIZE];
		};

		VersionIndicator* vi = static_cast<VersionIndicator*>(std::malloc(sizeof(VersionIndicator)));
		vi->save_version = g_SaveVersion;
		if (BuildVersion::GitTaggedCommit)
		{
			StringUtil::Strlcpy(vi->version, BuildVersion::GitTag, std::size(vi->version));
		}
		else
		{
			StringUtil::Strlcpy(vi->version, "Unknown", std::size(vi->version));
		}

		zip_source_t* const zs = zip_source_buffer(zf, vi, sizeof(*vi), 1);
		if (!zs)
		{
			std::free(vi);
			return false;
		}

		// NOTE: Source should not be freed if successful.
		const s64 fi = zip_file_add(zf, EntryFilename_StateVersion, zs, ZIP_FL_ENC_UTF_8);
		if (fi < 0)
		{
			zip_source_free(zs);
			return false;
		}

		// Don't compress the version indicator file so that builds that don't
		// support a given compression method can at least still read it.
		zip_set_file_compression(zf, fi, ZIP_CM_STORE, 0);
	}

	const uint listlen = srclist->GetLength();
	for (uint i = 0; i < listlen; ++i)
	{
		const ArchiveEntry& entry = (*srclist)[i];
		if (!entry.GetDataSize())
			continue;

		zip_source_t* const zs = zip_source_buffer(zf, srclist->GetPtr(entry.GetDataIndex()), entry.GetDataSize(), 0);
		if (!zs)
			return false;

		const s64 fi = zip_file_add(zf, entry.GetFilename().c_str(), zs, ZIP_FL_ENC_UTF_8);
		if (fi < 0)
		{
			zip_source_free(zs);
			return false;
		}

		zip_set_file_compression(zf, fi, compression, compression_level);
	}

	if (screenshot)
	{
		if (!SaveState_CompressScreenshot(screenshot, zf))
			return false;
	}

	return true;
}

bool SaveState_ZipToDisk(
	std::unique_ptr<ArchiveEntryList> srclist, std::unique_ptr<SaveStateScreenshotData> screenshot,
	const char* filename, Error* error)
{
	zip_error_t ze = {};
	zip_source_t* zs = zip_source_file_create(filename, 0, 0, &ze);
	zip_t* zf = nullptr;
	if (zs && !(zf = zip_open_from_source(zs, ZIP_CREATE | ZIP_TRUNCATE, &ze)))
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("SaveState", "Failed to open zip file '{}' for save state: {}."),
			filename, zip_error_strerror(&ze));

		// have to clean up source
		zip_source_free(zs);
		return false;
	}

	// discard zip file if we fail saving something
	if (!SaveState_AddToZip(zf, srclist.get(), screenshot.get()))
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("SaveState", "Failed to save state to zip file '{}'."), filename);
		zip_discard(zf);
		return false;
	}

	// force the zip to close, this is the expensive part with libzip.
	if (zip_close(zf) != 0)
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("SaveState", "Failed to save state to zip file '{}': {}."), filename, zip_strerror(zf));
		zip_discard(zf);
		return false;
	}

	return true;
}

// libretro: write a state into an in-memory zip (retro_serialize buffer).
bool SaveState_ZipToBuffer(std::unique_ptr<ArchiveEntryList> srclist,
	std::unique_ptr<SaveStateScreenshotData> screenshot, std::vector<u8>* out_data, Error* error)
{
	zip_error_t ze = {};
	zip_source_t* zs = zip_source_buffer_create(nullptr, 0, 0, &ze);
	zip_t* zf = nullptr;
	if (zs && !(zf = zip_open_from_source(zs, ZIP_TRUNCATE, &ze)))
	{
		Error::SetString(error, fmt::format("Savestate buffer zip error: {}", zip_error_strerror(&ze)));
		zip_source_free(zs);
		return false;
	}

	// keep the source alive across zip_close so the bytes can be read back
	zip_source_keep(zs);

	if (!SaveState_AddToZip(zf, srclist.get(), screenshot.get()))
	{
		Error::SetString(error, "Failed to save state to memory zip.");
		zip_discard(zf);
		zip_source_free(zs);
		return false;
	}

	if (zip_close(zf) != 0)
	{
		Error::SetString(error, fmt::format("Failed to close memory zip: {}", zip_strerror(zf)));
		zip_discard(zf);
		zip_source_free(zs);
		return false;
	}

	bool res = false;
	if (zip_source_open(zs) == 0)
	{
		if (zip_source_seek(zs, 0, SEEK_END) == 0)
		{
			const zip_int64_t size = zip_source_tell(zs);
			if (size > 0 && zip_source_seek(zs, 0, SEEK_SET) == 0)
			{
				out_data->resize(static_cast<size_t>(size));
				res = (zip_source_read(zs, out_data->data(), out_data->size()) ==
					   static_cast<zip_int64_t>(out_data->size()));
			}
		}
		zip_source_close(zs);
	}
	if (!res)
		Error::SetString(error, "Failed to read back memory zip.");

	zip_source_free(zs);
	return res;
}

bool SaveState_ReadScreenshot(const std::string& filename, u32* out_width, u32* out_height, std::vector<u32>* out_pixels)
{
	zip_error_t ze = {};
	auto zf = zip_open_managed(filename.c_str(), ZIP_RDONLY, &ze);
	if (!zf)
	{
		Console.Error("Failed to open zip file '%s' for save state screenshot: %s", filename.c_str(), zip_error_strerror(&ze));
		return false;
	}

	return SaveState_ReadScreenshot(zf.get(), out_width, out_height, out_pixels);
}

static bool CheckVersion(const std::string& filename, zip_t* zf, u32* out_savever, Error* error)
{
	u32 savever;

	auto zff = zip_fopen_managed(zf, EntryFilename_StateVersion, 0);
	if (!zff || zip_fread(zff.get(), &savever, sizeof(savever)) != sizeof(savever))
	{
		Error::SetString(error, "Savestate file does not contain version indicator.");
		return false;
	}

	*out_savever = savever;

	char version_string[STATE_PCSX2_VERSION_SIZE];
	if (zip_fread(zff.get(), version_string, STATE_PCSX2_VERSION_SIZE) == STATE_PCSX2_VERSION_SIZE)
		version_string[STATE_PCSX2_VERSION_SIZE - 1] = 0;
	else
		StringUtil::Strlcpy(version_string, "Unknown", std::size(version_string));

	// Major version mismatch.  Means we can't load this savestate at all.  Support for it
	// was removed entirely.
	// check for a "minor" version incompatibility; which happens if the savestate being loaded is a newer version
	// than the emulator recognizes.  99% chance that trying to load it will just corrupt emulation or crash.
	if ((savever > g_SaveVersion || (savever >> 16) != (g_SaveVersion >> 16)) && !SaveStateLegacy::IsSupportedVersion(savever))
	{
		std::string current_emulator_version = BuildVersion::GitTag;
		if (current_emulator_version.empty())
		{
			current_emulator_version = "Unknown";
		}
		Error::SetString(error, fmt::format(TRANSLATE_FS("SaveState","This save state was created with ARMSX2 version {0}. It is no longer compatible "
											"with your current ARMSX2 version {1}.\n\n"
											"If you have any unsaved progress on this save state, you can download the compatible ARMSX2 version {0} "
											"from armsx2.net, load the save state, and save your progress to the memory card."),
											version_string, current_emulator_version));
		return false;
	}

	return true;
}

static zip_int64_t CheckFileExistsInState(zip_t* zf, const char* name, bool required)
{
	zip_int64_t index = zip_name_locate(zf, name, /*ZIP_FL_NOCASE*/ 0);
	if (index >= 0)
	{
		DevCon.WriteLn(Color_Green, " ... found '%s'", name);
		return index;
	}

	if (required)
		Console.WriteLn(Color_Red, " ... not found '%s'!", name);
	else
		DevCon.WriteLn(Color_Red, " ... not found '%s'!", name);

	return index;
}

static bool ReadInternalStructures(zip_t* zf, s64 index, std::vector<u8>* buffer)
{
	zip_stat_t zst;
	if (zip_stat_index(zf, index, 0, &zst) != 0 || zst.size > std::numeric_limits<int>::max())
		return false;

	auto zff = zip_fopen_index_managed(zf, index, 0);
	if (!zff)
		return false;

	buffer->resize(zst.size);
	return zip_fread(zff.get(), buffer->data(), buffer->size()) == static_cast<zip_int64_t>(buffer->size()) &&
		   EntryIsIntact(zff.get());
}

static bool LoadInternalStructuresState(const std::vector<u8>& buffer, u32 savever, Error* error)
{
	memLoadingState state(buffer);
	state.SetVersion(savever);

	// FreezeBios() is layout-identical in every era we accept, so it runs
	// before the reader is chosen.
	if (!state.FreezeBios())
		return false;

	if (SaveStateLegacy::IsSupportedVersion(savever))
	{
		if (!state.FreezeInternalsLegacy(error))
			return false;
	}
	else if (!state.FreezeInternals(error))
	{
		return false;
	}

	return true;
}

// The runner accepts only archives written by the current console state writer.
// The first fields and final host handle table can be checked without thawing the VM.
static bool CheckCheckpointInternals(const std::vector<u8>& data, std::string_view executable, u32 crc, Error* error)
{
	memLoadingState state(data);
	u32 bios = 0, saved_crc = 0, length = 0;
	if (!state.FreezeTag("BIOS"))
	{
		Error::SetString(error, "Invalid checkpoint firmware record.");
		return false;
	}
	state.Freeze(bios);
	state.FreezeSkip(256); // BIOS description
	state.Freeze(saved_crc);
	state.Freeze(length);
	if (!state.IsOkay() || bios != BiosChecksum || saved_crc != crc || length != executable.size() ||
		length >= data.size() - state.GetCurrentPos() || std::memcmp(state.GetBlockPtr(), executable.data(), length) != 0)
	{
		Error::SetString(error, "Checkpoint firmware or executable mismatch.");
		return false;
	}

	state.FreezeSkip(length);
	u8 executed = 0;
	state.Freeze(executed);
	if (executed != 1 || !state.FreezeTag("cpuRegs"))
	{
		Error::SetString(error, "Checkpoint executable has not started.");
		return false;
	}

	// Require a unique final tag. Appending an empty table must not mask a populated one.
	static constexpr char handles[32] = "hostHandles";
	const auto tag = std::search(data.begin(), data.end(), std::begin(handles), std::end(handles));
	if (data.end() - tag != sizeof(handles) + sizeof(size_t) ||
		!std::all_of(tag + sizeof(handles), data.end(), [](u8 byte) { return byte == 0; }))
	{
		Error::SetString(error, "Checkpoint has invalid or nonempty host handles.");
		return false;
	}
	return true;
}

bool SaveState_ValidateCheckpoint(std::span<const u8> data, std::string_view executable, u32 crc, Error* error)
{
	const auto reject = [error](std::string_view reason) {
		Error::SetStringView(error, reason);
		return false;
	};

	// Our writer emits a single volume with no archive comment. Bound the directory
	// before libzip builds its index, then check the actual entry count and contents.
	constexpr size_t max_entries = 128;
	constexpr size_t mib = 1024 * 1024;
	if (data.size() < 22 || data.size() > 128 * mib)
		return reject("Invalid checkpoint archive size.");
	const auto trailer = data.last(22);
	if (std::memcmp(trailer.data(), "PK\005\006\0\0\0\0", 8) != 0 || trailer[20] || trailer[21] ||
		trailer[8] != trailer[10] || trailer[9] || trailer[11] || !trailer[10] || trailer[10] > max_entries)
		return reject("Invalid checkpoint archive directory.");

	zip_error_t ze{};
	auto zip = zip_open_buffer_managed(data.data(), data.size(), ZIP_RDONLY | ZIP_CHECKCONS, 0, &ze);
	if (!zip || zip_get_num_entries(zip.get(), 0) != trailer[10])
		return reject("Invalid checkpoint archive.");

	size_t remaining = 256 * mib;
	std::set<std::string_view> names;
	std::array<u8, 65536> buffer;
	for (u32 i = 0; i < trailer[10]; i++)
	{
		zip_stat_t stat{};
		zip_uint8_t os;
		zip_uint32_t attributes;
		constexpr auto required = ZIP_STAT_NAME | ZIP_STAT_SIZE | ZIP_STAT_COMP_SIZE | ZIP_STAT_ENCRYPTION_METHOD;
		if (zip_stat_index(zip.get(), i, 0, &stat) != 0 || (stat.valid & required) != required ||
			stat.encryption_method != ZIP_EM_NONE || !names.insert(stat.name).second ||
			zip_file_get_external_attributes(zip.get(), i, 0, &os, &attributes) != 0 ||
			(os == ZIP_OPSYS_UNIX && ((attributes >> 16) & 0170000) != 0100000) || (attributes & 0x10))
			return reject("Invalid checkpoint archive entry.");
		if (stat.size == 0 || stat.size > remaining || stat.comp_size > data.size())
			return reject("Invalid checkpoint component size.");
		remaining -= static_cast<size_t>(stat.size);

		const std::string_view name = stat.name;
		const bool version = name == EntryFilename_StateVersion;
		const bool internal = name == EntryFilename_InternalStructures;
		if (version && stat.size != sizeof(u32) + STATE_PCSX2_VERSION_SIZE)
			return reject("Invalid checkpoint version entry.");
		if (internal && stat.size > 32 * mib)
			return reject("Invalid checkpoint internal size.");
		if (!version && !internal && name != EntryFilename_Screenshot)
		{
			const auto entry = std::find_if(std::begin(SavestateEntries), std::end(SavestateEntries),
				[name](const auto& item) { return item->IsInUse() && name == item->GetFilename(); });
			if (entry == std::end(SavestateEntries))
				return reject("Unknown checkpoint component.");
			if (!(*entry)->ValidCheckpointSize(stat.size))
				return reject("Invalid checkpoint component size.");
		}

		auto file = zip_fopen_index_managed(zip.get(), i, 0);
		if (!file)
			return reject("Unreadable checkpoint component.");
		std::vector<u8> contents;
		if (version || internal)
			contents.resize(static_cast<size_t>(stat.size));
		for (size_t pos = 0; pos < stat.size;)
		{
			const size_t count = std::min<size_t>(buffer.size(), stat.size - pos);
			u8* dest = contents.empty() ? buffer.data() : contents.data() + pos;
			const auto read = zip_fread(file.get(), dest, count);
			if (read <= 0)
				return reject("Truncated checkpoint component.");
			pos += static_cast<size_t>(read);
		}
		if (zip_fread(file.get(), buffer.data(), 1) != 0)
			return reject("Invalid checkpoint component size or checksum.");
		if (version && std::memcmp(contents.data(), &g_SaveVersion, sizeof(g_SaveVersion)) != 0)
			return reject("Unsupported checkpoint version.");
		if (internal && !CheckCheckpointInternals(contents, executable, crc, error))
			return false;
	}
	if (!names.contains(EntryFilename_StateVersion) || !names.contains(EntryFilename_InternalStructures) ||
		std::any_of(std::begin(SavestateEntries), std::end(SavestateEntries),
			[&names](const auto& item) { return item->IsRequired() && !names.contains(item->GetFilename()); }))
		return reject("Required checkpoint component missing.");
	return true;
}

static bool SaveState_UnzipFromZip(zip_t* zf, const std::string& label, Error* error);

bool SaveState_UnzipFromDisk(const std::string& filename, Error* error)
{
	if (!PineDebug::Checkpoint::Input().empty())
	{
		Error::SetString(error, "Only the registered checkpoint can be loaded.");
		return false;
	}
	zip_error_t ze = {};
	auto zf = zip_open_managed(filename.c_str(), ZIP_RDONLY, &ze);
	if (!zf)
	{
		Console.Error("Failed to open zip file '%s' for save state load: %s", filename.c_str(), zip_error_strerror(&ze));
		if (zip_error_code_zip(&ze) == ZIP_ER_NOENT)
			Error::SetString(error, "Savestate file does not exist.");
		else
			Error::SetString(error, fmt::format("Savestate zip error: {}", zip_error_strerror(&ze)));

		return false;
	}

	return SaveState_UnzipFromZip(zf.get(), filename, error);
}

// libretro: load a state from an in-memory zip (retro_unserialize buffer).
bool SaveState_UnzipFromBuffer(const void* data, size_t size, Error* error)
{
	const auto approved = PineDebug::Checkpoint::Internal::Bytes();
	if (!approved.empty() && (approved.data() != data || approved.size() != size))
	{
		Error::SetString(error, "Only the registered checkpoint can be loaded.");
		return false;
	}
	zip_error_t ze = {};
	zip_source_t* zs = zip_source_buffer_create(data, size, 0, &ze);
	zip_t* zf_raw = zs ? zip_open_from_source(zs, ZIP_RDONLY, &ze) : nullptr;
	if (!zf_raw)
	{
		Error::SetString(error, fmt::format("Savestate buffer zip error: {}", zip_error_strerror(&ze)));
		if (zs)
			zip_source_free(zs);
		return false;
	}

	const bool res = SaveState_UnzipFromZip(zf_raw, "<memory>", error);
	zip_discard(zf_raw);
	return res;
}

static bool SaveState_UnzipFromZip(zip_t* zf, const std::string& filename, Error* error)
{
	// look for version and screenshot information in the zip stream:
	u32 savever = 0;
	if (!CheckVersion(filename, zf, &savever, error))
		return false;

	const bool legacy = SaveStateLegacy::IsSupportedVersion(savever);

	// check that all parts are included
	const s64 internal_index = CheckFileExistsInState(zf, EntryFilename_InternalStructures, true);
	s64 entryIndices[std::size(SavestateEntries)];

	// Log any parts and pieces that are missing, and then generate an exception.
	bool allPresent = (internal_index >= 0);
	for (u32 i = 0; i < std::size(SavestateEntries); i++)
	{
		// An entry that cannot be carried over from a legacy state is not
		// required to be there, since it would be discarded either way.
		const bool skipped = legacy && !SavestateEntries[i]->SupportsLegacy();
		const bool required = SavestateEntries[i]->IsRequired() && !skipped;
		entryIndices[i] = CheckFileExistsInState(zf, SavestateEntries[i]->GetFilename(), required);
		if (entryIndices[i] < 0 && required)
		{
			allPresent = false;
			break;
		}
	}
	if (!allPresent)
	{
		Error::SetString(error, "Some required components were not found or are incomplete.");
		return false;
	}

	// A state saved with the other EE memory size (Extended RAM on or off) is refused here, before
	// anything is overwritten, so the game that is running carries on. memFreeze refuses it again
	// from the flag in the internal structures, but by then the VM has to be reset.
	if (!legacy)
	{
		const zip_int64_t ee_index = zip_name_locate(zf, "eeMemory.bin", 0);
		zip_stat_t zst = {};
		if (ee_index >= 0 && zip_stat_index(zf, ee_index, 0, &zst) == 0 && (zst.valid & ZIP_STAT_SIZE) &&
			zst.size != Ps2MemSize::ExposedRam &&
			(zst.size == Ps2MemSize::MainRam || zst.size == Ps2MemSize::TotalRam))
		{
			Error::SetStringFmt(error, "Memory size mismatch, this state was saved with Extended RAM {} (RAM size {}MB).",
				zst.size == Ps2MemSize::TotalRam ? "on" : "off", zst.size / _1mb);
			return false;
		}
	}

	// Read before anything is overwritten too, so damaged registers leave the running game alone.
	std::vector<u8> internals;
	if (!ReadInternalStructures(zf, internal_index, &internals))
	{
		Error::SetString(error, "Save state corruption in internal structures.");
		return false;
	}

	// Held from before the state starts overwriting anything until after PostLoadPrep has moved the
	// IOP thread's clocks to the loaded ones.
	IopThread::VmHold iop_hold;

	PreLoadPrep();

	s_partly_loaded = true;
	if (!LoadInternalStructuresState(internals, savever, error))
	{
		// The error is optional (VMManager::LoadStateFromSlot's defaults to none).
		if (!error || !error->IsValid())
			Error::SetString(error, "Save state corruption in internal structures.");

		// A failed debugger reload discards its private VM. Reset would revoke its receipt.
		if (PineDebug::Checkpoint::Input().empty())
			VMManager::Reset();
		return false;
	}

	for (u32 i = 0; i < std::size(SavestateEntries); ++i)
	{
		if (legacy && !SavestateEntries[i]->SupportsLegacy())
		{
			Console.WriteLn(Color_Yellow, "  Skipping %s: not readable from a legacy save state, keeping the current state.",
				SavestateEntries[i]->GetFilename());
			continue;
		}

		if (entryIndices[i] < 0)
		{
			SavestateEntries[i]->FreezeIn(nullptr);
			continue;
		}

		auto zff = zip_fopen_index_managed(zf, entryIndices[i], 0);
		bool okay = false;
		if (zff && !legacy)
		{
			okay = SavestateEntries[i]->FreezeIn(zff.get());
		}
		else if (zff)
		{
			// Legacy blocks are whatever size their era wrote, so they are read
			// against the entry's own size rather than the component's.
			zip_stat_t zst = {};
			if (zip_stat_index(zf, entryIndices[i], 0, &zst) == 0 && zst.size <= std::numeric_limits<u32>::max())
				okay = SavestateEntries[i]->FreezeInLegacy(zff.get(), static_cast<u32>(zst.size));
		}

		if (!okay)
		{
			Error::SetString(error, fmt::format("Save state corruption in {}.", SavestateEntries[i]->GetFilename()));
			if (PineDebug::Checkpoint::Input().empty())
				VMManager::Reset();
			return false;
		}
	}

	PostLoadPrep();
	s_partly_loaded = false;

	if (legacy)
	{
		// Nothing writes this format any more, so say so once per load: saving
		// again is what converts the state, and the parts we could not carry
		// over are worth knowing about before the player wonders.
		Host::AddIconOSDMessage("LoadStateLegacy", ICON_FA_FLOPPY_DISK,
			TRANSLATE_STR("SaveState", "Imported an AetherSX2 save state. Save a new state to convert it. "
									   "Controllers keep their current settings."),
			Host::OSD_INFO_DURATION);
	}

	return true;
}

void SaveState_ReportLoadErrorOSD(const std::string& message, std::optional<s32> slot, bool backup)
{
	std::string full_message;
	if (slot.has_value())
	{
		if (backup)
			full_message = fmt::format(
				TRANSLATE_FS("SaveState", "Failed to load state from backup slot {}: {}"), *slot, message);
		else
			full_message = fmt::format(
				TRANSLATE_FS("SaveState", "Failed to load state from slot {}: {}"), *slot, message);
	}
	else
	{
		full_message = fmt::format(TRANSLATE_FS("SaveState", "Failed to load state: {}"), message);
	}

	Host::AddIconOSDMessage("LoadState", ICON_FA_TRIANGLE_EXCLAMATION,
		full_message, Host::OSD_WARNING_DURATION);
}

void SaveState_ReportSaveErrorOSD(const std::string& message, std::optional<s32> slot)
{
	std::string full_message;
	if (slot.has_value())
		full_message = fmt::format(
			TRANSLATE_FS("SaveState", "Failed to save state to slot {}: {}"), *slot, message);
	else
		full_message = fmt::format(TRANSLATE_FS("SaveState", "Failed to save state: {}"), message);

	Host::AddIconOSDMessage("SaveState", ICON_FA_TRIANGLE_EXCLAMATION,
		full_message, Host::OSD_WARNING_DURATION);
}
