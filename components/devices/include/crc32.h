#pragma once

/**
 * @file crc32.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The cards' CRC-32: CHECKSUM's and a firmware image's, sound revision 3's and the device protocol's.
 * @version 0.1.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The common one: polynomial $04C11DB7 reflected, from $FFFFFFFF, inverted at the end (the check value of
 * "123456789" is $CBF43926). Portable C++ with no emulator dependency, so a card's firmware (sound_fw.h) and the
 * device protocol's base (dp_card.h) share it. Moved here from sound_fw.h unchanged (oo-2's hw/plans/spec.md,
 * batch 6's 12: the record handling's portable part, shared).
 */

#include <cstddef>
#include <cstdint>

namespace ooe::emu
{
    class Crc32
    {
    public:
        void add(uint8_t b)
        {
            state_ ^= b;
            for (int i = 0; i < 8; ++i)
                state_ = (state_ >> 1) ^ (0xEDB88320u & (0u - (state_ & 1u)));
        }
        void add(const uint8_t *p, size_t n)
        {
            for (size_t i = 0; i < n; ++i)
                add(p[i]);
        }
        uint32_t value() const { return ~state_; }
        static uint32_t of(const uint8_t *p, size_t n)
        {
            Crc32 c;
            c.add(p, n);
            return c.value();
        }

    private:
        uint32_t state_{0xFFFFFFFFu};
    };
} // namespace ooe::emu
