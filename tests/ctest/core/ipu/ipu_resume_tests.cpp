// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Check that IPU commands resume with the same output after input and output stalls and save state loads.
// The streams are synthetic MPEG-2 macroblocks and pixel data built here.

#include "IPU/IPU_MultiISA.h"
#include "IPU/IPUdma.h"
#include "Dmac.h"
#include "SaveState.h"
#include "GS/MultiISA.h"

#if defined(ARCH_ARM64) && defined(__linux__) && !defined(__ANDROID__)
#include "Counters.h"
#include "R3000A.h"
#include "common/ScopedGuard.h"
#endif

#include "gtest/gtest.h"

#include <cstring>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <vector>

namespace
{
	// An MPEG-2 bitstream, most significant bit first, as the IPU reads it from memory.
	class BitWriter
	{
	public:
		void PutBit(u32 bit)
		{
			if ((m_bits & 7) == 0)
				m_bytes.push_back(0);
			if (bit)
				m_bytes.back() |= static_cast<u8>(0x80 >> (m_bits & 7));
			m_bits++;
		}

		void Put(u32 value, int bits)
		{
			for (int b = bits - 1; b >= 0; b--)
				PutBit((value >> b) & 1);
		}

		void AlignWithZeros()
		{
			while (m_bits & 7)
				PutBit(0);
		}

		size_t Bits() const { return m_bits; }

		std::vector<u128> Qwords() const
		{
			std::vector<u8> bytes = m_bytes;
			while (bytes.size() % 16)
				bytes.push_back(0xFF);
			std::vector<u128> out(bytes.size() / 16);
			std::memcpy(out.data(), bytes.data(), bytes.size());
			return out;
		}

	private:
		std::vector<u8> m_bytes;
		size_t m_bits = 0;
	};

	// A coefficient whose code ends at a stream position: whether it was an escape, and its level.
	struct Coefficient
	{
		bool escape;
		int level;
	};

	struct Stream
	{
		std::vector<u128> in;
		std::map<size_t, Coefficient> coefficients; // keyed by the bit position just past the code
		std::set<size_t> mba_escapes; // bit positions just past a macroblock_escape
		int skip = 0;
	};

	struct Vlc
	{
		u32 code;
		int len;
		int run;
		int level;
	};

	// Table B-14 entries used by the streams (sign bit not included).
	constexpr Vlc kCodes[] = {
		{0b11, 2, 0, 1},
		{0b011, 3, 1, 1},
		{0b0100, 4, 0, 2},
		{0b0101, 4, 2, 1},
		{0b00101, 5, 0, 3},
		{0b00111, 5, 3, 1},
		{0b00110, 5, 4, 1},
	};

	// One 8x8 block: for an intra block a DC size-1 difference of +1 first, then AC coefficients and the end of
	// block code. `dc` is 0 for luminance, 1 for chrominance, -1 for a non-intra block.
	void WriteBlock(BitWriter& w, std::mt19937& rng, int dc, Stream& s)
	{
		const bool intra = dc >= 0;
		if (dc == 0)
			w.Put(0b001, 3); // dct_dc_size_luminance 1 ("00"), difference bit 1
		else if (dc == 1)
			w.Put(0b011, 3); // dct_dc_size_chrominance 1 ("01"), difference bit 1

		int i = intra ? 1 : 0;
		const int count = 3 + static_cast<int>(rng() % 12);
		for (int k = 0; k < count; k++)
		{
			if (rng() % 4 == 0)
			{
				const int run = static_cast<int>(rng() % 3);
				if (i + run > 63)
					break;
				int level = 1 + static_cast<int>(rng() % 2047);
				if (rng() & 1)
					level = -level;
				w.Put(0b000001, 6);
				w.Put(run, 6);
				s.coefficients[w.Bits()] = {true, level};
				w.Put(static_cast<u32>(level) & 0xFFF, 12);
				i += run + 1;
			}
			else
			{
				const Vlc& c = kCodes[rng() % std::size(kCodes)];
				if (i + c.run > 63)
					break;
				// The first coefficient of a non-intra block codes run 0 level 1 as "1".
				if (!intra && k == 0 && c.run == 0 && c.level == 1)
					w.Put(0b1, 1);
				else
					w.Put(c.code, c.len);
				s.coefficients[w.Bits()] = {false, c.level};
				w.PutBit(rng() & 1);
				i += c.run + 1;
			}
		}
		w.Put(0b10, 2); // end of block
	}

	void WriteSkip(BitWriter& w, std::mt19937& rng, int skip)
	{
		for (int b = 0; b < skip; b++)
			w.PutBit(rng() & 1);
	}

	// One BDEC macroblock: intra, or non-intra with all six blocks coded.
	Stream BdecStream(u32 seed, bool intra, int skip)
	{
		std::mt19937 rng(seed);
		Stream s;
		s.skip = skip;
		BitWriter w;
		WriteSkip(w, rng, skip);
		if (!intra)
			w.Put(0b001100, 6); // coded_block_pattern 0x3F
		for (int b = 0; b < 6; b++)
			WriteBlock(w, rng, intra ? (b < 4 ? 0 : 1) : -1, s);
		w.Put(0xFFFFFFFF, 32);
		w.Put(0xFFFFFFFF, 32);
		s.in = w.Qwords();
		return s;
	}

	// An IDEC slice of three intra macroblocks. With `mba_escape` the second macroblock's address increment
	// starts with a macroblock_escape. A sequence header start code ends the slice.
	Stream IdecStream(u32 seed, bool mba_escape, int skip)
	{
		std::mt19937 rng(seed);
		Stream s;
		s.skip = skip;
		BitWriter w;
		WriteSkip(w, rng, skip);
		for (int m = 0; m < 3; m++)
		{
			if (m > 0)
			{
				if (mba_escape && m == 1)
				{
					w.Put(0b00000001000, 11);
					s.mba_escapes.insert(w.Bits());
				}
				w.Put(0b1, 1); // macroblock_address_increment 1
			}
			w.Put(0b1, 1); // macroblock_type intra
			for (int b = 0; b < 6; b++)
				WriteBlock(w, rng, b < 4 ? 0 : 1, s);
		}
		w.AlignWithZeros();
		w.Put(0x000001, 24);
		w.Put(0xB3, 8);
		w.Put(0xFFFFFFFF, 32);
		w.Put(0xFFFFFFFF, 32);
		s.in = w.Qwords();
		return s;
	}

	// The IPU block of a save state, over a plain buffer.
	class IpuState final : public SaveStateBase
	{
	public:
		IpuState(VmStateBuffer& buf, bool saving)
			: SaveStateBase(buf)
			, m_saving(saving)
		{
		}

		bool Freeze() { return ipuFreeze(); }

		void FreezeMem(void* data, int size) override
		{
			if (!size)
				return;
			if (m_saving)
			{
				if (static_cast<u32>(m_idx + size) > m_memory.size())
					m_memory.resize(static_cast<u32>(m_idx + size));
				std::memcpy(&m_memory[m_idx], data, size);
			}
			else
			{
				ASSERT_LE(static_cast<u32>(m_idx + size), m_memory.size());
				std::memcpy(data, &m_memory[m_idx], size);
			}
			m_idx += size;
		}

		bool IsSaving() const override { return m_saving; }

	private:
		bool m_saving;
	};

	// The IPU block plus the hardware registers a full save state keeps elsewhere.
	struct Snapshot
	{
		SaveStateBase::VmStateBuffer ipu;
		u8 regs[sizeof(IPUregisters)];
		u8 ipu0[sizeof(DMACh)];
	};

	void Save(Snapshot& snap)
	{
		IpuState state(snap.ipu, true);
		ASSERT_TRUE(state.Freeze());
		std::memcpy(snap.regs, &ipuRegs, sizeof(snap.regs));
		std::memcpy(snap.ipu0, &ipu0ch, sizeof(snap.ipu0));
	}

	void Load(Snapshot& snap)
	{
		IpuState state(snap.ipu, false);
		ASSERT_TRUE(state.Freeze());
		std::memcpy(&ipuRegs, snap.regs, sizeof(snap.regs));
		std::memcpy(&ipu0ch, snap.ipu0, sizeof(snap.ipu0));
	}

	enum class Outcome
	{
		Done,
		Stalled,
		Hung,
	};

	struct Decode
	{
		const Stream* stream;
		size_t next = 0; // qwords handed to the input FIFO
		std::vector<u128> out;
	};

	void Feed(Decode& d, size_t limit)
	{
		while (d.next < limit && g_BP.IFC < 8)
		{
			ipu_fifo.in.write(d.stream->in[d.next]._u32, 1);
			d.next++;
		}
	}

	void Drain(Decode& d)
	{
		while (ipuRegs.ctrl.OFC)
		{
			u128 q;
			ipu_fifo.out.read(&q, 1);
			d.out.push_back(q);
		}
	}

	// Runs the command until it finishes, or until it waits for input past the first `limit` qwords.
	Outcome Run(Decode& d, size_t limit)
	{
		for (int calls = 0; calls < 100000; calls++)
		{
			Feed(d, limit);
			IPUCoreStatus.WaitingOnIPUTo = false;
			MULTI_ISA_SELECT(IPUWorker)();
			Drain(d);
			if (!ipuRegs.ctrl.BUSY)
				return Outcome::Done;
			if (IPUCoreStatus.WaitingOnIPUTo && d.next >= limit && g_BP.IFC == 0)
				return Outcome::Stalled;
		}
		return Outcome::Hung;
	}

	// Bits of the stream the decoder has consumed.
	size_t ConsumedBits(const Decode& d)
	{
		return (d.next - g_BP.IFC - g_BP.FP) * 128 + g_BP.BP;
	}

	void ResetIpu()
	{
		ipuReset();
		std::memset(&ipu0ch, 0, sizeof(DMACh));
		ipu0ch.chcr.STR = 1;
		ipu0ch.qwc = 0xFFFF;
	}

	void SetMatrices()
	{
		std::memset(decoder.iq, 16, sizeof(decoder.iq));
		std::memset(decoder.niq, 16, sizeof(decoder.niq));
	}

	// What IPUCMD_WRITE does for BDEC with MPEG-2 settings, quantiser scale code 4 and the stream's skip.
	void StartBdec(Decode& d, bool intra)
	{
		tIPU_CMD_BDEC bdec(0);
		bdec.cmd = SCE_IPU_BDEC;
		bdec.MBI = intra;
		bdec.DCR = 1;
		bdec.QSC = 4;
		bdec.FB = d.stream->skip;
		ipu_cmd.clear();
		ipu_cmd.current = bdec._u32;
		Feed(d, 1);
		g_BP.Advance(bdec.FB);

		decoder.coding_type = I_TYPE;
		decoder.mpeg1 = 0;
		decoder.q_scale_type = 0;
		decoder.intra_vlc_format = 0;
		decoder.scantype = 0;
		decoder.intra_dc_precision = 0;
		decoder.quantizer_scale = bdec.QSC << 1;
		decoder.macroblock_modes = intra ? MACROBLOCK_INTRA : MACROBLOCK_PATTERN;
		decoder.dcr = 1;
		std::memset(&decoder.mb8, 0, sizeof(decoder.mb8));
		std::memset(&decoder.mb16, 0, sizeof(decoder.mb16));
		SetMatrices();

		ipuRegs.SetTopBusy();
		ipuRegs.ctrl.BUSY = 1;
	}

	// What IPUCMD_WRITE does for IDEC: MPEG-2, frame DCT, RGB32 output, quantiser scale 8.
	void StartIdec(Decode& d)
	{
		tIPU_CMD_IDEC idec(0);
		idec.cmd = SCE_IPU_IDEC;
		idec.QSC = 8;
		idec.FB = d.stream->skip;
		ipu_cmd.clear();
		ipu_cmd.current = idec._u32;
		Feed(d, 1);
		g_BP.Advance(idec.FB);

		decoder.coding_type = I_TYPE;
		decoder.mpeg1 = 0;
		decoder.q_scale_type = 0;
		decoder.intra_vlc_format = 0;
		decoder.scantype = 0;
		decoder.intra_dc_precision = 0;
		decoder.quantizer_scale = idec.QSC;
		decoder.frame_pred_frame_dct = 1;
		decoder.sgn = 0;
		decoder.dte = 0;
		decoder.ofm = 0;
		decoder.dcr = 1;
		SetMatrices();

		ipuRegs.SetTopBusy();
		ipuRegs.ctrl.BUSY = 1;
	}

	enum class Command
	{
		BdecIntra,
		BdecNonIntra,
		Idec,
	};

	void Start(Decode& d, Command cmd)
	{
		if (cmd == Command::Idec)
			StartIdec(d);
		else
			StartBdec(d, cmd == Command::BdecIntra);
	}

	std::vector<u128> DecodeWhole(const Stream& s, Command cmd)
	{
		ResetIpu();
		Decode d{&s};
		Start(d, cmd);
		EXPECT_EQ(Run(d, s.in.size()), Outcome::Done);
		return d.out;
	}

	// Leaves the decoder as it is after other video played: an IDEC slice and a BDEC macroblock of different data.
	void DecodeOtherVideo()
	{
		const Stream idec = IdecStream(0xD15, false, 0);
		DecodeWhole(idec, Command::Idec);
		const Stream bdec = BdecStream(0xD16, false, 0);
		DecodeWhole(bdec, Command::BdecNonIntra);
	}

	bool SameOutput(const std::vector<u128>& a, const std::vector<u128>& b)
	{
		return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(u128)) == 0;
	}

	void CheckConversion(SCE_IPU command, bool rgb16, int skip, int occupied)
	{
		SCOPED_TRACE(skip);
		SCOPED_TRACE(occupied);
		const bool pack = command == SCE_IPU_PACK;
		const int input = pack ? 64 : 24;
		const int output = rgb16 ? 32 : (pack ? 8 : 64);
		tIPU_CMD_CSC cmd(0);
		cmd.cmd = command;
		cmd.OFM = rgb16;
		cmd.DTE = 1;
		cmd.MBC = 1;

		// Convert each block separately at bit offset zero for the reference.
		std::mt19937 rng(0xC5C);
		BitWriter writer;
		writer.Put(0, skip);
		std::vector<u128> want;
		for (int block = 0; block < 2; block++)
		{
			Stream single;
			single.in.resize(input);
			for (u128& q : single.in)
			{
				for (u8& byte : q._u8)
				{
					byte = static_cast<u8>(rng());
					writer.Put(byte, 8);
				}
			}
			ResetIpu();
			ipu_cmd.current = cmd._u32;
			ipuRegs.ctrl.BUSY = 1;
			Decode ref{&single};
			ASSERT_EQ(Run(ref, single.in.size()), Outcome::Done);
			ASSERT_EQ(ref.out.size(), output);
			want.insert(want.end(), ref.out.begin(), ref.out.end());
		}

		writer.Put(0xAABBCCDD, 32);
		Stream stream;
		stream.in = writer.Qwords();
		Decode d{&stream};
		ResetIpu();
		cmd.MBC = 2;
		ipu_cmd.current = cmd._u32;
		ipuRegs.ctrl.BUSY = 1;
		Feed(d, 3);
		g_BP.Advance(skip);
		ASSERT_EQ(Run(d, 3), Outcome::Stalled);
		Snapshot snap;
		Save(snap);
		ResetIpu();
		Load(snap);

		// Leave either five slots or none for the first write.
		u128 padding[8]{};
		ASSERT_EQ(ipu_fifo.out.write(padding[0]._u32, occupied), occupied);
		while (!IPUCoreStatus.WaitingOnIPUFrom && d.next < stream.in.size())
		{
			const size_t before = d.next;
			Feed(d, stream.in.size());
			ASSERT_GT(d.next, before);
			IPUCoreStatus.WaitingOnIPUTo = false;
			MULTI_ISA_SELECT(IPUWorker)();
		}
		ASSERT_TRUE(IPUCoreStatus.WaitingOnIPUFrom);
		ASSERT_TRUE(ipuRegs.ctrl.BUSY);
		ASSERT_EQ(ipu_cmd.index, 0);
		ASSERT_EQ(ipu_cmd.pos[1], 8 - occupied);
		ASSERT_EQ(ConsumedBits(d), input * 128 + skip);
		ASSERT_EQ(g_BP.FP, 1u);
		ASSERT_EQ(ipuRegs.ctrl.OFC, 8u);
		ipu_fifo.out.read(padding, occupied);
		Drain(d);
		Save(snap);

		// Once converted, draining the RGB block must not read its source again.
		if (!pack)
			std::memset(&decoder.mb8, 0, sizeof(decoder.mb8));
		else if (rgb16)
			std::memset(&decoder.rgb32, 0, sizeof(decoder.rgb32));
		Decode live = d;
		ASSERT_EQ(Run(live, stream.in.size()), Outcome::Done);
		EXPECT_TRUE(SameOutput(live.out, want));

		// Indexed PACK's scratch is outside the saved decoder.
		ResetIpu();
		std::memset(g_ipu_indx4, 0xFF, sizeof(g_ipu_indx4));
		Load(snap);
		ASSERT_EQ(Run(d, stream.in.size()), Outcome::Done);
		EXPECT_TRUE(SameOutput(d.out, want));
		EXPECT_EQ(ipu_cmd.index, 2);
		EXPECT_EQ(ConsumedBits(d), 2 * input * 128 + skip);
		EXPECT_EQ(g_BP.FP, 1u);
		EXPECT_EQ(g_BP.IFC, 0u);
		EXPECT_EQ(std::memcmp(g_BP.internal_qwc, &stream.in.back(), sizeof(u128)), 0);
	}

	TEST(IpuResume, CscKeepsConvertedPixelsAcrossOutputStalls)
	{
		for (bool rgb16 : {false, true})
		{
			SCOPED_TRACE(rgb16);
			CheckConversion(SCE_IPU_CSC, rgb16, 0, 8);
			CheckConversion(SCE_IPU_CSC, rgb16, 5, 3);
		}
	}

	TEST(IpuResume, PackKeepsDitheredPixelsAcrossOutputStalls)
	{
		CheckConversion(SCE_IPU_PACK, true, 0, 8);
		CheckConversion(SCE_IPU_PACK, true, 5, 3);
	}

	TEST(IpuResume, PackRestoresPendingPaletteIndices)
	{
		rgb16_t saved[16];
		std::memcpy(saved, g_ipu_vqclut, sizeof(saved));
		for (int i = 0; i < 16; i++)
			g_ipu_vqclut[i].r = g_ipu_vqclut[i].g = g_ipu_vqclut[i].b = 2 * i;
		CheckConversion(SCE_IPU_PACK, false, 0, 8);
		CheckConversion(SCE_IPU_PACK, false, 5, 3);
		std::memcpy(g_ipu_vqclut, saved, sizeof(saved));
	}

	struct Coverage
	{
		int stalls = 0;
		int pending_plain = 0;
		int pending_escape = 0;
		int after_mba_escape = 0;
	};

	// How a state is loaded before the resumed decode.
	enum class StateFrom
	{
		ThisBuild,
		// A build that kept only "a coefficient is pending" in pos[5], without its table entry.
		OlderBuild,
	};

	// Stops the decode at every point it can wait for input, saves, decodes other video, loads, resumes, and
	// compares with the uninterrupted decode.
	void CheckEveryStall(Command cmd, bool mba_escape, StateFrom from, Coverage& cov)
	{
		for (int skip = 0; skip < 64; skip++)
		{
			const Stream s = (cmd == Command::Idec) ? IdecStream(0x1DEC + skip, mba_escape, skip) :
			                                          BdecStream(0xBDEC + skip, cmd == Command::BdecIntra, skip);
			const std::vector<u128> want = DecodeWhole(s, cmd);

			for (size_t limit = 1; limit < s.in.size(); limit++)
			{
				ResetIpu();
				Decode d{&s};
				Start(d, cmd);
				if (Run(d, limit) != Outcome::Stalled)
					continue;

				const size_t at = ConsumedBits(d);
				const bool pending = ipu_cmd.pos[5] != 0;
				const auto coef = s.coefficients.find(at);
				const bool known = pending && coef != s.coefficients.end();
				if (pending)
					EXPECT_TRUE(known) << "skip " << skip << " limit " << limit << ": no coefficient code ends at bit " << at;
				const bool after_escape = cmd == Command::Idec && ipu_cmd.pos[1] == 3 && s.mba_escapes.count(at);

				// A state from an older build cannot say whether the pending code was an escape or what its level
				// was. Only a level 1 code is expected to come back exactly; the rest only have to finish or wait
				// for more input.
				if (from == StateFrom::OlderBuild && !known)
					continue;
				const bool exact = from == StateFrom::ThisBuild || (!coef->second.escape && coef->second.level == 1);

				cov.stalls++;
				if (known)
					(coef->second.escape ? cov.pending_escape : cov.pending_plain)++;
				if (after_escape)
					cov.after_mba_escape++;

				Snapshot snap;
				Save(snap);
				DecodeOtherVideo();
				Load(snap);
				if (from == StateFrom::OlderBuild)
					ipu_cmd.pos[5] = 1;

				const Outcome resumed = Run(d, s.in.size());
				if (!exact)
				{
					EXPECT_NE(resumed, Outcome::Hung) << "skip " << skip << " limit " << limit;
					continue;
				}
				ASSERT_EQ(resumed, Outcome::Done) << "skip " << skip << " limit " << limit << " pos[0..5] "
												  << ipu_cmd.pos[0] << " " << ipu_cmd.pos[1] << " " << ipu_cmd.pos[2] << " "
												  << ipu_cmd.pos[3] << " " << ipu_cmd.pos[4] << " " << ipu_cmd.pos[5];
				ASSERT_TRUE(SameOutput(d.out, want))
					<< "skip " << skip << " limit " << limit << ": resumed output differs (" << d.out.size() << " of "
					<< want.size() << " qwords), pending " << pending << (known && coef->second.escape ? " escape" : "")
					<< (after_escape ? ", after a macroblock_escape" : "");
			}
		}
	}

	void CheckVdec(u32 table, u32 picture, u32 code, int bits, u32 expected)
	{
		SCOPED_TRACE(expected);
		ResetIpu();
		BitWriter writer;
		writer.Put(code, bits);
		Stream stream;
		stream.in = writer.Qwords();
		Decode d{&stream};
		ipu_cmd.clear();
		ipu_cmd.current = (SCE_IPU_VDEC << 28) | (table << 26);
		ipuRegs.ctrl.PCT = picture;
		decoder.picture_structure = FRAME_PICTURE;
		ipuRegs.SetDataBusy();
		ipuRegs.ctrl.BUSY = 1;
		ASSERT_EQ(Run(d, 1), Outcome::Done);
		EXPECT_EQ(ipuRegs.cmd.DATA, expected);
		EXPECT_EQ(ConsumedBits(d), expected >> 16);
		EXPECT_EQ(!!ipuRegs.ctrl.ECD, expected == 0);
	}

	TEST(IpuVdec, MotionLengthIncludesSign)
	{
		CheckVdec(2, 0, 0b1, 1, 0x00010000);
		CheckVdec(2, 0, 0b010, 3, 0x00030001);
		CheckVdec(2, 0, 0b011, 3, 0x0003FFFF);
		CheckVdec(2, 0, 0b00000011001, 11, 0x000BFFF0);
	}

	TEST(IpuVdec, MacroblockTypeReturnsCodeLength)
	{
		CheckVdec(1, I_TYPE, 0b1, 1, 0x00010001);
		CheckVdec(1, I_TYPE, 0b01, 2, 0x00020011);
		CheckVdec(1, P_TYPE, 0b000001, 6, 0x00060011);
		CheckVdec(1, P_TYPE, 0b1, 1, 0x0001008A);
		CheckVdec(1, P_TYPE, 0, 6, 0);
		CheckVdec(1, B_TYPE, 0b10, 2, 0x0002008C);
		CheckVdec(1, D_TYPE, 0b1, 1, 0x00010001);
	}

	TEST(IpuResume, BdecIntraResumesAfterALoadAtEveryStall)
	{
		Coverage cov;
		CheckEveryStall(Command::BdecIntra, false, StateFrom::ThisBuild, cov);
		EXPECT_GT(cov.pending_plain, 0);
		EXPECT_GT(cov.pending_escape, 0);
	}

	TEST(IpuResume, BdecNonIntraResumesAfterALoadAtEveryStall)
	{
		Coverage cov;
		CheckEveryStall(Command::BdecNonIntra, false, StateFrom::ThisBuild, cov);
		EXPECT_GT(cov.pending_plain, 0);
		EXPECT_GT(cov.pending_escape, 0);
	}

	TEST(IpuResume, IdecResumesAfterALoadAtEveryStall)
	{
		Coverage cov;
		CheckEveryStall(Command::Idec, false, StateFrom::ThisBuild, cov);
		EXPECT_GT(cov.pending_plain, 0);
		EXPECT_GT(cov.pending_escape, 0);
	}

	// The address increment of a macroblock_escape decides whether the DC predictors reset, so a state saved
	// between the escape and the rest of the increment has to keep it.
	TEST(IpuResume, IdecResumesAfterALoadBetweenAMacroblockEscapeAndTheIncrement)
	{
		Coverage cov;
		CheckEveryStall(Command::Idec, true, StateFrom::ThisBuild, cov);
		EXPECT_GT(cov.after_mba_escape, 0);
	}

	// Before sending a macroblock the IPU waits as long as decoding it takes. A state saved during that wait sends
	// the macroblock on the first call after a load, without waiting again.
	TEST(IpuResume, AStateSavedInTheDecodeWaitSendsOnTheFirstCall)
	{
		for (const Command cmd : {Command::BdecIntra, Command::BdecNonIntra, Command::Idec})
		{
			const Stream s = (cmd == Command::Idec) ? IdecStream(7, false, 0) : BdecStream(7, cmd == Command::BdecIntra, 0);
			const std::vector<u128> want = DecodeWhole(s, cmd);

			ResetIpu();
			Decode d{&s};
			Start(d, cmd);
			int waits = 0;
			for (int calls = 0; calls < 1000 && ipuRegs.ctrl.BUSY; calls++)
			{
				Feed(d, s.in.size());
				const size_t before = d.out.size();
				MULTI_ISA_SELECT(IPUWorker)();
				Drain(d);
				const bool at_send = (cmd == Command::Idec) ? ipu_cmd.pos[1] == 2 : ipu_cmd.pos[0] == 3;
				if (!ipuRegs.ctrl.BUSY || !at_send || d.out.size() != before)
					continue;

				waits++;
				Snapshot snap;
				Save(snap);
				DecodeOtherVideo();
				Load(snap);

				Feed(d, s.in.size());
				MULTI_ISA_SELECT(IPUWorker)();
				Drain(d);
				EXPECT_GT(d.out.size(), before) << "wait " << waits << ": nothing sent on the first call after the load";
			}
			EXPECT_FALSE(ipuRegs.ctrl.BUSY);
			EXPECT_GT(waits, 0);
			EXPECT_TRUE(SameOutput(d.out, want));
		}
	}

	// A state saved by an older build with a coefficient pending carries no table entry. It loads and runs on;
	// a pending level 1 code comes back exactly.
	TEST(IpuResume, AnOlderStateWithACoefficientPendingResumes)
	{
		for (const Command cmd : {Command::BdecIntra, Command::BdecNonIntra, Command::Idec})
		{
			Coverage cov;
			CheckEveryStall(cmd, false, StateFrom::OlderBuild, cov);
			EXPECT_GT(cov.pending_plain, 0);
			EXPECT_GT(cov.pending_escape, 0);
		}
	}
} // namespace

#if defined(ARCH_ARM64) && defined(__linux__) && !defined(__ANDROID__)
TEST(IpuResume, MovieConversionWaitDoesNotPublishUntilDue)
{
	const auto saved_cpu = cpuRegs;
	const auto saved_iop_event = psxRegs.iopNextEventCycle;
	const auto saved_owed = EEsCycle;
	const bool saved_action = iopEventAction;
	const auto saved_counter = nextStartCounter;
	const auto saved_delta = nextDeltaCounter;
	const bool saved_active = eeEventTestIsActive;
	auto* original = eeMem;
	std::vector<u8> hardware(eeHw, eeHw + sizeof(eeHw));
	eeMem = new EEVM_MemoryAllocMess;
	const ScopedGuard restore = [&]() {
		delete eeMem;
		eeMem = original;
		cpuRegs = saved_cpu;
		psxRegs.iopNextEventCycle = saved_iop_event;
		EEsCycle = saved_owed;
		iopEventAction = saved_action;
		nextStartCounter = saved_counter;
		nextDeltaCounter = saved_delta;
		eeEventTestIsActive = saved_active;
		std::memcpy(eeHw, hardware.data(), hardware.size());
		ipuDmaReset();
	};
	constexpr u32 loop[] = {0x8c620000, 0x00021202, 0x30420001, 0, 0, 0x1440fffa, 0};
	constexpr u32 pc = 0x100000, src = 0x200000, dest = 0x300000;
	std::memcpy(eeMem->Main + pc, loop, sizeof(loop));
	for (int mode = 0; mode < 7; mode++)
	{
		SCOPED_TRACE(mode);
		std::memset(eeHw, 0, sizeof(eeHw));
		ResetIpu();
		cpuRegs.interrupt = 0;
		cpuRegs.dmastall = 0;
		cpuRegs.pc = pc;
		cpuRegs.GPR.n.v1.UL[0] = mode == 1 ? 0x1000a000 : 0x1000b000;
		eeEventTestIsActive = true;
		nextStartCounter = cpuRegs.cycle;
		nextDeltaCounter = mode == 2 ? 100 : 5000;
		psxRegs.iopNextEventCycle = psxRegs.cycle + (mode == 6 ? 40 : 384);
		EEsCycle = 0;
		iopEventAction = false;
		dmacRegs.ctrl.DMAE = 1;
		ipu1ch.chcr.STR = 1;
		IPU1Status.InProgress = true;
		ipu1ch.madr = src;
		ipu1ch.qwc = 96;
		ipu0ch.madr = mode == 3 ? src : dest;
		ipu0ch.qwc = 256;
		std::memset(eeMem->Main + dest, 0x35, 4096);
		std::memset(eeMem->Main + src, 128, 1536);
		tIPU_CMD_CSC command(0);
		command.cmd = SCE_IPU_CSC;
		command.MBC = 7;
		ipu_cmd.current = command._u32;
		ipuRegs.ctrl.BUSY = 1;
		// Arrive at three consecutive block boundaries, with the same loop period.
		for (int block = 1; block <= 3; block++)
		{
			ipu_cmd.index = block;
			IPUCoreStatus.WaitingOnIPUTo = false;
			cpuRegs.cycle += (mode == 5 && block == 3) ? 224 : 216;
			nextStartCounter = cpuRegs.cycle;
			MULTI_ISA_SELECT(IPUWorker)();
			if (block < 3)
				EXPECT_EQ(ipu_cmd.pos[2], 0);
		}
		EXPECT_EQ(eeMem->Main[dest], 0x35);
		EXPECT_EQ(ipu1ch.madr, src);
		EXPECT_EQ(ipu0ch.qwc, 256u);
		if (mode != 0 && mode != 4)
		{
			EXPECT_EQ(ipu_cmd.pos[2], 0);
			continue;
		}
		ASSERT_EQ(ipu_cmd.pos[2], 3);
		EXPECT_EQ(cpuRegs.eCycle[IPU_PROCESS], 3u * 216u);
		ASSERT_TRUE(cpuRegs.interrupt & (1u << IPU_PROCESS));
		Snapshot save;
		Save(save);
		ipu_cmd.pos[2] = 0;
		Load(save);
		ASSERT_EQ(ipu_cmd.pos[2], 3);
		if (mode == 4)
			gifch.chcr.STR = 1;
		cpuRegs.cycle += cpuRegs.eCycle[IPU_PROCESS];
		cpuClearInt(IPU_PROCESS);
		MULTI_ISA_SELECT(IPUWorker)();
		EXPECT_EQ(ipu_cmd.pos[2], 0);
		EXPECT_EQ(ipu0ch.qwc, mode == 4 ? 256u : 64u);
		EXPECT_EQ(ipu1ch.qwc, mode == 4 ? 96u : 24u);
		EXPECT_EQ(eeMem->Main[dest + 3072], 0x35);
		for (int i = 0; i < 3072; i++)
			ASSERT_EQ(eeMem->Main[dest + i], mode == 4 ? 0x35 : (i % 4 == 3 ? 128 : 130));
	}
}
#endif
