#pragma once

/**
 * @file machine.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief A machine built from a plain-text description.
 * @version 0.21.0
 * @date 2026-12-31
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * One line per chip, so a memory map can be read, diffed and commented
 * like the schematic it mirrors (see machines/apple1.machine):
 *
 *   cpu      nmos6502                (or w65c02s, or w65c816s; nmos6502 if omitted)
 *   ram      0000-7FFF
 *   rom      8000-FFFF               ibasic.rom
 *   pia6821  D010-D013  name=terminal
 *
 * `<type> <first>-<last> [space=S] [name=ID] [module=0-F] [wait=N] [drq] [irq] [image]`;
 * a rom's or a flash's image `-` is erased flash, all $FF (an empty cartridge).
 * Addresses are hex, optionally with a `$`, within the space: memory (the
 * default, A0-A23, the 24-bit bus), flash (00000-FFFFF, ROM A then ROM B:
 * the same as memory F00000-FFFFFF) or io (the I/O hole, 000-7FF,
 * whose mappings take the module ID of their 128-byte block unless
 * `module=` says otherwise, and may not cross into the next: a card
 * answers one module ID and decodes A0-A6). `#` starts a comment. `module=` tags the
 * mapping with a backplane module ID (a memory line behind the backplane's
 * bridge has no use for one: memory is chosen by address, and its cycles
 * carry the master's ID); `wait=` (0-15) pulls /WAIT for that many extra
 * cycles on every access, as a slow card does, the CPU's (the north bridge
 * makes it RDY) and a DMA grant's alike; `drq` wires the device's DMA
 * request to the backplane's shared /DREQ (Dreq::Wired): the DMA controller
 * polls it and grants it by its module ID, which a channel's CARD register
 * names (dma_controller.h), so the channel isn't the machine file's to say;
 * `irq` wires the device's
 * IRQ output to the CPU. Chips: ram, rom (needs an image; CPU writes do
 * nothing), flash (the same, but two chips, even and odd bytes, that take
 * their command sequences: flash.h; an even size), pia6821, via6522,
 * acia6551, dma (the DMA controller, dma_controller.h; at most one, and it
 * takes the bus from the CPU), console (the Console card, console_card.h;
 * at most one; the run loop wires it to the CPU, find<ConsoleCard>()), video
 * (the video card, video_card.h: at most one; revision 2, ID $92, the only
 * one, drawing from its own card memory), aperture
 * (the card's 64 KB window on card memory, video_card.h's VideoAperture,
 * at E00000-E0FFFF on the backplane: the card answers it, as if
 * mapped last, and the CPU card sends bank 8, 080000-08FFFF, to it while
 * the north bridge's MAP has AP8 set (backplane_bridge.h). With no video
 * line it is inert: the
 * bridge sends bank 8 to the empty E00000 while AP8 is set), usb (the USB card, usb_card.h;
 * at most one; the run loop takes its /NMI), disk2 (the Disk II controller,
 * disk2_card.h; at most one, slot 6 in Apple II mode), sound (the sound
 * card, the device, sound_card3.h: at most one; `memsize=2`, `4` or `8`, its store in MB, 8 the default), sd (the mass storage card, sd_card.h; at most
 * one), serial (the serial card, serial_card.h: at most one; a TL16C552A, COM1,
 * COM2 and the LPT, its CPLD's registers and ID $61; its line holds one
 * /WAIT cycle unless `wait=` says otherwise, and a via6522 mapped on the
 * same module is the card's VIA, shown in its INTSTAT; `com1=nocable` or
 * `com2=nocable`, that port with no cable, its modem lines deasserted;
 * `lpt=nocable` or `lpt=paperout`, what the LPT's status reads with a cable
 * and nothing at its end, or a printer out of paper; `lpt=selectin`, a
 * printer that honours SELECT IN). A mapping larger than the chip mirrors it (a 6522 at 6000-7FFF
 * repeats every 16 bytes, as on Eater's board; a 4-byte 6551 in an I/O
 * block, every 4). Mappings may overlap, and the later line answers: so a
 * chip can sit in another's block, as the backplane's VIA does at io
 * 340-34F, inside its serial card's 300-37F.
 *
 * Without a `northbridge` line every CPU address is memory with A16-A23
 * low. `northbridge backplane [bootsel] [rng_chip=locked|unlocked|none]` fits
 * the backplane's north bridge, revision 4, ID $D4 (backplane_bridge.h): the
 * windows with WIN0H-WIN3H, VEC and VECH, MAP, ROM space, the I/O hole, the
 * common hole, the DS3231 real-time clock, the timebase and the random source
 * (`rng_chip=`, default locked: the ATECC608B fitted). Its registers are at
 * io 680-6FF (module D, its IRQ wired: the timebase's tick), and it is named
 * `northbridge`. The clock starts at the host's local time unless the
 * options give one.
 *
 * Peripherals hang off a named 6522's pins instead of the bus, so they
 * take no range:
 *
 *   hd44780  name=lcd  via=via  data=PB0-3  rs=PB4  rw=PB5  e=PB6  [size=16x2]
 *   ps2kbd   name=keyboard  via=via  data=PA0-7        (strobes CA1)
 *   joyports name=joysticks  via=via                    (PA0-4 and PB0-4; joystick_ports.h)
 *
 * `data=` is 4 or 8 consecutive pins of one port (8 for ps2kbd); joyports
 * takes the whole of both ports, at most one per machine. Errors
 * name the file and line.
 *
 * The machine's clocks (phase B, B-2b), counted in the emulator's master tick (timebase.h):
 *
 *   clock  master  hz=6300000000/22         stated, and checked: the emulator's, or the file is refused
 *   clock  cpu     ticks=35                 locked: every cycle 35 master ticks (8,181,818 Hz)
 *   clock  apple   ticks=280  long=320/65   patterned: every 65th cycle 320 ticks
 *   clock  cpu     hz=1000000               rational: a crystal of its own (Eater's 1 MHz), N or N/D Hz
 *
 * `clock <domain> ticks=N [long=L/P] | hz=N[/D]`. The domains are master, cpu (the CPU's PHI2), osc (the
 * OO-1's 14.31818 MHz crystal, the north bridge's timebase), apple (Apple II mode's CPU) and disk2 (the Disk
 * II's sequencer), each at most once. A file with clock lines needs `cpu`, and `master` if any line counts in
 * ticks; the backplane's north bridge needs `osc` and `apple`, a disk2 card `disk2`, the error naming the
 * device's line. A file with none has no domains (cpu_hz() as before them), except that a `northbridge
 * backplane` file with none gets the OO-1's five (OO1_CLOCKS, in machine.cpp): deprecated, kept for the
 * machines the tests write inline, which the OO-1 1.0 kit's file (with its clock lines) doesn't need.
 * The devices take their clocks from the domains (B-3): the CPU's on the bus's timeline (`cpu`, and `apple`
 * while the bridge's mode fixes it), the bridge's `osc`, the Disk II's `disk2`; a card's own crystal (the dot
 * clock, the UART's, the SIDs', the codec's) stays with its model, as its registers do.
 *
 * The speeds a front end offers for the machine (the owner, 2026-12-07: per machine, in its file):
 *
 *   speeds  1020484 native max               the Mac app's menu and the page's toolbar, in this order
 *
 * `speeds <entry>...`, at most once: each entry `native` (the `clock cpu` domain's own rate, own_cpu_hz()), `max`
 * (unthrottled: the caller's ooe_set_clock(0)), or a fixed rate in whole Hz, 1-4294967294. `native` is required
 * (it is where a front end starts, and falls back to); no entry twice. A file without the line offers
 * DEFAULT_SPEEDS: 1.02 MHz (the Apple II's, 1,020,484 Hz), Native and Max, so the released kits, which have no
 * such line, need no change. speeds() gives the list, SPEED_NATIVE and SPEED_MAX standing for the two words.
 *
 * The CPU's keyword is one of CPU_TYPES, a list rather than a registration: the cores have no common interface
 * for a registry's factory to build (cpu65816.h). `w65c816s` is the OO-2's W65C816S (Cpu65816): a machine file
 * may name it, and its caller builds the core, as the Session and apps/emu do (the OO-2's M1).
 *
 * The dual-816 card's CPU 1 (ooe-6502 issue 113; oo-2's hw/design.md, "The dual-816 card in the emulator") is a second
 * `cpu` line, `cpu w65c816s name=cpu1`, after the first, which must name w65c816s too, and only behind `northbridge oo2
 * rev=6` (or 7). It is read and checked always, and fitted only with the switch on (MachineOptions::cpu1, as the OO-AP's
 * line): cpu1() says so, and the caller builds the core and its CpuPair (cpu_pair.h). Off, the socket is empty: the
 * machine is the same, and SEEN stays 0. (0.19.0) The line may end `lock=address` or `lock=card`. (0.20.0, ooe-6502
 * issue 125) The lock by bytes, oo-2's hw/design.md's "The lock" (oo-2 pull request 61), is the card's rule and the
 * default, `lock=address` naming it: a locked instruction holds the two bytes its first locked read names, and the
 * other CPU and DMA are held off only from those (cpu1_lock_by_address(), CpuPair::set_lock_by_address()). `lock=card`
 * keeps the design's first rule, under which a CPU inside a locked instruction holds off every RAM write of the other
 * CPU's and DMA's, for comparing.
 *
 * The OO-2's words (its M1; oo-2's hw/design.md, "`oo-2.machine`"), each meaning nothing new to the OO-1 kit's
 * lines:
 *
 *   northbridge oo2 [bootsel] [rng_chip=...]   the north bridge revision 5, ID $D5 (oo2_bridge.h): the 16 MB
 *                                              map, the boot shadow, the ROM's pages; behind `cpu w65c816s`,
 *                                              and above every space=io line (rng_chip= is M2's: no effect yet)
 *   space=io under it                          the I/O region at $F80000: offsets 0000-FFFF, 4 KB a module ID,
 *                                              the module A12-A15 (the decoder takes the geometry from the
 *                                              bridge: Decoder::io_space()); a line may not cross a block
 *   space=rom                                  the CPU card's flash, 000000-1FFFFF (Space::Rom), reached only
 *                                              through the bridge's pages; only behind `northbridge oo2`. A
 *                                              `flash` line there is two halves, even and odd bytes, and an
 *                                              image shorter than the line leaves the rest erased
 *   ram ... topram                             the RAM card's part under the top megabyte, which answers a bus
 *                                              master's cycle with /TOPRAM low (Mapping::topram: DMA revision
 *                                              4's RAM bit), never the CPU's: a ram line reaching F00000-FFFFFF
 *                                              only
 *   dma ... rev=4                              the DMA controller's revision 4, ID $84 (dma_controller.h):
 *                                              ASPACE and DSPACE, /TOPRAM and the flash by DMA (M3); without
 *                                              it, revision 3, the OO-1's
 *   northbridge oo2 rev=6                      revision 6, ID $D6, the dual-816 card's (oo2_bridge.h)
 *   northbridge oo2 rev=7                      (0.21.0) revision 7, ID $D7: revision 6 with the multiplier and
 *                                              divider; with MachineOptions::muldiv off, revision 6 itself
 *   dma ... rev=5                              revision 5, ID $85, the dual-816 card's: its transfers run alongside
 *                                              the CPU (dma_controller.h); only with `northbridge oo2 rev=6` or 7
 *   sd ... rev=2                               the SD card's revision 2, ID $72 (sd_card.h): DATAW and word
 *                                              grants (M3); without it, revision 1, the OO-1's
 *
 * Machines as config (phase B, B-4): Machine knows only what every line has in common. Each chip, card and
 * peripheral above is a registered device type (device_registry.h; the emulator's own in builtin_devices.cpp):
 * its keyword, its options, the clocks it needs and how it is wired to the others, so a new machine needs only its
 * file, and a new chip one more registration. A device is found by its type, find<T>() (the first) or all<T>(), or
 * by its `name=`. A relative image path resolves beside the machine file first (load()), so a kit's machine file
 * and its images travel together: `--machine oo1/1.0/backplane.machine` needs no ROM argument.
 */

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "decoder.h"
#include "device.h"
#include "device_registry.h"
#include "ds3231.h"
#include "memory_devices.h"
#include "peripheral.h"
#include "timebase.h"

namespace ooe::emu
{
    struct MachineOptions
    {
        /// If set, replaces the image of the first `rom` or `flash` line.
        std::string rom_override;
        /// Where a line's relative image is looked for first ("": the working directory only). load() sets it to the
        /// machine file's directory when it is empty, so a kit's images resolve beside its file.
        std::string image_dir;
        /// An Apple IIe ROM for ROM A's image 0 (the flash line named `rom_a`, at its
        /// start): one 16 KB file ($C000-$FFFF), or the two 8 KB halves, CD then EF.
        /// Apple's ROMs are copyrighted: the owner supplies them.
        std::vector<std::string> apple_rom;
        /// The IIe's video character ROM (4 or 8 KB) for image 0: character set 0, ROM A's $10000.
        std::string apple_chars;
        /// Images 0-3 the same way (hw/design.md, "ROM A's layout"): image n at ROM A's n x $4000,
        /// its set n at $10000 + n x $2000. Image 0's parts follow apple_rom's; set 0 is apple_chars
        /// or apple_charsets[0], not both. A slot given is erased before it is written; one not given
        /// is left as the ROM image has it.
        std::array<std::vector<std::string>, 4> apple_roms{};
        std::array<std::string, 4> apple_charsets{};
        /// The Disk II card's PROMs (256 bytes each): the boot ROM (341-0027) and the
        /// sequencer (341-0028). Apple's too; empty: the card has none.
        std::string disk2_boot, disk2_sequencer;
        /// North bridge for the decoder; nullptr = the description's
        /// (`northbridge` line), or A16-A23 low. Not owned.
        NorthBridge *bridge{nullptr};
        /// The backplane's DS3231, kept from another machine (a power cycle): its battery
        /// held the time. nullptr: a new chip, at `rtc_time`, or at `SOURCE_DATE_EPOCH` (UTC) when
        /// that is set, or the host's local time.
        std::shared_ptr<Ds3231> rtc;
        std::optional<Ds3231::Time> rtc_time;
        /// The random number chip's bytes (north bridge revision 3, atecc608.h): the native app's and the
        /// WebUI's from the host (std::random_device); empty, the fixed stream (Atecc608::splitmix(1)), so a
        /// test sees known bytes.
        std::function<uint8_t()> rng_source;
        /// The system flash's first bytes kept from another machine (a power cycle): the flash held
        /// them through the power-off. Written into Machine::system_flash() from its start, after the
        /// line's image loads and before the IIe images above, so a slot given there still replaces its
        /// part. The Session keeps SystemFlash::kept bytes; empty: none.
        std::vector<uint8_t> kept_flash;
        /// The OO-AP switch (ooap's plan, APE6; the owner's answer 9, 2026-12-06): the OO-AP is an optional card, so
        /// a machine file's `ooap` line is fitted only when this is on. Off, the default, the line is read and checked
        /// as any other, and nothing is built: its module is empty, as if the card weren't in its slot.
        bool ooap{false};
        /// The dual-816 card's CPU 1 switch (D4; off by default, Q3: oo-2's hw/design.md, "The dual-816 card in the
        /// emulator"): a machine file's second `cpu` line is fitted only when this is on. Off, the line is read and
        /// checked, and the socket is empty, which software can't tell from a card with no CPU 1.
        bool cpu1{false};
        /// (0.21.0, ooe-6502 issue 165) The multiplier and divider switch (oo-2's hw/design.md, "Revision 7: the
        /// multiplier and divider"; on by default): `northbridge oo2 rev=7` builds revision 7. Off, the same line
        /// builds revision 6 exactly (ID $D6, the unit's block reading $FF). No other line is touched.
        bool muldiv{true};
        /// ROM A's blocks 0-5: the IIe images 0-3 and their character sets (hw/design.md, "ROM A's layout").
        static constexpr size_t FLASH_USER_BYTES = 6 * 0x4000;
    };

    /// The flash a Session keeps through a power cycle, and where the owner's IIe images go in it: on the OO-1, ROM A
    /// (the flash line named `rom_a`), its blocks 0-5 kept, image n at n x $4000 and set n at $10000 + n x $2000
    /// (hw/design.md, "ROM A's layout"); on the OO-2, the CPU card's flash (its `space=rom` line), all of it kept
    /// (oo-2's hw/design.md, "The device models": a flash update may write any page), image n in page 4 at $40000 +
    /// n x $4000 and set n in page 5 at $50000 + n x $2000.
    struct SystemFlash
    {
        Rom *rom{nullptr};       ///< nullptr: the machine has none
        size_t kept{0};          ///< the bytes from its start a power cycle keeps (at most its size)
        size_t images_at{0};     ///< image 0
        size_t sets_at{0x10000}; ///< set 0
        const char *where{"ROM A"}; ///< its name, for a message
    };

    class Machine
    {
    public:
        /**
         * @brief Parse `text` and build the machine, loading ROM images
         * @param origin name for error messages (usually the file name)
         * @return nullptr with `error` set ("origin:line: what") on failure
         */
        static std::unique_ptr<Machine> build(const std::string &text, const std::string &origin,
                                              const MachineOptions &options, std::string &error);

        /// build() from a file.
        static std::unique_ptr<Machine> load(const std::string &path, const MachineOptions &options,
                                             std::string &error);

        /// The `cpu` line's keywords: the NMOS 6502, the W65C02S (Cpu6502's models) and the W65C816S (Cpu65816).
        static constexpr std::array<const char *, 3> CPU_TYPES{"nmos6502", "w65c02s", "w65c816s"};

        Decoder &bus() { return bus_; }
        const Decoder &bus() const { return bus_; }
        const std::string &cpu() const { return cpu_; }
        /// The dual-816 card's CPU 1 is fitted: the file's second `cpu` line, with MachineOptions::cpu1 on.
        bool cpu1() const { return cpu1_; }
        /// The file's second `cpu` line (CPU 1's), fitted or not: its line number, or 0 for none.
        int cpu1_line() const { return cpu1_line_; }
        /// (0.19.0) The lock by bytes (above): true unless the line ends `lock=card` (0.20.0: the default).
        bool cpu1_lock_by_address() const { return cpu1_lock_by_address_; }

        /// The first device (or peripheral) of type T, in the file's order, or nullptr: `find<VideoCard>()`. A
        /// lookup: a hot path keeps the pointer (it lives as long as the Machine).
        template <typename T>
        T *find() const
        {
            if constexpr (std::is_base_of_v<Device, T>)
                for (const auto &d : devices_)
                    if (auto *t = dynamic_cast<T *>(d.get()))
                        return t;
            if constexpr (std::is_base_of_v<Peripheral, T>)
                for (const auto &p : peripherals_)
                    if (auto *t = dynamic_cast<T *>(p.get()))
                        return t;
            return nullptr;
        }

        /// Every device (or peripheral) of type T, in the file's order: `all<Flash>()`, ROM A then ROM B.
        template <typename T>
        std::vector<T *> all() const
        {
            std::vector<T *> out;
            if constexpr (std::is_base_of_v<Device, T>)
                for (const auto &d : devices_)
                    if (auto *t = dynamic_cast<T *>(d.get()))
                        out.push_back(t);
            if constexpr (std::is_base_of_v<Peripheral, T>)
                for (const auto &p : peripherals_)
                    if (auto *t = dynamic_cast<T *>(p.get()))
                        out.push_back(t);
            return out;
        }

        /// What each line built, in the file's order (device_registry.h).
        const std::vector<DeviceInstance> &instances() const { return instances_; }

        /// The rate the CPU's cycles keep time at: the clock the north bridge's mode fixes (Apple II mode's: the
        /// `apple` domain's, else the bridge's own), else the speed picked on the bus (Decoder::set_cpu_rate(): the
        /// CLI's --clock, the page's), else (none, or 0: flat out) the machine's own, own_cpu_hz(). Read-only; the
        /// tests' time helpers (test/host/test_time.h) convert by it.
        uint32_t cpu_hz() const
        {
            if (const uint32_t fixed = bus_.clock_hz())
            {
                const timebase::ClockDomain *apple = clock("apple");
                return apple ? static_cast<uint32_t>(apple->hz().floor()) : fixed;
            }
            return bus_.cpu_rate() ? bus_.cpu_rate() : own_cpu_hz();
        }
        /// The CPU's own rate in whole Hz, rounded down: the `cpu` domain's, whatever speed is picked; without one
        /// (a file with no clock lines), a bare bus's (Timeline::DEFAULT_TICKS a cycle).
        uint32_t own_cpu_hz() const
        {
            const timebase::ClockDomain *cpu = clock("cpu");
            return static_cast<uint32_t>(
                (cpu ? *cpu : *timebase::ClockDomain::locked(Timeline::DEFAULT_TICKS)).hz().floor());
        }

        /// A `speeds` entry that is the machine's own clock (`native`), or unthrottled (`max`); any other is Hz.
        static constexpr uint32_t SPEED_NATIVE = 0xFFFFFFFFu;
        static constexpr uint32_t SPEED_MAX = 0;
        /// The list a machine file without a `speeds` line offers: 1.02 MHz, Native, Max (the owner, 2026-12-07).
        static constexpr std::array<uint32_t, 3> DEFAULT_SPEEDS{1'020'484, SPEED_NATIVE, SPEED_MAX};
        /// The speeds a front end offers, in order: the file's `speeds` line, else DEFAULT_SPEEDS.
        std::vector<uint32_t> speeds() const
        {
            return speeds_.empty() ? std::vector<uint32_t>(DEFAULT_SPEEDS.begin(), DEFAULT_SPEEDS.end()) : speeds_;
        }

        /// The machine's clock domains, by name (the `clock` lines; machine.h's header says which).
        const std::map<std::string, timebase::ClockDomain> &clocks() const { return clocks_; }
        /// The domain `name`, or nullptr if the machine has none by that name.
        const timebase::ClockDomain *clock(const std::string &name) const
        {
            const auto it = clocks_.find(name);
            return it == clocks_.end() ? nullptr : &it->second;
        }

        /// The device given `name=` in the description, or nullptr.
        Device *find(const std::string &name) const;

        /// The machine's system flash (SystemFlash): the OO-2's CPU card's, else ROM A; `rom` nullptr if it has
        /// neither.
        SystemFlash system_flash() const;

        template <typename T>
        T *find_as(const std::string &name) const
        {
            return dynamic_cast<T *>(find(name));
        }

        /// The peripheral given `name=`, or nullptr.
        template <typename T>
        T *find_peripheral(const std::string &name) const
        {
            const auto it = named_peripherals_.find(name);
            return it == named_peripherals_.end() ? nullptr : dynamic_cast<T *>(it->second);
        }

    private:
        explicit Machine(NorthBridge *bridge) : bus_(bridge) {}

        Decoder bus_;
        std::string cpu_{"nmos6502"};
        bool cpu1_{false};  ///< cpu1()
        int cpu1_line_{0};  ///< the second `cpu` line's number, or 0: none
        bool cpu1_lock_by_address_{true}; ///< cpu1_lock_by_address()
        std::map<std::string, timebase::ClockDomain> clocks_; ///< the `clock` lines' domains
        std::vector<uint32_t> speeds_; ///< the `speeds` line's entries; empty: none given
        std::vector<std::unique_ptr<Device>> devices_;
        std::unordered_map<std::string, Device *> named_;
        std::vector<std::unique_ptr<Peripheral>> peripherals_;
        std::unordered_map<std::string, Peripheral *> named_peripherals_;
        std::vector<DeviceInstance> instances_; ///< each line's, in order
    };
} // namespace ooe::emu
