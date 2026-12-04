/**
 * @file test_oo2_apple.cpp
 * @brief The OO-2's Apple IIe mode (stage A1, the emulator's side): the north bridge's IIe map and clock, the Disk
 *        II in slot 6, the video card's Apple II modes, the USB card's keyboard and speaker, and the IIe images.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md, "Apple IIe Mode" and the north bridge's "Apple II mode". The OO-2's ROM has no launcher
 * yet (stage A2, kit oo2/0.5), so this suite stands one in: a small program of ours in a flash image's page 0,
 * run through the boot shadow at power-on, which does what the ROM's launcher will, as "Entering it" says: the
 * IIe image from flash page 4 into bank $0E by DMA (ASPACE's FLASH), the character set from page 5 to the video
 * card by APPLE_CHARS (a DMA fly-by from the flash), the controller's master enable off, then MODE's APPLE.
 * The owner's IIe ROMs go into pages 4 and 5 by the Session's IIe options, as on the OO-1 into ROM A.
 *
 * With the owner's ROMs (fixtures/apple2e, as test_iie names them): the IIe boots to Applesoft's prompt on the
 * video card's screen, drawn from the real character set; a key typed on the USB keyboard reaches it; the speaker
 * clicks; Ctrl-Reset keeps the mode and a hard reset leaves it; and with the Disk II's PROMs and the DOS 3.3 disk
 * test_iie boots (fixtures/disks), DOS boots from slot 6. Without them those cases say so and do nothing. The
 * bridge's map, its clock, the $C000 page's lines, $C019 and the Disk II's two places are checked on the bus by
 * hand, with no CPU and no fixtures. Apple's ROMs and disks are never in the repo, and nothing of them is printed.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "disk2_card.h"
#include "dma_controller.h"
#include "dp_video.h"
#include "machine.h"
#include "oo2_bridge.h"
#include "session.h"
#include "usb_card.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    const std::string MACHINE = EMU_OO2_PROOF;
    const std::string ROMS = EMU_FIXTURE_DIR "/apple2e/";
    const std::string IIE = ROMS + "iie-enhanced-c000-ffff.bin";
    const std::string CHARS = ROMS + "iie-video-enhanced-342-0265-a.bin";
    const std::string P5 = ROMS + "disk2-16-p5-boot-341-0027-a.bin";
    const std::string P6 = ROMS + "disk2-16-p6-sequencer-341-0028-a.bin";
    const std::string TRAIL_DSK = EMU_FIXTURE_DIR "/disks/The Oregon Trail.dsk"; // test_iie's DOS 3.3 disk
    constexpr uint64_t FRAME = 17'030;                                          // an Apple frame of cycles

    constexpr uint32_t NB = 0xF8D000, DMA = 0xF88000, VIDEO = 0xF89000, DISK2 = 0xF8C000;
    constexpr uint16_t LAUNCHER = 0xE000; ///< where the stand-in launcher runs, in the boot shadow's page 0

    std::vector<uint8_t> bytes_of(const std::string &path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    bool have(const std::string &path) { return std::ifstream(path).good(); }
    /// The owner's IIe ROMs are among the fixtures (the IIe's cases do nothing without them).
    bool have_roms() { return have(IIE) && have(CHARS); }

    /// The stand-in for the ROM's launcher (stage A2's), hand-assembled 65816 in emulation mode: page 0 of a flash
    /// image, its reset vector at $E000, so the boot shadow runs it at power-on.
    std::vector<uint8_t> launcher_page()
    {
        std::vector<uint8_t> page(0x10000, 0xFF);
        std::vector<uint8_t> code;
        const auto sta = [&](uint8_t v, uint32_t at) { // LDA #v; STA at (long)
            code.insert(code.end(), {0xA9, v, 0x8F, static_cast<uint8_t>(at), static_cast<uint8_t>(at >> 8),
                                     static_cast<uint8_t>(at >> 16)});
        };
        const auto wait = [&](uint32_t at, uint8_t mask) { // LDA at (long); AND #mask; BEQ back to the LDA
            code.insert(code.end(), {0xAF, static_cast<uint8_t>(at), static_cast<uint8_t>(at >> 8),
                                     static_cast<uint8_t>(at >> 16), 0x29, mask, 0xF0, 0xF8});
        };
        code.insert(code.end(), {0x78, 0xD8}); // SEI, CLD
        // Channel 0: IIe image 0 (flash page 4) into APPLE_ROM, $0EC000, 16 KB, a block memory to memory.
        sta(0x00, DMA + 0x0); // ADDR: flash offset $040000
        sta(0x00, DMA + 0x1);
        sta(0x04, DMA + 0x2);
        sta(DmaController::SPACE_FLASH, DMA + 0x3); // ASPACE
        sta(0x00, DMA + 0x4);                       // COUNT $4000
        sta(0x40, DMA + 0x5);
        sta(DmaController::BLOCK | DmaController::MEM_TO_MEM, DMA + 0x6);
        sta(0x00, DMA + 0x8); // DEST $0EC000
        sta(0xC0, DMA + 0x9);
        sta(0x0E, DMA + 0xA);
        sta(0x00, DMA + 0xB);                                                   // DSPACE: RAM
        sta(DmaController::CONTROL_RESET | DmaController::MASTER_ENABLE, DMA + DmaController::CONTROL);
        sta(DmaController::ENABLE | DmaController::REQ, DMA + 0x7);             // CTRL: go
        wait(DMA + DmaController::STATUS, 0x01);                               // channel 0's terminal count
        // APPLE_CHARS, 8 KB, into the video card's command ring once it is READY, then the doorbell and DRQ.
        wait(VIDEO + dp::STATUS, dp::ST_READY);
        sta(DpVideo::APPLE_CHARS, VIDEO + dp::CMDRING + 0);
        sta(4, VIDEO + dp::CMDRING + 1); // LEN
        sta(0x01, VIDEO + dp::CMDRING + 2); // tag
        sta(0x00, VIDEO + dp::CMDRING + 3);
        sta(0x00, VIDEO + dp::CMDRING + 4); // the length, $00002000
        sta(0x20, VIDEO + dp::CMDRING + 5);
        sta(0x00, VIDEO + dp::CMDRING + 6);
        sta(0x00, VIDEO + dp::CMDRING + 7);
        sta(0x08, VIDEO + dp::CMDHEAD);
        sta(0x00, VIDEO + dp::CMDHEAD + 1); // the doorbell
        sta(dp::CTRL_DRQ, VIDEO + dp::CTRL);
        // Channel 1 (its CARD the video card's at reset): set 0 (flash page 5) to the card, fly-by, on demand.
        sta(0x00, DMA + 0x10);
        sta(0x00, DMA + 0x11);
        sta(0x05, DMA + 0x12);
        sta(DmaController::SPACE_FLASH, DMA + 0x13);
        sta(0x00, DMA + 0x14); // COUNT $2000
        sta(0x20, DMA + 0x15);
        sta(DmaController::DEMAND | DmaController::TO_CARD, DMA + 0x16);
        sta(DmaController::ENABLE, DMA + 0x17);
        wait(DMA + DmaController::STATUS, 0x02);
        sta(0x00, VIDEO + dp::CTRL);
        sta(DmaController::CONTROL_RESET, DMA + DmaController::CONTROL); // quiet: the master enable off
        sta(Oo2Bridge::MODE_APPLE, NB + Oo2Bridge::MODE);                // Apple IIe mode
        code.insert(code.end(), {0x80, 0xFE});                           // BRA * (never reached)
        std::copy(code.begin(), code.end(), page.begin() + LAUNCHER);
        for (unsigned v = 0xFFE0; v < 0x10000; v += 2) // every vector to the launcher
        {
            page[v] = static_cast<uint8_t>(LAUNCHER);
            page[v + 1] = static_cast<uint8_t>(LAUNCHER >> 8);
        }
        return page;
    }

    ScratchDir &scratch()
    {
        static ScratchDir dir("test_oo2_apple");
        return dir;
    }
    /// The launcher's flash image, written once.
    const std::string &launcher_rom()
    {
        static const std::string path = [] {
            const std::string p = scratch().file("launcher.rom");
            const std::vector<uint8_t> page = launcher_page();
            std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char *>(page.data()),
                                                     static_cast<std::streamsize>(page.size()));
            return p;
        }();
        return path;
    }

    struct IIe
    {
        /// `disk`: the Disk II's PROMs too, and that disk in drive 1.
        explicit IIe(const std::string &disk = "")
        {
            std::string error;
            Session::Config c{MACHINE, launcher_rom(), ""};
            c.apple_rom = {IIE};
            c.apple_chars = CHARS;
            if (!disk.empty())
            {
                c.disk2_boot = P5;
                c.disk2_sequencer = P6;
            }
            s = Session::create(c, error);
            if (!s || (!disk.empty() && !s->insert_disk(0, bytes_of(disk), disk, error)))
            {
                std::printf("  %s\n", error.c_str());
                s.reset();
                return;
            }
            enter();
            run(60 * FRAME); // a second of the IIe's boot
        }
        /// Run the launcher until the mode is entered (it waits for the video card's READY, 20 ms).
        void enter()
        {
            for (int i = 0; i < 100 && !s->fixed_hz(); ++i)
                s->run(50'000);
        }
        bool ok() const { return s && s->fixed_hz() != 0; }
        void run(uint64_t cycles) { s->run(cycles); }

        /// Text page 1, row r, as characters.
        std::string row(unsigned r) const
        {
            std::string t;
            const uint32_t base = 0x0400 + (r & 7) * 0x80 + (r >> 3) * 0x28;
            for (unsigned c = 0; c < 40; ++c)
            {
                uint8_t b = s->peek_physical(base + c) & 0x7F;
                if (b < 0x20)
                    b = static_cast<uint8_t>(b | 0x40); // inverse capitals
                t += static_cast<char>(b);
            }
            return t.substr(0, t.find_last_not_of(' ') + 1);
        }
        bool screen_has(const std::string &text) const
        {
            for (unsigned r = 0; r < 24; ++r)
                if (row(r).find(text) != std::string::npos)
                    return true;
            return false;
        }
        void dump() const
        {
            for (unsigned r = 0; r < 24; ++r)
                std::printf("  %2u |%s|\n", r, row(r).c_str());
        }
        /// The video card's pixel for Apple dot (x, y) (2x2 each, from 40, 48).
        uint32_t dot(unsigned x, unsigned y) const { return s->dp_video()->frame()[(48 + y * 2) * 640 + 40 + x * 2]; }

        /// Type on the USB keyboard, at a person's pace (capitals, digits, space, Return, + and =).
        void type(const std::string &text)
        {
            UsbCard *usb = s->usb();
            for (const char ch : text)
            {
                uint8_t usage = 0;
                bool shift = false;
                if (ch >= 'A' && ch <= 'Z')
                    usage = static_cast<uint8_t>(0x04 + ch - 'A');
                else if (ch >= '1' && ch <= '9')
                    usage = static_cast<uint8_t>(0x1E + ch - '1');
                else if (ch == '0')
                    usage = 0x27;
                else if (ch == ' ')
                    usage = 0x2C;
                else if (ch == '\r')
                    usage = 0x28;
                else if (ch == '+')
                    usage = 0x2E, shift = true;
                else if (ch == '=')
                    usage = 0x2E;
                if (shift)
                    usb->queue_key(0xE1, true);
                usb->queue_key(usage, true);
                run(3 * FRAME);
                usb->queue_key(usage, false);
                if (shift)
                    usb->queue_key(0xE1, false);
                run(3 * FRAME);
            }
            run(30 * FRAME);
        }
        /// A key chord: modifiers held, the key pressed and let go, the modifiers let go.
        void chord(std::initializer_list<uint8_t> mods, uint8_t key)
        {
            UsbCard *usb = s->usb();
            for (uint8_t m : mods)
                usb->queue_key(m, true);
            usb->queue_key(key, true);
            run(3 * FRAME);
            usb->queue_key(key, false);
            run(3 * FRAME);
            for (uint8_t m : mods)
                usb->queue_key(m, false);
            run(3 * FRAME);
        }

        std::unique_ptr<Session> s;
    };

    constexpr uint8_t L_CTRL = 0xE0, DEL = 0x4C;

    /// The proof machine, built and reset, with no CPU: the bus driven by hand, the pins emulation mode's.
    struct Board
    {
        std::unique_ptr<Machine> m;
        Oo2Bridge *bridge{nullptr};

        Board()
        {
            std::string error;
            m = Machine::load(MACHINE, {}, error);
            if (!m)
                std::printf("  %s\n", error.c_str());
            else
            {
                bridge = m->find<Oo2Bridge>();
                m->bus().reset();
            }
        }
        bool ok() const { return m && bridge; }
        Decoder &bus() { return m->bus(); }
        uint8_t read(uint32_t addr) { return bus().read_cycle(addr, BusCycle::STATUS_VDA | BusCycle::STATUS_E); }
        void write(uint32_t addr, uint8_t data)
        {
            bus().write_cycle(addr, data, BusCycle::STATUS_VDA | BusCycle::STATUS_E);
        }
        /// MODE's APPLE written, and the pulse it asks for made, as the run loop makes it.
        bool enter()
        {
            write(NB + Oo2Bridge::MODE, Oo2Bridge::MODE_APPLE);
            if (!bus().take_reset())
                return false;
            bus().pulse_reset();
            return true;
        }
    };
} // namespace

// ---- the bridge on the bus, no CPU, no fixtures ----------------------------------------------------------------

TEST(mode_apple_switches_the_map_and_the_clock_and_asks_for_a_reset)
{
    Board b;
    REQUIRE(b.ok());
    CHECK_EQ(b.read(NB + Oo2Bridge::MODE), 0x00);
    CHECK_EQ(b.bus().clock_hz(), 0u);
    b.write(NB + Oo2Bridge::MODE, 0x04); // SNES's bit, reserved: ignored, no pulse
    CHECK(!b.bus().take_reset());
    CHECK_EQ(b.bridge->peek(Oo2Bridge::MODE), 0x00);
    REQUIRE(b.enter());
    CHECK(b.bridge->apple());
    CHECK_EQ(b.bridge->peek(Oo2Bridge::MODE), Oo2Bridge::MODE_APPLE);
    CHECK(!b.bridge->shadow()); // the pulse that enters leaves the boot shadow off
    // The `apple` domain: 64 cycles of 280 ticks and one of 320, the CPU's clock until a hard reset.
    CHECK_EQ(b.bus().clock_hz(), b.bridge->clock_hz());
    CHECK_EQ(b.m->cpu_hz(), static_cast<uint32_t>(b.m->clock("apple")->hz().floor()));
    CHECK_EQ(b.bus().timeline().domain().ticks_per_cycle(), b.m->clock("apple")->ticks_per_cycle());
    b.bus().pulse_reset(); // Ctrl-Reset: APPLE survives
    CHECK(b.bridge->apple());
    b.bus().reset(); // a hard reset: native again, the shadow back on
    CHECK(!b.bridge->apple());
    CHECK(b.bridge->shadow());
    CHECK_EQ(b.bus().clock_hz(), 0u);
    CHECK_EQ(b.m->cpu_hz(), b.m->own_cpu_hz());
}

TEST(the_iie_map_ignores_the_bank_byte_and_takes_the_bank_from_the_switches)
{
    Board b;
    REQUIRE(b.ok());
    REQUIRE(b.enter());
    b.write(0x123456, 0xA1); // the CPU's bank byte ignored: main memory
    CHECK_EQ(b.bus().peek_physical(0x003456), 0xA1);
    CHECK_EQ(b.bus().peek_physical(0x123456), 0x00);
    b.write(0xC005, 0); // RAMWRT on: writes to auxiliary memory, bank $01
    b.write(0x3456, 0xB2);
    CHECK_EQ(b.bus().peek_physical(0x013456), 0xB2);
    CHECK_EQ(b.read(0x3456), 0xA1); // reads still main (RAMRD off)
    b.write(0xC004, 0);
    b.write(0xC009, 0); // ALTZP: zero page and the stack in bank $01
    b.write(0x0080, 0xC3);
    CHECK_EQ(b.bus().peek_physical(0x010080), 0xC3);
    b.write(0xC008, 0);
    // /RESET leaves the language card reading the ROM image (bank $0E) and writing its RAM, bank $02.
    b.bus().write_physical(0x0EF000, 0x5A);
    CHECK_EQ(b.read(0xF000), 0x5A);
    b.write(0xF000, 0x66);
    CHECK_EQ(b.bus().peek_physical(0x0EF000), 0x5A); // the image is never written
    CHECK_EQ(b.bus().peek_physical(0x02F000), 0x66);
    b.read(0xC08B); // two reads of $C08B: read and write RAM, bank 1: $D000 at bank $04
    b.read(0xC08B);
    b.write(0xD000, 0x77);
    CHECK_EQ(b.bus().peek_physical(0x04D000), 0x77);
    CHECK_EQ(b.read(0xD000), 0x77);
    // Nothing of the top megabyte: an address there is the IIe's own.
    CHECK(b.read(0xF8D07F) != Oo2Bridge::ID_V5);
    CHECK_EQ(b.bus().wait_states(), 0u); // no wait state in the mode
}

TEST(the_c000_page_answers_by_the_cards_and_carries_their_ids)
{
    Board b;
    REQUIRE(b.ok());
    CHECK_EQ(b.read(DISK2 + 0x7F), Disk2Card::ID); // native mode: the Disk II's block, ID $C1
    REQUIRE(b.enter());
    const Decoder &bus = b.bus();
    CHECK_EQ(bus.physical_long(0x00C000), 0x00C000u);
    CHECK_EQ(bus.module_at_long(0x00C000), Oo2Bridge::USB_MODULE); // the keyboard
    CHECK_EQ(bus.module_at_long(0x00C030), Oo2Bridge::USB_MODULE); // the speaker
    CHECK_EQ(bus.module_at_long(0x00C054), Oo2Bridge::MODULE);     // the display switches: the bridge
    CHECK_EQ(bus.module_at_long(0x00C08B), Oo2Bridge::MODULE);     // the language card
    CHECK_EQ(bus.module_at_long(0x00C0EC), Oo2Bridge::DISK2_MODULE);
    CHECK_EQ(bus.module_at_long(0x00C0A0), Oo2Bridge::NO_CARD); // an empty slot
    CHECK_EQ(bus.physical_long(0x00C300), 0x0EC300u);           // $C3xx, the 80-column firmware: bank $0E
    CHECK_EQ(bus.module_at_long(0x00C100), Oo2Bridge::NO_CARD);   // slot 1, empty
    b.write(0xC006, 0);                                           // SLOTCXROM: the slots' own
    CHECK_EQ(bus.module_at_long(0x00C600), Oo2Bridge::DISK2_MODULE);
    b.write(0xC000, 0); // a write to $C00x is the bridge's
    CHECK_EQ(bus.last_access().module, Oo2Bridge::MODULE);
    // The speaker, through the bridge to the USB card.
    UsbCard *usb = b.m->find<UsbCard>();
    REQUIRE(usb);
    const uint64_t clicks = usb->speaker_toggles();
    b.read(0xC030);
    CHECK_EQ(usb->speaker_toggles(), clicks + 1);
    // The Disk II's switches in slot 6: the motor on.
    Disk2Card *disk = b.m->find<Disk2Card>();
    REQUIRE(disk);
    b.read(0xC0E9);
    CHECK(disk->status().motor);
    CHECK_EQ(disk->clock(), Disk2Card::Clock::Native); // its own `disk2` domain in either mode
}

TEST(c019_counts_the_vertical_blank_in_the_modes_cycles)
{
    Board b;
    REQUIRE(b.ok());
    REQUIRE(b.enter());
    unsigned blank = 0, samples = 0;
    for (uint64_t i = 0; i < FRAME; i += 13) // a frame of the mode's cycles, every 13th
    {
        blank += !(b.read(0xC019) & 0x80);
        ++samples;
        for (int k = 0; k < 12; ++k)
            b.bus().idle();
    }
    const double share = static_cast<double>(blank) / samples;
    CHECK(share > 0.25 && share < 0.29); // 70 lines of 262
}

TEST(entering_quiets_the_dma_controller_and_the_protocol_cards)
{
    Board b;
    REQUIRE(b.ok());
    b.write(DMA + DmaController::CONTROL, DmaController::CONTROL_RESET | DmaController::MASTER_ENABLE);
    REQUIRE(b.enter());
    DmaController *dma = b.m->find<DmaController>();
    REQUIRE(dma);
    CHECK_EQ(dma->peek(DmaController::CONTROL) & DmaController::MASTER_ENABLE, 0); // held idle
    DpVideo *video = b.m->find<DpVideo>();
    REQUIRE(video);
    CHECK(video->apple_mode()); // AMODE: the card draws the IIe's display
    CHECK_EQ(video->peek(dp::CTRL), 0x00);
}

// ---- the IIe itself, with the owner's ROMs ---------------------------------------------------------------------

TEST(the_launcher_enters_the_mode_and_the_iie_boots_to_applesoft)
{
    if (!have_roms())
        return;
    IIe e;
    REQUIRE(e.ok());
    CHECK(e.s->apple_mode());
    CHECK_EQ(e.s->fixed_hz(), 1'020'484u);
    CHECK(e.s->regs816().e); // the IIe's 65C02: the 65816 in emulation mode
    const std::vector<uint8_t> image = bytes_of(IIE);
    size_t differ = 0; // the image, copied from flash page 4 into bank $0E by DMA
    for (size_t i = 0; i < image.size(); ++i)
        differ += e.s->peek_physical(Oo2Bridge::APPLE_ROM + static_cast<uint32_t>(i)) != image[i];
    CHECK_EQ(differ, size_t{0});
    CHECK_EQ(e.row(0), std::string("               Apple //e"));
    CHECK_EQ(e.row(2).substr(0, 1), std::string("]")); // no boot PROM in slot 6: Applesoft's prompt
    if (!e.screen_has("Apple //e"))
        e.dump();
}

TEST(the_banner_is_drawn_on_the_video_card_from_the_character_set)
{
    if (!have_roms())
        return;
    IIe e;
    REQUIRE(e.ok());
    const std::vector<uint8_t> rom = bytes_of(CHARS);
    REQUIRE(rom.size() >= 0x800);
    const std::vector<uint8_t> &set = e.s->dp_video()->apple_chars(); // APPLE_CHARS brought set 0, from page 5
    REQUIRE(set.size() == 0x2000);
    CHECK(std::equal(rom.begin(), rom.begin() + 0x800, set.begin()));
    e.run(4 * FRAME);
    const uint32_t white = raster::rgba(0xFFF), black = raster::rgba(0x000);
    size_t wrong = 0, lit = 0;
    const std::string banner = "Apple //e";
    for (size_t i = 0; i < banner.size(); ++i) // row 0, from column 15
    {
        const unsigned code = 0x80u | static_cast<unsigned char>(banner[i]);
        for (unsigned r = 0; r < 8; ++r)
            for (unsigned b = 0; b < 7; ++b)
            {
                const bool on = !((rom[code * 8 + r] >> b) & 1);
                lit += on;
                wrong += e.dot(static_cast<unsigned>((15 + i) * 7 + b), r) != (on ? white : black);
            }
    }
    CHECK(lit > 50);
    CHECK_EQ(wrong, size_t{0});
}

TEST(a_key_on_the_usb_keyboard_reaches_applesoft)
{
    if (!have_roms())
        return;
    IIe e;
    REQUIRE(e.ok());
    e.type("PRINT 2+2\r");
    CHECK(e.screen_has("]PRINT 2+2"));
    CHECK_EQ(e.row(3), std::string("4"));
    if (e.row(3) != "4")
        e.dump();
}

TEST(the_speaker_clicks_for_the_bell)
{
    if (!have_roms())
        return;
    IIe e;
    REQUIRE(e.ok());
    UsbCard *usb = e.s->usb();
    const uint64_t booted = usb->speaker_toggles();
    CHECK_EQ(booted, 192u); // the power-up beep: BELL2's 192 toggles of $C030
    e.s->set_audio_rate(48'000);
    e.chord({L_CTRL}, 0x0A); // Ctrl-G at the prompt
    e.run(10 * FRAME);
    CHECK_EQ(usb->speaker_toggles() - booted, 192u);
    std::vector<float> block(2 * 24'000);
    const size_t n = e.s->take_audio(block.data(), 24'000);
    float peak = 0;
    for (size_t k = 0; k < 2 * n; ++k)
        peak = std::max(peak, block[k] < 0 ? -block[k] : block[k]);
    CHECK(peak > 0.1f); // heard
}

TEST(ctrl_reset_keeps_the_mode_and_a_hard_reset_leaves_it)
{
    if (!have_roms())
        return;
    IIe e;
    REQUIRE(e.ok());
    e.type("10 PRINT 1\r");
    e.chord({L_CTRL}, DEL); // Ctrl-Reset: the USB card's /RESET pulse, APPLE kept
    CHECK(e.s->apple_mode());
    e.type("LIST\r");
    CHECK(e.screen_has("10  PRINT 1"));
    e.s->start(); // START on the console card: the hard reset, taken by the next run
    e.run(100);
    CHECK(!e.s->apple_mode());
    CHECK_EQ(e.s->fixed_hz(), 0u);
    CHECK_EQ(e.s->peek_io(0xD000 + Oo2Bridge::MODE), 0x00);
    CHECK(e.s->machine().find<Oo2Bridge>()->shadow()); // the boot shadow back: the launcher runs again
    e.enter(); // and the launcher can enter it again
    CHECK(e.s->apple_mode());
}

TEST(dos_3_3_boots_from_the_disk_ii_in_slot_6)
{
    if (!have_roms() || !have(TRAIL_DSK) || !have(P5) || !have(P6))
        return; // no disk or PROMs among the fixtures
    IIe e(TRAIL_DSK);
    REQUIRE(e.ok());
    for (int seconds = 0; seconds < 20 && !e.screen_has("LOADING INTEGER BASIC"); ++seconds)
        e.run(60 * FRAME);
    CHECK(e.screen_has("DOS VERSION 3.3"));
    CHECK(e.screen_has("LOADING INTEGER BASIC"));
    CHECK(e.s->disk2()->status().spinning);
    if (!e.screen_has("DOS VERSION 3.3"))
        e.dump();
}

int main()
{
    if (!have_roms()) // the bridge's cases need nothing; the IIe's need the owner's ROMs
        std::printf("  (no Apple IIe ROMs among the fixtures: the IIe's cases do nothing)\n");
    return run_all();
}
