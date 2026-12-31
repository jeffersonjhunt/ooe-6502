#pragma once

/**
 * @file ooap.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-AP, the OO-2's math card (module 5, ID $51), on the device protocol's base: its scalar unit, its jobs
 *        and its direct mode.
 * @version 0.4.0
 * @date 2026-12-30
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The card is the ooap repository's (its docs/spec.md and contracts/host.md; release ooap-0.7, vendored in
 * ooap/0.7/, whose host contract is 0.4); this is its model of host 0.4, the 0.7 card (ooe-6502 issue 159; ooap issue
 * 46): the card's identity, its own registers, a high-level engine (HLE) for the scalar commands (APE1, APE2), the
 * built-in jobs (ooap_builtin.cpp, ooap_job.h) and the direct mode (ooap_direct.cpp) as ooap's reference model gives
 * them, in integers only (ooap_math.h, ooap_lanes.h), and the microcode engine (ooap_engine.h) for a microcode
 * overlay's operations (APE4, ooe-6502 issues 136 and 139; ooap issue 29, D9). The base (dp_card.h) is the rest: the
 * rings, the handles over 1 MB of vector memory, the transfers (MEM_WRITE and MEM_READ, a word at a time with WIDE,
 * on the OO-2's DMA channel 4).
 *
 *   $01 VER      $51's revision, 1, and the booted image's .MC revision (3 for ap.mc 0.7; 0 if it was refused)
 *   $02 STATUS   BUSY DONE ERR IRQ JOBS IDLE HALTED UCODE (bit 7 first)
 *   $03 CONTROL  SINGLE IACK . ROUND IEN STEP RUN RESET; $02 after a reset
 *   $04 CMD      written: a scalar command; $05 REGSEL, $06 FMT: written, its registers and OPBUF's format
 *   $07 ERRCODE  INEXACT NOUCODE . BADOP OPERR DZ UNF OVF
 *   $08-$0F OPBUF   $10 PRECMD: a command the write of $0F starts   $1A-$1B UPC: the engine's, its bank in bit 12
 *   $1C-$1D UBRK: the engine halts there
 *   $20-$2F OVINFO: OVSTAT OVREV OVCALLS OVCRC OVNAME, the loaded overlay (none: 0, the name spaces)
 *   $30-$3F DWIN: the direct mode's window   $40-$5F TEXT
 *   $60-$61 DIN   $64-$65 DWPTR   $66-$67 DRPTR   $68-$6B DOP   $6C DRUN   $6D DSTAT   $6E DERR   $6F VL
 *   $70-$74 DSEEK   $75-$76 DELEM   $77 DPSTEP   $78 DCTL   $7F ID
 *
 * The rest, and the write-only registers, read $FF.
 *
 * Time: the card's clock is its own (`hz`, 25 MHz unless the machine file says), a rational domain on the master
 * tick. A command is BUSY from its CMD write (or PRECMD's start), starts at the card's next clock edge and takes the
 * spec's microcycles (section 7's table: FADD and FMUL 8 on the one-cycle multiplier); what it changes shows, with DONE
 * and IRQ, at the tick it ends. CONTROL's RUN clear stops the count, and STEP moves it one microcycle.
 *
 * UCODE follows READY: the HLE stands for the resident microcode, every scalar command included: the transcendentals
 * by the card's own CORDIC (ooap's ref.card, bit for bit), FTOA and ATOF by GW-BASIC's STR$ and VAL in MBF mode with
 * SINGLE and by the correctly rounded read and the fewest digits in the others (APE2). FXDIV sets OPERR and DZ where
 * id's FixedDiv has no answer (host 0.4, D1). A built-in JOB (DP_FEATURES's JOBS; LEN 44: widths, rows, the address
 * units' modes, typed integers) runs at once when the ring reaches it, its REPLY the next event, with its results
 * whatever its status (APE3); the spec's microcycles for a built-in job aren't kept yet.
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
 * The direct mode (host 0.4, "The direct mode"): sixteen vector registers of 64 bytes beside vector memory; DIN and
 * DSEEK's writes, the window DWIN (no side effect on reading), a SIMD instruction issued by DOP's last byte and run by
 * the lane unit (ooap_lanes.h), and prepared programs (PROG_DEF $21, PROG_FREE $22) run by DRUN or AUTO, whose JOB
 * steps may name the registers as handle $FFFF. A run's steps go one after another in the card's microcycles (DOP's
 * or DRUN's issue 3, a lane slot 1, a JOB step's hand-off 10 and its start 20, 2 an element), each step's effects
 * made at its start; a JOB step waits while an overlay's ring job runs, and a ring JOB waits while a JOB step does (a
 * built-in ring job runs at once, so only an overlay's is ever under way). Its errors, its first-error rule and its
 * reset table are the contract's; MEM_FREE of a handle a program names is E_BUSY, and MEM_ALLOC of $FFFF E_HANDLE.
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
 * power-on. In the direct mode: a DSEEK is taken when its last byte ($74) is written; VLD, VST and VGATHER with no
 * seek on are E_HANDLE; VGATHER's table starts at the seek's offset; VSHUF's index past the register's lanes gives 0;
 * CONTROL's RUN doesn't halt a direct run; a MEM_ transfer behind an overlay's ring job waits for it, as any command
 * does (what a host sees is the same as the card's running it beside, but for the time).
 */

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "dp_card.h"
#include "ooap_engine.h"
#include "ooap_job.h"
#include "ooap_math.h"

namespace ooe::emu
{
    class Ooap : public DpCard
    {
    public:
        static constexpr uint8_t ID = 0x51;
        static constexpr uint16_t DEVICE = 0x0051;
        /// The host contract's version the model implements (DP_FWVER), and its build.
        static constexpr uint8_t HOST_MAJOR = 0, HOST_MINOR = 4;
        static constexpr uint16_t BUILD = 1;
        static constexpr uint16_t MEMSIZE = 16; ///< 1 MB of vector memory (host 0.4)
        static constexpr uint32_t SLOT = 8;    ///< the handles' allocation unit
        static constexpr uint64_t HZ = 25'000'000; ///< the FPGA card's clock
        /// SELFTEST's class bits: vector memory, the control store, the slices, the constant ROM.
        static constexpr uint32_t SELFTEST_BITS = 0x0F;

        static constexpr uint32_t VER = 0x01, STATUS = 0x02, CONTROL = 0x03, CMD = 0x04, REGSEL = 0x05, FMT = 0x06,
                                  ERRCODE = 0x07, OPBUF = 0x08, PRECMD = 0x10, UPC = 0x1A, UBRK = 0x1C,
                                  OVINFO = 0x20, OVINFO_SIZE = 16, DWIN = 0x30, DWIN_SIZE = 16, TEXT = 0x40,
                                  TEXT_SIZE = 32;
        /// The direct mode's registers (host 0.4).
        static constexpr uint32_t DIN = 0x60, DWPTR = 0x64, DRPTR = 0x66, DOP = 0x68, DRUN = 0x6C, DSTAT = 0x6D,
                                  DERR = 0x6E, VL = 0x6F, DSEEK = 0x70, DELEM = 0x75, DPSTEP = 0x77, DCTL = 0x78;
        static constexpr uint8_t DS_BUSY = 0x80, DS_DONE = 0x40, DS_ERR = 0x20, DS_IRQ = 0x10, DS_CLASS = 0x0F;
        static constexpr uint8_t DC_IEN = 0x01, DC_IACK = 0x40;
        static constexpr unsigned VREGS = 16, VREG_SIZE = 64, VL_INIT = 16, PROGS = 31, PROG_STEPS = 64;
        static constexpr uint16_t VREG_HANDLE = 0xFFFF; ///< a program's JOB step names the vector registers by it
        static constexpr uint8_t ST_BUSY = 0x80, ST_DONE = 0x40, ST_ERR = 0x20, ST_IRQ = 0x10, ST_JOBS = 0x08,
                                 ST_IDLE = 0x04, ST_HALTED = 0x02, ST_UCODE = 0x01;
        static constexpr uint8_t CT_RESET = 0x01, CT_RUN = 0x02, CT_STEP = 0x04, CT_IEN = 0x08, CT_ROUND = 0x10,
                                 CT_IACK = 0x40, CT_SINGLE = 0x80;
        static constexpr uint8_t CONTROL_INIT = CT_RUN;
        /// JOB, the class's command (LEN 44, 4 bytes of results), PROG_DEF and PROG_FREE (host 0.4), and the class's
        /// errors in a REPLY.
        static constexpr uint8_t JOB = 0x20, JOB_LEN = 44, JOB_RESULTS = 4, PROG_DEF = 0x21, PROG_FREE = 0x22,
                                 PROG_FREE_LEN = 2;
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
        bool own_irq() const override { return (irq_ && (control_ & CT_IEN)) || (dirq_ && (dctl_ & DC_IEN)); }
        void class_reset() override;
        void class_empty() override;
        uint32_t class_selftest(uint32_t asked) override { return asked & SELFTEST_BITS; }
        void class_advance(Tick t) override;
        Tick class_next_event() const override;
        /// JOB (ooap_jobs.cpp).
        Outcome class_command(const Command &c, Reply &r) override;
        int class_args(uint8_t op) const override
        {
            return op == JOB         ? JOB_LEN
                   : op == UCLOAD    ? UCLOAD_LEN
                   : op == PROG_DEF  ? static_cast<int>(dp::ARGS_MAX)
                   : op == PROG_FREE ? PROG_FREE_LEN
                                     : -1;
        }
        bool class_opens(uint8_t op) const override { return op == UCLOAD; }
        /// UCLOAD's transfer ends: the file checked whole, the overlay written or refused, the reason at +4.
        void class_transfer_result(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more) override;
        unsigned class_results(uint8_t op) const override { return op == JOB ? JOB_RESULTS : 0; }
        /// A job's REPLY has its results whatever its status: the elements done and the first exception's.
        bool class_results_with_error(uint8_t op) const override { return op == JOB; }
        /// JOB's A, B and D; UCLOAD names none.
        void class_names(const Command &c, std::vector<uint16_t> &out) const override;
        /// The direct mode's resets (ooap_direct.cpp): STOP's, FREEALL's, and a handle a program names.
        void class_stop() override;
        void class_free_all() override;
        /// A program's overlay step runs on the engine, asked to stop (FREEALL waits for it: R161-2).
        bool class_stopping() const override { return run_.on && run_.engine; }
        uint8_t class_free_refused(uint16_t h) const override;
        uint8_t class_alloc_refused(uint16_t h) const override { return h == VREG_HANDLE ? dp::E_HANDLE : 0; }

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
        /// An overlay op's JOB record (44 bytes): refused (its status, nothing written) or started on the engine
        /// (0); `direct` a program's step, whose operands may name the reserved handle; `check_only` the checks alone
        /// (PROG_DEF's).
        uint8_t start_overlay_job(const uint8_t *rec, bool direct, bool check_only = false);
        /// The engine runs a job: the ring's overlay op, or a program's overlay step.
        bool engine_job() const { return overlay_ == Overlay::Running || direct_engine_; }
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
        bool direct_engine_{false};     ///< the engine runs a direct program's overlay step
        uint8_t cmd_{0}, cmd_regsel_{0}, cmd_fmt_{0}, cmd_control_{0}; ///< that command, as written
        /// R0-R7 as last put in the engine (mantissa, exponent, sign), to see which the overlay changed.
        std::array<std::array<uint64_t, 3>, 8> put_{};
        /// R0-R7 as the served command found them, to see which it wrote.
        std::array<ooap::Value, 8> served_{};
        uint8_t precmd_{0};

        // ---- the direct mode (ooap_direct.cpp) ------------------------------------------------------------------
        /// A program's step: its tag (1 DOP, 2 JOB) and its body.
        struct Step
        {
            uint8_t tag{0};
            std::array<uint8_t, JOB_LEN> body{};
        };
        struct Program
        {
            bool defined{false}, autorun{false};
            uint8_t in{0}, out{0xFF};
            std::vector<Step> steps;
        };
        /// A run under way: a lone DOP's, or a program's.
        struct Run
        {
            bool on{false}, lone{false};
            uint8_t prog{0};
            std::vector<Step> steps;
            size_t next{0};          ///< the step that starts at `at`; steps.size(): the run ends at `at`
            timebase::Cycles at{0};  ///< the card's cycle the next step starts (or the run ends) at
            bool waiting{false};     ///< a JOB step waits for the ring's overlay job to end
            bool job_step{false};    ///< a JOB step's microcycles are under way (it holds the address units)
            uint8_t status{0};       ///< its first exception's status, for DERR at its end
            bool engine{false};      ///< an overlay step runs on the engine: the run goes on at its end
            bool stopping{false};    ///< STOP came during the engine's step: the run stops at its end
        };

        Outcome prog_def(const Command &c, Reply &r);
        Outcome prog_free(const Command &c, Reply &r);
        uint8_t direct_peek(uint32_t o) const;
        /// @return whether `o` is a direct register (written here)
        bool direct_write(uint32_t o, uint8_t data);
        void din(uint8_t data);
        void write_seek();
        /// DOP's +0-1 as the card checks them at its issue or its PROG_DEF (not VL): 0 or E_BADJOB.
        static uint8_t dop_refused(const uint8_t *d);
        /// A JOB step's checks at its PROG_DEF: 0 or its refusal.
        uint8_t job_step_refused(const uint8_t *rec);
        void issue(std::vector<Step> steps, bool lone, uint8_t prog);
        /// The run's next step, now; or its end.
        void run_step();
        void end_run();
        /// A run waiting for the ring's overlay job or UCLOAD's transfer goes on from now, if neither still holds it.
        void resume_direct();
        /// A program's overlay step ended on the engine: its exception kept, and the run goes on (or stops).
        void direct_step_ended(const ooap::Engine::JobEnd &end);
        /// Run a DOP on the registers: its microcycles, or 0 refused with `status`.
        unsigned exec_dop(const uint8_t *d, uint8_t &status);
        unsigned exec_job_step(const uint8_t *rec, uint8_t &status);
        /// The first error since the last issue wins (DERR); ERR and IRQ with it.
        void direct_error(uint8_t status);
        /// The first exception's class, lane or element, and step.
        void direct_exception(uint8_t status, uint16_t element);
        /// "Reset" in the reset table: the pointers at V0's byte 0, DSEEK off, VL 16, DCTL 0.
        void reset_pointers();
        /// The run stops with E_ABORTED (STOP, DP_CTRL's RESET).
        void abort_run();
        void clear_direct(); ///< FWRESTART, power-on: the registers 0, the programs freed, DSTAT 0
        ooap::Memory direct_memory();
        bool job_step_holds() const { return run_.on && (run_.job_step || run_.engine); }
        /// The run moves by its own time (not waiting for the ring's job, nor on the engine).
        bool run_timed() const { return run_.on && !run_.waiting && !run_.engine; }

        std::array<std::array<uint8_t, VREG_SIZE>, VREGS> vregs_{};
        std::array<Program, PROGS + 1> progs_{};
        Run run_{};
        uint8_t dw_byte_{0}, dw_reg_{0}, dr_byte_{0}, dr_reg_{0};
        bool din_full_{false};          ///< DIN wrote the register's last byte: the next is past it
        std::array<uint8_t, 5> seek_{}; ///< DSEEK as written: the handle, the byte offset
        bool seek_on_{false};           ///< a good seek: DIN writes go there, VLD and VST use it
        bool seek_bad_{false};          ///< a refused seek: DIN writes are dropped
        uint32_t seek_at_{0};           ///< the seek's offset now (DIN's writes step it)
        uint8_t vl_{VL_INIT}, dctl_{0};
        std::array<uint8_t, 4> dop_{};
        bool ddone_{false}, dirq_{false};
        uint8_t dclass_{0}, derr_{0}, dpstep_{0xFF};
        uint16_t delem_{0xFFFF};
    };
} // namespace ooe::emu
