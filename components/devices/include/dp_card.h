#pragma once

/**
 * @file dp_card.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-2's device protocol, once: the base every protocol card's model is built on.
 * @version 0.5.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The spec is the oo-2 repository's hw/design.md (main c4a231a), "The device protocol", and its register map
 * backplane/bios/backplane.inc's DP_ names; the emulator's side is "Emulator", "The device models" (batch 6's
 * dispositions). A protocol card's 4 KB block (`IO_BASE + n x $1000`):
 *
 *   +$000-$07F  the card's own registers, the ID at +$07F: the class's (own_peek(), own_write())
 *   +$080-$0BF  the protocol's registers (below)
 *   +$0C0-$3FF  reserved (a second queue pair's, the protocol's growth): reads 0, writes ignored
 *   +$400-$7FF  DP_CMDRING, 1 KB: the host writes command records; reads give back what was written
 *   +$800-$FFF  DP_EVTRING, 2 KB: the card writes event records; writes are ignored
 *
 * The registers ($080-$0BF): DP_MAGIC "DP", DP_VERSION 1, DP_CLASS, DP_VENDOR, DP_DEVICE, DP_HWREV, DP_QUEUES $01,
 * DP_FWVER, DP_FWBUILD, DP_FWSLOT, DP_MEMSIZE, DP_TIME (reading $094 latches $095-$097), DP_FEATURES, DP_CTRL (DRQ;
 * XABORT, FWRESTART and RESET strobes), DP_STATUS, DP_ERROR, DP_IEN, DP_ISR (EVT and OWN levels, XDONE, CMDROOM,
 * READY and CMDERR edges cleared by a 1), DP_XDIR, DP_XTAG, DP_XLEFT (reading $0A8 latches $0A9-$0AB), DP_DATA
 * (a byte at $0AC or $0AD each access; a DMA grant a byte, or a word with WIDE), DP_CMDHEAD (the host's: its high
 * byte's write is the doorbell), DP_CMDTAIL (reading $0B2 latches $0B3), DP_EVTHEAD (reading $0B4 latches $0B5),
 * DP_EVTTAIL (the host's: its high byte's write gives the room back). A 16-bit host register takes its value when
 * its high byte is written.
 *
 * What the base does, as the spec says (the section each is in):
 *
 * - The rings: records 4-aligned, a command's 4-byte header (op, LEN, tag, flags QUIET and FENCE), an event's 8
 *   (kind, LEN, tag, status, the ms stamp), $FF the wrap marker; empty when head and tail agree, never filled
 *   past 4 bytes short. A command record that runs past DP_CMDHEAD or the ring's end, a LEN past 252 or a head
 *   not 4-aligned stops the ring: CMDERR, DP_ERROR E_RING, until CTRL's RESET.
 * - One REPLY a command, in order, with its tag and status, QUIET's only on an error; a command is taken only when
 *   the event ring has room for its reply, so replies are never lost; the class's events are dropped when the ring
 *   is full, counted, and a LOST event goes in their place (EVLOST until it is written). The protocol's other
 *   events (XFERDONE, FWRESULT) wait in order for room, as replies do.
 * - One transfer open at a time through DP_DATA (MEM_WRITE, MEM_READ, FW_BEGIN and the class's): a command that
 *   would open another, names the open transfer's handle or has FENCE waits, and the commands behind it with it.
 *   XDONE at its last byte, then XFERDONE; XABORT ends it at once (XFERDONE E_ABORTED). /DREQ while CTRL's DRQ
 *   is set, a transfer open and a byte to move.
 * - Handles chosen by the host (1-65,535) over card memory (DP_MEMSIZE x 64 KB), allocated in the class's units (256
 *   bytes; the OO-AP's slots, 8); an
 *   aperture's run (a video card's) for MAPPABLE handles, MEM_HOST giving one to the host until a command names
 *   it again. Memory a class still shows (class_holds()) is kept after a free or a move until the class lets go.
 * - The common commands $00-$18 and the errors $01-$3F; an unknown command E_UNKNOWN, skipped by its LEN; a LEN
 *   longer than this version knows E_LENGTH, a shorter one read with zeros.
 * - The interrupt: /IRQ while DP_ISR AND DP_IEN isn't 0, or while the card's own registers interrupt (OWN).
 * - The firmware's two slots: the built-in image in A; FW_BEGIN and FW_COMMIT check an image (its `OOFW` header,
 *   vendor, device, lengths and both CRCs) and write it into the slot not running (FWBUSY for FLASH_MS, then
 *   FWRESULT), marked to boot on trial; the next FWRESTART or power-on boots it, and keeps it if it comes up, or
 *   falls back (FELLBACK) and marks it bad. The slots are the card's flash: firmware() and set_firmware() carry
 *   them across a session's power cycle, as the flash keeps its pages.
 * - /RESET and CTRL's RESET: the open transfer abandoned, both rings empty, CTRL, IEN and ISR 0, the class's work
 *   stopped, the event mask all ones; READY stays, card memory and handles are kept. FWRESTART: the same, card
 *   memory emptied, READY clear until the image is up (STARTUP_MS). Power-on: memory empty, READY after
 *   STARTUP_MS. The registers answer throughout.
 *
 * Time: the card keeps the master tick (advance_to()); DP_TIME and the events' stamps are its milliseconds since
 * power-on. A command runs when the card takes it: at the doorbell, or when what it waited for comes (room,
 * READY, a transfer's end, the class's own moment, as video's VSYNC). The class's drawing takes no card time
 * (the emulator models no draw engine's speed).
 *
 * A class (video, sound, the OO-AP) is a subclass: its identity, its own 128 bytes, its commands
 * ($20-$EF) and errors ($40-$7F), what it shows of card memory, and its own time beside the base's.
 *
 * The split from sound revision 3 (batch 6's 12): revision 3's front end (sound_card3.h) and firmware
 * (sound_fw.h) work through byte FIFOs with 3-byte records, and the protocol's rings and records differ in every
 * byte, so sharing their record handling would change revision 3; the base is its own code beside them, sharing
 * the CRC-32 (crc32.h). Sound has moved onto it (dp_sound.h): revision 3's inside (sound_engine.h) behind this
 * base, its firmware speaking the class's dialect; revision 3's own front end stays for the OO-1, unchanged. The
 * hooks a typed store needs are the class's: what a transfer brought checked (class_transfer_result()), a handle's
 * object let go as it is freed (class_free()), writes into an object refused (class_write_refused()), and
 * CHECKSUM's whole object (class_extent()). 0.5.0 (the OO-AP 0.7, ooe-6502 issue 159): a class may refuse a
 * MEM_FREE or a MEM_ALLOC's name (class_free_refused(), class_alloc_refused()), and lets go of what it keeps first
 * at a FREEALL (class_free_all()).
 */

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "emu_build_config.h" // EMU_FAULT_HOOKS, by the variant (cmake/variants.cmake)
#include "device.h"
#include "timebase.h"

namespace ooe::emu
{
    /// The device protocol's offsets and values: backplane.inc's DP_ names, without the prefix.
    namespace dp
    {
        constexpr uint32_t BLOCK = 0x1000; ///< IO_BLOCK
        constexpr uint32_t OWN_SIZE = 0x80;
        constexpr uint32_t MAGIC = 0x080, VERSION = 0x082, CLASS = 0x083, VENDOR = 0x084, DEVICE = 0x086,
                           HWREV = 0x088, QUEUES = 0x089, FWVER = 0x08A, FWBUILD = 0x08C, FWSLOT = 0x08E,
                           MEMSIZE = 0x090, TIME = 0x094, FEATURES = 0x098, CTRL = 0x0A0, STATUS = 0x0A1,
                           ERROR = 0x0A2, IEN = 0x0A3, ISR = 0x0A4, XDIR = 0x0A5, XTAG = 0x0A6, XLEFT = 0x0A8,
                           DATA = 0x0AC, CMDHEAD = 0x0B0, CMDTAIL = 0x0B2, EVTHEAD = 0x0B4, EVTTAIL = 0x0B6;
        constexpr uint32_t REGS_END = 0x0C0;
        constexpr uint32_t CMDRING = 0x400, CMD_SIZE = 0x400, EVTRING = 0x800, EVT_SIZE = 0x800;

        constexpr uint16_t MAGIC_V = 0x5044; ///< "DP" read as a word
        constexpr uint8_t VERSION_1 = 1;
        constexpr uint16_t VENDOR_OO = 0x4F4F;
        constexpr uint8_t CLASS_VIDEO = 1, CLASS_SOUND = 2, CLASS_NET = 3, CLASS_MATH = 4;
        constexpr uint8_t FW_B = 0x01, FW_PENDING = 0x40, FW_FELLBACK = 0x80;
        constexpr uint8_t CTRL_DRQ = 0x01, CTRL_XABORT = 0x02, CTRL_FWRESTART = 0x40, CTRL_RESET = 0x80;
        constexpr uint8_t ST_READY = 0x01, ST_EVT = 0x02, ST_XFER = 0x04, ST_DATA = 0x08, ST_EVLOST = 0x10,
                          ST_CMDERR = 0x20, ST_FWBUSY = 0x40, ST_IRQ = 0x80;
        constexpr uint8_t IRQ_EVT = 0x01, IRQ_XDONE = 0x02, IRQ_CMDROOM = 0x04, IRQ_READY = 0x08, IRQ_CMDERR = 0x10,
                          IRQ_OWN = 0x80;
        constexpr uint8_t X_NONE = 0, X_IN = 1, X_OUT = 2;

        constexpr unsigned CR_HDR = 4, ER_HDR = 8, ALIGN = 4, REC_MAX = 256, ARGS_MAX = 252, PAYLOAD_MAX = 248;
        constexpr uint8_t WRAP = 0xFF;
        constexpr uint8_t CF_QUIET = 0x01, CF_FENCE = 0x02;

        constexpr uint8_t NOP = 0x00, IDENTIFY = 0x01, STOP = 0x02, FREEALL = 0x03, EVENTS = 0x04, SELFTEST = 0x05,
                          CHECKSUM = 0x06, FW_BEGIN = 0x08, FW_COMMIT = 0x09, MEM_ALLOC = 0x10, MEM_FREE = 0x11,
                          MEM_INFO = 0x12, MEM_WRITE = 0x13, MEM_READ = 0x14, MEM_COPY = 0x15, MEM_FILL = 0x16,
                          MEM_HOST = 0x17, MEM_UNMAP = 0x18;
        /// MEM_ALLOC's flags. MA_BANK (oo-2 issue 36) only where the class's Identity::bank says so; else ignored.
        constexpr uint8_t MA_CLEAR = 0x01, MA_MAPPABLE = 0x02, MA_BANK = 0x04;
        constexpr unsigned IDENT_LEN = 64;
        constexpr uint8_t EV_REPLY = 0x01, EV_XFERDONE = 0x10, EV_FWRESULT = 0x11, EV_LOST = 0x12;
        constexpr uint8_t E_UNKNOWN = 1, E_PARAM = 2, E_HANDLE = 3, E_MEMORY = 4, E_BUSY = 5, E_DATA = 6, E_XFER = 7,
                          E_STATE = 8, E_NOTREADY = 9, E_FIRMWARE = 11, E_LENGTH = 12, E_RANGE = 13,
                          E_APERTURE = 14, E_RING = 15, E_ABORTED = 16;
        constexpr uint8_t F_FWUPDATE = 0x01, F_READ = 0x02, F_WIDE = 0x04, F_APERTURE = 0x08, F_SELFTEST = 0x10;
    } // namespace dp

    class DpCard : public Device
    {
    public:
        using Tick = timebase::Tick;
        static constexpr uint32_t STARTUP_MS = 20; ///< power-on or FWRESTART to READY (the spec's limit: 250)
        static constexpr uint32_t FLASH_MS = 50;   ///< an image checked and written into its slot (FWBUSY)
        static constexpr uint32_t FW_MAX = 0x400000; ///< the longest image FW_BEGIN takes (4 MB)
        static constexpr uint32_t BANK_SIZE = 0x10000; ///< BANK's boundary: a 65816 bank of the aperture's run
        /// The card's millisecond clock: DP_TIME and the events' stamps.
        static constexpr timebase::ClockDomain MS = *timebase::ClockDomain::rational({1000, 1});

        /// What a class is: the protocol's identification and its card memory's shape.
        struct Identity
        {
            uint8_t id{0xFF};              ///< the ID byte at +$07F (the class's own registers show it)
            uint8_t cls{0};                ///< DP_CLASS
            uint16_t vendor{dp::VENDOR_OO};
            uint16_t device{0};            ///< DP_DEVICE
            uint8_t hwrev{1};
            uint16_t memsize{128};         ///< DP_MEMSIZE, 64 KB units
            std::array<uint8_t, 8> features{}; ///< DP_FEATURES
            std::string name;              ///< IDENTIFY's, up to 24 bytes
            uint8_t fw_major{1}, fw_minor{0};
            uint16_t fw_build{1};          ///< the built-in image's version, in slot A
            uint32_t run_base{0};          ///< the aperture's run in card memory (APBASE x 64 KB), when it has one
            uint32_t run_size{0};          ///< 0: no aperture
            uint32_t aperture_at{0};       ///< the aperture's host address (MEM_HOST's reply: this + the offset)
            uint32_t unit{0x100};          ///< the handles' allocation unit and alignment, a power of 2
            uint32_t reserved{0};          ///< bytes at the top of card memory that are the card's own
            /// MEM_ALLOC's (and a class's allocation's) flags bit 2, BANK, taken (the video card's firmware 1.1, oo-2
            /// issue 36): the handle, mappable, is held at a 64 KB boundary of the run, or MEM_HOST fails E_APERTURE.
            bool bank{false};
        };

        /// A firmware slot in the card's flash.
        enum SlotState : uint8_t
        {
            SLOT_NONE = 0,
            SLOT_GOOD = 1,
            SLOT_BAD = 2,
            SLOT_TRIAL = 3,
        };
        struct FwSlot
        {
            uint8_t state{SLOT_NONE};
            uint8_t major{0}, minor{0};
            uint16_t build{0};
            /// The image comes up and passes its own checks when it boots (the emulator's firmware is its C++, so
            /// an image that passed FW_COMMIT does; a test makes one fail, the watchdog's case).
            bool comes_up{true};
        };
        /// The flash's record: both slots and the one marked to boot. Kept across a power cycle.
        struct Firmware
        {
            std::array<FwSlot, 2> slots{};
            uint8_t boot{0};
        };

        /// A handle: a run of card memory the host named, with a shape if it is a surface.
        struct Handle
        {
            uint32_t addr{0};   ///< card address
            uint32_t size{0};   ///< bytes, a multiple of the class's allocation unit
            uint16_t width{0}, height{0}; ///< a surface's; 0 for a plain handle
            uint8_t format{0};  ///< a surface's format (the class's), 0 a plain handle
            uint32_t pitch{0};  ///< a surface's row, in bytes
            bool mappable{false};
            bool bank{false};   ///< BANK: held only at a 64 KB boundary of the aperture's run
            bool held{false};   ///< MEM_HOST gave it to the host, and no command has named it since
        };

        /// An event as the host reads it (host_events()).
        struct Event
        {
            uint8_t kind{0}, tag{0}, status{0};
            uint32_t stamp{0};
            std::vector<uint8_t> data;
        };

        ~DpCard() override = default;
        DpCard(const DpCard &) = delete;
        DpCard &operator=(const DpCard &) = delete;

        // Device: the 4 KB block.
        size_t size() const override { return dp::BLOCK; }
        uint8_t read(uint32_t offset) override;
        uint8_t peek(uint32_t offset) const override;
        void write(uint32_t offset, uint8_t data) override;
        void bus_reset() override;
        bool irq() const override;
        bool timed() const override { return true; }
        bool scheduled() const override { return true; }
        void advance_to(Tick t) override;
        Tick next_event() const override;
        bool drq() const override;
        uint8_t dack_read(bool tc) override;
        void dack_write(uint8_t data, bool tc) override;
        uint16_t dack_read_word(bool tc) override;
        void dack_write_word(uint16_t data, bool tc) override;

        const Identity &identity() const { return id_; }
        /// The master tick the card has been brought to.
        Tick now() const { return now_; }
        /// DP_STATUS's READY: the firmware is up.
        bool ready() const { return ready_; }
        /// The firmware's start-up (power-on's, or a FWRESTART's) is over: READY, or with a fault never, stays as it is
        /// until the next restart. Read-only, for a test that waits on it (ooe-6502 issue 85).
        bool started() const { return booted_; }
        /// The card's milliseconds since power-on (DP_TIME).
        uint32_t ms() const { return static_cast<uint32_t>(MS.cycles_at(now_)); }

        // ---- the flash's record, for a power cycle and the tests -----------------------------------------
        /// The slots as the flash holds them (an update not yet written isn't there: a power cut drops it).
        Firmware firmware() const { return fw_; }
        /// Put the flash's record in place (a power cycle's, before the card comes up; or a test's). The image
        /// marked to boot boots at the next power-on or FWRESTART, or now if the card hasn't come up yet.
        void set_firmware(const Firmware &f) { fw_ = f; }
        /// The image running (0 A, 1 B), and whether the marked one fell back.
        uint8_t running_slot() const { return running_; }
        bool fell_back() const { return fellback_; }

        // ---- card memory and handles, with no bus cycle (tools and tests) -----------------------------------
        const Handle *handle(uint16_t h) const;
        uint8_t *memory() { return mem_.data(); }
        const uint8_t *memory() const { return mem_.data(); }
        size_t memory_size() const { return mem_.size(); }
        /// Bytes of handle `h` from `offset`, or empty if it isn't one or they run past it.
        std::vector<uint8_t> handle_read(uint16_t h, uint32_t offset, size_t n) const;
        /// Bytes into handle `h` at `offset`. @return false if it isn't one or they run past it
        bool handle_write(uint16_t h, uint32_t offset, const std::vector<uint8_t> &bytes);
        /// The handles in use.
        size_t handles() const { return handles_.size(); }

        // ---- the host's side, with no bus cycle (tests and the test API) ------------------------------------
        /// A command record (header and arguments) written at DP_CMDHEAD, a wrap marker first if it won't fit
        /// before the end, and the doorbell rung. @return false if the ring hasn't room or the record is malformed
        bool host_send(const std::vector<uint8_t> &record);
        /// The same from its parts.
        bool host_command(uint8_t op, uint8_t tag, const std::vector<uint8_t> &args, uint8_t flags = 0);
        /// Every event from DP_EVTTAIL to DP_EVTHEAD, wrap markers skipped, and the tail moved past them.
        std::vector<Event> host_events();

#ifdef EMU_FAULT_HOOKS
        /// Test-only (the diagnostics' stages 9-11, moved to the base from sound revision 3's): the card's line
        /// dead; SELFTEST's parts in `bits` failing; READY never set.
        void set_irq_dead(bool dead) { irq_dead_ = dead; }
        void set_faults(uint32_t bits) { faults_ = bits; }
        void set_never_ready(bool never) { never_ready_ = never; }
        /// Test-only (0.2.0, the diagnostics' P1 and P3): the protocol's register at `offset` ($080-$0BF, DP_MAGIC
        /// or DP_CLASS say) reads (its value AND `and_mask`) OR `or_mask`; an offset outside them, none.
        void set_register_fault(uint32_t offset, uint8_t and_mask, uint8_t or_mask)
        {
            reg_fault_ = offset;
            reg_and_ = and_mask;
            reg_or_ = or_mask;
        }
        /// Test-only (0.2.0, P3): IDENTIFY's reply byte `index` (0-63) XORed with `x`, so it disagrees with the
        /// registers; `x` 0 none.
        void set_identify_fault(unsigned index, uint8_t x)
        {
            ident_index_ = index;
            ident_xor_ = x;
        }
        /// Test-only (0.2.0, P4): a bad cell of card memory at `addr`: it holds (what it is given AND `and_mask`)
        /// OR `or_mask`, from now (what it holds is made so at once) and whenever DP_DATA, a DMA grant,
        /// handle_write() or a command writes it, so CHECKSUM and MEM_READ see it. `addr` past card memory: none.
        void set_memory_fault(uint32_t addr, uint8_t and_mask, uint8_t or_mask)
        {
            mem_fault_ = addr;
            mem_and_ = and_mask;
            mem_or_ = or_mask;
            stick_cell();
        }
#endif

    protected:
        explicit DpCard(const Identity &identity);

        /// A command record as the card took it: missing trailing arguments read 0.
        struct Command
        {
            uint8_t op{0}, len{0}, tag{0}, flags{0};
            std::array<uint8_t, dp::ARGS_MAX> args{};
            uint16_t u16(unsigned at) const { return static_cast<uint16_t>(args[at] | args[at + 1] << 8); }
            int16_t s16(unsigned at) const { return static_cast<int16_t>(u16(at)); }
            uint32_t u32(unsigned at) const
            {
                return static_cast<uint32_t>(args[at] | args[at + 1] << 8 | args[at + 2] << 16) |
                       static_cast<uint32_t>(args[at + 3]) << 24;
            }
        };
        /// A REPLY's status and results.
        struct Reply
        {
            uint8_t status{0};
            std::vector<uint8_t> data;
            void u8(uint8_t v) { data.push_back(v); }
            void u16(uint32_t v)
            {
                data.push_back(static_cast<uint8_t>(v));
                data.push_back(static_cast<uint8_t>(v >> 8));
            }
            void u32(uint32_t v)
            {
                u16(v);
                u16(v >> 16);
            }
        };
        /// A command ran (Done: its reply goes), or can't yet (Wait: it stays at the ring's tail and is tried
        /// again when something changes: a doorbell, room, a transfer's end, the class's pump()).
        enum class Outcome : uint8_t
        {
            Done,
            Wait,
        };
        /// A run of card memory a transfer moves bytes through.
        struct Span
        {
            uint32_t addr{0}, len{0};
        };

        // ---- the class's hooks ---------------------------------------------------------------------------
        /// Its own 128 bytes (+$000-$07F). Default: the ID at +$07F, the rest 0.
        virtual uint8_t own_peek(uint32_t offset) const { return offset == dp::OWN_SIZE - 1 ? id_.id : 0; }
        virtual uint8_t own_read(uint32_t offset) { return own_peek(offset); }
        virtual void own_write(uint32_t offset, uint8_t data)
        {
            (void)offset;
            (void)data;
        }
        /// Its own registers interrupt (DP_ISR's OWN; /IRQ whatever DP_IEN says).
        virtual bool own_irq() const { return false; }
        /// A class command ($20-$EF). Default: E_UNKNOWN.
        virtual Outcome class_command(const Command &c, Reply &r)
        {
            (void)c;
            r.status = dp::E_UNKNOWN;
            return Outcome::Done;
        }
        /// The longest arguments a class command takes in this version (a longer LEN is E_LENGTH); -1 unknown.
        virtual int class_args(uint8_t op) const
        {
            (void)op;
            return -1;
        }
        /// The longest results a class command replies with (room for its REPLY is kept before it runs).
        virtual unsigned class_results(uint8_t op) const
        {
            (void)op;
            return 0;
        }
        /// A class command's REPLY carries its results with an error status too (0.4.0; the OO-AP's JOB, whose
        /// class errors say a job ran with an exception). Default: no, an error's REPLY has none.
        virtual bool class_results_with_error(uint8_t op) const
        {
            (void)op;
            return false;
        }
        /// A class command opens a transfer (it waits while one is open).
        virtual bool class_opens(uint8_t op) const
        {
            (void)op;
            return false;
        }
        /// The handles a command names, so a held surface is handed back and an open transfer's waited for.
        /// Default: a class command's +0-1.
        virtual void class_names(const Command &c, std::vector<uint16_t> &out) const { out.push_back(c.u16(0)); }
        /// /RESET, CTRL's RESET and FWRESTART: its registers and its work (its own 128 bytes' reset).
        virtual void class_reset() {}
        /// STOP (and FREEALL's, and every reset's): what it is doing stops.
        virtual void class_stop() {}
        /// Card memory emptied (FWRESTART, power-on): what it keeps in its own part goes too.
        virtual void class_empty() {}
        /// SELFTEST: the bits of `asked` it has (its parts tested).
        virtual uint32_t class_selftest(uint32_t asked)
        {
            (void)asked;
            return 0;
        }
        /// Card memory `[addr, addr + size)` is still read by something the class shows (a latched register):
        /// a free or a move keeps it until it isn't (release_held()).
        virtual bool class_holds(uint32_t addr, uint32_t size) const
        {
            (void)addr;
            (void)size;
            return false;
        }
        /// A class's transfer (opened by open_transfer() for a class command) ended with `status`.
        virtual void class_transfer_done(uint8_t op, uint16_t h, uint8_t status)
        {
            (void)op;
            (void)h;
            (void)status;
        }
        /// A class's transfer is ending with `status` (0: every byte came), before class_transfer_done(): the class
        /// may check what came and fail it (`status` E_DATA), and append its results to XFERDONE's (+4 on).
        virtual void class_transfer_result(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more)
        {
            (void)op;
            (void)h;
            (void)status;
            (void)more;
        }
        /// Handle `h` is being freed (MEM_FREE, FREEALL, or the class's release_handle()): what the class made of
        /// it goes first.
        virtual void class_free(uint16_t h) { (void)h; }
        /// MEM_FREE of handle `h`: 0, or the class's refusal (0.5.0; the OO-AP's E_BUSY for a handle a prepared
        /// program names).
        virtual uint8_t class_free_refused(uint16_t h) const
        {
            (void)h;
            return 0;
        }
        /// MEM_ALLOC of the name `h`: 0, or the class's refusal (0.5.0; the OO-AP's reserved handle, E_HANDLE).
        virtual uint8_t class_alloc_refused(uint16_t h) const
        {
            (void)h;
            return 0;
        }
        /// FREEALL, after class_stop() and before the handles are freed (0.5.0): what the class keeps that names them
        /// goes first.
        virtual void class_free_all() {}
        /// After class_stop(): work it asked to stop still runs (0.5.0). FREEALL waits for it, and is taken again
        /// once it has stopped; the class pumps the ring then.
        virtual bool class_stopping() const { return false; }
        /// MEM_WRITE, MEM_FILL or MEM_COPY would write into handle `h`: 0, or the class's refusal.
        virtual uint8_t class_write_refused(uint16_t h) const
        {
            (void)h;
            return 0;
        }
        /// CHECKSUM's length 0 over handle `h` (`size` bytes): the bytes it covers from +0 (default: all of them).
        virtual uint32_t class_extent(uint16_t h, uint32_t size) const
        {
            (void)h;
            return size;
        }
        /// The class's own time: called first by advance_to(), and its next event joins the base's.
        virtual void class_advance(Tick t) { (void)t; }
        virtual Tick class_next_event() const { return NO_EVENT; }

        // ---- the base's services ---------------------------------------------------------------------------
        /// Run what the command ring holds that can run now (after something a waiting command waited for).
        void pump();
        Handle *find_handle(uint16_t h);
        /// A new handle `h` of `size` bytes (rounded up to the class's unit), `flags` MEM_ALLOC's. @return 0 or an error
        uint8_t allocate(uint16_t h, uint32_t size, uint8_t flags, Handle *&out);
        /// Open a transfer of `spans` (`dir` X_IN or X_OUT) for the command `c`, naming handle `h`.
        void open_transfer(const Command &c, uint8_t dir, std::vector<Span> spans, uint16_t h);
        /// Open a transfer to the card (X_IN) of `into.size()` bytes for the command `c` into memory of the class's
        /// own, outside card memory and its handles (video's APPLE_CHARS: the IIe's character set). `into` must
        /// outlive the transfer; the class sees its end as any class transfer's (class_transfer_result()).
        void open_transfer_into(const Command &c, std::vector<uint8_t> &into);
        /// Free handle `h` for the class (class_free() is called for it too); none: nothing.
        void release_handle(uint16_t h) { free_handle(h); }
        /// Card memory free, in bytes (MEM_INFO's).
        uint32_t memory_free() const { return free_bytes(); }
        /// Move handle `h` (an entry in the map) to card address `to`, its bytes with it.
        void move_handle(Handle &h, uint32_t to);
        bool transfer_open() const { return xfer_.dir != dp::X_NONE; }
        /// Memory kept for the class past a free or a move: let go of what class_holds() no longer holds.
        void release_held();
        /// A class event (kind $20-$EF), which a full ring drops (and counts for LOST); the mask filters it.
        void post_class_event(uint8_t kind, uint8_t tag, uint8_t status, const std::vector<uint8_t> &payload);
        /// The host's address of card address `addr` in the aperture: `base` + its offset in the run.
        uint32_t aperture_offset(uint32_t addr) const { return addr - id_.run_base; }
        /// Handle `h`'s bytes `[offset, offset + len)` are inside it (len 0 counts as inside).
        static bool in_range(const Handle &h, uint32_t offset, uint32_t len)
        {
            return offset <= h.size && len <= h.size - offset;
        }
        Tick now_{0};

    private:
        struct Pending
        {
            uint8_t kind{0}, tag{0}, status{0};
            uint32_t stamp{0};
            std::vector<uint8_t> data;
            bool lost{false}; ///< a LOST whose count is `count`, not yet written
            uint16_t count{0};
        };
        struct Transfer
        {
            uint8_t dir{dp::X_NONE}, tag{0}, op{0};
            uint16_t handle{0};
            uint32_t left{0}, moved{0};
            std::vector<Span> spans;
            size_t span{0};
            uint32_t at{0}; ///< into spans[span]
            bool firmware{false};
            std::vector<uint8_t> *into{nullptr}; ///< a class's own memory, not card memory (open_transfer_into())
        };

        // the registers
        uint8_t status() const;
        uint8_t isr() const;
        uint8_t fwslot() const;
        const FwSlot &fw_running_slot() const;
        Tick base_next() const;
        uint8_t proto_peek(uint32_t offset) const;
        void proto_write(uint32_t offset, uint8_t data);
        void ctrl_write(uint8_t data);
        // the rings
        uint32_t evt_free() const;
        bool evt_fits(size_t bytes) const; ///< a record of `bytes` fits now, a wrap marker included
        void evt_put(const Pending &p);
        void post(Pending p); ///< a protocol event: written now, or queued in order for room
        void flush();         ///< what waits for room, as much as fits
        void ring_error();
        bool execute(const Command &c, Reply &r, Outcome &o);
        Outcome protocol_command(const Command &c, Reply &r);
        int protocol_args(uint8_t op) const;
        unsigned results_of(const Command &c) const;
        void names(const Command &c, std::vector<uint16_t> &out) const;
        // transfers
        void data_in(uint8_t b);
        uint8_t data_out();
        void transfer_byte_done();
        void close_transfer(uint8_t status);
        void abandon_transfer();
        // memory
        /// A free run of `size` bytes in [lo, hi) starting on a multiple of `align` (a power of 2) from lo.
        bool find_hole(uint32_t lo, uint32_t hi, uint32_t size, uint32_t &at, uint32_t align = 1) const;
        void free_extent(uint32_t addr, uint32_t size);
        void free_handle(uint16_t h);
        void free_all();
        uint32_t free_bytes() const;
        uint32_t largest_hole() const;
        // reset, restart, boot
        void reset_card();
        void restart(bool power);
        void come_up();
        void commit_image();
        void finish_flash();

        Identity id_;
        std::vector<uint8_t> mem_;
        std::map<uint16_t, Handle> handles_;
        std::map<uint32_t, uint32_t> used_; ///< card address -> bytes: handles' runs, and those kept (held_)
        std::map<uint32_t, uint32_t> held_; ///< runs freed or moved that the class still shows
        std::array<uint8_t, dp::CMD_SIZE> cmd_{};
        std::array<uint8_t, dp::EVT_SIZE> evt_{};
        uint16_t cmd_head_{0}, cmd_tail_{0}, evt_head_{0}, evt_tail_{0};
        uint8_t head_lo_{0}, tail_lo_{0};          ///< the host's low bytes, until their high bytes come
        uint8_t ctrl_{0}, ien_{0}, edges_{0}, error_{0};
        bool cmderr_{false}, pumping_{false};
        uint16_t mask_{0xFFFF};
        std::deque<Pending> waiting_; ///< protocol events (and LOSTs) waiting for room, in order
        struct Deferred
        {
            Pending p;
            bool cls{false};
        };
        std::vector<Deferred> deferred_; ///< what a command posts while it runs: after its reply
        bool deferring_{false};
        uint32_t latch_time_{0}, latch_xleft_{0};
        uint8_t latch_tail_hi_{0}, latch_head_hi_{0};
        Transfer xfer_;
        std::vector<uint8_t> image_; ///< a firmware image received
        bool image_whole_{false};
        Firmware fw_{};
        uint8_t running_{0};
        bool fellback_{false}, ready_{false}, booted_{false};
        Tick ready_at_{0};          ///< READY comes then (while not ready)
        Tick flash_at_{NO_EVENT};   ///< the image's write ends then (FWBUSY)
        Firmware flashing_{};       ///< the record the write leaves
        uint8_t flash_tag_{0}, flash_slot_index_{1};
        FwSlot flash_slot_{};
        uint32_t masked_{0}; ///< the class's events EVENTS left out
#ifdef EMU_FAULT_HOOKS
        bool irq_dead_{false}, never_ready_{false};
        uint32_t faults_{0};
        uint32_t reg_fault_{0}; ///< set_register_fault()'s offset; 0 (the class's own) is none
        uint8_t reg_and_{0xFF}, reg_or_{0};
        unsigned ident_index_{0};
        uint8_t ident_xor_{0};
        uint32_t mem_fault_{UINT32_MAX};
        uint8_t mem_and_{0xFF}, mem_or_{0};
        /// The bad cell made to hold its stuck bits.
        void stick_cell()
        {
            if (mem_fault_ < mem_.size())
                mem_[mem_fault_] = static_cast<uint8_t>((mem_[mem_fault_] & mem_and_) | mem_or_);
        }
#else
        void stick_cell() {}
#endif
    };
} // namespace ooe::emu
