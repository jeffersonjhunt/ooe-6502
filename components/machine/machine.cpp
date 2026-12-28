/**
 * @file machine.cpp
 * @brief Machine description parser and builder.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "machine.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>

#include "emu_log.h"
#include "oo2_bridge.h"

/// The clock proof's switch, test-only (the owner's, 2026-12-01: run once, never a tier): master ticks for the
/// `cpu` domain of every backplane machine (one with `northbridge backplane`), in place of its file's; the Apple-1's,
/// Eater's and every other machine's clock is left as its file has it. 0 (the default) changes nothing. Only the
/// test harness sets it (harness.h, from EMU_TEST_CPU_TICKS: 40 is 7.16 MHz, 28 is 10.23 MHz); no app does.
extern "C" uint64_t ooe_emu_test_cpu_ticks;
uint64_t ooe_emu_test_cpu_ticks = 0;

namespace ooe::emu
{
    namespace
    {
        const char *TAG = "machine";

        /// Hex, optionally `$`-prefixed, at most 5 digits (A0-A19).
        bool parse_addr(const std::string &s, uint32_t &out)
        {
            const std::string digits = (!s.empty() && s[0] == '$') ? s.substr(1) : s;
            if (digits.empty() || digits.size() > 6) // A0-A23
                return false;
            char *end = nullptr;
            const unsigned long v = std::strtoul(digits.c_str(), &end, 16);
            if (*end != '\0')
                return false;
            out = static_cast<uint32_t>(v);
            return true;
        }

        bool parse_range(const std::string &s, uint32_t &first, uint32_t &last)
        {
            const size_t dash = s.find('-');
            return dash != std::string::npos && parse_addr(s.substr(0, dash), first) &&
                   parse_addr(s.substr(dash + 1), last) && first <= last;
        }

        /// A whole number, decimal, nonzero, that fits 64 bits.
        bool parse_count(const std::string &s, uint64_t &out)
        {
            if (s.empty() || s.size() > 20 || s.find_first_not_of("0123456789") != std::string::npos)
                return false;
            errno = 0;
            const unsigned long long v = std::strtoull(s.c_str(), nullptr, 10);
            if (errno == ERANGE || v == 0)
                return false;
            out = v;
            return true;
        }

        /// "N" or "N/D": a rate in Hz (hz=), or long=L/P's long cycle and period.
        bool parse_ratio(const std::string &s, uint64_t &num, uint64_t &den)
        {
            const size_t slash = s.find('/');
            den = 1;
            if (slash == std::string::npos)
                return parse_count(s, num);
            return parse_count(s.substr(0, slash), num) && parse_count(s.substr(slash + 1), den);
        }

        std::string strip_comment(const std::string &line)
        {
            const size_t hash = line.find('#');
            return hash == std::string::npos ? line : line.substr(0, hash);
        }

    } // namespace

    std::unique_ptr<Machine> Machine::build(const std::string &text, const std::string &origin,
                                            const MachineOptions &options, std::string &error)
    {
        const DeviceRegistry &registry = DeviceRegistry::instance();
        std::unique_ptr<Machine> m(new Machine(options.bridge));
        BuildContext ctx{*m, m->bus_, options, origin, options.image_dir};
        bool rom_overridden = false;
        int lineno = 0;
        std::istringstream lines(text);
        std::string line;

        int clock_lines = 0, ticks_line = 0, master_line = 0; // the clock lines: any, the first in ticks, master's
        int cpu_line = 0; // the `cpu` line's number (CPU 0's)
        auto fail = [&](const std::string &what) {
            error = origin + ":" + std::to_string(lineno) + ": " + what;
            return nullptr;
        };
        auto fail_at = [&](int at, const std::string &what) {
            error = origin + ":" + std::to_string(at) + ": " + what;
            return nullptr;
        };
        // The domains a file may name: master, the CPU's, and those the registered devices ask for.
        std::vector<std::string> domains = registry.domains();
        domains.insert(domains.begin(), {"master", "cpu"});
        const auto known_domain = [&](const std::string &name) {
            return std::find(domains.begin(), domains.end(), name) != domains.end();
        };

        while (std::getline(lines, line))
        {
            ++lineno;
            std::istringstream words(strip_comment(line));
            std::vector<std::string> w{std::istream_iterator<std::string>(words), std::istream_iterator<std::string>()};
            if (w.empty())
                continue;

            const std::string &type = w[0];
            if (type == "cpu")
            {
                if ((w.size() == 3 || w.size() == 4) && w[2] == "name=cpu1") // the dual-816 card's CPU 1, after CPU 0's
                {
                    if (w[1] != "w65c816s" || m->cpu_ != "w65c816s" || !cpu_line || m->cpu1_line_)
                        return fail("cpu w65c816s name=cpu1: want it once, after 'cpu w65c816s' (CPU 0's)");
                    if (w.size() == 4 && w[3] != "lock=card" && w[3] != "lock=address")
                        return fail("cpu w65c816s name=cpu1: want lock=address (the card's rule, by bytes: the "
                                    "default) or lock=card (the first rule)");
                    m->cpu1_lock_by_address_ = !(w.size() == 4 && w[3] == "lock=card");
                    m->cpu1_line_ = lineno;
                    m->cpu1_ = options.cpu1; // fitted only with the switch on
                    continue;
                }
                if (w.size() != 2 || std::find(CPU_TYPES.begin(), CPU_TYPES.end(), w[1]) == CPU_TYPES.end())
                    return fail("cpu: want nmos6502, w65c02s or w65c816s");
                if (m->cpu1_line_)
                    return fail("cpu: CPU 0's line goes before CPU 1's");
                m->cpu_ = w[1];
                cpu_line = lineno;
                continue;
            }
            if (type == "clock")
            {
                const std::string want = "clock: want 'clock NAME ticks=N [long=L/P]' or 'clock NAME hz=N[/D]'";
                if (w.size() < 3)
                    return fail(want);
                const std::string &name = w[1];
                if (!known_domain(name))
                {
                    std::string list;
                    for (size_t i = 0; i < domains.size(); ++i)
                        list += (i == 0 ? "" : i + 1 == domains.size() ? " or " : ", ") + domains[i];
                    return fail("clock: unknown domain '" + name + "' (want " + list + ")");
                }
                if ((name == "master" && master_line) || m->clocks_.count(name))
                    return fail("clock " + name + ": given twice");
                std::string ticks, hz, long_cycle;
                for (size_t i = 2; i < w.size(); ++i)
                {
                    const size_t eq = w[i].find('=');
                    const std::string key = eq == std::string::npos ? w[i] : w[i].substr(0, eq);
                    std::string *slot = key == "ticks" ? &ticks : key == "hz" ? &hz : key == "long" ? &long_cycle : nullptr;
                    if (!slot || eq == std::string::npos || !slot->empty() || eq + 1 == w[i].size())
                        return fail(want + ", not '" + w[i] + "'");
                    *slot = w[i].substr(eq + 1);
                }
                ++clock_lines;
                if (name == "master")
                {
                    timebase::Rational rate;
                    if (hz.empty() || !ticks.empty() || !long_cycle.empty() || !parse_ratio(hz, rate.num, rate.den))
                        return fail("clock master: want 'clock master hz=N/D'");
                    if (rate != timebase::MASTER_HZ)
                        return fail("clock master: the emulator's master tick is " +
                                    std::to_string(timebase::MASTER_HZ.num) + "/" +
                                    std::to_string(timebase::MASTER_HZ.den) + " Hz, not " + hz);
                    master_line = lineno;
                    continue;
                }
                if (ticks.empty() == hz.empty() || (!long_cycle.empty() && ticks.empty()))
                    return fail(want);
                std::optional<timebase::ClockDomain> domain;
                if (!ticks.empty())
                {
                    uint64_t n = 0, long_ticks = 0, period = 0;
                    if (!parse_count(ticks, n) ||
                        (!long_cycle.empty() &&
                         (long_cycle.find('/') == std::string::npos || !parse_ratio(long_cycle, long_ticks, period))))
                        return fail("clock " + name + ": ticks= wants a whole number of master ticks, long= L/P (every "
                                    "Pth cycle L ticks)");
                    domain = long_cycle.empty() ? timebase::ClockDomain::locked(n)
                                                : timebase::ClockDomain::patterned(n, period, long_ticks);
                    if (!ticks_line)
                        ticks_line = lineno;
                }
                else
                {
                    timebase::Rational rate;
                    if (!parse_ratio(hz, rate.num, rate.den))
                        return fail("clock " + name + ": hz= wants a rate in Hz, N or N/D");
                    domain = timebase::ClockDomain::rational(rate);
                }
                if (!domain)
                    return fail("clock " + name + ": not a clock the master tick can count (faster than it, or too "
                                                  "fine a fraction of it)");
                m->clocks_.emplace(name, *domain);
                continue;
            }

            if (type == "speeds")
            {
                const std::string want = "speeds: want 'speeds ENTRY...', each native, max or a rate in whole Hz "
                                         "(1-4294967294), native among them";
                if (!m->speeds_.empty())
                    return fail("speeds: given twice");
                if (w.size() < 2)
                    return fail(want);
                for (size_t i = 1; i < w.size(); ++i)
                {
                    uint32_t entry = 0;
                    if (w[i] == "native")
                        entry = SPEED_NATIVE;
                    else if (w[i] == "max")
                        entry = SPEED_MAX;
                    else if (uint64_t hz = 0; parse_count(w[i], hz) && hz < SPEED_NATIVE)
                        entry = static_cast<uint32_t>(hz);
                    else
                        return fail(want + ", not '" + w[i] + "'");
                    if (std::find(m->speeds_.begin(), m->speeds_.end(), entry) != m->speeds_.end())
                        return fail("speeds: '" + w[i] + "' given twice");
                    m->speeds_.push_back(entry);
                }
                if (std::find(m->speeds_.begin(), m->speeds_.end(), SPEED_NATIVE) == m->speeds_.end())
                    return fail("speeds: no 'native' (the machine's own clock, where a front end starts)");
                continue;
            }

            const DeviceType *dt = registry.find(type);
            if (!dt)
                return fail("unknown type '" + type + "' (want " + registry.keyword_list("cpu, clock, speeds") + ")");
            const auto one_too_many = [&] {
                return dt->unique && std::any_of(m->instances_.begin(), m->instances_.end(),
                                                 [&](const DeviceInstance &i) { return i.type == type; });
            };
            DeviceLine args;
            args.type = type;

            if (dt->line == DeviceType::Line::Words)
            {
                args.words.assign(w.begin() + 1, w.end());
                if (one_too_many())
                    return fail(type + ": only one per machine");
            }
            else if (dt->line == DeviceType::Line::Pins)
            {
                for (size_t i = 1; i < w.size(); ++i)
                {
                    const size_t eq = w[i].find('=');
                    if (eq == std::string::npos)
                        return fail(type + ": options are key=value, not '" + w[i] + "'");
                    args.opts[w[i].substr(0, eq)] = w[i].substr(eq + 1);
                }
                args.name = args.opts["name"];
                args.opts.erase("name");
                if (!args.name.empty() && m->named_peripherals_.count(args.name))
                    return fail("name '" + args.name + "' is already used");
                if (one_too_many())
                    return fail(type + ": only one per machine");
            }
            else
            {
                Mapping &map = args.map;
                if (w.size() < 2 || !parse_range(w[1], map.first, map.last))
                    return fail(type + ": want a range like 8000-FFFF");
                if (map.last >= PHYSICAL_SPACE)
                    return fail(type + ": range is outside A0-A23");
                for (size_t i = 2; i < w.size(); ++i)
                {
                    const std::string &arg = w[i];
                    const size_t eq = arg.find('=');
                    const std::string key = eq == std::string::npos ? arg : arg.substr(0, eq);
                    if (arg == "irq")
                        map.irq_wired = true;
                    else if (arg == "topram")
                    {
                        if (type != "ram")
                            return fail("topram: only a ram line answers /TOPRAM (the RAM card's part under the "
                                        "top megabyte)");
                        map.topram = true;
                    }
                    else if (arg == "drq")
                        map.drq = Dreq::Wired; // the card pulls /DREQ; its module, from its I/O block, names it
                    else if (eq == std::string::npos)
                    {
                        if (!args.image.empty())
                            return fail("unexpected '" + arg + "'");
                        args.image = arg;
                    }
                    else if (key == "wait")
                    {
                        const std::string n = arg.substr(eq + 1);
                        if (n.empty() || n.size() > 2 || n.find_first_not_of("0123456789") != std::string::npos ||
                            std::stoul(n) > 15)
                            return fail("wait: want 0-15 wait states");
                        map.wait = static_cast<uint8_t>(std::stoul(n));
                        args.waited = true;
                    }
                    else if (key == "space")
                    {
                        const std::string s = arg.substr(eq + 1);
                        if (s == "memory")
                            args.space = Space::Memory;
                        else if (s == "flash")
                            args.space = Space::Flash;
                        else if (s == "io")
                            args.space = Space::Io;
                        else if (s == "rom")
                            args.space = Space::Rom;
                        else
                            return fail("space: want memory, flash, io or rom");
                    }
                    else if (key == "name")
                        args.name = arg.substr(eq + 1);
                    else if (key == "module")
                    {
                        uint32_t id = 0;
                        if (!parse_addr(arg.substr(eq + 1), id) || id > 0xF)
                            return fail("module: want a hex ID 0-F");
                        map.module = static_cast<uint8_t>(id);
                    }
                    else if (std::any_of(dt->options.begin(), dt->options.end(),
                                         [&](const auto &o) { return o.first == key; }))
                        args.options.emplace_back(key, arg.substr(eq + 1));
                    else if (const std::string why = registry.foreign_option(key); !why.empty())
                        return fail(why);
                    else
                        return fail("unknown option '" + key + "'");
                }
                if (!args.name.empty() && m->named_.count(args.name))
                    return fail("name '" + args.name + "' is already used");
                if (args.space == Space::Flash && map.last > ADDRESS_20)
                    return fail(type + ": the flash is 00000-FFFFF (memory F00000-FFFFFF)");
                if (args.space == Space::Io)
                {
                    // The bridge's geometry: the OO-1's hole of 128-byte blocks, or the OO-2's 64 KB of 4 KB ones.
                    const IoSpace &io = m->bus_.io_space();
                    const bool hole = io.block == 0x80;
                    if (map.last >= io.size)
                        return fail(type + (hole ? ": the I/O hole is 000-7FF" : ": the I/O region is 0000-FFFF"));
                    if (map.first / io.block != map.last / io.block) // a card matches one module ID
                        return fail(type + ": " + w[1] +
                                    (hole ? " crosses a module's 128-byte block" : " crosses a module's 4 KB block"));
                    if (map.module == NO_MODULE)
                        map.module = static_cast<uint8_t>(map.first / io.block);
                }
                if (args.space == Space::Rom)
                {
                    if (!m->bus_.rom_space())
                        return fail("space=rom: the CPU card's flash, behind 'northbridge oo2' (a line above this "
                                    "one)");
                    if (map.last >= ROM_SPACE)
                        return fail(type + ": the rom space is 000000-1FFFFF (the CPU card's 2 MB flash)");
                }
                if (map.topram && (args.space != Space::Memory || map.last < TOP_MEGABYTE))
                    return fail("topram: the line must be memory reaching the top megabyte (F00000-FFFFFF)");
                if (map.drq == Dreq::Wired && map.module == NO_MODULE) // wired, but no CARD could ever name it
                    return fail("drq: the card needs a module ID (space=io, or module=) for a DMA channel's CARD "
                                "to name it");
                if (dt->takes_image)
                {
                    if (!rom_overridden && !options.rom_override.empty())
                    {
                        args.image = options.rom_override;
                        rom_overridden = true;
                    }
                    else
                        args.image = ctx.image_path(args.image); // the kit's, beside its machine file
                }
                else if (!args.image.empty())
                    return fail(type + " takes no image");
                if (one_too_many())
                    return fail(type + ": only one per machine");
            }

            std::string why;
            Built built = dt->make(ctx, args, why);
            if (!built.device && !built.peripheral)
                return fail(why);
            if (dt->fitted && !dt->fitted(options)) // an optional card switched off: its slot stays empty
                continue;
            DeviceInstance inst{type, lineno, built.device.get(), built.peripheral.get(), {}};
            if (built.device && dt->line == DeviceType::Line::Mapped)
            {
                args.map.device = built.device.get();
                args.map.first = bus_address(args.space, args.map.first);
                args.map.last = bus_address(args.space, args.map.last);
                inst.map = args.map;
                if (args.map_now)
                    m->bus_.map(args.map);
            }
            if (built.device)
            {
                if (!args.name.empty())
                {
                    if (m->named_.count(args.name))
                        return fail("name '" + args.name + "' is already used");
                    m->named_[args.name] = built.device.get();
                }
                m->devices_.push_back(std::move(built.device));
            }
            else
            {
                if (!args.name.empty())
                    m->named_peripherals_[args.name] = built.peripheral.get();
                m->peripherals_.push_back(std::move(built.peripheral));
            }
            m->instances_.push_back(inst);
        }

        if (m->devices_.empty())
        {
            error = origin + ": describes no devices";
            return nullptr;
        }
        // The clocks: a device's default for a file with none (the north bridge's OO-1 clocks, deprecated), else
        // what the lines give, whole, with every domain a device needs.
        bool defaulted = false; // a device that has default clocks: the clock proof's switch moves its cpu
        for (const DeviceInstance &inst : m->instances_)
            if (const DeviceType *dt = registry.find(inst.type); dt->default_clocks)
            {
                if (!clock_lines)
                    dt->default_clocks(m->clocks_);
                defaulted = true;
            }
        if (clock_lines)
        {
            if (!m->clocks_.count("cpu"))
            {
                error = origin + ": clock: no 'clock cpu' line (the CPU's clock)";
                return nullptr;
            }
            if (ticks_line && !master_line)
                return fail_at(ticks_line, "clock: ticks= counts in the master tick: state it, 'clock master hz=" +
                                               std::to_string(timebase::MASTER_HZ.num) + "/" +
                                               std::to_string(timebase::MASTER_HZ.den) + "'");
            for (const DeviceInstance &inst : m->instances_)
                for (const auto &[need, why] : registry.find(inst.type)->clocks)
                    if (!m->clocks_.count(need))
                        return fail_at(inst.line, inst.type + ": needs 'clock " + need + "' (" + why + ")");
        }
        if (ooe_emu_test_cpu_ticks && m->clocks_.count("cpu") && defaulted) // the clock proof's switch
            m->clocks_.insert_or_assign("cpu", *timebase::ClockDomain::locked(ooe_emu_test_cpu_ticks));
        // Each device joined to the others it works with, in the file's order; then the steps no one line owns.
        for (DeviceInstance &inst : m->instances_)
            if (const DeviceType *dt = registry.find(inst.type); dt->wire)
                if (std::string why = dt->wire(ctx, inst); !why.empty())
                {
                    error = why;
                    return nullptr;
                }
        for (const auto &step : registry.finishers())
            if (std::string why = step(ctx); !why.empty())
            {
                error = why;
                return nullptr;
            }
        if (!options.rom_override.empty() && !rom_overridden)
        {
            error = origin + ": has no rom line for " + options.rom_override + " to replace";
            return nullptr;
        }
        // The CPU's clock domains on the bus's timeline (B-3a): the file's `cpu` (without clock lines, the
        // timeline's own 35 ticks, as own_cpu_hz() says), and Apple II mode's `apple` while the bridge fixes it.
        if (const timebase::ClockDomain *cpu = m->clock("cpu"))
            m->bus_.set_cpu_domains(*cpu, m->clock("apple") ? std::optional(*m->clock("apple")) : std::nullopt);
        // Each device takes its own clocks from the machine's.
        for (DeviceInstance &inst : m->instances_)
            if (const DeviceType *dt = registry.find(inst.type); dt->bind)
                dt->bind(ctx, inst);
        EMU_LOGI(TAG, "%s: %zu devices", origin.c_str(), m->devices_.size());
        return m;
    }

    std::unique_ptr<Machine> Machine::load(const std::string &path, const MachineOptions &options,
                                           std::string &error)
    {
        std::ifstream in(path);
        if (!in)
        {
            error = path + ": cannot open";
            return nullptr;
        }
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!options.image_dir.empty())
            return build(text, path, options, error);
        // The kit's images beside its file (BuildContext::image_path()).
        MachineOptions beside = options;
        const size_t slash = path.find_last_of('/');
        beside.image_dir = slash == std::string::npos ? "." : path.substr(0, slash + 1 == 1 ? 1 : slash);
        return build(text, path, beside, error);
    }

    Device *Machine::find(const std::string &name) const
    {
        const auto it = named_.find(name);
        return it == named_.end() ? nullptr : it->second;
    }

    SystemFlash Machine::system_flash() const
    {
        SystemFlash f;
        if (find<Oo2Bridge>())
        {
            for (const Mapping &map : bus_.mappings()) // the CPU card's flash: the space=rom line
                if (space_of(map.first) == Space::Rom)
                    f.rom = dynamic_cast<Rom *>(map.device);
            f.kept = f.rom ? f.rom->size() : 0;
            f.images_at = 4 * 0x10000;
            f.sets_at = 5 * 0x10000;
            f.where = "the flash";
            return f;
        }
        f.rom = dynamic_cast<Rom *>(find("rom_a"));
        f.kept = f.rom && f.rom->size() >= MachineOptions::FLASH_USER_BYTES ? MachineOptions::FLASH_USER_BYTES : 0;
        return f;
    }
} // namespace ooe::emu
