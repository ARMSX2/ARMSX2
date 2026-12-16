// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "ChdWriter.h"

#include "libchdr/chd.h"

#include "Alloc.h"
#include "LzmaEnc.h"
#include "zstd.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <unordered_map>
#include <vector>
#ifndef _WIN32
#include <unistd.h>
#endif

extern "C" uint16_t crc16(const void* data, uint32_t length);

namespace ChdWriter
{
	static constexpr u32 SECTOR_BYTES = 2048;
	static constexpr u32 HEADER_BYTES = 124;
	// 8 sectors: 4x larger hunks pack LZMA 3% smaller but make every random read decompress 4x more.
	static constexpr u32 DEFAULT_HUNK_BYTES = 16384;
	static constexpr u32 ZSTD_LEVEL = 9; // 19 packs 1-2% smaller at a third of the speed
	static constexpr u32 DVD_METADATA_TAG = CHD_MAKE_TAG('D', 'V', 'D', ' ');

	// v5 map entry types (libchdr_chd.c)
	static constexpr u8 TYPE_CODEC0 = 0;
	static constexpr u8 TYPE_NONE = 4;
	static constexpr u8 TYPE_SELF = 5;

	namespace
	{
		struct Sha1Ctx
		{
			u32 h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
			u8 block[64];
			u32 used = 0;
			u64 total = 0;

			static u32 rol(u32 v, int s) { return (v << s) | (v >> (32 - s)); }

			void Transform(const u8* p)
			{
				u32 w[80];
				for (int i = 0; i < 16; i++)
					w[i] = (u32(p[i * 4]) << 24) | (u32(p[i * 4 + 1]) << 16) | (u32(p[i * 4 + 2]) << 8) | p[i * 4 + 3];
				for (int i = 16; i < 80; i++)
					w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
				u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
				for (int i = 0; i < 80; i++)
				{
					u32 f, k;
					if (i < 20)
						f = (b & c) | (~b & d), k = 0x5A827999;
					else if (i < 40)
						f = b ^ c ^ d, k = 0x6ED9EBA1;
					else if (i < 60)
						f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
					else
						f = b ^ c ^ d, k = 0xCA62C1D6;
					const u32 t = rol(a, 5) + f + e + k + w[i];
					e = d, d = c, c = rol(b, 30), b = a, a = t;
				}
				h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
			}

			void Update(const void* data, size_t len)
			{
				const u8* p = static_cast<const u8*>(data);
				total += len;
				while (len > 0)
				{
					if (used == 0 && len >= 64)
					{
						Transform(p);
						p += 64, len -= 64;
						continue;
					}
					const size_t n = std::min<size_t>(64 - used, len);
					std::memcpy(block + used, p, n);
					used += static_cast<u32>(n), p += n, len -= n;
					if (used == 64)
						Transform(block), used = 0;
				}
			}

			Sha1 Finish()
			{
				const u64 bits = total * 8;
				const u8 pad = 0x80;
				Update(&pad, 1);
				const u8 zero = 0;
				while (used != 56)
					Update(&zero, 1);
				u8 len_be[8];
				for (int i = 0; i < 8; i++)
					len_be[i] = static_cast<u8>(bits >> (56 - i * 8));
				Update(len_be, 8);
				Sha1 out;
				for (int i = 0; i < 20; i++)
					out[i] = static_cast<u8>(h[i / 4] >> (24 - (i % 4) * 8));
				return out;
			}
		};

		struct BitWriter
		{
			std::vector<u8> bytes;
			u32 acc = 0;
			int nbits = 0;

			void Write(u32 value, int bits)
			{
				for (int i = bits - 1; i >= 0; i--)
				{
					acc = (acc << 1) | ((value >> i) & 1);
					if (++nbits == 8)
						bytes.push_back(static_cast<u8>(acc)), acc = 0, nbits = 0;
				}
			}

			void Flush()
			{
				if (nbits > 0)
					bytes.push_back(static_cast<u8>(acc << (8 - nbits))), acc = 0, nbits = 0;
			}
		};

		void PutBE(u8* p, u64 value, int bytes)
		{
			for (int i = 0; i < bytes; i++)
				p[i] = static_cast<u8>(value >> ((bytes - 1 - i) * 8));
		}

		int BitsFor(u64 value)
		{
			int bits = 0;
			while (value >> bits)
				bits++;
			return bits;
		}

		struct Compressor
		{
			Compression compression;
			u32 hunk_bytes;
			ZSTD_CCtx* zstd = nullptr;

			Compressor(Compression c, u32 hunk)
				: compression(c)
				, hunk_bytes(hunk)
			{
				if (c == Compression::FastLoading)
					zstd = ZSTD_createCCtx();
			}
			~Compressor() { ZSTD_freeCCtx(zstd); }
			Compressor(const Compressor&) = delete;
			Compressor& operator=(const Compressor&) = delete;

			// Returns the compressed length, or 0 when it would not be smaller than the hunk.
			u32 Compress(const u8* src, u8* dst)
			{
				if (compression == Compression::FastLoading)
				{
					const size_t n = ZSTD_compressCCtx(zstd, dst, hunk_bytes, src, hunk_bytes, ZSTD_LEVEL);
					return (ZSTD_isError(n) || n >= hunk_bytes) ? 0 : static_cast<u32>(n);
				}

				// Same properties libchdr's decoder derives from the hunk size: level 9, lc3 lp0 pb2, no end mark.
				CLzmaEncProps props;
				LzmaEncProps_Init(&props);
				props.level = 9;
				props.reduceSize = hunk_bytes;
				props.numThreads = 1;
				LzmaEncProps_Normalize(&props);
				CLzmaEncHandle enc = LzmaEnc_Create(&g_Alloc);
				if (!enc)
					return 0;
				SizeT out_len = hunk_bytes;
				SRes res = LzmaEnc_SetProps(enc, &props);
				if (res == SZ_OK)
					res = LzmaEnc_MemEncode(enc, dst, &out_len, src, hunk_bytes, 0, nullptr, &g_Alloc, &g_BigAlloc);
				LzmaEnc_Destroy(enc, &g_Alloc, &g_BigAlloc);
				return (res != SZ_OK || out_len >= hunk_bytes) ? 0 : static_cast<u32>(out_len);
			}
		};

		struct HunkKey
		{
			Sha1 sha1;
			bool operator==(const HunkKey& o) const { return sha1 == o.sha1; }
		};
		struct HunkKeyHash
		{
			size_t operator()(const HunkKey& k) const
			{
				size_t h;
				std::memcpy(&h, k.sha1.data(), sizeof(h));
				return h;
			}
		};

		struct MapEntry
		{
			u8 type;
			u32 length;
			u64 offset;
			u16 crc;
		};

		u32 CodecTag(Compression c) { return c == Compression::FastLoading ? CHD_CODEC_ZSTD : CHD_CODEC_LZMA; }

		u32 ThreadCount(const Options& options)
		{
			if (options.threads)
				return options.threads;
			return std::max(1u, std::thread::hardware_concurrency());
		}

		// Builds the v5 compressed map: a Huffman-coded type per hunk, then lengths, self references and CRCs.
		std::vector<u8> EncodeMap(const std::vector<MapEntry>& map, u64 first_offset)
		{
			u32 histo[16] = {};
			u32 max_length = 0;
			u64 max_self = 0;
			for (const MapEntry& e : map)
			{
				histo[e.type]++;
				if (e.type == TYPE_CODEC0)
					max_length = std::max(max_length, e.length);
				else if (e.type == TYPE_SELF)
					max_self = std::max(max_self, e.offset);
			}

			// At most three types are used, so the optimal code lengths are 1 / 1,1 / 1,2,2.
			u8 code_bits[16] = {};
			std::vector<u8> used;
			for (u8 t = 0; t < 16; t++)
				if (histo[t])
					used.push_back(t);
			std::stable_sort(used.begin(), used.end(), [&](u8 a, u8 b) { return histo[a] > histo[b]; });
			for (size_t i = 0; i < used.size(); i++)
				code_bits[used[i]] = (used.size() == 3 && i > 0) ? 2 : 1;

			// Canonical codes, assigned the way huffman_assign_canonical_codes does.
			u32 code[16] = {};
			{
				u32 bithisto[33] = {};
				for (u8 t = 0; t < 16; t++)
					bithisto[code_bits[t]]++;
				u32 curstart = 0;
				for (int len = 32; len > 0; len--)
				{
					const u32 nextstart = (curstart + bithisto[len]) >> 1;
					bithisto[len] = curstart;
					curstart = nextstart;
				}
				for (u8 t = 0; t < 16; t++)
					if (code_bits[t])
						code[t] = bithisto[code_bits[t]]++;
			}

			BitWriter bits;
			// RLE tree export: 4 bits per entry for maxbits 8, where 1 escapes a repeat.
			for (int t = 0; t < 16;)
			{
				const u8 value = code_bits[t];
				int rep = 1;
				while (t + rep < 16 && code_bits[t + rep] == value)
					rep++;
				t += rep;
				while (rep > 0)
				{
					if (value == 1)
						bits.Write(1, 4), bits.Write(1, 4), rep--;
					else if (rep <= 2)
						bits.Write(value, 4), rep--;
					else
					{
						const int count = std::min(rep - 3, 15);
						bits.Write(1, 4), bits.Write(value, 4), bits.Write(count, 4);
						rep -= count + 3;
					}
				}
			}

			for (const MapEntry& e : map)
				bits.Write(code[e.type], code_bits[e.type]);

			const int length_bits = BitsFor(max_length);
			const int self_bits = BitsFor(max_self);
			std::vector<u8> raw(map.size() * 12);
			for (size_t i = 0; i < map.size(); i++)
			{
				const MapEntry& e = map[i];
				u8* r = &raw[i * 12];
				r[0] = e.type;
				switch (e.type)
				{
					case TYPE_CODEC0:
						bits.Write(e.length, length_bits);
						bits.Write(e.crc, 16);
						break;
					case TYPE_NONE:
						bits.Write(e.crc, 16);
						break;
					case TYPE_SELF:
						bits.Write(static_cast<u32>(e.offset), self_bits);
						break;
				}
				PutBE(&r[1], e.type == TYPE_SELF ? 0 : e.length, 3);
				PutBE(&r[4], e.offset, 6);
				PutBE(&r[10], e.type == TYPE_SELF ? 0 : e.crc, 2);
			}
			bits.Flush();

			std::vector<u8> out(16);
			PutBE(&out[0], bits.bytes.size(), 4);
			PutBE(&out[4], first_offset, 6);
			PutBE(&out[10], crc16(raw.data(), static_cast<u32>(raw.size())), 2);
			out[12] = static_cast<u8>(length_bits);
			out[13] = static_cast<u8>(self_bits);
			out[14] = 0; // parent bits
			out[15] = 0;
			out.insert(out.end(), bits.bytes.begin(), bits.bytes.end());
			return out;
		}

		// chdman's DVD tag: the empty string with its terminator, checksummed.
		const u8 DVD_META_DATA[1] = {0};

		Sha1 OverallSha1(const Sha1& raw)
		{
			// rawsha1, then (tag, sha1(data)) for each checksummed metadata entry, sorted. There is one.
			u8 entry[24];
			PutBE(entry, DVD_METADATA_TAG, 4);
			const Sha1 meta = ComputeSha1(DVD_META_DATA, sizeof(DVD_META_DATA));
			std::memcpy(entry + 4, meta.data(), 20);
			Sha1Ctx ctx;
			ctx.Update(raw.data(), raw.size());
			ctx.Update(entry, sizeof(entry));
			return ctx.Finish();
		}

		struct FileCloser
		{
			void operator()(std::FILE* f) const { std::fclose(f); }
		};
		using FilePtr = std::unique_ptr<std::FILE, FileCloser>;

		Result WriteChd(const std::string& path, u64 logical_bytes, const ReadFn& read, const Options& options,
			const ProgressFn& progress)
		{
			Result result;
			const u32 hunk_bytes = options.hunk_bytes ? options.hunk_bytes : DEFAULT_HUNK_BYTES;
			if (hunk_bytes == 0 || hunk_bytes % SECTOR_BYTES != 0 || logical_bytes == 0)
			{
				result.error = "Invalid image size.";
				return result;
			}

			FilePtr fp(std::fopen(path.c_str(), "wb"));
			if (!fp)
			{
				result.out_of_space = (errno == ENOSPC);
				result.error = "Could not create the CHD file.";
				return result;
			}
			std::setvbuf(fp.get(), nullptr, _IOFBF, 1 << 20);

			auto write = [&](const void* data, size_t len) {
				if (std::fwrite(data, 1, len, fp.get()) == len)
					return true;
				result.out_of_space = (errno == ENOSPC);
				result.error = result.out_of_space ? "Not enough storage." : "Could not write the CHD file.";
				return false;
			};

			u8 header[HEADER_BYTES] = {};
			if (!write(header, sizeof(header)))
				return result;

			u8 meta[16 + sizeof(DVD_META_DATA)] = {};
			PutBE(&meta[0], DVD_METADATA_TAG, 4);
			PutBE(&meta[4], (u64{CHD_MDFLAGS_CHECKSUM} << 24) | sizeof(DVD_META_DATA), 4);
			std::memcpy(&meta[16], DVD_META_DATA, sizeof(DVD_META_DATA));
			if (!write(meta, sizeof(meta)))
				return result;

			const u64 hunk_count = (logical_bytes + hunk_bytes - 1) / hunk_bytes;
			const u32 threads = ThreadCount(options);
			const u32 batch = threads * 64;
			std::vector<u8> in(static_cast<size_t>(batch) * hunk_bytes);
			std::vector<u8> out(static_cast<size_t>(batch) * hunk_bytes);
			std::vector<u32> out_len(batch);
			std::vector<Sha1> hunk_sha(batch);
			std::vector<std::unique_ptr<Compressor>> compressors;
			for (u32 i = 0; i < threads; i++)
				compressors.push_back(std::make_unique<Compressor>(options.compression, hunk_bytes));

			std::vector<MapEntry> map;
			map.reserve(hunk_count);
			std::unordered_map<HunkKey, u64, HunkKeyHash> seen;
			Sha1Ctx raw_sha;
			u64 offset = HEADER_BYTES + sizeof(meta);
			const u64 first_offset = offset;

			for (u64 base = 0; base < hunk_count; base += batch)
			{
				const u32 count = static_cast<u32>(std::min<u64>(batch, hunk_count - base));
				const u64 start = base * hunk_bytes;
				const u64 want = std::min<u64>(static_cast<u64>(count) * hunk_bytes, logical_bytes - start);
				std::memset(in.data() + want, 0, static_cast<size_t>(count) * hunk_bytes - want);
				if (!read(start, in.data(), static_cast<u32>(want)))
				{
					result.error = "Could not read the game file.";
					return result;
				}
				raw_sha.Update(in.data(), want);

				std::atomic<u32> next{0};
				auto work = [&](Compressor* c) {
					for (u32 i; (i = next.fetch_add(1)) < count;)
					{
						const u8* src = &in[static_cast<size_t>(i) * hunk_bytes];
						hunk_sha[i] = ComputeSha1(src, hunk_bytes);
						out_len[i] = c->Compress(src, &out[static_cast<size_t>(i) * hunk_bytes]);
					}
				};
				std::vector<std::thread> pool;
				for (u32 t = 1; t < threads; t++)
					pool.emplace_back(work, compressors[t].get());
				work(compressors[0].get());
				for (std::thread& t : pool)
					t.join();

				for (u32 i = 0; i < count; i++)
				{
					const u64 hunk = base + i;
					const u8* src = &in[static_cast<size_t>(i) * hunk_bytes];
					const auto [it, inserted] = seen.try_emplace(HunkKey{hunk_sha[i]}, hunk);
					if (!inserted)
					{
						map.push_back({TYPE_SELF, 0, it->second, 0});
						continue;
					}
					const u16 crc = crc16(src, hunk_bytes);
					if (out_len[i] != 0)
					{
						if (!write(&out[static_cast<size_t>(i) * hunk_bytes], out_len[i]))
							return result;
						map.push_back({TYPE_CODEC0, out_len[i], offset, crc});
						offset += out_len[i];
					}
					else
					{
						if (!write(src, hunk_bytes))
							return result;
						map.push_back({TYPE_NONE, hunk_bytes, offset, crc});
						offset += hunk_bytes;
					}
				}

				if (progress && !progress(Phase::Compressing, start + want, logical_bytes))
				{
					result.cancelled = true;
					return result;
				}
			}

			const u64 map_offset = offset;
			const std::vector<u8> map_bytes = EncodeMap(map, first_offset);
			if (!write(map_bytes.data(), map_bytes.size()))
				return result;

			result.raw_sha1 = raw_sha.Finish();
			const Sha1 overall = OverallSha1(result.raw_sha1);
			std::memcpy(header, "MComprHD", 8);
			PutBE(&header[8], HEADER_BYTES, 4);
			PutBE(&header[12], 5, 4);
			PutBE(&header[16], CodecTag(options.compression), 4);
			PutBE(&header[32], logical_bytes, 8);
			PutBE(&header[40], map_offset, 8);
			PutBE(&header[48], HEADER_BYTES, 8);
			PutBE(&header[56], hunk_bytes, 4);
			PutBE(&header[60], SECTOR_BYTES, 4);
			std::memcpy(&header[64], result.raw_sha1.data(), 20);
			std::memcpy(&header[84], overall.data(), 20);
			if (std::fseek(fp.get(), 0, SEEK_SET) != 0 || !write(header, sizeof(header)))
				return result;
			// On disk before the read-back, so the check sees what a crash would leave.
			bool flushed = std::fflush(fp.get()) == 0;
#ifndef _WIN32
			flushed = flushed && fsync(fileno(fp.get())) == 0;
#endif
			if (!flushed)
			{
				result.out_of_space = (errno == ENOSPC);
				result.error = result.out_of_space ? "Not enough storage." : "Could not write the CHD file.";
				return result;
			}
			result.output_bytes = offset + map_bytes.size();
			result.ok = true;
			return result;
		}
	} // namespace

	Sha1 ComputeSha1(const void* data, size_t len)
	{
		Sha1Ctx ctx;
		ctx.Update(data, len);
		return ctx.Finish();
	}

	bool Verify(const std::string& path, const Sha1& expected_raw_sha1, const ProgressFn& progress, std::string* error)
	{
		auto fail = [&](const char* msg) {
			if (error)
				*error = msg;
			return false;
		};

		chd_file* chd = nullptr;
		if (chd_open(path.c_str(), CHD_OPEN_READ, nullptr, &chd) != CHDERR_NONE)
			return fail("The CHD file could not be opened.");
		std::unique_ptr<chd_file, void (*)(chd_file*)> closer(chd, chd_close);

		const chd_header* header = chd_get_header(chd);
		if (header->version != 5 || header->unitbytes != SECTOR_BYTES || !header->rawmap)
			return fail("The CHD header is wrong.");

		char tag_data[4];
		u32 tag_len = 0;
		if (chd_get_metadata(chd, DVD_METADATA_TAG, 0, tag_data, sizeof(tag_data), &tag_len, nullptr, nullptr) != CHDERR_NONE)
			return fail("The CHD has no DVD tag.");

		std::vector<u8> hunk(header->hunkbytes);
		Sha1Ctx sha;
		for (u32 i = 0; i < header->hunkcount; i++)
		{
			if (chd_read(chd, i, hunk.data()) != CHDERR_NONE)
				return fail("A part of the CHD could not be read back.");

			const u8* rawmap = &header->rawmap[static_cast<size_t>(i) * 12];
			if (rawmap[0] != TYPE_SELF)
			{
				const u16 map_crc = static_cast<u16>((rawmap[10] << 8) | rawmap[11]);
				if (crc16(hunk.data(), header->hunkbytes) != map_crc)
					return fail("A part of the CHD does not match its checksum.");
			}

			const u64 start = static_cast<u64>(i) * header->hunkbytes;
			sha.Update(hunk.data(), static_cast<size_t>(std::min<u64>(header->hunkbytes, header->logicalbytes - start)));
			if (progress && (i % 256 == 0) && !progress(Phase::Checking, start, header->logicalbytes))
				return fail("Cancelled.");
		}

		const Sha1 raw = sha.Finish();
		if (std::memcmp(raw.data(), header->rawsha1, 20) != 0 || raw != expected_raw_sha1)
			return fail("The CHD does not match the original game.");
		const Sha1 overall = OverallSha1(raw);
		if (std::memcmp(overall.data(), header->sha1, 20) != 0)
			return fail("The CHD header checksum is wrong.");
		return true;
	}

	Result Convert(const std::string& out_path, u64 logical_bytes, const ReadFn& read, const Options& options,
		const ProgressFn& progress)
	{
		const std::string part_path = out_path + ".part";
		Result result = WriteChd(part_path, logical_bytes, read, options, progress);
		if (result.ok)
		{
			std::string error;
			if (!Verify(part_path, result.raw_sha1, progress, &error))
			{
				result.ok = false;
				result.cancelled = (error == "Cancelled.");
				result.error = error;
			}
			else if (std::FILE* existing = std::fopen(out_path.c_str(), "rb"))
			{
				// Something put a file of that name there during the job: keep it.
				std::fclose(existing);
				result.ok = false;
				result.error = "A file with the CHD's name appeared while compressing.";
			}
			else if (std::rename(part_path.c_str(), out_path.c_str()) != 0)
			{
				result.ok = false;
				result.error = "Could not rename the CHD file.";
			}
		}
		if (!result.ok)
			std::remove(part_path.c_str());
		return result;
	}

	u64 EstimateSize(u64 logical_bytes, const ReadFn& read, const Options& options)
	{
		const u32 hunk_bytes = options.hunk_bytes ? options.hunk_bytes : DEFAULT_HUNK_BYTES;
		const u64 hunk_count = (logical_bytes + hunk_bytes - 1) / hunk_bytes;
		const u64 samples = std::min<u64>(256, hunk_count);
		Compressor compressor(options.compression, hunk_bytes);
		std::vector<u8> in(hunk_bytes), out(hunk_bytes);
		u64 compressed = 0;
		for (u64 s = 0; s < samples; s++)
		{
			const u64 hunk = (hunk_count * s) / samples;
			const u64 start = hunk * hunk_bytes;
			const u32 want = static_cast<u32>(std::min<u64>(hunk_bytes, logical_bytes - start));
			std::fill(in.begin() + want, in.end(), 0);
			if (!read(start, in.data(), want))
				return logical_bytes;
			const u32 n = compressor.Compress(in.data(), out.data());
			compressed += n ? n : hunk_bytes;
		}
		// Plus the map; repeated parts stored once make the real file a little smaller.
		return compressed * hunk_count / samples + hunk_count * 6 + 4096;
	}
} // namespace ChdWriter
