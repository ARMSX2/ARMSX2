// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "HLE/Movie.h"
#include "HLE/MovieDecoder.h"

#include "Common.h"
#include "IPU/IPU.h"
#include "IPU/IPUdma.h"
#include "IPU/IPU_MultiISA.h"
#include "GS/MultiISA.h"
#include "Config.h"

#include "common/Console.h"
#include "common/Threading.h"
#include "common/Timer.h"

#include <arm_neon.h>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace MovieHLE
{
	u32 g_handled = 0;

	// Eight pixels, with the arithmetic of yuv2rgb_reference().
	static __fi void EightPixels(uint8x8_t y, int16x8_t r, int16x8_t g, int16x8_t b, u8* out)
	{
		const int16x8_t lum = vreinterpretq_s16_u16(vshrq_n_u16(vmull_u8(vqsub_u8(y, vdup_n_u8(16)), vdup_n_u8(0x95)), 6));
		uint8x8x4_t v;
		v.val[0] = vqrshrun_n_s16(vaddq_s16(lum, r), 1);
		v.val[1] = vqrshrun_n_s16(vaddq_s16(lum, g), 1);
		v.val[2] = vqrshrun_n_s16(vaddq_s16(lum, b), 1);
		v.val[3] = vdup_n_u8(0x80);
		vst4_u8(out, v);
	}

	void MacroblockToRGB(const u8* luma, const u8* chroma, int stride, u8* out)
	{
		for (int y = 0; y < 16; y += 2, luma += 2 * stride, chroma += stride, out += 128)
		{
			const uint8x8x2_t uv = vld2_u8(chroma);
			const int16x8_t cb = vreinterpretq_s16_u16(vsubl_u8(uv.val[0], vdup_n_u8(128)));
			const int16x8_t cr = vreinterpretq_s16_u16(vsubl_u8(uv.val[1], vdup_n_u8(128)));
			const int16x8_t r = vshrq_n_s16(vmulq_n_s16(cr, 0xcc), 6);
			const int16x8_t g = vaddq_s16(vshrq_n_s16(vmulq_n_s16(cr, -0x68), 6), vshrq_n_s16(vmulq_n_s16(cb, -0x32), 6));
			const int16x8_t b = vaddq_s16(vshlq_n_s16(cb, 2), vshrq_n_s16(cb, 5)); // (0x102 * cb) >> 6
			const int16x8x2_t rr = vzipq_s16(r, r), gg = vzipq_s16(g, g), bb = vzipq_s16(b, b);
			for (int line = 0; line < 2; line++)
			{
				const uint8x16_t l = vld1q_u8(luma + line * stride);
				EightPixels(vget_low_u8(l), rr.val[0], gg.val[0], bb.val[0], out + line * 64);
				EightPixels(vget_high_u8(l), rr.val[1], gg.val[1], bb.val[1], out + line * 64 + 32);
			}
		}
	}

	namespace
	{
		enum Version
		{
			V22,
			V30,
		};
		enum Function
		{
			Decode,
			ToRGB,
			ToRaw8,
		};
		struct Signature
		{
			u32 first; // masked first instruction
			u32 hash; // FNV-1a over SIG_WORDS masked instructions
			Version version;
			Function function;
		};
		constexpr u32 SIG_WORDS = 24;
		constexpr Signature s_signatures[] = {
			{0x3c020000, 0x9b7148cc, V22, Decode}, // libmpeg 2200 _pictureData0
			{0x27bdff40, 0x24360c85, V22, ToRGB}, // _csc_storeRefImage
			{0x3c030000, 0x39f76cc2, V22, ToRaw8}, // _cpr8
			{0x27bdff80, 0xabec539b, V30, Decode}, // libmpeg 3000
			{0x27bdff30, 0xa4274cc9, V30, ToRGB},
			{0x27bdff50, 0x096f8f12, V30, ToRaw8},
		};

		// What the library keeps where, read out of its own instructions when the decode function is found.
		struct Library
		{
			Version version;
			u32 decode_pc;
			u32 nodata_pc; // asks the game for more bitstream
			u32 base; // 2.2: address of _widthMB, which the other variables are relative to
		};
		Library s_lib = {};

		std::vector<u8> s_bits; // the IPU's input since the last picture
		size_t s_au_start = 0;
		u32 s_drop = 0; // bytes of the next quadword that are before the stream's position (BCLR with a bit offset)

		struct Call
		{
			bool active;
			u32 sp, a0;
			size_t scan;
			int waits, asks;
		};
		Call s_call = {};

		struct Frame
		{
			u32 key; // EE address of the library's frame buffer
			s64 id; // 0 = not from the hardware
			bool held;
			MovieDecoder::Picture pic;
		};
		constexpr s64 LOST = -1;
		constexpr u32 MAX_FRAMES = 4;
		Frame s_frames[MAX_FRAMES] = {};
		u32 s_next_frame = 0;

		std::unique_ptr<MovieDecoder> s_decoder;
		bool s_drained = false;
		int s_references = 0; // pictures others may refer to that were sent since the decoder was started
		int s_missing = 0; // pictures in a row that never came
		int s_width = 0, s_height = 0; // of the stream s_decoder was opened for, or the one that was refused
		bool s_refused = false;
		s64 s_next_id = 1;
		std::vector<u8> s_headers; // sequence header and extensions, to start again after a drain
		std::vector<u8> s_planes; // cached copy of the decoder's output

		struct Stats
		{
			u32 pictures, shown, asks, late;
			double send_ms, wait_ms, copy_ms;
			u64 bytes;
		};
		Stats s_stats = {};

		constexpr u32 Masked(u32 w)
		{
			const u32 op = w >> 26, rs = (w >> 21) & 31;
			if (op == 2 || op == 3)
				return w & 0xfc000000;
			if (op == 15)
				return w & 0xffff0000;
			switch (op)
			{
				case 9: case 13: case 35: case 43: case 55: case 63: case 30: case 31: case 49: case 57:
				case 36: case 40: case 37: case 41: case 32: case 33: case 39:
					return (rs != 29 && rs != 0) ? (w & 0xffff0000) : w;
				default:
					return w;
			}
		}

		u32 JumpTarget(u32 pc) { return (memRead32(pc) & 0x03ffffff) << 2; }
		u32 Reg(u32 value) { return value & 0x1fffffff; }

		// Address made by `lui` at pc and the 16-bit offset of the load at pc2.
		u32 LuiAddress(u32 pc, u32 pc2)
		{
			return (memRead32(pc) << 16) + static_cast<s32>(static_cast<s16>(memRead32(pc2) & 0xffff));
		}

		u32 SysPtr()
		{
			return s_lib.version == V22 ? memRead32(memRead32(s_lib.base - 0x144) + 0x40) : cpuRegs.GPR.n.a0.UL[0];
		}

		void Return(u32 value)
		{
			cpuRegs.GPR.n.v0.UD[0] = value;
			cpuRegs.pc = cpuRegs.GPR.n.ra.UL[0];
			g_handled = 1;
		}

		// Where the IPU is in s_bits. After a save state was loaded or the setting was switched on, what is in the IPU's
		// bit buffer did not pass through NoteInput().
		size_t Position()
		{
			s64 pos = static_cast<s64>(s_bits.size()) - g_BP.FP * 16 + g_BP.BP / 8;
			if (pos < 0)
			{
				const u8* const q = reinterpret_cast<const u8*>(g_BP.internal_qwc);
				s_bits.assign(q, q + g_BP.FP * 16);
				s_au_start = 0;
				pos = g_BP.BP / 8;
			}
			return std::min(static_cast<size_t>(pos), s_bits.size());
		}

		// One quadword from the IPU's input, running its DMA channel now instead of at its next event.
		bool Pull()
		{
			for (int i = 0; i < 64 && g_BP.IFC == 0; i++)
			{
				if (!ipu1ch.chcr.STR || !dmacRegs.ctrl.DMAE || (psHu8(DMAC_ENABLER + 2) & 1))
					return false;
				IPUCoreStatus.DataRequested = true;
				IPUCoreStatus.WaitingOnIPUTo = false;
				cpuRegs.interrupt &= ~(1 << DMAC_TO_IPU);
				CPU_SET_DMASTALL(DMAC_TO_IPU, false);
				ipu1Interrupt();
			}
			if (g_BP.IFC == 0)
				return false;
			alignas(16) u8 qword[16];
			return ipu_fifo.in.read(qword) != 0; // NoteInput() records it
		}

		size_t FindStart(size_t from, size_t to, int code)
		{
			const u8* d = s_bits.data();
			for (size_t i = from; i + 4 <= to; i++)
			{
				if (d[i + 2] > 1) // none of the next three positions can start a code
				{
					i += 2;
					continue;
				}
				if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1 && (code < 0 ? (d[i + 3] == 0 || d[i + 3] >= 0xb0) : d[i + 3] == code))
					return i;
			}
			return to;
		}

		// Where the headers of the picture whose slices begin at `to` start. Pictures the library decoded by itself may
		// still be in front of them.
		size_t FindHeaders(size_t from, size_t to)
		{
			const u8* const d = s_bits.data();
			size_t start = to;
			bool in_slices = true;
			for (size_t i = from; i + 4 <= to; i++)
			{
				if (d[i] != 0 || d[i + 1] != 0 || d[i + 2] != 1)
					continue;
				const bool slice = d[i + 3] != 0 && d[i + 3] < 0xb0;
				if (!slice && in_slices)
					start = i;
				in_slices = slice;
				i += 3;
			}
			return start;
		}

		void DropPictures()
		{
			for (Frame& f : s_frames)
			{
				if (f.held)
					s_decoder->Release(&f.pic);
				f = {};
			}
		}

		void Collect()
		{
			MovieDecoder::Picture pic;
			while (s_decoder->Get(&pic))
			{
				Frame* const f = std::find_if(std::begin(s_frames), std::end(s_frames), [&](const Frame& x) { return x.id == pic.id && !x.held; });
				if (f == std::end(s_frames))
				{
					s_decoder->Release(&pic);
					continue;
				}
				f->pic = pic;
				f->held = true;
			}
		}

		void CloseDecoder()
		{
			if (!s_decoder)
				return;
			DropPictures();
			s_decoder.reset();
			s_drained = false;
			s_references = 0;
			s_missing = 0;
		}

		// The rest of this stream goes through the IPU.
		void Refuse(const char* why)
		{
			Console.Warning("MovieHLE: %s, using the IPU", why);
			CloseDecoder();
			s_refused = true;
		}

		// Can the hardware do this picture? Looks at the headers in front of it, which end at `end`.
		bool OpenStream(size_t end)
		{
			const u8* const d = s_bits.data();

			// Pictures sent as two fields: the library calls its decode function for each.
			for (size_t ext = FindStart(s_au_start, end, 0xb5); ext + 7 <= end; ext = FindStart(ext + 4, end, 0xb5))
			{
				if ((d[ext + 4] >> 4) == 8 && (d[ext + 6] & 3) != 3)
				{
					if (s_decoder)
						Refuse("field pictures");
					return false;
				}
			}

			const size_t seq = FindStart(s_au_start, end, 0xb3);
			if (seq + 12 > end)
				return s_decoder != nullptr; // decoding can only start at a sequence header

			const int w = (d[seq + 4] << 4) | (d[seq + 5] >> 4), h = ((d[seq + 5] & 15) << 8) | d[seq + 6];
			if ((s_decoder || s_refused) && w == s_width && h == s_height)
				return s_decoder != nullptr;

			CloseDecoder();
			const size_t ext = FindStart(seq + 4, end, 0xb5);
			const bool ok = ext + 6 <= end && (d[ext + 4] >> 4) == 1 && ((d[ext + 5] >> 1) & 3) == 1;
			if (ok)
				s_decoder = MovieDecoder::Open(w, h);
			s_width = w;
			s_height = h;
			s_refused = !s_decoder;
			Console.WriteLn("MovieHLE: %dx%d %s, libmpeg %s: %s", w, h, ok ? "MPEG-2" : "not MPEG-2 4:2:0", s_lib.version == V22 ? "2.2" : "3.0",
				s_decoder ? s_decoder->GetName() : "using the IPU");
			return s_decoder != nullptr;
		}

		void Send(const u8* data, size_t size, s64 id)
		{
			for (int i = 0; i < 400; i++)
			{
				const MovieDecoder::Result r = s_decoder->Send(data, size, id);
				if (r != MovieDecoder::Result::Again)
				{
					if (r == MovieDecoder::Result::Unsupported)
						Refuse("the hardware cannot decode this stream");
					else if (r != MovieDecoder::Result::Ok)
						Console.Warning("MovieHLE: picture %lld was not decoded", static_cast<long long>(id));
					return;
				}
				Collect();
				Threading::Sleep(1);
			}
			Refuse("the decoder takes no more pictures");
		}

		void SendPicture(size_t end, u32 key)
		{
			Common::Timer timer;
			const size_t seq = FindStart(s_au_start, end, 0xb3);
			const size_t pic = FindStart(s_au_start, end, 0x00);
			const size_t gop = FindStart(s_au_start, end, 0xb8);
			size_t begin = s_au_start;
			if (seq < pic)
			{
				begin = seq;
				size_t e = FindStart(seq + 4, end, 0xb8);
				s_headers.assign(s_bits.begin() + seq, s_bits.begin() + std::min(e, pic));
			}

			// The library decodes into this buffer again: what it held has been shown or never will be.
			Frame* f = std::find_if(std::begin(s_frames), std::end(s_frames), [&](const Frame& x) { return x.key == key; });
			if (f == std::end(s_frames))
				f = &s_frames[s_next_frame++ % MAX_FRAMES];
			if (f->held)
				s_decoder->Release(&f->pic);
			*f = {key, s_next_id++, false, {}};

			std::vector<u8> again;
			if (s_drained)
			{
				s_decoder->Flush();
				s_references = 0;
				s_drained = false;
				if (seq >= pic)
				{
					again = s_headers;
					again.insert(again.end(), s_bits.begin() + begin, s_bits.begin() + end);
				}
			}
			// B pictures that need one from before the decoder was started: nobody can show them.
			const bool bidirectional = pic + 6 <= end && ((s_bits[pic + 5] >> 3) & 7) == 3;
			if (gop + 8 <= end && (s_bits[gop + 7] & 0x40)) // closed: refers to nothing before it
				s_references = 2;
			if (bidirectional && s_references < 2)
				f->id = LOST;
			else if (again.empty())
				Send(s_bits.data() + begin, end - begin, f->id);
			else
				Send(again.data(), again.size(), f->id);
			if (!bidirectional)
				s_references++;
			if (s_decoder)
				Collect();
			s_stats.pictures++;
			s_stats.bytes += end - begin;
			s_stats.send_ms += timer.GetTimeMilliseconds();
		}

		// The library's buffer for the picture it is about to decode.
		u32 CurrentBuffer()
		{
			return Reg(memRead32(s_lib.version == V22 ? cpuRegs.GPR.n.s0.UL[0] : cpuRegs.GPR.n.s1.UL[0]));
		}

		void LeaveToLibrary(size_t pos)
		{
			const u32 key = CurrentBuffer();
			for (Frame& f : s_frames)
			{
				if (f.key != key)
					continue;
				if (f.held)
					s_decoder->Release(&f.pic);
				f = {};
			}
			s_bits.erase(s_bits.begin(), s_bits.begin() + pos);
			s_au_start = 0;
		}

		// Everything about the stream; what was found in the game's code stays.
		void Restart()
		{
			CloseDecoder();
			s_call = {};
			s_stats = {};
			s_bits.clear();
			s_headers.clear();
			s_au_start = 0;
			s_drop = 0;
			s_refused = false;
		}

		constexpr u32 ASK_FRAME = 16; // guest stack used while the game is asked for data

		void DecodePicture()
		{
			g_handled = 0;
			auto& r = cpuRegs.GPR.n;

			// Back from asking the game for data. The caller's registers are on the guest's stack, not here, so that a save
			// state made in between is complete.
			if (r.ra.UL[0] == s_lib.decode_pc)
			{
				const u32 sp = r.sp.UL[0];
				r.ra.UD[0] = memRead64(sp);
				r.a0.UD[0] = memRead64(sp + 8);
				r.sp.UD[0] = static_cast<s64>(static_cast<s32>(sp + ASK_FRAME));
			}

			if (!EmuConfig.EnableHardwareMovieDecoder)
			{
				Restart();
				return;
			}

			if (s_call.active && s_call.sp == r.sp.UL[0])
			{
				if (s_lib.version == V30 && memRead32(s_call.a0 + 0x878) != 0) // sceMpegGetPicture was aborted
				{
					s_call.active = false;
					Return(4);
					return;
				}
			}
			else
			{
				s_call.active = false;
				const size_t pos = Position();
				s_au_start = FindHeaders(s_au_start, pos);
				if (ipuRegs.ctrl.BUSY || !OpenStream(pos))
				{
					// The library decodes this one into its own buffer.
					LeaveToLibrary(pos);
					return;
				}
				s_call = {true, r.sp.UL[0], r.a0.UL[0], pos, 0, 0};
			}

			// The picture ends at the next start code that is not a slice's.
			size_t end;
			for (;;)
			{
				end = FindStart(s_call.scan, s_bits.size(), -1);
				if (end != s_bits.size())
					break;
				s_call.scan = std::max(s_call.scan, s_bits.size() < 3 ? 0 : s_bits.size() - 3);
				if (Pull())
				{
					s_call.waits = 0;
					continue;
				}
				if (s_call.asks > 3000)
				{
					Console.Warning("MovieHLE: the stream stopped inside a picture");
					break;
				}

				// No data yet: let the game's DMA interrupt run, and after a few rounds ask for more as the library does.
				g_handled = 1;
				cpuRegs.pc = s_lib.decode_pc;
				if (s_call.waits++ < 3)
				{
					if (static_cast<s64>(cpuRegs.nextEventCycle - cpuRegs.cycle) > 0)
						cpuRegs.cycle = cpuRegs.nextEventCycle;
					return;
				}
				s_call.waits = 0;
				s_call.asks++;
				s_stats.asks++;
				const u32 sp = r.sp.UL[0] - ASK_FRAME;
				memWrite64(sp, r.ra.UD[0]);
				memWrite64(sp + 8, r.a0.UD[0]);
				r.sp.UD[0] = static_cast<s64>(static_cast<s32>(sp));
				s_call.sp = sp + ASK_FRAME;
				r.a0.UD[0] = s_lib.version == V22 ? memRead32(s_lib.base - 0x144) : memRead32(s_call.a0 + 0x868);
				r.ra.UD[0] = s_lib.decode_pc;
				cpuRegs.pc = s_lib.nodata_pc;
				return;
			}
			s_call.active = false;

			SendPicture(end, CurrentBuffer());

			// Leave the IPU at the next header, and the library's 32-bit look-ahead marked as stale.
			const size_t left = s_bits.size() - end;
			const u32 offset = static_cast<u32>((16 - left % 16) % 16);
			const u32 qwords = static_cast<u32>((left + offset) / 16);
			std::memset(g_BP.internal_qwc, 0, sizeof(g_BP.internal_qwc));
			if (qwords <= 2)
				std::memcpy(reinterpret_cast<u8*>(g_BP.internal_qwc) + offset, s_bits.data() + end, left);
			g_BP.FP = std::min(qwords, 2u);
			g_BP.BP = offset * 8;
			ipuRegs.ctrl.ECD = 0;
			ipuRegs.ctrl.SCD = 0;
			memWrite32(s_lib.version == V22 ? s_lib.base - 0x104 : s_call.a0 + 0x828, 1);
			s_bits.erase(s_bits.begin(), s_bits.begin() + end);
			s_au_start = 0;
			Return(1);
		}

		// The finished picture for this library frame, waiting for the hardware if it is still at it.
		const Frame* Finished(u32 key)
		{
			Frame* const f = std::find_if(std::begin(s_frames), std::end(s_frames), [&](const Frame& x) { return x.key == key && x.id != 0; });
			if (!s_decoder || f == std::end(s_frames))
				return nullptr;
			Common::Timer timer;
			while (!f->held && f->id != LOST)
			{
				Collect();
				if (f->held)
					break;
				const double ms = timer.GetTimeMilliseconds();
				if (ms > 300.0)
				{
					Console.Warning("MovieHLE: picture %lld never came", static_cast<long long>(f->id));
					f->id = LOST;
					if (++s_missing >= 3)
					{
						Refuse("the decoder returns no pictures");
						return nullptr;
					}
					break;
				}
				if (ms > 40.0 && !s_drained) // the last picture of a movie waits for one that never follows
				{
					s_decoder->SendEnd();
					s_drained = true;
					s_stats.late++;
				}
				Threading::SleepUntil(GetCPUTicks() + GetTickFrequency() / 5000);
			}
			if (f->held)
				s_missing = 0;
			s_stats.wait_ms += timer.GetTimeMilliseconds();
			return f;
		}

		// Decoder memory may be uncached: read it once, in rows.
		void CopyPlanes(const MovieDecoder::Picture& p, int width, int height)
		{
			s_planes.resize(static_cast<size_t>(width) * height * 3 / 2);
			const int w = std::min(width, p.stride);
			const int h = std::min(height, (p.height + 15) & ~15);
			for (int y = 0; y < h; y++)
				std::memcpy(&s_planes[static_cast<size_t>(y) * width], p.luma + static_cast<size_t>(y) * p.stride, w);
			for (int y = 0; y < h / 2; y++)
				std::memcpy(&s_planes[static_cast<size_t>(height + y) * width], p.chroma + static_cast<size_t>(y) * p.stride, w);
		}

		void Report()
		{
			if (++s_stats.shown % 150 != 0)
				return;
			const double n = std::max(1u, s_stats.pictures), m = 150.0;
			Console.WriteLn("MovieHLE: %u pictures, %.1f KB each; send %.2f ms, wait %.2f ms, convert %.2f ms; %u requests for data, %u drains",
				s_stats.pictures, s_stats.bytes / n / 1024.0, s_stats.send_ms / n, s_stats.wait_ms / m, s_stats.copy_ms / m, s_stats.asks, s_stats.late);
			const u32 shown = s_stats.shown;
			s_stats = {};
			s_stats.shown = shown;
		}

		// The library's frame: its buffer and its size in macroblocks. Both formats store columns of macroblocks.
		struct Output
		{
			const Frame* frame;
			u32 buffer;
			int columns, rows;
		};
		bool FindOutput(Output& o)
		{
			g_handled = 0;
			if (!EmuConfig.EnableHardwareMovieDecoder || !s_lib.decode_pc)
				return false;
			const u32 ref = s_lib.version == V22 ? cpuRegs.GPR.n.a0.UL[0] : cpuRegs.GPR.n.a1.UL[0];
			o.buffer = Reg(memRead32(ref));
			o.columns = memRead32(ref + 0xc);
			o.rows = memRead32(ref + 0x10);
			if (o.columns <= 0 || o.columns > 128 || o.rows <= 0 || o.rows > 128)
				return false;
			o.frame = Finished(o.buffer);
			return o.frame != nullptr;
		}

		void ConvertToRGB()
		{
			Output o;
			if (!FindOutput(o))
				return;
			const u32 dest = Reg(memRead32(SysPtr() + (s_lib.version == V22 ? 0xd8 : 0xec)));
			const u32 size = static_cast<u32>(o.columns * o.rows) * 1024;
			if (o.frame->held && dest + size <= Ps2MemSize::MainRam)
			{
				Common::Timer timer;
				const int width = o.columns * 16;
				CopyPlanes(o.frame->pic, width, o.rows * 16);
				const u8* const luma = s_planes.data();
				const u8* const chroma = luma + static_cast<size_t>(width) * o.rows * 16;
				u8* out = &eeMem->Main[dest];
				const bool alpha = g_ipu_thresh[0] > 0 || g_ipu_thresh[1] > 0;
				for (int x = 0; x < o.columns; x++)
				{
					for (int y = 0; y < o.rows; y++, out += 1024)
					{
						MacroblockToRGB(luma + static_cast<size_t>(y) * 16 * width + x * 16, chroma + static_cast<size_t>(y) * 8 * width + x * 16, width, out);
						if (alpha)
							MULTI_ISA_SELECT(ipu_csc_alpha_and_sign)(*reinterpret_cast<macroblock_rgb32*>(out), 0);
					}
				}
				s_stats.copy_ms += timer.GetTimeMilliseconds();
			}
			Report();
			Return(0);
		}

		// The game does its own color conversion: put the picture in the library's buffer, and let it copy that.
		void FillRaw8()
		{
			Output o;
			if (!FindOutput(o) || !o.frame->held || o.buffer + static_cast<u32>(o.columns * o.rows) * 384 > Ps2MemSize::MainRam)
				return;
			const int width = o.columns * 16;
			CopyPlanes(o.frame->pic, width, o.rows * 16);
			const u8* const luma = s_planes.data();
			const u8* const chroma = luma + static_cast<size_t>(width) * o.rows * 16;
			u8* out = &eeMem->Main[o.buffer];
			for (int x = 0; x < o.columns; x++)
			{
				for (int y = 0; y < o.rows; y++, out += 384)
				{
					for (int line = 0; line < 16; line++)
						std::memcpy(out + line * 16, luma + static_cast<size_t>(y * 16 + line) * width + x * 16, 16);
					for (int line = 0; line < 8; line++)
					{
						const uint8x8x2_t uv = vld2_u8(chroma + static_cast<size_t>(y * 8 + line) * width + x * 16);
						vst1_u8(out + 256 + line * 8, uv.val[0]);
						vst1_u8(out + 320 + line * 8, uv.val[1]);
					}
				}
			}
			Report();
		}
	} // namespace

	Hook FindHook(u32 pc)
	{
		const u32 first = Masked(memRead32(pc));
		if (std::none_of(std::begin(s_signatures), std::end(s_signatures), [first](const Signature& s) { return s.first == first; }))
			return nullptr;

		u32 hash = 0x811c9dc5;
		for (u32 i = 0; i < SIG_WORDS; i++)
		{
			const u32 w = Masked(memRead32(pc + i * 4));
			for (int b = 0; b < 32; b += 8)
				hash = (hash ^ ((w >> b) & 0xff)) * 0x01000193;
		}
		const Signature* const s = std::find_if(std::begin(s_signatures), std::end(s_signatures), [&](const Signature& x) { return x.first == first && x.hash == hash; });
		if (s == std::end(s_signatures))
			return nullptr;

		if (s->function == Decode)
		{
			Library lib = {s->version, pc, 0, 0};
			if (s->version == V22)
			{
				lib.base = LuiAddress(pc, pc + 0xc);
				lib.nodata_pc = JumpTarget(JumpTarget(pc + 0x88) + 0x6c);
			}
			else
			{
				lib.nodata_pc = JumpTarget(pc + 0xec);
			}
			if (std::memcmp(&lib, &s_lib, sizeof(lib)) != 0)
			{
				s_lib = lib;
				s_call = {};
				Console.WriteLn("MovieHLE: libmpeg %s, picture decoder at 0x%08x, data request at 0x%08x", s->version == V22 ? "2.2" : "3.0", pc, lib.nodata_pc);
			}
		}
		return s->function == Decode ? &DecodePicture : s->function == ToRGB ? &ConvertToRGB : &FillRaw8;
	}

	void NoteInput(const void* qword)
	{
		if (!EmuConfig.EnableHardwareMovieDecoder)
			return;

		// Streams no hook wants keep only what a sequence header could still be in.
		if (s_bits.size() > 2 * _1mb)
		{
			s_bits.erase(s_bits.begin(), s_bits.end() - 64 * _1kb);
			s_au_start = 0;
		}
		const u8* const q = static_cast<const u8*>(qword);
		s_bits.insert(s_bits.end(), q + s_drop, q + 16);
		s_drop = 0;
	}

	void NoteClear(u32 bit_offset)
	{
		if (!EmuConfig.EnableHardwareMovieDecoder)
			return;

		s_call.active = false;
		s_bits.resize(Position());
		s_drop = bit_offset / 8;
	}

	void Reset()
	{
		Restart();
		s_lib = {};
	}

	void StateLoaded()
	{
		Restart();
	}
} // namespace MovieHLE
