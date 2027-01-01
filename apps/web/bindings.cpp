/**
 * @file bindings.cpp
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The WebUI's view of a Session (session.h), through embind.
 * @version 0.1.0
 * @date 2026-10-23
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * JavaScript gets one class, `Machine`, and the files built into the
 * module (CMakeLists.txt): /machines/backplane.machine (the OO-1's, in
 * oo1.mjs) or /machines/oo-2.machine (the OO-2's, in oo2.mjs), /roms/bios.rom
 * and /roms/bios.rom.lbl. The same bindings are in both.
 *
 *   const oo1 = await createOO1();
 *   const m = new oo1.Machine();
 *   if (!m.open("/machines/backplane.machine", "/roms/bios.rom", "/roms/bios.rom.lbl")) throw m.error();
 *   m.run(Math.floor(m.nativeHz() / 60));  m.takeOutput();  m.send("C680.C684\r");
 *
 * The CPU is the machine file's: cpu() is "nmos6502", "w65c02s" or
 * "w65c816s" (the OO-2's). regs() is a 6502's registers, regs816() a
 * 65816's (pc, pbr, c, x, y, s, d, dbr, p, e); each is a set at its defaults
 * on the other CPU. peekLong(addr) reads a 24-bit address as the CPU would
 * now, with no bus cycle.
 *
 * The dual-816 card's CPU 1 (ooe-6502 issue 113): setCpu1(on) before open() fits a machine file's second `cpu` line
 * (off by default, as the Session's); cycles1() is CPU 1's count, 0 with none. writePhysical(addr, byte) is
 * Session::write_physical(): a device write at A0-A23 in the memory space, which reaches the RAM, the flash's range
 * and the aperture (an aperture byte goes to the card's memory), with no bus cycle, no device catch-up, and neither the
 * boot shadow nor the private page; for putting a program in RAM, as a test does.
 *
 * CPU 1 in the page (ooe-6502 issue 114): setCpu1(on) with a machine open also sets the switch for its next power
 * cycle (Session::set_cpu1()), as the page's Settings does; cpu1Socket() says whether the machine file has CPU 1's line,
 * cpu1Fitted() and cpu1Started() whether it is fitted and out of reset; regs816Cpu(cpu) is either CPU's registers
 * (regs816()'s for 0), cpuState(cpu) 0 running, 1 in WAI, 2 in STP, 3 held in reset or not fitted; stepCpu(cpu) is the
 * debugger's step of either CPU (Session::step_cpu(): with the card halted, CONT's instructions until that CPU has made
 * one), its why as run()'s. A trace row's flags have bit 6 (64) for a cycle of CPU 1's.
 *
 * The emulator's own fetch breakpoints (Session 0.13.0, ooe-6502 issue 127, as the Mac app's C API 0.14.0 has them):
 * addBreakpoint(addr) arms one at a 24-bit PBR:PC for either CPU, removeBreakpoint(addr) and clearBreakpoints() disarm,
 * and breakpointHit() is -1, or, halted at one, the CPU that fetched there in bits 24 and up and its PBR:PC below. A
 * match halts the Console card as its own compare would (STATUS's hit, LADDR, LDATA, LSTAT), where the card can't see
 * the fetch: on the dual-816 card's north bridge (kit oo2/0.16 on) with MONSEL 0 the CPU card's RAM and flash cycles
 * never reach the backplane, as on the real card. False (none armed) on a 6502 machine or one with no Console card.
 *
 * speeds() is the toolbar's list, in the machine's order: its file's `speeds` line, else the default (1,020,484,
 * "native", "max"); each entry a clock in Hz, "native" or "max", as the page's Clock is.
 *
 * open() first: every other call needs an open machine. Everything is
 * plain numbers and strings, so it can sit behind the UI's
 * MachinePort as a WebSocket bridge will. Cycles are doubles (exact to
 * 2^53, centuries at 7 MHz). Strings are bytes, Latin-1 both ways
 * (-sEMBIND_STD_STRING_IS_UTF8=0), as a serial line is.
 *
 * Bulk reads are views into the Machine's own buffers, valid until the
 * next call that fills them (or until memory grows), so a frame copies
 * nothing it does not use:
 *
 * - lights(): Float32Array(32): A0-A19, D0-D7, then SYNC, RWB, VPB, RDY;
 *   on a 65816 machine Float32Array(37), A20-A23 after those, then the
 *   TOPRAM lamp (the Console card's revision 2; 0 on revision 1).
 * - trace(max): Uint32Array(4 per row, oldest first): cycle low 32 bits,
 *   cycle high bits, A0-A23 | module << 24, CPU address | data << 16 |
 *   flags << 24 (1 write, 2 SYNC, 4 VPB); on a 65816 machine 5 per row,
 *   the CPU address's bank (A16-A23) the fifth, so the four read as ever.
 * - videoFrame(): Uint8Array(videoWidth() x videoHeight() x 4): the video
 *   card's last finished frame, R G B A per pixel, row by row; empty
 *   without a card. A new one each frame (videoFrames() counts them), so
 *   copy it before running on. Its size is 640 x 480 but for the OO-2's card
 *   in another screen mode (800 x 600, oo-2 issue 17): read it with each
 *   frame.
 *   Either card's: the OO-1's video card or the OO-2's (the device
 *   protocol's). videoCtrl() and videoSplash() are that card's CTRL and
 *   SPLASH registers (bit 0: the display on, the splash playing), read with
 *   no bus cycle; 0 without a card.
 *
 * The video card's own memory (hw/video-rev2.md), the debugger's
 * `vram`: the OO-1's card's 2 MB, or the OO-2's protocol card's 8 MB
 * (DpCard::memory()). vramSize() is its bytes, 0 without a card; vramPeek(addr) and vramPoke(addr, byte) take a 24-bit card address,
 * with no bus cycle and the port untouched ($FF past what is fitted, where
 * writes are ignored).
 *
 * screenText() is the OO-2's video card's text, read-only, for the page's
 * tests: its first text layer that is on, a line a row with its trailing
 * spaces cut, each ending in '\n', characters outside $20-$7E as '.', as
 * the test API's Rig::screen_text() gives it (100 x 37 at 800 x 600). Empty
 * without the OO-2's card, with the display off, in Apple II mode, or with
 * no text layer showing. screenCells() is the same layer's cells, read-only,
 * for the same tests: its columns and rows, a byte each, then a character and
 * its attribute a cell, a row at a time (what a selection changes).
 *
 * setClock(hz) is the clock the caller runs the CPU at (0 for flat out),
 * so the video card keeps 60 frames a second at any speed.
 *
 * The USB card's host side (usb_card.h): usbKey(usage, down) with HID usage
 * codes (queued at the keyboard's 8 ms polling pace), usbMouseTo(x, y) (the host's pointer: absolute mode's position, in its MAXX/MAXY, or relative mode's move from the last point), usbMouseMove(dx, dy),
 * usbMouseButtons(bits), usbMouseWheel(steps); usbQueued() is how many key changes wait
 * (a paste typing), usbDropKeys() stops it. Without a card they do nothing.
 *
 * The serial card's joysticks (joystick_ports.h): hasJoysticks() if the
 * machine has the ports; setJoystick(n, bits) says what stick n (0 or 1)
 * has pressed, bit 0 up, 1 down, 2 left, 3 right, 4 fire, held through
 * power cycles; joystick(n) reads it back. The OO-2's gamepads (the USB card's
 * revision 2): hasPads(); setPad(n, bits) says what pad n (0-3) has pressed,
 * plugging it in by that number (bit 0 up, 1 down, 2 left, 3 right, 4 A, 5 B,
 * 6 X, 7 Y, 8 L, 9 R, 10 Select, 11 Start), held through power cycles;
 * unplugPad(n); pad(n) reads it back.
 *
 * Apple II mode: loadCartridge(rom, chars, boot, sequencer) writes the
 * owner's IIe ROM (16 KB, $C000-$FFFF) and character ROM (4 or 8 KB, or ""
 * for none) into ROM A's image 0 and set 0 (the name is older: it was the
 * cartridge, ROM B, until B5), and plugs in the Disk II card's two PROMs
 * (256 bytes each, or ""), as with the power off (a power cycle); all ""
 * takes them out, erasing image 0 and set 0; image 0 and set 0 are erased
 * and written only when the ROM's or the characters' bytes differ from the
 * last ones written (the PROMs alone, or the same bytes, keep what they
 * hold: Session::set_cartridge). ROM A's blocks 0-5 then keep
 * what they hold through power cycles, as flash does (Session), until the
 * page goes (on an OO-2, the whole flash, its IIe pages 4 and 5 included). The bytes go to the module's own memory file system and no
 * further, a new file for each, so one that is refused leaves the files
 * the PROMs load from (at the next power cycle) as they were, and the
 * flash as it was. appleMode() is the north bridge's MODE; appleSwitches() packs
 * the IIe's soft switches (APPLE_* below), or -1 without the backplane's
 * bridge. peekIo(offset) reads I/O space ($000-$FFF, the cards' registers;
 * $0000-$FFFF on a 65816 machine, the OO-2's $F80000-$F8FFFF) with no bus
 * cycle in either mode.
 *
 * A 65816's 24-bit addresses, for the debugger: physicalLong(addr) is what
 * A0-A23 carry for a read of it now (Session::physical_long()); resolveLong(text)
 * a label or 24-bit hex ("FF1234", "$FF1234", "FF:1234") to its address, or -1.
 *
 * The Disk II's drives (0 and 1): insertDisk(drive, bytes, name) takes a
 * .woz, .dsk, .do or .po file's bytes (name only breaks a tie); ejectDisk;
 * diskInfo(drive) is -1 for none, else bit 0 changed, bit 1 write-protected,
 * bits 4-5 the format (0 WOZ, 1 DOS order, 2 ProDOS order); diskWrites(drive)
 * counts writes, so a copy kept elsewhere can tell it is behind;
 * saveDisk(drive, "woz" | "dsk" | "po") is the file, or "" with error();
 * setWriteProtect(drive, on). diskStatus() is -1 without the card, else bit
 * 0 motor on, 1 spinning, 2 drive 2 selected, 3 Q6, 4 Q7, 8-15 the data
 * register, 16-19 the phases; diskQuarter(drive) is that drive's head, in
 * quarter tracks (0-159).
 *
 * The SD card's slot (sd_card.h): hasSd() if the machine has the card;
 * insertSd(bytes, name) puts a card image (a Uint8Array, whole 512-byte sectors) in, held
 * in memory, or false with error() (one of a sector or more takes the old
 * card out first, so two are never held at once); ejectSd(); sdInfo() is -1 for an empty
 * slot, else bit 0 written to since it went in or was last saved, bit 1
 * write-protected; sdSectors(); sdSave() is a copy of the image (a Uint8Array, null for none), and counts
 * as saved once the copy is made; setSdWriteProtect(on) is the card's switch; sdStatus() is -1
 * without the card, else its STATUS register; sdCommands() counts the
 * commands it has started (a light: one between two frames is activity).
 *
 * The sound card's 6510 (sound_card.h): soundCpu() is its registers, state
 * (0 running, 2 jammed), cycles, port (ddr, port), CIA 1's timer A
 * (timer, latch, timerOn) and the card's frame (frame: $DE03, frameEn:
 * $DE04 as bits 0-1, raster: the line), or has: false without the card. Its registers
 * at $C500 are peekIo's. soundVoice(chip, voice) is that voice's envelope:
 * bits 0-7 the level, 8-9 the phase (0 attack, 1 decay/sustain, 2
 * release), bit 10 held at 0; -1 without the card.
 *
 * Its sound: setAudioRate(rate) makes it at `rate` samples a second (0:
 * none), kept across power cycles; takeAudio() is what was made since the
 * last call, left and right interleaved, as a Float32Array view into the
 * module's memory (copy it before the next call).
 *
 * The real-time clock, the north bridge's DS3231 (backplane_bridge.h):
 * setRtc(ms) sets it from the host's clock, milliseconds since 1970 on the
 * local wall clock (JavaScript's Date less its time-zone offset), the
 * fraction as far into the chip's second, and the bridge reads it at once; the chip keeps it through power cycles.
 * syncRtc(ms), the same clock, keeps it with the host's (Session::sync_rtc()). rtc() is
 * a Uint8Array(35) view: 0-6 SEC-YEAR as the bridge last read them,
 * 7 RTCCTL, 8 RTCREG, 9 RTCDATA, 10 1 while a SET is pending (it reads
 * 0 in RTCCTL), then from 16 the DS3231's registers
 * $00-$12; empty without a bridge (the backplane's, or the OO-2's, whose
 * clock is revision 4's model inside it). timebase() is the north
 * bridge's, read with no latch taken: a Uint8Array(7) of TBCTL, MS0-MS3
 * and MSSL-MSSH; empty without the bridge. random() likewise, its random
 * source, taking no byte: a Uint8Array(2) of RNGST and RNGCNT.
 *
 * A `.sid` tune: loadSid(bytes, song) starts it on the card (song 0: its
 * start song; false, with error(), if it is not one or there is no card),
 * sidSong(song) another song of it, stopSid() stops and forgets it.
 * sidInfo() is the tune (has: false for none): name, author, released,
 * songs, song, rsid, ntsc, mos8580, and warnings, one a line, for what the
 * card can't give it. soundRunning() is whether the card's 6510 runs.
 */

#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "session.h"

namespace
{
    using namespace ooe::emu;
    using emscripten::val;

    /// appleSwitches()'s bits; the annunciators AN0-AN3 are bits 20-23.
    enum : unsigned
    {
        APPLE_TEXT = 1u << 0,
        APPLE_MIXED = 1u << 1,
        APPLE_PAGE2 = 1u << 2,
        APPLE_HIRES = 1u << 3,
        APPLE_COL80 = 1u << 4,
        APPLE_STORE80 = 1u << 5,
        APPLE_ALTCHAR = 1u << 6,
        APPLE_DHIRES = 1u << 7,
        APPLE_RAMRD = 1u << 8,
        APPLE_RAMWRT = 1u << 9,
        APPLE_ALTZP = 1u << 10,
        APPLE_INTCXROM = 1u << 11,
        APPLE_SLOTC3ROM = 1u << 12,
        APPLE_INTC8ROM = 1u << 13,
        APPLE_LC_BANK2 = 1u << 14,
        APPLE_LC_READ = 1u << 15,
        APPLE_LC_WRITE = 1u << 16,
        APPLE_IOUDIS = 1u << 17,
        APPLE_AN_SHIFT = 20,
    };

    constexpr size_t LIGHT_COUNT = ConsoleCard::ADDRESS_LIGHTS + ConsoleCard::DATA_LIGHTS + 4;

    struct Regs
    {
        unsigned pc, a, x, y, s, p;
    };

    /// A 65816's: C is A and B, the bank registers PBR and DBR, the direct page D, E the emulation flag.
    struct Regs816
    {
        unsigned pc, pbr, c, x, y, s, d, dbr, p;
        bool e;
    };

    struct SoundDevice
    {
        bool has{false};
        unsigned tune{0}, music{0}, stream0{0}, stream1{0};
        double store_free{0}, store{0};
        bool boot{false}, beep{false};
        std::string voices;
        unsigned notes{0}, image{0};
    };
    struct SidInfo
    {
        bool has{false};
        std::string name, author, released, warnings; ///< warnings: one a line
        unsigned songs{0}, song{0};
        bool rsid{false}, ntsc{false}, mos8580{false};
    };

    struct SoundCpu
    {
        bool has;
        unsigned pc, a, x, y, s, p, state;
        double cycles;
        unsigned ddr, port, timer, latch;
        bool timer_on;
        unsigned frame, frame_en, raster; ///< $DE03 FRAME, $DE04 FRAMEEN, the raster line
    };

    /// `Machine` in JavaScript (ooe::emu::Machine is the description).
    class WebMachine
    {
    public:
        bool open(const std::string &machine, const std::string &rom, const std::string &symbols)
        {
            error_.clear();
            Session::Config config{machine, rom, symbols};
            // The random number chip's bytes from the browser: Emscripten's random_device reads its
            // /dev/urandom, which is crypto.getRandomValues in a page.
            auto device = std::make_shared<std::random_device>();
            config.rng_source = [device] { return static_cast<uint8_t>((*device)()); };
            config.cpu1 = cpu1_;
            session_ = Session::create(config, error_);
            return session_ != nullptr;
        }
        bool is_open() const { return session_ != nullptr; }
        void set_cpu1(bool on)
        {
            cpu1_ = on;
            if (session_)
                session_->set_cpu1(on); // at its next power cycle
        }
        bool cpu1_socket() const { return session_->cpu1_socket(); }
        bool cpu1_fitted() const { return session_->cpu1_fitted(); }
        bool cpu1_started() const { return session_->cpu1_started(); }
        Regs816 regs816_cpu(unsigned cpu) const
        {
            const Registers816 &r = session_->regs816(cpu);
            return Regs816{r.pc, r.pbr, r.a, r.x, r.y, r.s, r.d, r.dbr, r.p, r.e};
        }
        bool add_breakpoint(uint32_t addr) { return session_ && session_->add_breakpoint(addr & 0xffffffu); }
        bool remove_breakpoint(uint32_t addr) { return session_ && session_->remove_breakpoint(addr & 0xffffffu); }
        void clear_breakpoints()
        {
            if (session_)
                session_->clear_breakpoints();
        }
        double breakpoint_hit() const
        {
            unsigned cpu = 0;
            uint32_t addr = 0;
            if (!session_ || !session_->breakpoint_hit(cpu, addr))
                return -1;
            return static_cast<double>(cpu) * 0x1000000 + (addr & 0xffffffu);
        }
        unsigned cpu_state(unsigned cpu) const
        {
            if (cpu == 1 && !session_->cpu1_started())
                return 3;
            return session_->stopped(cpu) ? 2u : session_->waiting(cpu) ? 1u : 0u;
        }
        int step_cpu(unsigned cpu)
        {
            const Session::RunResult r = session_->step_cpu(cpu);
            last_cycles_ = static_cast<double>(r.cycles);
            return static_cast<int>(r.why);
        }
        double cycles1() const { return static_cast<double>(session_->cycles(1)); }
        void write_physical(unsigned addr, unsigned data)
        {
            session_->write_physical(addr & 0xFFFFFF, static_cast<uint8_t>(data));
        }
        const std::string &error() const { return error_; }

        /// @return why it stopped: 0 budget, 1 halted, 2 STP
        int run(double budget)
        {
            const Session::RunResult r = session_->run(static_cast<uint64_t>(budget));
            last_cycles_ = static_cast<double>(r.cycles);
            return static_cast<int>(r.why);
        }
        double last_cycles() const { return last_cycles_; }
        bool power_cycle()
        {
            error_.clear();
            return session_->power_cycle(error_);
        }

        bool has_card() const { return session_->has_card(); }
        void set_switches(unsigned swr) { session_->set_switches(swr); }
        void set_panel(bool halt, bool bus_cycle) { session_->set_panel(halt, bus_cycle); }
        void set_lock(bool locked) { session_->set_lock(locked); }
        void press(unsigned keys) { session_->press(static_cast<uint8_t>(keys)); }
        void start() { session_->start(); }
        unsigned card_read(unsigned offset) const { return session_->card_read(static_cast<uint8_t>(offset)); }
        void card_write(unsigned offset, unsigned data)
        {
            session_->card_write(static_cast<uint8_t>(offset), static_cast<uint8_t>(data));
        }

        void send(const std::string &bytes) { session_->send(bytes); }
        void send_break() { session_->send_break(); }
        std::string take_output() { return session_->take_output(); }

        std::string cpu() const { return session_->cpu(); }
        Regs regs() const
        {
            const Registers &r = session_->regs();
            return Regs{r.pc, r.a, r.x, r.y, r.s, r.p};
        }
        Regs816 regs816() const
        {
            const Registers816 &r = session_->regs816();
            return Regs816{r.pc, r.pbr, r.a, r.x, r.y, r.s, r.d, r.dbr, r.p, r.e};
        }
        unsigned peek_long(unsigned addr) const { return session_->peek_long(addr & 0xFFFFFF); }
        double cycles() const { return static_cast<double>(session_->cycles()); }
        bool halted() const { return session_->halted(); }
        bool stopped() const { return session_->stopped(); }
        bool irq() { return session_->irq(); }
        unsigned peek(unsigned addr) const { return session_->peek(static_cast<uint16_t>(addr)); }
        unsigned peek_physical(unsigned addr) const { return session_->peek_physical(addr); }
        unsigned physical(unsigned addr) const { return session_->physical(static_cast<uint16_t>(addr)); }
        unsigned physical_long(unsigned addr) const { return session_->physical_long(addr & 0xFFFFFF); }
        /// @return the address, or -1 if `text` is neither a label nor 24-bit hex
        int resolve_long(const std::string &text) const
        {
            uint32_t addr = 0;
            return session_->resolve_long(text, addr) ? static_cast<int>(addr) : -1;
        }
        /// @return the address, or -1 if `text` is neither a label nor hex
        int resolve(const std::string &text) const
        {
            uint16_t addr = 0;
            return session_->resolve(text, addr) ? addr : -1;
        }

        val lights()
        {
            const ConsoleCard::Lights l = session_->lights();
            size_t i = 0;
            for (float a : l.addr)
                lights_[i++] = a;
            for (float d : l.data)
                lights_[i++] = d;
            lights_[i++] = l.sync;
            lights_[i++] = l.rwb;
            lights_[i++] = l.vpb;
            lights_[i++] = l.rdy;
            // A20-A23 and TOPRAM after the 32 the OO-1 has, on a 65816 machine only: the OO-1's view stays 32 long.
            if (!wide())
                return val(emscripten::typed_memory_view(LIGHT_COUNT, lights_.data()));
            for (float a : l.addr_top)
                lights_[i++] = a;
            lights_[i++] = l.topram;
            return val(emscripten::typed_memory_view(lights_.size(), lights_.data()));
        }
        void set_lights(bool on) { session_->set_lights(on); }
        // The screen is either card's: the OO-1's video card or the OO-2's (Session::video_frame()).
        bool has_video() const { return session_->has_video(); }
        double video_frames() const { return static_cast<double>(session_->video_frames()); }
        unsigned video_width() const { return session_->video_width(); }
        unsigned video_height() const { return session_->video_height(); }
        val video_frame() const
        {
            const uint32_t *f = session_->video_frame();
            const size_t bytes = f ? size_t{session_->video_width()} * session_->video_height() * 4 : 0;
            return val(emscripten::typed_memory_view(bytes, f ? reinterpret_cast<const uint8_t *>(f) : nullptr));
        }
        /// The video card's CTRL and SPLASH, the OO-1's card's or the OO-2's: 0 without one.
        unsigned video_ctrl() const { return video_reg(VideoCard::CTRL, DpVideo::CTRL); }
        unsigned video_splash() const { return video_reg(VideoCard::SPLASH, DpVideo::SPLASH); }
        /// The OO-1's card's memory, or the OO-2's protocol card's (DpCard::memory(), 8 MB).
        double vram_size() const
        {
            if (session_->video())
                return VideoCard::MEMORY_SIZE;
            const DpVideo *d = session_->dp_video();
            return d ? static_cast<double>(d->memory_size()) : 0;
        }
        unsigned vram_peek(unsigned addr) const
        {
            addr &= 0xFFFFFF;
            if (const VideoCard *v = session_->video())
                return v->card_peek(addr);
            const DpVideo *d = session_->dp_video();
            return d && addr < d->memory_size() ? d->memory()[addr] : 0xFF;
        }
        /// The OO-2's video card's text, as the test API's Rig::screen_text() reads it (test_api.cpp's
        /// dp_screen_text()): the first text layer that is on, its MAP handle read from the card's memory, the
        /// scrolls applied. Reads only: nothing on the card or the bus moves.
        std::string screen_text() const
        {
            const std::string cells = screen_cells();
            if (cells.size() < 2)
                return {};
            const unsigned cols = static_cast<uint8_t>(cells[0]), rows = static_cast<uint8_t>(cells[1]);
            std::string out;
            for (unsigned r = 0; r < rows; ++r)
            {
                std::string line;
                for (unsigned c = 0; c < cols; ++c)
                {
                    const uint8_t ch = static_cast<uint8_t>(cells[2 + (r * cols + c) * 2]);
                    line += ch >= 0x20 && ch < 0x7F ? static_cast<char>(ch) : '.';
                }
                line.erase(line.find_last_not_of(' ') + 1);
                out += line + '\n';
            }
            return out;
        }
        /// The same layer's cells as screen_text() finds them, a character and its attribute each, for the page's
        /// tests (what a selection or a colour changes, which the text alone doesn't show; and no cursor's blink,
        /// which is the card's drawing, not its memory): the columns and the rows, a byte each, then the cells, a row
        /// at a time, the scrolls applied. Empty where screen_text() is. Reads only.
        std::string screen_cells() const
        {
            const DpVideo *v = session_->dp_video();
            if (!v || v->apple_mode() || !(v->peek(DpVideo::CTRL) & DpVideo::DISPLAY))
                return {};
            for (unsigned n = 0; n < 2; ++n)
            {
                const uint32_t layer = n ? DpVideo::LAYER1 : DpVideo::LAYER0;
                const uint8_t type = v->peek(layer + DpVideo::CONFIG) & 0x07;
                if (!(v->peek(DpVideo::CTRL) & (n ? DpVideo::LAYER1_ON : DpVideo::LAYER0_ON)) ||
                    (type != DpVideo::TEXT80 && type != DpVideo::TEXT40))
                    continue;
                auto reg16 = [&](uint32_t at) { return static_cast<unsigned>(v->peek(layer + at) | v->peek(layer + at + 1) << 8); };
                // 8 x 16 cells, as many as fit the screen mode's (80 or 40 by 30 at 640 x 480, 100 or 50 by 37 at
                // 800 x 600).
                const unsigned cols = v->mode().width / (type == DpVideo::TEXT80 ? 8 : 16), rows = v->mode().height / 16;
                const std::vector<uint8_t> map =
                    v->handle_read(static_cast<uint16_t>(reg16(DpVideo::MAP)), 0, size_t{cols} * 2 * rows);
                if (map.empty())
                    return {}; // no such handle, or too small: nothing shows
                const unsigned first = (reg16(DpVideo::VSCROLL) % (rows * 16) & 0x3FF) / 16,
                               left = (reg16(DpVideo::HSCROLL) % (cols * 8) & 0x3FF) / 8;
                std::string out{static_cast<char>(cols), static_cast<char>(rows)};
                for (unsigned r = 0; r < rows; ++r)
                    for (unsigned c = 0; c < cols; ++c)
                    {
                        const size_t at = ((first + r) % rows) * cols * 2 + ((left + c) % cols) * 2;
                        out += static_cast<char>(map[at]);
                        out += static_cast<char>(map[at + 1]);
                    }
                return out;
            }
            return {};
        }
        void vram_poke(unsigned addr, unsigned data)
        {
            addr &= 0xFFFFFF;
            if (VideoCard *v = session_->video())
                v->card_poke(addr, static_cast<uint8_t>(data));
            else if (DpVideo *d = session_->dp_video(); d && addr < d->memory_size())
                d->memory()[addr] = static_cast<uint8_t>(data);
        }
        void set_clock(double hz) { session_->set_cpu_rate(static_cast<uint32_t>(hz)); }
        /// The machine's own CPU rate in whole Hz, its file's `clock cpu` line's (Session::own_cpu_hz()): native
        /// mode's clock, which the page offers and paces by.
        double native_hz() const { return session_->own_cpu_hz(); }
        /// The clock the machine's mode fixes (Apple II mode), or 0: pace by it then.
        double fixed_hz() const { return session_->fixed_hz(); }
        /// The speeds the toolbar offers, in the machine's order (Session::speeds(): its file's `speeds` line, else
        /// 1.02 MHz, Native and Max): each a clock in Hz, "native" or "max", as the page's Clock is.
        val speeds() const
        {
            val list = val::array();
            for (const uint32_t s : session_->speeds())
                list.call<void>("push", s == Machine::SPEED_NATIVE ? val("native")
                                        : s == Machine::SPEED_MAX  ? val("max")
                                                                   : val(static_cast<double>(s)));
            return list;
        }
        /// @return false, with error(), if it does not fit; the old cartridge and the flash stay
        bool load_cartridge(const std::string &rom, const std::string &chars, const std::string &boot,
                            const std::string &sequencer)
        {
            error_.clear();
            const std::string stem = "/tmp/cartridge-" + std::to_string(++cartridges_);
            const auto file = [](const std::string &path, const std::string &bytes) {
                if (bytes.empty())
                    return std::string();
                std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
                return path;
            };
            const std::string rom_file = file(stem + "-iie.rom", rom), chars_file = file(stem + "-chars.rom", chars),
                              boot_file = file(stem + "-disk2-boot.rom", boot),
                              sequencer_file = file(stem + "-disk2-sequencer.rom", sequencer);
            std::vector<std::string> parts;
            if (!rom_file.empty())
                parts.push_back(rom_file);
            const bool ok = session_->set_cartridge(parts, chars_file, boot_file, sequencer_file, error_);
            for (const std::string &old :
                 ok ? loaded_ : std::vector<std::string>{rom_file, chars_file, boot_file, sequencer_file})
                if (!old.empty())
                    std::remove(old.c_str());
            if (ok)
                loaded_ = {rom_file, chars_file, boot_file, sequencer_file};
            return ok;
        }
        bool apple_mode() const { return session_->apple_mode(); }
        int apple_switches() const
        {
            const AppleSwitches *s = session_->apple_switches();
            if (!s)
                return -1;
            const auto bit = [](bool on, unsigned b) { return on ? b : 0u; };
            const unsigned v = bit(s->text, APPLE_TEXT) | bit(s->mixed, APPLE_MIXED) | bit(s->page2, APPLE_PAGE2) |
                               bit(s->hires, APPLE_HIRES) | bit(s->col80, APPLE_COL80) |
                               bit(s->store80, APPLE_STORE80) | bit(s->altchar, APPLE_ALTCHAR) |
                               bit(s->dhires, APPLE_DHIRES) | bit(s->ramrd, APPLE_RAMRD) |
                               bit(s->ramwrt, APPLE_RAMWRT) | bit(s->altzp, APPLE_ALTZP) |
                               bit(s->intcxrom, APPLE_INTCXROM) | bit(s->slotc3rom, APPLE_SLOTC3ROM) |
                               bit(s->intc8rom, APPLE_INTC8ROM) | bit(s->lc_bank2, APPLE_LC_BANK2) |
                               bit(s->lc_read, APPLE_LC_READ) | bit(s->lc_write, APPLE_LC_WRITE) |
                               bit(s->ioudis, APPLE_IOUDIS) | unsigned{s->an & 0x0Fu} << APPLE_AN_SHIFT;
            return static_cast<int>(v);
        }
        bool insert_disk(unsigned drive, const std::string &bytes, const std::string &name)
        {
            error_.clear();
            return session_->insert_disk(drive, std::vector<uint8_t>(bytes.begin(), bytes.end()), name, error_);
        }
        void eject_disk(unsigned drive) { session_->eject_disk(drive); }
        int disk_info(unsigned drive) const
        {
            const DiskImage *d = session_->disk(drive);
            if (!d)
                return -1;
            return (d->changed() ? 1 : 0) | (d->write_protected() ? 2 : 0) | static_cast<int>(d->format()) << 4;
        }
        double disk_writes(unsigned drive) const
        {
            const DiskImage *d = session_->disk(drive);
            return d ? d->writes() : 0;
        }
        std::string save_disk(unsigned drive, const std::string &format)
        {
            error_.clear();
            const DiskImage *d = session_->disk(drive);
            if (!d)
            {
                error_ = "no disk in drive " + std::to_string(drive + 1);
                return "";
            }
            std::vector<uint8_t> out;
            if (format == "woz")
                out = d->to_woz();
            else if (!d->to_sectors(format == "po" ? DiskImage::Format::Prodos : DiskImage::Format::Dos, out, error_))
                return "";
            return std::string(out.begin(), out.end());
        }
        void set_write_protect(unsigned drive, bool on)
        {
            if (DiskImage *d = session_->disk(drive))
                d->set_write_protected(on);
        }
        int disk_status() const
        {
            Disk2Card *c = session_->disk2();
            if (!c)
                return -1;
            const Disk2Card::Status s = c->status();
            return (s.motor ? 1 : 0) | (s.spinning ? 2 : 0) | (s.drive ? 4 : 0) | (s.q6 ? 8 : 0) | (s.q7 ? 16 : 0) |
                   s.data << 8 | (s.phases & 0xF) << 16;
        }
        unsigned disk_quarter(unsigned drive) const
        {
            Disk2Card *c = session_->disk2();
            return c ? c->status().quarter_track[drive % Disk2Card::DRIVES] : 0;
        }

        bool has_sd() const { return session_->sd() != nullptr; }
        /// `bytes` a Uint8Array: a card is megabytes, too many for a string.
        bool insert_sd(const val &bytes, const std::string &name)
        {
            error_.clear();
            if (bytes["length"].as<double>() >= SdMedia::SECTOR)
                session_->eject_sd(); // the old card's memory back first: two big ones don't fit
            return session_->insert_sd(emscripten::convertJSArrayToNumberVector<uint8_t>(bytes), name, error_);
        }
        void eject_sd() { session_->eject_sd(); }
        int sd_info() const
        {
            const MemoryMedia *m = session_->sd_image();
            if (!m)
                return -1;
            return (m->dirty() ? 1 : 0) | (m->write_protected() ? 2 : 0);
        }
        double sd_sectors() const
        {
            const SdMedia *m = session_->sd_media();
            return m ? static_cast<double>(m->sectors()) : 0;
        }
        val sd_save() const
        {
            MemoryMedia *m = session_->sd_image();
            if (!m)
                return val::null();
            const std::vector<uint8_t> &b = m->bytes();
            // A copy: the card's bytes stay the machine's, and a view moves if memory grows.
            // Saved only once it is made: if the copy throws, the writes still count as unsaved.
            val copy = val(emscripten::typed_memory_view(b.size(), b.data())).call<val>("slice");
            m->clean();
            return copy;
        }
        void set_sd_write_protect(bool on)
        {
            if (SdMedia *m = session_->sd_media())
                m->set_write_protected(on);
        }
        int sd_status() const
        {
            SdCard *c = session_->sd();
            return c ? c->peek(SdCard::STATUS) : -1;
        }
        double sd_commands() const
        {
            SdCard *c = session_->sd();
            return c ? static_cast<double>(c->commands()) : 0;
        }

        SoundCpu sound_cpu() const
        {
            const SoundCard *c = session_->sound_chips(); // the card's chips
            if (!c)
                return SoundCpu{};
            const Registers &r = c->cpu().regs();
            return SoundCpu{true, r.pc, r.a, r.x, r.y, r.s, r.p, static_cast<unsigned>(c->cpu().state()),
                            static_cast<double>(c->cpu().cycles()), c->port_ddr(), c->port_data(), c->timer(),
                            c->timer_latch(), c->timer_running(), c->frame_flags(),
                            (c->frame_enabled() ? SoundCard::FRAMEEN_IRQ : 0u) | (c->raster_shown() ? SoundCard::FRAMEEN_RASTER : 0u),
                            c->raster_line()};
        }

        void set_rtc(double ms)
        {
            const double seconds = std::floor(ms / 1000);
            session_->set_rtc_time(Ds3231::from_seconds(static_cast<int64_t>(seconds)),
                                   static_cast<unsigned>(ms - seconds * 1000));
        }
        void sync_rtc(double ms) { session_->sync_rtc(static_cast<int64_t>(std::floor(ms))); }
        val rtc()
        {
            const BackplaneBridge *b = clock_bridge();
            if (!b)
                return val(emscripten::typed_memory_view(size_t{0}, rtc_.data()));
            for (unsigned i = 0; i < BackplaneBridge::TIME_REGS; ++i)
                rtc_[i] = b->rtc_time()[i];
            rtc_[7] = b->rtcctl();
            rtc_[8] = b->peek(BackplaneBridge::RTCREG);
            rtc_[9] = b->peek(BackplaneBridge::RTCDATA);
            rtc_[10] = b->set_pending();
            for (uint8_t r = 0; r < Ds3231::REGISTERS; ++r)
                rtc_[RTC_CHIP + r] = b->rtc()->read(r);
            return val(emscripten::typed_memory_view(rtc_.size(), rtc_.data()));
        }
        /// The north bridge's random source, taking no byte: RNGST and RNGCNT; empty with no bridge.
        val random()
        {
            const BackplaneBridge *b = clock_bridge();
            if (!b)
                return val(emscripten::typed_memory_view(size_t{0}, rng_.data()));
            rng_[0] = b->rngst();
            rng_[1] = static_cast<uint8_t>(b->pool_size());
            return val(emscripten::typed_memory_view(rng_.size(), rng_.data()));
        }
        /// The north bridge's timebase, taking no latch: TBCTL, MS's four bytes (low first), MSS's two;
        /// empty with no bridge. A view good until the next call.
        val timebase()
        {
            const BackplaneBridge *b = clock_bridge();
            if (!b)
                return val(emscripten::typed_memory_view(size_t{0}, tb_.data()));
            tb_[0] = b->tbctl();
            for (unsigned i = 0; i < 4; ++i)
                tb_[1 + i] = static_cast<uint8_t>(b->ms() >> 8 * i);
            tb_[5] = static_cast<uint8_t>(b->mss());
            tb_[6] = static_cast<uint8_t>(b->mss() >> 8);
            return val(emscripten::typed_memory_view(tb_.size(), tb_.data()));
        }

        int sound_voice(unsigned chip, unsigned voice) const
        {
            const SoundCard *c = session_->sound_chips();
            if (!c)
                return -1;
            const Sid::Voice &v = c->chip(chip).voice(voice);
            return v.envelope | static_cast<int>(v.phase) << 8 | (v.frozen ? 1 << 10 : 0);
        }

        void set_audio_rate(double rate) { session_->set_audio_rate(static_cast<uint32_t>(rate)); }
        /// The sound card's samples since the last call, left and right interleaved: a view
        /// into the module's memory, good until the next call.
        val take_audio()
        {
            const size_t frames = session_->take_audio(audio_.data(), audio_.size() / 2);
            return val(emscripten::typed_memory_view(2 * frames, audio_.data()));
        }

        /// @return false, with error()
        bool load_sid(const std::string &bytes, unsigned song)
        {
            const std::vector<uint8_t> data(bytes.begin(), bytes.end());
            return session_->play_sid(data, song, error_);
        }
        bool sid_song(unsigned song) { return session_->play_song(song, error_); }
        void stop_sid() { session_->stop_sid(); }
        SidInfo sid_info() const
        {
            const SidFile *f = session_->sid();
            if (!f)
                return SidInfo{};
            std::string warnings;
            for (const auto &w : session_->sid_warnings())
                warnings += (warnings.empty() ? "" : "\n") + w;
            return SidInfo{true, f->name, f->author, f->released, warnings, f->songs, session_->sid_song(),
                           f->rsid, f->ntsc(), f->model() == SidModel::Mos8580};
        }
        /// A tune plays: the firmware's TUNE_STATUS says starting, playing or stalled. False without the card.
        bool sound_running() const { return session_->tune_playing(); }
        /// The card's firmware as a debugger sees it (has false with no card): the tune's,
        /// music's and each stream's state, the store, the boot sound, and the voices: a letter each of the
        /// SIDs' six then the ES5503's sixteen ('.' free, 'E' an effect's, 'M' music's).
        SoundDevice sound_device() const
        {
            const SoundEngine *d = session_->sound_engine();
            if (!d)
                return SoundDevice{};
            const SoundFw &f = d->firmware();
            std::string voices;
            for (unsigned v = 0; v < SoundFw::VOICES; ++v)
                voices += f.voice_use(v) == SoundFw::V_EFFECT ? 'E' : f.voice_use(v) == SoundFw::V_MUSIC ? 'M' : '.';
            return SoundDevice{true, f.tune_state(), f.music_state(), f.stream_state(0), f.stream_state(1),
                               static_cast<double>(f.store_free()), static_cast<double>(f.store_bytes()),
                               f.boot_sound_playing(), f.beeping(), voices, f.notes_waiting(), f.running_slot()};
        }
        /// Both SIDs' 25 registers as last written (the firmware's shadows): 50 bytes, A's first; a
        /// view good until the next call; empty without the card.
        val sound_sids()
        {
            const SoundCard *c = session_->sound_chips();
            if (!c)
                return val(emscripten::typed_memory_view(size_t{0}, sids_.data()));
            for (unsigned chip = 0; chip < 2; ++chip)
                for (unsigned r = 0; r < 25; ++r)
                    sids_[25 * chip + r] = c->sid(chip)[r];
            return val(emscripten::typed_memory_view(sids_.size(), sids_.data()));
        }

        unsigned peek_io(unsigned offset) const
        {
            return session_->peek_io(static_cast<uint16_t>(offset & (wide() ? 0xFFFF : 0xFFF)));
        }

        bool has_joysticks() const { return session_->joysticks() != nullptr; }
        void set_joystick(unsigned n, unsigned bits) { session_->set_joystick(n, static_cast<uint8_t>(bits)); }
        unsigned joystick(unsigned n) const
        {
            const JoystickPorts *j = session_->joysticks();
            return j ? j->pressed(n) : 0;
        }
        bool has_pads() const { return session_->has_pads(); }
        void set_pad(unsigned n, unsigned bits) { session_->set_pad(n, static_cast<uint16_t>(bits & 0xFFFFu)); }
        void unplug_pad(unsigned n) { session_->unplug_pad(n); }
        unsigned pad(unsigned n) const { return session_->pad(n); }
        bool has_usb() const { return session_->usb() != nullptr; }
        void usb_key(unsigned usage, bool down)
        {
            if (UsbCard *u = session_->usb())
                u->queue_key(static_cast<uint8_t>(usage), down); // at the keyboard's pace
        }
        /// The card's own Caps Lock (UsbCard::caps_lock()): off on firmware 1.2, which keeps none. The page types a
        /// letter with Shift when the host's character's case differs from it, and never sends the Caps Lock key.
        bool usb_caps_lock() const
        {
            const UsbCard *u = session_->usb();
            return u != nullptr && u->caps_lock();
        }
        unsigned usb_queued() const
        {
            const UsbCard *u = session_->usb();
            return u ? static_cast<unsigned>(u->queued()) : 0;
        }
        void usb_drop_keys()
        {
            if (UsbCard *u = session_->usb())
                u->drop_queue();
        }
        void usb_mouse_to(int x, int y)
        {
            if (UsbCard *u = session_->usb())
                u->mouse_to(x, y);
        }
        void usb_mouse_move(int dx, int dy)
        {
            if (UsbCard *u = session_->usb())
                u->mouse_move(dx, dy);
        }
        void usb_mouse_buttons(unsigned buttons)
        {
            if (UsbCard *u = session_->usb())
                u->mouse_buttons(static_cast<uint8_t>(buttons));
        }
        void usb_mouse_wheel(int steps)
        {
            if (UsbCard *u = session_->usb())
                u->mouse_wheel(steps);
        }

        void set_trace(bool on, unsigned depth) { session_->set_trace(on, depth); }
        val trace(unsigned max)
        {
            rows_.resize(max);
            const size_t n = session_->trace(rows_.data(), rows_.size());
            const size_t words = wide() ? 5 : 4; // the bank, a fifth word, on a 65816 machine only
            packed_.resize(words * n);
            for (size_t i = 0; i < n; ++i)
            {
                const Session::TraceRow &r = rows_[i];
                uint32_t *w = &packed_[words * i];
                w[0] = static_cast<uint32_t>(r.cycle);
                w[1] = static_cast<uint32_t>(r.cycle >> 32);
                w[2] = r.physical | static_cast<uint32_t>(r.module) << 24;
                w[3] = r.cpu | static_cast<uint32_t>(r.data) << 16 | static_cast<uint32_t>(r.flags) << 24;
                if (words == 5)
                    w[4] = r.bank;
            }
            return val(emscripten::typed_memory_view(packed_.size(), packed_.data()));
        }

    private:
        /// A 65816 machine's: 24-bit addresses, A20-A23 lit, a 64 KB I/O space.
        bool wide() const { return session_->cpu() == "w65c816s"; }
        /// The model that has the DS3231, the timebase and the random source: the backplane's bridge, or the one
        /// inside the OO-2's (Oo2Bridge::clock()); nullptr with neither.
        const BackplaneBridge *clock_bridge() const
        {
            if (const BackplaneBridge *b = session_->bridge())
                return b;
            const Oo2Bridge *o = session_->machine().find<Oo2Bridge>();
            return o ? &o->clock() : nullptr;
        }
        unsigned video_reg(uint8_t card, uint8_t dp) const
        {
            if (const VideoCard *v = session_->video())
                return v->peek(card);
            if (const DpVideo *v = session_->dp_video())
                return v->peek(dp);
            return 0;
        }

        std::unique_ptr<Session> session_;
        std::string error_;
        bool cpu1_{false}; ///< setCpu1()'s, for the next open()
        double last_cycles_{0};
        std::array<float, LIGHT_COUNT + 5> lights_{}; ///< and A20-A23, TOPRAM
        static constexpr size_t RTC_CHIP = 16;
        std::array<uint8_t, RTC_CHIP + Ds3231::REGISTERS> rtc_{};
        std::array<uint8_t, 7> tb_{};
        std::array<uint8_t, 50> sids_{};
        std::array<uint8_t, 2> rng_{};
        std::vector<float> audio_ = std::vector<float>(2 * 24'000); ///< half a second at 48 kHz, as much as the card keeps
        std::vector<Session::TraceRow> rows_;
        std::vector<uint32_t> packed_;
        unsigned cartridges_{0};
        std::vector<std::string> loaded_; ///< the cartridge's files; a power cycle reads the PROMs' again
    };
} // namespace

EMSCRIPTEN_BINDINGS(oo1)
{
    using namespace emscripten;
    value_object<Regs>("Regs")
        .field("pc", &Regs::pc)
        .field("a", &Regs::a)
        .field("x", &Regs::x)
        .field("y", &Regs::y)
        .field("s", &Regs::s)
        .field("p", &Regs::p);
    value_object<Regs816>("Regs816")
        .field("pc", &Regs816::pc)
        .field("pbr", &Regs816::pbr)
        .field("c", &Regs816::c)
        .field("x", &Regs816::x)
        .field("y", &Regs816::y)
        .field("s", &Regs816::s)
        .field("d", &Regs816::d)
        .field("dbr", &Regs816::dbr)
        .field("p", &Regs816::p)
        .field("e", &Regs816::e);
    value_object<SoundDevice>("SoundDevice")
        .field("has", &SoundDevice::has)
        .field("tune", &SoundDevice::tune)
        .field("music", &SoundDevice::music)
        .field("stream0", &SoundDevice::stream0)
        .field("stream1", &SoundDevice::stream1)
        .field("storeFree", &SoundDevice::store_free)
        .field("store", &SoundDevice::store)
        .field("boot", &SoundDevice::boot)
        .field("beep", &SoundDevice::beep)
        .field("voices", &SoundDevice::voices)
        .field("notes", &SoundDevice::notes)
        .field("image", &SoundDevice::image);
    value_object<SidInfo>("SidInfo")
        .field("has", &SidInfo::has)
        .field("name", &SidInfo::name)
        .field("author", &SidInfo::author)
        .field("released", &SidInfo::released)
        .field("warnings", &SidInfo::warnings)
        .field("songs", &SidInfo::songs)
        .field("song", &SidInfo::song)
        .field("rsid", &SidInfo::rsid)
        .field("ntsc", &SidInfo::ntsc)
        .field("mos8580", &SidInfo::mos8580);
    value_object<SoundCpu>("SoundCpu")
        .field("has", &SoundCpu::has)
        .field("pc", &SoundCpu::pc)
        .field("a", &SoundCpu::a)
        .field("x", &SoundCpu::x)
        .field("y", &SoundCpu::y)
        .field("s", &SoundCpu::s)
        .field("p", &SoundCpu::p)
        .field("state", &SoundCpu::state)
        .field("cycles", &SoundCpu::cycles)
        .field("ddr", &SoundCpu::ddr)
        .field("port", &SoundCpu::port)
        .field("timer", &SoundCpu::timer)
        .field("latch", &SoundCpu::latch)
        .field("timerOn", &SoundCpu::timer_on)
        .field("frame", &SoundCpu::frame)
        .field("frameEn", &SoundCpu::frame_en)
        .field("raster", &SoundCpu::raster);
    class_<WebMachine>("Machine")
        .constructor<>()
        .function("open", &WebMachine::open)
        .function("isOpen", &WebMachine::is_open)
        .function("setCpu1", &WebMachine::set_cpu1)
        .function("cycles1", &WebMachine::cycles1)
        .function("writePhysical", &WebMachine::write_physical)
        .function("cpu1Socket", &WebMachine::cpu1_socket)
        .function("cpu1Fitted", &WebMachine::cpu1_fitted)
        .function("cpu1Started", &WebMachine::cpu1_started)
        .function("regs816Cpu", &WebMachine::regs816_cpu)
        .function("cpuState", &WebMachine::cpu_state)
        .function("stepCpu", &WebMachine::step_cpu)
        .function("addBreakpoint", &WebMachine::add_breakpoint)
        .function("removeBreakpoint", &WebMachine::remove_breakpoint)
        .function("clearBreakpoints", &WebMachine::clear_breakpoints)
        .function("breakpointHit", &WebMachine::breakpoint_hit)
        .function("error", &WebMachine::error)
        .function("run", &WebMachine::run)
        .function("lastCycles", &WebMachine::last_cycles)
        .function("powerCycle", &WebMachine::power_cycle)
        .function("hasCard", &WebMachine::has_card)
        .function("setSwitches", &WebMachine::set_switches)
        .function("setPanel", &WebMachine::set_panel)
        .function("setLock", &WebMachine::set_lock)
        .function("press", &WebMachine::press)
        .function("start", &WebMachine::start)
        .function("cardRead", &WebMachine::card_read)
        .function("cardWrite", &WebMachine::card_write)
        .function("send", &WebMachine::send)
        .function("sendBreak", &WebMachine::send_break)
        .function("takeOutput", &WebMachine::take_output)
        .function("cpu", &WebMachine::cpu)
        .function("regs", &WebMachine::regs)
        .function("regs816", &WebMachine::regs816)
        .function("peekLong", &WebMachine::peek_long)
        .function("cycles", &WebMachine::cycles)
        .function("halted", &WebMachine::halted)
        .function("stopped", &WebMachine::stopped)
        .function("irq", &WebMachine::irq)
        .function("peek", &WebMachine::peek)
        .function("peekPhysical", &WebMachine::peek_physical)
        .function("physical", &WebMachine::physical)
        .function("resolve", &WebMachine::resolve)
        .function("physicalLong", &WebMachine::physical_long)
        .function("resolveLong", &WebMachine::resolve_long)
        .function("setAudioRate", &WebMachine::set_audio_rate)
        .function("loadSid", &WebMachine::load_sid)
        .function("sidSong", &WebMachine::sid_song)
        .function("stopSid", &WebMachine::stop_sid)
        .function("sidInfo", &WebMachine::sid_info)
        .function("soundRunning", &WebMachine::sound_running)
        .function("soundDevice", &WebMachine::sound_device)
        .function("soundSids", &WebMachine::sound_sids)
        .function("takeAudio", &WebMachine::take_audio)
        .function("lights", &WebMachine::lights)
        .function("setLights", &WebMachine::set_lights)
        .function("hasVideo", &WebMachine::has_video)
        .function("videoFrames", &WebMachine::video_frames)
        .function("videoFrame", &WebMachine::video_frame)
        .function("videoWidth", &WebMachine::video_width)
        .function("videoHeight", &WebMachine::video_height)
        .function("videoCtrl", &WebMachine::video_ctrl)
        .function("videoSplash", &WebMachine::video_splash)
        .function("vramSize", &WebMachine::vram_size)
        .function("vramPeek", &WebMachine::vram_peek)
        .function("vramPoke", &WebMachine::vram_poke)
        .function("screenText", &WebMachine::screen_text)
        .function("screenCells", &WebMachine::screen_cells)
        .function("setClock", &WebMachine::set_clock)
        .function("nativeHz", &WebMachine::native_hz)
        .function("fixedHz", &WebMachine::fixed_hz)
        .function("speeds", &WebMachine::speeds)
        .function("loadCartridge", &WebMachine::load_cartridge)
        .function("appleMode", &WebMachine::apple_mode)
        .function("appleSwitches", &WebMachine::apple_switches)
        .function("peekIo", &WebMachine::peek_io)
        .function("insertDisk", &WebMachine::insert_disk)
        .function("ejectDisk", &WebMachine::eject_disk)
        .function("diskInfo", &WebMachine::disk_info)
        .function("diskWrites", &WebMachine::disk_writes)
        .function("saveDisk", &WebMachine::save_disk)
        .function("setWriteProtect", &WebMachine::set_write_protect)
        .function("diskStatus", &WebMachine::disk_status)
        .function("diskQuarter", &WebMachine::disk_quarter)
        .function("hasSd", &WebMachine::has_sd)
        .function("insertSd", &WebMachine::insert_sd)
        .function("ejectSd", &WebMachine::eject_sd)
        .function("sdInfo", &WebMachine::sd_info)
        .function("sdSectors", &WebMachine::sd_sectors)
        .function("sdSave", &WebMachine::sd_save)
        .function("setSdWriteProtect", &WebMachine::set_sd_write_protect)
        .function("sdStatus", &WebMachine::sd_status)
        .function("sdCommands", &WebMachine::sd_commands)
        .function("soundCpu", &WebMachine::sound_cpu)
        .function("soundVoice", &WebMachine::sound_voice)
        .function("setRtc", &WebMachine::set_rtc)
        .function("syncRtc", &WebMachine::sync_rtc)
        .function("rtc", &WebMachine::rtc)
        .function("timebase", &WebMachine::timebase)
        .function("random", &WebMachine::random)
        .function("hasJoysticks", &WebMachine::has_joysticks)
        .function("setJoystick", &WebMachine::set_joystick)
        .function("joystick", &WebMachine::joystick)
        .function("hasPads", &WebMachine::has_pads)
        .function("setPad", &WebMachine::set_pad)
        .function("unplugPad", &WebMachine::unplug_pad)
        .function("pad", &WebMachine::pad)
        .function("hasUsb", &WebMachine::has_usb)
        .function("usbKey", &WebMachine::usb_key)
        .function("usbQueued", &WebMachine::usb_queued)
        .function("usbCapsLock", &WebMachine::usb_caps_lock)
        .function("usbDropKeys", &WebMachine::usb_drop_keys)
        .function("usbMouseTo", &WebMachine::usb_mouse_to)
        .function("usbMouseMove", &WebMachine::usb_mouse_move)
        .function("usbMouseButtons", &WebMachine::usb_mouse_buttons)
        .function("usbMouseWheel", &WebMachine::usb_mouse_wheel)
        .function("setTrace", &WebMachine::set_trace)
        .function("trace", &WebMachine::trace);
}
