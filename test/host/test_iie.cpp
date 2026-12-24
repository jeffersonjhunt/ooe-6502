/**
 * @file test_iie.cpp
 * @brief Apple II mode with the owner's real Apple IIe ROMs (fixtures/apple2e, gitignored).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The backplane through a Session, as the WebUI drives it, with the enhanced
 * IIe ROM in ROM A's image 0: C806R, then the IIe's own boot, Applesoft, the
 * USB keyboard as the IIe's, and its resets. Then the Disk II with the
 * owner's PROMs and disks (fixtures/disks): DOS 3.3 booting, saving and
 * meeting write protect, and a WOZ disk booting to its hi-res menu.
 * The IIe's screen is read from text page 1 in memory. Apple's ROMs and the
 * disks are never in the repo: without fixtures/apple2e (found by their bytes:
 * fixture_find.h) the suite skips; without a disk, its tests do nothing.
 */

#include "harness.h"
#include "test_support.h"
#include "fixture_find.h"

#include "backplane_bridge.h"
#include "bus_cycle.h"
#include "session.h"
#include "usb_card.h"
#include "video_card.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    const std::string MACHINE = EMU_MACHINE_DIR "/backplane.machine";
    const std::string ROMS = EMU_FIXTURE_DIR "/apple2e";
    const std::string IIE = fixture::find(ROMS, fixture::IIE_ROM);
    const std::string CHARS = fixture::find(ROMS, fixture::IIE_CHARS);
    constexpr uint64_t FRAME = 17'030; // an Apple frame of cycles
    constexpr uint8_t L_CTRL_KEY = 0xE0, DEL_KEY = 0x4C;
    const std::string P5 = fixture::find(ROMS, fixture::DISK2_P5);
    const std::string P6 = fixture::find(ROMS, fixture::DISK2_P6);
    const std::string DISKS = EMU_FIXTURE_DIR "/disks";
    const std::string DOS_DSK = fixture::find(DISKS, fixture::DOS_DISK);
    const std::string MENU_WOZ = fixture::find(DISKS, fixture::WOZ_DISK);

    std::vector<uint8_t> bytes_of(const std::string &path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }

    bool have(const std::string &path) { return std::ifstream(path).good(); }

    /// The IIe's keyboard and its two Apple keys as its CPU uses them, from the bus's cycles (the IIe's ROM has no
    /// label file to stop at). Its key loop is a read of KBD ($C000) by the ROM ($C100-$CFFF, $F800 up: not
    /// Applesoft's ISCNTC) from the same instruction as the read before it, with nothing written to the text
    /// screen between (so not the output's own looks at KBD, which come one a character); `key_loop_read` is when
    /// it last read so. And when KBD was last read from anywhere, when KBDSTRB ($C010) was last touched (a key
    /// taken), and the reads of Open and Closed Apple ($C061, $C062), which the IIe's reset code makes.
    struct KeyWatch : CycleObserver
    {
        uint64_t key_loop_read{0}, any_read{0}, taken{0}, apple_reads{0};
        uint16_t fetch{0};      ///< the instruction the cycle belongs to: its opcode fetch's address
        uint16_t last_read{0};  ///< the instruction of the last read of KBD (0 once the screen is written)
        void on_cycle(const BusCycle &c) override
        {
            if (c.dma)
                return;
            if (c.sync)
                fetch = c.addr;
            if (c.write && c.addr >= 0x0400 && c.addr < 0x0800)
                last_read = 0;
            if (c.addr == 0xC000 && !c.write)
            {
                any_read = c.cycle;
                if (fetch == last_read && (fetch >= 0xF800 || (fetch >= 0xC100 && fetch < 0xD000)))
                    key_loop_read = c.cycle;
                last_read = fetch;
            }
            if (c.addr == 0xC010)
                taken = c.cycle;
            apple_reads += !c.write && (c.addr == 0xC061 || c.addr == 0xC062);
        }
    };

    struct IIe
    {
        /// `disk`: the Disk II's PROMs too, and that disk in drive 1.
        explicit IIe(const std::string &rom = IIE, const std::string &disk = "")
        {
            std::string error;
            Session::Config c{MACHINE, EMU_BIOS_ROM, ""};
            c.apple_rom = {rom};
            c.apple_chars = CHARS;
            if (!disk.empty())
            {
                c.disk2_boot = P5;
                c.disk2_sequencer = P6;
            }
            c.observer = &watch;
            s = Session::create(c, error);
            if (!s || (!disk.empty() && !s->insert_disk(0, bytes_of(disk), disk, error)))
            {
                std::printf("  %s\n", error.c_str());
                s.reset();
                return;
            }
            std::string out;                   // the BIOS's boot to the monitor's prompt
            if (!until([&] { return (out += s->take_output()).find("BACKPLANE BIOS 0.26\r\\\r") != std::string::npos; },
                       400 * FRAME))
                return;
            s->send("C806R\r");
            for (int i = 0; i < 400 && !s->fixed_hz(); ++i)
                s->run(FRAME);
            reset_at = s->cycles();
            if (disk.empty())
                at_key_wait();                 // the IIe's boot to Applesoft's prompt, waiting for a key
            else                               // the IIe's boot at the Disk II: its drive started
                until([&] { return s->disk2()->status().spinning; }, 600 * FRAME);
        }
        bool ok() const { return s && s->fixed_hz() != 0; }
        void run(uint64_t cycles) { s->run(cycles); }

        /// Run 64 cycles at a time until `done()`. The waits here end on what the IIe does; `limit` is only how
        /// long before that counts as never (a failure, said). @return whether `done()` came
        template <typename F> bool until(F done, uint64_t limit = 600 * FRAME)
        {
            const uint64_t end = s->cycles() + limit;
            while (!done())
            {
                if (s->cycles() >= end)
                {
                    ::ooe::test::fail(__FILE__, __LINE__, "IIe: not within the limit (PC $" + hex4(s->regs().pc) + ")");
                    return false;
                }
                s->run(64);
            }
            return true;
        }
        static std::string hex4(unsigned v)
        {
            char b[8];
            std::snprintf(b, sizeof b, "%04X", v & 0xFFFF);
            return b;
        }

        /// The IIe waiting for a key: its key loop has read KBD since the last key was taken and since the last
        /// reset. What a line typed before printed is on the screen.
        bool at_key_wait()
        {
            return until([&] { return watch.key_loop_read > std::max(watch.taken, reset_at); });
        }
        /// Something polling KBD from now on (a program's own key loop, not the ROM's).
        bool kbd_polled()
        {
            const uint64_t from = watch.any_read;
            return until([&] { return watch.any_read != from; });
        }
        /// The video card has drawn `n` frames more: with 2, a vblank latched the screen as it is, and a frame was
        /// drawn from it.
        bool frames_drawn(unsigned n = 2)
        {
            const uint64_t from = s->video_frames();
            return until([&] { return s->video_frames() >= from + n; });
        }
        /// Every key change queued on the USB card reported (UsbCard::queued()), and the last key, if any, taken
        /// by the IIe (KEY's strobe clear).
        bool keys_taken()
        {
            UsbCard *usb = s->usb();
            return until([&] { return usb->queued() == 0 && !(usb->peek(UsbCard::KEY) & UsbCard::STROBE); });
        }

        /// Text page 1, row r, as characters (the IIe's screen codes, high bit set when normal).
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
        uint32_t dot(unsigned x, unsigned y) const { return s->video()->frame()[(48 + y * 2) * 640 + 40 + x * 2]; }

        /// Type on the USB keyboard, at the IIe's key wait: each key down until the IIe has taken it, up, then the
        /// next; after the last, until the IIe is waiting for a key again (the line's answer printed).
        void type(const std::string &text)
        {
            UsbCard *usb = s->usb();
            at_key_wait();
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
                else if (ch == ',')
                    usage = 0x36;
                else if (ch == '"')
                    usage = 0x34, shift = true;
                else if (ch == ':')
                    usage = 0x33, shift = true;
                if (shift)
                    usb->queue_key(0xE1, true);
                usb->queue_key(usage, true);
                keys_taken();
                usb->queue_key(usage, false);
                if (shift)
                    usb->queue_key(0xE1, false);
                keys_taken();
            }
            at_key_wait();
        }
        /// A key chord: modifiers held, the key pressed (and taken by the IIe; Ctrl-Delete, Ctrl-Reset, once the
        /// IIe's reset code has read Open and Closed Apple, still held) and let go, the modifiers let go.
        void chord(std::initializer_list<uint8_t> mods, uint8_t key)
        {
            UsbCard *usb = s->usb();
            const bool reset = key == DEL_KEY && std::find(mods.begin(), mods.end(), L_CTRL_KEY) != mods.end();
            const uint64_t read = watch.apple_reads;
            for (uint8_t m : mods)
                usb->queue_key(m, true);
            usb->queue_key(key, true);
            if (reset)
            {
                until([&] { return usb->queued() == 0 && watch.apple_reads != read; });
                reset_at = s->cycles();
            }
            else
                keys_taken();
            usb->queue_key(key, false);
            for (uint8_t m : mods)
                usb->queue_key(m, false);
            keys_taken();
        }

        KeyWatch watch;
        uint64_t reset_at{0}; ///< the IIe's last reset (Apple II mode, Ctrl-Reset), as near as the waits see it

        std::unique_ptr<Session> s;
    };

    constexpr uint8_t L_CTRL = 0xE0, L_ALT = 0xE2, R_ALT = 0xE6, DEL = 0x4C;
} // namespace

TEST(the_enhanced_iie_boots_to_applesoft)
{
    IIe e;
    REQUIRE(e.ok());
    CHECK_EQ(e.s->fixed_hz(), 1'020'484u);
    CHECK_EQ(e.row(0), std::string("               Apple //e"));
    CHECK_EQ(e.row(2).substr(0, 1), std::string("]")); // no disk card: Applesoft's prompt
    if (!e.screen_has("Apple //e"))
        e.dump();
}

TEST(applesoft_answers_on_the_usb_keyboard)
{
    IIe e;
    REQUIRE(e.ok());
    e.type("PRINT 2+2\r");
    CHECK(e.screen_has("]PRINT 2+2"));
    CHECK_EQ(e.row(3), std::string("4"));               // Applesoft: no leading space
    e.type("PRINT \"OO\",1\r");
    CHECK(e.screen_has("OO              1")); // Applesoft's comma: the next 16-column field
    if (e.row(3) != "4")
        e.dump();
}

TEST(ctrl_reset_stays_in_apple_ii_mode)
{
    IIe e;
    REQUIRE(e.ok());
    e.type("10 PRINT 1\r");
    e.chord({L_CTRL}, DEL);                         // Ctrl-Reset: Applesoft keeps its program
    CHECK_EQ(e.s->fixed_hz(), 1'020'484u);
    e.type("LIST\r");
    CHECK(e.screen_has("10  PRINT 1"));
    if (!e.screen_has("10  PRINT 1"))
        e.dump();
}

TEST(ctrl_open_apple_reset_reboots)
{
    IIe e;
    REQUIRE(e.ok());
    e.type("HOME\r");
    REQUIRE(!e.screen_has("Apple //e"));
    e.chord({L_CTRL, L_ALT}, DEL);                  // Open Apple: a cold start of the IIe
    CHECK(e.at_key_wait());                         // to Applesoft's prompt again
    CHECK(e.screen_has("Apple //e"));
    CHECK_EQ(e.s->fixed_hz(), 1'020'484u); // still the IIe: only a hard reset leaves
    if (!e.screen_has("Apple //e"))
        e.dump();
}

TEST(ctrl_closed_apple_reset_runs_the_self_test)
{
    IIe e;
    REQUIRE(e.ok());
    e.chord({L_CTRL, R_ALT}, DEL);                  // Closed Apple: the IIe's built-in diagnostics
    bool done = false;
    for (int i = 0; i < 60 && !done; ++i)           // up to ~10 s of Apple time
    {
        e.run(10 * FRAME * 6);
        done = e.screen_has("System OK") || e.screen_has("RAM") || e.screen_has("MMU") || e.screen_has("IOU");
    }
    CHECK(e.screen_has("System OK"));               // every chip it checks, passed: RAM, MMU, IOU, ROM
    if (!e.screen_has("System OK"))
        e.dump();
}

TEST(the_bell_rings_on_the_speaker_at_its_pitch)
{
    // The IIe beeps once on power-up, and again for Ctrl-G at Applesoft's prompt: BELL2 toggles $C030
    // 192 times, WAIT with A = $0C between (535 cycles) plus its loop's 11: 1,092 cycles a period,
    // 934.5 Hz at the Apple's 1,020,484 Hz, for 0.103 s.
    IIe m;
    REQUIRE(m.ok());
    UsbCard *usb = m.s->usb();
    const uint64_t booted = usb->speaker_toggles();
    CHECK_EQ(booted, 192u); // the power-up beep
    m.s->set_audio_rate(48'000);
    std::vector<float> sound, block(2 * 24'000);
    for (int i = 0; i < 30; ++i)
    {
        if (i == 2)
            m.chord({L_CTRL}, 0x0A); // Ctrl-G
        m.run(FRAME);
        const size_t n = m.s->take_audio(block.data(), 24'000);
        for (size_t k = 0; k < n; ++k)
        {
            CHECK_EQ(block[2 * k], block[2 * k + 1]); // the speaker is in both
            sound.push_back(block[2 * k]);
        }
    }
    CHECK_EQ(usb->speaker_toggles() - booted, 192u);
    std::vector<double> rises; // where it crosses 0 going up, to the fraction of a sample
    for (size_t i = 1; i < sound.size(); ++i)
        if (sound[i - 1] < 0 && sound[i] >= 0 && std::fabs(sound[i] - sound[i - 1]) > 0.1f)
            rises.push_back(static_cast<double>(i - 1) + sound[i - 1] / (sound[i - 1] - sound[i]));
    REQUIRE(rises.size() >= 90);
    const double hz = static_cast<double>(rises.size() - 1) * 48'000.0 / (rises.back() - rises.front());
    const double secs = (rises.back() - rises.front()) / 48'000;
    CHECK(hz > 930 && hz < 939);
    CHECK(secs > 0.095 && secs < 0.105);
    if (hz <= 930 || hz >= 939)
        std::printf("  bell: %zu rises, %.1f Hz over %.3f s\n", rises.size(), hz, secs);
}

TEST(the_boot_screen_drawn_from_the_real_character_rom)
{
    IIe e;
    REQUIRE(e.ok());
    REQUIRE(e.frames_drawn());                      // the screen as the boot left it, drawn
    std::ifstream in(CHARS, std::ios::binary);
    const std::string rom((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    REQUIRE(rom.size() == 0x1000);
    const uint32_t white = VideoCard::rgba(0xFFF), black = VideoCard::rgba(0x000);
    size_t wrong = 0, lit = 0;
    const std::string banner = "Apple //e";
    for (size_t i = 0; i < banner.size(); ++i)        // row 0, from column 15: normal characters ($80 up)
    {
        const unsigned code = 0x80u | static_cast<unsigned char>(banner[i]);
        for (unsigned r = 0; r < 8; ++r)
            for (unsigned b = 0; b < 7; ++b)
            {
                const bool on = !((static_cast<uint8_t>(rom[code * 8 + r]) >> b) & 1);
                lit += on;
                wrong += e.dot(static_cast<unsigned>((15 + i) * 7 + b), r) != (on ? white : black);
            }
    }
    CHECK(lit > 50);
    CHECK_EQ(wrong, size_t{0});
}

TEST(gr_and_plot_on_the_lores_screen)
{
    IIe e;
    REQUIRE(e.ok());
    e.type("GR\r");
    e.type("COLOR=1\r");                             // magenta
    e.type("PLOT 0,0\r");
    e.type("COLOR=12\r");                            // green
    e.type("PLOT 39,39\r");
    REQUIRE(e.frames_drawn());
    CHECK_EQ(e.dot(0, 0), VideoCard::rgba(0xE26));
    CHECK_EQ(e.dot(6, 3), VideoCard::rgba(0xE26));    // the whole 7x4 block
    CHECK_EQ(e.dot(7, 0), VideoCard::rgba(0x000));
    CHECK_EQ(e.dot(39 * 7, 39 * 4), VideoCard::rgba(0x1F4));
    CHECK(e.screen_has("]PLOT 39,39"));               // GR is mixed: the text window under it
}

TEST(hgr_and_hplot_on_the_hires_screen)
{
    IIe e;
    REQUIRE(e.ok());
    e.type("HGR\r");
    e.type("HCOLOR=3\r");                            // white
    e.type("HPLOT 0,0 TO 279,0\r");
    REQUIRE(e.frames_drawn());
    size_t white = 0;
    for (unsigned x = 0; x < 280; ++x)
        white += e.dot(x, 0) == VideoCard::rgba(0xFFF);
    CHECK(white > 270);                               // a white line across the top (the ends can fringe)
    CHECK_EQ(e.dot(140, 1), VideoCard::rgba(0x000));
}

TEST(a_dos_3_3_dsk_boots_and_runs_its_hello_program)
{
    // The owner's DOS 3.3 .dsk fixture: DOS boots from it, then its HELLO
    // program reads on across the disk to load Integer BASIC.
    if (!have(DOS_DSK) || !have(P5))
    {
        std::printf("  SKIP: no disk or Disk II boot PROM among the fixtures\n");
        return;
    }
    IIe e(IIE, DOS_DSK);
    REQUIRE(e.ok());
    int seconds = 0;
    for (; seconds < 20 && !e.screen_has("LOADING INTEGER BASIC"); ++seconds)
        e.run(60 * FRAME);
    CHECK(e.screen_has("DOS VERSION 3.3"));
    CHECK(e.screen_has("LOADING INTEGER BASIC"));
    CHECK(e.s->disk2()->status().spinning);
    if (!e.screen_has("DOS VERSION 3.3"))
        e.dump();
}

TEST(a_woz_boots_to_its_menu)
{
    // The owner's WOZ disk, booting from the
    // disk (its own loader, not DOS's), then its menu, drawn on hi-res page 2.
    if (!have(MENU_WOZ) || !have(P5))
    {
        std::printf("  SKIP: no disk or Disk II boot PROM among the fixtures\n");
        return;
    }
    IIe e(IIE, MENU_WOZ);
    REQUIRE(e.ok());
    unsigned furthest = 0;
    int seconds = 0;
    for (; seconds < 30 && (seconds < 5 || e.s->disk2()->status().spinning); ++seconds)
    {
        e.run(60 * FRAME);
        furthest = std::max<unsigned>(furthest, e.s->disk2()->status().quarter_track[0]);
    }
    CHECK(seconds < 30);                   // it loaded, and the drive stopped
    CHECK(furthest > 100);                 // from all over the disk (track 25 and on)
    const AppleSwitches &sw = *e.s->apple_switches();
    CHECK(!sw.text && sw.hires && sw.page2 && !sw.mixed);
    REQUIRE(e.kbd_polled());                // the menu up, waiting for a key
    REQUIRE(e.frames_drawn());              // and drawn
    // The menu's title in white across the top: lit dots on hi-res rows 18-28.
    size_t lit = 0;
    for (unsigned y = 18; y < 29; ++y)
        for (unsigned x = 0; x < 280; ++x)
            lit += e.dot(x, y) != VideoCard::rgba(0x000);
    CHECK(lit > 800);
    CHECK(!e.s->disk(0)->changed());       // it only read
}

namespace
{
    /// The disk's HELLO goes on to run a menu: let it load, then Ctrl-Reset, which DOS
    /// takes back to the ] prompt.
    void to_dos_prompt(IIe &e)
    {
        for (int i = 0; i < 40 && (i < 8 || e.s->disk2()->status().spinning); ++i)
            e.run(60 * FRAME);
        e.chord({L_CTRL}, DEL);
        e.at_key_wait(); // DOS's ] prompt
    }
} // namespace

TEST(dos_saves_a_program_and_the_disk_reads_back_as_sectors)
{
    if (!have(DOS_DSK) || !have(P5))
    {
        std::printf("  SKIP: no disk or Disk II boot PROM among the fixtures\n");
        return;
    }
    IIe e(IIE, DOS_DSK);
    REQUIRE(e.ok());
    to_dos_prompt(e);
    const auto settle = [&] {
        for (int i = 0; i < 30 && (i < 2 || e.s->disk2()->status().spinning); ++i)
            e.run(60 * FRAME);
    };
    e.type("UNLOCK AIRPLANE\r");                 // the disk is full: room first, the DOS way
    settle();
    e.type("DELETE AIRPLANE\r");
    settle();
    e.type("NEW\r");                             // the menu's program is still in memory
    e.type("10 PRINT 4\r");
    e.type("SAVE OOONE\r");
    settle();
    CHECK(!e.screen_has("DISK FULL"));
    CHECK(e.s->disk(0)->changed());
    e.type("CATALOG\r");                        // DOS reads back what it wrote: a key at each full screen
    for (int page = 0; page < 4 && !e.screen_has(" A 002 OOONE"); ++page)
    {
        e.at_key_wait();                           // a screenful, then DOS waits for a key
        if (!e.screen_has(" A 002 OOONE"))
            e.type(" ");
    }
    CHECK(e.screen_has(" A 002 OOONE"));      // an Applesoft program of 2 sectors, not locked
    if (!e.screen_has(" A 002 OOONE"))
        e.dump();

    std::vector<uint8_t> sectors;
    std::string error;
    CHECK(e.s->disk(0)->to_sectors(DiskImage::Format::Dos, sectors, error)); // still plain sectors
    std::string names;
    for (unsigned s = 15; s >= 1; --s)          // the catalog: track 17, its entries' names at +$03 + 35n
        for (unsigned n = 0; n < 7; ++n)
            for (unsigned k = 0; k < 30; ++k)
                names += static_cast<char>(sectors[(17 * 16 + s) * 256 + 0x0B + 35 * n + 3 + k] & 0x7F);
    CHECK(names.find("OOONE") != std::string::npos);
}

TEST(a_write_protected_disk_says_so_to_dos)
{
    if (!have(DOS_DSK) || !have(P5))
    {
        std::printf("  SKIP: no disk or Disk II boot PROM among the fixtures\n");
        return;
    }
    IIe e(IIE, DOS_DSK);
    REQUIRE(e.ok());
    e.s->disk(0)->set_write_protected(true);
    to_dos_prompt(e);
    e.type("SAVE OOONE\r");
    for (int i = 0; i < 30 && (i < 2 || e.s->disk2()->status().spinning); ++i)
        e.run(60 * FRAME);
    CHECK(e.screen_has("WRITE PROTECTED"));
    CHECK(!e.s->disk(0)->changed());
}

int main()
{
    if (!have(IIE))
    {
        std::printf("SKIP: no enhanced IIe ROM among the fixtures (fixtures/apple2e)\n");
        return SKIP;
    }
    return run_all();
}
