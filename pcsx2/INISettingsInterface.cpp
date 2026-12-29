// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Host.h"
#include "INISettingsInterface.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/Console.h"
#include "common/StringUtil.h"

#include <algorithm>
#include <iterator>
#include <mutex>
#include <optional>

#ifdef _WIN32
#include <io.h> // _mktemp_s
#else
#include <cerrno>
#include <sys/stat.h>
#include <stdlib.h> // mktemp
#include <unistd.h>
#endif

// To prevent races between saving and loading settings, particularly with game settings,
// we only allow one ini to be parsed at any point in time.
static std::mutex s_ini_load_save_mutex;

static std::FILE* GetTemporaryFile(std::string* temporary_filename, const std::string& original_filename,
	const char* mode, Error* error)
{
	temporary_filename->clear();
	temporary_filename->reserve(original_filename.length() + 8);
	temporary_filename->append(original_filename);

#ifdef _WIN32
	temporary_filename->append(".XXXXXXX");
	const errno_t err = _mktemp_s(temporary_filename->data(), temporary_filename->length() + 1);
	if (err != 0)
	{
		Error::SetErrno(error, "_mktemp_s() failed: ", err);
		return nullptr;
	}

	return FileSystem::OpenCFile(temporary_filename->c_str(), mode, error);
#else
	temporary_filename->append(".XXXXXX");
	const int fd = mkstemp(temporary_filename->data());
	if (fd < 0)
	{
		Error::SetErrno(error, "mkstemp() failed: ", errno);
		return nullptr;
	}

	std::FILE* fp = fdopen(fd, mode);
	if (!fp)
	{
		Error::SetErrno(error, "mkstemp() failed: ", errno);
		close(fd);
		return nullptr;
	}

	return fp;
#endif
}

INISettingsInterface::INISettingsInterface(std::string filename)
	: m_filename(std::move(filename))
	, m_ini(true, true)
{
}

INISettingsInterface::~INISettingsInterface()
{
	if (m_dirty && m_save_on_destroy)
		Save();
}

bool INISettingsInterface::Load()
{
	if (m_filename.empty())
		return false;

	std::unique_lock lock(s_ini_load_save_mutex);
	SI_Error err = SI_FILE;
	auto fp = FileSystem::OpenManagedCFile(m_filename.c_str(), "rb");
	if (fp)
		err = m_ini.LoadFile(fp.get());

	// A file that was read and makes no sense may be replaced.
	const bool absent = (err == SI_FILE && FileSystem::FileIsAbsent(m_filename.c_str()));
	m_file_unread = (err == SI_FILE && !absent);
	m_was_level |= (err == SI_OK || absent);
	return (err == SI_OK);
}

#ifndef _WIN32
bool INISettingsInterface::LoadForEdit()
{
	m_save_on_destroy = false;
	if (m_filename.empty())
		return false;

	std::unique_lock lock(s_ini_load_save_mutex);
	m_file_unread = !FileSystem::FileIsAbsent(m_filename.c_str());
	m_was_level |= !m_file_unread;
	if (!m_file_unread)
		return true;

	struct stat info;
	if (lstat(m_filename.c_str(), &info) != 0)
		return false;
	if (!S_ISREG(info.st_mode) || static_cast<size_t>(info.st_size) > SI_MAX_FILE_SIZE)
		return false;

	const auto data = FileSystem::ReadFileToString(m_filename.c_str());
	if (!data || data->size() != static_cast<size_t>(info.st_size) || data->find('\0') != std::string::npos)
		return false;

	// SimpleIni silently skips broken lines. Reject them before a rewrite
	// would permanently lose keys or move them into the previous section.
	std::string_view text(*data);
	if (text.starts_with("\xef\xbb\xbf"))
		text.remove_prefix(3);
	for (std::string_view line : StringUtil::SplitString(text, '\n'))
	{
		line = StringUtil::StripWhitespace(line);
		if (line.empty() || line.front() == ';' || line.front() == '#')
			continue;
		if (line.front() == '[')
		{
			if (line.size() < 3 || line.find(']') != line.size() - 1)
				return false;
		}
		else if (const auto eq = line.find('='); eq == 0 || eq == std::string_view::npos)
		{
			return false;
		}
	}
	m_file_unread = m_ini.LoadData(data->data(), data->size()) != SI_OK;
	m_was_level |= !m_file_unread;
	return !m_file_unread;
}
#endif

bool INISettingsInterface::Reload()
{
	m_save_on_destroy = false;
	std::unique_lock lock(s_ini_load_save_mutex);
	if (FileSystem::FileIsAbsent(m_filename.c_str()))
	{
		m_file_unread = m_file_unread && !m_was_level;
		m_was_level = !m_file_unread;
		return m_was_level;
	}

	const std::optional<std::string> text = FileSystem::ReadFileToString(m_filename.c_str());

	// Parsed on the side first: a file that cannot be read must not leave this empty.
	m_file_unread = !text || CSimpleIniA(true, true).LoadData(*text) != SI_OK;
	if (m_file_unread)
		return false;

	m_ini.Reset();
	m_file_unread = m_ini.LoadData(*text) != SI_OK; // out of memory
	m_was_level = !m_file_unread;
	return m_was_level;
}

bool INISettingsInterface::MayReplaceFile(Error* error) const
{
	if (m_filename.empty())
	{
		Error::SetStringView(error, "Filename is not set.");
		return false;
	}
	const std::string folder(Path::GetDirectory(m_filename));
	if (!m_file_unread && (folder.empty() || FileSystem::DirectoryIsReadable(folder.c_str())))
		return true;

	Console.Warning("'%s' cannot be read; it stays as it is.", m_filename.c_str());
	if (error) // not from the destructor, which can run after the translations are gone
	{
		error->SetStringView(TRANSLATE_SV("INISettingsInterface",
			"The settings file cannot be read. It stays as it is, and the change was not saved. "
			"If it is on a card or drive that was taken out, put that back."));
	}
	return false;
}

bool INISettingsInterface::Save(Error* error)
{
	if (!MayReplaceFile(error))
		return false;

	std::unique_lock lock(s_ini_load_save_mutex);
	std::string temp_filename;
	std::FILE* fp = GetTemporaryFile(&temp_filename, m_filename, "wb", error);
	SI_Error err = SI_FAIL;
	if (fp)
	{
		err = m_ini.SaveFile(fp, false);
		const bool failed = std::ferror(fp) != 0;
		if (std::fclose(fp) != 0 || failed)
			err = SI_FILE;

		if (err != SI_OK)
		{
			Error::SetStringFmt(error, "INI SaveFile() failed: {}", static_cast<int>(err));

			// remove temporary file
			FileSystem::DeleteFilePath(temp_filename.c_str());
		}
		else if (!FileSystem::RenamePath(temp_filename.c_str(), m_filename.c_str(), error))
		{
			Console.Error("Failed to rename '%s' to '%s'", temp_filename.c_str(), m_filename.c_str());
			FileSystem::DeleteFilePath(temp_filename.c_str());
			return false;
		}
	}

	if (err != SI_OK)
	{
		Console.Warning("Failed to save settings to '%s'.", m_filename.c_str());
		return false;
	}

	m_dirty = false;
	m_was_level = true;
	return true;
}

bool INISettingsInterface::SaveOrDelete(Error* error)
{
	RemoveEmptySections();
	if (!IsEmpty())
		return Save(error);

	if (!MayReplaceFile(error) ||
		(FileSystem::FileExists(m_filename.c_str()) && !FileSystem::DeleteFilePath(m_filename.c_str(), error)))
	{
		return false;
	}

	m_dirty = false;
	return true;
}

void INISettingsInterface::ApplyChanges(const INISettingsInterface& before, const INISettingsInterface& after)
{
	for (const INISettingsInterface* side : {&before, &after})
	{
		std::list<CSimpleIniA::Entry> sections;
		side->m_ini.GetAllSections(sections);
		for (const CSimpleIniA::Entry& section : sections)
		{
			std::list<CSimpleIniA::Entry> keys;
			side->m_ini.GetAllKeys(section.pItem, keys);
			for (const CSimpleIniA::Entry& key : keys)
			{
				const std::vector<std::string> value = after.GetStringList(section.pItem, key.pItem);
				if (value != before.GetStringList(section.pItem, key.pItem))
					SetStringList(section.pItem, key.pItem, value); // no value deletes the key
			}
		}
	}
}

void INISettingsInterface::Clear()
{
	m_ini.Reset();
	m_file_unread = false;
}

bool INISettingsInterface::IsEmpty()
{
	return (m_ini.GetKeyCount() == 0);
}

bool INISettingsInterface::GetIntValue(const char* section, const char* key, int* value) const
{
	const char* str_value = m_ini.GetValue(section, key);
	if (!str_value)
		return false;

	std::optional<int> parsed_value = StringUtil::FromChars<int>(str_value, 10);
	if (!parsed_value.has_value())
		return false;

	*value = parsed_value.value();
	return true;
}

bool INISettingsInterface::GetUIntValue(const char* section, const char* key, uint* value) const
{
	const char* str_value = m_ini.GetValue(section, key);
	if (!str_value)
		return false;

	std::optional<uint> parsed_value = StringUtil::FromChars<uint>(str_value, 10);
	if (!parsed_value.has_value())
		return false;

	*value = parsed_value.value();
	return true;
}

bool INISettingsInterface::GetFloatValue(const char* section, const char* key, float* value) const
{
	const char* str_value = m_ini.GetValue(section, key);
	if (!str_value)
		return false;

	std::optional<float> parsed_value = StringUtil::FromChars<float>(str_value);
	if (!parsed_value.has_value())
		return false;

	*value = parsed_value.value();
	return true;
}

bool INISettingsInterface::GetDoubleValue(const char* section, const char* key, double* value) const
{
	const char* str_value = m_ini.GetValue(section, key);
	if (!str_value)
		return false;

	std::optional<double> parsed_value = StringUtil::FromChars<double>(str_value);
	if (!parsed_value.has_value())
		return false;

	*value = parsed_value.value();
	return true;
}

bool INISettingsInterface::GetBoolValue(const char* section, const char* key, bool* value) const
{
	const char* str_value = m_ini.GetValue(section, key);
	if (!str_value)
		return false;

	std::optional<bool> parsed_value = StringUtil::FromChars<bool>(str_value);
	if (!parsed_value.has_value())
		return false;

	*value = parsed_value.value();
	return true;
}

bool INISettingsInterface::GetStringValue(const char* section, const char* key, std::string* value) const
{
	const char* str_value = m_ini.GetValue(section, key);
	if (!str_value)
		return false;

	value->assign(str_value);
	return true;
}

bool INISettingsInterface::GetStringValue(const char* section, const char* key, SmallStringBase* value) const
{
	const char* str_value = m_ini.GetValue(section, key);
	if (!str_value)
		return false;

	value->assign(str_value);
	return true;
}

void INISettingsInterface::SetIntValue(const char* section, const char* key, int value)
{
	m_dirty = true;
	m_ini.SetValue(section, key, StringUtil::ToChars(value).c_str(), nullptr, true);
}

void INISettingsInterface::SetUIntValue(const char* section, const char* key, uint value)
{
	m_dirty = true;
	m_ini.SetValue(section, key, StringUtil::ToChars(value).c_str(), nullptr, true);
}

void INISettingsInterface::SetFloatValue(const char* section, const char* key, float value)
{
	m_dirty = true;
	m_ini.SetValue(section, key, StringUtil::ToChars(value).c_str(), nullptr, true);
}

void INISettingsInterface::SetDoubleValue(const char* section, const char* key, double value)
{
	m_dirty = true;
	m_ini.SetValue(section, key, StringUtil::ToChars(value).c_str(), nullptr, true);
}

void INISettingsInterface::SetBoolValue(const char* section, const char* key, bool value)
{
	m_dirty = true;
	m_ini.SetBoolValue(section, key, value, nullptr, true);
}

void INISettingsInterface::SetStringValue(const char* section, const char* key, const char* value)
{
	m_dirty = true;
	m_ini.SetValue(section, key, value, nullptr, true);
}

bool INISettingsInterface::ContainsValue(const char* section, const char* key) const
{
	return (m_ini.GetValue(section, key, nullptr) != nullptr);
}

void INISettingsInterface::DeleteValue(const char* section, const char* key)
{
	m_dirty = true;
	m_ini.Delete(section, key);
}

void INISettingsInterface::ClearSection(const char* section)
{
	m_dirty = true;
	m_ini.Delete(section, nullptr);
	m_ini.SetValue(section, nullptr, nullptr);
}

void INISettingsInterface::RemoveSection(const char* section)
{
	if (!m_ini.GetSection(section))
		return;

	m_dirty = true;
	m_ini.Delete(section, nullptr);
}

void INISettingsInterface::RemoveEmptySections()
{
	std::list<CSimpleIniA::Entry> entries;
	m_ini.GetAllSections(entries);
	for (const CSimpleIniA::Entry& entry : entries)
	{
		if (m_ini.GetSectionSize(entry.pItem) > 0)
			continue;

		m_dirty = true;
		m_ini.Delete(entry.pItem, nullptr);
	}
}

std::vector<std::string> INISettingsInterface::GetStringList(const char* section, const char* key) const
{
	std::list<CSimpleIniA::Entry> entries;
	if (!m_ini.GetAllValues(section, key, entries))
		return {};

	std::vector<std::string> ret;
	ret.reserve(entries.size());
	for (const CSimpleIniA::Entry& entry : entries)
		ret.emplace_back(entry.pItem);
	return ret;
}

void INISettingsInterface::SetStringList(const char* section, const char* key, const std::vector<std::string>& items)
{
	m_dirty = true;
	m_ini.Delete(section, key);

	for (const std::string& sv : items)
		m_ini.SetValue(section, key, sv.c_str(), nullptr, false);
}

bool INISettingsInterface::RemoveFromStringList(const char* section, const char* key, const char* item)
{
	m_dirty = true;
	return m_ini.DeleteValue(section, key, item, true);
}

bool INISettingsInterface::AddToStringList(const char* section, const char* key, const char* item)
{
	std::list<CSimpleIniA::Entry> entries;
	if (m_ini.GetAllValues(section, key, entries) &&
		std::find_if(entries.begin(), entries.end(),
			[item](const CSimpleIniA::Entry& e) { return (std::strcmp(e.pItem, item) == 0); }) != entries.end())
	{
		return false;
	}

	m_dirty = true;
	m_ini.SetValue(section, key, item, nullptr, false);
	return true;
}

#ifdef ENABLE_KOTLIN_UI
std::vector<std::string> INISettingsInterface::GetSectionNames() const
{
	std::list<CSimpleIniA::Entry> sections;
	m_ini.GetAllSections(sections);

	std::vector<std::string> names;
	for (const CSimpleIniA::Entry& section : sections)
		names.emplace_back(section.pItem);
	return names;
}
#endif

std::vector<std::pair<std::string, std::string>> INISettingsInterface::GetKeyValueList(const char* section) const
{
	using Entry = CSimpleIniA::Entry;
	using KVEntry = std::pair<const char*, Entry>;
	std::vector<KVEntry> entries;
	std::vector<std::pair<std::string, std::string>> output;
	std::list<Entry> keys;
	if (m_ini.GetAllKeys(section, keys))
	{
		std::list<Entry> values;
		for (Entry& key : keys)
		{
			if (!m_ini.GetAllValues(section, key.pItem, values)) // [[unlikely]]
			{
				Console.Error("Got no values for a key returned from GetAllKeys!");
				continue;
			}
			for (const Entry& value : values)
				entries.emplace_back(key.pItem, value);
		}
	}
	std::sort(entries.begin(), entries.end(), [](const KVEntry& a, const KVEntry& b) {
		return a.second.nOrder < b.second.nOrder;
	});
	for (const KVEntry& entry : entries)
		output.emplace_back(entry.first, entry.second.pItem);
	return output;
}

void INISettingsInterface::SetKeyValueList(const char* section, const std::vector<std::pair<std::string, std::string>>& items)
{
	m_ini.Delete(section, nullptr);
	for (const std::pair<std::string, std::string>& item : items)
		m_ini.SetValue(section, item.first.c_str(), item.second.c_str(), nullptr, false);
}
