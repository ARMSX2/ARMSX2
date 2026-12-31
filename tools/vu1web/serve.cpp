// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The ring items of the VU thread come in as messages and go back as packets, cycle counts and VU1's state.
#include "runtime.h"
#include "VuWebLink.h"
#include "fmac_simd.h"
#include <cstring>

static VuWebState s_state; // its vf, vi and mem are only filled for a message
static std::vector<u8> s_in;
static std::vector<VuWebProgram> s_programs;
static bool s_microChanged;

static void Take(const VuWebState& s)
{
	s_state = s;
	std::memcpy(g_ctx.vf, s.vf, sizeof(s.vf));
	for (int i = 0; i < 16; i++)
		g_ctx.vi[i] = s.vi[i] & 0xFFFF;
	g_ctx.endStatus = s.vi[16]; g_ctx.endMac = s.vi[17]; g_ctx.endClip = s.vi[18];
	g_ctx.r = s.vi[20]; g_ctx.i = s.vi[21]; g_ctx.endQ = s.vi[22]; g_ctx.endP = s.vi[23];
	const fs::Pair acc = fs::WidenAcc(wasm_v128_load(s.acc));
	wasm_v128_store(&g_ctx.acc[0], acc.lo);
	wasm_v128_store(&g_ctx.acc[1], acc.hi);
	g_ctx.kickAddr = s.kick;
	std::memcpy(g_vif.row, s.row, 16);
	std::memcpy(g_vif.col, s.col, 16);
	std::memcpy(g_mem, s.mem, sizeof(s.mem));
}

static void Give(VuWebState& s)
{
	std::memcpy(s.vf, g_ctx.vf, sizeof(s.vf));
	for (int i = 0; i < 16; i++)
		s.vi[i] = g_ctx.vi[i] & 0xFFFF;
	s.vi[16] = g_ctx.endStatus; s.vi[17] = g_ctx.endMac; s.vi[18] = g_ctx.endClip;
	s.vi[20] = g_ctx.r; s.vi[21] = g_ctx.i; s.vi[22] = g_ctx.endQ; s.vi[23] = g_ctx.endP;
	wasm_v128_store(s.acc, fs::NarrowAcc({wasm_v128_load(&g_ctx.acc[0]), wasm_v128_load(&g_ctx.acc[1])}));
	s.kick = g_ctx.kickAddr;
	std::memcpy(s.row, g_vif.row, 16);
	std::memcpy(s.col, g_vif.col, 16);
	std::memcpy(s.mem, g_mem, sizeof(s.mem));
}

// False: something the tape has to do.
static bool Run(const u32* p, const u32* end)
{
	while (p < end)
	{
		switch (*p++)
		{
			case MTVU_VU_EXECUTE:
			{
				if (static_cast<s32>(p[0]) != -1)
					s_state.tpc = p[0] & 0x7FF;
				g_ctx.top = p[1];
				g_ctx.itop = p[2];
				const size_t before = g_packets.size();
				g_stops = p[3] >> 10 & 3;
				if (!Execute(s_state.tpc << 3))
					return false;
				p += 4;
				s_state.tpc = (g_ctx.endTPC & 0x3FFF) >> 3;
				s_programs.push_back({g_ctx.cycles, static_cast<u32>(g_packets.size() - before)});
				break;
			}
			case MTVU_VU_WRITE_MICRO:
				WriteMicro(p[0], p + 2, p[1]);
				s_microChanged = true;
				p += 2 + (p[1] + 3) / 4;
				break;
			case MTVU_VU_WRITE_DATA:
				std::memcpy(g_mem + p[0], p + 2, p[1]);
				p += 2 + (p[1] + 3) / 4;
				break;
			case MTVU_VIF_WRITE_COL:
				std::memcpy(g_vif.col, p, 16);
				p += 4;
				break;
			case MTVU_VIF_WRITE_ROW:
				std::memcpy(g_vif.row, p, 16);
				p += 4;
				break;
			case MTVU_VIF_WRITE_ROW_PAIR:
				g_vif.row[p[0] & 2] = p[1];
				g_vif.row[(p[0] & 2) + 1] = p[2];
				p += 3;
				break;
			case MTVU_VIF_UNPACK:
			{
				std::memcpy(&g_vif.tag, p, MTVU_UNPACK_VIF_BYTES);
				std::memcpy(&g_vif.regs, p + MTVU_UNPACK_REGS, MTVU_UNPACK_REGS_BYTES);
				g_ctx.itop = g_vif.regs.itop;
				Unpack(reinterpret_cast<const u8*>(p + MTVU_UNPACK_DATA));
				p += MTVU_UNPACK_DATA + (p[MTVU_UNPACK_SIZE] + 3) / 4;
				break;
			}
			case MTVU_NULL_PACKET: // the ring starts over
				return true;
			default:
				return false;
		}
	}
	return true;
}

extern "C" __attribute__((export_name("input"))) u8* Input(u32 bytes)
{
	if (s_in.size() < bytes + 16) // an unpack can read past its data
		s_in.resize(bytes + 16);
	return s_in.data();
}

extern "C" __attribute__((export_name("output"))) const u8* Output() { return g_packets.data(); }

extern "C" __attribute__((export_name("serve"))) u32 Serve()
{
	const u8* p = s_in.data();
	VuWebRequest q;
	std::memcpy(&q, p, sizeof(q));
	p += sizeof(q);
	g_fast = g_pack = q.mode & VU_WEB_FAST;
	g_allFlags = q.mode & VU_WEB_ALL_FLAGS;
	g_round = (q.mode >> VU_WEB_ROUND_SHIFT) & 3;
	if (q.hasState)
	{
		static VuWebState s;
		std::memcpy(&s, p, sizeof(s));
		Take(s);
		WriteMicro(0, p + sizeof(s), 0x4000);
		p += sizeof(s) + 0x4000;
	}
	s_programs.clear();
	g_packets.resize(sizeof(VuWebReply)); // the packets go where they leave from
	s_microChanged = false;
	const u32* const items = reinterpret_cast<const u32*>(p);
	const bool ok = Run(items, items + q.words);
	const VuWebReply r = {q.number, static_cast<u32>(s_programs.size()), s_microChanged, !ok};
	Give(s_state);
	std::memcpy(g_packets.data(), &r, sizeof(r));
	const auto put = [](const void* d, size_t n) { g_packets.insert(g_packets.end(), static_cast<const u8*>(d), static_cast<const u8*>(d) + n); };
	put(s_programs.data(), s_programs.size() * sizeof(VuWebProgram));
	put(&s_state, sizeof(s_state));
	if (r.hasMicro)
		put(g_micro, 0x4000);
	return g_packets.size();
}
