/**
 * @file main.cpp
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief Apple-1 emulator on the host terminal.
 * @version 0.5.0
 * @date 2026-10-19
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 *   emulator [--machine FILE] [--clock HZ] [--log FILE] [-v]
 *            [--load FILE[@ADDR]]... [--symbols FILE]... [--trace FILE]
 *            [--break ADDR]... [--halt] [--screen FILE]
 *            [--apple-rom [N=]FILE[,FILE]]... [--apple-chars [N=]FILE]...
 *            [--disk2-rom BOOT,SEQUENCER] [--disk FILE] [--sd FILE] [--lpt FILE]
 *            [--until TEXT]... [--exit-on TEXT]... [--cycles N] [--timeout SECONDS] [--end-on-eof]
 *            [--screen-text FILE] [--ooap] [--cpu1] [--no-muldiv] [rom]
 *
 * The machine defaults to the built-in Apple-1 (machines/apple1.machine);
 * `rom` replaces its first ROM image (default ./ibasic.rom); without it, a machine file's images are found
 * beside the file first (a kit: `--machine oo1/1.0/backplane.machine` needs no ROM). The terminal
 * talks to what the description names `terminal` (a 6821 keyboard and
 * display, or a 6551 serial line; else a serial card's COM1), `lcd` and `keyboard` (console.h). The
 * CPU model is
 * the description's `cpu` line. --clock sets the emulated clock (default
 * 1 MHz, real time for an Apple-1); --clock 0 runs as fast as the host can.
 *
 * Logging is off unless --log is given: stdout and stderr are the Apple-1's
 * screen, and a stray warning in the middle of BASIC output is worse than
 * none. --log writes Info and above; -v adds Debug (per-key).
 *
 * Bring-up (Phase 5):
 * - --load puts an image on the bus before reset, past ROM's write
 *   protection: Intel HEX if it ends in .hex or .ihx, else raw at @ADDR.
 * - --symbols reads an ld65 -Ln label file for the debugger.
 * - --trace writes every bus cycle in the bus spy's format
 *   (docs/BUS_TRACE.md), from the reset sequence on.
 * - --break sets a breakpoint (hex or label); --halt starts at the
 *   debugger's prompt, like the console's system key at Step/Halt.
 * - Ctrl-] stops a running machine into the debugger ('h' for commands).
 * - --screen writes the video card's last frame (if the machine has one,
 *   the OO-1's or the OO-2's) to FILE as a PPM on the way out; --screen-text
 *   the OO-2's text layer, its characters and each cell's code and
 *   attribute (headless.h).
 *
 * Headless (headless.h, the README's "Running headless"): --until ends the
 * run when COM1 prints TEXT (status 0), --exit-on when it prints one that
 * means failure (status 3), --cycles and --timeout at a limit, --end-on-eof
 * when stdin has ended and its keys are taken; a limit or any other end
 * with an --until unmet is status 254. The debugger gains key, type, mouse
 * (the USB card), wait, until, screen and text.
 * - `vram` at the debugger's prompt shows and writes the video
 *   card's own memory (hw/video-rev2.md), which the CPU reaches only
 *   through the aperture's slots.
 * - --apple-rom writes the owner's Apple IIe ROM into ROM A's image N (one
 *   16 KB file, or the CD and EF halves, in one option or two; N a digit
 *   0-3 and '=', image 0 without), and --apple-chars N= its character set
 *   (one each); C806R at the monitor enters Apple II mode with the first
 *   good image. Only a leading digit and '=' are N=: dir/x=y.rom is a path.
 * - --disk2-rom gives the Disk II card the owner's two PROMs (the 16-sector
 *   boot ROM and the sequencer, 256 bytes each), and --disk puts a .woz,
 *   .dsk, .do or .po in drive 1; the IIe boots it. What is written to the
 *   disk stays in memory: the file is not changed.
 * - --sd puts a card image (whole 512-byte sectors) in the mass storage
 *   card's slot. Unlike a disk, it is written through: the machine's writes
 *   change the file, as they would a real card. A file that can't be
 *   written is a write-protected card.
 * - --lpt puts a printer on the serial card's parallel port (OODOS's LST:),
 *   each byte it takes appended to FILE as it comes; without it the port
 *   has none (SLCT low).
 * - --ooap fits the OO-2's OO-AP, the optional math card: a machine file's
 *   `ooap` line (kit oo2/0.15's at module 5). Without it the line is read
 *   and its module left empty (the owner, 2026-12-06: off by default).
 * - --cpu1 fits the dual-816 card's CPU 1: a machine file's second `cpu`
 *   line (`cpu w65c816s name=cpu1`, behind `northbridge oo2 rev=6`), and
 *   both CPUs run, cycle by cycle (cpu_pair.h). Without it
 *   the socket is empty (oo-2's D4; off by default, Q3). The debugger's
 *   `cpu 0|1` selects the CPU it shows and steps, its prompt naming it, and
 *   --trace's lines name their CPU (ooe-6502 issue 114).
 * - --no-muldiv switches off the north bridge revision 7's multiplier and
 *   divider: a machine file's `northbridge oo2 rev=7` is then revision 6
 *   exactly (ID $D6, the unit's block reading $FF). On by default
 *   (ooe-6502 issue 165).
 */

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include <signal.h>

#include "apple1.h"
#include "backplane_bridge.h"
#include "bus_trace.h"
#include "console.h"
#include "cpu6502.h"
#include "debugger.h"
#include "debugger816.h"
#include "disk2_card.h"
#include "dp_video.h"
#include "emu_log.h"
#include "emulator.h"
#include "headless.h"
#include "joystick_ports.h"
#include "loader.h"
#include "machine.h"
#include "oo2_bridge.h"
#include "sd_card.h"
#include "serial_card.h"
#include "symbols.h"
#include "terminal.h"
#include "usb_card.h"
#include "video_card.h"

namespace
{
    const char *TAG = "main";

    // Raw mode keeps ISIG, so Ctrl-C arrives as SIGINT rather than as a
    // 0x03 byte. It ends run(), so the keyboard's destructor restores the
    // terminal on the way out; so do SIGTERM, SIGHUP, SIGQUIT (Ctrl-\) and
    // SIGPIPE, whose default actions would leave it raw. Installed without
    // SA_RESTART, so that it also interrupts a read blocked at the
    // debugger's prompt. Ctrl-C during a debugger command (a long step)
    // only ends the command. Ctrl-Z is the Terminal's (terminal.h).
    ooe::emu::RunSignals run_signals;

    void request_quit(int sig)
    {
        if (sig == SIGINT && run_signals.in_command)
            run_signals.interrupt = 1;
        else
            run_signals.quit = 1;
    }

    void on_signal(int sig)
    {
        struct sigaction sa{};
        sa.sa_handler = request_quit;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0;
        sigaction(sig, &sa, nullptr);
    }

    /// An exception nobody catches, or one thrown where it can't be: no
    /// destructor runs, so put the terminal back here.
    [[noreturn]] void on_terminate()
    {
        ooe::emu::Terminal::restore();
        std::fputs("emulator: terminated\n", stderr);
        std::abort();
    }

    int usage(const std::string &why = "")
    {
        if (!why.empty())
            std::fprintf(stderr, "emulator: %s\n", why.c_str());
        std::fprintf(stderr, "usage: emulator [--machine FILE] [--clock HZ] [--log FILE] [-v]\n"
                             "                [--load FILE[@ADDR]]... [--symbols FILE]... [--trace FILE]\n"
                             "                [--break ADDR]... [--halt] [--screen FILE]\n"
                             "                [--apple-rom [N=]FILE[,FILE]]... [--apple-chars [N=]FILE]...\n"
                             "                [--disk2-rom BOOT,SEQUENCER] [--disk FILE] [--sd FILE] [--lpt FILE]\n"
                             "                [--until TEXT]... [--exit-on TEXT]... [--cycles N] [--timeout SECONDS]\n"
                             "                [--end-on-eof] [--screen-text FILE] [--ooap] [--cpu1] [--no-muldiv]\n"
                             "                [rom]\n");
        return 2;
    }

    bool ends_with(const std::string &s, const char *suffix)
    {
        const std::string x = suffix;
        return s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0;
    }

    /// --load FILE[@ADDR]: Intel HEX by extension, else raw at ADDR.
    bool load(ooe::emu::Bus &bus, const std::string &spec, std::string &error)
    {
        const size_t at = spec.rfind('@');
        const std::string path = spec.substr(0, at);
        if (ends_with(path, ".hex") || ends_with(path, ".ihx"))
        {
            if (at != std::string::npos)
            {
                error = spec + ": a HEX file carries its own addresses; drop the @ADDR";
                return false;
            }
            return ooe::emu::load_hex(bus, path, error) >= 0;
        }
        const std::string hex = at == std::string::npos ? "" : spec.substr(at + 1);
        if (hex.empty() || hex.size() > 4 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        {
            error = spec + ": a raw image needs a hex load address, FILE@ADDR";
            return false;
        }
        const auto addr = static_cast<uint16_t>(std::strtoul(hex.c_str(), nullptr, 16));
        if (ooe::emu::load_image(bus, path, addr) < 0)
        {
            error = path + ": cannot read it, or it does not fit at $" + spec.substr(at + 1);
            return false;
        }
        return true;
    }

    struct Settings
    {
        const char *trace_path{nullptr};
        const char *screen_path{nullptr};
        const char *screen_text_path{nullptr};
        ooe::emu::Headless::Options headless;
        std::vector<std::string> loads, symbol_files, breaks;
        uint32_t clock_hz{1'000'000};
        bool start_halted{false};
    };

    /// The debugger's headless commands (headless.h): the USB card's input, a wait in machine time, until COM1
    /// prints a text, and the screen. Either CPU's debugger.
    template <typename Debug>
    void add_headless_commands(Debug &debugger, ooe::emu::Machine &machine, ooe::emu::Headless &headless,
                               ooe::emu::Terminal &terminal)
    {
        using namespace ooe::emu;
        using Args = std::vector<std::string>;
        if (machine.find<UsbCard>())
        {
            debugger.add_command("key", "   key [down|up] SPEC...  USB keys: press and release each MOD+...+KEY (ctrl+c, $29)\n",
                                 [&headless](const Args &args) { return headless.key(args); });
            debugger.add_line_command("type", "   type TEXT           type TEXT on the USB keyboard (\\r Return, \\e Esc, \\xHH)\n",
                                      [&headless](const std::string &text) { return headless.type(text); });
            debugger.add_command("mouse", "   mouse ...           USB mouse: move DX DY, to X Y, down|up|click [B], wheel N\n",
                                 [&headless](const Args &args) { return headless.mouse(args); });
        }
        debugger.add_command("wait", "   wait MS             run MS milliseconds of machine time, then stop here\n",
                             [&headless, &debugger, &terminal](const Args &args) {
                                 std::string reply;
                                 if (!headless.wait(args, reply))
                                     return reply;
                                 terminal.hold_input(true); // the script's next lines are for the prompt
                                 return debugger.command("r");
                             });
        debugger.add_line_command("until", "   until TEXT          run until COM1 prints TEXT, then stop here\n",
                                  [&headless, &debugger, &terminal](const std::string &text) {
                                      std::string reply;
                                      if (!headless.until(text, reply))
                                          return reply;
                                      terminal.hold_input(true);
                                      return debugger.command("r");
                                  });
        const VideoCard *video = machine.find<VideoCard>();
        const DpVideo *dp = machine.find<DpVideo>();
        if (video || dp)
            debugger.add_command("screen", "   screen FILE         write the video card's last frame to FILE (PPM)\n",
                                 [video, dp](const Args &args) -> std::string {
                                     if (args.size() != 1)
                                         return "screen FILE: the last frame, as a PPM\n";
                                     const bool ok = video ? write_ppm(*video, args[0])
                                                           : write_frame_ppm(dp->frame(), dp->frame_width(),
                                                                             dp->frame_height(), args[0]);
                                     return ok ? "wrote " + args[0] + "\n" : "cannot write " + args[0] + "\n";
                                 });
        if (dp)
            debugger.add_command("text", "   text [FILE]         the text layer: show it, or write it and its cells to FILE\n",
                                 [dp](const Args &args) -> std::string {
                                     if (args.size() > 1)
                                         return "text [FILE]: the screen's text layer\n";
                                     std::string error;
                                     const std::string text = screen_text(*dp, error);
                                     if (text.empty())
                                         return "no text: " + error + "\n";
                                     if (args.empty()) // the heading and the characters, not the cells
                                         return text.substr(0, text.find("cells,"));
                                     std::FILE *f = std::fopen(args[0].c_str(), "wb");
                                     const bool ok = f && std::fwrite(text.data(), 1, text.size(), f) == text.size();
                                     if (f && std::fclose(f) != 0)
                                         return "cannot write " + args[0] + "\n";
                                     return ok ? "wrote " + args[0] + "\n" : "cannot write " + args[0] + "\n";
                                 });
    }

    /// The run loop's check after each slice (BasicEmulator::on_slice()): end the run, or stop at the prompt.
    template <typename Cpu, typename Debug>
    std::function<bool()> headless_slice(ooe::emu::Headless &headless, Cpu &cpu, Debug &debugger,
                                         ooe::emu::Terminal &terminal)
    {
        return [&headless, &cpu, &debugger, &terminal] {
            const ooe::emu::Headless::Next next = headless.poll(cpu.cycles(), terminal.input_done());
            if (next == ooe::emu::Headless::Next::End)
                return false;
            if (next == ooe::emu::Headless::Next::Halt && !debugger.halted())
                terminal.write("\n" + debugger.halt(headless.halt_reason()));
            if (debugger.halted()) // by that, or a breakpoint, Ctrl-], the panel: stdin is the prompt's again
            {
                headless.cancel_stop();
                terminal.hold_input(false);
            }
            return true;
        };
    }

    /// --screen and --screen-text, on the way out. @return 1 if one couldn't be written, else 0
    int write_screens(ooe::emu::Machine &machine, const Settings &settings)
    {
        using namespace ooe::emu;
        int rc = 0;
        const VideoCard *video = machine.find<VideoCard>();
        const DpVideo *dp = machine.find<DpVideo>();
        if (settings.screen_path)
        {
            const bool ok = video ? write_ppm(*video, settings.screen_path)
                                  : dp && write_frame_ppm(dp->frame(), dp->frame_width(), dp->frame_height(),
                                                          settings.screen_path);
            if (!ok)
            {
                std::fprintf(stderr, "emulator: --screen %s: %s\n", settings.screen_path,
                             video || dp ? "cannot write it" : "the machine has no video card");
                rc = 1;
            }
        }
        if (settings.screen_text_path)
        {
            std::string error = "the machine has no OO-2 video card (dpvideo)";
            const std::string text = dp ? screen_text(*dp, error) : "";
            std::FILE *f = text.empty() ? nullptr : std::fopen(settings.screen_text_path, "wb");
            bool ok = f && std::fwrite(text.data(), 1, text.size(), f) == text.size();
            if (f && std::fclose(f) != 0)
                ok = false;
            if (!ok)
            {
                std::fprintf(stderr, "emulator: --screen-text %s: %s\n", settings.screen_text_path,
                             text.empty() ? error.c_str() : "cannot write it");
                rc = 1;
            }
        }
        return rc;
    }

    /**
     * @brief A 65816 machine (the OO-2's), on the same run loop (Emulator816) with the 65816's debugger
     * (Debugger816): --break at a 24-bit address or label, --halt, Ctrl-], the trace and the Console card.
     */
    int run816(ooe::emu::Machine &machine, ooe::emu::Console &console, const Settings &settings,
               const ooe::emu::Symbols &symbols)
    {
        using namespace ooe::emu;
        Cpu65816 cpu(machine.bus());
        CycleTee observers;
        std::FILE *trace_file = nullptr;
        std::unique_ptr<BusTrace> trace;
        if (settings.trace_path)
        {
            trace_file = std::fopen(settings.trace_path, "w");
            if (!trace_file)
            {
                std::fprintf(stderr, "emulator: cannot write trace %s\n", settings.trace_path);
                return 1;
            }
            std::setvbuf(trace_file, nullptr, _IOFBF, 1 << 20);
            trace = std::make_unique<BusTrace>(trace_file, machine.bus(), "cpu " + machine.cpu());
            observers.add(trace.get());
        }
        if (ConsoleCard *card = machine.find<ConsoleCard>())
            observers.add(card);
        if (!observers.empty())
            cpu.set_observer(&observers);
        std::unique_ptr<CpuPair> pair; // the dual-816 card's CPU 1, fitted (--cpu1 and the file's line)
        if (machine.cpu1())
        {
            if (trace)
                trace->set_cpu1(true); // each line names its CPU
            pair = std::make_unique<CpuPair>(cpu, machine.bus());
            pair->set_lock_by_address(machine.cpu1_lock_by_address()); // the file's lock=address
            if (!observers.empty())
                pair->set_observer(&observers);
        }

        Debugger816 debugger(cpu, machine.bus(), symbols, trace.get());
        if (const Oo2Bridge *bridge = machine.find<Oo2Bridge>())
            debugger.add_view("rtc", "   rtc                 the real-time clock: time, RTCCTL, the DS3231's registers\n",
                              [bridge] { return bridge->clock().describe_clock(); });
        if (JoystickPorts *joy = machine.find<JoystickPorts>())
            debugger.add_command("joy", "   joy [1|2 STATE]     the joysticks: show, or hold one (u d l r f, uf, - for none)\n",
                                 [joy](const std::vector<std::string> &args) { return joy->command(args); });
        int rc = 0;
        for (const std::string &b : settings.breaks)
        {
            uint32_t addr = 0;
            if (debugger.parse_address(b, addr))
                debugger.add_breakpoint(addr);
            else
            {
                std::fprintf(stderr, "emulator: --break %s: not a 24-bit hex address, BB:AAAA or a known label\n",
                             b.c_str());
                rc = 1;
            }
        }
        if (rc == 0)
        {
            machine.bus().set_cpu_rate(settings.clock_hz);
            Terminal terminal(console);
            Emulator816 emulator(cpu, machine.bus(), terminal, debugger, settings.clock_hz, machine.find<ConsoleCard>());
            emulator.set_pair(pair.get());
            emulator.set_bridge(machine.find<Oo2Bridge>());
            emulator.on_clock_change([&machine](uint32_t hz) { machine.bus().set_cpu_rate(hz); });
            Headless headless(settings.headless, machine.bus(), machine.find<UsbCard>());
            add_headless_commands(debugger, machine, headless, terminal);
            terminal.on_output([&headless](uint8_t b) { headless.output(b); });
            emulator.on_slice(headless_slice(headless, cpu, debugger, terminal));
            for (const int sig : {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGPIPE})
                on_signal(sig);
            machine.bus().reset();
            cpu.reset();
            if (pair)
                pair->reset(); // CPU 1 held in reset until RUN1
            EMU_LOGI(TAG, "%s from $%02X:%04X at %u Hz", machine.cpu().c_str(), cpu.regs().pbr, cpu.regs().pc,
                     settings.clock_hz);
            if (settings.start_halted)
                terminal.write(debugger.halt("--halt"));
            emulator.run(run_signals);
            EMU_LOGI(TAG, "exiting");
            rc = headless.status();
            if (write_screens(machine, settings))
                rc = 1;
        }
        cpu.set_observer(nullptr);
        if (trace_file)
            std::fclose(trace_file);
        return rc;
    }

    /// Everything after the machine is built. Errors are reported before
    /// the terminal goes raw, so they are readable and nothing needs restoring.
    int run(ooe::emu::Machine &machine, ooe::emu::Console &console, const Settings &settings)
    {
        using namespace ooe::emu;
        std::string error;
        for (const std::string &spec : settings.loads)
        {
            if (!load(machine.bus(), spec, error))
            {
                std::fprintf(stderr, "emulator: %s\n", error.c_str());
                return 1;
            }
        }
        Symbols symbols;
        for (const std::string &path : settings.symbol_files)
        {
            if (!symbols.load(path, error))
            {
                std::fprintf(stderr, "emulator: %s\n", error.c_str());
                return 1;
            }
        }

        if (machine.cpu() == "w65c816s") // the OO-2's: the same loop, the 65816's debugger
            return run816(machine, console, settings, symbols);
        const auto model = machine.cpu() == "w65c02s" ? Cpu6502::Model::W65C02S : Cpu6502::Model::Nmos6502;
        Cpu6502 cpu(machine.bus(), model);

        CycleTee observers; // the trace and the Console card both watch the bus
        std::FILE *trace_file = nullptr;
        std::unique_ptr<BusTrace> trace;
        if (settings.trace_path)
        {
            trace_file = std::fopen(settings.trace_path, "w");
            if (!trace_file)
            {
                std::fprintf(stderr, "emulator: cannot write trace %s\n", settings.trace_path);
                return 1;
            }
            std::setvbuf(trace_file, nullptr, _IOFBF, 1 << 20);
            trace = std::make_unique<BusTrace>(trace_file, machine.bus(), "cpu " + machine.cpu());
            observers.add(trace.get());
        }
        if (ConsoleCard *card = machine.find<ConsoleCard>())
            observers.add(card);
        if (!observers.empty())
            cpu.set_observer(&observers);

        Debugger debugger(cpu, machine.bus(), symbols, trace.get());
        if (const BackplaneBridge *bridge = machine.find<BackplaneBridge>())
            debugger.add_view("rtc", "   rtc                 the real-time clock: time, RTCCTL, the DS3231's registers\n",
                              [bridge] { return bridge->describe_clock(); });
        if (JoystickPorts *joy = machine.find<JoystickPorts>())
            debugger.add_command("joy", "   joy [1|2 STATE]     the joysticks: show, or hold one (u d l r f, uf, - for none)\n",
                                 [joy](const std::vector<std::string> &args) { return joy->command(args); });
        if (VideoCard *video = machine.find<VideoCard>())
            debugger.add_command("vram", "   vram ADDR [N]       card memory (the video card's): show N bytes, or ADDR = BYTE... to write\n",
                                 [video](const std::vector<std::string> &args) { return video->command(args); });
        int rc = 0;
        for (const std::string &b : settings.breaks)
        {
            uint16_t addr = 0;
            if (debugger.parse_address(b, addr))
                debugger.add_breakpoint(addr);
            else
            {
                std::fprintf(stderr, "emulator: --break %s: not a hex address or a known label\n", b.c_str());
                rc = 1;
            }
        }

        if (rc == 0)
        {
            machine.bus().set_cpu_rate(settings.clock_hz); // the CPU's domain: the cards keep real time on the tick
            Terminal terminal(console);
            Emulator emulator(cpu, machine.bus(), terminal, debugger, settings.clock_hz, machine.find<ConsoleCard>());
            emulator.on_clock_change([&machine](uint32_t hz) { machine.bus().set_cpu_rate(hz); });
            Headless headless(settings.headless, machine.bus(), machine.find<UsbCard>());
            add_headless_commands(debugger, machine, headless, terminal);
            terminal.on_output([&headless](uint8_t b) { headless.output(b); });
            emulator.on_slice(headless_slice(headless, cpu, debugger, terminal));

            for (const int sig : {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGPIPE})
                on_signal(sig);

            machine.bus().reset();
            cpu.reset();
            EMU_LOGI(TAG, "%s from $%04X at %u Hz", machine.cpu().c_str(), cpu.regs().pc, settings.clock_hz);
            if (settings.start_halted)
                terminal.write(debugger.halt("--halt"));
            emulator.run(run_signals);
            EMU_LOGI(TAG, "exiting");
            rc = headless.status();
            if (write_screens(machine, settings))
                rc = 1;
        }

        cpu.set_observer(nullptr);
        if (trace_file)
            std::fclose(trace_file);
        return rc;
    }
} // namespace

int main(int argc, char *argv[])
{
    using namespace ooe::emu;

    MachineOptions options;
    {
        auto device = std::make_shared<std::random_device>(); // the random number chip's bytes: the host's
        options.rng_source = [device] { return static_cast<uint8_t>((*device)()); };
    }
    const char *disk_path = nullptr;
    const char *sd_path = nullptr;
    const char *lpt_path = nullptr;
    const char *machine_path = nullptr;
    const char *log_path = nullptr;
    Settings settings;
    bool verbose = false;
    // Strict: an option's value must be there and not be the next option,
    // and one that takes a single value may not be given twice.
    std::vector<std::string> given;
    for (int i = 1; i < argc; ++i)
    {
        const std::string opt = argv[i];
        const bool repeatable = opt == "--load" || opt == "--symbols" || opt == "--break" || opt == "--apple-rom" ||
                                opt == "--apple-chars" || opt == "--until" || opt == "--exit-on";
        static const char *const WITH_VALUE[] = {"--log",       "--machine",     "--clock",       "--load",
                                                 "--symbols",   "--trace",       "--break",       "--screen",
                                                 "--apple-rom", "--apple-chars", "--disk2-rom",   "--disk",
                                                 "--sd",        "--lpt",         "--until",       "--exit-on",
                                                 "--cycles",    "--timeout",     "--screen-text"};
        const bool takes_value = std::any_of(std::begin(WITH_VALUE), std::end(WITH_VALUE),
                                             [&](const char *o) { return opt == o; });
        if (opt[0] != '-' || takes_value)
        {
            const std::string key = opt[0] == '-' ? opt : "rom";
            if (!repeatable && std::find(given.begin(), given.end(), key) != given.end())
                return usage(key + " given twice");
            given.push_back(key);
        }
        // A text may start with '-' (--exit-on "-ERR"): only an empty one is missing.
        const bool is_text = opt == "--until" || opt == "--exit-on";
        if (takes_value && (i + 1 >= argc || (argv[i + 1][0] == '-' && !is_text) || argv[i + 1][0] == '\0'))
            return usage(opt + " needs a value");
        if (opt == "--log")
            log_path = argv[++i];
        else if (opt == "--machine")
            machine_path = argv[++i];
        else if (opt == "--clock")
        {
            char *end = nullptr;
            const unsigned long hz = std::strtoul(argv[++i], &end, 10);
            if (*end != '\0' || hz > 100'000'000ul)
                return usage();
            settings.clock_hz = static_cast<uint32_t>(hz);
        }
        else if (opt == "--load")
            settings.loads.emplace_back(argv[++i]);
        else if (opt == "--symbols")
            settings.symbol_files.emplace_back(argv[++i]);
        else if (opt == "--trace")
            settings.trace_path = argv[++i];
        else if (opt == "--break")
            settings.breaks.emplace_back(argv[++i]);
        else if (opt == "--halt")
            settings.start_halted = true;
        else if (opt == "--screen")
            settings.screen_path = argv[++i];
        else if (opt == "--screen-text")
            settings.screen_text_path = argv[++i];
        else if (opt == "--until" || opt == "--exit-on")
        {
            std::string text, error;
            if (!unescape(argv[++i], text, error))
                return usage(opt + " " + argv[i] + ": " + error);
            (opt == "--until" ? settings.headless.until : settings.headless.exit_on).push_back(text);
        }
        else if (opt == "--cycles")
        {
            char *end = nullptr;
            const unsigned long long n = std::strtoull(argv[++i], &end, 10);
            if (*end != '\0' || n == 0 || argv[i][0] == '-')
                return usage("--cycles N: a count of CPU cycles, 1 or more");
            settings.headless.cycles = n;
        }
        else if (opt == "--timeout")
        {
            char *end = nullptr;
            const double secs = std::strtod(argv[++i], &end);
            if (*end != '\0' || !(secs > 0) || secs > 1e9)
                return usage("--timeout SECONDS: more than 0");
            settings.headless.timeout = secs;
        }
        else if (opt == "--end-on-eof")
            settings.headless.end_on_eof = true;
        else if (opt == "--ooap")
            options.ooap = true; // the OO-AP fitted: off by default
        else if (opt == "--cpu1")
            options.cpu1 = true; // the dual-816 card's CPU 1 fitted: off by default
        else if (opt == "--no-muldiv")
            options.muldiv = false; // revision 7's multiplier and divider off: revision 6 exactly
        else if (opt == "--apple-rom" || opt == "--apple-chars")
        {
            std::string list = argv[++i];
            unsigned image = 0;
            if (list.size() >= 2 && list[1] == '=' && std::isdigit(static_cast<unsigned char>(list[0])))
            {
                image = static_cast<unsigned>(list[0] - '0');
                if (image > 3)
                    return usage(opt + " " + list.substr(0, 2) + ": the images are 0-3");
                list.erase(0, 2);
                if (list.empty())
                    return usage(opt + " " + std::to_string(image) + "= needs a file");
            }
            if (opt == "--apple-chars")
            {
                if (!options.apple_charsets[image].empty())
                    return usage("--apple-chars " + std::to_string(image) + "= given twice");
                options.apple_charsets[image] = list;
            }
            else
                for (size_t at = 0; at <= list.size();)
                {
                    const size_t comma = std::min(list.find(',', at), list.size());
                    options.apple_roms[image].push_back(list.substr(at, comma - at));
                    at = comma + 1;
                }
        }
        else if (opt == "--disk2-rom")
        {
            const std::string pair = argv[++i];
            const size_t comma = pair.find(',');
            if (comma == std::string::npos)
                return usage();
            options.disk2_boot = pair.substr(0, comma);
            options.disk2_sequencer = pair.substr(comma + 1);
        }
        else if (opt == "--disk")
            disk_path = argv[++i];
        else if (opt == "--sd")
            sd_path = argv[++i];
        else if (opt == "--lpt")
            lpt_path = argv[++i];
        else if (opt == "-v")
            verbose = true;
        else if (opt[0] == '-')
            return usage(opt == "-" ? "" : "unknown option " + opt);
        else
            options.rom_override = argv[i];
    }

    std::FILE *log_file = nullptr;
    if (log_path)
    {
        log_file = std::fopen(log_path, "w");
        if (!log_file)
        {
            std::fprintf(stderr, "emulator: cannot open log %s\n", log_path);
            return 1;
        }
        log::set_sink(log_file);
        log::set_level(verbose ? log::Level::Debug : log::Level::Info);
    }
    else
    {
        log::set_level(log::Level::None);
    }

    int rc = 0;
    {
        // Before the terminal takes over stdin, so an error is readable and
        // there is nothing to restore.
        std::string error;
        std::unique_ptr<Machine> machine =
            machine_path ? Machine::load(machine_path, options, error)
                         : Machine::build(apple1::default_machine(), "apple1.machine (built in)", options, error);
        if (machine && disk_path)
        {
            std::ifstream in(disk_path, std::ios::binary);
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            std::unique_ptr<DiskImage> disk = in || in.eof() ? DiskImage::load(bytes, disk_path, error) : nullptr;
            if (!in && !in.eof())
                error = std::string(disk_path) + ": cannot read it";
            if (!machine->find<Disk2Card>() && disk)
                error = std::string(disk_path) + ": the machine has no Disk II card (a disk2 line)";
            if (disk && machine->find<Disk2Card>())
                machine->find<Disk2Card>()->insert(0, std::move(disk));
            else
                machine.reset();
        }
        if (machine && sd_path)
        {
            std::shared_ptr<SdMedia> card = FileMedia::open(sd_path, error);
            if (card && !machine->find<SdCard>())
                error = std::string(sd_path) + ": the machine has no SD card slot (an sd line)";
            if (card && machine->find<SdCard>())
                machine->find<SdCard>()->insert(std::move(card), false);
            else
                machine.reset();
        }
        std::shared_ptr<std::FILE> printer; // the printer's paper: closed with the machine
        if (machine && lpt_path)
        {
            if (!machine->find<SerialCard>())
                error = std::string(lpt_path) + ": the machine has no serial card (a serial line)";
            else if (std::FILE *f = std::fopen(lpt_path, "ab"))
            {
                printer.reset(f, std::fclose);
                machine->find<SerialCard>()->lpt().attach([printer](uint8_t b) {
                    std::fputc(b, printer.get());
                    std::fflush(printer.get());
                });
            }
            else
                error = std::string(lpt_path) + ": cannot open it to print to";
            if (!printer)
                machine.reset();
        }
        std::unique_ptr<Console> console = machine ? make_console(*machine, error) : nullptr;
        if (!console)
        {
            std::fprintf(stderr, "emulator: %s\n", error.c_str());
            rc = 1;
        }
        else
        {
            std::set_terminate(on_terminate);
            try
            {
                rc = run(*machine, *console, settings);
            }
            catch (const std::exception &e) // unwound: the terminal is already restored
            {
                std::fprintf(stderr, "emulator: %s\n", e.what());
                rc = 1;
            }
        }
    }

    if (log_file)
        std::fclose(log_file);
    return rc;
}
