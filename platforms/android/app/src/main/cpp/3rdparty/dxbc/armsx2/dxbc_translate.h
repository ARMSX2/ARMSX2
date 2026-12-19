#pragma once

// DXBC compute shader -> SPIR-V, through DXVK's translator (zlib licence, see ../LICENSE.md).
//
// The translator reports errors by throwing, and the emulator core is built with
// -fno-exceptions, so this one function is the boundary: it is compiled with exceptions on,
// catches everything, and answers with a bool.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace armsx2::dxbc
{
	/// Returns false, leaving `out` empty, if the blob is not a compute shader the translator
	/// can handle.
	bool translate_compute(const void* data, std::size_t size, std::vector<std::uint32_t>& out);
}
