#include "dxbc_translate.h"

#include <dxbc_modinfo.h>
#include <dxbc_module.h>
#include <dxbc_reader.h>

#include <cstring>

namespace armsx2::dxbc
{
	bool translate_compute(const void* data, std::size_t size, std::vector<std::uint32_t>& out)
	{
		out.clear();

		try
		{
			dxvk::DxbcReader reader(static_cast<const char*>(data), size);
			dxvk::DxbcModule module(reader);
			const dxvk::DxbcModuleInfo info{};
			dxvk::SpirvCodeBuffer code = module.compile(info, "CS");

			out.resize(code.dwords());
			std::memcpy(out.data(), code.data(), code.size());
			return !out.empty();
		}
		catch (...)
		{
			out.clear();
			return false;
		}
	}
}
