// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2025 lsfg-vk
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Ported from Eden (eden-emu PR #4263), src/video_core/frame_gen/lossless_dll.cpp.
// The PE walk, the resource tree traversal and the variant selection are verbatim — this parses
// a third-party binary format, so staying diffable against upstream is worth more than restyling
// it to PCSX2's brace conventions. Only two platform seams are remapped:
//   * paths are std::string rather than std::filesystem::path,
//   * Common::FS::IOFile becomes FileSystem::ReadBinaryFile / WriteBinaryFile.
// Each is marked PORT below where it changes the shape of the surrounding code.

#include <algorithm>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Path.h"

#include "GS/GSCacheFile.h"

#include "LosslessDll.h"
#include "LsfgTranslate.h"

#include "fmt/format.h"

namespace VideoCore::FrameGen {

namespace {

constexpr u16 DOS_MAGIC = 0x5A4D;
constexpr u32 PE_SIGNATURE = 0x00004550;
constexpr u16 PE32_MAGIC = 0x010B;
constexpr u16 PE32_PLUS_MAGIC = 0x020B;

constexpr size_t DOS_LFANEW_OFFSET = 0x3C;
constexpr size_t COFF_HEADER_SIZE = 20;
constexpr size_t OPTIONAL_HEADER_SIZE_OFFSET = 16;
constexpr size_t SECTION_HEADER_SIZE = 40;
constexpr size_t DATA_DIRECTORY_ENTRY_SIZE = 8;
constexpr size_t DATA_DIRECTORY_OFFSET_PE32 = 96;
constexpr size_t DATA_DIRECTORY_OFFSET_PE32_PLUS = 112;
constexpr size_t RESOURCE_DATA_DIRECTORY_INDEX = 2;

constexpr size_t RESOURCE_DIRECTORY_SIZE = 16;
constexpr size_t RESOURCE_NAMED_COUNT_OFFSET = 12;
constexpr size_t RESOURCE_ID_COUNT_OFFSET = 14;
constexpr size_t RESOURCE_ENTRY_SIZE = 8;
constexpr u32 RESOURCE_SUBDIRECTORY_FLAG = 0x80000000;
constexpr u32 RESOURCE_TYPE_RCDATA = 10;

constexpr u32 MIPMAPS_SHADER_ID = 255;
constexpr u32 GENERATE_SHADER_ID = 256;
constexpr u32 PERFORMANCE_SHADER_ID_FIRST = 280;
constexpr u32 PERFORMANCE_SHADER_ID_LAST = 302;

constexpr u32 CACHE_MAGIC = 0x4746534C;
constexpr u32 CACHE_VERSION = 4;

// PORT: Eden gets this from LOSSLESS_CACHE_FILE in common/fs/fs_paths.h.
constexpr const char* CACHE_FILE_NAME = "lsfg_spirv.cache";

struct CacheHeader {
    u32 magic;
    u32 version;
    u64 source_size;
    // PORT: mtime and fp16 are ours. Eden validates on size + content hash, for which it must read
    // and hash the whole DLL before it can look at the cache. Size and mtime come from a stat().
    //
    // `fp16` is whether half precision was asked for, not whether the DLL had it. Without it, a
    // change of the setting would keep the shaders of before, because the DLL has not changed.
    u64 source_mtime;
    u32 module_count;
    u32 fp16;
};

// PORT: Eden writes this struct through IOFile::Write, which is a raw object copy. The cache is
// serialized by hand below, so pin the layout it assumes — a padding hole here would silently
// change the on-disk format.
static_assert(sizeof(CacheHeader) == 32, "CacheHeader must be padding-free to serialize raw");

struct Section {
    u32 virtual_address;
    u32 virtual_size;
    u32 raw_address;
    u32 raw_size;
};

struct ResourceEntry {
    u32 id;
    u32 offset;
    bool is_directory;
    bool is_named;
};

class ImageReader {
public:
    explicit ImageReader(std::span<const u8> image_) : image{image_} {}

    template <typename T>
    [[nodiscard]] bool Read(size_t offset, T& out_value) const {
        if (offset > image.size() || image.size() - offset < sizeof(T)) {
            return false;
        }
        std::memcpy(&out_value, image.data() + offset, sizeof(T));
        return true;
    }

    [[nodiscard]] bool Slice(size_t offset, size_t size, std::span<const u8>& out_slice) const {
        if (offset > image.size() || image.size() - offset < size) {
            return false;
        }
        out_slice = image.subspan(offset, size);
        return true;
    }

private:
    std::span<const u8> image;
};

[[nodiscard]] std::optional<size_t> FindPeHeader(const ImageReader& reader) {
    u16 dos_magic{};
    if (!reader.Read(0, dos_magic) || dos_magic != DOS_MAGIC) {
        return std::nullopt;
    }

    u32 pe_offset{};
    if (!reader.Read(DOS_LFANEW_OFFSET, pe_offset)) {
        return std::nullopt;
    }

    u32 pe_signature{};
    if (!reader.Read(pe_offset, pe_signature) || pe_signature != PE_SIGNATURE) {
        return std::nullopt;
    }

    return static_cast<size_t>(pe_offset);
}

[[nodiscard]] std::optional<size_t> FindDataDirectory(const ImageReader& reader,
                                                      size_t optional_header_offset) {
    u16 optional_magic{};
    if (!reader.Read(optional_header_offset, optional_magic)) {
        return std::nullopt;
    }

    switch (optional_magic) {
    case PE32_MAGIC:
        return optional_header_offset + DATA_DIRECTORY_OFFSET_PE32;
    case PE32_PLUS_MAGIC:
        return optional_header_offset + DATA_DIRECTORY_OFFSET_PE32_PLUS;
    default:
        return std::nullopt;
    }
}

[[nodiscard]] bool ReadSections(const ImageReader& reader, size_t pe_offset,
                                std::vector<Section>& out_sections) {
    u16 section_count{};
    u16 optional_header_size{};
    if (!reader.Read(pe_offset + 4 + 2, section_count) ||
        !reader.Read(pe_offset + 4 + OPTIONAL_HEADER_SIZE_OFFSET, optional_header_size)) {
        return false;
    }

    const size_t table_offset = pe_offset + 4 + COFF_HEADER_SIZE + optional_header_size;
    out_sections.reserve(section_count);
    for (size_t i = 0; i < section_count; ++i) {
        const size_t offset = table_offset + i * SECTION_HEADER_SIZE;
        Section section{};
        if (!reader.Read(offset + 8, section.virtual_size) ||
            !reader.Read(offset + 12, section.virtual_address) ||
            !reader.Read(offset + 16, section.raw_size) ||
            !reader.Read(offset + 20, section.raw_address)) {
            return false;
        }
        out_sections.push_back(section);
    }
    return true;
}

[[nodiscard]] std::optional<size_t> RvaToFileOffset(std::span<const Section> sections, u32 rva) {
    for (const Section& section : sections) {
        const u32 span = std::max(section.virtual_size, section.raw_size);
        if (span == 0 || rva < section.virtual_address) {
            continue;
        }
        const u32 relative = rva - section.virtual_address;
        if (relative < span) {
            return static_cast<size_t>(section.raw_address) + relative;
        }
    }
    return std::nullopt;
}

[[nodiscard]] bool ReadResourceEntries(const ImageReader& reader, size_t directory_offset,
                                       std::vector<ResourceEntry>& out_entries) {
    u16 named_count{};
    u16 id_count{};
    if (!reader.Read(directory_offset + RESOURCE_NAMED_COUNT_OFFSET, named_count) ||
        !reader.Read(directory_offset + RESOURCE_ID_COUNT_OFFSET, id_count)) {
        return false;
    }

    const size_t total = size_t{named_count} + size_t{id_count};
    out_entries.clear();
    out_entries.reserve(total);
    for (size_t i = 0; i < total; ++i) {
        const size_t offset = directory_offset + RESOURCE_DIRECTORY_SIZE + i * RESOURCE_ENTRY_SIZE;
        u32 name{};
        u32 data{};
        if (!reader.Read(offset, name) || !reader.Read(offset + 4, data)) {
            return false;
        }
        out_entries.push_back(ResourceEntry{
            .id = name & ~RESOURCE_SUBDIRECTORY_FLAG,
            .offset = data & ~RESOURCE_SUBDIRECTORY_FLAG,
            .is_directory = (data & RESOURCE_SUBDIRECTORY_FLAG) != 0,
            .is_named = (name & RESOURCE_SUBDIRECTORY_FLAG) != 0,
        });
    }
    return true;
}

[[nodiscard]] bool ReadResourceLeaf(const ImageReader& reader, std::span<const Section> sections,
                                    size_t leaf_offset, std::span<const u8>& out_data) {
    u32 data_rva{};
    u32 data_size{};
    if (!reader.Read(leaf_offset, data_rva) || !reader.Read(leaf_offset + 4, data_size) ||
        data_size == 0) {
        return false;
    }

    const std::optional<size_t> data_offset = RvaToFileOffset(sections, data_rva);
    if (!data_offset) {
        return false;
    }
    return reader.Slice(*data_offset, data_size, out_data);
}

using ResourceSpans = std::map<u32, std::span<const u8>>;

[[nodiscard]] bool CollectRcData(const ImageReader& reader, std::span<const Section> sections,
                                 size_t resource_base, ResourceSpans& out_resources) {
    std::vector<ResourceEntry> type_entries;
    if (!ReadResourceEntries(reader, resource_base, type_entries)) {
        return false;
    }

    for (const ResourceEntry& type_entry : type_entries) {
        if (type_entry.is_named || type_entry.id != RESOURCE_TYPE_RCDATA ||
            !type_entry.is_directory) {
            continue;
        }

        std::vector<ResourceEntry> name_entries;
        if (!ReadResourceEntries(reader, resource_base + type_entry.offset, name_entries)) {
            return false;
        }

        for (const ResourceEntry& name_entry : name_entries) {
            if (name_entry.is_named || !name_entry.is_directory) {
                continue;
            }

            std::vector<ResourceEntry> language_entries;
            if (!ReadResourceEntries(reader, resource_base + name_entry.offset, language_entries)) {
                return false;
            }

            for (const ResourceEntry& language_entry : language_entries) {
                if (language_entry.is_directory) {
                    continue;
                }
                std::span<const u8> data;
                if (!ReadResourceLeaf(reader, sections, resource_base + language_entry.offset,
                                      data)) {
                    continue;
                }
                out_resources.insert_or_assign(name_entry.id, data);
                break;
            }
        }
    }

    return true;
}

[[nodiscard]] std::vector<u32> PerformanceShaderIds() {
    std::vector<u32> ids{MIPMAPS_SHADER_ID, GENERATE_SHADER_ID};
    for (u32 id = PERFORMANCE_SHADER_ID_FIRST; id <= PERFORMANCE_SHADER_ID_LAST; ++id) {
        ids.push_back(id);
    }
    return ids;
}

template <typename Map>
[[nodiscard]] bool HasPerformanceShaders(const Map& resources) {
    const std::vector<u32> ids = PerformanceShaderIds();
    return std::ranges::all_of(ids, [&](u32 id) { return resources.contains(id); });
}

[[nodiscard]] u32 VariantOffset(ShaderVariant variant) {
    switch (variant) {
    case ShaderVariant::NativeFp16:
        return PerformanceShader::NATIVE_FP16_OFFSET;
    case ShaderVariant::NativeFp32:
        return PerformanceShader::NATIVE_FP32_OFFSET;
    default:
        return 0;
    }
}

template <typename Map>
[[nodiscard]] bool HasDxbcShaders(const Map& resources, const std::vector<u32>& ids) {
    return std::ranges::all_of(ids, [&](u32 id) {
        const auto hit = resources.find(id);
        return hit != resources.end() && IsDxbcModule(hit->second);
    });
}

[[nodiscard]] std::vector<u32> Lsfg4ShaderIds() {
    std::vector<u32> ids;
    for (u32 id = Lsfg4Shader::FIRST; id <= Lsfg4Shader::LAST; ++id) {
        ids.push_back(id);
    }
    return ids;
}

template <typename Map>
[[nodiscard]] bool HasNativeVariant(const Map& resources, ShaderVariant variant) {
    const u32 offset = VariantOffset(variant);
    return std::ranges::all_of(PerformanceShaderIds(), [&](u32 id) {
        const auto hit = resources.find(id + offset);
        return hit != resources.end() && IsSpirvModule(hit->second);
    });
}

/// Whether a module asks the device for nothing but what the fp32 family is known to work with
/// here (Shader, StorageImageExtendedFormats, ImageQuery, StorageImageWriteWithoutFormat) plus
/// Float16, the one thing the half-precision family adds. A DLL whose fp16 shaders want more would
/// be invalid usage on our device, so it gets the fp32 family instead of a device-lost.
[[nodiscard]] bool OnlyKnownCapabilities(const std::vector<u32>& words) {
    constexpr u32 OP_EXTENSION = 10, OP_EXT_INST_IMPORT = 11, OP_MEMORY_MODEL = 14, OP_CAPABILITY = 17;
    for (size_t i = 5; i < words.size();) {
        const u32 count = words[i] >> 16;
        const u32 op = words[i] & 0xffff;
        if (count == 0 || i + count > words.size()) {
            return false;
        }
        if (op == OP_CAPABILITY) {
            switch (words[i + 1]) {
            case 1:  // Shader
            case 9:  // Float16
            case 49: // StorageImageExtendedFormats
            case 50: // ImageQuery
            case 56: // StorageImageWriteWithoutFormat
                break;
            default:
                return false;
            }
        } else if (op == OP_EXTENSION) {
            return false; // neither family declares one today
        } else if (op != OP_EXT_INST_IMPORT && op != OP_MEMORY_MODEL) {
            break; // past the capabilities, which come first
        }
        i += count;
    }
    return true;
}

/// Whether the half-precision family is there and can run on a device with shaderFloat16.
[[nodiscard]] bool HasUsableFp16(const ResourceSpans& resources) {
    if (!HasNativeVariant(resources, ShaderVariant::NativeFp16)) {
        return false;
    }
    const bool usable = std::ranges::all_of(PerformanceShaderIds(), [&](u32 id) {
        const std::vector<u32> words =
            AdoptSpirvModule(resources.find(id + PerformanceShader::NATIVE_FP16_OFFSET)->second);
        return !DeclaresFloat16(words) || OnlyKnownCapabilities(words);
    });
    if (!usable) {
        Console.Warning("LSFG: this Lossless.dll's half-precision shaders need more than the device has; using full precision.");
    }
    return usable;
}

[[nodiscard]] std::optional<ShaderVariant> SelectVariant(const ResourceSpans& resources, bool fp16) {
    if (fp16 && HasUsableFp16(resources)) {
        return ShaderVariant::NativeFp16;
    }
    if (HasNativeVariant(resources, ShaderVariant::NativeFp32)) {
        return ShaderVariant::NativeFp32;
    }
    // ARMSX2, from ARMSX3: no SPIR-V in the DLL (Lossless Scaling 3.3 and later) -- translate its D3D11 set.
    if (HasDxbcShaders(resources, PerformanceShaderIds())) {
        return ShaderVariant::TranslatedDxbc;
    }
    return std::nullopt;
}

[[nodiscard]] LosslessStatus TranslateAll(const ResourceSpans& resources,
                                          ShaderModules& out_modules,
                                          ShaderVariant variant) {
    const u32 offset = VariantOffset(variant);
    out_modules.clear();
    for (const u32 id : PerformanceShaderIds()) {
        const auto hit = resources.find(id + offset);
        if (hit == resources.end()) {
            return LosslessStatus::MissingShaders;
        }
        std::vector<u32> adopted = variant == ShaderVariant::TranslatedDxbc
                                       ? TranslateDxbcModule(hit->second)
                                       : AdoptSpirvModule(hit->second);
        if (adopted.empty()) {
            return LosslessStatus::TranslationFailed;
        }
        out_modules.emplace(id, std::move(adopted));
    }

    // ARMSX2, from ARMSX3: LSFG 4 rides along when the DLL has it. All or nothing, and never fatal: a DLL from
    // before Lossless Scaling 3.3 simply has no LSFG 4, and LSFG 3.1 above still works.
    if (HasDxbcShaders(resources, Lsfg4ShaderIds())) {
        ShaderModules lsfg4;
        for (const u32 id : Lsfg4ShaderIds()) {
            std::vector<u32> words = TranslateDxbcModule(resources.find(id)->second);
            if (words.empty()) {
                Console.Warning("LSFG: LSFG 4 shader %u did not translate; LSFG 4 unavailable.", id);
                lsfg4.clear();
                break;
            }
            lsfg4.emplace(id, std::move(words));
        }
        out_modules.merge(lsfg4);
    }
    return LosslessStatus::Ok;
}

void AppendRaw(std::vector<u8>& out, const void* data, size_t size) {
    const u8* const bytes = static_cast<const u8*>(data);
    out.insert(out.end(), bytes, bytes + size);
}

/// The SPIR-V here is translated by this build's code, so the build identity is the stamp: a
/// build with a different translation starts over instead of trusting CACHE_VERSION to be bumped.
[[nodiscard]] GSCacheFile::Stamp LsfgCacheStamp() {
    GSCacheFile::Stamp stamp;
    stamp.Add("build", GSCacheFile::GetBuildId());
    return stamp;
}

// PORT: Eden streams the cache out through Common::FS::IOFile. Here the identical byte layout is
// assembled in memory and written as the payload of a GSCacheFile framed file: a checksum over it,
// and a temporary file renamed into place, so a kill mid-write leaves the old cache or none.
[[nodiscard]] bool WriteShaderCache(const std::string& path, const CacheHeader& header,
                                    const ShaderModules& modules) {
    std::vector<u8> blob;
    AppendRaw(blob, &header, sizeof(header));

    for (const auto& [id, words] : modules) {
        const u32 word_count = static_cast<u32>(words.size());
        AppendRaw(blob, &id, sizeof(id));
        AppendRaw(blob, &word_count, sizeof(word_count));
        AppendRaw(blob, words.data(), words.size() * sizeof(u32));
    }

    return GSCacheFile::WriteFramedFile(path, GSCacheFile::KIND_LSFG_SPIRV, LsfgCacheStamp(), blob.data(),
                                        blob.size());
}

/// Size + mtime of the source DLL without reading it.
[[nodiscard]] bool StatSource(const std::string& path, u64& out_size, u64& out_mtime) {
    FILESYSTEM_STAT_DATA sd = {};
    if (path.empty() || !FileSystem::StatFile(path.c_str(), &sd)) {
        return false;
    }
    out_size = static_cast<u64>(sd.Size);
    out_mtime = static_cast<u64>(sd.ModificationTime);
    return true;
}

// PORT: likewise the read side — the whole file is pulled in at once and walked with a cursor.
/// The cache is for the DLL with this size and mtime. A DLL that changed and kept both is not
/// noticed: that would take a read and a hash of all of it at every launch.
[[nodiscard]] bool ReadShaderCache(const std::string& path, u64 source_size, u64 source_mtime,
                                   bool fp16, ShaderModules& out_modules) {
    if (!FileSystem::FileExists(path.c_str())) {
        return false;
    }

    std::optional<std::vector<u8>> blob = std::vector<u8>();
    if (GSCacheFile::ReadFramedFile(path, GSCacheFile::KIND_LSFG_SPIRV, LsfgCacheStamp(), &*blob) !=
        GSCacheFile::ReadResult::Ok) {
        return false;
    }

    size_t cursor = 0;
    const auto read_raw = [&](void* out_value, size_t size) {
        if (blob->size() - cursor < size) {
            return false;
        }
        std::memcpy(out_value, blob->data() + cursor, size);
        cursor += size;
        return true;
    };

    CacheHeader header{};
    if (!read_raw(&header, sizeof(header))) {
        return false;
    }
    if (header.magic != CACHE_MAGIC || header.version != CACHE_VERSION ||
        header.source_size != source_size || header.source_mtime != source_mtime ||
        header.fp16 != static_cast<u32>(fp16)) {
        return false;
    }

    out_modules.clear();
    for (u32 i = 0; i < header.module_count; ++i) {
        u32 id{};
        u32 word_count{};
        if (!read_raw(&id, sizeof(id)) || !read_raw(&word_count, sizeof(word_count)) ||
            word_count == 0) {
            return false;
        }

        // PORT: bounds-check before allocating. Eden reaches the same verdict one step later, when
        // IOFile::Read comes up short — but only after word_count, which is untrusted and up to
        // 4G, has already been turned into an allocation.
        if (word_count > (blob->size() - cursor) / sizeof(u32)) {
            return false;
        }

        std::vector<u32> words(word_count);
        if (!read_raw(words.data(), words.size() * sizeof(u32))) {
            return false;
        }
        out_modules.emplace(id, std::move(words));
    }

    return HasPerformanceShaders(out_modules);
}

[[nodiscard]] LosslessStatus ReadImageFile(const std::string& path,
                                          std::vector<u8>& out_image) {
    // PORT: the path is user-configured and may simply be unset, which reads as "not installed".
    if (path.empty() || !FileSystem::FileExists(path.c_str())) {
        return LosslessStatus::NotInstalled;
    }

    std::optional<std::vector<u8>> image = FileSystem::ReadBinaryFile(path.c_str());
    if (!image) {
        return LosslessStatus::UnreadableFile;
    }

    out_image = std::move(*image);
    if (out_image.empty()) {
        return LosslessStatus::UnreadableFile;
    }
    return LosslessStatus::Ok;
}

[[nodiscard]] LosslessStatus ParseShaderSpans(std::span<const u8> image,
                                              ResourceSpans& out_resources) {
    const ImageReader reader{image};
    const std::optional<size_t> pe_offset = FindPeHeader(reader);
    if (!pe_offset) {
        return LosslessStatus::NotPortableExecutable;
    }

    const std::optional<size_t> data_directory =
        FindDataDirectory(reader, *pe_offset + 4 + COFF_HEADER_SIZE);
    if (!data_directory) {
        return LosslessStatus::NotPortableExecutable;
    }

    std::vector<Section> sections;
    if (!ReadSections(reader, *pe_offset, sections)) {
        return LosslessStatus::NotPortableExecutable;
    }

    u32 resource_rva{};
    if (!reader.Read(*data_directory + RESOURCE_DATA_DIRECTORY_INDEX * DATA_DIRECTORY_ENTRY_SIZE,
                     resource_rva) ||
        resource_rva == 0) {
        return LosslessStatus::MissingShaders;
    }

    const std::optional<size_t> resource_base = RvaToFileOffset(sections, resource_rva);
    if (!resource_base) {
        return LosslessStatus::NotPortableExecutable;
    }

    out_resources.clear();
    if (!CollectRcData(reader, sections, *resource_base, out_resources)) {
        return LosslessStatus::MissingShaders;
    }

    return HasPerformanceShaders(out_resources) ? LosslessStatus::Ok
                                                : LosslessStatus::MissingShaders;
}

} // Anonymous namespace

// PORT: Eden installs the DLL into a folder it manages and builds the path from that. PCSX2 lets
// the user point at the copy they already own, so the configured path IS the answer.
std::string GetLosslessDllPath() {
    return GSConfig.LsfgDllPath;
}

std::string GetShaderCachePath() {
    // Named for the build that translated it, so two builds sharing a data root keep one each. The
    // original name (CACHE_FILE_NAME, shared with Eden) is still what the prune matches on.
    const std::string_view base = std::string_view(CACHE_FILE_NAME).substr(0, std::string_view(CACHE_FILE_NAME).find('.'));
    const std::string stem = fmt::format("{}_{}", base, GSCacheFile::ShortName(LsfgCacheStamp().GetDigest()));
    GSCacheFile::PruneOtherIdentities(EmuFolders::Cache, base, stem, 2);
    return Path::Combine(EmuFolders::Cache, stem + ".cache");
}

bool DeclaresFloat16(const std::vector<u32>& words) {
    constexpr u32 OP_CAPABILITY = 17, FLOAT16 = 9;
    for (size_t i = 5; i + 1 < words.size() && (words[i] & 0xffff) == OP_CAPABILITY;) {
        const u32 count = words[i] >> 16;
        if (words[i + 1] == FLOAT16) {
            return true;
        }
        if (count == 0) {
            return false;
        }
        i += count;
    }
    return false;
}

LosslessStatus LoadShaderModules(ShaderModules& out_modules, bool fp16) {
    const std::string dll_path = GetLosslessDllPath();
    const std::string cache_path = GetShaderCachePath();

    // A hit needs no more of the DLL than a stat(). On a phone, reading it is several megabytes of IO
    // and a walk of its whole resource tree, for shaders that are already on disk.
    u64 stat_size = 0;
    u64 stat_mtime = 0;
    if (StatSource(dll_path, stat_size, stat_mtime) &&
        ReadShaderCache(cache_path, stat_size, stat_mtime, fp16, out_modules)) {
        return LosslessStatus::Ok;
    }

    std::vector<u8> image;
    const LosslessStatus read_status = ReadImageFile(dll_path, image);
    if (read_status != LosslessStatus::Ok) {
        return read_status;
    }

    ResourceSpans spans;
    const LosslessStatus parse_status = ParseShaderSpans(image, spans);
    if (parse_status != LosslessStatus::Ok) {
        return parse_status;
    }

    const std::optional<ShaderVariant> variant = SelectVariant(spans, fp16);
    if (!variant) {
        return LosslessStatus::MissingShaders;
    }

    const LosslessStatus translate_status = TranslateAll(spans, out_modules, *variant);
    if (translate_status != LosslessStatus::Ok) {
        return translate_status;
    }

    const CacheHeader header{
        .magic = CACHE_MAGIC,
        .version = CACHE_VERSION,
        .source_size = image.size(),
        .source_mtime = stat_mtime,
        .module_count = static_cast<u32>(out_modules.size()),
        .fp16 = fp16,
    };
    // A failed write is not an error: the data folder can be an SD card whose filesystem refuses
    // what a normal one allows (a Retroid Pocket Flip 2 reports flock ENOSYS there). Without a
    // cache the translation just runs again next launch, so the shaders are used either way.
    if (!WriteShaderCache(cache_path, header, out_modules)) {
        void(FileSystem::DeleteFilePath(cache_path.c_str()));
        Console.Warning("LSFG: could not write the shader cache '%s'; using the shaders uncached.", cache_path.c_str());
    }

    return LosslessStatus::Ok;
}

bool DllHasLsfg4(const std::string& path) {
    std::vector<u8> image;
    ResourceSpans spans;
    return ReadImageFile(path, image) == LosslessStatus::Ok &&
           ParseShaderSpans(image, spans) == LosslessStatus::Ok && HasDxbcShaders(spans, Lsfg4ShaderIds());
}

DllContents InspectDll(const std::string& path) {
    DllContents out;
    std::vector<u8> image;
    out.status = ReadImageFile(path, image);
    if (out.status != LosslessStatus::Ok) {
        return out;
    }
    ResourceSpans spans;
    out.status = ParseShaderSpans(image, spans);
    if (out.status != LosslessStatus::Ok) {
        return out;
    }
    const std::optional<ShaderVariant> variant = SelectVariant(spans, true);
    if (!variant) {
        out.status = LosslessStatus::MissingShaders;
        return out;
    }
    ShaderModules modules;
    out.status = TranslateAll(spans, modules, *variant);
    if (out.status == LosslessStatus::Ok) {
        out.shaders = static_cast<u32>(modules.size());
        out.lsfg4 = HasLsfg4(modules);
    }
    return out;
}

bool HasLsfg4(const ShaderModules& modules) {
    return std::ranges::all_of(Lsfg4ShaderIds(), [&](u32 id) { return modules.contains(id); });
}

} // namespace VideoCore::FrameGen
