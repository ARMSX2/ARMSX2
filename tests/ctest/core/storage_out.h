// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A folder whose storage is taken out while the emulator runs, and put back.

#pragma once

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

// What is left where the folder was.
enum class StorageOut
{
	Nothing,
	EmptyMountPoint, // Linux keeps the folder that a card was mounted on
	NoPermission,
};

class TakenOut
{
public:
	TakenOut(std::string folder, StorageOut how)
		: m_folder(std::move(folder))
		, m_away(m_folder + ".out")
		, m_how(how)
	{
		if (m_how == StorageOut::NoPermission)
		{
			std::filesystem::permissions(m_folder, std::filesystem::perms::none);
			return;
		}
		std::filesystem::rename(m_folder, m_away);
		if (m_how == StorageOut::EmptyMountPoint)
			std::filesystem::create_directory(m_folder);
	}
	~TakenOut() { PutBack(); }
	TakenOut(const TakenOut&) = delete;

	// Something was made where the storage was, which hides what is on it, or is left behind.
	bool SomethingWasMade() const
	{
		std::error_code ec;
		if (m_how == StorageOut::NoPermission)
			return false;
		return (m_how == StorageOut::EmptyMountPoint) ? !std::filesystem::is_empty(m_folder, ec) : std::filesystem::exists(m_folder, ec);
	}

	void PutBack()
	{
		if (m_back)
			return;
		m_back = true;
		std::error_code ec;
		if (m_how == StorageOut::NoPermission)
		{
			std::filesystem::permissions(m_folder, std::filesystem::perms::owner_all, ec);
			return;
		}
		std::filesystem::remove_all(m_folder, ec);
		std::filesystem::rename(m_away, m_folder, ec);
	}

	// The ways there are for this user: nothing is forbidden to root.
	static std::vector<StorageOut> Ways()
	{
		std::vector<StorageOut> ways = {StorageOut::Nothing, StorageOut::EmptyMountPoint};
#ifndef _WIN32
		if (geteuid() != 0)
			ways.push_back(StorageOut::NoPermission);
#endif
		return ways;
	}

private:
	std::string m_folder;
	std::string m_away;
	StorageOut m_how;
	bool m_back = false;
};

inline const char* StorageOutName(StorageOut how)
{
	return (how == StorageOut::Nothing) ? "nothing is left" : (how == StorageOut::EmptyMountPoint) ? "an empty mount point is left" : "no permission";
}
