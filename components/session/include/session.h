#pragma once

/**
 * @file session.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief One running machine, driven a budget of cycles at a time: the WebUI's core.
 * @version 0.14.0
 * @date 2026-12-31
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * A Session owns a machine built from a description, its CPU and its
 * console (the serial terminal), and runs it for a budget of cycles per
 * call. It never sleeps and never touches a terminal or a clock: the
 * caller paces it (the browser runs one budget per animation frame), which
 * is what makes the whole thing testable on the host and portable to
 * WebAssembly (apps/web) unchanged.
 *
 * The run loop is the app's (apps/emu/emulator.cpp) without the debugger:
 * before each instruction the Console card may stop it (a HALT, a
 * breakpoint), IRQ is sampled after each, the card's /NMI and START are
 * taken after each, and the console is serviced about every 64 cycles,
 * offering the next queued key until the machine takes it. A run stops at
 * the budget (overshooting by at most one instruction), at a halt, or at
 * STP, which ends the run at once rather than idling through the budget.
 *
 * The panel goes through the card exactly as hw/design.md describes it:
 * the switches and keys are the card's inputs, and card_read()/card_write()
 * are its SPI header, which is what the ESP32 bridge will reach. So the
 * WebUI's Run, Halt and Step are the panel's HALT switch and CONT. A step
 * on a CPU waiting in WAI waits with it, the clock running, until an
 * interrupt ends the WAI, and stops on the instruction after (the handler's
 * first, or the one after the WAI if I is set): one idle cycle would leave
 * an idle OODOS where it was, its timer never due (step_wait_). A
 * machine without a `console` line has no panel: those calls do nothing,
 * card_read() returns $FF, and only STP and the budget stop a run.
 *
 * The CPU is the machine file's: a Cpu6502 (nmos6502, w65c02s) or a Cpu65816 (w65c816s, the OO-2's). The run
 * loop is written once over either core (run_core()), so the 6502's is compiled as it was; regs() is a 6502's
 * registers and regs816() a 65816's (each a set at its defaults on the other core), cpu() says which, and peek_long()
 * reads a 24-bit address as the CPU would now, through the north bridge's map (the OO-2's boot shadow too).
 * The trace's rows carry the bank (A16-A23 of the CPU's address); resolve_long() reads a 24-bit address or label,
 * and physical_long() and module_at_long() say what the backplane carries for one (the OO-2's geometry). The
 * Debugger's 65816 stepping is the emu app's (Debugger816), not here.
 *
 * Inspection never takes a bus cycle: registers, peek() (CPU address, with
 * the windows) and peek_physical() (A0-A23, the CPU card's view: bank 8 is
 * the aperture while the north bridge sends it there, by MAP's AP8), the
 * lamps, and a ring of the
 * latest bus cycles in the bus trace's terms (docs/BUS_TRACE.md), recorded
 * only while turned on.
 *
 * M5 (the OO-2's input and panel): the USB card's revision 2's gamepads, the host's as the joysticks are (set_pad(),
 * kept through power cycles); and the Console card's revision 2, whose EXAM and DEP take the bus by the CPU card's
 * external grant (exam(), deposit(): while halted with time standing still, while running at the next cycle
 * boundary). The trace shows the grant's cycles (TRACE_GRANT, then TRACE_MASTER's: the take, the access, the idle).
 *
 * A caller's observer (set_observer(), Config::observer; 0.7.0): told of every cycle, after the trace and the Console
 * card: the CPU's, the bus masters' (BusCycle::dma, as the card's CPLD sees them) and the external grant's
 * (BusCycle::master, as the trace sees them). It stays on through power_cycle() and set_cartridge(): each machine
 * built gets it again, before its reset. A MachineObserver (bus_cycle.h; the cycle profiler) is also told of each
 * machine (attach()) and of its going (detach()). With none, nothing on the run loop's path changes.
 *
 * The dual-816 card's CPU 1 (0.9.0, ooe-6502 issue 113): with Config::cpu1 on and a machine file that has CPU 1's line
 * (Machine::cpu1()), the Session runs both cores by a CpuPair (cpu_pair.h), by its rule, in
 * run_pair(); without, run_core() steps the one core exactly as before. The machine's time is CPU 0's count: a budget,
 * the service of the console and cycles() are CPU 0's. Each core's /IRQ is sampled by the pair; CPU 0 alone takes the
 * NMIs, the Apple IIe mode's pulse and START, as before, and a reset holds CPU 1 in reset (CPUCTL cleared). The Console
 * card halts both: its address compare is asked only before CPU 0's instructions (its MONSEL's choice is issue 114's),
 * and a CONT while halted lets one instruction through, of whichever core the rule picks. The per-CPU calls,
 * regs816(cpu), cycles(cpu), waiting(cpu) and stopped(cpu), and run_one(), are additive; the others mean CPU 0.
 *
 * CPU 1 in the debugger and the apps (0.10.0, ooe-6502 issue 114): the Console card's compare sees the fetches of the
 * CPU that MONSEL names (CPU 0's while it names none, as before), and its lights what that CPU's copies show (the
 * bridge's Route::COPY). step_cpu(cpu) is a debugger's step of either CPU. set_cpu1() sets the switch for the next
 * power on (a power cycle, or a new cartridge's rebuild), as the apps' settings do, and cpu1_socket() says whether the machine file has CPU 1's line at
 * all. A MachineObserver is told of CPU 1 (MachineObserver::attach_cpu1()). All additive.
 * 0.11.0 (issue 115): the pair interleaves the cores cycle by cycle. A step ends when either core's instruction is
 * whole, so the other may be part-way through one, showing its start's registers and count (at_boundary(cpu) says
 * which). The card's compare is asked while its CPU is between instructions and may start one; an NMI waits for CPU
 * 0's instruction to be whole (CpuPair::finish()).
 * 0.12.0 (issue 123): the pair's cores resume part-way through an instruction (CpuPair 0.3.0), in the same order.
 * The testhooks variant's set_pair_exact() picks E6's replay, for the tests that compare the two. A machine file's
 * CPU 1's line's lock (by bytes unless it ends `lock=card`) is passed to the pair (CpuPair::set_lock_by_address()).
 * All additive.
 * 0.13.0 (ooe-6502 issue 127): the emulator's own fetch breakpoints, a Debugger816's (debugger816.h, as apps/emu's
 * debugger has them), for a host whose debugger is the Console card's: on the OO-2's revision 6 the card's compare never
 * sees a fetch from the CPU card's RAM or flash unless MONSEL names that CPU, as on the real card, so a breakpoint
 * there would never fire. add_breakpoint() and the rest arm them at 24-bit PBR:PC, for either CPU: the run loop asks
 * a Debugger816 for each CPU before that CPU's instructions, each at its own boundary as the card is asked (R122-4's
 * rule kept: one asked again before its CPU has moved lets it through), and one that matches halts the card there (ConsoleCard::host_break(): STATUS's hit, LADDR and LSTAT the fetch's), so a host's Run, Step and hit
 * read it as the card's own. breakpoint_hit() says it was one of these. Only on a 65816 machine with a Console card;
 * kept through power cycles. All additive.
 * 0.14.0 (ooe-6502 issue 165): Config::muldiv, the multiplier and divider switch (MachineOptions::muldiv; on by
 * default): off, a machine file's `northbridge oo2 rev=7` is built as revision 6. set_muldiv() sets it for the next
 * power on, as set_cpu1() does. Additive.
 */

#include <array>
#include <functional>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "backplane_bridge.h"
#include "bus_cycle.h"
#include "console.h"
#include "console_card.h"
#include "cpu6502.h"
#include "cpu65816.h"
#include "cpu_pair.h"
#include "debugger816.h"
#include "disk2_card.h"
#include "dma_controller.h"
#include "dp_sound.h"
#include "dp_video.h"
#include "joystick_ports.h"
#include "machine.h"
#include "oo2_bridge.h"
#include "sd_card.h"
#include "sid_file.h"
#include "sound_card3.h"
#include "symbols.h"
#include "usb_card.h"
#include "video_card.h"

namespace ooe::emu
{
    class Session
    {
    public:
        struct Config
        {
            std::string machine;  ///< machine description file
            std::string rom;      ///< replaces the first rom line's image; empty keeps it
            std::string symbols;  ///< an ld65 -Ln label file, or empty
            /// The owner's Apple IIe ROM for the system flash's image 0 (MachineOptions::apple_rom), or none:
            /// read at the first build and by set_cartridge(); a power cycle keeps the flash instead.
            std::vector<std::string> apple_rom{};
            std::string apple_chars{}; ///< and its character ROM, set 0, or empty
            /// The Disk II card's PROMs (MachineOptions::disk2_boot, disk2_sequencer), or empty.
            std::string disk2_boot{}, disk2_sequencer{};
            /// The random number chip's bytes (MachineOptions::rng_source); empty, the fixed stream.
            std::function<uint8_t()> rng_source{};
            /// The OO-AP switch (MachineOptions::ooap): a machine file's `ooap` line fitted, at every build, power
            /// cycles included. Off by default: the card's module is empty.
            bool ooap{false};
            /// The dual-816 card's CPU 1 switch (MachineOptions::cpu1): a machine file's second `cpu` line fitted, at
            /// every build, power cycles included. Off by default: the socket is empty (SEEN stays 0).
            bool cpu1{false};
            /// (0.14.0) The multiplier and divider switch (MachineOptions::muldiv): with it on, the default, `northbridge
            /// oo2 rev=7` is revision 7; off, revision 6 exactly. At every build, power cycles included.
            bool muldiv{true};
            /// A caller's observer from the first machine's reset on (set_observer()), or nullptr. Not owned.
            CycleObserver *observer{nullptr};
        };

        enum class Stop : uint8_t
        {
            Budget,  ///< ran the whole budget
            Halted,  ///< the Console card holds the CPU (STATUS says whether a breakpoint did it)
            Stopped, ///< STP: only START, a reset or a power cycle gets out
        };

        struct RunResult
        {
            uint64_t cycles{0}; ///< cycles actually run
            Stop why{Stop::Budget};
        };

        /// One bus cycle, as the bus trace writes it.
        struct TraceRow
        {
            uint64_t cycle{0};
            uint32_t physical{0}; ///< A0-A23
            uint16_t cpu{0};      ///< the CPU's address
            uint8_t data{0};
            uint8_t module{NO_MODULE};
            uint8_t flags{0};     ///< TRACE_WRITE, TRACE_SYNC, TRACE_VPB (and the rest below)
            uint8_t bank{0};      ///< A16-A23 of the CPU's address: a 65816's bank byte; 0 on a 6502
        };
        static constexpr uint8_t TRACE_WRITE = 0x01, TRACE_SYNC = 0x02, TRACE_VPB = 0x04;
        /// The OO-2's external grant (M5): the arbiter's grant cycle; an external master's cycle (BE low), and of
        /// those, the take and the idle cycle, which select nothing (TRACE_IDLE).
        static constexpr uint8_t TRACE_GRANT = 0x08, TRACE_MASTER = 0x10, TRACE_IDLE = 0x20;
        /// The dual-816 card's CPU 1 made the cycle (BusCycle::STATUS_CPU1; 0.9.0). Never set with CPU 1 not fitted.
        static constexpr uint8_t TRACE_CPU1 = 0x40;

        /// Build the machine and reset it. @return nullptr with `error` on failure
        static std::unique_ptr<Session> create(const Config &config, std::string &error);

        ~Session();
        Session(const Session &) = delete;
        Session &operator=(const Session &) = delete;

        /// Run up to `budget` cycles.
        RunResult run(uint64_t budget);
        /// One instruction: with CPU 1 fitted, of the core the pair's rule picks (CPU 1's don't move cycles()); else
        /// run(1). For a break on either core.
        RunResult run_one();
        /// (0.10.0) A debugger's step of CPU `cpu` (0 or 1), the card halted or not: with the card halted, CONT's one
        /// instruction at a time (Console card's CONT, so LOCK still stops it), until CPU `cpu` has made one; the
        /// other runs what the pair's rule gives it meanwhile, so a step doesn't change the run. A CPU that can't run
        /// (held in reset, parked, in WAI or STP), or a machine with one CPU, gets one instruction of whichever core
        /// runs next, as CONT does. At most STEP_CPU_LIMIT (64) tries, counted in instructions, not cycles: a CPU
        /// whose count got far ahead in one cycle (a long DMA take, a slow card's /WAIT) could need more of the
        /// other's instructions than that, and the step then returns without CPU `cpu` having moved.
        RunResult step_cpu(unsigned cpu);

        /// The keyswitch from OFF to RUN: a new machine from the same files
        /// (RAM forgets), the panel's switches as they were, a cold start. The system
        /// flash keeps what it held, whoever wrote it (the row, or a program's flash
        /// update), until the Session goes; nothing goes back to a file, and the row's
        /// files are not read again: on the OO-1, ROM A's blocks 0-5 (the IIe images and
        /// sets), the rest of ROM A the files' again; on the OO-2, the CPU card's whole
        /// 2 MB flash, its pages 4-5 (the IIe images and sets) included, so its BIOS's
        /// image too stays as a flash update left it (Machine::system_flash()).
        /// The device protocol's cards keep their firmware slots too (their own flash: which image
        /// is marked to boot, and each one's state), card by card in the file's order.
        /// @return false, with `error`, if the files no longer build; the old machine stays
        bool power_cycle(std::string &error);
        /// Write the owner's Apple IIe ROM into the system flash's image 0 and set 0 (ROM A's
        /// on the OO-1, in pages 4 and 5 on the OO-2) (Config::apple_rom and apple_chars; both
        /// empty: take it out, erasing both), as with the power off: a power cycle. Images 1-3 and sets 1-3 keep what they held. Image 0 and set 0 are
        /// erased and written only when the ROM's or the characters' bytes differ from the ones
        /// the row last wrote (whatever the files are called): a change to the PROMs alone, or
        /// the same bytes again, keeps what they hold, a program's flash update's included.
        /// (The name is older than ROM A's images: it was the cartridge, ROM B, until B5.)
        /// @return false, with `error`, if it does not fit; the old machine, its flash and the
        /// cartridge stay
        bool set_cartridge(const std::vector<std::string> &apple_rom, const std::string &apple_chars,
                           std::string &error);
        /// The same, with the Disk II card's PROMs: they come with the IIe ROM, and go with it.
        bool set_cartridge(const std::vector<std::string> &apple_rom, const std::string &apple_chars,
                           const std::string &disk2_boot, const std::string &disk2_sequencer, std::string &error);

        // The Disk II's drives (nothing without a disk2 line). A disk stays in
        // its drive through power cycles and cartridge changes, as a real one does.
        /// A disk image's bytes into drive 0 or 1 (DiskImage::load()). @return false with `error`
        bool insert_disk(unsigned drive, const std::vector<uint8_t> &bytes, const std::string &name, std::string &error);
        void eject_disk(unsigned drive);
        /// The disk in a drive, or nullptr.
        DiskImage *disk(unsigned drive) const { return disks_[drive % Disk2Card::DRIVES].get(); }
        Disk2Card *disk2() const { return cards_.disk2; }

        // The mass storage card's slot (nothing without an sd line). The card stays in
        // through power cycles, as a real one does.
        /// A card image's bytes (whole 512-byte sectors) into the slot, held in memory.
        /// @return false with `error`: no card slot, not a sector
        bool insert_sd(std::vector<uint8_t> bytes, const std::string &name, std::string &error);
        /// Any media into the slot (a host file, say). @return false with `error`: no slot
        bool insert_sd(std::shared_ptr<SdMedia> media, std::string &error);
        void eject_sd();
        /// What is in the slot, or nullptr; the memory image insert_sd() made, or nullptr.
        SdMedia *sd_media() const { return sd_.get(); }
        MemoryMedia *sd_image() const { return dynamic_cast<MemoryMedia *>(sd_.get()); }
        SdCard *sd() const { return cards_.sd; }
        /// The DMA controller, or nullptr: its channels by DmaController::peek_channel().
        DmaController *dma() const { return cards_.dma; }
        /// The OO-1's sound card, the device (sound_card3.h), or nullptr.
        SoundCard3 *sound_device() const { return cards_.sound; }
        /// The sound card's inside (sound_engine.h), the OO-1's or the OO-2's (dp_sound.h), or nullptr: its
        /// firmware, its chips and its sound for the host.
        SoundEngine *sound_engine() const { return cards_.engine; }
        /// The sound card's chips (its 6510 and SIDs, as a debugger sees them); null with no card.
        const SoundCard *sound_chips() const;
        /// A tune plays: the card's tune is starting, playing or stalled.
        bool tune_playing() const;
        /// The machine's sound at `rate` samples a second (0: none, the default), kept across
        /// power cycles: the sound card's two SIDs, left and right, and the USB card's speaker
        /// (the Apple's $C030) in both. Time is the CPU's: halted or stopped, it is silent too.
        void set_audio_rate(uint32_t rate);
        uint32_t audio_rate() const { return audio_rate_; }
        /// Up to `max_frames` stereo frames (left, right) made since the last call, the sources
        /// mixed. @return frames
        size_t take_audio(float *out, size_t max_frames);
        /// A `.sid` file's song on the sound card (0: its start song), started as a host
        /// program would start it (sid_file.h), though no program runs: the session writes
        /// the card's registers itself. @return false, with `error`: not a .sid, no card...
        bool play_sid(const std::vector<uint8_t> &bytes, unsigned song, std::string &error);
        /// Another song of the tune last played. @return false, with `error`
        bool play_song(unsigned song, std::string &error);
        /// Stop the tune: the card's 6510 stopped, the SIDs silent. The tune is forgotten
        /// (a power cycle forgets it too; START's /RESET stops the card without forgetting).
        void stop_sid();
        /// The tune last played (nullptr: none), its song, and what the card can't give it.
        const SidFile *sid() const { return sid_.get(); }
        unsigned sid_song() const { return sid_song_; }
        const std::vector<std::string> &sid_warnings() const { return sid_warnings_; }
        const std::vector<std::string> &cartridge() const { return config_.apple_rom; } ///< image 0's

        // The panel: the card's inputs (nothing without a card)
        bool has_card() const { return card_ != nullptr; }
        void set_switches(uint32_t swr);
        void set_panel(bool halt, bool bus_cycle);
        void set_lock(bool locked);
        /// KEYS bits: ConsoleCard::LOAD_ADRS, EXAM, DEP, CONT.
        void press(uint8_t keys);
        /// START: the hard reset (without a card, a plain reset).
        void start();
        // The card's SPI header
        uint8_t card_read(uint8_t offset) const;
        void card_write(uint8_t offset, uint8_t data);
        /// The Console card's revision 2: an EXAM at the 24-bit physical `addr` (/TOPRAM by `topram`), as the remote
        /// panel makes one: PADDR and CTRL's TOPRAM set, EXAM pressed. Halted, it is made at once and takes no time;
        /// running, the machine runs on until the arbiter grants it (the next cycle boundary). @return the byte, or
        /// nothing: no revision 2 card, or the CPU stopped (STP) before the grant
        std::optional<uint8_t> exam(uint32_t addr, bool topram = false);
        /// The same for a DEP of `data`, which the switches' low byte carries (the switches keep it, as the panel
        /// does). @return whether it was made
        bool deposit(uint32_t addr, uint8_t data, bool topram = false);

        // The serial terminal
        /// Queue keys for the machine; each is offered until taken.
        void send(const std::string &bytes);
        /// Queue a break on the terminal's serial line (a terminal's Send Break), after the keys queued before it:
        /// the serial card's UART receives it as a 0 byte with its break bit (OODOS 2.14's Break on COM1).
        void send_break();
        /// Everything the machine printed since the last call.
        std::string take_output();

        // Inspection
        /// The machine's CPU: "nmos6502", "w65c02s" or "w65c816s" (its file's `cpu` line).
        const std::string &cpu() const { return machine_->cpu(); }
        /// A 6502's registers; on a 65816 machine, a set at its defaults (regs816()).
        const Registers &regs() const { return cpu_ ? cpu_->regs() : NO_REGS; }
        /// A 65816's registers (C, X, Y, S, D, DBR, PBR, PC, P and E); on a 6502 machine, a set at its defaults.
        const Registers816 &regs816() const { return cpu816_ ? cpu816_->regs() : NO_REGS816; }
        uint64_t cycles() const { return cpu_ ? cpu_->cycles() : cpu816_->cycles(); }
        bool halted() const { return card_ && card_->halted(); }
        bool stopped() const
        {
            return cpu_ ? cpu_->state() == Cpu6502::State::Stopped : cpu816_->state() == Cpu65816::State::Stopped;
        }
        /// WAI: the CPU waits for an interrupt. Read-only, for a test that waits on it (ooe-6502 issue 85).
        bool waiting() const
        {
            return cpu_ ? cpu_->state() == Cpu6502::State::Waiting : cpu816_->state() == Cpu65816::State::Waiting;
        }
        /// The dual-816 card's CPU 1 is fitted (Config::cpu1 and the machine file's line): the Session runs a CpuPair.
        bool cpu1_fitted() const { return pair_ != nullptr; }

        // (0.13.0, ooe-6502 issue 127) The emulator's own fetch breakpoints, a Debugger816's: see the file's comment.
        /// Arm one at `addr` (PBR and PC, A0-A23). @return false on a 6502 machine or one with no Console card
        bool add_breakpoint(uint32_t addr);
        /// @return whether it was armed
        bool remove_breakpoint(uint32_t addr);
        void clear_breakpoints();
        /// Halted at one of them (the card still holding the CPUs since): the CPU that fetched there, and its PBR:PC.
        bool breakpoint_hit(unsigned &cpu, uint32_t &addr) const;
#ifdef EMU_FAULT_HOOKS
        /// (The testhooks variant alone; ooe-6502 issue 123.) The pair's exact mode, E6's replay (CpuPair::set_exact()),
        /// for the tests that compare the resumable cores with it. Kept through builds and power cycles.
        void set_pair_exact(bool on)
        {
            pair_exact_ = on;
            if (pair_)
                pair_->set_exact(on);
        }
#endif
        /// (0.10.0) The machine file has CPU 1's line (Machine::cpu1_line()), fitted or not: the switch can fit it.
        bool cpu1_socket() const { return machine_->cpu1_line() != 0; }
        /// (0.10.0) The CPU 1 switch for the next power on (power_cycle(), or set_cartridge()'s rebuild): the running
        /// machine keeps what it was built with. Config::cpu1's.
        void set_cpu1(bool on) { config_.cpu1 = on; }
        bool cpu1_switch() const { return config_.cpu1; }
        /// (0.14.0) The multiplier and divider switch for the next power on, as set_cpu1(). Config::muldiv's.
        void set_muldiv(bool on) { config_.muldiv = on; }
        bool muldiv_switch() const { return config_.muldiv; }
        /// (0.10.0) The CPU whose fetches the Console card's compare sees: MONSEL's (revision 6), else CPU 0.
        unsigned watched_cpu() const;
        /// CPU 1 is out of reset (RUN1 set and its reset made); false with none fitted.
        bool cpu1_started() const { return pair_ && pair_->started(); }
        /// (issue 115) CPU `cpu` is between instructions: with CPU 1 fitted the cores interleave cycle by cycle, and one
        /// part-way through an instruction shows its start's registers and count until it is whole. True with one CPU.
        bool at_boundary(unsigned cpu) const { return !pair_ || pair_->at_boundary(cpu); }
        /// CPU `cpu`'s registers, count, WAI and STP: 0 the calls above; 1 CPU 1's, at their defaults (0, false) with
        /// none fitted.
        const Registers816 &regs816(unsigned cpu) const
        {
            return cpu == 1 ? (pair_ ? pair_->core(1).regs() : NO_REGS816) : regs816();
        }
        uint64_t cycles(unsigned cpu) const { return cpu == 1 ? (pair_ ? pair_->core(1).cycles() : 0) : cycles(); }
        bool waiting(unsigned cpu) const
        {
            return cpu == 1 ? pair_ && pair_->core(1).state() == Cpu65816::State::Waiting : waiting();
        }
        bool stopped(unsigned cpu) const
        {
            return cpu == 1 ? pair_ && pair_->core(1).state() == Cpu65816::State::Stopped : stopped();
        }
        /// A 24-bit address as the CPU would read it now (Decoder::peek_long(): the north bridge's map, the OO-2's
        /// boot shadow included), no bus cycle taken.
        uint8_t peek_long(uint32_t addr) const { return machine_->bus().peek_long(addr); }
        /// The /IRQ line: some device with a wired interrupt is asserting it
        /// (the panel's IRQ lamp). Brings timed devices up to now, which
        /// changes nothing they would not do anyway.
        /// (issue 126) Fresh: a host's change to a device since the run (a key, a test's poke) is seen at once.
        bool irq()
        {
            machine_->bus().host_changed();
            return machine_->bus().irq();
        }
        uint8_t peek(uint16_t addr) const { return machine_->bus().peek(addr); }
        /// Memory at a physical address (A0-A23) as the CPU card reaches it (Decoder::peek_physical()).
        uint8_t peek_physical(uint32_t physical) const { return machine_->bus().peek_physical(physical); }
        /// A byte into RAM at a physical address, no cycle taken (a test's setup).
        void write_physical(uint32_t physical, uint8_t data) { machine_->bus().write_physical(physical, data); }
        /// The same two with /TOPRAM as given: true reaches the OO-2's RAM under the top megabyte (a `topram`
        /// line's), which the CPU never sees (Decoder::peek_physical(physical, topram)).
        uint8_t peek_physical(uint32_t physical, bool topram) const
        {
            return machine_->bus().peek_physical(physical, topram);
        }
        void write_physical(uint32_t physical, uint8_t data, bool topram)
        {
            machine_->bus().write_physical(physical, data, topram);
        }
        /// A device of the machine by its name= ("rom_a", "rom_b": the flash), or nullptr: a test's, for what
        /// the Session doesn't wrap (the flash's fault hooks).
        Device *device(const std::string &name) const { return machine_->find(name); }
        /// The machine itself, its bus and its devices: a test's, for what the Session doesn't wrap (the test API's
        /// faults, which map their overlays on its bus). A power cycle builds a new one.
        Machine &machine() { return *machine_; }
        const Machine &machine() const { return *machine_; }
        /// The device protocol's card in module `module` (0-$F), as the I/O decode maps it, or nullptr.
        DpCard *dp_card(uint8_t module) const
        {
            for (const Mapping &m : machine_->bus().mappings())
                if (m.module == module)
                    if (auto *card = dynamic_cast<DpCard *>(m.device))
                        return card;
            return nullptr;
        }
        /// What A0-A23 carry for a CPU address now (the windows as they are; the CPU card's view).
        uint32_t physical(uint16_t addr) const { return machine_->bus().physical(addr); }
        /// "C800", "$C800" or a label (a label wins over hex; `$` forces hex).
        bool resolve(const std::string &text, uint16_t &addr) const;
        /// A 24-bit address: "FF1234", "$FF1234", "FF:1234" or a label of any address (resolve_long(), symbols.h).
        bool resolve_long(const std::string &text, uint32_t &addr) const { return ooe::emu::resolve_long(symbols_, text, addr); }
        /// What A0-A23 and PS0-PS3 carry for a 65816's read of `addr` now (Decoder::physical_long(), module_at_long()).
        uint32_t physical_long(uint32_t addr) const { return machine_->bus().physical_long(addr); }
        uint8_t module_at_long(uint32_t addr) const { return machine_->bus().module_at_long(addr); }
        const Symbols &symbols() const { return symbols_; }
        const std::string &machine_name() const { return config_.machine; }

        // The DS3231 on the CPU card (the backplane's bridge's, or the OO-2's; nothing without one). Its battery
        // keeps it through power cycles, as a real one does.
        /// Set its time (the host's clock, say), `ms` into the second, and the bridge's SEC-YEAR with it.
        void set_rtc_time(const Ds3231::Time &t, unsigned ms = 0);
        /// Keep it with the host's clock, `host_ms` since 1970 on the same wall clock: call it
        /// as the machine runs. The clock counts emulated time, so a slow host (or a pause, or
        /// the power off) leaves it behind; once RTC_SYNC_MS out it steps by whole seconds to
        /// within half of one, its phase kept. A time someone set (the CPU, set_rtc_time()) is kept as
        /// its difference from the host's clock, so the clock keeps that time instead.
        void sync_rtc(int64_t host_ms);
        static constexpr int64_t RTC_SYNC_MS = 2000;
        /// The north bridge, which owns the clock, or nullptr.
        const BackplaneBridge *bridge() const { return cards_.bridge; }

        /// The video card, if the machine has one: frame() is the screen.
        const VideoCard *video() const { return cards_.video; }
        /// The same, to write its card memory (a debugger's `vram`).
        VideoCard *video() { return cards_.video; }
        /// The OO-2's video card, on the device protocol (`dpvideo`), if the machine has one.
        DpVideo *dp_video() const { return cards_.dp_video; }
        /// The screen, whichever video card the machine has (the OO-1's first): a video card is fitted.
        bool has_video() const { return cards_.video || cards_.dp_video; }
        /// Its last finished frame, video_width() x video_height() pixels of R, G, B, A bytes, row by row (the
        /// card's own buffer: good until the next run()); nullptr with no video card.
        const uint32_t *video_frame() const
        {
            return cards_.video ? cards_.video->frame() : cards_.dp_video ? cards_.dp_video->frame() : nullptr;
        }
        /// That frame's size: 640 x 480, but for the OO-2's card in another screen mode (800 x 600); 0 x 0 with no
        /// video card. It changes only at a vertical blank, with the frame.
        unsigned video_width() const
        {
            return cards_.video ? VideoCard::WIDTH : cards_.dp_video ? cards_.dp_video->frame_width() : 0;
        }
        unsigned video_height() const
        {
            return cards_.video ? VideoCard::HEIGHT : cards_.dp_video ? cards_.dp_video->frame_height() : 0;
        }
        /// Frames its card has finished since power-on: a new one is ready when this moves.
        uint64_t video_frames() const
        {
            return cards_.video ? cards_.video->frames() : cards_.dp_video ? cards_.dp_video->frames() : 0;
        }
        /// The USB card, if the machine has one: the keyboard, mouse and game port.
        UsbCard *usb() const { return cards_.usb; }
        /// The serial card's joystick ports, if the machine has them (`joyports`).
        JoystickPorts *joysticks() const { return cards_.joysticks; }
        /// What joystick `n` (0 or 1) has pressed (JoystickPorts::UP and the rest): the
        /// host's stick, held through power cycles as it is on the desk. Nothing without the ports.
        void set_joystick(unsigned n, uint8_t pressed);
        /// The USB card has gamepads (its revision 2).
        bool has_pads() const { return cards_.usb && cards_.usb->revision() >= 2; } // revision 2's pads, and 3's
        /// What gamepad `n` (0-3) has pressed (UsbCard::PAD_UP and the rest): the host's pad, plugged in by that
        /// number if it isn't, and held through power cycles as the joysticks are. Nothing without the pads.
        void set_pad(unsigned n, uint16_t pressed);
        /// Gamepad `n` unplugged.
        void unplug_pad(unsigned n);
        /// Pad `n`'s state as the card has it (0: none, or not plugged in).
        uint16_t pad(unsigned n) const { return cards_.usb ? cards_.usb->pad(n) : uint16_t{0}; }
        /// The speed the caller runs the CPU at, Hz (0: the machine's own): the CPU's
        /// clock domain on the bus (Decoder::set_cpu_rate()); every card keeps real
        /// time on the master tick whatever it is. Kept across power cycles.
        void set_cpu_rate(uint32_t hz);
        /// The clock the machine's mode fixes (Apple II mode's 1,020,484 Hz), or 0: the
        /// caller paces by it instead of its own choice. The cards follow it already.
        uint32_t fixed_hz() const { return machine_->bus().clock_hz(); }
        /// The rate the CPU's cycles keep time at, as the cards are told it: the mode's fixed clock, else the
        /// caller's (set_cpu_rate()), else the machine's own (Machine::cpu_hz()). Read-only, for the tests' time helpers.
        uint32_t cpu_hz() const { return cpu_hz_ && !fixed_hz() ? cpu_hz_ : machine_->cpu_hz(); }
        /// The machine's own CPU rate, whole Hz (Machine::own_cpu_hz(): its file's `clock cpu`), whatever the caller
        /// set: native mode's clock, as the page offers it.
        uint32_t own_cpu_hz() const { return machine_->own_cpu_hz(); }
        /// The speeds to offer, in order (Machine::speeds(): the file's `speeds` line, else 1.02 MHz, Native, Max),
        /// Machine::SPEED_NATIVE and SPEED_MAX standing for the two words.
        std::vector<uint32_t> speeds() const { return machine_->speeds(); }
        /// In Apple II mode (the north bridge's MODE): the OO-1's, or the OO-2's Apple IIe mode.
        bool apple_mode() const
        {
            if (const Oo2Bridge *o = cards_.oo2)
                return o->apple();
            const BackplaneBridge *b = cards_.bridge;
            return b && b->apple();
        }
        /// Apple II mode's soft switches (as they stand, in either mode), or nullptr without a bridge that has them
        /// (the backplane's, or the OO-2's).
        const AppleSwitches *apple_switches() const
        {
            if (const Oo2Bridge *o = cards_.oo2)
                return &o->apple_switches();
            const BackplaneBridge *b = cards_.bridge;
            return b ? &b->apple_switches() : nullptr;
        }
        /// A card's register in I/O space, with no bus cycle, whatever the map (Decoder::peek_io()).
        uint8_t peek_io(uint16_t offset) const { return machine_->bus().peek_io(offset); }

        /// Lamp duty since the last call (zeros without a card).
        ConsoleCard::Lights lights();
        void set_lights(bool on);

        /// A caller's observer (nullptr: none), on this machine from now and on every one built after it, before
        /// its reset: told of each CPU cycle after the trace and the Console card, and of the bus masters' and the
        /// external grant's. A MachineObserver is attached to each machine (and detached from the one it leaves).
        /// Not owned: it must outlive the Session, or be taken off first.
        void set_observer(CycleObserver *observer);
        CycleObserver *observer() const { return config_.observer; }

        /// Record the latest `depth` bus cycles (off: none, and no cost). Between runs, as set_observer(): it wires
        /// the trace ring onto the CPUs' observers or off them, and leaves a caller's observer attached (R140-3).
        void set_trace(bool on, size_t depth = 4096);
        /// Copy up to `max` of the newest rows, oldest first. @return rows copied
        size_t trace(TraceRow *out, size_t max) const;

    private:
        class Recorder;
        /// The IIe ROM row's bytes (its ROM's parts, one after another; its characters).
        using RowBytes = std::pair<std::string, std::string>;
        /// The row's files' bytes. @return nullopt if one can't be read (build() then says why)
        static std::optional<RowBytes> row_bytes(const std::vector<std::string> &apple_rom,
                                                 const std::string &apple_chars);

        Session() = default;
        static constexpr Registers NO_REGS{};
        static constexpr Registers816 NO_REGS816{};
        /// The run loop, over either core.
        template <typename Cpu>
        RunResult run_core(Cpu &cpu, uint64_t budget);
        /// The run loop with CPU 1 fitted: run_core()'s, around CpuPair::step(); `one`: a single step.
        RunResult run_pair(CpuPair &pair, uint64_t budget, bool one = false);
        /// CONT if the card is halted, then run_one(): step_cpu()'s one try.
        RunResult step_one();
        /// step_cpu()'s bound on its tries, in instructions (turns), not cycles: the core asked for runs within an
        /// instruction of the other's, so it is reached long before; this only ends a step the rule could never give.
        static constexpr unsigned STEP_CPU_LIMIT = 64;
        /// Build everything from config_, with the system flash's kept bytes as the running machine has them;
        /// `new_cartridge`: but image 0 and set 0 from config_'s files (none: erased), as a first
        /// build does too; either records their bytes in row_.
        /// @return false with `error`, the running machine untouched
        bool build(std::string &error, bool new_cartridge = false);
        /// The running machine's system flash's kept bytes (Machine::system_flash(): the OO-1's ROM A's blocks 0-5,
        /// the OO-2's whole flash) into `out`. @return its layout; `rom` nullptr (`out` empty) without one
        SystemFlash keep_flash(std::vector<uint8_t> &out) const;
        void reset();
        /// The caller's speed on the bus again (a machine built, a reset): the mode's fixed clock the bus takes itself.
        void clock_cpu();
        /// Move console bytes both ways.
        void service();
        /// The CPU's, the bus masters' and the grant's observers, the caller's (config_.observer) with them, for the
        /// machine just built; a MachineObserver attached to it.
        void wire_observers();
        /// (issue 130) wire_observers()'s tees and the bus's DMA and grant observers, without attaching the caller's.
        void wire_cycles();
        /// A MachineObserver taken off the machine (its going, or another observer's coming).
        void unwire_observer();

        Config config_;
        std::optional<RowBytes> row_; ///< the IIe ROM's and characters' bytes image 0 and set 0 last had from the row
        Symbols symbols_;
        std::unique_ptr<Machine> machine_;
        std::unique_ptr<Console> console_;
        std::unique_ptr<Cpu6502> cpu_;      ///< the CPU of a 6502 machine, else nullptr
        std::unique_ptr<Cpu65816> cpu816_;  ///< the CPU of a 65816 machine, else nullptr
        /// The dual-816 card's two cores (cpu816_ and CPU 1) when CPU 1 is fitted, else nullptr. After cpu816_ and
        /// machine_, so it goes first.
        std::unique_ptr<CpuPair> pair_;
        /// (0.13.0) The breakpoints' Debugger816s, one a CPU (its `cpu` selected), over cpu816_ and pair_: after them,
        /// so they go first. None on a 6502 machine; CPU 1's only with CPU 1 fitted. Built again with each machine,
        /// from bp_addrs_.
        std::array<std::unique_ptr<Debugger816>, 2> debuggers_;
        std::vector<uint32_t> bp_addrs_; ///< armed, as add_breakpoint() was given them
        bool bp_hit_{false};             ///< a debugger halted the card, and it hasn't run on since
        unsigned bp_hit_cpu_{0};
        uint32_t bp_hit_pc_{0};
        /// Before an instruction of CPU `cpu`'s at `pc`: true if a breakpoint is armed there and the card now halts.
        bool debugger_break(unsigned cpu, uint32_t pc);
        /// debuggers_ built for the machine just made.
        void make_debugger();
        bool pair_exact_{false}; ///< set_pair_exact()'s (testhooks)
        unsigned last_turn_{0}; ///< the core run_pair() last stepped
        // Where the Console card last let the watched CPU start an instruction (R122-4): its CPU (CpuPair::CPUS for
        // none), count and fetch.
        unsigned let_cpu_{2};
        uint64_t let_cycles_{0};
        uint32_t let_pc_{0};
        uint64_t turns_{0};     ///< run_pair()'s steps, for step_cpu() to see one was made
        ConsoleCard *card_{nullptr};
        /// A step (CONT while halted) was let through to a CPU in WAI: the run goes on, not asking the card, until
        /// an interrupt ends the WAI; then the card, still halted, stops it on the next instruction.
        bool step_wait_{false};
        /// The machine's cards the Session wraps, found by type (Machine::find<T>()) once per build: the run loop
        /// and the page's calls don't search. Each nullptr if the machine has none.
        struct Cards
        {
            BackplaneBridge *bridge{nullptr};
            VideoCard *video{nullptr};
            UsbCard *usb{nullptr};
            Disk2Card *disk2{nullptr};
            SoundCard3 *sound{nullptr};
            SdCard *sd{nullptr};
            DmaController *dma{nullptr};
            JoystickPorts *joysticks{nullptr};
            DpVideo *dp_video{nullptr};
            SoundEngine *engine{nullptr}; ///< the OO-1's sound card's inside, or the OO-2's
            Oo2Bridge *oo2{nullptr};      ///< the OO-2's north bridge (its Apple IIe mode)
        } cards_;
        std::unique_ptr<Recorder> recorder_;
        CycleTee observers_;
        CycleTee dma_observers_;   ///< the Console card's and the caller's, while there is a caller's
        CycleTee grant_observers_; ///< the trace's and the caller's, while there is a caller's

        // The panel's physical state, kept across power cycles
        uint32_t switches_{0};
        std::array<uint8_t, JoystickPorts::STICKS> sticks_{};
        std::array<uint16_t, UsbCard::PADS_MAX> pads_{};
        uint8_t pads_in_{0}; ///< the host's pads plugged in, by number
        uint32_t cpu_hz_{0};
        uint32_t audio_rate_{0};
        std::vector<float> sid_audio_, speaker_audio_; ///< made, not yet mixed: the sources end a frame or so apart
        bool halt_switch_{false}, bus_cycle_switch_{false}, lock_{false}, lights_on_{false};

        std::string input_;   ///< keys not yet taken
        size_t input_next_{0};
        std::vector<size_t> breaks_; ///< breaks not yet taken: each goes before input_'s key at its index
        std::string output_;
        uint64_t next_service_{0};
        std::array<std::shared_ptr<DiskImage>, Disk2Card::DRIVES> disks_{};
        std::shared_ptr<SdMedia> sd_;
        std::shared_ptr<Ds3231> rtc_; ///< the DS3231, once a machine has made one
        /// The model that owns the DS3231: the backplane's bridge, or the one inside the OO-2's (Oo2Bridge::clock()).
        BackplaneBridge *rtc_bridge_{nullptr};
        const Ds3231 *rtc_synced_{nullptr}; ///< sync_rtc()'s chip, its sets() then and its time less the host's
        uint32_t rtc_sets_{0};
        int64_t rtc_offset_ms_{0};
        std::unique_ptr<SidFile> sid_;
        std::vector<uint8_t> sid_bytes_; ///< the file itself, for revision 3's card (its tune player takes the file)
        unsigned sid_song_{0};
        std::vector<std::string> sid_warnings_;
    };
} // namespace ooe::emu
