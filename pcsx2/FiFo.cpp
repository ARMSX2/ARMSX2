// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"

#include "Gif.h"
#include "Gif_Unit.h"
#include "MTGS.h"
#include "VUmicro.h"
#include "Vif.h"
#include "Vif_Dma.h"

//////////////////////////////////////////////////////////////////////////
/////////////////////////// Quick & dirty FIFO :D ////////////////////////
//////////////////////////////////////////////////////////////////////////

// Notes on FIFO implementation
//
// The FIFO consists of four separate pages of HW register memory, each mapped to a
// PS2 device.  They are listed as follows:
//
// 0x4000 - 0x5000 : VIF0  (all registers map to 0x4000)
// 0x5000 - 0x6000 : VIF1  (all registers map to 0x5000)
// 0x6000 - 0x7000 : GS    (all registers map to 0x6000)
// 0x7000 - 0x8000 : IPU   (registers map to 0x7000 and 0x7010, respectively)

void ReadFIFO_VIF1(mem128_t* out)
{
	if (vif1Regs.stat.test(VIF1_STAT_INT | VIF1_STAT_VSS | VIF1_STAT_VIS | VIF1_STAT_VFS))
		DevCon.Warning("Reading from vif1 fifo when stalled");

	ZeroQWC(out); // Clear first in case no data gets written...
	// The guest chooses when to read, so an empty FIFO is its doing, not ours. It reads zeroes.
	if (vif1Regs.stat.FQC == 0)
		DevCon.Warning("Reading from vif1 fifo when it is empty (FQC = 0)");
	if (vif1Regs.stat.FDR)
	{
		if (vif1Regs.stat.FQC > vif1.GSLastDownloadSize)
		{
			DevCon.Warning("Warning! GS Download size < FIFO count!");
		}
		if (vif1Regs.stat.FQC > 0)
		{
			MTGS::InitAndReadFIFO(reinterpret_cast<u8*>(out), 1);
			vif1.GSLastDownloadSize--;
			GUNIT_LOG("ReadFIFO_VIF1");
			if (vif1.GSLastDownloadSize <= 16)
				gifRegs.stat.OPH = false;
			vif1Regs.stat.FQC = std::min((u32)16, vif1.GSLastDownloadSize);
		}
	}

	VIF_LOG("ReadFIFO/VIF1 -> 0x%08X.%08X.%08X.%08X", out->_u32[0], out->_u32[1], out->_u32[2], out->_u32[3]);
}

//////////////////////////////////////////////////////////////////////////
// WriteFIFO Pages
//
// What the EE stored to a VIF's FIFO and the VIF has not taken, because it waits for its VU or the GIF. The words are in
// the FIFO's own page of eeHw, oldest first, and their number is the page's last word. The EE reaches that page only
// through the functions here, and a save state has it.
//
// The console's FIFO holds 8 quadwords for VIF0 and 16 for VIF1, and a store to a full one waits. Here that store is
// charged to the EE and its quadword is kept as well, since what the VIF waits for may need an event that runs after the
// store. The charge grows with what the page holds, so that the page is full only after a wait of some 3.7 million cycles.
static u32* const s_vif_fifo[2] = {&psHu32(VIF0_FIFO), &psHu32(VIF1_FIFO)};
static constexpr u32 VIF_FIFO_COUNT_WORD = 0xffc / 4;
static constexpr u32 VIF_FIFO_FULL_WORDS[2] = {8 * 4, 16 * 4};
static constexpr u32 VIF_FIFO_MAX_WORDS = 255 * 4;
static constexpr s32 VIF_FIFO_RETRY_CYCLES = 128;

u32 vifFifoWords(int idx)
{
	return s_vif_fifo[idx][VIF_FIFO_COUNT_WORD];
}

static void vifSetFifoWords(int idx, u32 words)
{
	s_vif_fifo[idx][VIF_FIFO_COUNT_WORD] = words;
	if (!vifXRegs.stat.FDR) // with FDR set, which only VIF1 has, it counts what the GS sends
		vifXRegs.stat.FQC = std::min(words + 3, VIF_FIFO_FULL_WORDS[idx]) / 4;
}

void vifFifoClear(int idx)
{
	vifSetFifoWords(idx, 0);
}

// The VIF takes words of the FIFO. Returns how many stay there. Where the VIF's DMA goes on, in its registers and inside
// a quadword, is the same as before.
static u32 vifTakeFifoWords(int idx, u32* data, u32 words)
{
	vifStruct& vifX = GetVifX;
	const tVIF_CTRL dma_position = vifX.irqoffset;
	if (idx)
		VIF1transfer(data, words, true);
	else
		VIF0transfer(data, words, true);
	vifX.irqoffset = dma_position;

	// A VIF stops after a command with the i bit. Outside a DMA nothing raises its interrupt, and what follows is lost.
	const u32 left = (vifX.irq && !vifX.cmd && !vifXch.chcr.STR) ? 0 : vifX.vifpacketsize;

	if (vifX.cmd)
	{
		if (vifX.done && !vifXch.qwc)
			vifXRegs.stat.VPS = VPS_WAITING;
	}
	else
		vifXRegs.stat.VPS = VPS_IDLE;

	if (idx && gifRegs.stat.APATH == 2 && gifUnit.gifPath[1].isDone())
	{
		gifRegs.stat.APATH = 0;
		gifRegs.stat.OPH = 0;
		vif1Regs.stat.VGW = false; //Let vif continue if it's stuck on a flush

		if (gifUnit.checkPaths(1, 0, 1))
			gifUnit.Execute(false, true);
	}

	return left;
}

bool vifFifoGoesFirst(int idx)
{
	const u32 words = vifFifoWords(idx);
	if (words == 0)
		return false;

	vifStruct& vifX = GetVifX;
	u32* const fifo = s_vif_fifo[idx];
	const bool stopped = vifXRegs.stat.test(VIF_STAT_VSS | VIF_STAT_VIS | VIF_STAT_VFS); // until FBRST.STC
	u32 left = words;
	if (!stopped && !vifX.waitforvu)
	{
		u32 before;
		do // with a DMA on, a VIF also breaks off where it does not wait, as after a DIRECT
		{
			before = left;
			vifX.vifstalled.enabled = false;
			left = vifTakeFifoWords(idx, fifo + (words - left), left);
		} while (left != 0 && left != before);
		std::memmove(fifo, fifo + (words - left), left * sizeof(u32));
	}
	vifSetFifoWords(idx, left);

	if (left == 0)
		return !vifXch.chcr.STR;
	if (!stopped && vifX.irq && !vifX.cmd)
		return false;

	// While VGW is set the GIF puts off the end of its DMA for VIF1 to go on, which it cannot do before FBRST.STC or
	// the end of VU1's program. A command that then waits for the GIF sets VGW again.
	if (idx && (stopped || vifX.waitforvu))
		vif1Regs.stat.VGW = false;
	CPU_SET_DMASTALL(idx ? DMAC_VIF1 : DMAC_VIF0, true);
	const s32 vu_cycles = std::max(16, idx ? cpuGetCycles(VU_MTVU_BUSY) : 0);
	CPU_INT(idx ? VIF_VU1_FINISH : VIF_VU0_FINISH, vifX.waitforvu ? vu_cycles : VIF_FIFO_RETRY_CYCLES);
	return true;
}

static void vifWriteFifo(int idx, const mem128_t* value)
{
	const u32 full_words = VIF_FIFO_FULL_WORDS[idx];
	if (vifFifoWords(idx) + 4 > full_words)
	{
		if (idx)
		{
			if (vif1.waitforvu)
				vu1Finish(true);
			vif1VUFinish();
		}
		else
			vif0VUFinish();
		if (vifFifoWords(idx) + 4 > full_words)
		{
			const u32 qwords_over = (vifFifoWords(idx) + 4 - full_words + 3) / 4;
			cpuRegs.cycle += qwords_over * VIF_FIFO_RETRY_CYCLES;
		}
	}

	const u32 words = vifFifoWords(idx);
	if (words != 0)
	{
		if (words + 4 > VIF_FIFO_MAX_WORDS)
			return;
		std::memcpy(s_vif_fifo[idx] + words, value, sizeof(*value));
		vifSetFifoWords(idx, words + 4);
		if (words + 8 > VIF_FIFO_MAX_WORDS)
			Console.Error("VIF%d FIFO: VIF%d still waits after 255 quadwords. What the EE stores until it goes on is lost.", idx, idx);
		return;
	}

	const u32 left = vifTakeFifoWords(idx, (u32*)value, 4);
	pxAssertMsg(left == 0 || !vifXch.chcr.STR, "a store to a VIF's FIFO while its DMA waits is not implemented");
	if (left != 0 && !vifXch.chcr.STR)
	{
		std::memcpy(s_vif_fifo[idx], &value->_u32[4 - left], left * sizeof(u32));
		vifSetFifoWords(idx, left);
		vifFifoGoesFirst(idx);
	}
}

void WriteFIFO_VIF0(const mem128_t* value)
{
	VIF_LOG("WriteFIFO/VIF0 <- 0x%08X.%08X.%08X.%08X", value->_u32[0], value->_u32[1], value->_u32[2], value->_u32[3]);

	if (vif0.irqoffset.value != 0 && vif0.vifstalled.enabled)
		DevCon.Warning("Offset on VIF0 FIFO start!");

	vifWriteFifo(0, value);
}

void WriteFIFO_VIF1(const mem128_t* value)
{
	VIF_LOG("WriteFIFO/VIF1 <- 0x%08X.%08X.%08X.%08X", value->_u32[0], value->_u32[1], value->_u32[2], value->_u32[3]);

	if (vif1Regs.stat.FDR)
	{
		DevCon.Warning("writing to fifo when fdr is set!");
	}
	if (vif1Regs.stat.test(VIF1_STAT_INT | VIF1_STAT_VSS | VIF1_STAT_VIS | VIF1_STAT_VFS))
	{
		DevCon.Warning("writing to vif1 fifo when stalled");
	}
	if (vif1.irqoffset.value != 0 && vif1.vifstalled.enabled)
	{
		DevCon.Warning("Offset on VIF1 FIFO start!");
	}

	vifWriteFifo(1, value);
}

void WriteFIFO_GIF(const mem128_t* value)
{
	GUNIT_LOG("WriteFIFO_GIF()");
	if ((!gifUnit.CanDoPath3() || gif_fifo.fifoSize > 0))
	{
		//DevCon.Warning("GIF FIFO HW Write");
		gif_fifo.write_fifo((u32*)value, 1);
		gif_fifo.read_fifo();
	}
	else
	{
		gifUnit.TransferGSPacketData(GIF_TRANS_FIFO, (u8*)value, 16);
	}

	if (gifUnit.gifPath[GIF_PATH_3].state == GIF_PATH_WAIT)
		gifUnit.gifPath[GIF_PATH_3].state = GIF_PATH_IDLE;

	if (gifRegs.stat.APATH == 3)
	{
		gifRegs.stat.APATH = 0;
		gifRegs.stat.OPH = 0;

		if (gifUnit.gifPath[GIF_PATH_3].state == GIF_PATH_IDLE || gifUnit.gifPath[GIF_PATH_3].state == GIF_PATH_WAIT)
		{
			if (gifUnit.checkPaths(1, 1, 0))
				gifUnit.Execute(false, true);
		}
	}
}
