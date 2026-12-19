// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineGS.h"

#include "DebugTools/Debug.h"
#include "DebugTools/PineMachine.h"
#include "GS.h"
#include "VMManager.h"

#include <cstring>
#include <iterator>

namespace PineGS
{
	Snapshot Capture()
	{
		// The pause path holds the IOP and drains VU1 and MTGS before notifying PINE.
		// Check the caller before consulting any CPU-owned debugger state.
		if (!VMManager::Internal::IsOnCPUThread())
			return {{}, "cpuThread"};
		if (VMManager::GetState() != VMState::Paused)
			return {{}, "running"};
		if (!PineDebug::OwnsPause())
			return {{}, "unowned"};
		if (PineDebug::ExecutionActive())
			return {{}, "busy"};

		// Match the low half of gsNonMirroredRead. Guest reads can mirror CSR and
		// affect pacing. The renderer's vsync packet can carry a different field.
		static_assert(Snapshot{}.values.size() == std::size(R5900::GS_REG_PRIV_ADDR));
		Snapshot result;
		for (size_t i = 0; i < result.values.size(); i++)
		{
			const u32 offset = R5900::GS_REG_PRIV_ADDR[i];
			std::memcpy(&result.values[i].lo, PS2GS_BASE(offset), sizeof(u64));
		}
		return result;
	}
} // namespace PineGS
