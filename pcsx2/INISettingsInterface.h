// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "common/SettingsInterface.h"

// being a pain here...
#ifdef _WIN32
#include "common/RedtapeWindows.h"
#endif
#include "SimpleIni.h"

class INISettingsInterface final : public SettingsInterface
{
public:
	INISettingsInterface(std::string filename);
	~INISettingsInterface() override;

	const std::string& GetFileName() const { return m_filename; }
	bool IsDirty() const { return m_dirty; }

	// A file that is there, or can be there on a card that was taken out, and cannot be read is not replaced: saving fails
	// until it has been read, as it would write over settings that are not known here. Clear() gives them up.

	bool Load();
#ifndef _WIN32
	// Read a fresh edit transaction. Only Save() commits it. True when there is no file.
	bool LoadForEdit();
#endif
	// For an owner that keeps these settings while others write the file: takes over what the file holds now. When there is
	// no file, or it cannot be read (false), nothing changes. From here on only Save() writes the file, not the destructor.
	// When the file could not be read so far and is not there now, that is false too: it can have had another name.
	bool Reload();

	// The last try to read the file failed, so that these settings are not what it holds.
	bool IsFileUnread() const { return m_file_unread; }
	bool Save(Error* error = nullptr) override;
	// Saves without the empty sections, or deletes the file when no setting is left. False when it cannot be deleted.
	bool SaveOrDelete(Error* error = nullptr);

	// Changes here what `after` has changed since `before`. A key that is alike in the two stays as it is here.
	void ApplyChanges(const INISettingsInterface& before, const INISettingsInterface& after);

	void Clear() override;
	bool IsEmpty() override;

	bool GetIntValue(const char* section, const char* key, int* value) const override;
	bool GetUIntValue(const char* section, const char* key, uint* value) const override;
	bool GetFloatValue(const char* section, const char* key, float* value) const override;
	bool GetDoubleValue(const char* section, const char* key, double* value) const override;
	bool GetBoolValue(const char* section, const char* key, bool* value) const override;
	bool GetStringValue(const char* section, const char* key, std::string* value) const override;
	bool GetStringValue(const char* section, const char* key, SmallStringBase* value) const override;

	void SetIntValue(const char* section, const char* key, int value) override;
	void SetUIntValue(const char* section, const char* key, uint value) override;
	void SetFloatValue(const char* section, const char* key, float value) override;
	void SetDoubleValue(const char* section, const char* key, double value) override;
	void SetBoolValue(const char* section, const char* key, bool value) override;
	void SetStringValue(const char* section, const char* key, const char* value) override;
	bool ContainsValue(const char* section, const char* key) const override;
	void DeleteValue(const char* section, const char* key) override;
	void ClearSection(const char* section) override;
	void RemoveSection(const char* section) override;
	void RemoveEmptySections() override;

	std::vector<std::string> GetStringList(const char* section, const char* key) const override;
	void SetStringList(const char* section, const char* key, const std::vector<std::string>& items) override;
	bool RemoveFromStringList(const char* section, const char* key, const char* item) override;
	bool AddToStringList(const char* section, const char* key, const char* item) override;

	std::vector<std::pair<std::string, std::string>> GetKeyValueList(const char* section) const override;
	void SetKeyValueList(const char* section, const std::vector<std::pair<std::string, std::string>>& items) override;

#ifdef ENABLE_KOTLIN_UI
	std::vector<std::string> GetSectionNames() const;
#endif

	// default parameter overloads
	using SettingsInterface::GetBoolValue;
	using SettingsInterface::GetDoubleValue;
	using SettingsInterface::GetFloatValue;
	using SettingsInterface::GetIntValue;
	using SettingsInterface::GetStringValue;
	using SettingsInterface::GetUIntValue;

private:
	bool MayReplaceFile(Error* error) const;

	std::string m_filename;
	CSimpleIniA m_ini;
	bool m_dirty = false;
	bool m_save_on_destroy = true;
	bool m_file_unread = false; // the last try to read the file failed, and it is not certain that there is none
	bool m_was_level = false; // these settings have been what the file held, or it was certain that there was none
};
