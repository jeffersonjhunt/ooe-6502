#pragma once

/**
 * @file ooap_job.h
 * @brief The OO-AP's built-in job operations, apart from where their operands live (ooap_jobs.cpp).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * A ring's JOB names handles of vector memory; a prepared program's JOB step may also name the vector registers
 * (handle $FFFF, OOAP_VREG_HANDLE). So a job is run over a Memory, which says where a handle's bytes are.
 */

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "ooap_math.h"

namespace ooe::emu::ooap
{
    /// JOB's 44 bytes (contracts/host.md, "JOB", host 0.4).
    struct Job
    {
        struct Operand
        {
            uint16_t handle{0};
            int64_t first{0}, stride{0}, pitch{0};
        };
        uint8_t op{0}, flags{0}, widths{0}, fmt{0}, scalar{0}, modes{0};
        uint16_t count{0}, rows{0}, param{0}, reserved{0};
        std::array<Operand, 3> opd{}; ///< A, B, D

        static Job parse(const uint8_t *b);
        /// An operand's element width in bytes (`o`: 0 A, 1 B, 2 D), and its mode.
        unsigned width(unsigned o) const { return WIDTH_BYTES[(widths >> (2 * o)) & 3]; }
        unsigned mode(unsigned o) const { return (modes >> (2 * o)) & 3; }
        static constexpr unsigned WIDTH_BYTES[4] = {8, 4, 2, 1};
    };

    /// A handle's bytes, or none.
    struct Span
    {
        uint8_t *data{nullptr};
        uint32_t size{0};
    };
    using Memory = std::function<bool(uint16_t handle, Span &out)>;

    /// The REPLY of a job: its status, the elements done and the first exception's element.
    struct JobReply
    {
        uint8_t status{0};
        uint16_t done{0}, first{0xFFFF};
    };

    /// The built-in operation's checks, before anything is written: 0, or the refusal (E_BADJOB, E_HANDLE, E_RANGE).
    uint8_t check_job(const Job &j, const Memory &mem);
    /// Checked, then run in `mode` on `regs` (R0-R7) over `mem`.
    JobReply run_job(const Job &j, Mode mode, std::array<Value, 8> &regs, const Memory &mem);
    /// The handles the operation's operands name (those it uses).
    std::vector<uint16_t> job_handles(const Job &j);
    /// The job's elements in all, COUNT x ROWS.
    uint32_t job_elements(const Job &j);
} // namespace ooe::emu::ooap
