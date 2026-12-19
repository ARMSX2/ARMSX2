// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineCheckpoint.h"

#include "CDVD/CDVD.h"
#include "CDVD/IsoReader.h"
#include "Elfheader.h"
#include "Memory.h"
#include "SaveState.h"
#include "VMManager.h"
#include "vtlb.h"

#include "common/Error.h"
#include "common/SHA256.h"
#include "common/ScopedGuard.h"

#include <algorithm>
#include <cstring>
#include <vector>

#if defined(__linux__) && !defined(__ANDROID__)
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace PineDebug::Checkpoint
{
	namespace
	{
		struct Catalog
		{
			std::string digest;
			std::vector<u8> state;
			Internal::Executable executable{};
			std::vector<u8> code;
		};

		// One immutable input per runner, installed before the listener starts.
		Catalog s_catalog;

		bool ReadPrivateFile(std::string_view path, std::vector<u8>& data)
		{
#if defined(__linux__) && !defined(__ANDROID__)
			if (path.empty() || path.find('\0') != std::string_view::npos)
				return false;
			constexpr int flags = O_RDONLY | O_NOFOLLOW | O_CLOEXEC;
			int directory = open(path.starts_with('/') ? "/" : ".", flags | O_DIRECTORY);
			if (directory < 0)
				return false;
			const ScopedGuard close_directory([&] { close(directory); });
			if (path.starts_with('/'))
				path.remove_prefix(1);
			for (;;)
			{
				const size_t separator = path.find('/');
				if (separator == std::string_view::npos)
					break;
				const std::string component(path.substr(0, separator));
				if (component.empty() || component == "..")
					return false;
				const int next = openat(directory, component.c_str(), flags | O_DIRECTORY);
				if (next < 0)
					return false;
				close(directory);
				directory = next;
				path.remove_prefix(separator + 1);
			}

			struct stat parent{}, before{};
			const std::string name(path);
			if (fstat(directory, &parent) || parent.st_uid != geteuid() || (parent.st_mode & 077) ||
				fstatat(directory, name.c_str(), &before, AT_SYMLINK_NOFOLLOW) || !S_ISREG(before.st_mode) ||
				before.st_uid != geteuid() || before.st_nlink != 1 || (before.st_mode & 022) ||
				before.st_size <= 0 || before.st_size > 128 * 1024 * 1024)
				return false;

			const int fd = openat(directory, name.c_str(), flags | O_NONBLOCK);
			if (fd < 0)
				return false;
			const ScopedGuard close_file([fd] { close(fd); });
			auto unchanged = [&before](const struct stat& after) {
				return before.st_dev == after.st_dev && before.st_ino == after.st_ino &&
				       before.st_size == after.st_size && before.st_ctim.tv_sec == after.st_ctim.tv_sec &&
				       before.st_ctim.tv_nsec == after.st_ctim.tv_nsec;
			};
			struct stat current{};
			if (fstat(fd, &current) || !unchanged(current))
				return false;
			data.resize(static_cast<size_t>(before.st_size));
			for (size_t pos = 0; pos < data.size();)
			{
				const ssize_t n = read(fd, data.data() + pos, data.size() - pos);
				if (n < 0 && errno == EINTR)
					continue;
				if (n <= 0)
					return false;
				pos += static_cast<size_t>(n);
			}
			return fstat(fd, &current) == 0 && unchanged(current) &&
			       fstatat(directory, name.c_str(), &current, AT_SYMLINK_NOFOLLOW) == 0 && unchanged(current);
#else
			return false;
#endif
		}

		// A loadable segment can include data and zero fill. Only identify instructions
		// in a file-backed executable section inside the segment containing the entry point.
		bool InspectExecutable(const ElfObject& elf, Catalog& catalog)
		{
			const auto& data = elf.GetData();
			const ELF_HEADER& h = elf.GetHeader();
			if (std::memcmp(h.e_ident, "\177ELF\1\1\1", 7) != 0 || h.e_type != 2 || h.e_machine != 8 ||
				h.e_ehsize != sizeof(h) || h.e_phentsize != sizeof(ELF_PHR) || h.e_entry % 4 ||
				static_cast<u64>(h.e_phoff) + h.e_phnum * sizeof(ELF_PHR) > data.size() ||
				(h.e_shnum && (h.e_shentsize != sizeof(ELF_SHR) ||
					static_cast<u64>(h.e_shoff) + h.e_shnum * sizeof(ELF_SHR) > data.size())))
				return false;
			catalog.executable.entry = h.e_entry;
			for (size_t i = 0; i < h.e_phnum; i++)
			{
				ELF_PHR segment;
				std::memcpy(&segment, data.data() + h.e_phoff + i * sizeof(segment), sizeof(segment));
				if (segment.p_type != 1 || !(segment.p_flags & 1) || h.e_entry < segment.p_vaddr ||
					h.e_entry - segment.p_vaddr >= segment.p_filesz)
					continue;
				if (segment.p_filesz > segment.p_memsz ||
					static_cast<u64>(segment.p_offset) + segment.p_filesz > data.size() ||
					static_cast<u64>(segment.p_vaddr) + segment.p_memsz > Ps2MemSize::MainRam)
					return false;
				for (size_t j = 0; j < h.e_shnum; j++)
				{
					ELF_SHR section;
					std::memcpy(&section, data.data() + h.e_shoff + j * sizeof(section), sizeof(section));
					if (section.sh_type != 1 || (section.sh_flags & 7) != 6 || section.sh_addr % 4 || section.sh_size % 4 ||
						section.sh_addr > h.e_entry || h.e_entry - section.sh_addr >= section.sh_size ||
						section.sh_addr < segment.p_vaddr || section.sh_offset < segment.p_offset ||
						section.sh_addr - segment.p_vaddr != section.sh_offset - segment.p_offset ||
						static_cast<u64>(section.sh_offset) + section.sh_size > segment.p_offset + segment.p_filesz)
						continue;
					catalog.executable.text = {section.sh_addr, section.sh_size};
					const auto start = data.begin() + section.sh_offset;
					catalog.code.assign(start, start + section.sh_size);
					break;
				}
				return true;
			}
			return false;
		}
	} // namespace

	bool Internal::DiscPath(std::string_view path)
	{
		if (path.size() > 1024 || (!path.starts_with("cdrom0:") && !path.starts_with("cdrom:")))
			return false;
		path.remove_prefix(path.find(':') + 1);
		if (path.starts_with('/') || path.starts_with('\\'))
			path.remove_prefix(1);
		for (;;)
		{
			const size_t separator = path.find_first_of("/\\");
			const auto component = path.substr(0, separator);
			if (component.empty() || component == "." || component == ".." ||
				std::any_of(component.begin(), component.end(), [](char c) { return c < ' ' || c == ':'; }))
				return false;
			if (separator == std::string_view::npos)
				return true;
			path.remove_prefix(separator + 1);
		}
	}

	bool Register(const std::string& path, Error* error)
	{
		Catalog catalog;
		if (!Input().empty() || !ReadPrivateFile(path, catalog.state))
		{
			Error::SetString(error, "Expected one bounded regular checkpoint in a private directory.");
			return false;
		}
		auto& exe = catalog.executable;
		exe.path = VMManager::GetDiscELF();
		exe.crc = VMManager::GetDiscCRC();
		if (!Internal::DiscPath(exe.path) || !exe.crc || !VMManager::Internal::GetELFOverride().empty())
		{
			Error::SetString(error, "A mounted disc with a boot executable is required.");
			return false;
		}
		if (!SaveState_ValidateCheckpoint(catalog.state, exe.path, exe.crc, error))
			return false;
		IsoReader disc;
		ElfObject elf;
		if (!disc.Open(error) || !cdvdLoadDiscElf(&elf, disc, exe.path, false, error) ||
			elf.GetCRC() != exe.crc || !InspectExecutable(elf, catalog))
		{
			Error::SetString(error, "Invalid or changed disc executable.");
			return false;
		}
		exe.digest = SHA256Digest::HashHex(elf.GetData().data(), elf.GetData().size());
		catalog.digest = SHA256Digest::HashHex(catalog.state.data(), catalog.state.size());
		s_catalog = std::move(catalog);
		return true;
	}

	std::string_view Input()
	{
		return s_catalog.digest;
	}

	const Internal::Executable* Internal::ApprovedExecutable()
	{
		return Input().empty() ? nullptr : &s_catalog.executable;
	}

	std::span<const u8> Internal::Bytes()
	{
		return s_catalog.state;
	}

	std::pair<u32, u32> TextRange()
	{
		const auto& exe = s_catalog.executable;
		const auto [base, size] = exe.text;
		if (!size || !VMManager::Internal::HasBootedELF() || VMManager::GetCurrentCRC() != exe.crc ||
			VMManager::GetCurrentELF() != exe.path || !eeMem || !vtlb_private::vtlbdata.vmap ||
			static_cast<u64>(base) + size > Ps2MemSize::ExposedRam)
			return {};
		for (u32 page = base & ~vtlb_private::VTLB_PAGE_MASK; page < base + size; page += vtlb_private::VTLB_PAGE_SIZE)
		{
			const auto entry = vtlb_private::vtlbdata.vmap[page >> vtlb_private::VTLB_PAGE_BITS];
			if (entry.isHandler(page) || entry.assumePtr(page) != reinterpret_cast<uptr>(eeMem->Main + page))
				return {};
		}
		return exe.text;
	}

	bool IsOriginalCode(u32 address, u32 size)
	{
		const auto [base, extent] = TextRange();
		return size && !(address % 4) && !(size % 4) && size <= extent && address >= base &&
		       address - base <= extent - size &&
		       std::memcmp(eeMem->Main + address, s_catalog.code.data() + (address - base), size) == 0;
	}
} // namespace PineDebug::Checkpoint
