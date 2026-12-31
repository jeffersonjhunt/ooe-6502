#pragma once

/**
 * @file ooap_engine.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-AP's microcode engine: the Am2901 slices, the Am2910 sequencer, the address units, and the trace.
 * @version 0.3.0
 * @date 2026-12-30
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * ooe-6502 issue 136 (APE4a; ooap issue 29's design, D9). The card's datapath as ooap's docs/spec.md, section 8, and
 * docs/microword.md describe it, one microword a card microcycle, with the codes of the vendored microword.h
 * (ooap/<release>/microword.h). It runs bank 0's image, the vendored ap.mc, and an overlay in bank 1. ooap's own
 * simulator, tools/usim.py, is a second engine written from the same pages: the two are held together by their
 * traces (docs/trace.md), microcycle by microcycle (test_ooap_engine), never by sharing code.
 *
 * - Am2901: a group of slices as one ALU, 40 bits (the mantissa) or 12 (the exponent): a 16-word two-port register
 *   file, Q, the eight sources, the eight functions and the eight destinations with the RAM and Q shifters.
 * - Am2910: the sixteen instructions, the 12-bit register/counter, the 5-deep stack with its full and empty
 *   behaviour, and a bank bit beside every address it holds, so a call from bank 1 into bank 0 returns to bank 1.
 * - AddressUnit: an element's index in elements of its width (1, 2, 4 or 8 bytes), its stride, its row's start and
 *   pitch, bounded by its handle, in its mode (linear, circular, bit-reversed), with a built-in operation's group
 *   width, own rows and indexed LDPTR; 20-bit indices (LDPTR, and the outside bit).
 * - Engine: the rest of the datapath (the D bus and its sources, the crossbar with the raw formats and ARGS2, the
 *   barrel shifter, the leading-zero count, the 32 x 32 multiplier and its four parts, the sign unit with DSTEP and
 *   TSTLT, the flags and sticky, vector memory's latch, the ROM index, the format latch, the text pointer, the
 *   element and row counters) and the host's side the microcode sees: CMD, REGSEL, FMT, OPBUF, TEXT, ERRCODE, BUSY
 *   and DONE, and a job handed over by the front end, JOB's 44 bytes. The front end itself (the ring, a JOB's checks,
 *   UCLOAD) is the card's, not the engine's (ooe-6502 issue 139).
 *
 * Firmware 0.3, ooap-0.7 (ooe-6502 issue 159; ooap issue 46): MSEL's product parts (HI40, FIX, LO32, HI32), the
 * aligner's shifts by bits (0-40, a right shift's bits out into sticky), SGN DSTEP and TSTLT, the crossbar's INT32HI,
 * RAWS, RAWU and ARGS2, COND AODD (A's index odd), and the address units' widths, modes and rows. A command's RSEL
 * and argument latches are its own while it is served, from the CJV that takes its routine to its DONE, and its
 * format latch and text pointer are set at that CJV, not at its CMD write (BUSY is; ooap issue 37); HOST ERR goes to
 * ERRCODE only while a command is served; and a job's format latch loads at its JMAP. COND E, the host's halt
 * request, is CONTROL's RUN clear (the card halts between microcycles then; a STEP runs a word with it set).
 *
 * Where the pages leave a choice to the build, the engine: keeps an address unit's index at its last place inside
 * the handle when a step takes it outside (only an LDPTR inside brings it back, and only then is it read); takes
 * REGSEL's nibbles, and SCALAR, by their low 3 bits (contracts/host.md: 0-7; RSEL reaches R0-R7 alone); and a store
 * through the crossbar changes only its format's bytes, of OPBUF or of the slot (docs/microword.md, "Storing").
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ooe::emu::ooap
{
    constexpr unsigned M_BITS = 40, E_BITS = 12;
    constexpr uint64_t M_MASK = (uint64_t{1} << M_BITS) - 1;
    constexpr uint64_t E_MASK = (uint64_t{1} << E_BITS) - 1;
    constexpr unsigned BANK_WORDS = 4096, CSTORE_WORDS = 2 * BANK_WORDS, MAP_ENTRIES = 512;
    constexpr uint16_t NO_ROUTINE = 0x0001; ///< where a mapping entry an image doesn't name points: the trap
    constexpr uint32_t VMEM_SLOTS = 131072, SLOT_BYTES = 8; ///< 1 MB (ooap issue 46)
    constexpr unsigned TEXT_BYTES = 32;

    /// A 72-bit microword: bits 71-64 in `hi`, 63-0 in `lo`.
    struct Microword
    {
        uint8_t hi{0};
        uint64_t lo{0};

        /// A word from its 9 bytes, most significant first (a `.MC` file's order).
        static Microword from_bytes(const uint8_t *b);
        /// The field `width` bits wide at bit `shift` (microword.h's OOAP_UW_*_SHIFT and _WIDTH).
        unsigned field(unsigned shift, unsigned width) const;
        bool operator==(const Microword &o) const { return hi == o.hi && lo == o.lo; }
    };

    /// A group of Am2901 slices as one ALU, `bits` wide (spec, section 8; docs/microword.md, "The slices").
    class Am2901
    {
    public:
        /// The shift fill: a fixed bit, or this cycle's carry out of the group, or its F's top bit, or that bit
        /// inverted (SGN DSTEP's quotient bit).
        enum class Fill : uint8_t
        {
            ZERO,
            ONE,
            COUT,
            SIGN,
            NOT_SIGN,
        };

        /// One microcycle's work, before anything is written: what the cycle's end commits.
        struct Result
        {
            uint64_t f{0};         ///< the function's output, before the shifters
            uint64_t y{0};         ///< the Y bus: F, or A for RAMA
            bool cout{false};      ///< C: the carry out of the top bit (0 after a logic function)
            bool ovr{false};       ///< V: the carry into the top bit XOR the carry out (0 after a logic function)
            bool ram_write{false}; ///< RAM[b] <- ram at the cycle's end
            uint64_t ram{0};
            bool q_write{false}; ///< Q <- q at the cycle's end
            uint64_t q{0};
            int out_bit{-1}; ///< RAMD's bit shifted out (0 or 1), or -1
            uint8_t b{0};
            uint64_t written{0}; ///< what the group writes, after its shifter: RAM's new value, else F
        };

        explicit Am2901(unsigned bits);

        /// I8-I0 `i` on the A and B addresses, D, the carry-in and the fill.
        Result compute(unsigned i, unsigned a, unsigned b, uint64_t d, unsigned cin, Fill fill) const;
        void commit(const Result &r);

        unsigned bits() const { return bits_; }
        uint64_t mask() const { return mask_; }
        uint64_t reg(unsigned n) const { return ram_[n & 15]; }
        void set_reg(unsigned n, uint64_t v) { ram_[n & 15] = v & mask_; }
        uint64_t q() const { return q_; }
        void set_q(uint64_t v) { q_ = v & mask_; }
        void clear();

    private:
        unsigned bits_;
        uint64_t mask_;
        std::array<uint64_t, 16> ram_{};
        uint64_t q_{0};
    };

    /// The Am2910 and its bank stack (spec, section 8; docs/microword.md, "SEQ and the mapping RAM"). An address is
    /// 13 bits: the bank in bit 12.
    class Am2910
    {
    public:
        static constexpr unsigned DEPTH = 5;

        /// The next address for instruction `seq`, its condition `cc` passing or not. `d` is NEXT with the word's
        /// BANK; `upc` the address after this word's, in its bank; `mapped` JMAP's and `vector` CJV's entry.
        uint16_t next(unsigned seq, bool cc, uint16_t d, uint16_t upc, uint16_t mapped, uint16_t vector);
        void reset();

        unsigned depth() const { return depth_; }
        /// The stack's top: bank 0's $0000 when it is empty.
        uint16_t top() const { return depth_ ? stack_[depth_ - 1] : 0; }
        uint16_t entry(unsigned i) const { return stack_[i]; } ///< from the bottom, 0 to depth() - 1
        /// The register/counter: 12 bits, its bank in bit 12.
        uint16_t counter() const { return r_; }

    private:
        void push(uint16_t a);
        void pop();

        std::array<uint16_t, DEPTH> stack_{};
        unsigned depth_{0};
        uint16_t r_{0};
    };

    /// An address unit (docs/microword.md, "VMEM"; ooap issue 46, H2-H5): an element's index into vector memory, in
    /// elements of the unit's width (1, 2, 4 or 8 bytes: element i is bytes i x width on), its stride, and its
    /// handle's bounds: its first element `lo` and its elements `size`; the job's start, the operand's first element;
    /// its row's start and its pitch; and its mode: linear, circular (every index taken modulo the handle) or
    /// bit-reversed (a row's group n at the row's start plus n with its low `bits` bits reversed, times the stride).
    /// Outside the handle, a read gives 0 and a write is dropped, until an LDPTR or a row's start inside it.
    ///
    /// From a built-in operation the front end also sets the group width `w` (a step goes through a group's
    /// elements before moving on by stride x w; a row by pitch x w), `own_rows` (COUNT, where the unit runs its rows
    /// by its own steps: VCOMPRESS's D, VEXPAND's A) and `indexed` (LDPTR places it at the row's start plus
    /// Y x stride x w: VGATHER's B, VSCATTER's and VHIST's D). An overlay's units have none of these.
    struct AddressUnit
    {
        static constexpr uint8_t LINEAR = 0, CIRCULAR = 1, BITREV = 2;

        int64_t index{0};
        int64_t stride{0}; ///< 16 bits, signed
        int64_t lo{0};
        int64_t size{int64_t{VMEM_SLOTS}};
        int64_t start{0};
        bool outside{false};
        unsigned width{8};    ///< bytes an element: WIDTHS's 8, 4, 2 or 1
        uint8_t mode{LINEAR}; ///< MODES's code for the unit
        unsigned bits{0};     ///< a bit-reversed unit's bits: PARAM's high byte
        int64_t pitch{0};     ///< 24 bits, signed
        unsigned w{1};        ///< the group width
        unsigned own_rows{0}; ///< COUNT where the unit runs its rows by its own steps, else 0
        bool indexed{false};  ///< LDPTR by Y x stride x w from the row's start
        int64_t row{0};       ///< the row's start, an index
        int64_t group{0};     ///< the group's first element, an index
        int64_t n{0};         ///< the group's number in its row (a bit-reversed unit's)
        unsigned part{0};     ///< the element's place in its group
        unsigned own{0};      ///< the groups stepped in this row (own_rows)

        /// The element's first byte in vector memory.
        int64_t address() const { return index * static_cast<int64_t>(width); }
        /// The job's start, as the front end places a unit: at `index` if it is inside the handle (a circular
        /// unit's modulo it, its start then that element), else outside; its row and group there.
        void begin();
        /// RDx+ and WRx+: to the group's next element; from its last, on by stride x w (a bit-reversed unit to its
        /// row's next group, bit-reversed), or after own_rows groups to its next row. A step never comes back
        /// inside: only LDPTR and a row's start do.
        void step();
        /// A row's end (ENDEL with rows to go), or a unit's own: the row's start plus pitch x w.
        void next_row();
        /// LDPTR: the job's start + y (21 bits signed, else outside), checked against the handle, never wrapped;
        /// an indexed unit to its row's start + y x stride x w (y bit-reversed in a bit-reversed unit).
        void ldptr(int64_t y);

    private:
        int64_t wrap(int64_t i) const;
        void place(int64_t i);
    };

    /// A `.MC` file (ooap's contracts/firmware.md, format version 2), read.
    struct McFile
    {
        unsigned bank{0};
        unsigned revision{0};
        std::vector<Microword> words;
        std::vector<std::pair<uint16_t, uint16_t>> mapping; ///< (index, microaddress), ascending
        std::vector<uint64_t> crom;                         ///< 40-bit words
        std::string name;
        unsigned calls{0};
        uint32_t needs{0};
        uint32_t crc{0};

        /// UCLOAD's reasons (contracts/host.md, XFERDONE's +4), in the order the checks are made.
        enum Reason : uint8_t
        {
            R_NONE = 0,
            R_MAGIC = 1,
            R_VERSION = 2,
            R_BANK = 3,
            R_LENGTHS = 4,
            R_CRC = 5,
            R_ENTRIES = 6,
            R_NEEDS = 7, ///< a `needs` bit the card doesn't know: E_UCNEED for an overlay, E_FIRMWARE for an image
            R_CALLS = 8, ///< an overlay's k past bank 0's call table: E_UCNEED
        };
        /// The `needs` bits this engine has: bit 0, LDPTR with bounded address units (ooap's docs/microword.md, D6).
        static constexpr uint32_t KNOWN_NEEDS = 0x1;

        /// Parse and check a file whole, as contracts/firmware.md's "Loading" says, in contracts/host.md's UCLOAD
        /// order: the magic, the version, the bank (`bank`, or either when it is negative), the lengths, the CRC,
        /// the entries; then what the card must have: no `needs` bit past KNOWN_NEEDS, and for an overlay, with
        /// `calls` not negative (bank 0's call table's length), no more than that k. @return false, with `why` and
        /// `reason`, if refused
        static bool parse(const std::vector<uint8_t> &data, int bank, McFile &out, std::string *why = nullptr,
                          Reason *reason = nullptr, int calls = -1);
    };

    /// The CRC-32 of contracts/firmware.md: $04C11DB7 reflected, from $FFFFFFFF, inverted.
    uint32_t crc32(const uint8_t *data, size_t n);

    /// The engine: the control store, the mapping RAM, the constant ROM, the datapath and the host's side.
    class Engine
    {
    public:
        /// STATUS's bits the engine keeps.
        static constexpr uint8_t ST_BUSY = 0x80, ST_DONE = 0x40, ST_ERR = 0x20, ST_IRQ = 0x10, ST_JOBS = 0x08,
                                 ST_IDLE = 0x04, ST_HALTED = 0x02, ST_UCODE = 0x01;
        static constexpr uint8_t MODE_BITS = 0x90; ///< CONTROL's ROUND and SINGLE
        static constexpr uint8_t CT_RUN = 0x02;    ///< CONTROL's RUN: clear, COND E's host halt request
        static constexpr uint16_t NO_EXCEPTION = 0xFFFF;
        static constexpr uint8_t FMT_INT32HI = 8, FMT_ARGS = 9, FMT_BYTE = 10, FMT_RAWS = 11, FMT_RAWU = 12,
                                 FMT_ARGS2 = 13;

        /// A job as the front end hands it over, checked: JOB's arguments (contracts/host.md, the 44 bytes) and its
        /// three address units. Each unit's index (its operand's first element, in elements of its width), stride,
        /// bounds (lo, size; a handle of 0 has none), pitch, and the built-in operation's w, own_rows and indexed
        /// are the caller's; submit_job sets its width, mode and bits from WIDTHS, MODES and PARAM, and places it
        /// (AddressUnit::begin).
        struct JobStart
        {
            uint8_t op{0}, flags{0}, widths{0}, fmt{0}, scalar{0}, modes{0};
            uint16_t count{0}, rows{0}, param{0};
            std::array<AddressUnit, 3> units{}; ///< A, B, D
        };

        /// A job's end, for its REPLY: the class error of its first exception (0 for none; the lowest class that
        /// element raised), the elements done (COUNT x ROWS, COUNT with one row: it ran, contracts/host.md's JOB;
        /// 0 for a class error past OPERR) and the first exception's element (ENDEL's count when it came).
        struct JobEnd
        {
            uint8_t op{0}, status{0};
            uint16_t done{0}, first{NO_EXCEPTION};
        };

        Engine();

        /// Vector memory, the card's: `bytes` from `vmem`, a whole number of slots.
        void attach_memory(uint8_t *vmem, size_t bytes);
        /// The direct mode's vector registers (host 0.4): `bytes` from `vregs`, addressed after vector memory's last
        /// slot, so a unit over the reserved handle $FFFF has its first element at vector memory's size.
        void attach_registers(uint8_t *vregs, size_t bytes);

        /// Power-on and FWRESTART: bank 0 from `image`, bank 1 empty, every entry it doesn't name the trap, the
        /// datapath and the registers cleared. @return false if the file isn't bank 0's
        bool boot(const McFile &image);
        /// An overlay into bank 1, its entries written, the old one gone (UCLOAD's end state; the transfer and its
        /// checks are the front end's). @return false if the file isn't bank 1's
        bool load_overlay(const McFile &overlay);
        /// Bank 1 emptied: its words 0 and the entries $180-$1BF the trap.
        void empty_overlay();
        /// DP_CTRL's RESET and /RESET (and the start of power-on's): STATUS, ERRCODE, any command or job, the
        /// pipeline's latches and the sequencer. The registers, OPBUF, TEXT and the stores are kept.
        void reset();
        /// CONTROL's RESET, the scalar unit's alone (spec, section 4): with no job, as reset(); with one, STATUS's
        /// command bits, ERRCODE and any command, pending or served (one the HLE serves gives no DONE), and the job
        /// goes on with its sequencer, its units and its latches.
        void reset_scalar();

        /// CONTROL as the host has written it: ROUND and SINGLE are the mode a command or a job takes at its start.
        void set_control(uint8_t control) { control_ = control; }
        /// The host writes OPBUF (8 bytes, or none), REGSEL and FMT, then CMD: BUSY at once, ERRCODE cleared.
        void command(uint8_t cmd, uint8_t regsel, uint8_t fmt, const uint8_t *opbuf = nullptr);
        /// A job, checked by the front end: "job pending", then JMAP takes it. @return false (E_NOUCODE) if its
        /// operation's entry isn't named
        bool submit_job(const JobStart &job);
        /// Run one microword. @return false if the card is halted, and nothing ran
        bool step();
        /// Run until `until` holds, the card halts or `max_cycles` pass. @return the microcycles run
        uint64_t run(const std::function<bool(const Engine &)> &until, uint64_t max_cycles);

        /// The hybrid (ooap issue 29, D9.2): with `serve` set, a CJV that serves a command calls it instead of the
        /// command's routine, and it runs the command elsewhere (the card's HLE) and returns its microcycles. The
        /// engine spends them, then returns as the routine's CRTN would, sets the scratch state a scalar routine may
        /// change to SCRATCH's pattern, and ends the command (DONE). Null: every command by its microcode.
        void set_hle(std::function<unsigned()> serve) { hle_serve_ = std::move(serve); }
        /// A command the HLE served has ended since the last call (its DONE).
        bool take_served()
        {
            const bool s = served_;
            served_ = false;
            return s;
        }
        /// Spending a command's microcycles for the HLE.
        bool stalled() const { return stall_ != 0; }
        /// What the scratch state is after an HLE-served command (RD29-14): one fixed pattern, never a clock's. A
        /// card's scalar routine changes R8-R11, Q, sticky, the flags, the format latch, the ROM index and the
        /// multiplier's latches; the HLE doesn't, so the engine sets them, and an overlay that keeps state there
        /// across jnext fails here as on the card.
        struct Scratch
        {
            static constexpr uint64_t M = 0xA5A5A5A5A5, Q_M = 0x5A5A5A5A5A;
            static constexpr uint64_t E = 0xA5A, Q_E = 0x5A5;
            static constexpr uint8_t FMT = 0x0B; ///< a reserved format: loads give 0
            static constexpr uint16_t ROM = 0x1A5A;
        };

        /// The trace (ooap's docs/trace.md), appended a line a microcycle to `out`; null for none.
        void set_trace(std::string *out); ///< cycles from 0 here, and again at each boot(), which starts it again

        uint8_t status() const { return status_; }
        bool busy() const { return status_ & ST_BUSY; }
        bool halted() const { return halted_; }
        uint8_t errcode() const { return errcode_; }
        const std::array<uint8_t, 8> &opbuf() const { return opbuf_; }
        std::array<uint8_t, TEXT_BYTES> &text() { return text_; }
        bool job_running() const { return job_active_; }
        uint16_t job_done() const { return job_.done; }
        const std::vector<JobEnd> &job_ends() const { return ends_; }
        void clear_job_ends() { ends_.clear(); }
        uint16_t upc() const { return upc_; }
        uint64_t cycle() const { return cycle_; }
        uint64_t busy_cycles() const { return busy_cycles_; }
        bool named(unsigned entry) const { return entry < MAP_ENTRIES && named_[entry]; }
        /// The mapping RAM's entry `entry` (0-511) and the control store's word at `addr` (bank in bit 12).
        uint16_t entry(unsigned entry) const { return mapping_[entry % MAP_ENTRIES]; }
        const Microword &word(uint16_t addr) const { return cstore_[addr % CSTORE_WORDS]; }
        /// A register as the host's side puts it there (the card's HLE keeping R0-R7 and OPBUF in step).
        void set_register(unsigned n, uint64_t m, uint64_t e, unsigned sign)
        {
            mant_.set_reg(n, m);
            exp_.set_reg(n, e);
            signs_[n & 15] = static_cast<uint8_t>(sign & 1);
        }
        void set_opbuf(const std::array<uint8_t, 8> &b) { opbuf_ = b; }
        unsigned calls() const { return calls_; }
        const Am2901 &mantissa() const { return mant_; }
        const Am2901 &exponent() const { return exp_; }
        unsigned sign(unsigned n) const { return signs_[n & 15]; }
        const Am2910 &sequencer() const { return seq_; }
        const AddressUnit &unit(unsigned n) const { return units_[n % 3]; }
        /// UBRK: bit 15 on, bits 0-12 the microaddress the card halts before.
        void set_ubrk(uint16_t ubrk) { ubrk_ = ubrk; }
        /// The host's RUN or STEP after a halt: the word it halted before runs at the next step.
        void resume() { halted_ = false, status_ &= static_cast<uint8_t>(~ST_HALTED), skip_break_ = true; }

    private:
        struct Job
        {
            uint8_t op{0}, flags{0}, widths{0}, fmt{0}, scalar{0}, modes{0}, mode{0}, status{0};
            uint16_t count{0}, rows{0}, param{0}, done{0}, first{NO_EXCEPTION};
        };
        struct Flags
        {
            bool z{false}, n{false}, c{false}, v{false}, norm{false}, eneg{false}, ezero{false};
        };
        struct DBus
        {
            uint64_t m{0}, e{0};
            unsigned sign{0}, lost{0};
        };

        bool condition(unsigned code) const;
        DBus dbus(const Microword &w, unsigned imm) const;
        uint64_t aligner(unsigned mode, unsigned imm, unsigned &lost) const;
        std::pair<uint64_t, unsigned> args(bool second) const;
        std::pair<uint64_t, unsigned> product(unsigned part) const;
        void job_exception(unsigned bit);
        void end_hle_command();
        void trace_line(uint16_t upc, const Microword &w, const DBus &d, uint64_t mf, uint64_t ef);
        void start_trace();

        std::array<Microword, CSTORE_WORDS> cstore_{};
        std::array<uint16_t, MAP_ENTRIES> mapping_{};
        std::array<bool, MAP_ENTRIES> named_{};
        std::vector<uint64_t> crom_;
        unsigned calls_{0};
        bool ucode_{false};

        uint8_t *vmem_{nullptr};
        size_t vmem_slots_{0};
        uint8_t *vregs_{nullptr};
        size_t vregs_bytes_{0};

        Am2901 mant_{M_BITS}, exp_{E_BITS};
        std::array<uint8_t, 16> signs_{};
        Am2910 seq_;
        Flags flags_{};
        unsigned sticky_{0};
        uint64_t y_latch_{0}, e_latch_{0}, ma_{0}, mb_{0};
        std::array<uint8_t, 8> vm_latch_{};
        uint16_t rom_index_{0};
        uint8_t fmt_latch_{0};
        unsigned text_ptr_{0};
        uint16_t count_{0}, row_count_{0}, rows_left_{0};
        unsigned vm_width_{8}; ///< the width of the unit the latch was read through: the raw formats'
        std::array<AddressUnit, 3> units_{};
        uint16_t upc_{0};

        uint8_t control_{0x02}, status_{0}, errcode_{0}, cmd_{0}, regsel_{0}, cmd_fmt_{0}, cmd_mode_{0};
        std::array<uint8_t, 8> opbuf_{};
        std::array<uint8_t, TEXT_BYTES> text_{};
        bool host_pending_{false}, job_pending_{false}, job_active_{false}, serving_{false}, served_{false};
        std::function<unsigned()> hle_serve_;
        uint64_t stall_{0};
        bool halted_{false}, skip_break_{false};
        uint16_t ubrk_{0};
        Job job_{};
        std::vector<JobEnd> ends_;
        uint64_t cycle_{0}, cmd_cycle_{0}, busy_cycles_{0};
        uint64_t trace_start_{0}; ///< cycle_ at the trace's start: its first line's 0
        std::string *trace_{nullptr};
    };
} // namespace ooe::emu::ooap
