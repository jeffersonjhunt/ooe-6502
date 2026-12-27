#pragma once

/**
 * @file cpu65816_detail.h
 * @brief The 65816 core's small helpers, private to its sources (cpu65816.cpp, cpu65816_resumable.cpp).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include <cstdint>

#include "bus_cycle.h"

namespace ooe::emu
{
    namespace
    {
        constexpr uint8_t VDA = BusCycle::STATUS_VDA;
        constexpr uint8_t VPA = BusCycle::STATUS_VPA;
        constexpr uint8_t lo8(unsigned v) { return static_cast<uint8_t>(v & 0xFF); }
        constexpr uint8_t hi8(unsigned v) { return static_cast<uint8_t>((v >> 8) & 0xFF); }
        constexpr uint32_t bank0(unsigned a) { return static_cast<uint16_t>(a); }
    } // namespace
} // namespace ooe::emu
