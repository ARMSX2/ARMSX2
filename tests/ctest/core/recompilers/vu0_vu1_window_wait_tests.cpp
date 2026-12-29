// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// When VU0 waits for VU1's thread to reach VU1's registers.
//
// A VU0 load or store whose address has bit 0x400 set reaches VU1's register
// file: 64 quadwords, VF0-31 then VI0-31, chosen by the low six bits. With VU1
// on its own thread that file is in use while a program runs, so the EE waits
// for the thread before it touches it. Eight of the quadwords are control
// registers that nothing on VU1's thread reads or writes, and an access to one
// of those does not wait.
//
// The wait tests stop VU1's thread inside a queued item, run one VU0 access on
// microVU0, and see whether it comes back while the thread is still stopped.
// The value tests run the same accesses on microVU0 with VU1's thread on and on
// the interpreter. The last tests hold the eight quadwords to what makes
// skipping the wait safe: VU1 programs neither change them nor read them.

#if defined(_M_ARM64) || defined(__aarch64__)

#include "harness/EeRecTestHarness.h"
#include "harness/MipsEncode.h"
#include "harness/VuEncode.h"
#include "harness/VuTestHarness.h"

#include "Config.h"
#include "MTVU.h"
#include "VU.h"
#include "VUmicro.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#include <gtest/gtest.h>

namespace recompiler_tests {

using namespace vu;

namespace {

constexpr u32 kSlots = 64;

// The quadwords VU1's thread has no use for: VI19, VI24, VI25 and VI27-31.
bool IsFreeSlot(u32 slot)
{
	switch (slot)
	{
		case 32 + 19: case 32 + 24: case 32 + 25: case 32 + REG_CMSAR0: case 32 + REG_FBRST:
		case 32 + REG_VPU_STAT: case 32 + 30: case 32 + REG_CMSAR1:
			return true;
		default:
			return false;
	}
}

// Stands in for VU1 on its thread: a queued micro memory write stops in Clear until Release.
class HeldVu1 final : public BaseVUmicroCPU
{
public:
	HeldVu1() { m_Idx = 1; }
	const char* GetShortName() const override { return "heldVU1"; }
	const char* GetLongName() const override { return "VU1 held by a test"; }
	void Shutdown() override {}
	void Reset() override {}
	void SetStartPC(u32) override {}
	void Execute(u32) override {}
	void Step() override {}
	void Clear(u32, u32) override
	{
		std::unique_lock lock(m_mutex);
		m_held = true;
		m_cv.notify_all();
		m_cv.wait(lock, [this] { return m_released; });
		m_held = false;
	}

	// Stops VU1's thread. Returns once it is stopped.
	void Hold()
	{
		{
			std::lock_guard lock(m_mutex);
			m_released = false;
		}
		std::memcpy(m_pair, VU1.Micro, sizeof(m_pair)); // the write puts back what is there
		vu1Thread.WriteMicroMem(0, m_pair, sizeof(m_pair));
		vu1Thread.FlushKick();
		std::unique_lock lock(m_mutex);
		m_cv.wait(lock, [this] { return m_held; });
	}
	void Release()
	{
		std::lock_guard lock(m_mutex);
		m_released = true;
		m_cv.notify_all();
	}

private:
	std::mutex m_mutex;
	std::condition_variable m_cv;
	bool m_held = false;
	bool m_released = false;
	u8 m_pair[8] = {};
};

class Vu0Vu1WindowWait : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE(RecompilerTestEnvironment::IsReady());
		ASSERT_TRUE(vu1Thread.IsOpen());
		vu1Thread.WaitVU();
		m_vu_thread = EmuConfig.Speedhacks.vuThread;
		m_rec_vu1 = EmuConfig.Cpu.Recompiler.EnableVU1;
		m_cpu_vu1 = CpuVU1;
		std::memcpy(m_vu1_regs, VU1.VF, sizeof(m_vu1_regs));
		EmuConfig.Speedhacks.vuThread = true;
		EmuConfig.Cpu.Recompiler.EnableVU1 = true;
	}

	void TearDown() override
	{
		vu1Thread.WaitVU();
		CpuVU1 = m_cpu_vu1;
		EmuConfig.Speedhacks.vuThread = m_vu_thread;
		EmuConfig.Cpu.Recompiler.EnableVU1 = m_rec_vu1;
		std::memcpy(VU1.VF, m_vu1_regs, sizeof(m_vu1_regs));
		CpuMicroVU0.Reset(); // its code was compiled for VU1 on a thread
		vuAotResetStickyTripwire();
	}

	static void FillWindow()
	{
		for (u32 s = 0; s < kSlots; s++)
			for (u32 l = 0; l < 4; l++)
				VU1.VF[0].UL[s * 4 + l] = 0x10000000u * (l + 1) + 0x101u * s + 0x3000u;
	}

	// Runs `access` with VU1's thread stopped. True if it came back while the thread was still stopped. The
	// thread is let go after `patience` if it has not.
	template <typename F>
	bool ReturnsWhileVu1IsHeld(std::chrono::milliseconds patience, F&& access)
	{
		CpuVU1 = &m_held;
		m_held.Hold();

		std::mutex mutex;
		std::condition_variable cv;
		bool returned = false;
		bool gave_up = false;
		std::thread releaser([&] {
			std::unique_lock lock(mutex);
			gave_up = !cv.wait_for(lock, patience, [&] { return returned; });
			m_held.Release();
		});
		access();
		{
			std::lock_guard lock(mutex);
			returned = true;
			cv.notify_all();
		}
		releaser.join();
		vu1Thread.WaitVU();
		CpuVU1 = m_cpu_vu1;
		return !gave_up;
	}

	// The wait's length for an access that must wait, and the limit for one that must not.
	static std::chrono::milliseconds Patience(u32 slot) { return std::chrono::milliseconds(IsFreeSlot(slot) ? 2000 : 5); }

private:
	HeldVu1 m_held;
	BaseVUmicroCPU* m_cpu_vu1 = nullptr;
	bool m_vu_thread = false;
	bool m_rec_vu1 = true;
	u8 m_vu1_regs[kSlots * 16] = {};
};

struct Form
{
	const char* name;
	bool store;
	VuOp (*op)(u32 slot);
	u32 (*vi1)(u32 slot);
};

// Every way the address is made: a base register holding the address, or an offset off vi00 (negative, as a
// program reaching below quadword 0 has it).
const Form kForms[] = {
	{"lq (vi1)", false, [](u32) { return VuOp{VLQ_L(mask::xyzw, vf::vf5, vi::vi1, 0), VNOP_U()}; }, [](u32 s) { return 0x400u + s; }},
	{"lq -n(vi0)", false, [](u32 s) { return VuOp{VLQ_L(mask::xyzw, vf::vf5, vi::vi0, static_cast<s16>(s) - 64), VNOP_U()}; }, [](u32) { return 0u; }},
	{"lqd (--vi1)", false, [](u32) { return VuOp{VLQD_L(mask::xyzw, vf::vf5, vi::vi1), VNOP_U()}; }, [](u32 s) { return (0xFFC1u + s) & 0xFFFFu; }},
	{"ilw (vi1)", false, [](u32) { return VuOp{VILW_L(mask::x, vi::vi5, vi::vi1, 2), VNOP_U()}; }, [](u32 s) { return 0xFFBEu + s; }},
	{"ilwr (vi1)", false, [](u32) { return VuOp{VILWR_L(mask::x, vi::vi5, vi::vi1), VNOP_U()}; }, [](u32 s) { return 0xFFC0u + s; }},
	{"sq (vi1)", true, [](u32) { return VuOp{VSQ_L(mask::xyzw, vf::vf6, vi::vi1, 0), VNOP_U()}; }, [](u32 s) { return 0xFFC0u + s; }},
	{"sq -n(vi0)", true, [](u32 s) { return VuOp{VSQ_L(mask::xyzw, vf::vf6, vi::vi0, static_cast<s16>(s) - 64), VNOP_U()}; }, [](u32) { return 0u; }},
	{"isw (vi1)", true, [](u32) { return VuOp{VISW_L(mask::xyzw, vi::vi6, vi::vi1, 0), VNOP_U()}; }, [](u32 s) { return 0x7C0u + s; }},
};

void Seed(VuTestHarness& h, const Form& form, u32 slot)
{
	h.SetVi(vi::vi1, form.vi1(slot));
	h.SetVi(vi::vi6, 0x5A5A);
	h.SetVfBits(vf::vf5, 0xAAAA0001, 0xAAAA0002, 0xAAAA0003, 0xAAAA0004);
	h.SetVfBits(vf::vf6, 0x5EED0001, 0x5EED0002, 0x5EED0003, 0x5EED0004);
	h.LoadProgram({form.op(slot), EBitNopPair()});
}

} // namespace

// Micro mode, every quadword by every form: the access waits exactly when VU1's thread can be using the
// quadword.
TEST_F(Vu0Vu1WindowWait, MicroModeWaitsOnlyForQuadwordsVu1UsesOnItsThread)
{
	for (const Form& form : kForms)
	{
		for (u32 slot = 0; slot < kSlots; slot++)
		{
			VuTestHarness h(0);
			FillWindow();
			Seed(h, form, slot);
			h.RunNoDiff(); // compiles the program
			const bool returned = ReturnsWhileVu1IsHeld(Patience(slot), [&] { h.RunJitPreserveBlockCache(); });
			ASSERT_EQ(returned, IsFreeSlot(slot)) << form.name << " on quadword " << slot
				<< (returned ? " did not wait for VU1's thread" : " waited for VU1's thread");
		}
	}
}

// The same for the EE's macro mode, whose code carries the address test in the EE block.
TEST_F(Vu0Vu1WindowWait, MacroModeWaitsOnlyForQuadwordsVu1UsesOnItsThread)
{
	for (int store = 0; store < 2; store++)
	{
		for (u32 slot = 0; slot < kSlots; slot++)
		{
			EeRecTestHarness h;
			h.EnableVu0Capture();
			h.EnableCop1();
			h.SeedVu0Vi(1, 0x400u + slot);
			h.SeedVu0VfBits(6, 0x5EED0001, 0x5EED0002, 0x5EED0003, 0x5EED0004);
			h.LoadProgram({store ? mips::ee::VSQI_C2(0xF, 6, 1) : mips::ee::VLQI_C2(0xF, 5, 1)});
			const bool returned = ReturnsWhileVu1IsHeld(Patience(slot), [&] { h.RunJitNoDiff(); });
			ASSERT_EQ(returned, IsFreeSlot(slot)) << (store ? "vsqi" : "vlqi") << " on quadword " << slot
				<< (returned ? " did not wait for VU1's thread" : " waited for VU1's thread");
		}
	}
}

// With VU1's thread on, every form reads and writes what the interpreter does at every quadword. Run()
// compares VU0's state and all 64 quadwords of the window.
TEST_F(Vu0Vu1WindowWait, EveryQuadwordMatchesTheInterpreter)
{
	for (const Form& form : kForms)
	{
		for (u32 slot = 0; slot < kSlots; slot++)
		{
			VuTestHarness h(0);
			FillWindow();
			const u32 before = VU1.VF[0].UL[slot * 4];
			Seed(h, form, slot);
			h.Run();
			ASSERT_FALSE(HasFailure()) << form.name << " on quadword " << slot;

			// The access reached the quadword, on both engines.
			const VuSnapshot& s = h.JitSnapshot();
			u32 after = 0;
			std::memcpy(&after, s.vu1_window.data() + slot * 16, 4);
			if (form.store)
				ASSERT_EQ(after, form.op(slot).lower >> 25 == 1 ? 0x5EED0001u : 0x5A5Au) << form.name << " on quadword " << slot;
			else if (s.regs.VI[vi::vi5].UL != 0)
				ASSERT_EQ(s.regs.VI[vi::vi5].UL, before & 0xFFFF) << form.name << " on quadword " << slot;
			else
				ASSERT_EQ(s.regs.VF[vf::vf5].UL[0], before) << form.name << " on quadword " << slot;
		}
	}
}

// What makes the skipped wait safe: a VU1 program cannot name the eight quadwords. A VI field is five bits
// in the instruction and four in the machine, so the fields that would name them name VI3, VI8, VI9 and
// VI11-15. Every lower instruction with a VI field is run with those values in it, on the interpreter and on
// microVU, over two patterns in the eight quadwords: the quadwords come out as they went in, and nothing else
// in VU1's state depends on the pattern.
TEST(Vu1ControlQuadwords, NoVu1ProgramReadsOrWritesThem)
{
	const u32 regs[] = {19, 24, 25, 27, 28, 29, 30, 31};
	auto raw = [](u32 lower, u32 it, u32 is, u32 id) {
		return VuOp{(lower & ~((0x1Fu << 16) | (0x1Fu << 11) | (0x1Fu << 6))) | (it << 16) | (is << 11) | (id << 6), VNOP_U()};
	};
	auto rawImm = [](u32 lower, u32 it, u32 is) {
		return VuOp{(lower & ~((0x1Fu << 16) | (0x1Fu << 11))) | (it << 16) | (is << 11), VNOP_U()};
	};
	for (const u32 r : regs)
	{
		std::vector<VuOp> prog;
		prog.push_back(raw(VIADD_L(1, 2, 3), r, r, r));
		prog.push_back(raw(VISUB_L(1, 2, 3), 2, r, r));
		prog.push_back(raw(VIAND_L(1, 2, 3), r, 2, r));
		prog.push_back(raw(VIOR_L(1, 2, 3), r, 2, r));
		prog.push_back(rawImm(VIADDI_L(1, 2, 3), r, r));
		prog.push_back(rawImm(VIADDIU_L(1, 2, 0x123), r, r));
		prog.push_back(rawImm(VISUBIU_L(1, 2, 0x45), r, r));
		prog.push_back(rawImm(VILW_L(mask::x, 1, 2, 5), r, 2));
		prog.push_back(rawImm(VISW_L(mask::xyzw, 1, 2, 6), r, 2));
		prog.push_back(rawImm(VILWR_L(mask::y, 1, 2), r, 2));
		prog.push_back(rawImm(VISWR_L(mask::xyzw, 1, 2), r, 2));
		prog.push_back(rawImm(VMTIR_L(1, 4, 0), r, 4));
		prog.push_back(rawImm(VMFIR_L(mask::xyzw, 7, 1), 7, r));
		prog.push_back(rawImm(VLQI_L(mask::xyzw, 8, 1), 8, r));
		prog.push_back(rawImm(VSQI_L(mask::xyzw, 4, 1), r, 4));
		prog.push_back(rawImm(VXTOP_L(1), r, 0));
		prog.push_back(rawImm(VFMAND_L(1, 2), r, 2));
		prog.push_back(rawImm(VFCGET_L(1), r, 0));
		prog.push_back(EBitNopPair());

		VuSnapshot interp[2], jit[2];
		for (u32 pattern = 0; pattern < 2; pattern++)
		{
			VuTestHarness h(1);
			for (u32 i = 1; i < 16; i++)
				h.SetVi(i, 0x100 + i);
			h.SetVfBits(vf::vf4, 0x11223344, 0x55667788, 0x99AABBCC, 0xDDEEFF00);
			for (const u32 q : regs)
				for (u32 l = 0; l < 4; l++)
					VU1.VF[0].UL[(32 + q) * 4 + l] = (pattern ? 0xC0DE0000u : 0x1BAD0000u) + q * 16 + l;
			// The harness gives VU1's copy of VPU_STAT a value of its own on the way in.
			h.LoadProgram(prog);
			h.TrackMemWindow(0, VU1_MEMSIZE);
			h.Run();
			ASSERT_FALSE(HasFailure()) << "vi" << r;
			interp[pattern] = h.InterpSnapshot();
			jit[pattern] = h.JitSnapshot();
			for (const VuSnapshot* s : {&interp[pattern], &jit[pattern]})
			{
				for (const u32 q : regs)
				{
					for (u32 l = q == REG_VPU_STAT ? 1 : 0; l < 4; l++)
						EXPECT_EQ(reinterpret_cast<const u32*>(&s->regs.VI[q])[l], (pattern ? 0xC0DE0000u : 0x1BAD0000u) + q * 16 + l)
							<< (s == &jit[pattern] ? "microVU" : "interpreter") << " changed VI" << q << " word " << l;
				}
			}
		}
		for (VuSnapshot* s : {interp, jit})
		{
			for (const u32 q : regs)
				s[1].regs.VI[q] = s[0].regs.VI[q];
			EXPECT_EQ(std::memcmp(s[0].regs.VF, s[1].regs.VF, sizeof(s[0].regs.VF)), 0) << "a VF depends on them, vi" << r;
			EXPECT_EQ(std::memcmp(s[0].regs.VI, s[1].regs.VI, sizeof(s[0].regs.VI)), 0) << "a VI depends on them, vi" << r;
			EXPECT_EQ(s[0].mem_windows[0].bytes, s[1].mem_windows[0].bytes) << "memory depends on them, vi" << r;
		}
	}
}

} // namespace recompiler_tests

#endif
