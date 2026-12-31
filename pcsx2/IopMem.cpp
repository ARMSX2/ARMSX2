// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "common/AlignedMalloc.h"
#include "R3000A.h"
#include "Common.h"
#include "ps2/pgif.h" // for PSX kernel TTY in iopMemWrite32
#include "SPU2/spu2.h"
#include "DEV9/DEV9.h"
#include "DEV9/ACATA.h"
#include "DEV9/ACCORE.h"
#include "DEV9/ACCardReader.h"
#include "DEV9/ACMnFlash.h"
#include "DEV9/ACJV.h"
#include "DEV9/ACRAM.h"
#include "DEV9/ACSRAM.h"
#include "DEV9/ACUART.h"
#include "common/ARCADE.h"
#include "IopHw.h"
#include "IopThread/SharedWord.h"
#include "IopThread/OwnerAsserts.h"

uptr *psxMemWLUT = nullptr;
const uptr *psxMemRLUT = nullptr;

IopVM_MemoryAllocMess* iopMem = nullptr;

alignas(__pagealignsize) u8 iopHw[Ps2MemSize::IopHardware];

void iopMemAlloc()
{
	// TODO: Move to memmap
	psxMemWLUT = (uptr*)_aligned_malloc(0x2000 * sizeof(uptr) * 2, 16);
	if (!psxMemWLUT)
		pxFailRel("Failed to allocate IOP memory lookup table");

	psxMemRLUT = psxMemWLUT + 0x2000; //(uptr*)_aligned_malloc(0x10000 * sizeof(uptr),16);

	iopMem = reinterpret_cast<IopVM_MemoryAllocMess*>(SysMemory::GetIOPMem());
}

void iopMemRelease()
{
	safe_aligned_free(psxMemWLUT);
	psxMemRLUT = nullptr;
	iopMem = nullptr;
}

// Note!  Resetting the IOP's memory state is dependent on having *all* psx memory allocated,
// which is performed by MemInit and PsxMemInit()
void iopMemReset()
{
	pxAssert(iopMem);

	DbgCon.WriteLn("IOP resetting main memory...");

	memset(psxMemWLUT, 0, 0x2000 * sizeof(uptr) * 2); // clears both allocations, RLUT and WLUT

	// Trick!  We're accessing RLUT here through WLUT, since it's the non-const pointer.
	// So the ones with a 0x2000 prefixed are RLUT tables.

	// Map IOP main memory, which is Read/Write, and mirrored three times
	// at 0x0, 0x8000, and 0xa000:
	for (int i = 0; i < 0x0080; i++)
	{
		u32 mask = (Ps2MemSize::ExposedIopRam / _64kb) - 1;
		psxMemWLUT[i + 0x0000] = (uptr)&iopMem->Main[(i & mask) << 16];

		// RLUTs, accessed through WLUT.
		psxMemWLUT[i + 0x2000] = (uptr)&iopMem->Main[(i & mask) << 16];
	}

	// A few single-page allocations for things we store in special locations.
	psxMemWLUT[0x2000 + 0x1f00] = (uptr)iopMem->P;
	psxMemWLUT[0x2000 + 0x1f80] = (uptr)iopHw;
	//psxMemWLUT[0x1bf80] = (uptr)iopHw;

	psxMemWLUT[0x1f00] = (uptr)iopMem->P;
	psxMemWLUT[0x1f80] = (uptr)iopHw;
	//psxMemWLUT[0xbf80] = (uptr)iopHw;

	// Read-only memory areas, so don't map WLUT for these...
	for (int i = 0; i < 0x0040; i++)
	{
		psxMemWLUT[i + 0x2000 + 0x1fc0] = (uptr)&eeMem->ROM[i << 16];
	}

	for (int i = 0; i < 0x0040; i++)
	{
		psxMemWLUT[i + 0x2000 + 0x1e00] = (uptr)&eeMem->ROM1[i << 16];
	}

	for (int i = 0; i < 0x0040; i++)
	{
		psxMemWLUT[i + 0x2000 + 0x1e40] = (uptr)&eeMem->ROM2[i << 16];
	}

	// sif!! (which is read only? (air))
	psxMemWLUT[0x2000 + 0x1d00] = (uptr)iopMem->Sif;
	//psxMemWLUT[0x1bd00] = (uptr)iopMem->Sif;

	// this one looks like an old hack for some special write-only memory area,
	// but leaving it in for reference (air)
	//for (i=0; i<0x0008; i++) psxMemWLUT[i + 0xbfc0] = (uptr)&psR[i << 16];

	SysMemory::ZeroData(iopMem, sizeof(*iopMem));
	ACRAM::Clear(); // an arcade board's RAM resets with the IOP's (no-op on a console)
}

// ---- The SBUS registers, IOP side ---------------------------------------------------------------
// The IOP's 0x1D000000 window onto the words the EE reaches at 0x1000F200 (see sbus_tests.cpp for what each
// register does). The words are the EE's, in psHu, and the EE thread writes them too, so every access is one
// atomic operation (SharedWord.h). A halfword access works on the low half of the word it falls in.

// Write to the control register, 0x1D000040. Bits 4-7 of the value toggle together: if any of them is set
// in the register all of them are cleared, otherwise all are set. A value with bit 5 or 7 first resets
// bits 12-15 of the register and sets bit 13. One atomic step, so the EE's change to bit 8 cannot land
// between the reset and the toggle, or be undone by them.
static __fi void IopSbusWriteControl(u32 value)
{
	const u32 temp = value & 0xF0;
	const bool reset = (value & 0x20) || (value & 0x80);
	SharedWord::Update(psHu32(SBUS_F240), [temp, reset](u32 reg) {
		if (reset)
		{
			reg &= ~0xF000;
			reg |= 0x2000;
		}
		if (reg & temp)
			reg &= ~temp;
		else
			reg |= temp;
		return reg;
	});
}

static __fi void IopSbusWriteLow16(u32& reg, u16 value)
{
	SharedWord::Update(reg, [value](u32 old) { return (old & 0xFFFF0000u) | value; });
}

// ---- Namco System 246/256 arcade board (PCSX2x6) ------------------------------------------------
// The board's devices sit in IOP address space a console leaves empty: SRAM at 0x1250, ACRAM at 0x14xx,
// the ATA/ATAPI drive at 0x16xx, the JVS I/O at 0x1240, ACCORE and the UART at 0x1241, its interrupt
// lines at 0x13xx. Only an arcade session routes there (Arcade::IsActive()); a console's accesses take
// the paths below exactly as before. The IOP firmware does byte reads and writes on the board's 16-bit
// registers, which go through the 16-bit handlers.

static __fi u8 ArcadeByteOf(u32 mem, u16 val16)
{
	return (mem & 1) ? static_cast<u8>(val16 >> 8) : static_cast<u8>(val16);
}

static __fi u16 ArcadeMergeByte(u32 mem, u16 cur, u8 value)
{
	return (mem & 1) ? static_cast<u16>((cur & 0x00FF) | (static_cast<u16>(value) << 8)) :
	                   static_cast<u16>((cur & 0xFF00) | value);
}

static bool ArcadeRead8(u32 mem, u32 t, u8* out)
{
	if (t == ACSRAM_RANGE)
		*out = static_cast<u8>(ACSRAM::Read16(mem));
	else if (ACMnFlash::IsRange(mem)) // Tekken 5's NAND flash, inside the ACRAM window
		*out = ACMnFlash::Read8(mem);
	else if ((t & 0xFF00) == ACRAM_RANGE)
		*out = ArcadeByteOf(mem, ACRAM::Read16(mem & ~1));
	else if ((t & 0xFF00) == ACATA_RANGE)
		*out = ArcadeByteOf(mem, ACATA::read16(mem & ~1));
	else if (ACCardReader::IsPortRange(mem)) // Namco IC card sensor/latch port
		*out = ArcadeByteOf(mem, ACCardReader::PortRead16(mem & ~1));
	else if (t == ACJV_RANGE)
		*out = ArcadeByteOf(mem, ACJV::Read16(mem & ~1));
	else if (t == 0x1241)
		*out = ArcadeByteOf(mem, ACCORE::Read16(mem & ~1));
	else
		return false;
	return true;
}

static bool ArcadeRead16(u32 mem, u32 t, u16* out)
{
	if (t == 0x1241)
		*out = IS_ACUART_RANGE(mem) ? ACUART::Read16(mem) : ACCORE::Read16(mem);
	else if (ACCardReader::IsPortRange(mem))
		*out = ACCardReader::PortRead16(mem);
	else if (t == ACJV_RANGE)
		*out = ACJV::Read16(mem);
	else if (t == ACSRAM_RANGE)
		*out = ACSRAM::Read16(mem);
	else if (ACMnFlash::IsRange(mem))
		*out = ACMnFlash::Read8(mem);
	else if ((t & 0xFF00) == ACRAM_RANGE)
		*out = ACRAM::Read16(mem);
	else if ((t & 0xFF00) == ACATA_RANGE)
		*out = ACATA::read16(mem);
	else
		return false;
	return true;
}

static bool ArcadeWrite8(u32 mem, u32 t, u8 value)
{
	if (ACMnFlash::IsRange(mem))
		ACMnFlash::Write8(mem, value);
	else if ((t & 0xFF00) == ACRAM_RANGE)
		ACRAM::Write16(mem & ~1, ArcadeMergeByte(mem, ACRAM::Read16(mem & ~1), value));
	else if ((t & 0xFF00) == ACATA_RANGE)
		ACATA::write16(mem & ~1, ArcadeMergeByte(mem, ACATA::read16(mem & ~1), value));
	else if (t == ACJV_RANGE)
	{
		if (ACJV::enabled)
			ACJV::Write16(mem & ~1, value);
	}
	else if (t == 0x1241)
		ACCORE::Write16(mem & ~1, value);
	else
		return false;
	return true;
}

static bool ArcadeWrite16(u32 mem, u32 t, u16 value)
{
	if ((t & 0xFF00) == ACATA_RANGE)
		ACATA::write16(mem, value);
	else if (t == ACJV_RANGE)
	{
		if (ACJV::enabled)
			ACJV::Write16(mem, value);
	}
	else if (ACMnFlash::IsRange(mem))
		ACMnFlash::Write8(mem, static_cast<u8>(value));
	else if ((t & 0xFF00) == ACRAM_RANGE)
		ACRAM::Write16(mem, value);
	else if (t == ACSRAM_RANGE)
		ACSRAM::Write16(mem, value);
	else if (t == 0x1241)
	{
		if (IS_ACUART_RANGE(mem))
			ACUART::Write16(mem, value);
		else
			ACCORE::Write16(mem, value);
	}
	else if (ACCardReader::IsPortRange(mem))
		ACCardReader::PortWrite16(mem, value);
	else if ((t & 0xFF00) == 0x1300)
		ACCORE::Interrupt(mem, value);
	else
		return false;
	return true;
}

u8 iopMemRead8(u32 mem)
{
	mem &= 0x1fffffff;
	u32 t = mem >> 16;

	if (t == 0x1f80)
	{
		switch( mem & 0xf000 )
		{
			case 0x1000: return IopMemory::iopHwRead8_Page1(mem);
			case 0x3000: return IopMemory::iopHwRead8_Page3(mem);
			case 0x8000: return IopMemory::iopHwRead8_Page8(mem);

			default:
				return psxHu8(mem);
		}
	}
	else if (u8 arcade_val; Arcade::IsActive() && ArcadeRead8(mem, t, &arcade_val))
	{
		return arcade_val;
	}
	else if (t == 0x1f40)
	{
		return psxHw4Read8(mem);
	}
	else
	{
		const u8* p = (const u8*)(psxMemRLUT[mem >> 16]);
		if (p != NULL)
		{
			return *(const u8 *)(p + (mem & 0xffff));
		}
		else
		{
			if (t == 0x1000)
				return DEV9read8(mem);
			PSXMEM_LOG("err lb %8.8lx", mem);
			return 0;
		}
	}
}

u16 iopMemRead16(u32 mem)
{
	mem &= 0x1fffffff;
	u32 t = mem >> 16;

	if (t == 0x1f80)
	{
		switch( mem & 0xf000 )
		{
			case 0x1000: return IopMemory::iopHwRead16_Page1(mem);
			case 0x3000: return IopMemory::iopHwRead16_Page3(mem);
			case 0x8000: return IopMemory::iopHwRead16_Page8(mem);

			default:
				return psxHu16(mem);
		}
	}
	else if (u16 arcade_val; Arcade::IsActive() && ArcadeRead16(mem, t, &arcade_val))
	{
		return arcade_val;
	}
	else
	{
		const u8* p = (const u8*)(psxMemRLUT[mem >> 16]);
		if (p != NULL)
		{
			if (t == 0x1d00)
			{
				u16 ret;
				switch(mem & 0xF0)
				{
				case 0x00:
					ret = static_cast<u16>(SharedWord::LoadAcquire(psHu32(SBUS_F200)));
					break;
				case 0x10:
					ret = static_cast<u16>(SharedWord::LoadAcquire(psHu32(SBUS_F210)));
					break;
				case 0x40:
					ret = static_cast<u16>(SharedWord::LoadAcquire(psHu32(SBUS_F240))) | 0x0002;
					break;
				case 0x60:
					ret = 0;
					break;
				default:
					ret = psxHu16(mem);
					break;
				}
				//SIF_LOG("Sif reg read %x value %x", mem, ret);
				return ret;
			}
			return *(const u16 *)(p + (mem & 0xffff));
		}
		else
		{
			if (t == 0x1F90)
				return SPU2read(mem);
			if (t == 0x1000)
				return DEV9read16(mem);
			PSXMEM_LOG("err lh %8.8lx", mem);
			return 0;
		}
	}
}

u32 iopMemRead32(u32 mem)
{
	mem &= 0x1fffffff;
	u32 t = mem >> 16;

	if (t == 0x1f80)
	{
		switch( mem & 0xf000 )
		{
			case 0x1000: return IopMemory::iopHwRead32_Page1(mem);
			case 0x3000: return IopMemory::iopHwRead32_Page3(mem);
			case 0x8000: return IopMemory::iopHwRead32_Page8(mem);

			default:
				return psxHu32(mem);
		}
	} else
	{
		//see also Hw.c
		const u8* p = (const u8*)(psxMemRLUT[mem >> 16]);
		if (p != NULL)
		{
			if (t == 0x1d00)
			{
				u32 ret;
				switch(mem & 0x8F0)
				{
				case 0x00:
					ret = SharedWord::LoadAcquire(psHu32(SBUS_F200));
					break;
				case 0x10:
					ret = SharedWord::LoadAcquire(psHu32(SBUS_F210));
					break;
				case 0x20:
					ret = SharedWord::LoadAcquire(psHu32(SBUS_F220));
					break;
				case 0x30:	// EE Side
					ret = SharedWord::LoadAcquire(psHu32(SBUS_F230));
					break;
				case 0x40:
					ret = SharedWord::LoadAcquire(psHu32(SBUS_F240)) | 0xF0000002;
					break;
				case 0x60:
					ret = 0;
					break;

				default:
					ret = psxHu32(mem);
					break;
				}
				//SIF_LOG("Sif reg read %x value %x", mem, ret);
				return ret;
			}
			return *(const u32 *)(p + (mem & 0xffff));
		}
		else
		{
			if (t == 0x1000)
				return DEV9read32(mem);
			return 0;
		}
	}
}

void iopMemWrite8(u32 mem, u8 value)
{
	mem &= 0x1fffffff;
	u32 t = mem >> 16;

	if (t == 0x1f80)
	{
		switch( mem & 0xf000 )
		{
			case 0x1000: IopMemory::iopHwWrite8_Page1(mem,value); break;
			case 0x3000: IopMemory::iopHwWrite8_Page3(mem,value); break;
			case 0x8000: IopMemory::iopHwWrite8_Page8(mem,value); break;

			default:
				psxHu8(mem) = value;
			break;
		}
	}
	else if (t == 0x1f40)
	{
		psxHw4Write8(mem, value);
	}
	else if (Arcade::IsActive() && ArcadeWrite8(mem, t, value))
	{
	}
	else
	{
		u8* p = (u8 *)(psxMemWLUT[mem >> 16]);
		if (p != NULL && !(psxRegs.CP0.n.Status & 0x10000) )
		{
			*(u8  *)(p + (mem & 0xffff)) = value;
			psxCpu->Clear(mem&~3, 1);
			psxIntNotifyRamWrite(mem, 1);
		}
		else
		{
			if (t == 0x1d00)
			{
				Console.WriteLn("sw8 [0x%08X]=0x%08X", mem, value);
				psxSu8(mem) = value;
				return;
			}
			if (t == 0x1000)
			{
				DEV9write8(mem, value); return;
			}
			PSXMEM_LOG("err sb %8.8lx = %x", mem, value);
		}
	}
}

void iopMemWrite16(u32 mem, u16 value)
{
	mem &= 0x1fffffff;
	u32 t = mem >> 16;

	if (t == 0x1f80)
	{
		switch( mem & 0xf000 )
		{
			case 0x1000: IopMemory::iopHwWrite16_Page1(mem,value); break;
			case 0x3000: IopMemory::iopHwWrite16_Page3(mem,value); break;
			case 0x8000: IopMemory::iopHwWrite16_Page8(mem,value); break;

			default:
				psxHu16(mem) = value;
				break;
		}
	} else if (Arcade::IsActive() && ArcadeWrite16(mem, t, value)) {
	} else
	{
		u8* p = (u8 *)(psxMemWLUT[mem >> 16]);
		if (p != NULL && !(psxRegs.CP0.n.Status & 0x10000) )
		{
			if( t==0x1D00 ) Console.WriteLn("sw16 [0x%08X]=0x%08X", mem, value);
			*(u16 *)(p + (mem & 0xffff)) = value;
			psxCpu->Clear(mem&~3, 1);
			psxIntNotifyRamWrite(mem, 2);
		}
		else
		{
			if (t == 0x1d00)
			{
				switch (mem & 0x8f0)
				{
					case 0x10:
						// write to ps2 mem
						IopSbusWriteLow16(psHu32(SBUS_F210), value);
						return;
					case 0x40:
						// write to ps2 mem
						IopSbusWriteControl(value);
						return;
					case 0x60:
						SharedWord::StoreRelease(psHu32(SBUS_F260), 0);
						return;
				}
#if PSX_EXTRALOGS
				DevCon.Warning("IOP 16 Write to %x value %x", mem, value);
#endif
				psxSu16(mem) = value; return;
			}
			if (t == 0x1F90) {
				SPU2write(mem, value); return;
			}
			if (t == 0x1000) {
				DEV9write16(mem, value); return;
			}
			PSXMEM_LOG("err sh %8.8lx = %x", mem, value);
		}
	}
}

void iopMemWrite32(u32 mem, u32 value)
{
	mem &= 0x1fffffff;
	u32 t = mem >> 16;

	if (t == 0x1f80)
	{
		switch( mem & 0xf000 )
		{
			case 0x1000: IopMemory::iopHwWrite32_Page1(mem,value); break;
			case 0x3000: IopMemory::iopHwWrite32_Page3(mem,value); break;
			case 0x8000: IopMemory::iopHwWrite32_Page8(mem,value); break;

			default:
				psxHu32(mem) = value;
			break;
		}
	} else if (Arcade::IsActive() && (t & 0xFF00) == ACATA_RANGE) {
		Console.Error("%-16s %08X:  %08X", "ACATA::Write32", mem, value);
	} else
	{
		//see also Hw.c
		u8* p = (u8 *)(psxMemWLUT[mem >> 16]);
		if( p != NULL && !(psxRegs.CP0.n.Status & 0x10000) )
		{
			*(u32 *)(p + (mem & 0xffff)) = value;
			psxCpu->Clear(mem&~3, 1);
			psxIntNotifyRamWrite(mem, 4);
		}
		else
		{
			if (t == 0x1d00)
			{
				MEM_LOG("iop Sif reg write %x value %x", mem, value);
				switch (mem & 0x8f0)
				{
					case 0x00:		// EE write path (EE/IOP readable)
						return;		// this is the IOP, so read-only (do nothing)

					case 0x10:		// IOP write path (EE/IOP readable)
						SharedWord::StoreRelease(psHu32(SBUS_F210), value);
						return;

					case 0x20:		// Bits cleared when written from IOP.
						SharedWord::FetchAnd(psHu32(SBUS_F220), ~value);
						return;

					case 0x30:		// bits set when written from IOP
						SharedWord::FetchOr(psHu32(SBUS_F230), value);
						return;

					case 0x40:		// Control Register
						IopSbusWriteControl(value);
						return;

					case 0x60:
						SharedWord::StoreRelease(psHu32(SBUS_F260), 0);
						return;

				}
#if PSX_EXTRALOGS
				DevCon.Warning("IOP 32 Write to %x value %x", mem, value);
#endif
				psxSu32(mem) = value;

				// wtf?  why were we writing to the EE's sif space?  Commenting this out doesn't
				// break any of my games, and should be more correct, but I guess we'll see.  --air
				//*(u32*)(eeHw+0xf200+(mem&0xf0)) = value;
				return;
			}
			else if (t == 0x1000)
			{
				DEV9write32(mem, value); return;
			}
		}
	}
}

int iopMemSafeCmpBytes(u32 mem, const void* src, u32 size)
{
	// can memcpy so long as pages aren't crossed
	const u8* sptr = static_cast<const u8*>(src);
	const u8* const sptr_end = sptr + size;
	while (sptr != sptr_end)
	{
		u8* dst = iopVirtMemW<u8>(mem);
		if (!dst)
			return -1;

		const u32 remaining_in_page = std::min(0x1000 - (mem & 0xfff), static_cast<u32>(sptr_end - sptr));
		const int res = std::memcmp(sptr, dst, remaining_in_page);
		if (res != 0)
			return res;

		sptr += remaining_in_page;
		mem += remaining_in_page;
	}

	return 0;
}

bool iopMemSafeReadBytes(u32 mem, void* dst, u32 size)
{
	// can memcpy so long as pages aren't crossed
	u8* dptr = static_cast<u8*>(dst);
	u8* const dptr_end = dptr + size;
	while (dptr != dptr_end)
	{
		const u8* src = iopVirtMemR<u8>(mem);
		if (!src)
			return false;

		const u32 remaining_in_page = std::min(0x1000 - (mem & 0xfff), static_cast<u32>(dptr_end - dptr));
		std::memcpy(dptr, src, remaining_in_page);
		dptr += remaining_in_page;
		mem += remaining_in_page;
	}

	return true;
}

bool iopMemSafeWriteBytes(u32 mem, const void* src, u32 size)
{
	// can memcpy so long as pages aren't crossed
	const u8* sptr = static_cast<const u8*>(src);
	const u8* const sptr_end = sptr + size;
	while (sptr != sptr_end)
	{
		u8* dst = iopVirtMemW<u8>(mem);
		if (!dst)
			return false;

		const u32 remaining_in_page = std::min(0x1000 - (mem & 0xfff), static_cast<u32>(sptr_end - sptr));
		std::memcpy(dst, sptr, remaining_in_page);
		iopMemClearCode(mem, remaining_in_page);
		psxIntNotifyRamWrite(mem, remaining_in_page);
		sptr += remaining_in_page;
		mem += remaining_in_page;
	}

	return true;
}

void iopMemClearCode(u32 mem, u32 size)
{
	mem &= 0x1fffffff;
	psxCpu->Clear(mem & ~3u, ((mem & 3) + size + 3) / 4);
}

std::string iopMemReadString(u32 mem, int maxlen)
{
	std::string ret;
	char c;

	while ((c = iopMemRead8(mem++)) && maxlen--)
		ret.push_back(c);

	return ret;
}

u8 IOPMemoryInterface::Read8(u32 address, bool* valid)
{
	if (valid)
		*valid = true;
	return iopMemRead8(address);
}

u16 IOPMemoryInterface::Read16(u32 address, bool* valid)
{
	if (valid)
		*valid = true;
	return iopMemRead16(address);
}

u32 IOPMemoryInterface::Read32(u32 address, bool* valid)
{
	if (valid)
		*valid = true;
	return iopMemRead32(address);
}

u64 IOPMemoryInterface::Read64(u32 address, bool* valid)
{
	if (valid)
		*valid = false;
	return 0;
}

u128 IOPMemoryInterface::Read128(u32 address, bool* valid)
{
	if (valid)
		*valid = false;
	return u128::From64(0);
}

bool IOPMemoryInterface::ReadBytes(u32 address, void* dest, u32 size)
{
	return iopMemSafeReadBytes(address, dest, size);
}

bool IOPMemoryInterface::Write8(u32 address, u8 value)
{
	IOP_SIDE_ASSERT();
	iopMemWrite8(address, value);
	return true;
}

bool IOPMemoryInterface::Write16(u32 address, u16 value)
{
	IOP_SIDE_ASSERT();
	iopMemWrite16(address, value);
	return true;
}

bool IOPMemoryInterface::Write32(u32 address, u32 value)
{
	IOP_SIDE_ASSERT();
	iopMemWrite32(address, value);
	return true;
}

bool IOPMemoryInterface::Write64(u32 address, u64 value)
{
	return false;

}
bool IOPMemoryInterface::Write128(u32 address, u128 value)
{
	return false;
}

bool IOPMemoryInterface::WriteBytes(u32 address, const void* src, u32 size)
{
	IOP_SIDE_ASSERT();
	return iopMemSafeWriteBytes(address, src, size);
}

bool IOPMemoryInterface::CompareBytes(u32 address, const void* src, u32 size)
{
	return iopMemSafeCmpBytes(address, src, size) == 0;
}
