/**
 * @file test_usb.cpp
 * @brief The USB card (hw/design.md, "USB card registers"): keyboard, mouse, game port, speaker.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * The card alone, its "CPU clock" at 1 MHz so a millisecond is 1,000 ticks,
 * then on a backplane machine: its interrupt in IRQH, Pause/Break's /NMI
 * through the Session, and its event FIFO drained by DMA. Revision 2 (the OO-2's, M5): the four gamepads, their
 * registers, numbers and interrupt, and the Session's host side of them.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "cpu6502.h"
#include "dma_controller.h"
#include "machine.h"
#include "session.h"
#include "usb_card.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{

    // HID usages
    constexpr uint8_t A = 0x04, C = 0x06, Z = 0x1D, ONE = 0x1E, TWO = 0x1F, ENTER = 0x28, BACKSPACE = 0x2A,
                      SPACE = 0x2C, MINUS = 0x2D, LBRACKET = 0x2F, SLASH = 0x38, CAPS = 0x39, F1 = 0x3A,
                      PAUSE = 0x48, DEL = 0x4C, RIGHT = 0x4F, LEFT = 0x50, DOWN = 0x51, UP = 0x52, KP1 = 0x59,
                      KP0 = 0x62, LCTRL = 0xE0, LSHIFT = 0xE1, RSHIFT = 0xE5;

    /// A card on its own, run by a CPU clock's cycles (1 MHz unless told).
    struct Card : UsbCard
    {
        explicit Card(uint32_t hz = 1'000'000) : bare(hz) {}
        BareClock bare;
        void run(uint64_t cycles) { bare.run(*this, cycles); }
        /// `ticks` master ticks on: the card's own times (UsbCard::ms(), us()) exactly.
        void wait(timebase::Tick ticks) { advance_to(now() + ticks); }
        /// Press and release: the character it made, strobe and all.
        uint8_t type(uint8_t usage)
        {
            key(usage, true);
            key(usage, false);
            return peek(KEY);
        }
        /// Latch the mouse (a read of MX): MX and MY as the program reads them, signed in relative mode.
        std::pair<int, int> latch_mouse()
        {
            read(MX);
            return {static_cast<int16_t>(peek(MX) | peek(MX + 1) << 8),
                    static_cast<int16_t>(peek(MY) | peek(MY + 1) << 8)};
        }
        /// The mouse's interrupt handler, as OODOS's is, for `span`: about 50 us after ISR's mouse bit is set, it
        /// clears the bit and reads MBTN (or, `read_first`, reads MBTN and then clears it). @return each MBTN read
        std::vector<uint8_t> serve_mouse(timebase::Tick span, bool read_first = false)
        {
            std::vector<uint8_t> seen;
            const timebase::Tick end = now() + span;
            while (now() < end)
                serve_turn(seen, read_first);
            return seen;
        }
        /// serve_mouse() until the card has nothing more for the handler: no button change queued and ISR's mouse
        /// bit clear. Bounded by a second of the card's time: one that never ends so is a failure, said.
        std::vector<uint8_t> serve_mouse_until_idle(bool read_first = false)
        {
            std::vector<uint8_t> seen;
            const timebase::Tick end = now() + ms(1000);
            while (buttons_queued() || (peek(ISR) & IRQ_MOUSE))
            {
                if (now() >= end)
                {
                    fail(__FILE__, __LINE__, "the mouse's changes never all served");
                    break;
                }
                serve_turn(seen, read_first);
            }
            return seen;
        }
        /// The handler's poll: 10 us on, and if ISR's mouse bit is set, served (each MBTN read added to `seen`).
        void serve_turn(std::vector<uint8_t> &seen, bool read_first)
        {
            wait(us(10));
            if (!(peek(ISR) & IRQ_MOUSE))
                return;
            wait(us(50));
            if (!read_first)
                write(ISR, IRQ_MOUSE);
            seen.push_back(read(MBTN));
            if (read_first)
                wait(us(5)), write(ISR, IRQ_MOUSE);
        }
        void set_limits(uint16_t x, uint16_t y)
        {
            write(MAXX, static_cast<uint8_t>(x));
            write(MAXX + 1, static_cast<uint8_t>(x >> 8));
            write(MAXY, static_cast<uint8_t>(y));
            write(MAXY + 1, static_cast<uint8_t>(y >> 8));
        }
    };
} // namespace

TEST(registers_id_devices_and_reset)
{
    Card c;
    CHECK_EQ(c.peek(UsbCard::ID_REG), 0xB1);
    CHECK_EQ(c.peek(UsbCard::DEVICES), 0x03);    // keyboard and mouse
    CHECK_EQ(c.peek(UsbCard::REPEAT), 0x10);
    CHECK_EQ(c.peek(UsbCard::MAXX), 639 & 0xFF);
    CHECK_EQ(c.peek(UsbCard::MAXX + 1), 639 >> 8);
    c.write(UsbCard::REPEAT, 0xFF);
    CHECK_EQ(c.peek(UsbCard::REPEAT), 0x3F);
    c.write(UsbCard::LEDS, 0xFF);
    CHECK_EQ(c.leds(), 0x07);
    c.write(UsbCard::KBCFG, 0xFF);
    CHECK_EQ(c.peek(UsbCard::KBCFG), 0x8F);
    c.write(UsbCard::IEN, 0xFF);
    CHECK_EQ(c.peek(UsbCard::IEN), 0x0F);
    CHECK_EQ(c.peek(0x40), 0xFF);
    c.reset();
    CHECK_EQ(c.peek(UsbCard::KBCFG), 0x00);
    CHECK_EQ(c.peek(UsbCard::REPEAT), 0x10);
}

TEST(cooked_keys_in_the_us_layout_with_the_apples_conventions)
{
    Card c;
    CHECK_EQ(c.type(A), 0x80 | 'A');             // Caps Lock is on at power-up
    c.key(CAPS, true);
    c.key(CAPS, false);
    CHECK(!c.caps_lock());
    CHECK_EQ(c.type(A), 0x80 | 'a');
    CHECK_EQ(c.type(Z), 0x80 | 'z');
    c.key(LSHIFT, true);
    CHECK_EQ(c.type(A), 0x80 | 'A');
    CHECK_EQ(c.type(ONE), 0x80 | '!');
    CHECK_EQ(c.type(TWO), 0x80 | '@');
    CHECK_EQ(c.type(SLASH), 0x80 | '?');
    c.key(LSHIFT, false);
    CHECK_EQ(c.type(ONE), 0x80 | '1');            // Caps Lock leaves digits alone
    c.key(CAPS, true);
    c.key(CAPS, false);
    CHECK_EQ(c.type(ONE), 0x80 | '1');
    c.key(RSHIFT, true);
    CHECK_EQ(c.type(A), 0x80 | 'a');             // Shift undoes Caps Lock on letters
    c.key(RSHIFT, false);
    c.key(LCTRL, true);
    CHECK_EQ(c.type(C), 0x80 | 0x03);            // Ctrl-C
    CHECK_EQ(c.type(LBRACKET), 0x80 | 0x1B);     // Ctrl-[ is ESC
    c.key(LCTRL, false);
    CHECK_EQ(c.type(ENTER), 0x80 | 0x0D);
    CHECK_EQ(c.type(BACKSPACE), 0x80 | 0x08);
    CHECK_EQ(c.type(SPACE), 0x80 | ' ');
    CHECK_EQ(c.type(MINUS), 0x80 | '-');
    CHECK_EQ(c.type(DEL), 0x80 | 0x7F);
    CHECK_EQ(c.type(LEFT), 0x80 | 0x08);         // the Apple's arrows
    CHECK_EQ(c.type(RIGHT), 0x80 | 0x15);
    CHECK_EQ(c.type(DOWN), 0x80 | 0x0A);
    CHECK_EQ(c.type(UP), 0x80 | 0x0B);
    CHECK_EQ(c.type(KP1), 0x80 | '1');
    CHECK_EQ(c.type(KP0), 0x80 | '0');
    c.read(UsbCard::KEYCLR);
    CHECK_EQ(c.type(F1), '0');                   // no character: KEY keeps the last (keypad 0), strobe clear
}

TEST(the_strobe_one_character_and_keyclr)
{
    Card c;
    c.key(A, true);
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'A');
    CHECK_EQ(c.peek(UsbCard::KEYCLR), 0x80 | 'A'); // bit 7 here: a key is held
    c.read(UsbCard::KEYCLR);                       // any access clears the strobe
    CHECK_EQ(c.peek(UsbCard::KEY), 'A');
    c.key(A, false);
    CHECK_EQ(c.peek(UsbCard::KEYCLR), 'A');        // none held
    c.type(Z);
    c.type(C);                                     // a second before the first was read: it replaces it
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'C');
    c.write(UsbCard::KEYCLR, 0);                   // a write clears it too
    CHECK_EQ(c.peek(UsbCard::KEY), 'C');
    c.key(LSHIFT, true);
    CHECK_EQ(c.peek(UsbCard::MODS), 0x02);         // HID bit order
    c.key(RSHIFT, true);
    CHECK_EQ(c.peek(UsbCard::MODS), 0x22);
    CHECK_EQ(c.peek(UsbCard::KEYCLR) & 0x80, 0);   // modifiers are not "a key held"
}

TEST(the_last_key_pressed_repeats_after_the_delay_at_the_rate)
{
    Card c;                                       // REPEAT $10: 500 ms, then every 33 ms
    c.key(A, true);
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(500) - 1);
    CHECK_EQ(c.peek(UsbCard::KEY) & 0x80, 0);
    c.wait(1);
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'A');   // the first repeat
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(33) - 1);
    CHECK_EQ(c.peek(UsbCard::KEY) & 0x80, 0);
    c.wait(1);
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'A');
    c.key(Z, true);                               // a second key takes over
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(500));
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'Z');
    c.key(Z, false);
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(2000));                    // a wait for nothing: four times the repeat delay
    CHECK_EQ(c.peek(UsbCard::KEY) & 0x80, 0);     // released: no more, though A is still down
    c.key(A, false);
    c.write(UsbCard::REPEAT, 0x3F);               // the slowest: 1 s, then every 528 ms
    c.key(ONE, true);
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(1000) - 1);
    CHECK_EQ(c.peek(UsbCard::KEY) & 0x80, 0);
    c.wait(1);
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | '1');
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(528));
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | '1');
}

TEST(host_keys_arrive_at_the_usb_polling_pace)
{
    Card c;
    c.queue_key(A, true);                         // the line is free: at once
    c.queue_key(A, false);
    c.queue_key(Z, true);                         // a burst, as a page can send in one frame
    c.queue_key(Z, false);
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'A');
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 2);
    c.wait(UsbCard::ms(8) - 1);
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 2);        // the next report: 8 ms on
    c.wait(1);
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 4);        // A up
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(8));
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'Z');   // Z, not lost behind A
    c.wait(UsbCard::ms(8));
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 8);
    c.wait(UsbCard::ms(100));
    c.queue_key(C, true);                         // quiet a while: at once again
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'C');
}

TEST(a_queued_character_waits_for_the_last_to_be_taken)
{
    Card c;
    for (const uint8_t u : {A, Z, C})            // a paste: three characters at once
    {
        c.queue_key(u, true);
        c.queue_key(u, false);
    }
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'A');
    c.wait(UsbCard::ms(8));                               // A up
    c.wait(UsbCard::ms(8));
    c.wait(UsbCard::ms(8));
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'A');   // Z waits: nobody has taken A
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 4);        // A down and up; everything behind Z waits too
    c.read(UsbCard::KEYCLR);
    c.wait(1);
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'Z');   // taken: the next at once
    c.wait(UsbCard::ms(8));                               // Z up
    c.wait(UsbCard::ms(250) - UsbCard::ms(8) - 2);
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'Z');   // software that never takes it...
    c.wait(2);
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'C');   // ...gets the next after 250 ms anyway

    c.wait(UsbCard::ms(8));                               // C up
    c.wait(UsbCard::ms(100));
    c.queue_key(A, true);                         // a lone key, KEY still full: at once, as a person types
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'A');
    c.queue_key(A, false);
    c.queue_key(LCTRL, true);
    c.queue_key(DEL, true);                       // Ctrl-Reset in a burst: not held back
    c.wait(UsbCard::ms(8));
    c.wait(UsbCard::ms(8));
    c.wait(UsbCard::ms(8));
    CHECK(c.take_reset());
}

TEST(a_paste_stopped_drops_what_is_queued_and_lets_go_of_the_keys)
{
    Card c;
    for (const uint8_t u : {A, Z, C})            // a paste: three characters at once
    {
        c.queue_key(u, true);
        c.queue_key(u, false);
    }
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'A');   // A down at once; A up and the rest queued
    CHECK_EQ(c.queued(), 5u);
    c.drop_queue();
    CHECK_EQ(c.queued(), 0u);
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 4);        // A down, and up: nothing is left held
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(1000));                    // a wait for nothing: past the repeat delay and 250 ms hand-over
    CHECK_EQ(c.peek(UsbCard::KEY), 'A');          // no Z, no C, no repeat
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 4);
    c.queue_key(C, true);                         // the keyboard as before
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'C');
}

namespace
{
    /// Text typed as the headless emulator and the test API type it (UsbCard::queue_typed()): all queued at once.
    void queue_text(UsbCard &c, const std::string &text)
    {
        for (const char ch : text)
        {
            if (ch == ' ')
                c.queue_typed(SPACE, false);
            else
                c.queue_typed(static_cast<uint8_t>(A + (std::tolower(ch) - 'a')), std::isupper(ch) != 0);
        }
    }
    /// A program reading KEY as the characters come, until the queue has gone: what it got.
    std::string take_typed(UsbCard &c)
    {
        std::string got;
        for (int t = 0; t < 4000 && (c.queued() || t < 50); ++t)
        {
            c.advance_to(c.now() + UsbCard::ms(1));
            if (c.peek(UsbCard::KEY) & 0x80)
            {
                got += static_cast<char>(c.peek(UsbCard::KEY) & 0x7F);
                c.read(UsbCard::KEYCLR);
            }
        }
        return got;
    }
} // namespace

TEST(typed_text_comes_out_as_given_with_caps_lock_on_from_power_up)
{
    // ooe-6502 issue 66: the OO-2's card starts with Caps Lock on; typed text is exact whatever it is.
    UsbCard c(2, UsbCard::FW_1_1);
    REQUIRE(c.caps_lock());
    queue_text(c, "ECHO MixedCase");
    CHECK_EQ(take_typed(c), std::string("ECHO MixedCase"));
    CHECK(c.caps_lock()); // the card's state is left as it was
}

TEST(typed_text_comes_out_as_given_on_the_unversioned_card)
{
    // ooe-6502 issue 73: the unversioned card starts with Caps Lock on and its light dark (LEDS is software's), so a
    // letter's Shift goes by the card's Caps Lock, not the light, or every letter comes out the other case.
    UsbCard c(2);
    REQUIRE(c.caps_lock());
    REQUIRE((c.leds() & UsbCard::LED_CAPS) == 0);
    queue_text(c, "ECHO MixedCase");
    CHECK_EQ(take_typed(c), std::string("ECHO MixedCase"));
}

TEST(typed_text_comes_out_as_given_on_firmware_1_0)
{
    // ooe-6502 issue 73: as on the unversioned card, firmware 1.0's light is software's; typing goes by Caps Lock.
    UsbCard c(2, UsbCard::FW_1_0);
    REQUIRE(c.caps_lock());
    REQUIRE((c.leds() & UsbCard::LED_CAPS) == 0);
    queue_text(c, "ECHO MixedCase");
    CHECK_EQ(take_typed(c), std::string("ECHO MixedCase"));
}

TEST(typed_text_comes_out_as_given_after_a_caps_lock_key)
{
    // The Caps Lock key still turns Caps Lock over, and text typed after it is still exact: also when the key is
    // queued among the text, so each letter's Shift is decided at its turn.
    UsbCard c(2, UsbCard::FW_1_1);
    c.queue_key(CAPS, true);
    c.queue_key(CAPS, false);
    queue_text(c, "ECHO MixedCase");
    CHECK_EQ(take_typed(c), std::string("ECHO MixedCase"));
    CHECK(!c.caps_lock());
    queue_text(c, "ECHO Mixed");
    c.queue_key(CAPS, true);
    c.queue_key(CAPS, false);
    queue_text(c, "Case");
    CHECK_EQ(take_typed(c), std::string("ECHO MixedCase"));
    CHECK(c.caps_lock());
}

TEST(raw_events_every_press_and_release_in_a_fifo_with_drq)
{
    Card c;
    CHECK(!c.drq());
    c.key(LSHIFT, true);
    c.key(A, true);
    c.key(A, false);
    c.key(A, false);                              // no change: no event
    c.key(LSHIFT, false);
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 8);
    CHECK(c.drq());
    const std::vector<uint8_t> want = {0xE1, 0x00, A, 0x00, A, 0x80, 0xE1, 0x80};
    std::vector<uint8_t> got;
    got.push_back(c.read(UsbCard::EVENT));
    got.push_back(c.read(UsbCard::EVENT));
    got.push_back(c.dack_read(false));            // DMA takes them the same way
    for (int i = 0; i < 5; ++i)
        got.push_back(c.read(UsbCard::EVENT));
    CHECK(got == want);
    CHECK(!c.drq());
    CHECK_EQ(c.read(UsbCard::EVENT), 0);
    for (unsigned u = 0x04; u < 0x04 + 70; ++u)   // 70 presses: 140 bytes into 128
        c.key(static_cast<uint8_t>(u), true);
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 128);
    c.read(UsbCard::EVENT);                       // one byte taken: 127, room for half an event...
    c.key(0x50, true);
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 127);      // ...which is no room: dropped whole
    for (int i = 0; i < 125; ++i)
        c.read(UsbCard::EVENT);
    CHECK_EQ(c.read(UsbCard::EVENT), 0x04 + 63);  // the 64th, whole: the rest were dropped
    CHECK_EQ(c.read(UsbCard::EVENT), 0x00);
}

TEST(the_mouse_relative_sums_latched_together)
{
    Card c;
    c.mouse_move(5, -3);
    c.mouse_move(10, -1);
    c.mouse_wheel(-2);
    c.mouse_buttons(0x05);
    CHECK_EQ(c.peek(UsbCard::MBTN), 0x05);
    CHECK_EQ(c.read(UsbCard::MX), 15);            // reading MX latches all three
    c.mouse_move(100, 100);                       // after the latch: the next sums
    CHECK_EQ(c.peek(UsbCard::MX + 1), 0);
    CHECK_EQ(c.peek(UsbCard::MY), static_cast<uint8_t>(-4));
    CHECK_EQ(c.peek(UsbCard::MY + 1), 0xFF);
    CHECK_EQ(c.peek(UsbCard::MWHEEL), static_cast<uint8_t>(-2));
    CHECK_EQ(c.read(UsbCard::MX), 100);
    CHECK_EQ(c.peek(UsbCard::MWHEEL), 0);
    c.read(UsbCard::MX);
    CHECK_EQ(c.peek(UsbCard::MX), 0);             // nothing moved since
    c.mouse_wheel(500);
    c.read(UsbCard::MX);
    CHECK_EQ(c.peek(UsbCard::MWHEEL), 127);       // saturates
}

TEST(the_mouse_absolute_position_clamped_to_the_limits)
{
    Card c;
    c.write(UsbCard::MCTRL, UsbCard::ABSOLUTE);
    c.write(UsbCard::MAXX, 319 & 0xFF);
    c.write(UsbCard::MAXX + 1, 319 >> 8);
    c.write(UsbCard::MAXY, 239);
    c.write(UsbCard::MAXY + 1, 0);
    c.mouse_to(200, 100);
    c.read(UsbCard::MX);
    CHECK_EQ(c.peek(UsbCard::MX), 200);
    CHECK_EQ(c.peek(UsbCard::MY), 100);
    c.mouse_move(500, -500);                      // past the corner: held at it
    c.read(UsbCard::MX);
    CHECK_EQ(c.peek(UsbCard::MX) | c.peek(UsbCard::MX + 1) << 8, 319);
    CHECK_EQ(c.peek(UsbCard::MY), 0);
    c.mouse_to(-5, 1000);
    c.read(UsbCard::MX);
    CHECK_EQ(c.peek(UsbCard::MX), 0);
    CHECK_EQ(c.peek(UsbCard::MY), 239);
}

// A host with only a pointer (the Mac app's window, the web page's canvas) gives points. A program in relative mode
// that leaves MAXX and MAXY at 0, as OODOS 2.5's D-Flat does, must still get the pointer's movement.
TEST(relative_mode_takes_the_hosts_points_as_movement_past_the_limits)
{
    using P = std::pair<int, int>;
    Card c;
    c.set_limits(0, 0);
    c.mouse_to(200, 100);                         // the first point: where the host's pointer is, no jump from (0,0)
    CHECK_EQ(c.peek(UsbCard::ISR) & UsbCard::IRQ_MOUSE, 0);
    CHECK(c.latch_mouse() == P(0, 0));
    c.mouse_to(150, 120);
    CHECK_EQ(c.peek(UsbCard::ISR) & UsbCard::IRQ_MOUSE, UsbCard::IRQ_MOUSE);
    CHECK(c.latch_mouse() == P(-50, 20));
    c.mouse_to(160, 120);                         // summed until the program latches them
    c.mouse_to(170, 110);
    c.mouse_move(1, 1);
    CHECK(c.latch_mouse() == P(21, -9));
}

TEST(a_change_of_mode_or_a_reset_starts_the_hosts_points_again)
{
    using P = std::pair<int, int>;
    Card c;
    c.set_limits(0, 0);
    c.mouse_to(10, 10);
    c.write(UsbCard::MCTRL, UsbCard::ABSOLUTE);   // absolute and back: the host's pointer starts again
    c.set_limits(319, 239);
    c.mouse_to(500, 300);                         // absolute mode still holds the point to MAXX, MAXY
    CHECK(c.latch_mouse() == P(319, 239));
    c.write(UsbCard::MCTRL, 0);
    c.set_limits(0, 0);
    c.mouse_to(200, 100);
    CHECK(c.latch_mouse() == P(0, 0));
    c.mouse_to(150, 120);
    CHECK(c.latch_mouse() == P(-50, 20));
    c.write(UsbCard::MCTRL, 0);                   // the same mode again: no change, the points run on
    c.mouse_to(155, 120);
    CHECK(c.latch_mouse() == P(5, 0));
    c.bus_reset();                                // /RESET: relative mode, and the host's pointer starts again
    c.mouse_to(400, 400);
    CHECK(c.latch_mouse() == P(0, 0));
    c.mouse_to(390, 401);
    CHECK(c.latch_mouse() == P(-10, 1));
    c.write(UsbCard::MCTRL, UsbCard::ABSOLUTE);   // the position followed the points: absolute mode finds it there
    CHECK(c.latch_mouse() == P(390, 401));
    c.write(UsbCard::MCTRL, 0);
    c.reset();                                    // power-on: the same
    c.mouse_to(20, 20);
    CHECK(c.latch_mouse() == P(0, 0));
}

TEST(a_press_and_its_release_sent_together_are_both_seen)
{
    // A slow host can hand the card a press and its release with no machine time between them (both in one gap
    // between runs): the machine must still see the press, then the release, each with its interrupt.
    for (const bool read_first : {false, true})
    {
        Card c;
        c.mouse_buttons(1);
        c.mouse_buttons(0);
        CHECK_EQ(c.peek(UsbCard::MBTN), 1);       // the press at once; the release waits its turn
        CHECK_EQ(c.buttons_queued(), 1u);
        CHECK_EQ(c.serve_mouse_until_idle(read_first), (std::vector<uint8_t>{1, 0}));
        CHECK_EQ(c.buttons_queued(), 0u);
    }
    Card c;                                       // the release is made once MBTN is read and 1 ms has passed
    c.mouse_buttons(1);
    c.mouse_buttons(0);
    c.wait(UsbCard::ms(2));
    CHECK_EQ(c.peek(UsbCard::MBTN), 1);           // not read: held (up to 10 ms)
    c.write(UsbCard::ISR, UsbCard::IRQ_MOUSE);
    CHECK_EQ(c.read(UsbCard::MBTN), 1);
    c.wait(1);
    CHECK_EQ(c.peek(UsbCard::MBTN), 0);
    CHECK_EQ(c.peek(UsbCard::ISR), UsbCard::IRQ_MOUSE);
}

TEST(quick_clicks_and_a_double_click_each_seen_in_order)
{
    Card c;
    for (const int b : {1, 0, 1, 0})              // a double-click, all in one gap
        c.mouse_buttons(static_cast<uint8_t>(b));
    CHECK_EQ(c.serve_mouse_until_idle(), (std::vector<uint8_t>{1, 0, 1, 0}));
    for (const int b : {2, 0, 1, 0, 2, 0})        // three clicks 30 us apart: quicker than the handler
    {
        c.mouse_buttons(static_cast<uint8_t>(b));
        c.wait(UsbCard::us(30));
    }
    CHECK_EQ(c.serve_mouse_until_idle(), (std::vector<uint8_t>{2, 0, 1, 0, 2, 0}));
    c.wait(UsbCard::ms(50));                      // a person's pace
    c.mouse_buttons(1);                           // a person's click, the last long seen: at once, both ways
    CHECK_EQ(c.peek(UsbCard::MBTN), 1);
    CHECK_EQ(c.serve_mouse_until_idle(), (std::vector<uint8_t>{1}));
    c.wait(UsbCard::ms(50));                      // held as a person holds it
    c.mouse_buttons(0);
    CHECK_EQ(c.peek(UsbCard::MBTN), 0);
}

TEST(a_held_button_and_a_drag_are_as_the_host_has_them)
{
    Card c;
    c.mouse_buttons(1);
    // Held: one change, MBTN stays. A wait for nothing, 500 ms: far past the 10 ms a held change waits.
    CHECK_EQ(c.serve_mouse(UsbCard::ms(500)), (std::vector<uint8_t>{1}));
    CHECK_EQ(c.peek(UsbCard::MBTN), 1);
    for (int i = 0; i < 10; ++i)                  // dragged: movement at once, every time, the button held
    {
        c.mouse_move(3, -2);
        CHECK_EQ(c.peek(UsbCard::ISR), UsbCard::IRQ_MOUSE);
        CHECK_EQ(c.latch_mouse(), (std::pair<int, int>{3, -2}));
        CHECK_EQ(c.serve_mouse_until_idle(), (std::vector<uint8_t>{1}));
    }
    c.mouse_buttons(0);                           // let go
    CHECK_EQ(c.peek(UsbCard::MBTN), 0);
    CHECK_EQ(c.buttons_queued(), 0u);
    CHECK_EQ(c.serve_mouse_until_idle(), (std::vector<uint8_t>{0}));

    c.wait(UsbCard::ms(50));                      // a person's pace
    c.mouse_buttons(1);                           // a press, a move and the release in one gap: the move is
    c.mouse_move(4, 0);                           // summed at once, behind the press; the release waits
    c.mouse_buttons(0);
    CHECK_EQ(c.latch_mouse(), (std::pair<int, int>{4, 0}));
    CHECK_EQ(c.serve_mouse_until_idle(), (std::vector<uint8_t>{1, 0}));
}

TEST(a_program_that_never_reads_mbtn_has_the_buttons_after_10_ms)
{
    Card c;
    c.mouse_buttons(1);
    c.mouse_buttons(0);
    c.wait(UsbCard::ms(10) - 1);
    CHECK_EQ(c.peek(UsbCard::MBTN), 1);
    c.wait(1);
    CHECK_EQ(c.peek(UsbCard::MBTN), 0);           // nobody read the press: the release anyway
    c.wait(UsbCard::ms(50));
    c.mouse_buttons(1);                           // at a person's pace, at once each time
    CHECK_EQ(c.peek(UsbCard::MBTN), 1);
    c.wait(UsbCard::ms(50));
    c.mouse_buttons(0);
    CHECK_EQ(c.peek(UsbCard::MBTN), 0);
}

TEST(past_its_bound_the_queue_keeps_the_hosts_last_buttons)
{
    for (const uint8_t last : {uint8_t{0}, uint8_t{1}})
    {
        Card c;
        c.mouse_buttons(1);                       // made at once; the rest queue
        uint8_t b = 1;
        for (int i = 0; i < 20; ++i)
            c.mouse_buttons(b ^= 1);
        c.mouse_buttons(last);
        CHECK(c.buttons_queued() <= UsbCard::BUTTONS_QUEUED);
        const std::vector<uint8_t> seen = c.serve_mouse_until_idle();
        CHECK_EQ(c.buttons_queued(), 0u);
        CHECK(seen.size() <= UsbCard::BUTTONS_QUEUED + 1);
        CHECK_EQ(seen.back(), last);              // ends where the host's buttons are
        CHECK_EQ(c.peek(UsbCard::MBTN), last);
        for (size_t i = 1; i < seen.size(); ++i)
            CHECK(seen[i] != seen[i - 1]);        // every one a change
    }
}

TEST(the_558_paddles_time_11_us_a_count_buttons_and_the_speaker)
{
    Card c;
    c.set_paddle(0, 100);                         // 1.1 ms
    c.set_paddle(1, 0);
    c.set_paddle(3, 255);                         // 2.805 ms
    CHECK_EQ(c.peek(UsbCard::PADDLE0), 100);
    CHECK_EQ(c.peek(UsbCard::PADDLE0 + 3), 255);
    CHECK_EQ(c.peek(UsbCard::GAME) & 0x0F, 0);    // not triggered
    c.write(UsbCard::PTRIG, 0);
    CHECK_EQ(c.peek(UsbCard::GAME) & 0x0F, 0x09); // 0 and 3 timing; 1 and 2 (at 0) already done
    c.wait(UsbCard::us(1100) - 1);
    CHECK_EQ(c.peek(UsbCard::GAME) & 0x0F, 0x09);
    c.wait(1);
    CHECK_EQ(c.peek(UsbCard::GAME) & 0x0F, 0x08);
    c.wait(UsbCard::us(2805) - UsbCard::us(1100));
    CHECK_EQ(c.peek(UsbCard::GAME) & 0x0F, 0x00);
    c.read(UsbCard::PTRIG);                       // a read triggers too, like $C070
    CHECK_EQ(c.peek(UsbCard::GAME) & 0x0F, 0x09);
    c.set_game_buttons(0x05);
    CHECK_EQ(c.peek(UsbCard::GAME) >> 4, 0x05);
    const uint64_t s = c.speaker_toggles();
    c.read(UsbCard::SPKR);
    c.write(UsbCard::SPKR, 0);
    CHECK_EQ(c.speaker_toggles(), s + 2);
}

TEST(interrupts_pend_whatever_ien_says)
{
    Card c;
    c.type(A);
    CHECK_EQ(c.peek(UsbCard::ISR), UsbCard::IRQ_KEY);
    CHECK(!c.irq());
    c.write(UsbCard::IEN, UsbCard::IRQ_KEY | UsbCard::IRQ_MOUSE | UsbCard::IRQ_GAME);
    CHECK(c.irq());
    c.write(UsbCard::ISR, UsbCard::IRQ_KEY);
    CHECK(!c.irq());
    c.mouse_move(1, 0);
    CHECK_EQ(c.peek(UsbCard::ISR), UsbCard::IRQ_MOUSE);
    c.write(UsbCard::ISR, 0xFF);
    c.mouse_buttons(0);                           // no change: nothing
    c.mouse_move(0, 0);
    CHECK_EQ(c.peek(UsbCard::ISR), 0);
    c.set_game_buttons(1);
    CHECK_EQ(c.peek(UsbCard::ISR), UsbCard::IRQ_GAME);
}

TEST(a_key_interrupts_with_the_fifo_full_and_on_a_repeat)
{
    Card c;
    c.write(UsbCard::IEN, UsbCard::IRQ_KEY);
    for (int i = 0; i < 40; ++i)                  // 80 events: the FIFO fills at 64, and nobody drains it
    {
        c.type(A);
        c.write(UsbCard::ISR, UsbCard::IRQ_KEY);  // an IRQ reader that takes KEY, never EVENT
    }
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 128);
    c.key(Z, true);                               // still heard: KEY has it, and so does ISR
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'Z');
    CHECK(c.irq());
    c.write(UsbCard::ISR, UsbCard::IRQ_KEY);
    c.wait(UsbCard::ms(500));                             // the repeat: a new character in KEY interrupts too
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 'Z');
    CHECK(c.irq());
}

TEST(ctrl_at_is_nul_on_the_press_as_on_the_repeat)
{
    Card c;
    c.key(LCTRL, true);
    c.key(LSHIFT, true);
    c.key(TWO, true);                             // Ctrl-@
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80);         // NUL, strobed
    c.read(UsbCard::KEYCLR);
    c.wait(UsbCard::ms(500));
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80);         // and the same on the repeat
}

TEST(ctrl_with_the_lower_case_column_cooks_as_a_terminal_does)
{
    Card c;
    c.key(LCTRL, true);
    c.type(0x35);                                 // Ctrl-`: NUL, as Ctrl-@
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80);
    c.key(LSHIFT, true);
    c.type(0x2F);                                 // Ctrl-{: ESC, as Ctrl-[
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 0x1B);
    c.type(0x35);                                 // Ctrl-~: RS, as Ctrl-^
    CHECK_EQ(c.peek(UsbCard::KEY), 0x80 | 0x1E);
}

TEST(new_mouse_limits_clamp_the_position_at_once)
{
    Card c;
    c.write(UsbCard::MCTRL, UsbCard::ABSOLUTE);
    c.mouse_to(600, 400);
    c.write(UsbCard::MAXX, 255);                  // 639 -> 511 on the way to 255
    c.write(UsbCard::MAXX + 1, 0);
    c.write(UsbCard::MAXY, 191);
    c.write(UsbCard::MAXY + 1, 0);
    c.read(UsbCard::MX);
    CHECK_EQ(c.peek(UsbCard::MX) | c.peek(UsbCard::MX + 1) << 8, 255);
    CHECK_EQ(c.peek(UsbCard::MY) | c.peek(UsbCard::MY + 1) << 8, 191);
}

TEST(a_limit_raised_across_a_byte_takes_hold_on_its_high_byte)
{
    Card c;
    c.write(UsbCard::MCTRL, UsbCard::ABSOLUTE);
    c.write(UsbCard::MAXX, 511 & 0xFF);
    c.write(UsbCard::MAXX + 1, 511 >> 8);
    c.mouse_to(500, 0);
    c.write(UsbCard::MAXX, 512 & 0xFF);           // 511 -> 256 for a moment: the low byte alone
    c.write(UsbCard::MAXX + 1, 512 >> 8);         // must not clamp
    c.read(UsbCard::MX);
    CHECK_EQ(c.peek(UsbCard::MX) | c.peek(UsbCard::MX + 1) << 8, 500);
    c.mouse_to(512, 0);
    c.read(UsbCard::MX);
    CHECK_EQ(c.peek(UsbCard::MX) | c.peek(UsbCard::MX + 1) << 8, 512);
}

TEST(bus_reset_puts_the_registers_back_and_keeps_the_host_side)
{
    Card c;
    c.write(UsbCard::IEN, 0x0F);
    c.write(UsbCard::KBCFG, 0x80);
    c.write(UsbCard::REPEAT, 0x3F);
    c.write(UsbCard::MCTRL, UsbCard::ABSOLUTE);
    c.write(UsbCard::MAXX, 100);
    c.key(LSHIFT, true);                          // held through it
    c.type(A);
    CHECK(c.irq());
    c.bus_reset();
    CHECK(!c.irq());
    CHECK_EQ(c.peek(UsbCard::IEN), 0);
    CHECK_EQ(c.peek(UsbCard::ISR), 0);
    CHECK_EQ(c.peek(UsbCard::KBCFG), 0);
    CHECK_EQ(c.peek(UsbCard::REPEAT), 0x10);
    CHECK_EQ(c.peek(UsbCard::MCTRL), 0);
    CHECK_EQ(c.peek(UsbCard::MAXX), 639 & 0xFF);
    CHECK_EQ(c.peek(UsbCard::EVCOUNT), 0);
    CHECK_EQ(c.peek(UsbCard::MODS), 0x02);        // the keyboard didn't let go of Shift
    CHECK(c.caps_lock());
}

TEST(ctrl_delete_is_ctrl_reset_and_gui_or_alt_are_the_apple_keys)
{
    Card c;
    CHECK_EQ(c.type(DEL), 0x80 | 0x7F);           // Delete alone: DEL
    CHECK(!c.take_reset());
    c.read(UsbCard::KEYCLR);
    c.key(LCTRL, true);
    c.type(DEL);
    CHECK(c.take_reset());                        // Ctrl-Delete: /RESET, once
    CHECK(!c.take_reset());
    CHECK_EQ(c.peek(UsbCard::KEY) & 0x80, 0);     // and no character
    c.key(LCTRL, false);
    CHECK_EQ(c.apple_keys(), 0);
    c.key(0xE2, true);                            // left Alt: Open Apple
    CHECK_EQ(c.apple_keys(), 1);
    c.key(0xE7, true);                            // right GUI: Closed Apple
    CHECK_EQ(c.apple_keys(), 3);
    c.key(0xE2, false);
    c.key(0xE3, true);                            // left GUI: Open Apple too
    CHECK_EQ(c.apple_keys(), 3);
    c.key(0xE7, false);
    c.key(0xE3, false);
    c.key(0xE6, true);                            // right Alt: Closed Apple
    CHECK_EQ(c.apple_keys(), 2);
}

TEST(pause_break_pulls_nmi_only_with_kbcfg_bit_7)
{
    Card c;
    c.type(PAUSE);
    CHECK(!c.take_nmi());
    c.write(UsbCard::KBCFG, UsbCard::NMI_ON_PAUSE);
    c.type(PAUSE);
    CHECK(c.take_nmi());
    CHECK(!c.take_nmi());                         // once
}

namespace
{
    constexpr uint32_t APPLE_HZ = 1'020'484, RATE = 48'000;

    /// A card with the speaker's sound on, at the Apple's clock.
    Card speaker_card()
    {
        Card u(APPLE_HZ);
        u.set_audio_rate(RATE);
        return u;
    }

    /// Toggle the speaker every `half` cycles, `toggles` times; then collect everything.
    std::vector<float> square(Card &u, unsigned half, unsigned toggles, uint64_t after = 0)
    {
        std::vector<float> out, block(RATE);
        auto collect = [&] {
            const size_t n = u.take_audio(block.data(), block.size());
            out.insert(out.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(n));
        };
        for (unsigned i = 0; i < toggles; ++i)
        {
            u.run(half);
            u.read(UsbCard::SPKR);
            if (i % 100 == 0) // often: half a second waits at most
                collect();
        }
        u.run(after);
        collect();
        return out;
    }

    float rms(const std::vector<float> &v, size_t from, size_t to)
    {
        double sq = 0;
        for (size_t i = from; i < to; ++i)
            sq += static_cast<double>(v[i]) * v[i];
        return static_cast<float>(std::sqrt(sq / static_cast<double>(to - from)));
    }
} // namespace

TEST(the_speaker_a_toggle_every_510_cycles_is_1_khz_at_its_level)
{
    Card u = speaker_card();
    const auto s = square(u, 510, 1000, APPLE_HZ / 4); // half a second, then a quarter of quiet
    const size_t tone = RATE / 2;
    const uint64_t want = (510'000 + APPLE_HZ / 4) * uint64_t{RATE} / APPLE_HZ; // whole samples of the cycles run
    CHECK(s.size() + 1 >= want && s.size() <= want);
    unsigned rises = 0;
    for (size_t i = RATE / 20; i < tone; ++i)
        rises += s[i - 1] < 0 && s[i] >= 0;
    const double hz = rises / (0.5 - 0.05);
    CHECK(hz > 995 && hz < 1006); // 1,020,484 / 1,020: 1,000.5 Hz
    float peak = 0;
    for (size_t i = RATE / 20; i < tone; ++i)
        peak = std::fmax(peak, std::fabs(s[i]));
    CHECK(peak > 0.19f && peak < 0.215f); // +-0.2, with the high-pass's droop
    CHECK(rms(s, s.size() - 1000, s.size()) < 0.002f); // left alone, it dies away
    CHECK_EQ(u.speaker_toggles(), 1000u);
}

TEST(the_speaker_one_toggle_is_one_click_and_two_on_a_cycle_are_none)
{
    Card one = speaker_card();
    auto s = square(one, 2'000, 1, APPLE_HZ / 10);
    size_t at = 0;
    for (size_t i = 0; i < s.size(); ++i)
        if (std::fabs(s[i]) > std::fabs(s[at]))
            at = i;
    CHECK(std::fabs(s[at]) > 0.35f); // the step: 0.4, high-passed
    CHECK(std::fabs(s.back()) < 0.01f); // gone again in 100 ms (20 Hz)
    Card two = speaker_card();
    two.run(2'000);
    two.read(UsbCard::SPKR);
    two.write(UsbCard::SPKR, 0); // the same cycle: back where it was
    two.run(APPLE_HZ / 10);
    std::vector<float> out(RATE);
    out.resize(two.take_audio(out.data(), out.size()));
    CHECK(!out.empty());
    CHECK_EQ(rms(out, 0, out.size()), 0.0f);
}

TEST(the_speaker_averages_each_sample_so_a_tone_past_hearing_is_quiet)
{
    // 46 kHz, toggled every 11 cycles: averaged over each 21-cycle sample it nearly cancels; sampled at a point it would alias loud.
    Card u = speaker_card();
    const auto s = square(u, 11, 40'000);
    CHECK(rms(s, s.size() / 4, s.size()) < 0.06f);
}

TEST(the_speaker_makes_a_second_of_samples_a_second_at_any_clock_and_none_when_off)
{
    for (const uint32_t hz : {APPLE_HZ, BARE_HZ})
    {
        Card u(hz);
        u.set_audio_rate(RATE);
        std::vector<float> block(RATE);
        size_t n = 0;
        for (int i = 0; i < 4; ++i) // in quarters: half a second waits at most
        {
            u.run(hz / 4);
            n += u.take_audio(block.data(), block.size());
        }
        CHECK(n >= RATE - 1 && n <= RATE);
    }
    Card off;
    off.read(UsbCard::SPKR);
    off.run(APPLE_HZ);
    std::vector<float> block(RATE);
    CHECK_EQ(off.take_audio(block.data(), block.size()), 0u);
    CHECK_EQ(off.speaker_toggles(), 1u);
}

TEST(the_speaker_keeps_half_a_second_and_its_place_while_nobody_listens)
{
    Card u = speaker_card();
    u.run(2 * APPLE_HZ); // nobody collecting: the oldest go
    std::vector<float> block(2 * RATE);
    CHECK_EQ(u.take_audio(block.data(), block.size()), size_t{RATE / 2});
    // Toggled with the sound off, the flip-flop still moves: high now, so the next toggle is a step down.
    Card v(APPLE_HZ);
    v.read(UsbCard::SPKR);
    v.set_audio_rate(RATE);
    v.run(1'000);
    v.read(UsbCard::SPKR);
    v.run(APPLE_HZ / 100);
    const size_t n = v.take_audio(block.data(), block.size());
    REQUIRE(n > 100);
    CHECK_EQ(block[0], 0.0f); // turned on at rest: no click
    CHECK(*std::min_element(block.begin(), block.begin() + static_cast<std::ptrdiff_t>(n)) < -0.35f); // a step of -0.4
    CHECK(*std::max_element(block.begin(), block.begin() + static_cast<std::ptrdiff_t>(n)) <= 0.0f);
}

TEST(the_speakers_time_runs_on_through_a_reset)
{
    Card u = speaker_card();
    u.run(APPLE_HZ / 10);
    u.reset(); // Ctrl-Reset: the card's own clock starts again, the speaker's doesn't
    u.run(APPLE_HZ / 10);
    std::vector<float> block(RATE);
    const size_t n = u.take_audio(block.data(), block.size());
    CHECK(n >= RATE / 5 - 1 && n <= RATE / 5);
}

namespace
{
    std::unique_ptr<Machine> backplane(std::string &error, const std::string &more = "")
    {
        return Machine::build("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF module=0\n"
                              "usb 580-5FF space=io name=usb irq" + more + "\n",
                              "usb.machine", {}, error);
    }
} // namespace

TEST(on_the_backplane_a_key_interrupt_is_irqh_bit_3)
{
    std::string error;
    auto m = backplane(error);
    REQUIRE(m != nullptr);
    UsbCard *usb = m->find<UsbCard>();
    REQUIRE(usb != nullptr);
    Decoder &bus = m->bus();
    CHECK_EQ(bus.peek(0xC5FF), 0xB1);
    bus.write(0xC5B0, UsbCard::IRQ_KEY);          // IEN
    usb->key(0x04, true);
    CHECK(bus.irq());
    CHECK_EQ(bus.peek(0xC689), 0xF7);             // IRQH: bit 3 low
    CHECK_EQ(bus.read(0xC580), 0x80 | 'A');
}

TEST(dma_drains_the_event_fifo_on_its_drq)
{
    std::string error;
    auto m = Machine::build("cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF module=0\n"
                            "dma 400-47F space=io name=dma irq\nusb 580-5FF space=io name=usb irq drq\n",
                            "usb.machine", {}, error);
    REQUIRE(m != nullptr);
    UsbCard *usb = m->find<UsbCard>();
    Decoder &bus = m->bus();
    usb->key(0x04, true);
    usb->key(0x04, false);
    // channel 2 (its own block, $C420): card to memory at $01000, 4 bytes,
    // demand mode, serving the USB card's module ($B) in place of its reset CARD (the sound card)
    bus.poke(0xC47E, DmaController::CONTROL_RESET | DmaController::MASTER_ENABLE);
    bus.poke(0xC42C, 0x0B);
    bus.poke(0xC420, 0x00);
    bus.poke(0xC421, 0x10);
    bus.poke(0xC422, 0x00);
    bus.poke(0xC424, 4);
    bus.poke(0xC425, 0);
    bus.poke(0xC426, DmaController::DEMAND);
    bus.poke(0xC427, DmaController::ENABLE);
    for (int n = 0; !(bus.peek(0xC40D) & 0x04); ++n) // CPU cycles until channel 2's terminal count (STATUS bit 2)
    {
        REQUIRE(n < 1000);
        bus.read(0x0000);                         // the controller steals what it needs
    }
    CHECK_EQ(bus.peek_physical(0x01000), 0x04);
    CHECK_EQ(bus.peek_physical(0x01001), 0x00);
    CHECK_EQ(bus.peek_physical(0x01002), 0x04);
    CHECK_EQ(bus.peek_physical(0x01003), 0x80);
    CHECK(!usb->drq());
}

TEST(revision_2_has_four_gamepads)
{
    // The OO-2's card (oo-2's hw/design.md, "The USB card"): ID $B2, PAD0-PAD3 and PADS, IEN's bit 4.
    UsbCard c(2);
    CHECK_EQ(c.peek(UsbCard::ID_REG), 0xB2);
    CHECK_EQ(c.peek(UsbCard::PADS), 0x00);
    CHECK_EQ(c.peek(UsbCard::DEVICES), 0x03);       // no gamepad yet
    CHECK_EQ(c.plug_pad(), 0);                       // the lowest free number
    CHECK_EQ(c.plug_pad(), 1);
    CHECK_EQ(c.peek(UsbCard::PADS), 0x03);
    CHECK_EQ(c.peek(UsbCard::DEVICES), 0x07);       // bit 2: a gamepad
    CHECK_EQ(c.read(UsbCard::ISR), UsbCard::IRQ_DEVICE); // plugged in: a device change
    c.unplug_pad(0);
    CHECK_EQ(c.plug_pad(), 0); // its number was free again: the next pad takes it; pad 1 kept its own
    CHECK_EQ(c.peek(UsbCard::PADS), 0x03);
    CHECK_EQ(c.plug_pad(), 2);
    CHECK_EQ(c.plug_pad(), 3);
    CHECK_EQ(c.plug_pad(), -1); // four is all
    c.write(UsbCard::ISR, 0xFF);

    // Pad 1's 16 bits, low byte first; reading the low byte latches the high, so they're one moment's.
    c.set_pad(1, UsbCard::PAD_UP | UsbCard::PAD_A | UsbCard::PAD_START);
    CHECK_EQ(c.peek(UsbCard::ISR), UsbCard::IRQ_PAD);
    CHECK_EQ(c.read(UsbCard::PAD0 + 2), 0x11);
    c.set_pad(1, UsbCard::PAD_L); // after the latch: the high byte read still says Start
    CHECK_EQ(c.read(UsbCard::PAD0 + 3), 0x08);
    CHECK_EQ(c.read(UsbCard::PAD0 + 2), 0x00);
    CHECK_EQ(c.read(UsbCard::PAD0 + 3), 0x01);       // L, latched now
    c.set_pad(2, 0xFFFF);                            // bits 12-15 are 0
    CHECK_EQ(c.read(UsbCard::PAD0 + 4), 0xFF);
    CHECK_EQ(c.read(UsbCard::PAD0 + 5), 0x0F);

    // Bit 4 interrupts only with IEN's bit 4; the same state again is no change.
    c.write(UsbCard::ISR, 0xFF);
    c.set_pad(2, 0x0FFF);
    CHECK_EQ(c.peek(UsbCard::ISR), 0x00);
    c.set_pad(3, UsbCard::PAD_B);
    CHECK(!c.irq());
    c.write(UsbCard::IEN, 0xFF);
    CHECK_EQ(c.peek(UsbCard::IEN), 0x1F);
    CHECK(c.irq());

    // The pads are the host's: /RESET clears IEN and ISR, not them.
    c.bus_reset();
    CHECK_EQ(c.peek(UsbCard::PADS), 0x0F);
    CHECK_EQ(c.pad(3), UsbCard::PAD_B);
    CHECK_EQ(c.peek(UsbCard::ISR), 0x00);
    // An unplugged pad's buttons let go, and a pad not plugged in takes no state.
    c.unplug_pad(3);
    CHECK_EQ(c.pad(3), 0);
    CHECK_EQ(c.peek(UsbCard::ISR), UsbCard::IRQ_DEVICE | UsbCard::IRQ_PAD);
    c.set_pad(3, UsbCard::PAD_X);
    CHECK_EQ(c.pad(3), 0);
}

TEST(revision_1_has_no_gamepads)
{
    UsbCard c; // the OO-1's: $40-$48 unused, the host's pads ignored
    CHECK_EQ(c.plug_pad(), -1);
    c.connect_pad(0);
    c.set_pad(0, UsbCard::PAD_A);
    CHECK_EQ(c.peek(UsbCard::PAD0), 0xFF);
    CHECK_EQ(c.peek(UsbCard::PADS), 0xFF);
    CHECK_EQ(c.peek(UsbCard::DEVICES), 0x03);
    c.write(UsbCard::IEN, 0xFF);
    CHECK_EQ(c.peek(UsbCard::IEN), 0x0F);
}

TEST(revision_2_keeps_caps_lock_hidden_and_leds_bit_1_the_light)
{
    // The unversioned card (the kits before oo2/0.11): KBCFG's bit 6 neither reads nor sets Caps Lock, and LEDS's bit 1
    // is software's light.
    UsbCard c(2);
    CHECK(c.caps_lock());
    CHECK_EQ(c.peek(UsbCard::KBCFG), 0x00);
    CHECK_EQ(c.leds(), 0x00); // dark at power-up, Caps Lock on: the disagreement firmware 1.1 ends
    c.write(UsbCard::KBCFG, 0x00);
    CHECK(c.caps_lock());
    c.write(UsbCard::KBCFG, 0x40); // bit 6, reserved
    CHECK_EQ(c.peek(UsbCard::KBCFG), 0x00);
    c.write(UsbCard::LEDS, UsbCard::LED_CAPS);
    CHECK_EQ(c.leds(), UsbCard::LED_CAPS);
    c.key(CAPS, true);
    c.key(CAPS, false);
    CHECK(!c.caps_lock());
    CHECK_EQ(c.leds(), UsbCard::LED_CAPS); // the light is LEDS's, not the state's
}

TEST(firmware_1_1_reports_itself_and_locks_reads_and_sets_caps_lock)
{
    // oo-2's hw/design.md, "The USB card's firmware" (the owner, 2026-12-05): the card stays $B2; firmware 1.1 reads
    // $01 $01 $01 at $7C-$7E, LOCKS ($08) reads and sets Caps Lock, the light follows it, /RESET leaves it.
    UsbCard c(2, UsbCard::FW_1_1);
    auto type = [&c](uint8_t usage) {
        c.key(usage, true);
        c.key(usage, false);
        return c.peek(UsbCard::KEY);
    };
    CHECK_EQ(c.peek(UsbCard::ID_REG), 0xB2);
    CHECK_EQ(c.peek(UsbCard::FWMAJ), 0x01);
    CHECK_EQ(c.peek(UsbCard::FWMIN), 0x01);
    CHECK_EQ(c.peek(UsbCard::FWFEAT), UsbCard::FW_CAPS);
    c.write(UsbCard::FWMAJ, 0x00); // read-only
    CHECK_EQ(c.peek(UsbCard::FWMAJ), 0x01);
    // Power-up: on, lit, LOCKS 1; KBCFG revision 2's.
    CHECK(c.caps_lock());
    CHECK_EQ(c.leds(), UsbCard::LED_CAPS);
    CHECK_EQ(c.peek(UsbCard::LOCKS), UsbCard::LK_CAPS);
    CHECK_EQ(c.peek(UsbCard::KBCFG), 0x00);
    // The key toggles the state, the light and LOCKS together.
    c.key(CAPS, true);
    c.key(CAPS, false);
    CHECK(!c.caps_lock());
    CHECK_EQ(c.leds(), 0);
    CHECK_EQ(c.peek(UsbCard::LOCKS), 0x00);
    // LOCKS written sets it, and the light; its reserved bits read 0.
    c.write(UsbCard::LOCKS, 0xFF);
    CHECK(c.caps_lock());
    CHECK_EQ(c.leds(), UsbCard::LED_CAPS);
    CHECK_EQ(c.peek(UsbCard::LOCKS), UsbCard::LK_CAPS);
    CHECK_EQ(type(A), 0x80 | 'A');
    c.write(UsbCard::LOCKS, 0x00);
    CHECK(!c.caps_lock());
    CHECK_EQ(type(A), 0x80 | 'a');
    // LEDS: Num Lock and Scroll Lock software's, its bit 1 ignored for the light.
    c.write(UsbCard::LEDS, 0x07);
    CHECK_EQ(c.leds(), UsbCard::LED_NUM | UsbCard::LED_SCROLL);
    // /RESET leaves Caps Lock and LOCKS, whichever way they are.
    c.bus_reset();
    CHECK(!c.caps_lock());
    CHECK_EQ(c.peek(UsbCard::LOCKS), 0x00);
    c.write(UsbCard::LOCKS, UsbCard::LK_CAPS);
    c.bus_reset();
    CHECK(c.caps_lock());
    CHECK_EQ(c.leds(), UsbCard::LED_CAPS);
}

TEST(firmware_1_1_whole_byte_writes_of_kbcfg_leave_caps_lock_alone)
{
    // The guard for older software on a $B2 card with firmware 1.1: BIOS 0.9 writes KBCFG $80 at the boot and 0 at
    // Apple IIe mode and a flash update, and OODOS 2.0's input group puts KBCFG back whole. None of them may change
    // Caps Lock (plans/firmware-versions.md, question 3: Caps Lock in LOCKS, not KBCFG's bit 6).
    for (const bool on : {true, false})
    {
        UsbCard c(2, UsbCard::FW_1_1);
        c.write(UsbCard::LOCKS, on ? UsbCard::LK_CAPS : 0);
        for (const uint8_t v : {uint8_t{0x00}, uint8_t{0x80}, uint8_t{0xFF}, uint8_t{0x40}})
        {
            c.write(UsbCard::KBCFG, v);
            CHECK_EQ(c.caps_lock(), on);
            CHECK_EQ(c.peek(UsbCard::LOCKS), on ? UsbCard::LK_CAPS : 0);
            CHECK_EQ(c.leds() & UsbCard::LED_CAPS, on ? UsbCard::LED_CAPS : 0);
            CHECK_EQ(c.peek(UsbCard::KBCFG), v & 0x8F); // revision 2's bits: bits 4-6 reserved
        }
    }
}

TEST(firmware_1_0_and_none_have_no_caps_lock_register)
{
    // Firmware 1.0: versioned, no features; LOCKS reads $FF and drops writes, LEDS's bit 1 the light. Without fw=,
    // the kits before oo2/0.11: $7C-$7E and $08 read $FF.
    UsbCard ten(2, UsbCard::FW_1_0);
    CHECK_EQ(ten.peek(UsbCard::ID_REG), 0xB2);
    CHECK_EQ(ten.peek(UsbCard::FWMAJ), 0x01);
    CHECK_EQ(ten.peek(UsbCard::FWMIN), 0x00);
    CHECK_EQ(ten.peek(UsbCard::FWFEAT), 0x00);
    CHECK_EQ(ten.peek(UsbCard::LOCKS), 0xFF);
    ten.write(UsbCard::LOCKS, 0x00);
    CHECK(ten.caps_lock());
    CHECK_EQ(ten.leds(), 0x00); // dark at power-up, as before
    UsbCard none(2);
    CHECK_EQ(none.peek(UsbCard::ID_REG), 0xB2);
    for (const uint8_t r : {UsbCard::FWMAJ, UsbCard::FWMIN, UsbCard::FWFEAT, UsbCard::LOCKS})
        CHECK_EQ(none.peek(r), 0xFF);
    none.write(UsbCard::LOCKS, 0x00);
    CHECK(none.caps_lock());
    UsbCard old(1, UsbCard::FW_1_1); // revision 1 has no such firmware
    CHECK_EQ(old.peek(UsbCard::FWMAJ), 0xFF);
}

TEST(firmware_1_2_keeps_no_caps_lock_letters_go_by_shift)
{
    // oo-2 issue 34 (the owner, 2026-12-20): firmware 1.2 reads $01 $02 $00; no Caps Lock in the card, so a letter is
    // small unless Shift is held, from power-up and after the Caps Lock key; LOCKS reads $FF and drops writes.
    UsbCard c(2, UsbCard::FW_1_2);
    auto type = [&c](uint8_t usage) {
        c.key(usage, true);
        c.key(usage, false);
        return c.peek(UsbCard::KEY);
    };
    CHECK_EQ(c.peek(UsbCard::ID_REG), 0xB2);
    CHECK_EQ(c.peek(UsbCard::FWMAJ), 0x01);
    CHECK_EQ(c.peek(UsbCard::FWMIN), 0x02);
    CHECK_EQ(c.peek(UsbCard::FWFEAT), 0x00);
    CHECK_EQ(c.peek(UsbCard::LOCKS), 0xFF);
    CHECK(!c.caps_lock());
    CHECK_EQ(type(A), 0x80 | 'a');
    c.key(LSHIFT, true);
    CHECK_EQ(type(A), 0x80 | 'A');
    c.key(LSHIFT, false);
    c.key(CAPS, true);
    c.key(CAPS, false);
    CHECK(!c.caps_lock());
    CHECK_EQ(type(A), 0x80 | 'a');
    c.write(UsbCard::LOCKS, UsbCard::LK_CAPS); // no register: dropped
    CHECK_EQ(c.peek(UsbCard::LOCKS), 0xFF);
    CHECK_EQ(type(A), 0x80 | 'a');
}

TEST(firmware_1_2_passes_the_caps_lock_key_through_as_a_key)
{
    // The Caps Lock key reaches the program as a key: its press and release in the raw events, no character in KEY.
    UsbCard c(2, UsbCard::FW_1_2);
    c.read(UsbCard::KEYCLR);
    c.key(CAPS, true);
    c.key(CAPS, false);
    CHECK_EQ(c.peek(UsbCard::KEY) & 0x80, 0); // no character
    REQUIRE(c.peek(UsbCard::EVCOUNT) == 4);
    CHECK_EQ(c.read(UsbCard::EVENT), CAPS);
    CHECK_EQ(c.read(UsbCard::EVENT), 0x00);
    CHECK_EQ(c.read(UsbCard::EVENT), CAPS);
    CHECK_EQ(c.read(UsbCard::EVENT), UsbCard::RELEASE);
}

TEST(firmware_1_2_caps_lock_s_light_is_leds_bit_1)
{
    // LEDS's bit 1 is only a light: dark at power-up, lit as written, whatever the Caps Lock key does; /RESET puts it out.
    UsbCard c(2, UsbCard::FW_1_2);
    CHECK_EQ(c.leds(), 0x00);
    c.key(CAPS, true);
    c.key(CAPS, false);
    CHECK_EQ(c.leds(), 0x00);
    c.write(UsbCard::LEDS, UsbCard::LED_CAPS);
    CHECK_EQ(c.leds(), UsbCard::LED_CAPS);
    c.write(UsbCard::LEDS, UsbCard::LED_NUM | UsbCard::LED_CAPS | UsbCard::LED_SCROLL);
    CHECK_EQ(c.leds(), UsbCard::LED_NUM | UsbCard::LED_CAPS | UsbCard::LED_SCROLL);
    c.bus_reset();
    CHECK_EQ(c.leds(), 0x00);
}

TEST(typed_text_comes_out_as_given_on_firmware_1_2)
{
    // ooe-6502 issue 73: with no Caps Lock in the card, a typed "MixedCase" comes out as written, also after the key.
    UsbCard c(2, UsbCard::FW_1_2);
    queue_text(c, "ECHO MixedCase");
    CHECK_EQ(take_typed(c), std::string("ECHO MixedCase"));
    c.queue_key(CAPS, true);
    c.queue_key(CAPS, false);
    queue_text(c, "ECHO MixedCase");
    CHECK_EQ(take_typed(c), std::string("ECHO MixedCase"));
}

namespace
{
    /// Text typed as the Mac app and the web page type it (ooe-6502 issue 73): the host's characters, its own Caps Lock
    /// included, and never the Caps Lock key. A letter goes with Shift when its case differs from the card's own Caps
    /// Lock (ooe_usb_caps_lock()); each key straight to the card, KEY read after it. @return what KEY took
    std::string typed_as_the_apps_do(UsbCard &c, const std::string &text)
    {
        std::string got;
        for (const char ch : text)
        {
            uint8_t usage = SPACE;
            bool shift = false;
            if (std::isalpha(static_cast<unsigned char>(ch)))
            {
                usage = static_cast<uint8_t>(A + (std::tolower(ch) - 'a'));
                shift = (std::isupper(static_cast<unsigned char>(ch)) != 0) != c.caps_lock();
            }
            c.key(LSHIFT, shift);
            c.key(usage, true);
            c.key(usage, false);
            got += static_cast<char>(c.peek(UsbCard::KEY) & 0x7F);
            c.read(UsbCard::KEYCLR);
        }
        c.key(LSHIFT, false);
        return got;
    }

    /// The kit's machine file loaded, its USB card typed on as the apps do.
    void apps_type_exactly_on(const std::string &machine_file)
    {
        std::string error;
        auto m = Machine::load(machine_file, {}, error);
        if (!m)
            std::printf("  %s\n", error.c_str());
        REQUIRE(m != nullptr);
        UsbCard *usb = m->find<UsbCard>();
        REQUIRE(usb != nullptr);
        CHECK_EQ(typed_as_the_apps_do(*usb, "ECHO MixedCase"), std::string("ECHO MixedCase"));
    }
} // namespace

TEST(the_apps_type_mixed_case_as_typed_on_kit_oo2_0_14)
{
    apps_type_exactly_on(EMU_OO2_LATEST_MACHINE); // firmware 1.2: no Caps Lock in the card
}

TEST(the_apps_type_mixed_case_as_typed_on_an_older_oo2_kit)
{
    apps_type_exactly_on(EMU_OO2_KIT_13_MACHINE); // firmware 1.1: the card's Caps Lock on from power-up
}

TEST(the_apps_type_mixed_case_as_typed_on_the_oo1)
{
    apps_type_exactly_on(EMU_OO1_MACHINE); // the OO-1's card: its Caps Lock on from power-up, no firmware
}

TEST(the_machine_line_and_the_sessions_pads)
{
    // `usb ... rev=2`, and the Session's host side: a pad plugged in by its number, kept through a power cycle.
    ScratchDir dir("test_usb");
    const std::string head = "cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF module=0\n"
                             "serial 300-37F space=io name=serial irq\n";
    const std::string two = dir.file("usb2.machine"), one = dir.file("usb1.machine");
    std::ofstream(two) << head << "usb 580-5FF space=io name=usb irq rev=2\n";
    std::ofstream(one) << head << "usb 580-5FF space=io name=usb irq\n";
    std::string error;
    auto s = Session::create({two, "", ""}, error);
    if (!s)
        std::printf("  %s\n", error.c_str());
    REQUIRE(s != nullptr);
    CHECK(s->has_pads());
    CHECK_EQ(s->usb()->peek(UsbCard::ID_REG), 0xB2);
    s->set_pad(2, UsbCard::PAD_RIGHT | UsbCard::PAD_SELECT);
    CHECK_EQ(s->usb()->peek(UsbCard::PADS), 0x04);
    CHECK_EQ(s->pad(2), UsbCard::PAD_RIGHT | UsbCard::PAD_SELECT);
    REQUIRE(s->power_cycle(error));
    CHECK_EQ(s->usb()->peek(UsbCard::PADS), 0x04);
    CHECK_EQ(s->pad(2), UsbCard::PAD_RIGHT | UsbCard::PAD_SELECT);
    s->unplug_pad(2);
    CHECK_EQ(s->usb()->peek(UsbCard::PADS), 0x00);
    CHECK(Machine::build("cpu w65c02s\nusb 580-5FF space=io rev=3\n", "u.machine", {}, error) == nullptr);
    CHECK(error.find("rev= wants 1 or 2") != std::string::npos); // (revision 3, kit oo2/0.10's, retired)
    auto fw = Machine::build("cpu w65c02s\nusb 580-5FF space=io rev=2 fw=1.1\n", "u.machine", {}, error); // oo2/0.11's
    REQUIRE(fw != nullptr);
    CHECK_EQ(fw->find<UsbCard>()->peek(UsbCard::ID_REG), 0xB2);
    CHECK_EQ(fw->find<UsbCard>()->peek(UsbCard::FWFEAT), UsbCard::FW_CAPS);
    auto fw12 = Machine::build("cpu w65c02s\nusb 580-5FF space=io rev=2 fw=1.2\n", "u.machine", {}, error); // oo2/0.14's
    REQUIRE(fw12 != nullptr);
    CHECK_EQ(fw12->find<UsbCard>()->peek(UsbCard::ID_REG), 0xB2);
    CHECK_EQ(fw12->find<UsbCard>()->peek(UsbCard::FWFEAT), 0x00);
    CHECK(Machine::build("cpu w65c02s\nusb 580-5FF space=io rev=2 fw=1.3\n", "u.machine", {}, error) == nullptr);
    CHECK(error.find("fw= wants 1.0, 1.1 or 1.2") != std::string::npos);
    CHECK(Machine::build("cpu w65c02s\nusb 580-5FF space=io fw=1.1\n", "u.machine", {}, error) == nullptr);
    CHECK(error.find("fw= is revision 2's") != std::string::npos);
    CHECK(Machine::build("cpu w65c02s\nsd 580-5FF space=io fw=1.1\n", "u.machine", {}, error) == nullptr);
    CHECK(error.find("unknown option 'fw'") != std::string::npos);
    auto s1 = Session::create({one, "", ""}, error); // the OO-1's line: revision 1, no pads
    REQUIRE(s1 != nullptr);
    CHECK_EQ(s1->usb()->peek(UsbCard::ID_REG), 0xB1);
    CHECK(!s1->has_pads());
    s1->set_pad(0, UsbCard::PAD_A);
    CHECK_EQ(s1->pad(0), 0);
}

int main()
{
    return run_all();
}
