// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSExtra.h"
#include "GS/Renderers/SW/GSScanlineEnvironment.h"

#include "common/HostSys.h"

#include <cinttypes>

template <class KEY, class VALUE>
class GSFunctionMap
{
protected:
	std::unordered_map<KEY, VALUE> m_map_active;

	virtual VALUE GetDefaultFunction(KEY key) = 0;

public:
	GSFunctionMap() = default;
	virtual ~GSFunctionMap() = default;

	VALUE operator[](KEY key)
	{
		return Lookup(key, true);
	}

	// allow_compile false makes this a probe: report the miss rather than
	// generate. A caller whose generated code is being run by other threads
	// uses it to find out that it is about to compile, so it can get them
	// out of the way first.
	VALUE Lookup(KEY key, bool allow_compile)
	{
		auto it = m_map_active.find(key);

		if (it != m_map_active.end())
			return it->second;

		if (!allow_compile)
			return nullptr;

		VALUE f = GetDefaultFunction(key);

		// Out of code space. Don't remember the miss: the caller resets the
		// cache and asks again, and an entry cached here would outlive that
		// reset and keep answering null forever.
		if (!f)
			return nullptr;

		m_map_active[key] = f;

		return f;
	}

	void ClearActive()
	{
		m_map_active.clear();
	}
};

// --------------------------------------------------------------------------------------
//  GSCodeReserve
// --------------------------------------------------------------------------------------
// Stores code buffers for the GS software JIT.
//
namespace GSCodeReserve
{
	void ResetMemory();

	size_t GetMemoryUsed();

	u8* ReserveMemory(size_t size);
	void CommitMemory(size_t size);
}

template <class CG, class KEY, class VALUE>
class GSCodeGeneratorFunctionMap : public GSFunctionMap<KEY, VALUE>
{
	std::string m_name;
	std::unordered_map<u64, VALUE> m_cgmap;

	enum { MAX_SIZE = 8192 };

public:
	GSCodeGeneratorFunctionMap(std::string name)
		: m_name(name)
	{
	}

	~GSCodeGeneratorFunctionMap() = default;

	void Clear()
	{
		m_cgmap.clear();

		// The active map points into the code we are about to hand out
		// again, so it has to go with it.
		this->ClearActive();
	}

	VALUE GetDefaultFunction(KEY key)
	{
		VALUE ret = nullptr;

		auto i = m_cgmap.find(key);

		if (i != m_cgmap.end())
		{
			ret = i->second;
		}
		else
		{
			// Page-granular window. This runs on the GS thread, and an
			// arena-wide Begin/EndCodeWrite in Legacy mode is one mprotect
			// over every recompiler, so the EE thread lost execute on its
			// dispatcher mid-fetch. ReserveMemory only reads the bump
			// pointer, so it is safe to take the address first.
			u8* code_ptr = GSCodeReserve::ReserveMemory(MAX_SIZE);
			if (!code_ptr)
				return nullptr;

			HostSys::BeginCodeWriteRange(code_ptr, MAX_SIZE);

			CG cg(key, code_ptr, MAX_SIZE);
			cg.Generate();
			pxAssert(cg.GetSize() < MAX_SIZE);

#if 0
			fprintf(stderr, "%s Location:%p Size:%zu Key:%llx\n", m_name.c_str(), code_ptr, cg.getSize(), (u64)key);
			GSScanlineSelector sel(key);
			sel.Print();
#endif

			const u32 size = static_cast<u32>(cg.GetSize());
			GSCodeReserve::CommitMemory(size);

			HostSys::EndCodeWriteRange(code_ptr, MAX_SIZE);
			HostSys::FlushInstructionCache(code_ptr, static_cast<u32>(size));

			ret = (VALUE)cg.GetCode();

			m_cgmap[key] = ret;
		}

		return ret;
	}
};
