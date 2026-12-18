// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSDumpBundle.h"

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/StringUtil.h"

#include "rapidjson/document.h"
#include "rapidjson/prettywriter.h"
#include "rapidjson/stringbuffer.h"
#include "zip.h"

namespace GSDumpBundle
{
	std::string ZipPath(const std::string& dump_base)
	{
		return dump_base + ".gs.zip";
	}

	// The dump and the screenshot are compressed already; deflating them again costs time on a
	// handheld and gains nothing.
	static bool IsAlreadyCompressed(const std::string_view name)
	{
		for (const std::string_view suffix : {".zst", ".xz", ".png", ".jpg", ".webp"})
		{
			if (StringUtil::EndsWithNoCase(name, suffix))
				return true;
		}
		return false;
	}

	bool Pack(const std::string& zip_path, const std::vector<std::string>& parts)
	{
		std::vector<const std::string*> present;
		for (const std::string& part : parts)
		{
			if (FileSystem::FileExists(part.c_str()))
				present.push_back(&part);
			else
				Console.WarningFmt("GSDump: '{}' was not written, so it is not in '{}'.", Path::GetFileName(part),
					Path::GetFileName(zip_path));
		}
		if (present.empty())
			return false;

		zip_error_t ze;
		zip_error_init(&ze);

		zip_source_t* zip_source = zip_source_file_create(zip_path.c_str(), 0, 0, &ze);
		zip_t* zf = nullptr;
		if (!zip_source || !(zf = zip_open_from_source(zip_source, ZIP_CREATE | ZIP_TRUNCATE, &ze)))
		{
			Console.ErrorFmt("GSDump: cannot create '{}': {}", zip_path, zip_error_strerror(&ze));
			if (zip_source)
				zip_source_free(zip_source);
			zip_error_fini(&ze);
			return false;
		}

		for (const std::string* part : present)
		{
			zip_source_t* source = zip_source_file_create(part->c_str(), 0, 0, &ze);
			const std::string name(Path::GetFileName(*part));
			const zip_int64_t index = source ? zip_file_add(zf, name.c_str(), source, ZIP_FL_ENC_UTF_8) : -1;
			if (index < 0)
			{
				Console.ErrorFmt("GSDump: cannot add '{}' to '{}': {}", name, zip_path,
					source ? zip_strerror(zf) : zip_error_strerror(&ze));
				if (source)
					zip_source_free(source);
				zip_discard(zf);
				zip_error_fini(&ze);
				return false;
			}

			if (IsAlreadyCompressed(name))
				zip_set_file_compression(zf, index, ZIP_CM_STORE, 0);
		}

		// The parts are read here, so this is where a full disk shows up.
		if (zip_close(zf) != 0)
		{
			Console.ErrorFmt("GSDump: cannot write '{}': {}", zip_path, zip_strerror(zf));
			zip_discard(zf);
			zip_error_fini(&ze);
			return false;
		}
		zip_error_fini(&ze);

		for (const std::string* part : present)
			FileSystem::DeleteFilePath(part->c_str());
		return true;
	}

	static void ScrubValue(rapidjson::Value& value, rapidjson::Document::AllocatorType& allocator)
	{
		if (value.IsObject())
		{
			value.RemoveMember("nodename");
			for (auto& member : value.GetObject())
				ScrubValue(member.value, allocator);
		}
		else if (value.IsArray())
		{
			for (auto& item : value.GetArray())
				ScrubValue(item, allocator);
		}
		else if (value.IsString() && value.GetStringLength() > 1 && value.GetString()[0] == '/')
		{
			const std::string name(Path::GetFileName(std::string_view(value.GetString(), value.GetStringLength())));
			value.SetString(name.c_str(), static_cast<rapidjson::SizeType>(name.size()), allocator);
		}
	}

	std::string ScrubDriverReport(const std::string& json)
	{
		rapidjson::Document document;
		document.Parse(json.c_str(), json.size());
		if (document.HasParseError() || !document.IsObject())
			return {};
		ScrubValue(document, document.GetAllocator());
		rapidjson::StringBuffer buffer;
		rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(buffer);
		document.Accept(writer);
		return std::string(buffer.GetString(), buffer.GetSize());
	}

	std::vector<std::string> Unpack(const std::string& zip_path, const std::string& dest_dir)
	{
		std::vector<std::string> written;
		zip_t* zf = zip_open(zip_path.c_str(), ZIP_RDONLY, nullptr);
		if (!zf || (!FileSystem::DirectoryExists(dest_dir.c_str()) && !FileSystem::CreateDirectoryPath(dest_dir.c_str(), true)))
		{
			Console.ErrorFmt("GSDump: cannot open '{}' to unpack it.", Path::GetFileName(zip_path));
			if (zf)
				zip_discard(zf);
			return written;
		}

		bool ok = true;
		const zip_int64_t count = zip_get_num_entries(zf, 0);
		for (zip_int64_t i = 0; ok && i < count; i++)
		{
			const char* entry_name = zip_get_name(zf, static_cast<zip_uint64_t>(i), ZIP_FL_ENC_GUESS);
			zip_stat_t st;
			const std::string name = entry_name ? std::string(Path::GetFileName(entry_name)) : std::string();
			if (name.empty() || name == "." || name == "..")
				continue; // a folder, or a name that would leave dest_dir
			if (zip_stat_index(zf, static_cast<zip_uint64_t>(i), 0, &st) != 0 || !(st.valid & ZIP_STAT_SIZE))
			{
				ok = false;
				break;
			}

			std::string data(static_cast<size_t>(st.size), '\0');
			zip_file_t* file = zip_fopen_index(zf, static_cast<zip_uint64_t>(i), 0);
			ok = file && zip_fread(file, data.data(), st.size) == static_cast<zip_int64_t>(st.size);
			if (file)
				zip_fclose(file);
			if (!ok)
				break;

			if (StringUtil::EndsWithNoCase(name, ".driver.json"))
			{
				// A report that can't be parsed can't be scrubbed, so it is left out.
				data = ScrubDriverReport(data);
				if (data.empty())
					continue;
			}
			const std::string path = Path::Combine(dest_dir, name);
			ok = FileSystem::WriteBinaryFile(path.c_str(), data.data(), data.size());
			if (ok)
				written.push_back(path);
		}
		zip_discard(zf);

		if (!ok)
		{
			Console.ErrorFmt("GSDump: cannot unpack '{}'.", Path::GetFileName(zip_path));
			for (const std::string& path : written)
				FileSystem::DeleteFilePath(path.c_str());
			written.clear();
		}
		return written;
	}
} // namespace GSDumpBundle
