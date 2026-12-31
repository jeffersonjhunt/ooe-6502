#pragma once

/**
 * @file ooe/test_api.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The test API (phase B, B-5): a machine from its file, run for durations and driven as a user would.
 * @version 0.17.0
 * @date 2026-12-31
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
 * kit's machine file as oo-2's hw/design.md says, by its MANIFEST or the one .machine in the folder; 0.8.0 (additive)
 * the faults for the diagnostics (oo-2's hw/design.md, "Fault injection for the diagnostics"; its diag.md's "What is
 * left", item 7): each applied to the loaded machine by a call (fault_*(), at the end of the class) and cleared by
 * clear_fault() or clear_faults(), the overlays moved here from test/host (ooe/fault_devices.h) and the models'
 * hooks (Oo2Bridge, DmaController, DpCard and SdCard's set_faults() and the rest), and power_cycle(); the rest of
 * the OO-2's list (the flash's pages) comes with the milestones that need it. 0.9.0 (additive) the OO-2's sound card
 * (dp_sound.h): the protocol's faults reach it by its module as any protocol card's, and fault_sound_codec(), its
 * codec's clock wrong (the diagnostics' stage 10, "a short stream's rate"). 0.10.0 (a removal, before the API's
 * 1.0) drops fault_sysro_dead() and fault_abort_dead(): the OO-2's north bridge has no EMUCTL now (oo-2's spec,
 * 2026-12-04: the OO-2 runs no OO-1 software), so there is no guard for them to break. 0.11.0 (additive) one IRQ
 * raised on the OO-2, spurious_irq() and module_irq() (with irq_held()): /IRQ pulled once, the bridge's poll seeing
 * no card or the module named, dropped when the CPU fetches its vector (OODOS S2's P12, the owner, 2026-12-04).
 * 0.12.0 (additive) fault_sd_read(unit, lba): a READ failed on any of the SD card's units, an image unit's (1-7)
 * sector the one within the unit, so a sector of a volume mounted from an image file can fail (OODOS S12e, the
 * owner, 2026-12-05); fault_sd_read(lba) stays unit 0's. 0.13.0 (additive) set_observer(): a caller's cycle observer
 * on the machine, kept through power_cycle() and every later load(), as the cycle profiler (cycle_profiler.h,
 * docs/PROFILE.md) wants. 0.14.0 (additive) set_ooap(): the OO-AP switch (Session::Config::ooap), off by default, for
 * every later load() and power_cycle(), so a suite can run a kit with the optional card fitted. 0.15.0 (additive) the
 * waits on a condition (ooe-6502 issue 85): run_until(), wait_for_screen(), wait_frame(), dp_ready() and dp_reply().
 * Each runs until what a test waits for has happened, and its limit, in the machine's time, only bounds a failure:
 * a test waits on the machine, never on a guess at how long it takes. 0.16.0 (additive) the dual-816 card's CPU 1
 * (ooe-6502 issue 113): set_cpu1(), its switch (Session::Config::cpu1), off by default, for every later load() and
 * power_cycle(); cpu1_fitted() and cpu1_started(); and CPU 1's registers, count and WAI beside CPU 0's, regs816(cpu),
 * cycles(cpu) and waiting(cpu), and its breaks, break_at_long(cpu, ...), at the same labels (one ROM). The calls without
 * a CPU mean CPU 0, as before. 0.16.1 (issue 115, the cores interleaved cycle by cycle): break_at_long(1, ...) stops
 * only with CPU 1 between instructions (Session::at_boundary()), as CPU 0's always has. 0.17.0 (additive) the north
 * bridge revision 7's multiplier and divider (ooe-6502 issue 165): set_muldiv(), its switch (Session::Config::muldiv),
 * on by default, for every later load() and power_cycle(): off, a machine file's `northbridge oo2 rev=7` is revision 6.
 */

#include "ooe/test_time.h"

#include "oo2_bridge.h"
#include "session.h"
#include "symbols.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ooe::test
{
    struct Overlay; // ooe/fault_devices.h
}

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
        /// (0.8.0) The keyswitch OFF and back to RUN (Session::power_cycle()): a new machine from the same files, so
        /// every fault is gone with the old one, and forgotten. @return false, with error()
        bool power_cycle();
        /// (0.13.0) A caller's observer (Session::set_observer(); nullptr: none) on the loaded machine, and on every
        /// one after it, power_cycle()'s and load()'s, from before their reset: a MachineObserver (the cycle profiler,
        /// cycle_profiler.h) is attached to each. Not owned: it must outlive the Rig, or be taken off first.
        void set_observer(ooe::emu::CycleObserver *observer);
        /// (0.14.0) The OO-AP switch (Session::Config::ooap; the owner's answer 9, ooap's plan APE6): with it on, a
        /// machine file's `ooap` line is fitted. Off by default, so its module is empty. It takes effect at the next
        /// load() or load_kit(), and the loaded machine's power_cycle() keeps the switch it was loaded with.
        void set_ooap(bool on) { ooap_ = on; }
        bool ooap() const { return ooap_; }
        /// (0.16.0) The dual-816 card's CPU 1 switch (Session::Config::cpu1; oo-2's D4, off by default, Q3): with it on,
        /// a machine file's second `cpu` line is fitted and both CPUs run. It takes effect at the next load() or
        /// load_kit(), and the loaded machine's power_cycle() keeps the switch it was loaded with.
        void set_cpu1(bool on) { cpu1_ = on; }
        bool cpu1() const { return cpu1_; }
        /// (0.17.0) The north bridge revision 7's multiplier and divider switch (Session::Config::muldiv; on by
        /// default): off, a machine file's `northbridge oo2 rev=7` is built as revision 6 exactly. It takes effect at
        /// the next load() or load_kit(), and the loaded machine's power_cycle() keeps the switch it was loaded with.
        void set_muldiv(bool on) { muldiv_ = on; }
        bool muldiv() const { return muldiv_; }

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
        /// (0.15.0) Run `step` at a time, for the limit, rounded up to whole steps, until `pred` holds (checked before
        /// the first step, and after each). The limit bounds a failure; it is never the wait. @return whether it
        /// holds; false, with error() naming the wait and its limit, if the limit ran out (error() is left as it was
        /// when it holds)
        bool run_until(const std::function<bool(const Rig &)> &pred, const Duration &limit,
                       const Duration &step = frames(1));
        /// (0.15.0) Run a frame at a time, at most `limit`, until screen_text() holds `text`. @return whether it does;
        /// false, with error() naming the text and the limit, if it never did
        bool wait_for_screen(const std::string &text, const Duration &limit);
        /// (0.15.0) Run, at most `limit`, until the video card has shown a whole frame drawn from the machine as it
        /// is now: its frame count up by two (the first vertical blank latches the registers, the second ends the
        /// frame drawn from them), checked every 0.1 ms. @return whether it has; false, with error(), with no video
        /// card or when the limit ran out (error() names it)
        bool wait_frame(const Duration &limit);

        // ---- the serial line ---------------------------------------------------------------------------------

        /// Keys for the serial line (the console), each offered until the machine takes it.
        void type(const std::string &keys) { session_->send(keys); }
        /// Everything the machine printed on the serial line since the last take_output().
        std::string take_output();

        // ---- the USB keyboard --------------------------------------------------------------------------------

        /// Text typed on the USB card's keyboard (a US layout: ASCII, \r or \n for Enter, \b Backspace,
        /// \t Tab, \x1B Escape), at the keyboard's pace. The text comes out exactly as given, whatever the card's
        /// Caps Lock is: each letter goes with Shift or without as the card's Caps Lock is at its turn
        /// (UsbCard::queue_typed()), and a Caps Lock key pressed before it (usb_key()) still turns Caps Lock over.
        /// @return false, with error(): no USB card, or a character with no key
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
        /// The card's events since the last call (its event ring read to its head, and the tail moved), after those
        /// dp_reply() read and kept (0.15.0); empty with no card.
        std::vector<ooe::emu::DpCard::Event> dp_events(uint8_t module);
        /// (0.15.0) Run, at most `limit`, until the protocol card in `module` is READY (DP_STATUS: its firmware
        /// up), checked every 0.1 ms. @return whether it is; false, with error(), with no card or when the limit ran
        /// out (error() names the module and the limit)
        bool dp_ready(uint8_t module, const Duration &limit);
        /// (0.15.0) Run, at most `limit`, until the card in `module` has posted the REPLY to the command tagged
        /// `tag`, its event ring read every 0.1 ms. The other events read meanwhile are kept, in order, for the next
        /// dp_events(), which returns them before the ring's. A REPLY read and kept so is found by a later
        /// dp_reply() for its tag until dp_events() drains the kept events: so don't reuse a tag while its REPLY may
        /// still be kept, uncollected, or the later wait takes the earlier REPLY. @return the REPLY, or nothing, with
        /// error() (none came in the limit, or no card)
        std::optional<ooe::emu::DpCard::Event> dp_reply(uint8_t module, uint8_t tag, const Duration &limit);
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

        // ---- the OO-2's interrupts (0.11.0) ----------------------------------------------------------------------
        //
        // One IRQ raised by the north bridge's hook (Oo2Bridge::raise_irq(), the testhooks variant), for the handlers
        // a test can't otherwise reach (oo-2's hw/design.md, "Vectored IRQs"). /IRQ is pulled once, whatever the I
        // flag, and held until the CPU takes it: its next IRQ vector fetch, native mode's $00FFEE (after the poll in
        // its first cycle has seen it, or not) or emulation mode's $00FFFE (memory's vector, IRQ's and BRK's alike);
        // a reset drops it too. Then it is gone: nothing to clear. One at a time.

        /// /IRQ with no card answering the poll: the vector is IVBASE + 4 x 15, the spurious entry (a card that let go
        /// between /IRQ and the fetch), and IRQWHO reads NONE meanwhile. @return false, with error(): no OO-2 north
        /// bridge, or one already held
        bool spurious_irq();
        /// /IRQ with module `module`'s line low in the poll (0-$E, a card there with its IRQ wired: `irq` on its
        /// line, or the bridge's own $D): IRQL, IRQH and IRQWHO show it, and the vector is that module's entry; the
        /// card's own registers say nothing, so its handler finds nothing to do. @return false, with error(): no OO-2
        /// north bridge, a module out of range or with no such card, or one already held
        bool module_irq(uint8_t module);
        /// An IRQ spurious_irq() or module_irq() raised is still held: the CPU hasn't taken it.
        bool irq_held() const;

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
        /// (0.16.0) The dual-816 card's CPU 1 is fitted (set_cpu1() and the file's line), and out of reset (RUN1 set).
        bool cpu1_fitted() const { return session_->cpu1_fitted(); }
        bool cpu1_started() const { return session_->cpu1_started(); }
        /// (0.16.0) CPU `cpu`'s registers, count and WAI: 0 CPU 0's (regs816(), cycles(), as above); 1 CPU 1's, at their
        /// defaults when it isn't fitted.
        const ooe::emu::Registers816 &regs816(unsigned cpu) const { return session_->regs816(cpu); }
        uint64_t cycles(unsigned cpu) const { return session_->cycles(cpu); }
        bool waiting(unsigned cpu) const { return session_->waiting(cpu); }
        /// (0.16.0) A 65816 break on CPU `cpu`: run an instruction at a time (Session::run_one(), of whichever core the
        /// two CPUs' rule picks), at most `limit` of the machine's time (CPU 0's), until CPU `cpu` is about to fetch at
        /// `addr` (and `when`, if given, holds). CPU 1 must have started. @return whether it got there
        bool break_at_long(unsigned cpu, uint32_t addr, const Duration &limit,
                           const std::function<bool(const Rig &)> &when = {});
        /// The same at a label. @return false, with error(), for a label that isn't one
        bool break_at_long(unsigned cpu, const std::string &name, const Duration &limit,
                           const std::function<bool(const Rig &)> &when = {});

        // ---- faults for the diagnostics (0.8.0) ------------------------------------------------------------------
        //
        // oo-2's hw/design.md, "Fault injection for the diagnostics": each one a real board could have, for the stage
        // that should name it. A call applies one to the loaded machine and returns its FaultId (0, with error(): the
        // machine hasn't the part, or the arguments are out of range); clear_fault() takes it off. An overlay
        // (ooe/fault_devices.h) is mapped over the machine's own devices and, cleared, passes everything through; a
        // hook is the model's own (EMU_FAULT_HOOKS), set and put back. One fault a hook at a time: a second of the
        // same kind on the same part replaces the first's setting, and clearing either puts the part right. Faults
        // outlast a reset (START, CTRL's RESET: a stuck bit stays stuck) and go with the machine: load() and
        // power_cycle() forget them (a power cycle through session() leaves records that clear_fault() mustn't
        // touch: use the Rig's).

        /// A fault applied; 0 is none.
        using FaultId = unsigned;
        /// Stages 1, 2, 3 and 4-6 (an overlay, BitFault): the `size` bytes at `first` in `space` read
        /// (v AND and_mask) OR or_mask: a bad cell (bank 0's stack or system area, a stuck bit for the march), a data
        /// line stuck on one RAM part (its 2 MB), or in Space::Rom (offsets into the CPU card's flash, page x $10000)
        /// a flash page's byte wrong. A block of any size, 24-bit, over whatever is mapped there.
        FaultId fault_bits(uint32_t first, uint32_t size, uint8_t and_mask, uint8_t or_mask,
                           ooe::emu::Space space = ooe::emu::Space::Memory);
        /// Stages 9 and 12-13 (an overlay, BitFault): I/O register `io_offset` (Space::Io: $F80000 + io_offset on
        /// the OO-2) reads (v AND read_and) OR read_or and takes (d AND write_and) OR write_or, its card's /WAIT
        /// kept: an ID byte wrong, the VIA's timer wrong (a counter's bit stuck), a DISPLAY bit stuck (a write mask:
        /// the lights and the read back both).
        FaultId fault_register(uint32_t io_offset, uint8_t read_and, uint8_t read_or, uint8_t write_and = 0xFF,
                               uint8_t write_or = 0);
        /// Stage 3 (an overlay on word cycles, WordLaneFault): D8-D15 wrong on a word cycle only (DMA's WIDE), the
        /// odd byte (v AND and_mask) OR or_mask, read or written, over the `size` bytes at `first` (both even); the
        /// CPU's byte cycles never see it.
        FaultId fault_word_lane(uint32_t first, uint32_t size, uint8_t and_mask, uint8_t or_mask);
        /// Stages 4-6 (an overlay, AddressFault): over the `size` bytes at `first`, an address `a` reaches
        /// (a AND and_mask) OR or_mask: A`n` stuck at 0 is and_mask ~(1 << n), stuck at 1 or_mask 1 << n; reads and
        /// writes, so two cells answer as one.
        FaultId fault_address(uint32_t first, uint32_t size, uint32_t and_mask, uint32_t or_mask);
        /// Stages 4-6 (an overlay, AddressFault): lines A`line_a` and A`line_b` shorted (each reads as their AND).
        FaultId fault_address_short(uint32_t first, uint32_t size, unsigned line_a, unsigned line_b);
        /// Stages 4-6 and 12-13 (an overlay, FloatingBus): nothing answers the `size` bytes at `first` in `space`: a
        /// read gives the last byte the 65816 fetched, a write goes nowhere: a RAM part not answering (one `ram`
        /// line floated, its 2 MB), or an empty module's block, whose ID byte read twice disagrees. A 65816
        /// machine's.
        FaultId fault_floating(uint32_t first, uint32_t size, ooe::emu::Space space = ooe::emu::Space::Memory);
        /// Stage 13 (an overlay, the OO-1's SerialFault): COM2's receiver loses bit 3, so its internal loopback
        /// gives every byte back with it clear.
        FaultId fault_com2_loopback();
        /// Stage 1 (a bridge hook): ROMPG`slot`'s bits stuck: the page the slot shows, and ROMPG reads, is
        /// (written AND and_mask) OR or_mask.
        FaultId fault_rompg(unsigned slot, uint8_t and_mask, uint8_t or_mask);
        /// Stage 2 (a bridge hook): BOOTCTL's SHADOW stuck at 1, a 0 written ignored.
        FaultId fault_shadow_stuck();
        /// Stage 3 (a bridge hook): the bank-byte latch's bits stuck: a CPU cycle's A16-A23 are
        /// (bank AND and_mask) OR or_mask.
        FaultId fault_bank_latch(uint8_t and_mask, uint8_t or_mask);
        /// Stage 7 (a bridge hook): ID `id`'s line in the interrupt poll stuck low (0-$F).
        FaultId fault_poll_low(uint8_t id);
        /// Stage 7 (a bridge hook): IRQWHO reads (v AND and_mask) OR or_mask.
        FaultId fault_irqwho(uint8_t and_mask, uint8_t or_mask);
        /// Stage 7 (a bridge hook): RTCCTL's BUSY stuck at 1.
        FaultId fault_rtc_busy();
        /// Stage 7 (a bridge hook): the timebase's, carried from the OO-1's: MSF never set, MSF not cleared by a 1,
        /// MSS not restarted.
        FaultId fault_timebase(ooe::emu::Oo2Bridge::TimebaseFault kind);
        /// Stage 8 (a DMA hook): channel `channel`'s register `reg` ($0-$C of its block) holds (written AND and_mask)
        /// OR or_mask.
        FaultId fault_dma_register(unsigned channel, uint8_t reg, uint8_t and_mask, uint8_t or_mask);
        /// Stage 8 (a DMA hook): ASPACE's and DSPACE's RAM bit ignored: /TOPRAM never pulled.
        FaultId fault_dma_topram_ignored();
        /// Stage 8 (a DMA hook): channel `channel`'s transfer never reaches its count: it stops with `left` bytes
        /// (or fewer) to go, ENABLE still set, no TC.
        FaultId fault_dma_stall(unsigned channel, uint32_t left = 1);
        /// Stages 9-11 (a base hook): the protocol card in `module` never sets READY: its firmware is restarted
        /// (FWRESTART) and never comes up. Cleared, it is restarted again and comes up.
        FaultId fault_dp_never_ready(uint8_t module);
        /// Stages 9-11 (the base's firmware record): FELLBACK set: an image marked to boot on trial in the other
        /// slot fails to come up at a FWRESTART, and the card falls back to the one it ran. Cleared, the record is
        /// put back and the card restarted.
        FaultId fault_dp_fellback(uint8_t module);
        /// Stages 9-11 (a base hook): the protocol's register at `offset` ($080-$0BF: DP_MAGIC, DP_CLASS) reads
        /// (v AND and_mask) OR or_mask.
        FaultId fault_dp_register(uint8_t module, uint32_t offset, uint8_t and_mask, uint8_t or_mask);
        /// Stages 9-11 (a base hook): IDENTIFY's reply byte `index` (0-63) XORed with `x`, disagreeing with the
        /// registers.
        FaultId fault_dp_identify(uint8_t module, unsigned index, uint8_t x);
        /// Stages 9-11 (a base hook, sound's set_faults() moved to the base): SELFTEST finds the parts in `parts`
        /// failing.
        FaultId fault_dp_selftest(uint8_t module, uint32_t parts);
        /// Stages 9-11 (a base hook): a bad cell of card memory at `addr`, holding (v AND and_mask) OR or_mask, so
        /// CHECKSUM fails.
        FaultId fault_dp_memory(uint8_t module, uint32_t addr, uint8_t and_mask, uint8_t or_mask);
        /// Stages 9-11 (a base hook, sound's set_irq_dead() moved to the base): the card's line dead.
        FaultId fault_dp_irq_dead(uint8_t module);
        /// Stage 12 (an SD card hook): the card's READ of unit 0's sector `lba` fails, ERR_CRC
        /// (SdCard::ANY_LBA: every sector).
        FaultId fault_sd_read(uint64_t lba);
        /// (0.12.0) Stage 12 (an SD card hook): the card's READ of unit `unit`'s sector `lba` fails, ERR_CRC
        /// (SdCard::ANY_LBA: every sector of that unit): unit 0 is fault_sd_read(lba); an image unit's (1-7) `lba`
        /// is the sector within the unit, as a READ on it puts it in LBA. The unit needn't be mounted yet. One SD
        /// read fault at a time, as any hook's: this replaces fault_sd_read(lba)'s, and either cleared clears it.
        FaultId fault_sd_read(unsigned unit, uint64_t lba);
        /// Stage 12 (an SD card hook): DATAW's bytes swapped, and a word grant's lanes.
        FaultId fault_sd_dataw_swapped();
        /// (0.9.0) Stage 10 (a sound card hook, DpSound::set_codec_fault()): the OO-2 sound card's codec clock off
        /// by `ppm` parts per million (-500,000 to 500,000, not 0; positive fast), so a stream plays its frames that
        /// much early or late: "a short stream's rate".
        FaultId fault_sound_codec(int32_t ppm);
        /// Take fault `id` off. @return false, with error(), for an id that isn't applied
        bool clear_fault(FaultId id);
        /// Take every fault off.
        void clear_faults();
        /// The faults applied now.
        size_t faults() const { return faults_.size(); }

        /// The session under the rig: for what it doesn't wrap.
        Session &session() { return *session_; }
        const Session &session() const { return *session_; }

    private:
        bool fail(const std::string &why);
        /// run_until()'s loop, `what` named in error() if the limit runs out.
        bool until(const std::function<bool(const Rig &)> &pred, const Duration &limit, const Duration &step,
                   const std::string &what);
        /// fail()'s for a fault: 0, with error().
        FaultId no_fault(const std::string &why);
        /// A fault applied: its overlay (owned here while the machine maps it), if any, and how it comes off.
        struct Fault
        {
            FaultId id{0};
            std::unique_ptr<ooe::emu::Device> overlay;
            std::function<void()> clear;
        };
        /// An overlay `f` (its fields set) mapped over bus address `first`. @return its id, or 0
        FaultId add_overlay(std::unique_ptr<ooe::test::Overlay> f, uint32_t first, const std::string &what);
        /// A hook's fault: `clear` puts it back. @return its id
        FaultId add_hook(std::function<void()> clear);
        /// The machine's faults forgotten (it has gone): their overlays freed.
        void forget_faults();

        // Declared before session_, so destroyed after it: the machine maps the overlays they own.
        std::vector<Fault> faults_;
        std::vector<std::unique_ptr<ooe::emu::Device>> cleared_; ///< overlays taken off, still mapped
        FaultId next_fault_{1};

        std::unique_ptr<Session> session_;
        ooe::emu::CycleObserver *observer_{nullptr}; ///< set_observer()'s, for each machine
        bool ooap_{false}; ///< set_ooap()'s, for each load()
        bool cpu1_{false}; ///< set_cpu1()'s, for each load()
        bool muldiv_{true}; ///< set_muldiv()'s, for each load()
        std::string output_; ///< taken from the session, not yet by take_output()
        std::map<uint8_t, std::vector<ooe::emu::DpCard::Event>> kept_; ///< dp_reply()'s other events, by module
        Labels labels_;
        std::string error_;
    };
} // namespace ooe::test_api
