// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// VU0 on microVU for a scope, and back to the environment's provider after it.
// microVU0 starts and ends the scope with no compiled blocks, so a program
// seeded inside the scope is compiled fresh and none of it outlives the test.
// Persisted-code recording is off inside the scope.

#include "VUmicro.h"

namespace mVUPersist
{
	void SetRecordingEnabled(bool enabled);
	bool IsRecordingEnabled();
} // namespace mVUPersist

namespace recompiler_tests
{
class ScopedMicroVu0
{
public:
	ScopedMicroVu0()
		: m_prev(CpuVU0)
		, m_recording(mVUPersist::IsRecordingEnabled())
	{
		mVUPersist::SetRecordingEnabled(false);
		CpuVU0 = &CpuMicroVU0;
		CpuMicroVU0.Reset();
	}
	~ScopedMicroVu0()
	{
		CpuMicroVU0.Reset();
		CpuVU0 = m_prev;
		mVUPersist::SetRecordingEnabled(m_recording);
	}
	ScopedMicroVu0(const ScopedMicroVu0&) = delete;
	ScopedMicroVu0& operator=(const ScopedMicroVu0&) = delete;

private:
	BaseVUmicroCPU* m_prev;
	bool m_recording;
};
} // namespace recompiler_tests
