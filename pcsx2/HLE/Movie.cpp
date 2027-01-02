// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "HLE/Movie.h"
#include "HLE/MovieDecoder.h"

#include "Common.h"
#include "IPU/IPU.h"
#include "IPU/IPU_MultiISA.h"
#include "IPU/IPUdma.h"
#include "GS/GS.h"

#include "common/Threading.h"
#include "common/Timer.h"

#include <arm_neon.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

namespace
{
	struct Packet
	{
		size_t size = 0;
		size_t slices = 0;
		int type = 0;
		bool sequence = false;
		bool matrices = false;
		bool last = false;
	};

	// Require a complete frame picture and the start code following its last slice.
	Packet Inspect(std::span<const u8> data, int width, int height)
	{
		Packet packet;
		bool sequence_extension = false, frame = false;
		int row = 0;
		for (size_t i = 0; i + 4 <= data.size(); i++)
		{
			if (data[i] || data[i + 1] || data[i + 2] != 1)
				continue;
			const u8 code = data[i + 3];
			if (code > 0 && code <= 0xaf)
			{
				if (!frame || code < row || code > row + 1)
					return {};
				if (!row)
					packet.slices = i;
				row = code;
			}
			else if (row)
			{
				if (row != height / 16 || (code != 0 && code != 0xb3 && code != 0xb7 && code != 0xb8))
					return {};
				packet.size = i;
				packet.last = code == 0xb7;
				return packet;
			}
			else if (code == 0xb3)
			{
				if (i || data.size() < 12 || ((data[4] << 4) | (data[5] >> 4)) != width ||
					(((data[5] & 15) << 8) | data[6]) != height)
					return {};
				packet.sequence = true;
			}
			else if (code == 0)
			{
				if (packet.type || i + 8 > data.size() || (packet.sequence && !sequence_extension))
					return {};
				packet.type = (data[i + 5] >> 3) & 7;
				if (packet.type < 1 || packet.type > 3)
					return {};
			}
			else if (code == 0xb5)
			{
				if (i + 7 > data.size())
					return {};
				const int extension = data[i + 4] >> 4;
				if (extension == 1)
				{
					// 4:2:0, no high bits in the coded width or height.
					if (!packet.sequence || packet.type || sequence_extension || i + 10 > data.size() ||
						(data[i + 5] & 7) != 2 || (data[i + 6] & 0xe0))
						return {};
					sequence_extension = true;
				}
				else if (extension == 3)
					packet.matrices = true;
				else if (extension == 8)
				{
					if (!packet.type || frame || i + 9 > data.size() || (data[i + 6] & 3) != 3)
						return {};
					frame = true;
				}
			}
			else if (code != 0xb8 && code != 0xb2)
				return {};
			i += 3;
		}
		// A valid header followed by a partial picture can still tell us which
		// prediction references are invalidated by a guest refill.
		return packet;
	}

	// libmpeg stores columns of 16x16 blocks. Each block contains Y, Cb and Cr in separate planes.
	void Pack(const MovieDecoder::Picture& p, int width, int height, std::vector<u8>& pixels)
	{
		pixels.resize(static_cast<size_t>(width) * height * 3 / 2);
		u8* out = pixels.data();
		for (int x = 0; x < width; x += 16)
		{
			for (int y = 0; y < height; y += 16, out += 384)
			{
				p.CopyBlock(x, y, out);
			}
		}
	}
} // namespace

void MovieDecoder::Picture::CopyBlock(int x, int y, u8* out) const
{
	for (int line = 0; line < 16; line++)
		std::memcpy(out + line * 16, luma + static_cast<size_t>(y + line) * stride + x, 16);
	for (int line = 0; line < 8; line++)
	{
		const uint8x8x2_t uv = vld2_u8(chroma + static_cast<size_t>(y / 2 + line) * stride + x);
		vst1_u8(out + 256 + line * 8, uv.val[0]);
		vst1_u8(out + 320 + line * 8, uv.val[1]);
	}
}

bool MovieDecoder::MissingReference(int picture_type) const
{
	return (picture_type == 2 && m_references == 0) || (picture_type == 3 && m_references < 2);
}

bool MovieDecoder::Skip(int picture_type)
{
	if (NeedsLookahead() || !m_pending.empty() || m_drained || m_next_id == 1)
		return false;
	if (picture_type != 3)
		m_references = 0;
	return true;
}

size_t MovieDecoder::Decode(std::span<const u8> input, int width, int height, std::span<u8> output)
{
	if (width <= 0 || width > 1920 || height <= 0 || height > 1088 || (width | height) & 15 ||
		output.size() != static_cast<size_t>(width) * height * 3 / 2)
		return 0;

	const Packet current = Inspect(input, width, height);
	if (!current.size || (m_drained && m_pending.empty()) || MissingReference(current.type) ||
		(m_next_id == 1 && (!current.sequence || current.type != 1)))
		return 0;

	// MPP returns pictures in display order. It may need the next reference before
	// returning this one. A speculative packet is usable only if the guest sees the same bytes.
	size_t pos = 0;
	for (const Pending& p : m_pending)
	{
		if (input.size() - pos < p.data.size() || std::memcmp(input.data() + pos, p.data.data(), p.data.size()))
			return 0;
		pos += p.data.size();
	}
	if (!m_pending.empty() && m_pending.front().data.size() != current.size)
		return 0;

	Common::Timer timer;
	auto collect = [&]() {
		Picture picture = {};
		const Result result = Get(&picture);
		if (result == Result::Again)
		{
			Threading::SleepUntil(GetCPUTicks() + GetTickFrequency() / 10000);
			return true;
		}
		if (result != Result::Ok)
			return false;
		const auto it = std::find_if(m_pending.begin(), m_pending.end(),
			[&](const Pending& p) { return p.id == picture.id; });
		const bool valid = it != m_pending.end() && it->pixels.empty() && picture.luma && picture.chroma &&
		                   picture.stride >= width && picture.height == height;
		if (valid)
			Pack(picture, width, height, it->pixels);
		return Release(&picture) && valid;
	};

	// Limit both the amount of input submitted ahead and the time spent waiting on a stalled device.
	while (m_pending.empty() || m_pending.front().pixels.empty())
	{
		if (timer.GetTimeMilliseconds() >= 16.0)
			return 0;
		const bool need_reference = NeedsLookahead() && current.type != 3 && (m_pending.size() <= 1 || m_pending.back().type == 3);
		if (!m_drained && (m_pending.empty() || need_reference))
		{
			if (m_pending.size() >= 8)
				return 0;
			const Packet packet = pos ? Inspect(input.subspan(pos), width, height) : current;
			if (!packet.size || (packet.type == 3 && m_references < 2))
				return 0;
			const auto bytes = input.subspan(pos, packet.size);
			const Result result = Send(bytes.data(), bytes.size(), m_next_id);
			if (result == Result::Ok)
			{
				m_pending.push_back({m_next_id++, packet.type, {bytes.begin(), bytes.end()}, {}});
				if (packet.type != 3)
					m_references = std::min(m_references + 1, 2);
				pos += packet.size;
				if (packet.last)
				{
					if (!SendEnd())
						return 0;
					m_drained = true;
				}
				continue;
			}
			if (result != Result::Again)
				return 0;
		}
		if (!collect())
			return 0;
	}
	const auto& pixels = m_pending.front().pixels;
	if (pixels.size() != output.size())
		return 0;
	std::memcpy(output.data(), pixels.data(), pixels.size());
	m_pending.pop_front();
	return current.size;
}

#if defined(__linux__) && !defined(__ANDROID__)
namespace MovieHLE
{
	namespace
	{
		// The library parses headers before entering the picture routine. Preserve only a
		// bounded prefix, including the two quadwords already in the IPU's bit buffer.
		std::vector<u8> s_history;
		std::vector<u8> s_input;
		std::unique_ptr<MovieDecoder> s_decoder;
		u32 s_skip = 0;
		u32 s_owner = 0;

		bool InRam(u32 addr, size_t size)
		{
			return addr >= 0x1000 && !(addr & 3) && addr < Ps2MemSize::MainRam && size <= Ps2MemSize::MainRam - addr;
		}

		u32 Read(u32 addr)
		{
			u32 value;
			std::memcpy(&value, eeMem->Main + addr, sizeof(value));
			return value;
		}

		u32 Physical(u32 addr)
		{
			// Only accept ordinary main RAM and its uncached aliases.
			return addr < 0x40000000 ? addr & 0x1fffffff : 0;
		}

		constexpr u32 Masked(u32 w)
		{
			const u32 op = w >> 26, rs = (w >> 21) & 31;
			if (op == 2 || op == 3)
				return w & 0xfc000000;
			if (op == 15)
				return w & 0xffff0000;
			switch (op)
			{
				case 9:
				case 13:
				case 35:
				case 43:
				case 55:
				case 63:
				case 30:
				case 31:
				case 49:
				case 57:
				case 36:
				case 40:
				case 37:
				case 41:
				case 32:
				case 33:
				case 39:
					return (rs != 29 && rs != 0) ? (w & 0xffff0000) : w;
				default:
					return w;
			}
		}
		enum class Version
		{
			Unknown,
			V22,
			V30,
		};

		Version Identify(u32 pc)
		{
			constexpr u32 bytes = 24 * 4;
			if (pc < 0x100000 || !InRam(pc, bytes) || (pc & 0xfff) > 4096 - bytes)
				return Version::Unknown;
			const u32 first = Masked(Read(pc));
			if (first != 0x3c020000 && first != 0x27bdff80)
				return Version::Unknown;
			u32 hash = 0x811c9dc5;
			for (u32 i = 0; i < bytes; i += 4)
			{
				const u32 w = Masked(Read(pc + i));
				for (int b = 0; b < 32; b += 8)
					hash = (hash ^ ((w >> b) & 0xff)) * 0x01000193;
			}
			if (first == 0x3c020000 && hash == 0x9b7148cc)
				return Version::V22;
			if (first == 0x27bdff80 && hash == 0xabec539b)
				return Version::V30;
			return Version::Unknown;
		}

		size_t Position()
		{
			const size_t available = s_history.size() + g_BP.BP / 8;
			return available >= g_BP.FP * 16 ? std::min(s_history.size(), available - g_BP.FP * 16) : 0;
		}

		// Exclude any preceding picture decoded by the guest, even after a seek.
		size_t HeaderStart(size_t pos)
		{
			size_t start = pos;
			bool slice = true;
			for (size_t i = 0; i + 4 <= pos; i++)
			{
				if (s_history[i] || s_history[i + 1] || s_history[i + 2] != 1)
					continue;
				const u8 code = s_history[i + 3];
				const bool next_slice = code && code <= 0xaf;
				if ((slice && !next_slice) || code == 0xb3)
					start = i;
				slice = next_slice;
				i += 3;
			}
			return start;
		}

		// Do not follow a tag or take a refill callback. Leave a full FIFO in the
		// current transfer so its completion interrupt stays with the DMA engine.
		bool CanRead()
		{
			return !ipuRegs.ctrl.BUSY && !ipuRegs.ctrl.OFC && !ipu0ch.chcr.STR && !IPUCoreStatus.WaitingOnIPUTo &&
			       !IPUCoreStatus.WaitingOnIPUFrom && ipu1ch.chcr.STR && ipu1ch.chcr.MOD <= 1 && IPU1Status.InProgress &&
			       dmacRegs.ctrl.DMAE && !(psHu8(DMAC_ENABLER + 2) & 1) && !(cpuRegs.interrupt & (1u << DMAC_TO_IPU)) &&
			       ipu1ch.qwc > 8 && ipu1ch.qwc <= 65536 && !(ipu1ch.madr & 15) && InRam(ipu1ch.madr, ipu1ch.qwc * 16) &&
			       g_BP.FP <= 2 && g_BP.IFC <= 8 && g_BP.BP < 128 && !(g_BP.BP & 7);
		}

		// The next header is still in this DMA. Skip only complete quadwords,
		// then use the ordinary transfer and bit-buffer paths for the final bytes.
		void Advance(size_t offset)
		{
			const u32 skip = static_cast<u32>(offset / 16);
			ipu1ch.madr += skip * 16;
			ipu1ch.qwc -= skip;
			hwDmacSrcTadrInc(ipu1ch);
			s_history.clear();
			s_skip = 0;
			g_BP.FP = 0;
			g_BP.IFC = 0;
			g_BP.BP = 0;
			ipu_fifo.in.readpos = ipu_fifo.in.writepos;
			IPUCoreStatus.DataRequested = true;
			IPU1dma();
			g_BP.BP = static_cast<u32>(offset & 15) * 8;
			g_BP.FillBuffer(32);
		}

		// libmpeg 3.0 keeps the coded picture parameters and its two reference descriptors
		// in the same object. Use the guest references even when entering after a load.
		bool SoftwarePicture(u32 base, const Packet& packet, u32 columns, u32 rows, std::span<u8> dest)
		{
			if (Read(base + 0x13c) != columns || Read(base + 0x140) != rows ||
				!Read(base + 0x858) || Read(base + 0x190))
				return false;
			SliceFrame frame{};
			frame.columns = columns;
			frame.rows = rows;
			frame.type = packet.type;
			frame.frame_only = Read(base + 0x18c) != 0;
			for (u32 i = 0; i < 4; i++)
				frame.f_code[i] = Read(base + 0x174 + i * 4);
			for (int d = 0; d < packet.type - 1; d++)
			{
				const u32 ref = Physical(Read(base + 0x1c8 + d * 4));
				if (!InRam(ref, 20) || Read(ref + 12) != columns || Read(ref + 16) != rows)
					return false;
				const u32 addr = Physical(Read(ref));
				if (!InRam(addr, dest.size()) || (addr & 15))
					return false;
				const u8* pixels = eeMem->Main + addr;
				if (pixels < dest.data() + dest.size() && dest.data() < pixels + dest.size())
					return false;
				(d ? frame.backward : frame.forward) = {pixels, dest.size()};
			}
			return DecodeSlices(frame, {s_input.data() + packet.slices, packet.size - packet.slices + 4}, dest);
		}

		bool TryPicture(u32 pc, bool& keep_sequence)
		{
			if (!CanRead() || s_history.empty() || !InRam(cpuRegs.GPR.n.ra.UL[0], 4))
				return false;
			const Version version = Identify(pc);
			if (version == Version::Unknown)
				return false;
			const bool v22 = version == Version::V22;
			const auto& regs = cpuRegs.GPR.n;
			const u32 ref = Physical(v22 ? regs.s0.UL[0] : regs.s1.UL[0]);
			const u32 base = v22 ? Physical((Read(pc) << 16) + static_cast<s16>(Read(pc + 12))) : Physical(regs.a0.UL[0]);
			if (!InRam(ref, 20) || !InRam(base, v22 ? 4 : 0x87c) || (v22 && base < 0x1104))
				return false;
			if (!v22 && (Physical(Read(base + 0x1d0)) != ref || Read(base + 0x184) != 3 || Read(base + 0x878)))
				return false;

			const u32 dest = Physical(Read(ref));
			const u32 columns = Read(ref + 12), rows = Read(ref + 16);
			if (!columns || columns > 120 || !rows || rows > 68 || (dest & 15))
				return false;
			const u32 size = columns * rows * 384;
			const u32 stale = v22 ? base - 0x104 : base + 0x828;
			const auto overlaps = [&](u32 addr, u32 n) { return addr < dest + size && dest < addr + n; };
			if (!InRam(dest, size) || overlaps(ref, 20) || overlaps(stale, 4) || overlaps(pc, 96) ||
				overlaps(ipu1ch.madr, ipu1ch.qwc * 16) || (!v22 && overlaps(base, 0x87c)))
				return false;

			const bool software = !MovieDecoder::Available() && !v22;
			const size_t pos = Position();
			const size_t start = HeaderStart(pos);
			if (start == pos || (!software && !s_decoder && s_history[start + 3] != 0xb3))
				return false;
			s_input.assign(s_history.begin() + start, s_history.end());
			for (u32 i = 0; i < g_BP.IFC; i++)
			{
				const u8* q = reinterpret_cast<const u8*>(&ipu_fifo.in.data[(ipu_fifo.in.readpos + i * 4) & 31]);
				s_input.insert(s_input.end(), q, q + 16);
			}
			const size_t dma = s_input.size();
			const u8* data = eeMem->Main + ipu1ch.madr;
			s_input.insert(s_input.end(), data, data + (ipu1ch.qwc - 8) * 16);
			const int width = columns * 16, height = rows * 16;
			const Packet packet = Inspect(s_input, width, height);
			if (packet.slices != pos - start || (!v22 && Read(base + 0x160) != static_cast<u32>(packet.type)))
				return false;

			if (s_owner != base)
				s_decoder.reset();
			if (packet.size < dma || (s_decoder && s_decoder->MissingReference(packet.type)))
			{
				if (s_decoder && !packet.sequence && !packet.matrices && !packet.last)
					keep_sequence = s_decoder->Skip(packet.type);
				return false;
			}
			const std::span<u8> output(eeMem->Main + dest, size);
			if (software)
			{
				if (!SoftwarePicture(base, packet, columns, rows, output))
					return false;
			}
			else
			{
				if (!s_decoder)
				{
					if (!packet.sequence || packet.type != 1)
						return false;
					s_decoder = MovieDecoder::Open(width, height);
					if (!s_decoder)
						return false;
					s_owner = base;
				}
				if (!s_decoder->Decode(s_input, width, height, output))
					return false;
				if (packet.last)
					s_decoder.reset();
			}

			Advance(packet.size - dma);
			const u8* next = s_input.data() + packet.size;
			ipuRegs.top = 0x100 | next[3];
			ipuRegs.ctrl.PCT = packet.type;
			ipuRegs.ctrl.ECD = 0;
			ipuRegs.ctrl.SCD = 1;
			memWrite32(stale, 1);
			GSNoteVideoDecode();
			if (!FMVstarted)
				EnableFMV = FMVstarted = true;
			eecount_on_last_vdec = cpuRegs.cycle;
			cpuRegs.GPR.n.v0.UD[0] = 1;
			cpuRegs.pc = regs.ra.UL[0];
			return true;
		}
	} // namespace

	bool IsPictureDecoder(u32 pc)
	{
		if (!eeMem)
			return false;
		const Version version = Identify(pc);
		return version == Version::V30 || (version == Version::V22 && MovieDecoder::Available());
	}

	u32 DecodePicture(u32 pc)
	{
		bool keep_sequence = false;
		if (TryPicture(pc, keep_sequence))
			return 1;
		if (!keep_sequence)
			s_decoder.reset();
		return 0;
	}

	void NoteInput(const void* qword)
	{
		// Colour conversion and packing share the FIFO. Their pixel bytes can look
		// like start codes and must never enter the elementary stream.
		if (ipu_cmd.CMD == SCE_IPU_CSC || ipu_cmd.CMD == SCE_IPU_PACK)
			return;
		if (s_history.size() >= 16384)
			s_history.erase(s_history.begin(), s_history.begin() + 8192);
		const u8* q = static_cast<const u8*>(qword);
		s_history.insert(s_history.end(), q + s_skip, q + 16);
		s_skip = 0;
	}

	void NoteClear(u32 bit_offset)
	{
		s_history.resize(Position());
		s_skip = (bit_offset & 127) / 8;
	}

	void Reset()
	{
		s_decoder.reset();
		s_history.clear();
		s_skip = 0;
		s_owner = 0;
	}
} // namespace MovieHLE
#endif
