#pragma once

/**
 * @file device_registry.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The device types a machine file may name: each model's keyword, its line and its wiring.
 * @version 0.2.0
 * @date 2026-12-19
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Machine::build() (machine.h) reads a machine file's lines and knows only what every line has in common: the
 * range, `space=`, `module=`, `wait=`, `irq`, `drq`, `name=`, an image, the clock lines and the CPU. Everything a
 * particular chip or card needs is its registration here (phase B, B-4: machines as config), so a new machine is a
 * new machine file, and a new chip one more registration, with no change to Machine:
 *
 * - `keyword`, the line's first word, and its `line` shape: Mapped (`<type> <range> ...`, a chip on the bus),
 *   Pins (`<type> key=value ...`, a peripheral on a 6522's pins, no range) or Words (`<type> word ...`, the
 *   device maps itself: the north bridge);
 * - what it takes: an image (`rom`, `flash`), its own `key=value` options (the rest are refused, by name), at most
 *   one per machine;
 * - the clock domains it needs, each with why (a file with clock lines and without one is refused at the device's
 *   line), and the clocks a file with none gets (the north bridge's deprecated OO-1 default);
 * - `make`, which builds the device from its line; `wire`, run once every line is read, which joins it to the
 *   devices it works with (found by type: Machine::find<T>()); and `bind`, run once the CPU's domains are on the
 *   bus, which gives it its clocks.
 *
 * Every hook runs in the file's line order, so a machine is built the same way each time. The registry also holds
 * `finishers`: steps that belong to no one line (ROM A's kept bytes and the owner's IIe ROMs), run in the order
 * they were registered, after the wiring.
 *
 * The emulator's own models are registered by builtin_devices.cpp, explicitly (a static library would drop
 * self-registering objects nobody refers to). A new model adds its registration there, or calls
 * DeviceRegistry::add() before the first machine is built.
 */

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "decoder.h"
#include "device.h"
#include "peripheral.h"
#include "timebase.h"

namespace ooe::emu
{
    class Machine;
    struct MachineOptions;

    /// What one line built: its device (Mapped and Words lines) or peripheral (Pins), and where it is.
    struct DeviceInstance
    {
        std::string type;                ///< the keyword
        int line{0};                     ///< the machine file's line
        Device *device{nullptr};         ///< owned by the Machine
        Peripheral *peripheral{nullptr}; ///< owned by the Machine
        Mapping map{};                   ///< a Mapped line's mapping, on the bus (its address bus_address()'s)
    };

    /// What a registration's hooks see of the machine being built.
    struct BuildContext
    {
        Machine &machine;
        Decoder &bus;
        const MachineOptions &options;
        const std::string &origin; ///< the file's name, for error messages
        /// The directory the machine file is in ("" when built from text): its kit's images resolve there.
        const std::string &image_dir;
        /// Peripherals sharing a 6522: the VIA's name, and the last peripheral type put on it.
        std::map<std::string, std::string> via_users{};

        /// `image` as the machine file names it: beside the file if it is a relative path found there, else as
        /// given (the working directory's, as before kits).
        std::string image_path(const std::string &image) const;
    };

    /// One line's arguments, as a type's make() gets them.
    struct DeviceLine
    {
        std::string type;
        std::vector<std::string> words;            ///< every word after the type (Words lines)
        std::map<std::string, std::string> opts;   ///< a Pins line's key=value options, `name=` taken out
        /// A Mapped line's own key=value options (DeviceType::options), in the line's order, repeats kept.
        std::vector<std::pair<std::string, std::string>> options;
        std::string image;                         ///< a Mapped line's image, if the type takes one
        Mapping map{};                             ///< a Mapped line's mapping, in its space; make() may change it
        Space space{Space::Memory};                ///< and its space
        bool waited{false};                        ///< `wait=` given
        std::string name;                          ///< `name=`; a Words line's make() may set the name it answers to
        bool map_now{true};                        ///< false: wire() maps it (it answers as if mapped last)
    };

    /// What make() built: a device or a peripheral, or neither with `error` set.
    struct Built
    {
        std::unique_ptr<Device> device;
        std::unique_ptr<Peripheral> peripheral;
    };

    struct DeviceType
    {
        enum class Line : uint8_t
        {
            Mapped, ///< `<type> <range> [space=] [name=] [module=] [wait=] [irq] [drq] [options] [image]`
            Pins,   ///< `<type> key=value...`: on a 6522's pins, no range
            Words,  ///< `<type> word...`: the device maps itself
        };

        std::string keyword;
        Line line{Line::Mapped};
        bool unique{false};      ///< at most one per machine
        bool takes_image{false}; ///< a Mapped line's image (`-`: erased flash); MachineOptions::rom_override replaces the first
        /// A Mapped line's own key=value options, each with what another type's line is told if it gives it ("" for
        /// the plain "unknown option").
        std::vector<std::pair<std::string, std::string>> options;
        /// The clock domains it needs, each with why: a file with clock lines and without one is refused at its line.
        std::vector<std::pair<std::string, std::string>> clocks;
        /// The clocks a file with no clock lines gets for this device (deprecated; machine.h), or none.
        std::function<void(std::map<std::string, timebase::ClockDomain> &)> default_clocks;

        /// An optional card's switch (MachineOptions::ooap, say), or none: always fitted. When it says no, the line is
        /// still read and built, so a wrong line is refused either way, and then dropped: nothing is mapped, named
        /// or wired, and its slot is empty.
        std::function<bool(const MachineOptions &)> fitted;

        /// Build the device from its line. @return the device or peripheral, or neither with `error` set (without the
        /// "origin:line: " prefix, which Machine adds)
        std::function<Built(BuildContext &, DeviceLine &, std::string &error)> make;
        /// After every line: join it to the devices it works with. @return "" or the whole error message
        std::function<std::string(BuildContext &, DeviceInstance &)> wire;
        /// After the CPU's clock domains are on the bus: take its own clocks from the machine's.
        std::function<void(BuildContext &, DeviceInstance &)> bind;
    };

    class DeviceRegistry
    {
    public:
        /// The registry, with the emulator's own models (builtin_devices.cpp) registered.
        static DeviceRegistry &instance();

        /// Register a type; a keyword registered again replaces the earlier one, keeping its place.
        void add(DeviceType type);
        /// A step after the wiring that no one line owns. @return "" or the whole error message
        void add_finisher(std::function<std::string(BuildContext &)> step);

        /// The type for `keyword`, or nullptr.
        const DeviceType *find(const std::string &keyword) const;
        const std::vector<DeviceType> &types() const { return types_; }
        const std::vector<std::function<std::string(BuildContext &)>> &finishers() const { return finishers_; }

        /// The keywords, in registration order, as "a, b or c".
        std::string keyword_list(const std::string &first) const;
        /// The clock domains the registered types need, in order and once each (after master and cpu, which every
        /// machine may name).
        std::vector<std::string> domains() const;
        /// What a type's line is told for another type's option `key`, or "" if no type declares it.
        std::string foreign_option(const std::string &key) const;

    private:
        DeviceRegistry() = default;
        std::vector<DeviceType> types_;
        std::vector<std::function<std::string(BuildContext &)>> finishers_;
    };

    /// The emulator's own models (builtin_devices.cpp).
    void register_builtin_devices(DeviceRegistry &registry);
} // namespace ooe::emu
