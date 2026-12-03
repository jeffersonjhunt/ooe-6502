#pragma once

/**
 * @file ooe/test_api.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The test API (phase B, B-5): a machine from its file, run for durations and driven as a user would.
 * @version 0.7.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * A Rig is one machine under test: loaded from a machine file (or a kit's folder, the file and its images
 * together), run for lengths of time on its own clock (ooe/test_time.h's durations: `rig.run_for(ms(500))`,
 * `frames(1)`), typed at on the serial line or the USB keyboard, read on the serial line and the video card's
 * text, its physical memory read and written, a card image put in the SD slot, and stopped at a label from an
 * ld65 -Ln file. What it doesn't wrap, session() reaches.
 *
 * It is built on the libraries' testhooks variant (cmake/variants.cmake), so a test can use the devices' fault
 * hooks too. A consumer takes it as a package, never by listing libraries or passing -DEMU_FAULT_HOOKS:
 *
 *   find_package(ooe-6502 REQUIRED COMPONENTS test_api)    target_link_libraries(t PRIVATE ooe::test_api)
 *   c++ ... $(pkg-config --cflags --libs ooe-test-api)     (the build tree's pkgconfig/ooe-test-api.pc)
 *
 * The API's version, version(), is reported, never checked, until the API's own 1.0: read it to say what a run
 * used, not to refuse one. 0.2.0 (the OO-2's M1, additive: oo-2's hw/design.md, "The test API") adds a 65816
 * machine's loading (load() runs a `cpu w65c816s` file), cpu(), regs816() and peek_cpu(); 0.3.0 (M2, additive)
 * 24-bit labels and breaks, label_long() and break_at_long(); 0.4.0 (M3, additive) the RAM under the top
 * megabyte, peek_physical(), read_physical(), poke_physical() and write_physical() with a /TOPRAM flag; 0.5.0 (M4b,
 * additive) the OO-2's video card's text in screen_text(), and the protocol cards: dp_card(), dp_send(),
 * dp_command(), dp_events(), dp_read() and dp_write(); 0.6.0 (M5, additive) the USB card's gamepads, pad() and
 * unplug_pad(), and the Console card's EXAM and DEP by the external grant with a /TOPRAM flag, exam() and dep(), the
 * grant's cycles in the session's trace (Session::TRACE_GRANT, TRACE_MASTER); 0.7.0 (additive) load_kit() finds a
 * kit's machine file as oo-2's hw/design.md says, by its MANIFEST or the one .machine in the folder; the rest of the OO-2's list (the
 * flash's pages) comes with the milestones that need it.
 */

#include "ooe/test_time.h"

#include "session.h"
#include "symbols.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ooe::test_api
{
    using ooe::test::cpu_cycles;
    using ooe::test::Duration;
    using ooe::test::frames;
    using ooe::test::ms;
    using ooe::test::seconds;
    using ooe::test::us;
    using ooe::test::video_frames;

    /// The API's version: reported, never checked.
    struct Version
    {
        unsigned major{0}, minor{0}, patch{0};
    };
    Version version();
    /// "0.1.0"
    std::string version_string();

    /// Labels from an ld65 -Ln file (`al 00C800 .NAME`), by name.
    class Labels
    {
    public:
        /// @return false, with `error` ("path:line: why"), if the file can't be read or a line is wrong
        bool load(const std::string &path, std::string &error) { return symbols_.load(path, error); }
        /// The label's address, or nothing (a label past $FFFF, a 65816's, too: find_long()'s).
        std::optional<uint16_t> find(const std::string &name) const;
        /// The label's 24-bit address (A0-A23), or nothing.
        std::optional<uint32_t> find_long(const std::string &name) const;
        size_t size() const { return symbols_.size(); }

    private:
        ooe::emu::Symbols symbols_;
    };

    class Rig
    {
    public:
        using Session = ooe::emu::Session;
        using RunResult = Session::RunResult;

        // ---- loading ---------------------------------------------------------------------------------------

        /// A kit's folder (oo1/1.0, oo2/0.1): its machine file, the images beside it, its bios.rom.lbl's labels
        /// (when there is one). The machine file is the .machine its MANIFEST names (0.7.0), else the one .machine
        /// in the folder; none, or more than one, is an error. The machine reset, not yet run. @return false,
        /// with error()
        bool load_kit(const std::string &dir);
        /// A machine file; `rom` replaces its first rom line's image (empty keeps it); `labels` an ld65 -Ln
        /// file the session knows too (empty: none). @return false, with error()
        bool load(const std::string &machine, const std::string &rom = "", const std::string &labels = "");
        bool loaded() const { return session_ != nullptr; }
        /// Why the last call that could fail did.
        const std::string &error() const { return error_; }

        // ---- time --------------------------------------------------------------------------------------------

        /// The rate the CPU's cycles keep time at (the machine's own `clock cpu`, unless the mode fixes one).
        uint32_t cpu_hz() const { return session_->cpu_hz(); }
        /// CPU cycles since power-on.
        uint64_t cycles() const { return session_->cycles(); }
        /// Run `n` CPU cycles (a halt or STP ends it early).
        RunResult run(uint64_t n);
        /// Run for `d` at the machine's rate.
        RunResult run_for(const Duration &d) { return run(d.at(cpu_hz())); }
        /// Run `step` at a time, at most `limit`, until the serial output not yet taken holds `text`.
        /// @return whether it does
        bool wait_for(const std::string &text, const Duration &limit, const Duration &step = frames(1));

        // ---- the serial line ---------------------------------------------------------------------------------

        /// Keys for the serial line (the console), each offered until the machine takes it.
        void type(const std::string &keys) { session_->send(keys); }
        /// Everything the machine printed on the serial line since the last take_output().
        std::string take_output();

        // ---- the USB keyboard --------------------------------------------------------------------------------

        /// Text typed on the USB card's keyboard (a US layout: ASCII, \r or \n for Enter, \b Backspace,
        /// \t Tab, \x1B Escape), at the keyboard's pace. @return false, with error(): no USB card, or a
        /// character with no key
        bool type_usb(const std::string &text);
        /// One key change, a HID usage, at the keyboard's pace. @return false, with error(): no USB card
        bool usb_key(uint8_t usage, bool down);
        /// (0.6.0) Gamepad `n` (0-3) holds `buttons` (UsbCard::PAD_UP and the rest: the d-pad, A, B, X, Y, L, R,
        /// Select, Start), plugged in by that number if it isn't, and kept through power cycles. @return false, with
        /// error(): no USB card with gamepads (its revision 2)
        bool pad(unsigned n, uint16_t buttons);
        /// (0.6.0) Gamepad `n` unplugged. @return false, with error(): no gamepads
        bool unplug_pad(unsigned n);

        // ---- the screen ----------------------------------------------------------------------------------------

        /// The video card's text: the first text layer that is on (80 or 40 columns, 30 rows), a line a row
        /// with its trailing spaces cut, each ending in '\n'; characters outside $20-$7E as '.'. Empty with no
        /// video card or no text layer showing. The OO-1's card, or (0.5.0) the OO-2's (`dpvideo`): its layer's
        /// MAP handle as its registers name it now, read from the card's memory.
        std::string screen_text() const;

        // ---- the device protocol's cards (0.5.0) ----------------------------------------------------------------

        /// The protocol card in module `module` (0-$F), or nullptr: its registers, identity, handles and memory.
        ooe::emu::DpCard *dp_card(uint8_t module) const { return session_->dp_card(module); }
        /// A command record (its 4-byte header and arguments) into the card's ring, as the host's driver writes
        /// it, and the doorbell rung; no bus cycle. @return false, with error(), if there's no card or no room
        bool dp_send(uint8_t module, const std::vector<uint8_t> &record);
        /// The same from its parts: the operation, its tag, its arguments and its flags.
        bool dp_command(uint8_t module, uint8_t op, uint8_t tag, const std::vector<uint8_t> &args, uint8_t flags = 0);
        /// The card's events since the last call (its event ring read to its head, and the tail moved); empty
        /// with no card.
        std::vector<ooe::emu::DpCard::Event> dp_events(uint8_t module);
        /// Bytes of handle `h` from `offset`, no bus cycle: empty if there's no card, no such handle, or they run
        /// past it.
        std::vector<uint8_t> dp_read(uint8_t module, uint16_t h, uint32_t offset, size_t n) const;
        /// Bytes into handle `h` at `offset`, no bus cycle. @return false, with error(), as dp_read() fails
        bool dp_write(uint8_t module, uint16_t h, uint32_t offset, const std::vector<uint8_t> &bytes);

        // ---- memory --------------------------------------------------------------------------------------------

        /// A CPU address through the windows as they are now, no bus cycle taken.
        uint8_t peek(uint16_t addr) const { return session_->peek(addr); }
        /// A 65816's 24-bit address as the CPU would read it now, through the north bridge's map (the OO-2's boot
        /// shadow and ROM pages included), no bus cycle taken.
        uint8_t peek_cpu(uint32_t addr) const { return session_->peek_long(addr); }
        /// A physical address (A0-A23), no bus cycle taken.
        uint8_t peek_physical(uint32_t addr) const { return session_->peek_physical(addr); }
        std::vector<uint8_t> read_physical(uint32_t addr, size_t n) const;
        /// Into RAM at a physical address, no bus cycle taken (a test's setup).
        void poke_physical(uint32_t addr, uint8_t data) { session_->write_physical(addr, data); }
        void write_physical(uint32_t addr, const std::vector<uint8_t> &bytes);
        /// The same four with /TOPRAM as given (0.4.0): `topram` true reaches the OO-2's RAM under the top
        /// megabyte (its `topram` line's), which the CPU never sees; below $F00000 it changes nothing.
        uint8_t peek_physical(uint32_t addr, bool topram) const { return session_->peek_physical(addr, topram); }
        std::vector<uint8_t> read_physical(uint32_t addr, size_t n, bool topram) const;
        void poke_physical(uint32_t addr, uint8_t data, bool topram) { session_->write_physical(addr, data, topram); }
        void write_physical(uint32_t addr, const std::vector<uint8_t> &bytes, bool topram);

        // ---- the SD slot -----------------------------------------------------------------------------------------

        /// A card image (whole 512-byte sectors) into the slot, held in memory. @return false, with error()
        bool insert_sd(std::vector<uint8_t> bytes, const std::string &name = "card");
        /// Any media into the slot (MemoryMedia, a host file...). @return false, with error()
        bool insert_sd(std::shared_ptr<ooe::emu::SdMedia> media);
        void eject_sd() { session_->eject_sd(); }
        /// The mass storage card (its units, its registers), or nullptr.
        ooe::emu::SdCard *sd() const { return session_->sd(); }

        // ---- the Console card (0.6.0) -------------------------------------------------------------------------

        /// An EXAM at the 24-bit physical `addr`, `topram` pulling /TOPRAM, by the Console card's revision 2 as its
        /// remote panel makes one: the card takes the bus by the CPU card's external grant. Halted, it takes no time;
        /// running, the machine runs on to the grant (the next cycle boundary outside a DMA take and the CPU's lock).
        /// An I/O register's read has its side effects; the CPU card's own registers and the flash read $FF.
        /// @return the byte, or nothing, with error(): no revision 2 card, or the CPU stopped
        std::optional<uint8_t> exam(uint32_t addr, bool topram = false);
        /// A DEP of `data` the same way (the switches' low byte carries it, and keeps it). @return false, with error()
        bool dep(uint32_t addr, uint8_t data, bool topram = false);

        // ---- labels and breaks ---------------------------------------------------------------------------------

        /// More labels, from an ld65 -Ln file (a loader's, a program's). @return false, with error()
        bool add_labels(const std::string &path);
        /// A label of add_labels()'s files, else of the machine's (load()'s `labels`), or nothing.
        std::optional<uint16_t> label(const std::string &name) const;
        /// Run an instruction at a time, at most `limit`, until the CPU is about to run `addr` (and `when`,
        /// if given, holds there). @return whether it stopped there
        bool break_at(uint16_t addr, const Duration &limit, const std::function<bool(const Rig &)> &when = {});
        /// The same at a label. @return false, with error(), for a label that isn't one
        bool break_at(const std::string &name, const Duration &limit, const std::function<bool(const Rig &)> &when = {});
        /// A label's 24-bit address (an ld65 -Ln file's `al FF1234 .NAME`), of add_labels()'s files, else of the
        /// machine's, or nothing.
        std::optional<uint32_t> label_long(const std::string &name) const;
        /// A 65816's break: run an instruction at a time, at most `limit`, until the CPU is about to fetch its
        /// opcode at `addr` (A0-A23: PBR and PC), and `when`, if given, holds there. @return whether it stopped there
        bool break_at_long(uint32_t addr, const Duration &limit, const std::function<bool(const Rig &)> &when = {});
        /// The same at a label. @return false, with error(), for a label that isn't one
        bool break_at_long(const std::string &name, const Duration &limit,
                           const std::function<bool(const Rig &)> &when = {});

        // ---- the CPU -------------------------------------------------------------------------------------------

        /// The machine's CPU: "nmos6502", "w65c02s" or "w65c816s".
        const std::string &cpu() const { return session_->cpu(); }
        /// A 6502 machine's registers (a set at its defaults on a 65816 machine).
        const ooe::emu::Registers &regs() const { return session_->regs(); }
        /// A 65816 machine's registers: C, X, Y, S, D, DBR, PBR, PC, P and E (a set at its defaults on a 6502 one).
        const ooe::emu::Registers816 &regs816() const { return session_->regs816(); }
        /// STP: only a reset gets out.
        bool stopped() const { return session_->stopped(); }

        /// The session under the rig: for what it doesn't wrap.
        Session &session() { return *session_; }
        const Session &session() const { return *session_; }

    private:
        bool fail(const std::string &why);

        std::unique_ptr<Session> session_;
        std::string output_; ///< taken from the session, not yet by take_output()
        Labels labels_;
        std::string error_;
    };
} // namespace ooe::test_api
