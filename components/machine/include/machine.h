#pragma once

/**
 * @file machine.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief A machine built from a plain-text description.
 * @version 0.13.0
 * @date 2026-12-01
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * One line per chip, so a memory map can be read, diffed and commented
 * like the schematic it mirrors (see machines/apple1.machine):
 *
 *   cpu      nmos6502                (or w65c02s; nmos6502 if omitted)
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
 * at most one; the run loop wires it to the CPU, see console_card()), video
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
 * Devices don't read the domains yet (B-3): they keep oo1_clock.h's figures, which test_clock holds equal
 * to the kit's lines.
 */

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "backplane_bridge.h"
#include "console_card.h"
#include "disk2_card.h"
#include "dma_controller.h"
#include "flash.h"
#include "sd_card.h"
#include "serial_card.h"
#include "sound_card3.h"
#include "decoder.h"
#include "device.h"
#include "joystick_ports.h"
#include "peripheral.h"
#include "timebase.h"
#include "usb_card.h"
#include "video_card.h"

namespace ooe::emu
{
    struct MachineOptions
    {
        /// If set, replaces the image of the first `rom` or `flash` line.
        std::string rom_override;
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
        /// held the time. nullptr: a new chip, at `rtc_time`, or the host's local time.
        std::shared_ptr<Ds3231> rtc;
        std::optional<Ds3231::Time> rtc_time;
        /// The random number chip's bytes (north bridge revision 3, atecc608.h): the native app's and the
        /// WebUI's from the host (std::random_device); empty, the fixed stream (Atecc608::splitmix(1)), so a
        /// test sees known bytes.
        std::function<uint8_t()> rng_source;
        /// ROM A's first bytes kept from another machine (a power cycle): the flash held them
        /// through the power-off. Written into the flash line named `rom_a` from its start, after
        /// the line's image loads and before the IIe images above, so a slot given there still
        /// replaces its part. The Session keeps blocks 0-5 (FLASH_USER_BYTES); empty: none.
        std::vector<uint8_t> flash_user;
        /// ROM A's blocks 0-5: the IIe images 0-3 and their character sets (hw/design.md, "ROM A's layout").
        static constexpr size_t FLASH_USER_BYTES = 6 * 0x4000;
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

        Decoder &bus() { return bus_; }
        const std::string &cpu() const { return cpu_; }
        /// The `console` line's card, or nullptr. The run loop makes it the
        /// CPU's observer and asks it before each instruction (may_run()).
        ConsoleCard *console_card() const { return console_card_; }
        /// The video card, if the description has one (`video`).
        VideoCard *video_card() const { return video_card_; }
        /// The USB card, if the description has one (`usb`): the keyboard, mouse and game port.
        UsbCard *usb_card() const { return usb_card_; }
        /// The Disk II controller, if the description has one (`disk2`).
        Disk2Card *disk2_card() const { return disk2_card_; }
        /// The sound card, the device (revision 3), if the description has one (`sound`).
        SoundCard3 *sound_device() const { return sound_device_; }
        /// The mass storage card, if the description has one (`sd`): an SD card behind an RP2350.
        SdCard *sd_card() const { return sd_card_; }
        /// The serial card, if the description has one (`serial`): its TL16C552A's COM1 is the console's terminal.
        SerialCard *serial_card() const { return serial_card_; }
        /// The `flash` lines' chips, in the description's order (set_cpu_hz() or the Session tells them the clock).
        const std::vector<Flash *> &flashes() const { return flashes_; }
        /// The DMA controller, if the description has one (`dma`): its channels through
        /// DmaController::peek_channel(), which has no effect on it.
        DmaController *dma() const { return dma_; }
        /// The joystick ports, if the description has them (`joyports`).
        JoystickPorts *joysticks() const { return joysticks_; }
        /// The backplane's north bridge (Apple II mode's switches), if the description has one.
        const BackplaneBridge *backplane_bridge() const { return dynamic_cast<const BackplaneBridge *>(bridge_); }
        BackplaneBridge *backplane_bridge() { return dynamic_cast<BackplaneBridge *>(bridge_); }

        /// Tells each card and chip that keeps real time how fast the CPU's cycles are (0: flat out,
        /// each keeping clock::NATIVE_HZ's time, oo1_clock.h): the video, USB, sound and SD cards, the north bridge (its
        /// DS3231), the Disk II controller and every `flash` line's chips (their busy times). All on the
        /// one clock, as the CLI runs them, at its start and on each clock change; the Session has its
        /// own rule for Apple II mode's clock (Session::clock_cards).
        void set_cpu_hz(uint32_t hz);
        /// The rate the CPU's cycles keep time at: the clock the north bridge's mode fixes (Apple II mode's: the
        /// `apple` domain's, else the bridge's own), else what set_cpu_hz() last gave, else (never given, or 0:
        /// flat out, the cards keeping native time) the machine's own, own_cpu_hz(). Read-only; the tests' time
        /// helpers (test/host/test_time.h) convert by it.
        uint32_t cpu_hz() const
        {
            if (const uint32_t fixed = bus_.clock_hz())
            {
                const timebase::ClockDomain *apple = clock("apple");
                return apple ? static_cast<uint32_t>(apple->hz().floor()) : fixed;
            }
            return cpu_hz_ ? cpu_hz_ : own_cpu_hz();
        }
        /// The CPU's own rate in whole Hz, rounded down: the `cpu` domain's, whatever set_cpu_hz() says; without
        /// one (a file with no clock lines), clock::NATIVE_HZ, as before the domains.
        uint32_t own_cpu_hz() const
        {
            const timebase::ClockDomain *cpu = clock("cpu");
            return cpu ? static_cast<uint32_t>(cpu->hz().floor()) : clock::NATIVE_HZ;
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
        uint32_t cpu_hz_{0}; ///< what set_cpu_hz() last gave (0: never, or flat out)
        std::map<std::string, timebase::ClockDomain> clocks_; ///< the `clock` lines' domains
        std::vector<std::unique_ptr<Device>> devices_;
        std::unordered_map<std::string, Device *> named_;
        NorthBridge *bridge_{nullptr}; ///< the description's own, owned through devices_
        BusMaster *master_{nullptr};   ///< its DMA controller, owned through devices_
        ConsoleCard *console_card_{nullptr}; ///< owned through devices_
        VideoCard *video_card_{nullptr};     ///< owned through devices_
        UsbCard *usb_card_{nullptr};         ///< owned through devices_
        Disk2Card *disk2_card_{nullptr};     ///< owned through devices_
        SoundCard3 *sound_device_{nullptr};  ///< owned through devices_
        SdCard *sd_card_{nullptr};           ///< owned through devices_
        SerialCard *serial_card_{nullptr};   ///< owned through devices_
        uint8_t serial_module_{NO_MODULE};   ///< its mapping's module: the VIA on the same one is its
        DmaController *dma_{nullptr};        ///< owned through devices_
        std::vector<Flash *> flashes_;       ///< owned through devices_
        JoystickPorts *joysticks_{nullptr};  ///< owned through peripherals_
        std::vector<std::unique_ptr<Peripheral>> peripherals_;
        std::unordered_map<std::string, Peripheral *> named_peripherals_;
    };
} // namespace ooe::emu
