// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "CDVD/CsoFileReader.h"

#include "common/Assertions.h"
#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Error.h"
#include "common/ProgressCallback.h"
#include "common/StringUtil.h"

#include "fmt/format.h"
#include "lz4.h"

#include <algorithm>
#include <zlib.h>

// Implementation of CSO compressed ISO reading, based on:
// https://github.com/unknownbrackets/maxcso/blob/master/README_CSO.md
struct CsoHeader
{
	u8 magic[4];
	u32 header_size;
	u64 total_bytes;
	u32 frame_size;
	u8 ver;
	u8 align;
	u8 reserved[2];
};

static const u32 CSO_READ_BUFFER_SIZE = 256 * 1024;

// 64 MB is the longest frame that is opened, and the longest gap that the alignment of the index may leave between two
// frames. The buffer for reading a frame has room for both.
static constexpr u32 CSO_MAX_FRAME_SHIFT = 26;

// A sector number on a DVD has 24 bits.
static constexpr u64 CSO_MAX_TOTAL_BYTES = (1 << 24) * u64{2048};

CsoFileReader::CsoFileReader() = default;

CsoFileReader::~CsoFileReader()
{
	pxAssert(!m_src);
}

bool CsoFileReader::ValidateHeader(const CsoHeader& hdr, s64 file_size, Error* error)
{
	if ((hdr.magic[0] != 'C' && hdr.magic[0] != 'Z') || hdr.magic[1] != 'I' || hdr.magic[2] != 'S' || hdr.magic[3] != 'O')
	{
		// Invalid magic, definitely a bad file.
		Error::SetString(error, "File is not a CSO or ZSO.");
		return false;
	}
	if (hdr.ver > 1)
	{
		Error::SetString(error, "Only CSOv1 files are supported.");
		return false;
	}
	if ((hdr.frame_size & (hdr.frame_size - 1)) != 0)
	{
		Error::SetString(error, "CSO frame size must be a power of two.");
		return false;
	}
	if (hdr.frame_size < 2048)
	{
		Error::SetString(error, "CSO frame size must be at least one sector.");
		return false;
	}
	if (hdr.frame_size > (1u << CSO_MAX_FRAME_SHIFT) || hdr.align > CSO_MAX_FRAME_SHIFT)
	{
		Error::SetString(error, "The frame size or the alignment in the CSO header is too large.");
		return false;
	}

	// The index has an entry for every frame and one for the end of the last.
	const u64 num_frames = hdr.total_bytes / hdr.frame_size + (hdr.total_bytes % hdr.frame_size != 0);
	if (hdr.total_bytes > CSO_MAX_TOTAL_BYTES || file_size < static_cast<s64>(sizeof(hdr) + (num_frames + 1) * sizeof(u32)))
	{
		Error::SetString(error, "The image size in the CSO header does not fit the file.");
		return false;
	}

	// All checks passed, this is a good CSO header.
	return true;
}

bool CsoFileReader::Open2(std::string filename, Error* error)
{
	Close2();
	m_filename = std::move(filename);
	m_src = FileSystem::OpenCFile(m_filename.c_str(), "rb", error);

	bool success = false;
	if (m_src && ReadFileHeader(error) && InitializeBuffers(error))
	{
		success = true;
	}

	if (!success)
	{
		Close2();
		return false;
	}
	return true;
}

bool CsoFileReader::Precache2(ProgressCallback* progress, Error* error)
{
	if (!m_src)
		return false;

	const s64 size = FileSystem::FSize64(m_src);
	if (size < 0 || !CDVDPrecache::CheckSize(static_cast<u64>(size), error))
		return false;

	progress->SetProgressRange(100);
	m_file_cache = CDVDPrecache::ReadFile(m_src, static_cast<u64>(size), progress, 0, static_cast<u64>(size), error);
	if (!m_file_cache)
		return false;
	m_file_cache_size = static_cast<size_t>(size);

	m_readBuffer.reset();
	std::fclose(m_src);
	m_src = nullptr;
	return true;
}

bool CsoFileReader::ReadFileHeader(Error* error)
{
	CsoHeader hdr;

	if (FileSystem::FSeek64(m_src, m_dataoffset, SEEK_SET) != 0 || std::fread(&hdr, 1, sizeof(hdr), m_src) != sizeof(hdr))
	{
		Error::SetString(error, "Failed to read CSO file header.");
		return false;
	}

	if (!ValidateHeader(hdr, FileSystem::FSize64(m_src) - m_dataoffset, error))
		return false;

	m_frameSize = hdr.frame_size;
	// Determine the translation from bytes to frame.
	m_frameShift = 0;
	for (u32 i = m_frameSize; i > 1; i >>= 1)
	{
		++m_frameShift;
	}

	// This is the index alignment (index values need shifting by this amount.)
	m_indexShift = hdr.align;
	m_totalSize = hdr.total_bytes;

	// Check compression method (ZSO=lz4)
	m_uselz4 = hdr.magic[0] == 'Z';

	return true;
}

bool CsoFileReader::InitializeBuffers(Error* error)
{
	// Round up, since part of a frame requires a full frame.
	u32 numFrames = (u32)((m_totalSize + m_frameSize - 1) / m_frameSize);

	// A frame that does not get smaller grows by no more than this with either codec.
	// We might read a bit of alignment too, so be prepared.
	m_readBufferSize = std::max<u32>(LZ4_COMPRESSBOUND(m_frameSize) + (1 << m_indexShift), CSO_READ_BUFFER_SIZE);
	m_readBuffer = std::make_unique<u8[]>(m_readBufferSize);

	const u32 indexSize = numFrames + 1;
	m_index = std::make_unique<u32[]>(indexSize);
	if (fread(m_index.get(), sizeof(u32), indexSize, m_src) != indexSize)
	{
		Error::SetString(error, "Unable to read index data from CSO.");
		return false;
	}

	// initialize zlib if not a ZSO
	if (!m_uselz4)
	{
		if (inflateInit2(&m_z_stream, -15) != Z_OK)
		{
			Error::SetString(error, "Unable to initialize zlib for CSO decompression.");
			return false;
		}
	}

	return true;
}

void CsoFileReader::Close2()
{
	m_filename.clear();

	if (m_src)
	{
		fclose(m_src);
		m_src = nullptr;
	}
	if (m_file_cache)
		m_file_cache.reset();
	if (!m_uselz4)
		inflateEnd(&m_z_stream);

	m_readBuffer.reset();
	m_index.reset();
}

u32 CsoFileReader::GetBlockCount() const
{
	return static_cast<u32>((m_totalSize - m_dataoffset) / m_blocksize);
}

u32 CsoFileReader::GetFrameLength(u64 frame) const
{
	return static_cast<u32>(std::min<u64>(m_totalSize - (frame << m_frameShift), m_frameSize));
}

ThreadedFileReader::Chunk CsoFileReader::ChunkForOffset(u64 offset)
{
	Chunk chunk = {0};
	if (offset >= m_totalSize)
	{
		chunk.chunkID = -1;
	}
	else
	{
		chunk.chunkID = offset >> m_frameShift;
		chunk.length = GetFrameLength(chunk.chunkID);
		chunk.offset = chunk.chunkID << m_frameShift;
	}
	return chunk;
}

int CsoFileReader::ReadChunk(void* dst, s64 chunkID)
{
	if (chunkID < 0)
		return -1;

	const u32 frame = chunkID;
	const u32 frameLength = GetFrameLength(frame);

	// Grab the index data for the frame we're about to read.
	const bool compressed = (m_index[frame + 0] & 0x80000000) == 0;
	const u32 index0 = m_index[frame + 0] & 0x7FFFFFFF;
	const u32 index1 = m_index[frame + 1] & 0x7FFFFFFF;

	// Calculate where the compressed payload is (if compressed.)
	const u64 frameRawPos = (u64)index0 << m_indexShift;
	// A damaged index can give any length. No frame needs more than the buffer holds.
	const u64 frameRawSize = std::min<u64>((u64)(index1 - index0) << m_indexShift, m_readBufferSize);

	if (!compressed)
	{
		if (m_file_cache)
		{
			if (frameRawPos >= m_file_cache_size)
				return 0;

			const size_t read_count = std::min<size_t>(m_file_cache_size - frameRawPos, frameLength);
			std::memcpy(dst, &m_file_cache[frameRawPos], read_count);
			return static_cast<int>(read_count);
		}

		// Just read directly, easy.
		if (FileSystem::FSeek64(m_src, frameRawPos, SEEK_SET) != 0)
		{
			if (IsNewFailure(chunkID))
				Console.Error("Unable to seek to uncompressed CSO data.");
			return 0;
		}
		return fread(dst, 1, frameLength, m_src);
	}
	else
	{
		// This might be less bytes than frameRawSize in case of padding on the last frame.
		// This is because the index positions must be aligned.
		u32 readRawBytes;
		u8* readBuffer;
		if (m_file_cache)
		{
			if (frameRawPos >= m_file_cache_size)
				return 0;

			readRawBytes = static_cast<u32>(std::min<size_t>(m_file_cache_size - frameRawPos, frameRawSize));
			readBuffer = &m_file_cache[frameRawPos];
		}
		else
		{
			if (FileSystem::FSeek64(m_src, frameRawPos, SEEK_SET) != 0)
			{
				if (IsNewFailure(chunkID))
					Console.Error("Unable to seek to compressed CSO data.");
				return 0;
			}
			readBuffer = m_readBuffer.get();
			readRawBytes = fread(m_readBuffer.get(), 1, frameRawSize, m_src);
		}

		bool success = false;

		if (m_uselz4)
		{
			const int src_size = static_cast<int>(readRawBytes);
			const int dst_size = static_cast<int>(frameLength);
			const char* src_buf = reinterpret_cast<const char*>(readBuffer);
			char* dst_buf = static_cast<char*>(dst);
			
			const int res = LZ4_decompress_safe_partial(src_buf, dst_buf, src_size, dst_size, dst_size);
			success = (res == dst_size);
		}
		else
		{
			m_z_stream.next_in = readBuffer;
			m_z_stream.avail_in = readRawBytes;
			m_z_stream.next_out = static_cast<Bytef*>(dst);
			m_z_stream.avail_out = frameLength;

			// A last frame that was filled up to a whole one has more to give when the image ends: Z_BUF_ERROR.
			const int status = inflate(&m_z_stream, Z_FINISH);
			success = (status == Z_STREAM_END || (status == Z_BUF_ERROR && frameLength < m_frameSize)) &&
					  m_z_stream.total_out == frameLength;
		}

		if (!success && IsNewFailure(chunkID))
			Console.Error(fmt::format("Unable to decompress CSO frame using {}", (m_uselz4)? "lz4":"zlib"));
		
		if (!m_uselz4)
			inflateReset(&m_z_stream);

		return success ? frameLength : 0;
	}
}
