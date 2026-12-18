#pragma once

/**
 * @file fixture_find.h
 * @brief The owner's fixture files, found by their bytes, never by name.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The fixtures are protected (AGENTS.md): no test names one. A suite that needs one of the owner's ROMs or
 * disks asks for it by what it is (its size and an FNV-1a hash of its bytes) in the folder it lives in, and
 * gets its path, or "" when no file there is that one: the suite then says only that it is missing.
 */

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace ooe::test::fixture
{
    /// A fixture file by its contents: its size in bytes and FNV-1a (64 bits) over them.
    struct Id
    {
        uint64_t size;
        uint64_t fnv;
    };

    inline constexpr Id IIE_ROM{16384, 0xCFB83FB48221D0B1ull};   // the enhanced IIe's ROM, $C000-$FFFF
    inline constexpr Id IIE_CHARS{4096, 0x53B307C881CC1C24ull};  // its video ROM (342-0265-A)
    inline constexpr Id DISK2_P5{256, 0x63ABBD5C4E74E4F9ull};    // the Disk II's 16-sector boot ROM (341-0027)
    inline constexpr Id DISK2_P6{256, 0xC8F59DAE160DC0B4ull};    // its sequencer (341-0028)
    inline constexpr Id DOS_DISK{143360, 0xB34049A3670CAB67ull}; // a DOS 3.3 .dsk whose HELLO runs a hi-res menu
    inline constexpr Id WOZ_DISK{234790, 0x243421AAAE8D777Bull}; // a WOZ that boots to a hi-res menu

    inline uint64_t fnv1a(const std::vector<uint8_t> &bytes)
    {
        uint64_t h = 0xcbf29ce484222325ull;
        for (const uint8_t b : bytes)
            h = (h ^ b) * 0x100000001b3ull;
        return h;
    }

    /// The path of the file in `folder` (not its subfolders) that is `id`, or "" if none is.
    inline std::string find(const std::string &folder, Id id)
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        {
            std::error_code e;
            if (!it->is_regular_file(e) || it->file_size(e) != id.size || e)
                continue;
            std::ifstream in(it->path(), std::ios::binary);
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (bytes.size() == id.size && fnv1a(bytes) == id.fnv)
                return it->path().string();
        }
        return "";
    }
} // namespace ooe::test::fixture
