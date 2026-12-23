// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "ThreadedFileReader.h"
#include "Host.h"
#include "Placement/PlacementApplier.h"

#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/HostSys.h"
#include "common/Path.h"
#include "common/ProgressCallback.h"
#include "common/SmallString.h"
#include "common/Threading.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <new>
#include <optional>

// Make sure buffer size is bigger than the cutoff where PCSX2 emulates a seek
// If buffers are smaller than that, we can't keep up with linear reads
static constexpr u32 MINIMUM_SIZE = 128 * 1024;

ThreadedFileReader::ThreadedFileReader()
{
	m_readThread = std::thread([](ThreadedFileReader* r){ r->Loop(); }, this);
}

ThreadedFileReader::~ThreadedFileReader()
{
	m_quit = true;
	(void)std::lock_guard<std::mutex>{m_mtx};
	m_condition.notify_one();
	m_readThread.join();
	for (auto& buffer : m_buffer)
		if (buffer.ptr)
			free(buffer.ptr);
}

size_t ThreadedFileReader::CopyBlocks(void* dst, const void* src, size_t size) const
{
	char* cdst = static_cast<char*>(dst);
	const char* csrc = static_cast<const char*>(src);
	const char* cend = csrc + size;
	if (m_internalBlockSize)
	{
		for (; csrc < cend; csrc += m_internalBlockSize, cdst += m_blocksize)
		{
			memcpy(cdst, csrc, m_blocksize);
		}
		return cdst - static_cast<char*>(dst);
	}
	else
	{
		memcpy(dst, src, size);
		return size;
	}
}

void ThreadedFileReader::Loop()
{
	// The EE thread sleeps on a read this thread has not read ahead: it runs where the EE does, not with the helpers.
	std::optional<Placement::ScopedFollower> follow(std::in_place, Placement::Thread::EE);
	Threading::SetNameOfCurrentThread("ISO Decompress");

	std::unique_lock<std::mutex> lock(m_mtx);

	while (true)
	{
		while (!m_requestSize && !m_quit)
			m_condition.wait(lock);

		if (m_quit)
			return;

		if (m_background && follow)
		{
			follow.reset();
			Placement::PlaceCallingThreadAsHelper();
		}

		u64 requestOffset;
		u32 requestSize;

		bool ok = true;
		m_running = true;

		for (;;)
		{
			void* ptr = m_requestPtr.load(std::memory_order_acquire);
			requestOffset = m_requestOffset;
			requestSize = m_requestSize;
			lock.unlock();

			if (ptr)
				ok = Decompress(ptr, requestOffset, requestSize);

			// There's a potential for a race here when doing synchronous reads. Basically, another request can come in,
			// after we release the lock, but before we store null to indicate we're finished. So, we do a compare-exchange
			// instead, to detect when this happens, and if so, reload all the inputs and try again.
			// The lock is held for it so that a waiter cannot check the pointer, miss this and only then go to sleep.
			lock.lock();
			// A failed read gives nothing, whatever part of it came from the cache. m_amtRead belongs to the request
			// in m_requestPtr, and FinishRead() reads it without the lock once that is null.
			if (ptr && !ok && m_requestPtr.load(std::memory_order_relaxed) == ptr)
				m_amtRead = -1;
			if (!m_requestPtr.compare_exchange_strong(ptr, nullptr, std::memory_order_release))
				continue;

			lock.unlock();
			m_condition.notify_one();
			break;
		}

		if (ok)
		{
			// Readahead
			Chunk chunk = ChunkForOffset(requestOffset + requestSize);
			if (chunk.chunkID >= 0)
			{
				int buffersFilled = 0;
				Buffer* buf = GetBlockPtr(chunk);
				// Cancel readahead if a new request comes in
				while (buf && !m_requestPtr.load(std::memory_order_acquire))
				{
					u32 bufsize = buf->size.load(std::memory_order_relaxed);
					chunk = ChunkForOffset(buf->offset + bufsize);
					if (chunk.chunkID < 0)
						break;
					if (buf->offset + bufsize != chunk.offset || chunk.length + bufsize > buf->cap)
					{
						buffersFilled++;
						if (buffersFilled >= 2)
							break;
						buf = GetBlockPtr(chunk);
					}
					else
					{
						int amt = ReadChunk(static_cast<char*>(buf->ptr) + bufsize, chunk.chunkID);
						if (amt <= 0)
							break;
						buf->size.store(bufsize + amt, std::memory_order_release);
					}
				}
			}
		}

		lock.lock();
		if (requestSize == m_requestSize && requestOffset == m_requestOffset && !m_requestPtr)
		{
			// If no one's added more work, mark this one as done
			m_requestSize = 0;
		}

		m_running = false;
		m_condition.notify_one(); // For things waiting on m_running == false
	}
}

ThreadedFileReader::Buffer* ThreadedFileReader::GetBlockPtr(const Chunk& block)
{
	for (int i = 0; i < static_cast<int>(std::size(m_buffer)); i++)
	{
		u32 size = m_buffer[i].size.load(std::memory_order_relaxed);
		u64 offset = m_buffer[i].offset;
		if (size && offset <= block.offset && offset + size >= block.offset + block.length)
		{
			m_nextBuffer = (i + 1) % std::size(m_buffer);
			return m_buffer + i;
		}
	}

	Buffer& buf = m_buffer[m_nextBuffer];
	{
		// This can be called from both the read thread threads in ReadSync
		// Calls from ReadSync are done with the lock already held to keep the read thread out
		// Therefore we should only lock on the read thread
		std::unique_lock<std::mutex> lock(m_mtx, std::defer_lock);
		if (std::this_thread::get_id() == m_readThread.get_id())
			lock.lock();
		u32 size = std::max(block.length, MINIMUM_SIZE);
		if (buf.cap < size)
		{
			buf.ptr = realloc(buf.ptr, size);
			buf.cap = size;
		}
		buf.size.store(0, std::memory_order_relaxed);
	}
	int size = ReadChunk(buf.ptr, block.chunkID);
	if (size > 0)
	{
		buf.offset = block.offset;
		buf.size.store(size, std::memory_order_release);
		m_nextBuffer = (m_nextBuffer + 1) % std::size(m_buffer);
		return &buf;
	}
	return nullptr;
}

bool ThreadedFileReader::Decompress(void* target, u64 begin, u32 size)
{
	char* write = static_cast<char*>(target);
	u32 remaining = size;
	u64 off = begin;
	while (remaining)
	{
		if (m_requestCancelled.load(std::memory_order_relaxed))
			return false;

		Chunk chunk = ChunkForOffset(off);
		if (chunk.chunkID < 0)
			break; // The image ends here: a short read, not a failed one.
		if (m_internalBlockSize || chunk.offset != off || chunk.length > remaining)
		{
			Buffer* buf = GetBlockPtr(chunk);
			if (!buf)
				return false;
			u32 bufoff = off - buf->offset;
			u32 bufsize = buf->size.load(std::memory_order_relaxed);
			if (bufsize <= bufoff)
				return false;
			u32 len = std::min(bufsize - bufoff, remaining);
			write += CopyBlocks(write, static_cast<char*>(buf->ptr) + bufoff, len);
			remaining -= len;
			off += len;
		}
		else
		{
			int amt = ReadChunk(write, chunk.chunkID);
			if (amt < static_cast<int>(chunk.length))
				return false;
			write += chunk.length;
			remaining -= chunk.length;
			off += chunk.length;
		}
	}
	m_amtRead += write - static_cast<char*>(target);
	return true;
}

bool ThreadedFileReader::TryCachedRead(void*& buffer, u64& offset, u32& size, const std::lock_guard<std::mutex>&)
{
	// Run through twice so that if m_buffer[1] contains the first half and m_buffer[0] contains the second half it still works
	m_amtRead = 0;
	u64 end = 0;
	bool allDone = false;
	for (int i = 0; i < static_cast<int>(std::size(m_buffer) * 2); i++)
	{
		Buffer& buf = m_buffer[i % std::size(m_buffer)];
		u32 bufsize = buf.size.load(std::memory_order_acquire);
		if (!bufsize)
			continue;
		if (buf.offset <= offset && buf.offset + bufsize > offset)
		{
			u32 off = offset - buf.offset;
			u32 cpysize = std::min(size, bufsize - off);
			size_t read = CopyBlocks(buffer, static_cast<char*>(buf.ptr) + off, cpysize);
			m_amtRead += read;
			size -= cpysize;
			offset += cpysize;
			buffer = static_cast<char*>(buffer) + read;
			if (size == 0)
				end = buf.offset + bufsize;
		}
		// Do buffers contain the current and next block?
		if (end > 0 && buf.offset == end)
			allDone = true;
	}
	return allDone;
}

bool ThreadedFileReader::Precache(ProgressCallback* progress, Error* error)
{
	CancelAndWaitUntilStopped();
	progress->SetStatusText(SmallString::from_format(TRANSLATE_FS("CDVD", "Precaching {}..."), Path::GetDisplayFileName(m_filename)).c_str());
	return Precache2(progress, error);
}

bool ThreadedFileReader::Precache2(ProgressCallback* progress, Error* error)
{
	Error::SetStringView(error, TRANSLATE_SV("CDVD","Precaching is not supported for this file format."));
	return false;
}

// Free memory measured before a precache says little on Android. Android keeps background apps
// resident and closes them when the app in front needs the room, so an 8 GB phone often shows under
// 3 GB free at boot with more to be had. So the read takes the memory first, a chunk at a time, and
// judges by what is left after each chunk. While the system is making room, free memory comes back
// above the floor within a moment. When it has nothing more to give, free memory stays under the floor:
// the precache then gives the memory back and the game reads the image from storage as before.
static constexpr u64 PRECACHE_CHUNK_SIZE = 32 * _1mb;
static constexpr u64 PRECACHE_FREE_FLOOR = 512 * _1mb;
static constexpr u32 PRECACHE_RECOVERY_MS = 1000;
static constexpr u32 PRECACHE_POLL_MS = 50;

bool CDVDPrecache::CheckSize(u64 size, Error* error)
{
	const u64 physical = GetPhysicalMemory();
	if (physical != 0 && size > physical / 2)
	{
		Error::SetStringFmt(error,
			TRANSLATE_FS("CDVD", "The disc image is too large to load into memory ({:.2f} GB, over half of the {:.2f} GB this device has)."),
			static_cast<double>(size) / static_cast<double>(_1gb), static_cast<double>(physical) / static_cast<double>(_1gb));
		return false;
	}

	return true;
}

std::unique_ptr<u8[]> CDVDPrecache::ReadFile(std::FILE* fp, u64 size, ProgressCallback* progress, u64 progress_base,
	u64 progress_total, Error* error)
{
	if (FileSystem::FSeek64(fp, 0, SEEK_SET) != 0)
	{
		Error::SetStringView(error, "Failed to seek to the start of the file.");
		return {};
	}

	std::unique_ptr<u8[]> buffer(new (std::nothrow) u8[size]);
	if (!buffer)
	{
		Error::SetStringFmt(error, TRANSLATE_FS("CDVD", "Could not allocate {} MB to load the disc image into."), size / _1mb);
		return {};
	}

	// 0 means the system cannot say: then nothing is watched.
	const u64 free_before = GetAvailablePhysicalMemory();
	u64 free_lowest = free_before;
	for (u64 done = 0; done < size;)
	{
		if (progress->IsCancelled())
			return {};

		const u64 length = std::min(size - done, PRECACHE_CHUNK_SIZE);
		if (std::fread(buffer.get() + done, length, 1, fp) != 1)
		{
			Error::SetErrno(error, "fread() failed: ", errno);
			return {};
		}
		done += length;
		progress->SetProgressValue(static_cast<u32>(((progress_base + done) * 100) / progress_total));

		if (free_before == 0)
			continue;

		u64 free_now = GetAvailablePhysicalMemory();
		for (u32 waited = 0; free_now < PRECACHE_FREE_FLOOR && waited < PRECACHE_RECOVERY_MS; waited += PRECACHE_POLL_MS)
		{
			Threading::Sleep(PRECACHE_POLL_MS);
			free_now = GetAvailablePhysicalMemory();
		}
		free_lowest = std::min(free_lowest, free_now);
		if (free_now < PRECACHE_FREE_FLOOR)
		{
			Console.WarningFmt("CDVD: precache stopped at {} of {} MB: free memory stayed at {} MB (was {} MB).",
				done / _1mb, size / _1mb, free_now / _1mb, free_before / _1mb);
			Error::SetStringFmt(error,
				TRANSLATE_FS("CDVD", "Not enough memory to load the disc image: the device ran short after {} of {} MB."),
				done / _1mb, size / _1mb);
			return {};
		}
	}

	Console.WriteLnFmt("CDVD: precached {} MB. Free memory {} MB before, {} MB at the lowest, {} MB after.",
		size / _1mb, free_before / _1mb, free_lowest / _1mb, GetAvailablePhysicalMemory() / _1mb);
	return buffer;
}

void ThreadedFileReader::RunInBackground()
{
	std::lock_guard<std::mutex> l(m_mtx);
	m_background = true;
}

bool ThreadedFileReader::Open(std::string filename, Error* error)
{
	CancelAndWaitUntilStopped();
	return Open2(std::move(filename), error);
}

int ThreadedFileReader::ReadSync(void* pBuffer, u32 sector, u32 count)
{
	u32 blocksize = InternalBlockSize();
	u64 offset = (u64)sector * (u64)blocksize + m_dataoffset;
	u32 size = count * blocksize;
	{
		std::lock_guard<std::mutex> l(m_mtx);
		if (TryCachedRead(pBuffer, offset, size, l))
			return m_amtRead;

		if (size > 0 && !m_running)
		{
			// Don't wait for read thread to start back up
			if (Decompress(pBuffer, offset, size))
			{
				offset += size;
				size = 0;
			}
		}

		if (size == 0)
		{
			// For readahead
			m_requestOffset = offset - 1;
			m_requestSize = 1;
			m_requestPtr.store(nullptr, std::memory_order_relaxed);
		}
		else
		{
			m_requestOffset = offset;
			m_requestSize = size;
			m_requestPtr.store(pBuffer, std::memory_order_relaxed);
		}
		m_requestCancelled.store(false, std::memory_order_relaxed);
	}
	m_condition.notify_one();
	if (size == 0)
		return m_amtRead;
	return FinishRead();
}

void ThreadedFileReader::CancelAndWaitUntilStopped(void)
{
	m_requestCancelled.store(true, std::memory_order_relaxed);
	std::unique_lock<std::mutex> lock(m_mtx);

	// Prevent the last request being picked up, if there was one.
	// m_requestCancelled just stops the current decompress.
	m_requestSize = 0;

	while (m_running)
		m_condition.wait(lock);
}

void ThreadedFileReader::BeginRead(void* pBuffer, u32 sector, u32 count)
{
	s32 blocksize = InternalBlockSize();
	u64 offset = (u64)sector * (u64)blocksize + m_dataoffset;
	u32 size = count * blocksize;
	{
		std::lock_guard<std::mutex> l(m_mtx);
		if (TryCachedRead(pBuffer, offset, size, l))
			return;
		if (size == 0)
		{
			// For readahead
			m_requestOffset = offset - 1;
			m_requestSize = 1;
			m_requestPtr.store(nullptr, std::memory_order_relaxed);
		}
		else
		{
			m_requestOffset = offset;
			m_requestSize = size;
			m_requestPtr.store(pBuffer, std::memory_order_relaxed);
		}
		m_requestCancelled.store(false, std::memory_order_relaxed);
	}
	m_condition.notify_one();
}

int ThreadedFileReader::FinishRead(void)
{
	if (m_requestPtr.load(std::memory_order_acquire) == nullptr)
		return m_amtRead;
	std::unique_lock<std::mutex> lock(m_mtx);
	while (m_requestPtr.load(std::memory_order_acquire))
		m_condition.wait(lock);
	return m_amtRead;
}

bool ThreadedFileReader::WaitForRead(u32 timeout_ms)
{
	if (m_requestPtr.load(std::memory_order_acquire) == nullptr)
		return true;
	if (timeout_ms == 0)
		return false;
	std::unique_lock<std::mutex> lock(m_mtx);
	return m_condition.wait_for(lock, std::chrono::milliseconds(timeout_ms),
		[this]() { return m_requestPtr.load(std::memory_order_acquire) == nullptr; });
}

void ThreadedFileReader::CancelRead(void)
{
	if (m_requestPtr.load(std::memory_order_acquire) == nullptr)
		return;
	m_requestCancelled.store(true, std::memory_order_release);
	std::unique_lock<std::mutex> lock(m_mtx);
	while (m_requestPtr.load(std::memory_order_relaxed))
		m_condition.wait(lock);
}

void ThreadedFileReader::Close(void)
{
	CancelAndWaitUntilStopped();
	for (auto& buf : m_buffer)
		buf.size.store(0, std::memory_order_relaxed);
	Close2();
}

void ThreadedFileReader::SetBlockSize(u32 bytes)
{
	m_blocksize = bytes;
}

void ThreadedFileReader::SetDataOffset(u32 bytes)
{
	m_dataoffset = bytes;
}
