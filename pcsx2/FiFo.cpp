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
void WriteFIFO_VIF0(const mem128_t* value)
{
	VIF_LOG("WriteFIFO/VIF0 <- 0x%08X.%08X.%08X.%08X", value->_u32[0], value->_u32[1], value->_u32[2], value->_u32[3]);

	vif0ch.qwc += 1;
	if (vif0.irqoffset.value != 0 && vif0.vifstalled.enabled)
		DevCon.Warning("Offset on VIF0 FIFO start!");
	[[maybe_unused]] bool ret = VIF0transfer((u32*)value, 4);

	if (vif0.cmd)
	{
		if (vif0.done && vif0ch.qwc == 0)
			vif0Regs.stat.VPS = VPS_WAITING;
	}
	else
	{
		vif0Regs.stat.VPS = VPS_IDLE;
	}

	pxAssertMsg(ret, "vif stall code not implemented");
}

// What the EE stored to VIF1's FIFO and VIF1 has not taken, because it waits for VU1 or the GIF. The words are in the
// FIFO's own page of eeHw, oldest first, and their number is the page's last word. The EE reaches that page only
// through the functions here, and a save state has it.
//
// The console's FIFO holds 16 quadwords and a store to a full one waits. Here that store is charged to the EE and its
// quadword is kept as well, since what VIF1 waits for may need an event that runs after the store. The charge grows with
// what the page holds, so that the page is full only after a wait of some 3.7 million cycles.
static u32* const s_vif1_fifo = &psHu32(VIF1_FIFO);
static u32& s_vif1_fifo_words = psHu32(VIF1_FIFO + 0xffc);
static constexpr u32 VIF1_FIFO_FULL_WORDS = 16 * 4;
static constexpr u32 VIF1_FIFO_MAX_WORDS = 255 * 4;
static constexpr s32 VIF1_FIFO_RETRY_CYCLES = 128;

static void vif1SetFifoWords(u32 words)
{
	s_vif1_fifo_words = words;
	if (!vif1Regs.stat.FDR) // with FDR set it counts what the GS sends
		vif1Regs.stat.FQC = std::min(words + 3, VIF1_FIFO_FULL_WORDS) / 4;
}

// VIF1 takes words of the FIFO. Returns how many stay there. Where D1 goes on, in its registers and inside a quadword,
// is the same as before.
static u32 vif1TakeFifoWords(u32* data, u32 words)
{
	const tVIF_CTRL dma_position = vif1.irqoffset;
	VIF1transfer(data, words, true);
	vif1.irqoffset = dma_position;

	// VIF1 stops after a command with the i bit. Outside a DMA nothing raises its interrupt, and what follows is lost.
	const u32 left = (vif1.irq && !vif1.cmd && !vif1ch.chcr.STR) ? 0 : vif1.vifpacketsize;

	if (vif1.cmd)
	{
		if (vif1.done && !vif1ch.qwc)
			vif1Regs.stat.VPS = VPS_WAITING;
	}
	else
		vif1Regs.stat.VPS = VPS_IDLE;

	if (gifRegs.stat.APATH == 2 && gifUnit.gifPath[1].isDone())
	{
		gifRegs.stat.APATH = 0;
		gifRegs.stat.OPH = 0;
		vif1Regs.stat.VGW = false; //Let vif continue if it's stuck on a flush

		if (gifUnit.checkPaths(1, 0, 1))
			gifUnit.Execute(false, true);
	}

	return left;
}

bool vif1FifoHoldsData()
{
	return s_vif1_fifo_words != 0;
}

void vif1FifoClear()
{
	vif1SetFifoWords(0);
}

bool vif1FifoGoesFirst()
{
	if (!vif1FifoHoldsData())
		return false;

	const u32 words = s_vif1_fifo_words;
	const bool stopped = vif1Regs.stat.test(VIF1_STAT_VSS | VIF1_STAT_VIS | VIF1_STAT_VFS); // until FBRST.STC
	u32 left = words;
	if (!stopped && !vif1.waitforvu)
	{
		u32 before;
		do // with a DMA on, VIF1 also breaks off where it does not wait, as after a DIRECT
		{
			before = left;
			vif1.vifstalled.enabled = false;
			left = vif1TakeFifoWords(s_vif1_fifo + (words - left), left);
		} while (left != 0 && left != before);
		std::memmove(s_vif1_fifo, s_vif1_fifo + (words - left), left * sizeof(u32));
	}
	vif1SetFifoWords(left);

	if (left == 0)
		return !vif1ch.chcr.STR;
	if (!stopped && vif1.irq && !vif1.cmd)
		return false;

	// While VGW is set the GIF puts off the end of its DMA for VIF1 to go on, which it cannot do before FBRST.STC or
	// the end of VU1's program. A command that then waits for the GIF sets VGW again.
	if (stopped || vif1.waitforvu)
		vif1Regs.stat.VGW = false;
	CPU_SET_DMASTALL(DMAC_VIF1, true);
	CPU_INT(VIF_VU1_FINISH, vif1.waitforvu ? std::max(16, cpuGetCycles(VU_MTVU_BUSY)) : VIF1_FIFO_RETRY_CYCLES);
	return true;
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

	if (s_vif1_fifo_words + 4 > VIF1_FIFO_FULL_WORDS)
	{
		if (vif1.waitforvu)
			vu1Finish(true);
		vif1VUFinish();
		if (s_vif1_fifo_words + 4 > VIF1_FIFO_FULL_WORDS)
		{
			const u32 qwords_over = (s_vif1_fifo_words + 4 - VIF1_FIFO_FULL_WORDS + 3) / 4;
			cpuRegs.cycle += qwords_over * VIF1_FIFO_RETRY_CYCLES;
		}
	}

	if (vif1FifoHoldsData())
	{
		if (s_vif1_fifo_words + 4 > VIF1_FIFO_MAX_WORDS)
			return;
		std::memcpy(s_vif1_fifo + s_vif1_fifo_words, value, sizeof(*value));
		vif1SetFifoWords(s_vif1_fifo_words + 4);
		if (s_vif1_fifo_words + 4 > VIF1_FIFO_MAX_WORDS)
			Console.Error("VIF1 FIFO: VIF1 still waits after 255 quadwords. What the EE stores until it goes on is lost.");
		return;
	}

	const u32 left = vif1TakeFifoWords((u32*)value, 4);
	pxAssertMsg(left == 0 || !vif1ch.chcr.STR, "a store to the VIF1 FIFO while a DMA waits is not implemented");
	if (left != 0 && !vif1ch.chcr.STR)
	{
		std::memcpy(s_vif1_fifo, &value->_u32[4 - left], left * sizeof(u32));
		vif1SetFifoWords(left);
		vif1FifoGoesFirst();
	}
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
