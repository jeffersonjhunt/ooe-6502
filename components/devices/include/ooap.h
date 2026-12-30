#pragma once

/**
 * @file ooap.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-AP, the OO-2's math card (module 5, ID $51), on the device protocol's base: its scalar unit.
 * @version 0.3.0
 * @date 2026-12-29
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The card is the ooap repository's (its docs/spec.md and contracts/host.md; release ooap-0.6, vendored in
 * ooap/0.6/, whose host contract is 0.3); this is its model of host 0.3: the card's identity, its own registers, a
 * high-level engine (HLE) for the scalar commands (APE1, APE2) and the built-in jobs (APE3, ooap_jobs.cpp) as ooap's
 * reference model gives them (its vectors are 0.5's, unchanged at 0.6), in integers only (ooap_math.h), and the
 * microcode engine (ooap_engine.h) for a microcode overlay's operations (APE4, ooe-6502 issues 136 and 139; ooap
 * issue 29, D9). The base (dp_card.h) is the rest: the rings, the handles over 256 KB of vector memory, the transfers
 * (MEM_WRITE and MEM_READ, a word at a time with WIDE, on the OO-2's DMA channel 4).
 *
 *   $01 VER      $51's revision, 1, and the booted image's .MC revision (2 for ap.mc 0.6; 0 if it was refused)
 *   $02 STATUS   BUSY DONE ERR IRQ JOBS IDLE HALTED UCODE (bit 7 first)
 *   $03 CONTROL  SINGLE IACK . ROUND IEN STEP RUN RESET; $02 after a reset
 *   $04 CMD      written: a scalar command; $05 REGSEL, $06 FMT: written, its registers and OPBUF's format
 *   $07 ERRCODE  INEXACT NOUCODE . BADOP OPERR DZ UNF OVF
 *   $08-$0F OPBUF   $1A-$1B UPC: the engine's, its bank in bit 12   $1C-$1D UBRK: the engine halts there
 *   $20-$2F OVINFO: OVSTAT OVREV OVCALLS OVCRC OVNAME, the loaded overlay (none: 0, the name spaces)
 *   $40-$5F TEXT   $7F ID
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
 * SINGLE and by the correctly rounded read and the fewest digits in the others (APE2). A built-in JOB (DP_FEATURES's
 * JOBS) runs at once when the ring reaches it, its REPLY the next event, with its results whatever its status (APE3);
 * the spec's microcycles for a built-in job aren't kept yet.
 *
 * Overlays (DP_FEATURES's OVERLAYS; ooap's contracts/host.md, UCLOAD, OVINFO and JOB on an overlay op): UCLOAD
 * ($30) checks its command (E_PARAM changes nothing), empties bank 1 (OOAP_U_EMPTY, or at its transfer's open) and
 * takes the file by open_transfer_into(); at XFERDONE the file is checked whole and only then are the entries and
 * OVINFO written, or it is refused with E_DATA or E_UCNEED and its reason at +4, and bank 1 left empty, as after an
 * XABORT or any reset during the transfer. The words go into the control store at the transfer's end with the
 * entries, not as they arrive: nothing the host can see differs. Every JOB waits while the transfer is open. An
 * overlay op ($80-$BF) has the front end's checks (E_NOUCODE, E_BADJOB, E_HANDLE, E_RANGE over its whole run), then
 * runs on the engine over bank 0's image (the vendored ap.mc, compiled in): a microword a card clock cycle, the JOB
 * holding the ring until its last microcycle, whose tick its REPLY comes at. A scalar command written while it runs
 * is BUSY at once and served at the overlay's jnext (the CJV in `serve`) by the HLE, its microcycles spent by the
 * engine, which then sets the scratch state a routine may change to one fixed pattern (ooap issue 29, RD29-14).
 * R0-R7 and OPBUF go from the HLE to the engine at the job's start and after each command served, and the registers
 * the overlay changed come back at its end and at each command served, rounded to the HLE's 32 bits (truncated) and
 * MBF's range. CONTROL's RUN
 * clear halts the engine between microcycles (COND E, the host's halt request, reads it) and STEP runs one; UBRK
 * halts it before the word at its address. CONTROL's RESET leaves a running overlay job to go on; DP_CTRL's RESET
 * stops it with no REPLY, and keeps a loaded overlay. DP_FEATURES's OVERLAYS is clear if the compiled-in image is
 * refused at boot, as UCLOAD and the overlay ops are then (the vendored ap.mc boots: test_ooap_regs reads it set).
 *
 * The model's limits on an overlay, where the card would differ (R150-2, R150-3):
 * - A register the overlay changed comes back to the built-in code as the HLE holds it: its mantissa's top 32 bits,
 *   truncated, without the engine's guard, round and sticky bits, and past MBF's range 0 or its largest, with no flag.
 *   A command the HLE serves, or the next one, then rounds from that, not from what the engine held.
 * - What an overlay writes to OPBUF or TEXT stays in the engine: the host's OPBUF and TEXT are the built-in code's,
 *   as the last command left them.
 *
 * Where the spec says nothing, the model: ignores a CMD written while BUSY; takes REGSEL's nibbles by their low 3
 * bits; gives NOP and a refused command one microcycle (a command with the firmware not up, none); writes only the
 * bytes of OPBUF a format has; keeps the registers R0-R7, OPBUF and TEXT through every reset but FWRESTART and
 * power-on.
 */

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "dp_card.h"
#include "ooap_engine.h"
#include "ooap_math.h"

namespace ooe::emu
{
    class Ooap : public DpCard
    {
    public:
        static constexpr uint8_t ID = 0x51;
        static constexpr uint16_t DEVICE = 0x0051;
        /// The host contract's version the model implements (DP_FWVER), and its build.
        static constexpr uint8_t HOST_MAJOR = 0, HOST_MINOR = 3;
        static constexpr uint16_t BUILD = 1;
        static constexpr uint16_t MEMSIZE = 4; ///< 256 KB of vector memory
        static constexpr uint32_t SLOT = 8;    ///< the handles' allocation unit
        static constexpr uint64_t HZ = 25'000'000; ///< the FPGA card's clock
        /// SELFTEST's class bits: vector memory, the control store, the slices, the constant ROM.
        static constexpr uint32_t SELFTEST_BITS = 0x0F;

        static constexpr uint32_t VER = 0x01, STATUS = 0x02, CONTROL = 0x03, CMD = 0x04, REGSEL = 0x05, FMT = 0x06,
                                  ERRCODE = 0x07, OPBUF = 0x08, UPC = 0x1A, UBRK = 0x1C, OVINFO = 0x20,
                                  OVINFO_SIZE = 16, TEXT = 0x40, TEXT_SIZE = 32;
        static constexpr uint8_t ST_BUSY = 0x80, ST_DONE = 0x40, ST_ERR = 0x20, ST_IRQ = 0x10, ST_JOBS = 0x08,
                                 ST_IDLE = 0x04, ST_HALTED = 0x02, ST_UCODE = 0x01;
        static constexpr uint8_t CT_RESET = 0x01, CT_RUN = 0x02, CT_STEP = 0x04, CT_IEN = 0x08, CT_ROUND = 0x10,
                                 CT_IACK = 0x40, CT_SINGLE = 0x80;
        static constexpr uint8_t CONTROL_INIT = CT_RUN;
        /// JOB, the class's command (LEN 24, 4 bytes of results), and the class's errors in its REPLY.
        static constexpr uint8_t JOB = 0x20, JOB_LEN = 24, JOB_RESULTS = 4;
        static constexpr uint8_t E_OVF = 0x40, E_UNF = 0x41, E_DZ = 0x42, E_OPERR = 0x43, E_BADJOB = 0x44,
                                 E_NOUCODE = 0x45, E_UCNEED = 0x46;
        /// UCLOAD (LEN 8: +0 the bank, 1; +1 its flags, U_EMPTY; +4-7 the file's length) and its limits.
        static constexpr uint8_t UCLOAD = 0x30, UCLOAD_LEN = 8, U_EMPTY = 0x01;
        static constexpr uint32_t UCLOAD_MIN = 69, UCLOAD_MAX = 38400;
        /// DP_FEATURES's byte 2: JOB works; UCLOAD works.
        static constexpr uint8_t F_JOBS = 0x01, F_OVERLAYS = 0x02;

        /// A card whose clock is `clock`.
        explicit Ooap(timebase::ClockDomain clock = *timebase::ClockDomain::rational({HZ, 1}));

        /// The microcode engine, as the card has it (bank 0's image, the overlay, the datapath), for a test or a tool.
        const ooap::Engine &engine() const { return engine_; }
        /// Bank 0's image, compiled in: the vendored ap.mc (ooap/<release>/ap.mc).
        static const std::vector<uint8_t> &firmware_image();

    protected:
        uint8_t own_peek(uint32_t offset) const override;
        void own_write(uint32_t offset, uint8_t data) override;
        bool own_irq() const override { return irq_ && (control_ & CT_IEN); }
        void class_reset() override;
        void class_empty() override;
        uint32_t class_selftest(uint32_t asked) override { return asked & SELFTEST_BITS; }
        void class_advance(Tick t) override;
        Tick class_next_event() const override;
        /// JOB (ooap_jobs.cpp).
        Outcome class_command(const Command &c, Reply &r) override;
        int class_args(uint8_t op) const override { return op == JOB ? JOB_LEN : op == UCLOAD ? UCLOAD_LEN : -1; }
        bool class_opens(uint8_t op) const override { return op == UCLOAD; }
        /// UCLOAD's transfer ends: the file checked whole, the overlay written or refused, the reason at +4.
        void class_transfer_result(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more) override;
        unsigned class_results(uint8_t op) const override { return op == JOB ? JOB_RESULTS : 0; }
        /// A job's REPLY has its results whatever its status: the elements done and the first exception's.
        bool class_results_with_error(uint8_t op) const override { return op == JOB; }
        /// JOB's A, B and D; UCLOAD names none.
        void class_names(const Command &c, std::vector<uint16_t> &out) const override;

    private:
        /// The scalar unit's state a command changes: its results wait here until the command ends.
        struct State
        {
            std::array<ooap::Value, 8> r{};
            ooap::Bytes opbuf{};
            std::array<uint8_t, TEXT_SIZE> text{};
        };

        /// An overlay job on the engine: none, running (its JOB holds the ring), or ended (its REPLY waits).
        enum class Overlay : uint8_t
        {
            Idle,
            Running,
            Ended,
        };
        /// What OVINFO shows: the loaded overlay, or none.
        struct OvInfo
        {
            bool loaded{false};
            uint8_t revision{0};
            uint16_t calls{0};
            uint32_t crc{0};
            std::string name;
        };

        void reset_scalar();
        void write_control(uint8_t data);
        void start(uint8_t cmd);
        /// Run `cmd` on `next_`, by REGSEL `regsel`, FMT `fmt` and CONTROL `control`. @return its microcycles
        unsigned run(uint8_t cmd, uint8_t regsel, uint8_t fmt, uint8_t control, uint8_t &err);
        void finish();
        /// The card's clock cycle that starts at or first after now.
        timebase::Cycles edge() const;

        // overlays (ooap.cpp)
        Outcome ucload(const Command &c, Reply &r);
        void empty_overlay();
        void boot_engine();
        /// An overlay op's JOB: refused (its status, nothing written) or started on the engine (0).
        uint8_t start_overlay_job(const Command &c);
        /// The engine runs now: an overlay job, or a command handed to it, with RUN set and no breakpoint met.
        bool engine_runs() const;
        void engine_step();
        /// R0-R7 and OPBUF from the HLE to the engine; and back, the registers the engine changed.
        void to_engine();
        void from_engine();
        /// OPBUF and TEXT to the engine, not the registers.
        void buffers_to_engine();
        /// After a command served at an overlay's jnext: only what it wrote goes back to the engine (R150-1).
        void served_to_engine();

        timebase::ClockDomain clock_;
        State state_{}, next_{};
        uint16_t ubrk_{0};
        uint8_t control_{CONTROL_INIT}, regsel_{0}, fmt_{0};
        uint8_t errcode_{0}, next_err_{0};
        bool busy_{false}, done_{false}, irq_{false};
        timebase::Cycles end_{0};  ///< busy and running: the card's cycle the command ends at
        timebase::Cycles left_{0}; ///< busy and halted: the microcycles it still needs

        ooap::Engine engine_;
        bool firmware_ok_{false};
        uint8_t firmware_revision_{0}; ///< the booted image's .MC revision, VER's low nibble (0: none booted)
        OvInfo ovinfo_{};
        std::vector<uint8_t> load_; ///< UCLOAD's file as its transfer brings it
        bool loading_{false};       ///< UCLOAD's transfer is open
        Overlay overlay_{Overlay::Idle};
        ooap::Engine::JobEnd ended_{};
        timebase::Cycles engine_at_{0}; ///< the card's cycle the engine's next microcycle ends at
        bool cmd_in_engine_{false};     ///< the command BUSY is the engine's to serve (written while it ran)
        uint8_t cmd_{0}, cmd_regsel_{0}, cmd_fmt_{0}, cmd_control_{0}; ///< that command, as written
        /// R0-R7 as last put in the engine (mantissa, exponent, sign), to see which the overlay changed.
        std::array<std::array<uint64_t, 3>, 8> put_{};
        /// R0-R7 as the served command found them, to see which it wrote.
        std::array<ooap::Value, 8> served_{};
    };
} // namespace ooe::emu
