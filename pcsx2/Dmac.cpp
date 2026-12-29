// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "DebugTools/PineTrace.h"
#include "GSPace.h"
#include "Hardware.h"
#include "MTVU.h"
#include "IopThread/IopThreadVm.h"
#include "Sif.h"

#include "IPU/IPUdma.h"
#include "ps2/HwInternal.h"

#include <tuple>

bool DMACh::transfer(const char *s, tDMA_TAG* ptag)
{
	if (ptag == NULL)  					 // Is ptag empty?
	{
		throwBusError(s);
		return false;
	}
    chcrTransfer(ptag);

    qwcTransfer(ptag);
    return true;
}

void DMACh::unsafeTransfer(tDMA_TAG* ptag)
{
    chcrTransfer(ptag);
    qwcTransfer(ptag);
}

tDMA_TAG *DMACh::getAddr(u32 addr, u32 num, bool write)
{
	tDMA_TAG *ptr = dmaGetAddr(addr, write);
	if (ptr == NULL)
	{
		throwBusError("dmaGetAddr");
		setDmacStat(num);
		chcr.STR = false;
	}

	return ptr;
}

tDMA_TAG *DMACh::DMAtransfer(u32 addr, u32 num)
{
	tDMA_TAG *tag = getAddr(addr, num, false);

	if (tag == NULL) return NULL;

    chcrTransfer(tag);
    qwcTransfer(tag);
    return tag;
}

tDMA_TAG DMACh::dma_tag()
{
	return chcr.tag();
}

std::string DMACh::cmq_to_str() const
{
	return StringUtil::StdStringFromFormat("chcr = %x, madr = %x, qwc  = %x", chcr._u32, madr, qwc);
}

std::string DMACh::cmqt_to_str() const
{
	return StringUtil::StdStringFromFormat("chcr = %x, madr = %x, qwc  = %x, tadr = %1x", chcr._u32, madr, qwc, tadr);
}

__fi void throwBusError(const char *s)
{
    Console.Error("%s BUSERR", s);
    dmacRegs.stat.BEIS = true;
}

__fi void setDmacStat(u32 num)
{
	dmacRegs.stat.set_flags(1 << num);
}

// Note: Dma addresses are guaranteed to be aligned to 16 bytes (128 bits)
__fi tDMA_TAG* SPRdmaGetAddr(u32 addr, bool write)
{
	// if (addr & 0xf) { DMA_LOG("*PCSX2*: DMA address not 128bit aligned: %8.8x", addr); }

	//For some reason Getaway references SPR Memory from itself using SPR0, oh well, let it i guess...
	if((addr & 0x70000000) == 0x70000000)
	{
		return (tDMA_TAG*)&eeMem->Scratch[addr & 0x3ff0];
	}

	// FIXME: Why??? DMA uses physical addresses
	addr &= 0x1ffffff0;

	if (addr < Ps2MemSize::ExposedRam)
	{
		return (tDMA_TAG*)&eeMem->Main[addr];
	}
	else if (addr < 0x10000000)
	{
		return (tDMA_TAG*)(write ? eeMem->ZeroWrite : eeMem->ZeroRead);
	}
	else if ((addr >= 0x11000000) && (addr < 0x11010000))
	{
		if (addr >= 0x11008000 && THREAD_VU1)
		{
			DevCon.Warning("MTVU: SPR Accessing VU1 Memory");
			vu1Thread.WaitVU();
		}

		//Access for VU Memory

		if((addr >= 0x1100c000) && (addr < 0x11010000))
		{
			//DevCon.Warning("VU1 Mem %x", addr);
			return (tDMA_TAG*)(VU1.Mem + (addr & 0x3ff0));
		}

		if((addr >= 0x11004000) && (addr < 0x11008000))
		{
			//DevCon.Warning("VU0 Mem %x", addr);
			return (tDMA_TAG*)(VU0.Mem + (addr & 0xff0));
		}

		//Possibly not needed but the manual doesn't say SPR cannot access it.
		if((addr >= 0x11000000) && (addr < 0x11004000))
		{
			//DevCon.Warning("VU0 Micro %x", addr);
			return (tDMA_TAG*)(VU0.Micro + (addr & 0xff0));
		}

		if((addr >= 0x11008000) && (addr < 0x1100c000))
		{
			//DevCon.Warning("VU1 Micro %x", addr);
			return (tDMA_TAG*)(VU1.Micro + (addr & 0x3ff0));
		}


		// Unreachable
		return NULL;
	}
	else
	{
		Console.Error( "*PCSX2*: DMA error: %8.8x", addr);
		return NULL;
	}
}

// Note: Dma addresses are guaranteed to be aligned to 16 bytes (128 bits)
__ri tDMA_TAG *dmaGetAddr(u32 addr, bool write)
{
	// if (addr & 0xf) { DMA_LOG("*PCSX2*: DMA address not 128bit aligned: %8.8x", addr); }
	if (DMA_TAG(addr).SPR) return (tDMA_TAG*)&eeMem->Scratch[addr & 0x3ff0];

	// FIXME: Why??? DMA uses physical addresses
	addr &= 0x1ffffff0;

	if (addr < Ps2MemSize::ExposedRam)
	{
		return (tDMA_TAG*)&eeMem->Main[addr];
	}
	else if (addr < 0x10000000)
	{
		return (tDMA_TAG*)(write ? eeMem->ZeroWrite : eeMem->ZeroRead);
	}
	else if (addr < 0x10004000)
	{
		// Secret scratchpad address for DMA = end of maximum main memory?
		//Console.Warning("Writing to the scratchpad without the SPR flag set!");
		return (tDMA_TAG*)&eeMem->Scratch[addr & 0x3ff0];
	}
	else
	{
		Console.Error( "*PCSX2*: DMA error: %8.8x", addr);
		return NULL;
	}
}


// Returns true if the DMA is enabled and executed successfully.  Returns false if execution
// was blocked (DMAE or master DMA enabler).
static bool QuickDmaExec( void (*func)(), u32 mem)
{
	bool ret = false;
    DMACh& reg = (DMACh&)psHu32(mem);

	if (reg.chcr.STR && dmacRegs.ctrl.DMAE && !psHu8(DMAC_ENABLER+2))
	{
#if defined(PCSX2_DEVBUILD) && defined(ENABLE_PINE_DEBUGGER)
		PineTrace::Probe(TraceLogging.EE.DMAC, "resume channel=%d", ChannelNumber(mem));
#endif
		func();
		ret = true;
	}

	return ret;
}


static tDMAC_QUEUE QueuedDMA(0);
static u32 oldvalue = 0;

static void StartQueuedDMA()
{
	if (QueuedDMA.VIF0) { DMA_LOG("Resuming DMA for VIF0"); QueuedDMA.VIF0 = !QuickDmaExec(dmaVIF0, D0_CHCR); }
	if (QueuedDMA.VIF1) { DMA_LOG("Resuming DMA for VIF1"); QueuedDMA.VIF1 = !QuickDmaExec(dmaVIF1, D1_CHCR); }
	if (QueuedDMA.GIF ) { DMA_LOG("Resuming DMA for GIF" ); QueuedDMA.GIF  = !QuickDmaExec(dmaGIF , D2_CHCR); }
	if (QueuedDMA.IPU0) { DMA_LOG("Resuming DMA for IPU0"); QueuedDMA.IPU0 = !QuickDmaExec(dmaIPU0, D3_CHCR); }
	if (QueuedDMA.IPU1) { DMA_LOG("Resuming DMA for IPU1"); QueuedDMA.IPU1 = !QuickDmaExec(dmaIPU1, D4_CHCR); }
	if (QueuedDMA.SIF0) { DMA_LOG("Resuming DMA for SIF0"); QueuedDMA.SIF0 = !QuickDmaExec(dmaSIF0, D5_CHCR); }
	if (QueuedDMA.SIF1) { DMA_LOG("Resuming DMA for SIF1"); QueuedDMA.SIF1 = !QuickDmaExec(dmaSIF1, D6_CHCR); }
	if (QueuedDMA.SIF2) { DMA_LOG("Resuming DMA for SIF2"); QueuedDMA.SIF2 = !QuickDmaExec(dmaSIF2, D7_CHCR); }
	if (QueuedDMA.SPR0) { DMA_LOG("Resuming DMA for SPR0"); QueuedDMA.SPR0 = !QuickDmaExec(dmaSPR0, D8_CHCR); }
	if (QueuedDMA.SPR1) { DMA_LOG("Resuming DMA for SPR1"); QueuedDMA.SPR1 = !QuickDmaExec(dmaSPR1, D9_CHCR); }
}

void dmacReset()
{
	QueuedDMA.reset();
}

// Whether the transfer of a channel with STR set has begun, told from what a save state holds. From its start to its end a
// transfer has an event to come, or its dmastall bit set, or its SIF busy, or its VIF stopped, stalled or waiting. One that
// was queued while the VIF was in such a state looks the same and is taken as begun: it then does not start after the load,
// but a transfer that has begun must never start again.
static bool DmaHasBegun(uint channel)
{
	u32 events = 1u << channel;
	switch (channel)
	{
		case DMAC_VIF0:
			if (vif0.waitforvu || vif0Regs.stat.test(VIF0_STAT_VSS | VIF0_STAT_VIS | VIF0_STAT_VFS))
				return true;
			break;
		case DMAC_VIF1:
			if (vif1.waitforvu || vif1Regs.stat.VGW || vif1Regs.stat.test(VIF1_STAT_VSS | VIF1_STAT_VIS | VIF1_STAT_VFS))
				return true;
			events |= 1u << DMAC_MFIFO_VIF;
			break;
		case DMAC_GIF:
			events |= 1u << DMAC_MFIFO_GIF;
			break;
		case DMAC_SIF0:
			if (sif0.ee.busy)
				return true;
			break;
		case DMAC_SIF1:
			if (sif1.ee.busy)
				return true;
			break;
		default:
			break;
	}
	return ((cpuRegs.interrupt | cpuRegs.dmastall) & events) != 0;
}

void dmacStateLoaded()
{
	QueuedDMA.reset();
	if (dmacRegs.ctrl.DMAE && !psHu8(DMAC_ENABLER + 2))
		return; // nothing waits for a DMAC that runs

	// SIF2 is left out: a state does not hold whether it is busy.
	static constexpr std::pair<uint, u32> channels[] = {{DMAC_VIF0, D0_CHCR}, {DMAC_VIF1, D1_CHCR}, {DMAC_GIF, D2_CHCR},
		{DMAC_FROM_IPU, D3_CHCR}, {DMAC_TO_IPU, D4_CHCR}, {DMAC_SIF0, D5_CHCR}, {DMAC_SIF1, D6_CHCR}, {DMAC_FROM_SPR, D8_CHCR},
		{DMAC_TO_SPR, D9_CHCR}};
	for (const auto& [channel, chcr] : channels)
	{
		if (((DMACh&)psHu32(chcr)).chcr.STR && !DmaHasBegun(channel))
			QueuedDMA._u16 |= 1 << channel;
	}
}

#ifdef PCSX2_RECOMPILER_TESTS
u32 dmacQueuedForTest()
{
	return QueuedDMA._u16;
}
#endif

static __ri void DmaExec( void (*func)(), u32 mem, u32 value )
{
	DMACh& reg = (DMACh&)psHu32(mem);
    tDMA_CHCR chcr(value);

	// Finish a held transfer before a restart writes the new channel state.
	// A force stop cancels the hold and takes the normal stop path below.
	if (reg.chcr.STR && GSPace::PacingOn()) [[unlikely]]
	{
		const uint channel = ChannelNumber(mem);
		if ((channel == DMAC_VIF1 || channel == DMAC_GIF) && GSPace::OnHeldChannelWrite(channel, chcr.STR))
		{
			cpuClearInt(channel);
			if (channel == DMAC_VIF1)
				vif1Interrupt();
			else
				gifInterrupt();
		}
	}

	//It's invalid for the hardware to write a DMA while it is active, not without Suspending the DMAC
	if (reg.chcr.STR)
	{
		const uint channel = ChannelNumber(mem);

		// A stop of a SIF channel is the BIOS's sceSifSetDma making room for its next transfer: see SyncIopForSifChannelStop.
		if (chcr.STR == 0 && (channel == DMAC_SIF0 || channel == DMAC_SIF1) &&
			IopThread::SyncIopForSifChannelStop(channel == DMAC_SIF0 ? 0 : 1))
		{
			// A transfer the IOP finished on the way has its completion scheduled, a few cycles ahead: deliver it now, the stop would cancel it.
			if (cpuRegs.interrupt & (1u << channel))
			{
				cpuClearInt(channel);
				if (channel == DMAC_SIF0)
					EEsif0Interrupt();
				else
					EEsif1Interrupt();
			}
			if (!reg.chcr.STR)
			{
				// Nothing is running any more, so the write lands on an idle channel.
				reg.chcr.set(chcr._u32);
				return;
			}
		}

		//As the manual states "Fields other than STR can only be written to when the DMA is stopped"
		//Also "The DMA may not stop properly just by writing 0 to STR"
		//So the presumption is that STR can be written to (ala force stop the DMA) but nothing else
		//If the developer wishes to alter any of the other fields, it must be done AFTER the STR has been written,
		//it will not work before or during this event.
		if(chcr.STR == 0)
		{
			//DevCon.Warning(L"32bit Force Stopping %s (Current CHCR %x) while DMA active", ChcrName(mem), reg.chcr._u32, chcr._u32);
			reg.chcr.STR = 0;
			//We need to clear any existing DMA loops that are in progress else they will continue!

			if(channel == 1)
			{
				cpuClearInt( 10 );
				QueuedDMA._u16 &= ~(1 << 10); //Clear any queued DMA requests for this channel
			}
			else if (channel == 2)
			{
				cpuClearInt( 11 );
				QueuedDMA._u16 &= ~(1 << 11); //Clear any queued DMA requests for this channel
			}
			else if (channel == DMAC_SIF0 || channel == DMAC_SIF1)
			{
				// The stop ends the EE side of the transfer, as a pump that finds STR clear would. Left busy, a pump the IOP
				// starts after the restart, before the EE's own pump, would carry the restarted chain to its end, and the EE's
				// pump would then open it again and read past it.
				_sif& sif = (channel == DMAC_SIF0) ? sif0 : sif1;
				sif.ee.busy = false;
				sif.ee.end = false;
			}

			cpuClearInt( channel );
			if (channel == DMAC_SIF1)
				sif1UpdateStall();
			QueuedDMA._u16 &= ~(1 << channel); //Clear any queued DMA requests for this channel
		}
		//else DevCon.Warning(L"32bit Attempted to change %s CHCR (Currently %x) with %x while DMA active, ignoring QWC = %x", ChcrName(mem), reg.chcr._u32, chcr._u32, reg.qwc);
		return;
	}

	//if(reg.chcr.TAG != chcr.TAG && chcr.MOD == CHAIN_MODE) DevCon.Warning(L"32bit CHCR Tag on %s changed to %x from %x QWC = %x Channel Not Active", ChcrName(mem), chcr.TAG, reg.chcr.TAG, reg.qwc);

	reg.chcr.set(value);

	//Final Fantasy XII sets the DMA Mode to 3 which doesn't exist. On some channels (like SPR) this will break logic completely. so lets assume they mean chain.
	if (reg.chcr.MOD == 0x3)
	{
		static bool warned; //Check if the warning has already been output to console, to prevent constant spam.
		if (!warned)
		{
			DevCon.Warning("%s CHCR.MOD set to 3, assuming 1 (chain)", ChcrName(mem));
			warned = true;
		}
		reg.chcr.MOD = 0x1;
	}

	// As tested on hardware, if NORMAL mode is started with 0 QWC it will actually transfer 1 QWC then underflows and transfer another 0xFFFF QWC's
	// The easiest way to handle this is to just say 0x10000 QWC
	if (reg.chcr.STR && !reg.chcr.MOD && reg.qwc == 0)
		reg.qwc = 0x10000;

	if (reg.chcr.STR && dmacRegs.ctrl.DMAE && !psHu8(DMAC_ENABLER+2))
	{
#if defined(PCSX2_DEVBUILD) && defined(ENABLE_PINE_DEBUGGER)
		PineTrace::Probe(TraceLogging.EE.DMAC, "start channel=%d", ChannelNumber(mem));
#endif
		func();
	}
	else if (reg.chcr.STR)
	{
#if defined(PCSX2_DEVBUILD) && defined(ENABLE_PINE_DEBUGGER)
		PineTrace::Probe(TraceLogging.EE.DMAC, "queue channel=%d", ChannelNumber(mem));
#endif
		//DevCon.Warning(L"32bit %s DMA Start while DMAC Disabled\n", ChcrName(mem));
		QueuedDMA._u16 |= (1 << ChannelNumber(mem)); //Queue the DMA up to be started then the DMA's are Enabled and or the Suspend is lifted
	} //else QueuedDMA._u16 &~= (1 << ChannelNumber(mem)); //
}

template< uint page >
__fi u32 dmacRead32( u32 mem )
{
	if ((page << 12) == (mem & (0xf << 12)) && (mem == GIF_STAT))
	{
		// P2Q and P3Q are the GIF unit's own record of a refused path 2 or 3 transfer. The
		// register never shows them: on an SCPH-30001 a path 2 or path 3 transfer that waits
		// leaves both clear (its data shows in FQC). P1Q does show for a waiting path 1.
		const u32 stat = gifRegs.stat._u32 & ~((1u << 6) | (1u << 7));

		if (GSPace::PacingOn())
		{
			u32 busy;
			if (GSPace::GifStatRead(stat, &busy))
				return busy;
		}

		if (CHECK_OPHFLAGHACK)
		{
			// Alternate idle reads with busy reads on paths 1, 2 and 3.
			if (++gif.ophReadPhase == 8)
				gif.ophReadPhase = 2;
			return (stat & ~(7u << 9)) | ((gif.ophReadPhase & 1) ? (gif.ophReadPhase << 9) : 0);
		}
		return stat;
	}

	return psHu32(mem);
}

// Where a VIF and its DMA channel stand. Whatever takes them on changes some of it.
static auto vifDmaState(const int idx)
{
	const vifStruct& vifX = GetVifX;
	return std::make_tuple(vifFifoWords(idx), vifX.irq, vifX.irqoffset.value, vifX.inprogress, vifX.done, vifX.waitforvu,
		vifXch.chcr._u32, vifXch.qwc, vifXch.tadr, vifXRegs.stat._u32);
}

// The same for the GIF.
static auto gifDmaState()
{
	return std::make_tuple(gif_fifo.fifoSize, gif.gifstate, gif.gspath3done, gifch.chcr._u32, gifch.qwc, gifch.madr, gifch.tadr,
		gifRegs.stat._u32);
}

// The same for a DMA channel of the scratchpad.
static auto sprDmaState(const DMACh& ch)
{
	return std::make_tuple(ch.chcr._u32, ch.qwc, ch.madr, ch.tadr, ch.sadr);
}

// Returns TRUE if the caller should do writeback of the register to eeHw; false if the
// register has no writeback, or if the writeback is handled internally.
template< uint page >
__fi bool dmacWrite32( u32 mem, mem32_t& value )
{
	// DMA Writes are invalid to everything except the STR on CHCR when it is busy
	// However this isn't completely confirmed and this might vary depending on if
	// using chain or normal modes, DMA's may be handled internally.
	// Metal Saga requires the QWC during IPU_FROM to be written but not MADR
	// similar happens with Mana Khemia.
	// In other cases such as Pilot Down Behind Enemy Lines, it seems to expect the DMA
	// to have finished before it writes the new information, otherwise the game breaks.
	if (CHECK_DMABUSYHACK && (mem & 0xf0) && mem >= 0x10008000 && mem <= 0x1000E000)
	{
		if ((psHu32(mem & ~0xff) & 0x100) && dmacRegs.ctrl.DMAE && !psHu8(DMAC_ENABLER + 2))
		{
			//DevCon.Warning("Gamefix: Write to DMA addr %x while STR is busy!", mem);
			// If a turn does not take the DMA on, it waits for an event or for the EE, and both come after this write. The
			// write is dropped, and the DMA goes on by the event that the turn, or the end of the wait, schedules.
			while (psHu32(mem & ~0xff) & 0x100)
			{
				switch ((mem >> 8) & 0xFF)
				{
					case 0x80: // VIF0
					{
						const auto before = vifDmaState(0);
						vif0Interrupt();
						if (vifDmaState(0) == before)
							return false;
						cpuRegs.interrupt &= ~(1 << DMAC_VIF0);
						break;
					}
					case 0x90: // VIF1
					{
						const auto before = vifDmaState(1);
						if (vif1Regs.stat.VEW)
						{
							// The VU1 thread is waited for, and VU1 is busy for the EE until this event, which comes now.
							vu1Finish(THREAD_VU1);
							if (cpuRegs.interrupt & (1 << VU_MTVU_BUSY))
							{
								cpuClearInt(VU_MTVU_BUSY);
								MTVUInterrupt();
							}
							vif1VUFinish();
						}
						else
							vif1Interrupt();
						// A DMA that is over and only has its end held back for the GS ends now.
						if (vifDmaState(1) == before && !(GSPace::PacingOn() && GSPace::OnHeldChannelWrite(DMAC_VIF1, true)))
							return false;
						cpuRegs.interrupt &= ~((1 << DMAC_VIF1) | (1 << DMAC_MFIFO_VIF));
						break;
					}
					case 0xA0: // GIF
					{
						const auto before = gifDmaState();
						gifInterrupt();
						if (gifDmaState() == before && !(GSPace::PacingOn() && GSPace::OnHeldChannelWrite(DMAC_GIF, true)))
							return false;
						cpuRegs.interrupt &= ~(1 << DMAC_GIF);
						break;
					}
					case 0xB0: // IPUFROM
						[[fallthrough]];
					case 0xB4: // IPUTO
						if ((mem & 0xff) == 0x20)
							goto allow_write; // I'm so sorry
						else
							return false;
						break;
					case 0xD0: // SPRFROM
					{
						const auto before = sprDmaState(spr0ch);
						SPRFROMinterrupt();
						if (sprDmaState(spr0ch) == before)
							return false;
						cpuRegs.interrupt &= ~(1 << DMAC_FROM_SPR);
						break;
					}
					case 0xD4: // SPRTO
					{
						const auto before = sprDmaState(spr1ch);
						SPRTOinterrupt();
						if (sprDmaState(spr1ch) == before)
							return false;
						cpuRegs.interrupt &= ~(1 << DMAC_TO_SPR);
						break;
					}
					default:
						return false;
				}
			}
		}
		allow_write:;
	}

	switch(mem) {

		case (D0_QWC): // dma0 - vif0
		case (D1_QWC): // dma1 - vif1
		case (D2_QWC): // dma2 - gif
		case (D3_QWC): // dma3 - fromIPU
		case (D4_QWC): // dma4 - toIPU
		case (D5_QWC): // dma5 - sif0
		case (D6_QWC): // dma6 - sif1
		case (D7_QWC): // dma7 - sif2
		case (D8_QWC): // dma8 - fromSPR
		case (D9_QWC): // dma9 - toSPR
		{
			psHu32(mem) = (u16)value;
			return false;
		}

		case (D0_CHCR): // dma0 - vif0
		{
			DMA_LOG("VIF0dma EXECUTE, value=0x%x", value);
			DmaExec(dmaVIF0, mem, value);
			return false;
		}

		case (D1_CHCR): // dma1 - vif1 - chcr
		{
			DMA_LOG("VIF1dma EXECUTE, value=0x%x", value);
			DmaExec(dmaVIF1, mem, value);
			return false;
		}

		case (D2_CHCR): // dma2 - gif
		{
			DMA_LOG("GIFdma EXECUTE, value=0x%x", value);
			DmaExec(dmaGIF, mem, value);
			return false;
		}

		case (D3_CHCR): // dma3 - fromIPU
		{
			DMA_LOG("IPU0dma EXECUTE, value=0x%x\n", value);
			DmaExec(dmaIPU0, mem, value);
			return false;
		}

		case (D4_CHCR): // dma4 - toIPU
		{
			DMA_LOG("IPU1dma EXECUTE, value=0x%x\n", value);
			DmaExec(dmaIPU1, mem, value);
			return false;
		}

		case (D5_CHCR): // dma5 - sif0
		{
			DMA_LOG("SIF0dma EXECUTE, value=0x%x", value);
			DmaExec(dmaSIF0, mem, value);
			return false;
		}

		case (D6_CHCR): // dma6 - sif1
		{
			DMA_LOG("SIF1dma EXECUTE, value=0x%x", value);
			DmaExec(dmaSIF1, mem, value);
			return false;
		}

		case (D7_CHCR): // dma7 - sif2
		{
			DMA_LOG("SIF2dma EXECUTE, value=0x%x", value);
			DmaExec(dmaSIF2, mem, value);
			return false;
		}

		case (D8_CHCR): // dma8 - fromSPR
		{
			DMA_LOG("SPR0dma EXECUTE (fromSPR), value=0x%x", value);
			DmaExec(dmaSPR0, mem, value);
			return false;
		}

		case (D9_CHCR): // dma9 - toSPR
		{
			DMA_LOG("SPR1dma EXECUTE (toSPR), value=0x%x", value);
			DmaExec(dmaSPR1, mem, value);
			return false;
		}

		case (fromSPR_MADR):
		case (toSPR_MADR):
		{
			// SPR bit is fixed at 0 for this channel
			psHu32(mem) = value & 0x7FFFFFFF;
			return false;
		}

		case (fromSPR_SADR):
		case (toSPR_SADR):
		{
			// Address must be QW aligned and fit in the 16K range of SPR
			psHu32(mem) = value & 0x3FF0;
			return false;
		}

		case (DMAC_CTRL):
		{
			u32 oldvalue = psHu32(mem);

			HW_LOG("DMAC_CTRL Write 32bit %x", value);

			psHu32(mem) = value;
			//Check for DMAS that were started while the DMAC was disabled
			if (((oldvalue & 0x1) == 0) && ((value & 0x1) == 1))
			{
				if (!QueuedDMA.empty()) StartQueuedDMA();
			}
#ifdef PCSX2_DEVBUILD
			if ((oldvalue & 0x30) != (value & 0x30))
			{
				std::string new_source;

				switch ((value & 0x30) >> 4)
				{
				case 1:
					new_source = "SIF0";
					break;
				case 2:
					new_source = "fromSPR";
					break;
				case 3:
					new_source = "fromIPU";
					break;
				default:
					new_source = "None";
					break;
				}
				//DevCon.Warning("32bit Stall Source Changed to %s", new_source.c_str());
			}
			if ((oldvalue & 0xC0) != (value & 0xC0))
			{
				std::string new_dest;

				switch ((value & 0xC0) >> 6)
				{
				case 1:
					new_dest = "VIF1";
					break;
				case 2:
					new_dest = "GIF";
					break;
				case 3:
					new_dest = "SIF1";
					break;
				default:
					new_dest = "None";
					break;
				}
				//DevCon.Warning("32bit Stall Destination Changed to %s", new_dest.c_str());
			}
#endif
			return false;
		}

		//Midway are a bunch of idiots, writing to E100 (reserved) instead of E010
		//Which causes a CPCOND0 to fail.
		case (DMAC_FAKESTAT):
		case (DMAC_STAT):
		{
			if (mem == DMAC_FAKESTAT)
			{
				HW_LOG("Midways own DMAC_STAT Write 32bit %x", value);
			}
			else HW_LOG("DMAC_STAT Write 32bit %x", value);

			// lower 16 bits: clear on 1
			// upper 16 bits: reverse on 1

			psHu16(0xe010) &= ~(value & 0xffff);
			psHu16(0xe012) ^= (u16)(value >> 16);

			cpuTestDMACInts();
			return false;
		}

		case (DMAC_ENABLEW):
		{
			HW_LOG("DMAC_ENABLEW Write 32bit %lx", value);
			oldvalue = psHu8(DMAC_ENABLEW + 2);
			psHu32(DMAC_ENABLEW) = value;
			psHu32(DMAC_ENABLER) = value;
			if (((oldvalue & 0x1) == 1) && (((value >> 16) & 0x1) == 0))
			{
				if (!QueuedDMA.empty()) StartQueuedDMA();
			}
			return false;
		}
		default:
			return true;
	}

	// fall-through: use the default writeback provided by caller.
	return true;
}

template u32 dmacRead32<0x03>( u32 mem );

template bool dmacWrite32<0x00>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x01>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x02>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x03>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x04>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x05>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x06>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x07>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x08>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x09>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x0a>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x0b>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x0c>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x0d>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x0e>( u32 mem, mem32_t& value );
template bool dmacWrite32<0x0f>( u32 mem, mem32_t& value );
