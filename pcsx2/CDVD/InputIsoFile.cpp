// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "CDVD/BlockdumpFileReader.h"
#include "CDVD/ChdFileReader.h"
#include "CDVD/CsoFileReader.h"
#include "CDVD/FlatFileReader.h"
#include "CDVD/GzippedFileReader.h"
#include "CDVD/IsoFileFormats.h"
#include "Config.h"
#include "Host.h"

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/StringUtil.h"

#include "fmt/format.h"

#include <filesystem>

static const char* nameFromType(int type)
{
	switch (type)
	{
		case ISOTYPE_CD:
			return "CD";
		case ISOTYPE_DVD:
			return "DVD";
		case ISOTYPE_AUDIO:
			return "Audio CD";
		case ISOTYPE_DVDDL:
			return "DVD9 (dual-layer)";
		case ISOTYPE_ILLEGAL:
			return "Illegal media";
		default:
			return "Unknown or corrupt";
	}
}

static std::unique_ptr<ThreadedFileReader> GetFileReader(const std::string& path)
{
	const std::string_view extension = Path::GetExtension(path);

	if (StringUtil::compareNoCase(extension, "chd"))
		return std::make_unique<ChdFileReader>();

	if (StringUtil::compareNoCase(extension, "cso") || StringUtil::compareNoCase(extension, "zso"))
		return std::make_unique<CsoFileReader>();

	if (StringUtil::compareNoCase(extension, "gz"))
		return std::make_unique<GzippedFileReader>();

	if (StringUtil::compareNoCase(extension, "dump"))
		return std::make_unique<BlockdumpFileReader>();

	return std::make_unique<FlatFileReader>();
}

// How long a sector's first FinishRead3() waits for the host. Storage that keeps up answers within it, so the drive's
// timing there does not depend on the host. It is short against a frame, and a late read costs it once.
static constexpr u32 READ_GRACE_MS = 2;
static constexpr u32 WAIT_FOREVER = UINT32_MAX;

int InputIsoFile::ReadSync(u8* dst, uint lsn)
{
	if (lsn >= m_blocks)
	{
		ERROR_LOG("isoFile error: Block index is past the end of file! ({} >= {}).", lsn, m_blocks);
		return -1;
	}

	// The reader holds one request: a read in flight would be lost under this one.
	if (m_read_inprogress)
		CollectRead(WAIT_FOREVER);

	return m_reader->ReadSync(dst + m_blockofs, lsn, 1);
}

void InputIsoFile::StartRead(uint lsn)
{
	m_read_lsn = lsn;
	m_reader->BeginRead(m_readbuffer, lsn, 1);
	m_read_inprogress = true;
}

// True when no host read is in flight any more. A failed one leaves m_read_lsn at -1.
bool InputIsoFile::CollectRead(u32 timeout_ms)
{
	if (timeout_ms != WAIT_FOREVER && !m_reader->WaitForRead(timeout_ms))
		return false;

	if (m_reader->FinishRead() <= 0)
		m_read_lsn = -1;
	m_read_inprogress = false;
	return true;
}

void InputIsoFile::BeginRead2(uint lsn)
{
	m_current_lsn = lsn;
	m_read_waited = false;

	if (lsn >= m_blocks)
	{
		// While this usually indicates that the ISO is corrupted, some games do attempt
		// to read past the end of the disc, so don't error here.
		ERROR_LOG("isoFile error: Block index is past the end of file! ({} >= {}).", lsn, m_blocks);
		return;
	}

	// The host may still be writing an earlier sector to m_readbuffer. FinishRead3() starts this one after it.
	if (m_read_inprogress && !CollectRead(0))
		return;

	// same sector?
	if (lsn == m_read_lsn)
		return;

	StartRead(lsn);
}

int InputIsoFile::FinishRead3(u8* dst, uint mode)
{
	// Do nothing for out of bounds disc sector reads. It prevents some games
	// from hanging (All-Star Baseball 2005, Hello Kitty: Roller Rescue,
	// Hot Wheels: Beat That! (NTSC), Ratchet & Clank 3 (PAL),
	// Test Drive: Eve of Destruction, etc.).
	if (m_current_lsn >= m_blocks)
		return 0;

	const u32 timeout_ms = m_read_waited ? 0 : READ_GRACE_MS;
	m_read_waited = true;

	if (m_read_inprogress)
	{
		const bool superseded = (m_read_lsn != m_current_lsn);
		if (!CollectRead(timeout_ms))
			return -2;
		if (superseded)
		{
			StartRead(m_current_lsn);
			if (!CollectRead(timeout_ms))
				return -2;
		}
	}

	if (m_read_lsn != m_current_lsn)
		return -1;

	int _offset = 0;
	int length = 0;

	switch (mode)
	{
		case CDVD_MODE_2352:
			_offset = 0;
			length = 2352;
			break;
		case CDVD_MODE_2340:
			_offset = 12;
			length = 2340;
			break;
		case CDVD_MODE_2328:
			_offset = 24;
			length = 2328;
			break;
		case CDVD_MODE_2048:
			_offset = 24;
			length = 2048;
			break;
	}

	int end1 = m_blockofs + m_blocksize;
	int end2 = _offset + length;
	int end = std::min(end1, end2);

	int diff = m_blockofs - _offset;
	int ndiff = 0;
	if (diff > 0)
	{
		std::memset(dst, 0, diff);
		_offset = m_blockofs;
	}
	else
	{
		ndiff = -diff;
		diff = 0;
	}

	length = end - _offset;

	std::memcpy(dst + diff, m_readbuffer + ndiff, length);

	if (m_type == ISOTYPE_CD && diff >= 12)
	{
		lsn_to_msf(dst + diff - 12, m_current_lsn);
		dst[diff - 9] = 2;
	}

	return 0;
}

InputIsoFile::InputIsoFile()
{
	_init();
}

InputIsoFile::~InputIsoFile()
{
	Close();
}

void InputIsoFile::_init()
{
	m_type = ISOTYPE_ILLEGAL;
	m_flags = 0;

	m_offset = 0;
	m_blockofs = 0;
	m_blocksize = 0;
	m_blocks = 0;

	m_read_inprogress = false;
	m_read_waited = false;
	m_current_lsn = -1;
	m_read_lsn = -1;
	m_reader.reset();
}

#ifndef __ANDROID__
static std::string_view NextCueWord(std::string_view& line)
{
	const std::string_view word = line.substr(0, line.find_first_of(" \t"));
	line = StringUtil::StripWhitespace(line.substr(word.size()));
	return word;
}

// Only accept one data track starting at sector zero. The flat reader has no
// track table and cannot reproduce gaps, audio tracks or multiple files.
static u32 ParseCue(std::string_view text, std::string_view& name)
{
	if (text.starts_with("\xef\xbb\xbf"))
		text.remove_prefix(3);
	if (text.find('\0') != std::string_view::npos)
		return 0;

	u32 size = 0;
	bool indexed = false;
	for (std::string_view line : StringUtil::SplitString(text, '\n'))
	{
		const auto command = NextCueWord(line);
		if (StringUtil::compareNoCase(command, "REM"))
			continue;
		if (StringUtil::compareNoCase(command, "FILE") && name.empty())
		{
			if (line.starts_with('"'))
			{
				const size_t end = line.find('"', 1);
				if (end == std::string_view::npos || line.find_first_of(" \t", end + 1) != end + 1)
					return 0;
				name = line.substr(1, end - 1);
				line = StringUtil::StripWhitespace(line.substr(end + 1));
			}
			else
				name = NextCueWord(line);

			if (!StringUtil::compareNoCase(line, "BINARY") || name.find_first_of("/\\:\"") != std::string_view::npos ||
				(!StringUtil::EndsWithNoCase(name, ".bin") && !StringUtil::EndsWithNoCase(name, ".iso")))
				return 0;
		}
		else if (StringUtil::compareNoCase(command, "TRACK") && !name.empty() && !size && NextCueWord(line) == "01")
		{
			if (StringUtil::compareNoCase(line, "MODE2/2352"))
				size = 2352;
			else if (StringUtil::compareNoCase(line, "MODE1/2048"))
				size = 2048;
			else
				return 0;
		}
		else if (StringUtil::compareNoCase(command, "INDEX") && size && !indexed &&
			NextCueWord(line) == "01" && line == "00:00:00")
			indexed = true;
		else
			return 0;
	}
	return indexed ? size : 0;
}

static std::string ResolveCue(const std::string& path, u32& sector_size)
{
	namespace fs = std::filesystem;
	std::error_code ec;
	const fs::path cue(std::u8string_view(reinterpret_cast<const char8_t*>(path.data()), path.size()));
	if (!fs::is_regular_file(fs::symlink_status(cue, ec)))
		return {};

	auto file = FileSystem::OpenManagedCFile(path.c_str(), "rb");
	if (!file)
		return {};
	std::string text(65537, '\0');
	const size_t length = std::fread(text.data(), 1, text.size(), file.get());
	if (length == text.size() || std::ferror(file.get()))
		return {};
	text.resize(length);
	std::string_view name;
	sector_size = ParseCue(text, name);
	if (!sector_size)
		return {};

	// An exact reference also works in large or non-listable directories.
#ifdef _WIN32
	if (StringUtil::WideStringToUTF8String(StringUtil::UTF8StringToWideString(name)) != name)
		return {};
#endif
	const fs::path directory = cue.has_parent_path() ? cue.parent_path() : fs::path(".");
	fs::path image = directory / std::u8string_view(reinterpret_cast<const char8_t*>(name.data()), name.size());
	auto status = fs::symlink_status(image, ec);
	std::string match(name);
	if (status.type() == fs::file_type::not_found)
	{
		// Require a unique case-insensitive match across the whole directory.
		match.clear();
		u32 count = 0;
		for (fs::directory_iterator it(directory, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
		{
			if (++count > 4096)
				return {};
			const auto bytes = it->path().filename().u8string();
			const std::string_view candidate(reinterpret_cast<const char*>(bytes.data()), bytes.size());
			if (!StringUtil::compareNoCase(candidate, name))
				continue;
			if (!match.empty())
				return {};
			image = it->path();
			match = candidate;
		}
		if (ec || match.empty())
			return {};
		status = fs::symlink_status(image, ec);
	}
	if (!fs::is_regular_file(status))
		return {};
	const auto length_bytes = fs::file_size(image, ec);
	if (ec || length_bytes < 17 * sector_size || length_bytes % sector_size)
		return {};
	return Path::ChangeFileName(path, match);
}
#endif

bool InputIsoFile::Open(std::string srcfile, Error* error, bool background)
{
	Close();
	m_filename = std::move(srcfile);
	u32 cue_size = 0;
#ifndef __ANDROID__
	if (StringUtil::EndsWithNoCase(m_filename, ".cue"))
	{
		srcfile = ResolveCue(m_filename, cue_size);
		if (srcfile.empty())
		{
			Error::SetStringView(error, "Cue sheet requires one matching sibling BIN or ISO data track starting at sector zero.");
			return false;
		}
	}
#endif
	const std::string& image = cue_size ? srcfile : m_filename;
	m_reader = GetFileReader(image);
	if (background)
		m_reader->RunInBackground();
	if (!m_reader->Open(image, error))
	{
		m_reader.reset();
		return false;
	}

	return IdentifyImage(cue_size, error);
}

bool InputIsoFile::Open(std::unique_ptr<ThreadedFileReader> reader, std::string image, Error* error)
{
	Close();
	m_filename = std::move(image);
	m_reader = std::move(reader);
	if (!m_reader->Open(m_filename, error))
	{
		m_reader.reset();
		return false;
	}
	return IdentifyImage(0, error);
}

bool InputIsoFile::IdentifyImage(u32 cue_size, Error* error)
{
	if (cue_size)
	{
		m_reader->SetBlockSize(cue_size);
		m_blocks = m_reader->GetBlockCount();
	}
	if (cue_size ? (m_blocks < 17 || !tryIsoType(cue_size, 0, cue_size == 2048 ? 24 : 0)) : !Detect())
	{
		Error::SetString(error, fmt::format("Unable to identify the ISO image type for '{}'", Path::GetDisplayFileName(m_filename)),
			Error::Type::UnrecognizedFormat);
		Close();
		return false;
	}

	m_blocks = m_reader->GetBlockCount();

	Console.WriteLn(Color_StrongBlue, "isoFile open ok: %s", m_filename.c_str());

	Console.WriteLn("  Image type  = %s", nameFromType(m_type));
	//Console.WriteLn("  Fileparts   = %u", m_numparts); // Pointless print, it's 1 unless it says otherwise above
	DevCon.WriteLn("  blocks      = %u", m_blocks);
	DevCon.WriteLn("  offset      = %d", m_offset);
	DevCon.WriteLn("  blocksize   = %u", m_blocksize);
	DevCon.WriteLn("  blockoffset = %d", m_blockofs);

	return true;
}

bool InputIsoFile::Precache(ProgressCallback* progress, Error* error)
{
	return m_reader->Precache(progress, error);
}

void InputIsoFile::Close()
{
	if (m_reader)
	{
		m_reader->Close();
		m_reader.reset();
	}

	_init();
}

bool InputIsoFile::IsOpened() const
{
	return m_reader != nullptr;
}

bool InputIsoFile::tryIsoType(u32 size, u32 offset, u32 blockofs)
{
	u8 buf[2456];

	m_blocksize = size;
	m_offset = offset;
	m_blockofs = blockofs;

	m_reader->SetDataOffset(offset);
	m_reader->SetBlockSize(size);

	if (ReadSync(buf, 16) <= 0) // an image that ends before it gives 0 bytes
		return false;

	if (strncmp((char*)(buf + 25), "CD001", 5)) // Not ISO 9660 compliant
		return false;

	m_type = (*(u16*)(buf + 190) == 2048) ? ISOTYPE_CD : ISOTYPE_DVD;

	return true; // We can deal with this.
}

// based on florin's CDVDbin detection code :)
// Parameter:
//
//
// Returns true if the image is valid/known/supported, or false if not (type == ISOTYPE_ILLEGAL).
bool InputIsoFile::Detect(bool readType)
{
	m_type = ISOTYPE_ILLEGAL;

	// First sanity check: no sane CD image has less than 16 sectors, since that's what
	// we need simply to contain a TOC.  So if the file size is not large enough to
	// accommodate that, it is NOT a CD image --->

	int sectors = m_reader->GetBlockCount();

	if (sectors < 17)
		return false;

	m_blocks = 17;

	if (tryIsoType(2048, 0, 24))
		return true; // ISO 2048
	if (tryIsoType(2336, 0, 16))
		return true; // RAW 2336
	if (tryIsoType(2352, 0, 0))
		return true; // RAW 2352
	if (tryIsoType(2448, 0, 0))
		return true; // RAWQ 2448

	if (tryIsoType(2048, 150 * 2048, 24))
		return true; // NERO ISO 2048
	if (tryIsoType(2352, 150 * 2048, 0))
		return true; // NERO RAW 2352
	if (tryIsoType(2448, 150 * 2048, 0))
		return true; // NERO RAWQ 2448

	m_offset = 0;
	m_blocksize = CD_FRAMESIZE_RAW;
	m_blockofs = 0;
	m_type = ISOTYPE_AUDIO;

	m_reader->SetDataOffset(m_offset);
	m_reader->SetBlockSize(m_blocksize);

	//BUG: This also detects a memory-card-file as a valid Audio-CD ISO... -avih
	return true;
}
