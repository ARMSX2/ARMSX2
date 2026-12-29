// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "CDVD/CDVD.h"
#include "CDVD/ThreadedFileReader.h"
#include <memory>
#include <string>
#include <vector>

class Error;
class ProgressCallback;

enum isoType
{
	ISOTYPE_ILLEGAL = 0,
	ISOTYPE_CD,
	ISOTYPE_DVD,
	ISOTYPE_AUDIO,
	ISOTYPE_DVDDL
};

static constexpr int CD_FRAMESIZE_RAW = 2448;

// --------------------------------------------------------------------------------------
//  isoFile
// --------------------------------------------------------------------------------------
class InputIsoFile final
{
	DeclareNoncopyableObject(InputIsoFile);

protected:
	std::string m_filename;
	std::unique_ptr<ThreadedFileReader> m_reader;

	u32 m_current_lsn;

	isoType m_type;
	u32 m_flags;

	s32 m_offset;
	s32 m_blockofs;
	u32 m_blocksize;

	// total number of blocks in the ISO image (including all parts)
	u32 m_blocks;

	// The host read in flight, or the last one finished, is of m_read_lsn, into m_readbuffer. The sector asked for is
	// m_current_lsn: they differ when a new sector was asked for before the host finished the one before.
	bool m_read_inprogress;
	bool m_read_waited; // this request has had its READ_GRACE_MS
	uint m_read_lsn;
	u8 m_readbuffer[CD_FRAMESIZE_RAW];

public:
	InputIsoFile();
	~InputIsoFile();

	bool IsOpened() const;

	isoType GetType() const noexcept { return m_type; }
	uint GetBlockCount() const noexcept { return m_blocks; }
	int GetBlockOffset() const  noexcept { return m_blockofs; }
	/// The bytes of the image before its first sector.
	int GetDataOffset() const noexcept { return m_offset; }
	u32 GetBlockSize() const noexcept { return m_blocksize; }

	const std::string& GetFilename() const
	{
		return m_filename;
	}

	/// `background` is for a reader that nothing in the game waits for (ThreadedFileReader::RunInBackground).
	bool Open(std::string srcfile, Error* error, bool background = false);
	/// Opens `image` with the given reader instead of the one its extension names.
	bool Open(std::unique_ptr<ThreadedFileReader> reader, std::string image, Error* error);
	bool Precache(ProgressCallback* progress, Error* error);
	void Close();
	bool Detect(bool readType = true);

	int ReadSync(u8* dst, uint lsn);

	void BeginRead2(uint lsn);
	/// 0 when the sector is in `dest`, -1 on a read error, -2 while the host is still reading it. The first call for a
	/// sector waits a moment for the host; later ones only look.
	int FinishRead3(u8* dest, uint mode);

protected:
	void _init();

	void StartRead(uint lsn);
	bool CollectRead(u32 timeout_ms);
	bool IdentifyImage(u32 cue_size, Error* error);

	bool tryIsoType(u32 size, u32 offset, u32 blockofs);
	void FindParts();
};

/// The sector where the second layer of a dual-layer disc starts. -1 when there is none, -2 when a sector that would tell
/// cannot be read.
s32 SearchLayer1Start(InputIsoFile& image);

class OutputIsoFile final
{
	DeclareNoncopyableObject(OutputIsoFile);

protected:
	std::string m_filename;

	u32 m_version;

	s32 m_offset;
	s32 m_blockofs;
	u32 m_blocksize;

	// total number of blocks in the ISO image (including all parts)
	u32 m_blocks;

	// dtable is used when reading blockdumps
	std::vector<u32> m_dtable;

	std::FILE* m_outstream = nullptr;

public:
	OutputIsoFile();
	~OutputIsoFile();

	bool IsOpened() const;
	u32 GetBlockSize() const;

	const std::string& GetFilename() const noexcept
	{
		return m_filename;
	}

	bool Create(std::string filename, int mode);
	void Close();

	void WriteHeader(int blockofs, uint blocksize, uint blocks);

	void WriteSector(const u8* src, uint lsn);

protected:
	void _init();

	void WriteBuffer(const void* src, size_t size);

	template <typename T>
	void WriteValue(const T& data)
	{
		WriteBuffer(&data, sizeof(data));
	}
};
