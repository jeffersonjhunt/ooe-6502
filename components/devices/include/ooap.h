#pragma once

/**
 * @file ooap.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-AP, the OO-2's math card (module 5, ID $51), on the device protocol's base: its scalar unit.
 * @version 0.1.0
 * @date 2026-12-08
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The card is the ooap repository's (its docs/spec.md and contracts/host.md, release ooap-0.3, vendored in
 * ooap/0.3/); this is its model's first step, APE1: the card's identity, its own registers, and a high-level engine
 * (HLE) for the scalar commands ooap-0.3's reference model covers, in integers only (ooap_math.h). The base
 * (dp_card.h) is the rest: the rings, the handles over 256 KB of vector memory, the transfers.
 *
 *   $01 VER      $51's revision, 1, and the microcode's: 0, there is none yet
 *   $02 STATUS   BUSY DONE ERR IRQ JOBS IDLE HALTED UCODE (bit 7 first)
 *   $03 CONTROL  SINGLE IACK . ROUND IEN STEP RUN RESET; $02 after a reset
 *   $04 CMD      written: a scalar command; $05 REGSEL, $06 FMT: written, its registers and OPBUF's format
 *   $07 ERRCODE  INEXACT NOUCODE . BADOP OPERR DZ UNF OVF
 *   $08-$0F OPBUF   $1A-$1B UPC (0: no microcode)   $1C-$1D UBRK (kept; nothing meets it)   $40-$5F TEXT   $7F ID
 *
 * The rest, and the write-only registers, read $FF.
 *
 * Time: the card's clock is its own (`hz`, 25 MHz unless the machine file says), a rational domain on the master
 * tick. A command is BUSY from its CMD write, starts at the card's next clock edge and takes the spec's microcycles
 * (section 7's table); what it changes shows, with DONE and IRQ, at the tick it ends. CONTROL's RUN clear stops the
 * count, and STEP moves it one microcycle.
 *
 * UCODE follows READY: the HLE stands for the resident microcode, every scalar command included: the transcendentals
 * by the card's own CORDIC (ooap's ref.card, bit for bit), FTOA and ATOF by GW-BASIC's STR$ and VAL in MBF mode with
 * SINGLE and by the correctly rounded read and the fewest digits in the others (APE2). UCLOAD is APE4's: its feature
 * bit is clear, and the base answers E_UNKNOWN.
 *
 * Where the spec says nothing, the model: ignores a CMD written while BUSY; takes REGSEL's nibbles by their low 3
 * bits; gives NOP and a refused command one microcycle (a command with the firmware not up, none); writes only the
 * bytes of OPBUF a format has; keeps the registers R0-R7, OPBUF and TEXT through every reset but FWRESTART and
 * power-on.
 */

#include <array>
#include <cstdint>

#include "dp_card.h"
#include "ooap_math.h"

namespace ooe::emu
{
    class Ooap : public DpCard
    {
    public:
        static constexpr uint8_t ID = 0x51;
        static constexpr uint16_t DEVICE = 0x0051;
        /// The host contract's version the model implements (DP_FWVER), and its build.
        static constexpr uint8_t HOST_MAJOR = 0, HOST_MINOR = 1;
        static constexpr uint16_t BUILD = 1;
        static constexpr uint16_t MEMSIZE = 4; ///< 256 KB of vector memory
        static constexpr uint32_t SLOT = 8;    ///< the handles' allocation unit
        static constexpr uint64_t HZ = 25'000'000; ///< the FPGA card's clock
        /// SELFTEST's class bits: vector memory, the control store, the slices, the constant ROM.
        static constexpr uint32_t SELFTEST_BITS = 0x0F;

        static constexpr uint32_t VER = 0x01, STATUS = 0x02, CONTROL = 0x03, CMD = 0x04, REGSEL = 0x05, FMT = 0x06,
                                  ERRCODE = 0x07, OPBUF = 0x08, UPC = 0x1A, UBRK = 0x1C, TEXT = 0x40, TEXT_SIZE = 32;
        static constexpr uint8_t ST_BUSY = 0x80, ST_DONE = 0x40, ST_ERR = 0x20, ST_IRQ = 0x10, ST_IDLE = 0x04,
                                 ST_HALTED = 0x02, ST_UCODE = 0x01;
        static constexpr uint8_t CT_RESET = 0x01, CT_RUN = 0x02, CT_STEP = 0x04, CT_IEN = 0x08, CT_ROUND = 0x10,
                                 CT_IACK = 0x40, CT_SINGLE = 0x80;
        static constexpr uint8_t CONTROL_INIT = CT_RUN;

        /// A card whose clock is `clock`.
        explicit Ooap(timebase::ClockDomain clock = *timebase::ClockDomain::rational({HZ, 1}));

    protected:
        uint8_t own_peek(uint32_t offset) const override;
        void own_write(uint32_t offset, uint8_t data) override;
        bool own_irq() const override { return irq_ && (control_ & CT_IEN); }
        void class_reset() override;
        void class_empty() override;
        uint32_t class_selftest(uint32_t asked) override { return asked & SELFTEST_BITS; }
        void class_advance(Tick t) override;
        Tick class_next_event() const override;

    private:
        /// The scalar unit's state a command changes: its results wait here until the command ends.
        struct State
        {
            std::array<ooap::Value, 8> r{};
            ooap::Bytes opbuf{};
            std::array<uint8_t, TEXT_SIZE> text{};
        };

        void reset_scalar();
        void write_control(uint8_t data);
        void start(uint8_t cmd);
        /// Run `cmd` on `next_`. @return its microcycles
        unsigned run(uint8_t cmd, uint8_t &err);
        void finish();
        /// The card's clock cycle that starts at or first after now.
        timebase::Cycles edge() const;

        timebase::ClockDomain clock_;
        State state_{}, next_{};
        uint16_t ubrk_{0};
        uint8_t control_{CONTROL_INIT}, regsel_{0}, fmt_{0};
        uint8_t errcode_{0}, next_err_{0};
        bool busy_{false}, done_{false}, irq_{false};
        timebase::Cycles end_{0};  ///< busy and running: the card's cycle the command ends at
        timebase::Cycles left_{0}; ///< busy and halted: the microcycles it still needs
    };
} // namespace ooe::emu
