// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "CDVD/ChdWriter.h"
#include "CDVD/IsoFileFormats.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/StringUtil.h"

#include <cstring>

namespace ChdWriter
{
	namespace
	{
		struct Source
		{
			InputIsoFile iso;
			std::string error;

			bool Open(const std::string& path)
			{
				Error err;
				if (!iso.Open(path, &err))
				{
					error = err.GetDescription();
					return false;
				}
				// Only images with 2048-byte sectors: raw CD images need the CD form of CHD.
				if (iso.GetBlockSize() != 2048 || (iso.GetType() != ISOTYPE_CD && iso.GetType() != ISOTYPE_DVD && iso.GetType() != ISOTYPE_DVDDL))
				{
					error = "This game file type cannot be converted to CHD.";
					return false;
				}
				// A plain image with a partial sector at the end would lose those bytes.
				const std::string_view ext = Path::GetExtension(path);
				const bool packed = StringUtil::compareNoCase(ext, "cso") || StringUtil::compareNoCase(ext, "zso") ||
					StringUtil::compareNoCase(ext, "gz");
				if (!packed && FileSystem::GetPathFileSize(path.c_str()) != static_cast<s64>(iso.GetDataOffset() + Bytes()))
				{
					error = "This game file does not end on a whole sector and cannot be converted to CHD.";
					return false;
				}
				return true;
			}

			u64 Bytes() const { return static_cast<u64>(iso.GetBlockCount()) * 2048; }

			ReadFn Reader()
			{
				return [this](u64 offset, void* dst, u32 len) {
					u8 sector[CD_FRAMESIZE_RAW];
					u8* out = static_cast<u8*>(dst);
					const uint last = iso.GetBlockCount() - 1;
					for (u32 done = 0; done < len; done += 2048)
					{
						// ReadSync gives back the bytes it read and leaves the buffer as it was on a failed read.
						std::memset(sector, 0, sizeof(sector));
						const uint lsn = static_cast<uint>((offset + done) / 2048);
						const int got = iso.ReadSync(sector, lsn);
						// Only a GZ's last sector may be short: its block count is rounded up.
						if (got < 0 || (got != 2048 && lsn != last))
							return false;
						std::memcpy(out + done, sector + iso.GetBlockOffset(), 2048);
					}
					return true;
				};
			}
		};
	} // namespace

	Result ConvertImage(const std::string& source_path, const std::string& out_path, const Options& options,
		const ProgressFn& progress)
	{
		Source source;
		if (!source.Open(source_path))
		{
			Result result;
			result.error = source.error;
			return result;
		}
		return Convert(out_path, source.Bytes(), source.Reader(), options, progress);
	}

	u64 EstimateImage(const std::string& source_path, const Options& options)
	{
		Source source;
		if (!source.Open(source_path))
			return 0;
		return EstimateSize(source.Bytes(), source.Reader(), options);
	}
} // namespace ChdWriter
