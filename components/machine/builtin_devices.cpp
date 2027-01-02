/**
 * @file builtin_devices.cpp
 * @brief The emulator's own device models, registered for machine files (device_registry.h).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Each chip and card machine.h's header describes, as a registration: its keyword, its options, the clocks it
 * needs, and how it is built and wired. This is where a machine file's words meet the models' constructors; Machine
 * itself names none of them. The order here is the order "unknown type" lists them in, and the order of the
 * finishers.
 */

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <initializer_list>

#include "acia6551.h"
#include "backplane_bridge.h"
#include "console_card.h"
#include "device_registry.h"
#include "disk2_card.h"
#include "dma_controller.h"
#include "dp_sound.h"
#include "dp_video.h"
#include "flash.h"
#include "hd44780.h"
#include "joystick_ports.h"
#include "machine.h"
#include "memory_devices.h"
#include "oo2_bridge.h"
#include "ooap.h"
#include "pia6821.h"
#include "ps2_keyboard.h"
#include "sd_card.h"
#include "serial_card.h"
#include "sound_card3.h"
#include "usb_card.h"
#include "via6522.h"
#include "video_card.h"

namespace ooe::emu
{
    namespace
    {
        using Line = DeviceType::Line;

        /// "PB4" or "PA0-7": a port letter, then a bit or a range of bits.
        bool parse_pins(const std::string &s, ViaPins &out)
        {
            if (s.size() < 3 || s[0] != 'P' || (s[1] != 'A' && s[1] != 'B'))
                return false;
            out.port = s[1] == 'A' ? Via6522::Port::A : Via6522::Port::B;
            const std::string bits = s.substr(2);
            const size_t dash = bits.find('-');
            auto digit = [](const std::string &d, unsigned &v) {
                if (d.size() != 1 || d[0] < '0' || d[0] > '7')
                    return false;
                v = static_cast<unsigned>(d[0] - '0');
                return true;
            };
            unsigned first = 0, last = 0;
            if (!digit(bits.substr(0, dash), first))
                return false;
            last = first;
            if (dash != std::string::npos && (!digit(bits.substr(dash + 1), last) || last < first))
                return false;
            out.first = static_cast<uint8_t>(first);
            out.count = static_cast<uint8_t>(last - first + 1);
            return true;
        }

        bool parse_pin(const std::string &s, ViaPin &out)
        {
            ViaPins p;
            if (!parse_pins(s, p) || p.count != 1)
                return false;
            out = ViaPin{p.port, p.first};
            return true;
        }

        /// The host's local time, for a new DS3231, and `ms` into its second: the clock is right when the
        /// emulator starts.
        Ds3231::Time host_time(unsigned &ms)
        {
            const auto clock = std::chrono::system_clock::now();
            const std::time_t now = std::chrono::system_clock::to_time_t(clock);
            ms = static_cast<unsigned>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                           clock - std::chrono::system_clock::from_time_t(now))
                                           .count() %
                                       1000);
            std::tm local{};
            localtime_r(&now, &local);
            return Ds3231::Time{static_cast<unsigned>(local.tm_year + 1900), static_cast<unsigned>(local.tm_mon + 1),
                                static_cast<unsigned>(local.tm_mday),      static_cast<unsigned>(local.tm_hour),
                                static_cast<unsigned>(local.tm_min),       static_cast<unsigned>(local.tm_sec),
                                static_cast<unsigned>(local.tm_wday + 1)}; // 1 = Sunday
        }

        /**
         * @brief `SOURCE_DATE_EPOCH` (the reproducible-builds convention: whole seconds since 1970, UTC), if it is set
         * and a number, as the time a new DS3231 starts at. Gates and benches set it so that no test sees the host's
         * clock (oocs issue 24); the Mac app and the web page never do. A value that isn't a number is ignored, as if
         * unset, and said once on stderr.
         */
        std::optional<Ds3231::Time> source_date_time()
        {
            const char *value = std::getenv("SOURCE_DATE_EPOCH");
            if (!value)
                return std::nullopt;
            const std::string text(value);
            if (text.empty() || text.size() > 18 || text.find_first_not_of("0123456789") != std::string::npos)
            {
                static bool said = false;
                if (!said)
                    std::fprintf(stderr, "SOURCE_DATE_EPOCH is not a number of seconds: the clock is the host's\n");
                said = true;
                return std::nullopt;
            }
            return Ds3231::from_seconds(std::stoll(text));
        }

        /// The OO-1's clocks, for a `northbridge backplane` file with no clock lines (deprecated: machine.h). The
        /// same as the OO-1 1.0 kit's lines: OSC 20 ticks, the CPU 35, Apple II mode 280 with every 65th 320, the
        /// Disk II 140.
        void oo1_clocks(std::map<std::string, timebase::ClockDomain> &clocks)
        {
            clocks.emplace("osc", *timebase::ClockDomain::locked(20));
            clocks.emplace("cpu", *timebase::ClockDomain::locked(35));
            clocks.emplace("apple", *timebase::ClockDomain::patterned(280, 65, 320));
            clocks.emplace("disk2", *timebase::ClockDomain::locked(140));
        }

        /// The size of the file at `path`, or nullopt if it can't be opened.
        std::optional<size_t> file_size(const std::string &path)
        {
            std::ifstream in(path, std::ios::binary | std::ios::ate);
            if (!in)
                return std::nullopt;
            return static_cast<size_t>(in.tellg());
        }

        /**
         * @brief The owner's Apple IIe ROMs into the flash: on the OO-1, ROM A (hw/design.md, "ROM A's layout"):
         * image n (16 KB, or the CD and EF halves) at n x $4000, its character set n (4 or 8 KB) at $10000 +
         * n x $2000; on the OO-2 (oo-2's hw/design.md, "The IIe ROM images" and "The kit"), the CPU card's flash
         * (its `space=rom` line): image n in page 4 (IIE_PAGE) at $40000 + n x $4000, set n in page 5
         * (IIE_CHARS_PAGE) at $50000 + n x $2000. Each slot is erased first; every size is checked before anything
         * is written.
         * @return empty, or why not (`origin`'s prefix added where the machine file is at fault)
         */
        std::string load_apple(const Machine &m, const MachineOptions &options, const std::string &origin)
        {
            constexpr size_t IMAGE = 0x4000, SET = 0x2000;
            bool any = !options.apple_chars.empty() || !options.apple_rom.empty();
            for (unsigned n = 0; n < 4; ++n)
                any = any || !options.apple_roms[n].empty() || !options.apple_charsets[n].empty();
            if (!any)
                return {};
            const SystemFlash system = m.system_flash(); // where image 0 and set 0 are in it
            Rom *const flash = system.rom;
            const size_t images_at = system.images_at, sets_at = system.sets_at;
            const char *const where = system.where;
            if (!flash || flash->size() < sets_at + 4 * SET)
                return origin + (m.find<Oo2Bridge>()
                                     ? ": an Apple IIe ROM needs the CPU card's flash, a space=rom line of 2 MB"
                                     : ": an Apple IIe ROM needs ROM A, a 512 KB flash line named rom_a");
            if (!options.apple_chars.empty() && !options.apple_charsets[0].empty())
                return "Apple IIe character set 0: given twice";
            for (unsigned n = 0; n < 4; ++n)
            {
                std::vector<std::string> parts = n == 0 ? options.apple_rom : std::vector<std::string>{};
                parts.insert(parts.end(), options.apple_roms[n].begin(), options.apple_roms[n].end());
                const std::string &chars = n == 0 && !options.apple_chars.empty() ? options.apple_chars
                                                                                  : options.apple_charsets[n];
                const std::string which = std::to_string(n);
                size_t total = 0;
                for (const std::string &part : parts)
                {
                    const auto bytes = file_size(part);
                    if (!bytes)
                        return part + ": cannot open the Apple IIe ROM";
                    total += *bytes;
                }
                if (!parts.empty() && total != IMAGE)
                    return "Apple IIe ROM image " + which +
                           ": want 16 KB ($C000-$FFFF, or the CD and EF halves), got " + std::to_string(total) +
                           " bytes";
                if (!chars.empty())
                {
                    const auto bytes = file_size(chars);
                    if (bytes != size_t{0x1000} && bytes != size_t{0x2000})
                        return chars + ": want the 4 or 8 KB IIe character ROM (set " + which + ")";
                }
                if (!parts.empty())
                {
                    flash->erase(images_at + n * IMAGE, IMAGE);
                    size_t at = images_at + n * IMAGE;
                    for (const std::string &part : parts)
                    {
                        if (!flash->load(part, at))
                            return part + ": cannot load it into " + where;
                        at += *file_size(part);
                    }
                }
                if (!chars.empty())
                {
                    flash->erase(sets_at + n * SET, SET);
                    if (!flash->load(chars, sets_at + n * SET))
                        return chars + ": cannot load it into " + where;
                }
            }
            return {};
        }

        size_t size_of(const DeviceLine &line) { return line.map.last - line.map.first + 1; }

        /// Banks 0 and 1 (Apple II mode's main and auxiliary memory) as the RAM holds them: the bytes of the
        /// last mapping over physical 0, if it is one RAM covering both; else nullptr.
        const uint8_t *low_banks(BuildContext &ctx)
        {
            const auto &maps = ctx.bus.mappings();
            for (auto it = maps.rbegin(); it != maps.rend(); ++it)
            {
                if (it->last < bus_address(Space::Memory, 0) || it->first > bus_address(Space::Memory, 0x1FFFF))
                    continue;
                if (const auto *low = dynamic_cast<const Ram *>(it->device);
                    low && it->first <= bus_address(Space::Memory, 0) && it->last >= bus_address(Space::Memory, 0x1FFFF))
                    return low->data() + (bus_address(Space::Memory, 0) - it->first);
                return nullptr;
            }
            return nullptr;
        }

        /// A device built, as make() returns it.
        Built device(std::unique_ptr<Device> d) { return Built{std::move(d), nullptr}; }

        /// A chip with no options, built by its default constructor.
        template <typename T>
        DeviceType plain(const char *keyword)
        {
            DeviceType t;
            t.keyword = keyword;
            t.make = [](BuildContext &, DeviceLine &, std::string &) { return device(std::make_unique<T>()); };
            return t;
        }

        /// The memory chips: `ram`, `rom` and `flash`.
        DeviceType memory(const char *keyword)
        {
            DeviceType t;
            t.keyword = keyword;
            const std::string type = keyword;
            t.takes_image = type != "ram";
            t.make = [type](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                const size_t size = size_of(line);
                if (type == "ram")
                    return device(std::make_unique<Ram>(size));
                if (type == "flash" && size % 2)
                {
                    error = "flash: two chips, even and odd bytes: want an even size";
                    return {};
                }
                if (line.image.empty())
                {
                    error = type + ": needs an image file, or - for erased flash";
                    return {};
                }
                std::unique_ptr<Rom> rom;
                if (type == "flash")
                {
                    auto f = std::make_unique<Flash>(size);
                    f->attach(&ctx.bus); // its busy times, in the bus's cycles
                    rom = std::move(f);
                }
                else
                    rom = std::make_unique<Rom>(size);
                if (line.image == "-")
                    rom->erase();
                else if (!rom->load(line.image))
                {
                    error = type + ": cannot load " + line.image;
                    return {};
                }
                return device(std::move(rom));
            };
            return t;
        }

        /// A peripheral on a 6522's pins: its VIA (`via=`), and whether it may share it (joyports takes both ports).
        Via6522 *via_of(BuildContext &ctx, DeviceLine &line, std::string &error)
        {
            const std::string via_name = line.opts["via"];
            auto *via = dynamic_cast<Via6522 *>(ctx.machine.find(via_name));
            if (!via)
            {
                error = line.type + ": via=NAME must name a via6522 described above";
                return nullptr;
            }
            const std::string &other = ctx.via_users[via_name];
            if (!other.empty() && (line.type == "joyports" || other == "joyports"))
            {
                error = line.type + ": via '" + via_name + "' already has " + other +
                        " on it, and joyports needs a VIA of its own";
                return nullptr;
            }
            return via;
        }

        /// What a line that takes no `rev=` is told.
        const char *const REV_WHY = "unknown option 'rev' (only a dma line, 3, 4 or 5, or an sd, usb or console line, "
                                    "1 or 2, chooses a revision)";

        /// A line's `rev=`: one of `allowed`, the first the default. @return false, with `error`
        bool revision(const DeviceLine &line, std::initializer_list<unsigned> allowed, unsigned &rev,
                      std::string &error)
        {
            rev = *allowed.begin();
            for (const auto &[key, value] : line.options)
            {
                if (key != "rev")
                    continue;
                bool ok = false;
                for (const unsigned a : allowed)
                    if (value == std::to_string(a))
                    {
                        rev = a;
                        ok = true;
                    }
                if (!ok)
                {
                    error = line.type + ": rev= wants";
                    for (const unsigned a : allowed)
                        error += (a == *allowed.begin() ? " " : " or ") + std::to_string(a);
                    return false;
                }
            }
            return true;
        }

        /// What a line that takes no `fw=` is told.
        const char *const FW_WHY = "unknown option 'fw' (only a usb line, rev=2, takes a firmware: 1.0, 1.1 or 1.2; "
                                   "a dpvideo line, 1.0, 1.1 or 1.2; a dpsound line, 1.0 or 1.1)";
        /// What a line that takes no `mem=` is told.
        const char *const MEM_WHY = "unknown option 'mem' (only a dpvideo or dpsound line takes its card memory: 8 or 32)";

        /// A protocol card's `mem=`: its memory in MB, 8 (without it, the kits before oo2/0.18) or 32. @return false,
        /// with `error`, for another
        bool card_mem(const DeviceLine &line, unsigned &mb, std::string &error)
        {
            mb = 8;
            for (const auto &[key, value] : line.options)
            {
                if (key != "mem")
                    continue;
                if (value == "8" || value == "32")
                    mb = value == "8" ? 8 : 32;
                else
                {
                    error = line.type + ": mem= wants 8 or 32 (the card's memory in MB)";
                    return false;
                }
            }
            return true;
        }

        /// The peripheral's options all taken: refuse what is left, else note it on its VIA.
        Built peripheral(BuildContext &ctx, DeviceLine &line, const std::string &via_name, std::unique_ptr<Peripheral> p,
                         std::string &error)
        {
            if (!line.opts.empty())
            {
                error = line.type + ": unknown option '" + line.opts.begin()->first + "'";
                return {};
            }
            ctx.via_users[via_name] = line.type;
            return Built{nullptr, std::move(p)};
        }
        /**
         * @brief The OO-2's north bridge (oo2_bridge.h): `northbridge oo2 [rev=5|6] [bootsel] [rng_chip=...]`,
         * revision 5 without `rev=` (the frozen kits'), revision 6 the dual-816 card's.
         * It maps its own 128 bytes at I/O $D000 and gives the decoder its geometry, so the `space=io` lines must
         * come after it. Its DS3231 and random source are revision 4's (the session's clock on its battery, or the
         * host's time), and `rng_chip=` chooses the chip as revision 4's line does.
         */
        Built oo2_bridge(BuildContext &ctx, DeviceLine &line, bool bootsel, std::shared_ptr<Ds3231> rtc,
                         const std::string &rng_chip, uint8_t revision, std::string &error)
        {
            for (const Mapping &map : ctx.bus.mappings())
                if (space_of(map.first) == Space::Io)
                {
                    error = "northbridge oo2: put it above the space=io lines (its I/O region decodes them)";
                    return {};
                }
            auto bridge = std::make_unique<Oo2Bridge>(bootsel, std::move(rtc), revision);
            bridge->clock().set_rng_chip(rng_chip == "none" ? nullptr
                                                            : std::make_unique<Atecc608>(rng_chip != "unlocked", true,
                                                                                         ctx.options.rng_source));
            bridge->attach(&ctx.bus); // the poll's cards, the timebase's timeline
            ctx.bus.set_bridge(bridge.get());
            // Its registers (revision 7: with the multiplier and divider's block, to $17F); ID $D in the poll: the
            // timebase's tick.
            ctx.bus.map(Mapping{bus_address(Space::Io, Oo2Bridge::REGISTERS),
                                bus_address(Space::Io, Oo2Bridge::REGISTERS + static_cast<uint32_t>(bridge->size()) - 1),
                                bridge.get(), Oo2Bridge::MODULE, true});
            // Apple IIe mode's $C000 page, past the I/O region's blocks: the bridge sends it there only in that mode.
            ctx.bus.map(Mapping{bus_address(Space::Io, Oo2Bridge::APPLE_PAGE),
                                bus_address(Space::Io, Oo2Bridge::APPLE_PAGE + 0xFFF), &bridge->apple_io(),
                                Oo2Bridge::MODULE, false});
            line.name = "northbridge";
            return Built{std::move(bridge), nullptr};
        }
    } // namespace

    void register_builtin_devices(DeviceRegistry &registry)
    {
        // The backplane's north bridge, revision 4 (backplane_bridge.h): it maps itself, and owns the DS3231.
        {
            DeviceType t;
            t.keyword = "northbridge";
            t.line = Line::Words;
            t.unique = true;
            const std::string why = "its timebase counts OSC; Apple II mode runs the CPU on apple";
            t.clocks = {{"osc", why}, {"apple", why}};
            t.default_clocks = oo1_clocks;
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                const std::string want = "northbridge: want 'northbridge backplane [bootsel] "
                                         "[rng_chip=locked|unlocked|none]' or 'northbridge oo2 [rev=5|6|7] [bootsel] "
                                         "[rng_chip=locked|unlocked|none]'";
                if (line.words.empty() || (line.words[0] != "backplane" && line.words[0] != "oo2"))
                {
                    error = want;
                    return {};
                }
                bool bootsel = false;
                std::string rng_chip; // the random number chip: locked (the default), unlocked, none
                uint8_t revision = 0; // the OO-2's: 5 (the default), 6 the dual-816 card's, 7 with the multiplier
                for (size_t i = 1; i < line.words.size(); ++i)
                {
                    const std::string &word = line.words[i];
                    if (word == "bootsel" && !bootsel)
                        bootsel = true;
                    else if (line.words[0] == "oo2" && (word == "rev=5" || word == "rev=6" || word == "rev=7") &&
                             !revision)
                        revision = word == "rev=7"   ? Oo2Bridge::REVISION_7
                                   : word == "rev=6" ? Oo2Bridge::REVISION_6
                                                     : Oo2Bridge::REVISION;
                    else if ((word == "rng_chip=locked" || word == "rng_chip=unlocked" || word == "rng_chip=none") &&
                             rng_chip.empty())
                        rng_chip = word.substr(9);
                    else
                    {
                        error = want + ", not '" + word + "'";
                        return {};
                    }
                }
                const MachineOptions &options = ctx.options;
                if (options.bridge)
                {
                    error = "northbridge: the caller already supplied a north bridge";
                    return {};
                }
                if (ctx.machine.find("northbridge"))
                {
                    error = "name 'northbridge' is already used";
                    return {};
                }
                std::shared_ptr<Ds3231> rtc = options.rtc;
                if (!rtc && options.rtc_time)
                    rtc = std::make_shared<Ds3231>(*options.rtc_time);
                if (!rtc)
                    if (const std::optional<Ds3231::Time> fixed = source_date_time())
                        rtc = std::make_shared<Ds3231>(*fixed);
                if (!rtc)
                {
                    unsigned ms = 0;
                    const Ds3231::Time now = host_time(ms);
                    rtc = std::make_shared<Ds3231>(now, false, ms);
                }
                if (line.words[0] == "oo2")
                    return oo2_bridge(ctx, line, bootsel, std::move(rtc), rng_chip,
                                      revision ? revision : Oo2Bridge::REVISION, error);
                auto bridge = std::make_unique<BackplaneBridge>(bootsel, std::move(rtc));
                bridge->set_rng_chip(rng_chip == "none" ? nullptr
                                                        : std::make_unique<Atecc608>(rng_chip != "unlocked", true,
                                                                                     options.rng_source));
                bridge->attach(&ctx.bus);
                ctx.bus.set_bridge(bridge.get());
                ctx.bus.map(Mapping{bus_address(Space::Io, BackplaneBridge::REGISTERS),
                                    bus_address(Space::Io, BackplaneBridge::REGISTERS + 0x7F), bridge.get(),
                                    BackplaneBridge::MODULE, true}); // the clock's TICK interrupt
                // Apple II mode's $C000-$CFFF: the bridge sends it there only in that mode.
                ctx.bus.map(Mapping{bus_address(Space::Io, APPLE_IO), bus_address(Space::Io, APPLE_IO + 0xFFF),
                                    &bridge->apple_io(), BackplaneBridge::MODULE, false});
                line.name = "northbridge";
                return device(std::move(bridge));
            };
            // The bridge counts the file's `osc`, and TBSUB the `cpu` domain's native cycles (both locked).
            t.bind = [](BuildContext &ctx, DeviceInstance &inst) {
                auto *bridge = dynamic_cast<BackplaneBridge *>(inst.device);
                if (auto *oo2 = dynamic_cast<Oo2Bridge *>(inst.device))
                    bridge = &oo2->clock(); // the OO-2's: revision 4's timebase, inside it
                if (!bridge)
                    return;
                const timebase::ClockDomain *osc = ctx.machine.clock("osc"), *cpu = ctx.machine.clock("cpu");
                bridge->set_clocks(osc && osc->kind() == timebase::ClockDomain::Kind::Locked ? osc->ticks_per_cycle().num
                                                                                            : 20,
                                   cpu && cpu->kind() == timebase::ClockDomain::Kind::Locked
                                       ? cpu->ticks_per_cycle().num
                                       : Timeline::DEFAULT_TICKS);
            };
            registry.add(std::move(t));
        }

        registry.add(memory("ram"));
        registry.add(memory("rom"));
        registry.add(memory("flash"));
        registry.add(plain<Pia6821>("pia6821"));
        registry.add(plain<Via6522>("via6522"));
        registry.add(plain<Acia6551>("acia6551"));

        // The DMA controller (dma_controller.h): it takes the bus from the CPU. `rev=4` the OO-2's (ASPACE, DSPACE,
        // /TOPRAM, the flash), `rev=5` the dual-816 card's (alongside the CPU; only with `northbridge oo2 rev=6`), else
        // revision 3, the OO-1's.
        {
            DeviceType t;
            t.keyword = "dma";
            t.unique = true;
            t.options = {{"rev", REV_WHY}};
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                unsigned rev = 3;
                if (!revision(line, {3, 4, 5}, rev, error))
                    return {};
                if (rev == 5)
                {
                    const Oo2Bridge *nb = ctx.machine.find<Oo2Bridge>();
                    if (!nb || !nb->dual())
                    {
                        error = "dma: rev=5 is the dual-816 card's, under northbridge oo2 rev=6 or rev=7";
                        return {};
                    }
                }
                auto dma = std::make_unique<DmaController>(rev);
                dma->attach(&ctx.bus);
                ctx.bus.set_master(dma.get());
                return device(std::move(dma));
            };
            registry.add(std::move(t));
        }

        // The Console card (console_card.h): the run loop wires it to the CPU (Session, the app). `rev=2` the OO-2's
        // (24 bits, TOPRAM, EXAM and DEP by the CPU card's external grant), else revision 1, the OO-1's.
        {
            DeviceType t;
            t.keyword = "console";
            t.unique = true;
            t.options = {{"rev", REV_WHY}};
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                unsigned rev = 1;
                if (!revision(line, {1, 2}, rev, error))
                    return {};
                auto card = std::make_unique<ConsoleCard>(rev);
                card->attach(&ctx.bus);
                ctx.bus.set_dma_observer(card.get()); // the CPLD sees DMA cycles too
                if (rev == 2)
                    ctx.bus.set_external(card.get()); // it asks the CPU card's arbiter for the bus
                return device(std::move(card));
            };
            registry.add(std::move(t));
        }

        // The video card (video_card.h): Apple II mode's banks 0 and 1, through the bridge, once every line is read.
        {
            DeviceType t = plain<VideoCard>("video");
            t.unique = true;
            t.wire = [](BuildContext &ctx, DeviceInstance &inst) -> std::string {
                auto *bp = ctx.machine.find<BackplaneBridge>();
                if (const uint8_t *banks = bp ? low_banks(ctx) : nullptr)
                    static_cast<VideoCard *>(inst.device)->attach_apple(banks, bp);
                return {};
            };
            registry.add(std::move(t));
        }

        // The OO-2's video card on the device protocol (dp_video.h): a module's whole 4 KB block, ID $93. `fw=1.1`
        // the firmware with bitmap 256's WIDE (kit oo2/0.15 on, oo-2 issue 36), `fw=1.2` with SCOLS as well (kit
        // oo2/0.18 on, oo-2 issue 42); `fw=1.0` or none, 1.0 (the kits before). `mem=32` 32 MB of card memory (kit
        // oo2/0.18 on, oo-2 issue 39); `mem=8` or none, 8 MB.
        {
            DeviceType t;
            t.keyword = "dpvideo";
            t.unique = true;
            t.options = {{"fw", FW_WHY}, {"mem", MEM_WHY}};
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                if (!ctx.machine.find<Oo2Bridge>() || line.space != Space::Io || size_of(line) != dp::BLOCK ||
                    line.map.first % dp::BLOCK)
                {
                    error = "dpvideo: want a module's 4 KB block under northbridge oo2 (space=io n000-nFFF)";
                    return {};
                }
                DpVideo::Firmware fw = DpVideo::FW_1_0;
                for (const auto &[key, value] : line.options)
                {
                    if (key != "fw")
                        continue;
                    if (value == "1.0")
                        fw = DpVideo::FW_1_0;
                    else if (value == "1.1")
                        fw = DpVideo::FW_1_1;
                    else if (value == "1.2")
                        fw = DpVideo::FW_1_2;
                    else
                    {
                        error = "dpvideo: fw= wants 1.0, 1.1 or 1.2";
                        return {};
                    }
                }
                unsigned mb = 8;
                if (!card_mem(line, mb, error))
                    return {};
                return device(std::make_unique<DpVideo>(fw, mb));
            };
            // Apple IIe mode's display: banks $00 and $01 as the RAM card holds them, and the bridge's switches.
            t.wire = [](BuildContext &ctx, DeviceInstance &inst) -> std::string {
                auto *oo2 = ctx.machine.find<Oo2Bridge>();
                if (const uint8_t *banks = oo2 ? low_banks(ctx) : nullptr)
                    static_cast<DpVideo *>(inst.device)->attach_apple(banks, oo2);
                return {};
            };
            registry.add(std::move(t));
        }

        // The OO-2's sound card on the device protocol (dp_sound.h): a module's whole 4 KB block, ID $A3. `fw=1.1`
        // the firmware with long samples (kit oo2/0.18 on, oo-2 issue 67); `fw=1.0` or none, 1.0. `mem=32` a 32 MB
        // store (kit oo2/0.18 on, oo-2 issue 51); `mem=8` or none, 8 MB.
        {
            DeviceType t;
            t.keyword = "dpsound";
            t.unique = true;
            t.options = {{"fw", FW_WHY}, {"mem", MEM_WHY}};
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                if (!ctx.machine.find<Oo2Bridge>() || line.space != Space::Io || size_of(line) != dp::BLOCK ||
                    line.map.first % dp::BLOCK)
                {
                    error = "dpsound: want a module's 4 KB block under northbridge oo2 (space=io n000-nFFF)";
                    return {};
                }
                DpSound::Firmware fw = DpSound::FW_1_0;
                for (const auto &[key, value] : line.options)
                {
                    if (key != "fw")
                        continue;
                    if (value == "1.0")
                        fw = DpSound::FW_1_0;
                    else if (value == "1.1")
                        fw = DpSound::FW_1_1;
                    else
                    {
                        error = "dpsound: fw= wants 1.0 or 1.1";
                        return {};
                    }
                }
                unsigned mb = 8;
                if (!card_mem(line, mb, error))
                    return {};
                return device(std::make_unique<DpSound>(fw, mb));
            };
            registry.add(std::move(t));
        }

        // The OO-2's math card, the OO-AP, on the device protocol (ooap.h): a module's whole 4 KB block, ID $51.
        // `engine=hle`, the only one there is yet; `hz=` its own clock's rate. The card is optional: fitted only with
        // the OO-AP switch on (MachineOptions::ooap), off by default (the owner's answer 9; ooap's plan, APE6).
        {
            DeviceType t;
            t.keyword = "ooap";
            t.unique = true;
            t.options = {{"engine", ""}, {"hz", ""}};
            t.fitted = [](const MachineOptions &options) { return options.ooap; };
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                if (!ctx.machine.find<Oo2Bridge>() || line.space != Space::Io || size_of(line) != dp::BLOCK ||
                    line.map.first % dp::BLOCK)
                {
                    error = "ooap: want a module's 4 KB block under northbridge oo2 (space=io n000-nFFF)";
                    return {};
                }
                auto clock = timebase::ClockDomain::rational({Ooap::HZ, 1});
                for (const auto &[key, value] : line.options)
                {
                    if (key == "engine")
                    {
                        if (value != "hle")
                        {
                            error = "ooap: engine= wants hle";
                            return {};
                        }
                        continue;
                    }
                    const bool number = !value.empty() && value.size() <= 9 &&
                                        value.find_first_not_of("0123456789") == std::string::npos;
                    clock = timebase::ClockDomain::rational({number ? std::stoull(value) : 0, 1});
                    if (!clock)
                    {
                        error = "ooap: hz= wants its clock's rate in Hz, no faster than the master tick";
                        return {};
                    }
                }
                return device(std::make_unique<Ooap>(*clock));
            };
            registry.add(std::move(t));
        }

        // The video card's aperture. The OO-1's (video_card.h's VideoAperture): 64 KB at $E00000, the card's four
        // slots; the north bridge sends bank 8 there while AP8 is set (hw/design.md). The OO-2's, under an Oo2Bridge
        // (dp_video.h's DpAperture): 512 KB at $F00000, flat, `video=` naming its dpvideo line (else the first).
        // Either answers as if mapped last; with no card the line is inert.
        {
            DeviceType t;
            t.keyword = "aperture";
            t.options = {{"video", ""}}; // another line's video= is still a plain unknown option
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                if (ctx.machine.find<Oo2Bridge>())
                {
                    if (line.space != Space::Memory || size_of(line) != DpVideo::APERTURE_SIZE ||
                        line.map.first != DpVideo::APERTURE)
                    {
                        error = "aperture: want 512 KB at F00000-F7FFFF";
                        return {};
                    }
                    auto aperture = std::make_unique<DpAperture>();
                    for (const auto &[key, value] : line.options) // video, the only one
                    {
                        auto *video = dynamic_cast<DpVideo *>(ctx.machine.find(value));
                        if (!video)
                        {
                            error = "aperture: video=NAME must name a dpvideo described above";
                            return {};
                        }
                        aperture->attach(video);
                    }
                    line.map_now = false;
                    return device(std::move(aperture));
                }
                if (!line.options.empty()) // the OO-1's aperture takes no options, as before
                {
                    error = "unknown option '" + line.options.front().first + "'";
                    return {};
                }
                // Its place on the backplane; the north bridge sends bank 8 there while AP8 is set.
                if (line.space != Space::Memory || size_of(line) != VideoCard::APERTURE_SIZE ||
                    line.map.first != BackplaneBridge::APERTURE)
                {
                    error = "aperture: want 64 KB at E00000-E0FFFF";
                    return {};
                }
                line.map_now = false;
                return device(std::make_unique<VideoAperture>());
            };
            t.wire = [](BuildContext &ctx, DeviceInstance &inst) -> std::string {
                if (auto *oo2 = dynamic_cast<DpAperture *>(inst.device))
                {
                    if (!oo2->card())
                        oo2->attach(ctx.machine.find<DpVideo>());
                    if (oo2->card())
                        ctx.bus.map(inst.map);
                    return {};
                }
                if (VideoCard *video = ctx.machine.find<VideoCard>())
                {
                    static_cast<VideoAperture *>(inst.device)->attach(video);
                    ctx.bus.map(inst.map);
                }
                return {};
            };
            registry.add(std::move(t));
        }

        // The USB card (usb_card.h): in Apple II mode, the IIe's keyboard, speaker and game port. `rev=2` the OO-2's
        // (four gamepads), with `fw=1.2` (no Caps Lock in the card; from kit oo2/0.14), `fw=1.1` (its firmware's Caps
        // Lock, LOCKS; kits oo2/0.11-0.13) or `fw=1.0`, none the
        // unversioned card of the kits before; else revision 1, the OO-1's. (`rev=3`, kit oo2/0.10's Caps Lock in
        // KBCFG, was retired with that kit.)
        {
            DeviceType t;
            t.keyword = "usb";
            t.unique = true;
            t.options = {{"rev", REV_WHY}, {"fw", FW_WHY}};
            t.make = [](BuildContext &, DeviceLine &line, std::string &error) -> Built {
                unsigned rev = 1;
                if (!revision(line, {1, 2}, rev, error))
                    return {};
                unsigned fw = UsbCard::FW_NONE;
                for (const auto &[key, value] : line.options)
                {
                    if (key != "fw")
                        continue;
                    if (value == "1.0")
                        fw = UsbCard::FW_1_0;
                    else if (value == "1.1")
                        fw = UsbCard::FW_1_1;
                    else if (value == "1.2")
                        fw = UsbCard::FW_1_2;
                    else
                    {
                        error = "usb: fw= wants 1.0, 1.1 or 1.2";
                        return {};
                    }
                    if (rev != 2)
                    {
                        error = "usb: fw= is revision 2's (rev=2)";
                        return {};
                    }
                }
                return device(std::make_unique<UsbCard>(rev, fw));
            };
            t.wire = [](BuildContext &ctx, DeviceInstance &inst) -> std::string {
                if (auto *bp = ctx.machine.find<BackplaneBridge>())
                    bp->apple_io().attach(static_cast<UsbCard *>(inst.device));
                if (auto *oo2 = ctx.machine.find<Oo2Bridge>()) // the OO-2's Apple IIe mode: the same, carried
                    oo2->apple_io().attach(static_cast<UsbCard *>(inst.device));
                return {};
            };
            registry.add(std::move(t));
        }

        // The Disk II controller (disk2_card.h): slot 6 in Apple II mode, its PROMs the owner's, its sequencer on
        // `disk2`.
        {
            DeviceType t;
            t.keyword = "disk2";
            t.unique = true;
            t.clocks = {{"disk2", "its sequencer's clock"}};
            t.make = [](BuildContext &ctx, DeviceLine &, std::string &) {
                auto card = std::make_unique<Disk2Card>();
                card->attach(&ctx.bus);
                return device(std::move(card));
            };
            t.wire = [](BuildContext &ctx, DeviceInstance &inst) -> std::string {
                auto *card = static_cast<Disk2Card *>(inst.device);
                if (auto *bp = ctx.machine.find<BackplaneBridge>())
                {
                    bp->apple_io().attach(card);        // slot 6
                    bp->apple_io().clock_changed(bp->apple()); // the CPU's clock, which counts its steps
                }
                if (auto *oo2 = ctx.machine.find<Oo2Bridge>())
                {
                    // The OO-2's: slot 6 in Apple IIe mode, and its block at $F8C000 in native mode. Its sequencer
                    // counts its own `disk2` domain in either mode, so Apple IIe mode's long cycle needs no
                    // approximation (oo-2's hw/design.md, "The Disk II").
                    oo2->apple_io().attach(card);
                    card->set_clock(Disk2Card::Clock::Native);
                }
                std::string error;
                if (!card->load_roms(ctx.options.disk2_boot, ctx.options.disk2_sequencer, error))
                    return error;
                return {};
            };
            // The Disk II's sequencer steps on the file's `disk2` (OSC / 7).
            t.bind = [](BuildContext &ctx, DeviceInstance &inst) {
                if (const timebase::ClockDomain *disk2 = ctx.machine.clock("disk2"))
                    static_cast<Disk2Card *>(inst.device)->set_domain(*disk2);
            };
            registry.add(std::move(t));
        }

        // The sound card, the device (sound_card3.h): `memsize=` its store, 2, 4 or 8 MB.
        {
            DeviceType t;
            t.keyword = "sound";
            t.unique = true;
            t.options = {{"memsize", "memsize: only the sound card takes a memory size"}};
            t.make = [](BuildContext &, DeviceLine &line, std::string &error) -> Built {
                unsigned memsize = 8;
                for (const auto &[key, value] : line.options) // memsize, the only one
                {
                    if (value != "2" && value != "4" && value != "8")
                    {
                        error = "memsize: want the sound card's store in MB, 2, 4 or 8";
                        return {};
                    }
                    memsize = static_cast<unsigned>(value[0] - '0');
                }
                return device(std::make_unique<SoundCard3>(memsize * 16));
            };
            registry.add(std::move(t));
        }

        // The mass storage card (sd_card.h): `rev=2` the OO-2's (DATAW, word grants), else revision 1, the OO-1's.
        {
            DeviceType t;
            t.keyword = "sd";
            t.unique = true;
            t.options = {{"rev", REV_WHY}};
            t.make = [](BuildContext &, DeviceLine &line, std::string &error) -> Built {
                unsigned rev = 1;
                if (!revision(line, {1, 2}, rev, error))
                    return {};
                return device(std::make_unique<SdCard>(rev));
            };
            registry.add(std::move(t));
        }

        // The serial card (serial_card.h): its cables, its LPT's line, one /WAIT cycle unless told, and the VIA on
        // its module, which its INTSTAT shows.
        {
            DeviceType t;
            t.keyword = "serial";
            t.unique = true;
            t.options = {{"com1", "com1: only the serial card has COM ports"},
                         {"com2", "com2: only the serial card has COM ports"},
                         {"lpt", "lpt: only the serial card has an LPT"}};
            t.make = [](BuildContext &, DeviceLine &line, std::string &error) -> Built {
                bool cable[2] = {true, true};
                ParallelPort::Line lpt_line = ParallelPort::Line::Printer;
                bool select_in = false;
                for (const auto &[key, value] : line.options)
                {
                    if (key == "lpt")
                    {
                        if (value == "nocable")
                            lpt_line = ParallelPort::Line::NoCable;
                        else if (value == "paperout")
                            lpt_line = ParallelPort::Line::PaperOut;
                        else if (value == "selectin")
                            select_in = true;
                        else
                        {
                            error = "lpt: want nocable, paperout or selectin";
                            return {};
                        }
                    }
                    else if (value != "nocable")
                    {
                        error = key + ": want nocable (with none given, a terminal is attached)";
                        return {};
                    }
                    else
                        cable[key[3] - '1'] = false;
                }
                auto card = std::make_unique<SerialCard>();
                for (unsigned n = 0; n < 2; ++n)
                    card->chip().com(n).set_cable(cable[n]);
                card->chip().lpt().set_line(lpt_line);
                card->chip().lpt().honour_select_in(select_in);
                if (!line.waited)
                    line.map.wait = SerialCard::WAIT; // the TL16C552A's strobes need one (hw/design.md, "Bus timing")
                return device(std::move(card));
            };
            t.wire = [](BuildContext &ctx, DeviceInstance &inst) -> std::string {
                auto *card = static_cast<SerialCard *>(inst.device);
                for (const Mapping &map : ctx.bus.mappings())
                    if (dynamic_cast<const Via6522 *>(map.device) && map.module == inst.map.module)
                        card->set_via(map.device);
                return {};
            };
            registry.add(std::move(t));
        }

        // The peripherals on a 6522's pins.
        {
            DeviceType t;
            t.keyword = "hd44780";
            t.line = Line::Pins;
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                const std::string via_name = line.opts["via"];
                Via6522 *via = via_of(ctx, line, error);
                if (!via)
                    return {};
                auto &opt = line.opts;
                ViaPins data;
                ViaPin rs, rw, e;
                if (!parse_pins(opt["data"], data) || (data.count != 4 && data.count != 8))
                {
                    error = "hd44780: data= wants 4 or 8 pins, like PB0-7 or PB0-3";
                    return {};
                }
                if (!parse_pin(opt["rs"], rs) || !parse_pin(opt["rw"], rw) || !parse_pin(opt["e"], e))
                {
                    error = "hd44780: rs=, rw= and e= each want one pin, like PA5";
                    return {};
                }
                unsigned cols = 16, rows = 2;
                if (opt.count("size") &&
                    (std::sscanf(opt["size"].c_str(), "%ux%u", &cols, &rows) != 2 || cols == 0 || cols > 40 ||
                     (rows != 1 && rows != 2 && rows != 4)))
                {
                    error = "hd44780: size= wants COLSxROWS, like 16x2 or 20x4";
                    return {};
                }
                for (const char *k : {"via", "data", "rs", "rw", "e", "size"})
                    opt.erase(k);
                return peripheral(ctx, line, via_name, std::make_unique<ViaLcd>(*via, data, rs, rw, e, cols, rows), error);
            };
            registry.add(std::move(t));
        }
        {
            DeviceType t;
            t.keyword = "ps2kbd";
            t.line = Line::Pins;
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                const std::string via_name = line.opts["via"];
                Via6522 *via = via_of(ctx, line, error);
                if (!via)
                    return {};
                ViaPins data;
                if (!parse_pins(line.opts["data"], data) || data.count != 8)
                {
                    error = "ps2kbd: data= wants 8 pins, like PA0-7";
                    return {};
                }
                for (const char *k : {"via", "data"})
                    line.opts.erase(k);
                return peripheral(ctx, line, via_name, std::make_unique<Ps2Keyboard>(*via, data), error);
            };
            registry.add(std::move(t));
        }
        {
            DeviceType t;
            t.keyword = "joyports";
            t.line = Line::Pins;
            t.unique = true;
            t.make = [](BuildContext &ctx, DeviceLine &line, std::string &error) -> Built {
                const std::string via_name = line.opts["via"];
                Via6522 *via = via_of(ctx, line, error);
                if (!via)
                    return {};
                line.opts.erase("via");
                return peripheral(ctx, line, via_name, std::make_unique<JoystickPorts>(*via), error);
            };
            registry.add(std::move(t));
        }

        // The OO-2's bridge decodes a 65816's 24-bit cycles: a 6502 behind it would see only bank 0.
        registry.add_finisher([](BuildContext &ctx) -> std::string {
            if (ctx.machine.find<Oo2Bridge>() && ctx.machine.cpu() != "w65c816s")
                return ctx.origin + ": northbridge oo2: wants 'cpu w65c816s' (the OO-2's CPU)";
            // The Console card's revision 2 takes the bus by the OO-2's CPU card's arbiter, which a 65816's cycles run.
            if (const ConsoleCard *c = ctx.machine.find<ConsoleCard>(); c && c->revision() == 2 &&
                                                                        ctx.machine.cpu() != "w65c816s")
                return ctx.origin + ": console rev=2: wants 'cpu w65c816s' (its grant is the OO-2's CPU card's)";
            // North bridge revision 6 builds with the kit's DMA, revision 4, or none; dma rev=5 is the dual-816
            // card's and checks for revision 6 when its line is made (ooe-6502 issue 112).
            // CPU 1's line is the dual-816 card's: only behind revision 6 or 7 (ooe-6502 issues 113 and 165).
            if (const int at = ctx.machine.cpu1_line(); at)
                if (const Oo2Bridge *b = ctx.machine.find<Oo2Bridge>(); !b || !b->dual())
                    return ctx.origin + ":" + std::to_string(at) +
                           ": cpu w65c816s name=cpu1: wants 'northbridge oo2 rev=6' or 'rev=7' (the dual-816 card's)";
            return {};
        });
        // Disk II PROMs need the card.
        registry.add_finisher([](BuildContext &ctx) -> std::string {
            if ((!ctx.options.disk2_boot.empty() || !ctx.options.disk2_sequencer.empty()) &&
                !ctx.machine.find<Disk2Card>())
                return ctx.origin + ": Disk II PROMs, but no disk2 line for the card";
            return {};
        });
        // What the system flash kept through a power cycle (Machine::system_flash()), then the owner's Apple IIe
        // ROMs over it.
        registry.add_finisher([](BuildContext &ctx) -> std::string {
            const std::vector<uint8_t> &kept = ctx.options.kept_flash;
            if (kept.empty())
                return {};
            const SystemFlash system = ctx.machine.system_flash();
            if (!system.rom || system.rom->size() < kept.size())
                return ctx.origin + ": the kept flash needs " + system.where + " of at least " +
                       std::to_string(kept.size()) + " bytes";
            for (size_t i = 0; i < kept.size(); ++i)
                system.rom->poke(static_cast<uint32_t>(i), kept[i]);
            return {};
        });
        // The owner's Apple IIe ROMs, in the system flash's images and sets.
        registry.add_finisher(
            [](BuildContext &ctx) -> std::string { return load_apple(ctx.machine, ctx.options, ctx.origin); });
    }
} // namespace ooe::emu
