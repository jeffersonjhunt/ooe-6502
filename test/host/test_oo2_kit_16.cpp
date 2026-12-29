/**
 * @file test_oo2_kit_16.cpp
 * @brief The OO-2's kit oo2/0.16: BIOS 0.16 on the dual-816 CPU card (oo-2 issue 56, Dual-816 R1).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo2/0.16 is oo-2's machine file for the dual-816 card (`northbridge oo2 rev=6`, `dma ... rev=5` and CPU 1's line,
 * `cpu w65c816s name=cpu1`, fitted only with the CPU 1 switch on: oo-2's hw/design.md, "The dual-816 card in the
 * emulator") and ROM BIOS 0.16, as oo-2's tools/make_kit.py wrote them. BIOS 0.16 takes the card's north bridge ($D6,
 * revision 6) and DMA controller ($85, revision 5) in its card table and its diagnostics, adds NB9, CPU 1's own test
 * (started by START1 and RUN1, seen counting, an IPI, LOCK0 shared with CPU 0), and stops CPU 1 on its way to the
 * monitor and at a cold start (oo-2's hw/bios.md, decision 46; hw/diag.md, NB9). The kits before it (oo2/0.1 to
 * oo2/0.15) are frozen and their suites unchanged.
 *
 * - diag_new_card: the diagnostics' quick run passes on the new kit with CPU 1 off and with it on (the OO-AP isn't
 *   fitted: stage 11 SKIP), NB1 taking $D6 and D1 $85, and NB9 SKIP off, PASS on, CPU 1 held in reset after it.
 *   Guards the ROM refusing the new card.
 * - diag_cpu1_not_fitted: with CPU 1 off, NB9 says "CPU 1 NOT FITTED" and the run goes on to its end, all passed, and
 *   a key after it starts the BIOS afresh, to the monitor's prompt. Guards a hang on an empty socket.
 * - monitor_stops_cpu1: CPU 1 started by a program from the monitor's R and seen counting; the program then goes to
 *   the monitor, by BIOS_MONITOR, by BRK and by BIOS_COLD (a cold start, whose boot ends at the monitor), and CPU 1
 *   is held (out of the run: cpu1_started() false) and its count stays where it was. Guards CPU 1 running on under
 *   the monitor.
 * - serial_and_usb_next_event_is_never_late (issue 126's review, R129-3): one program and one input, run with the
 *   decoder keeping the IRQ line (the Session's way: the serial and USB cards by their next events) and without
 *   (both cards caught up at every check, as before issue 126). The program sleeps in WAI with interrupts masked and
 *   wakes for COM2 (bytes in, paced and single, the RX FIFO's timeout, THRE after each byte it sends) and for the
 *   USB card (typed keys at the report pace, a held key's repeat, mouse buttons through their queue), and the two
 *   runs' every bus cycle, RAM and count are the same. Guards a card's next_event() later than its real next change
 *   (a late interrupt, so a late wake).
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "oo2_bridge.h"
#include "ooe/test_api.h"
#include "serial_card.h"
#include "usb_card.h"

#include "oo2_diag.h" // the Diag rig, from EMU_OO2_KIT

#include <cstdio>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

using namespace oo2diag;

namespace
{
    const std::string NB9 = "NB9 CPU 1: STARTED, COUNTING, AN IPI, LOCK0 SHARED";

    /// A quick run on the new kit, CPU 1 `cpu1`: every stage but the OO-AP's passes, NB1 and D1 among them.
    void diag_passes(bool cpu1)
    {
        Diag d("", false, cpu1);
        REQUIRE(d.ok);
        REQUIRE(d.run_by_switch());
        for (int n = 1; n <= 13; ++n)
            if (n != 11)
                CHECK_EQ(d.stage(n), std::string("PASS"));
        CHECK_EQ(d.stage(11), std::string("SKIP")); // no OO-AP
        CHECK(d.ends("NB1 ID $D5 OR $D6, STATUS'S REVISION 5 OR 6", "PASS"));
        CHECK(d.ends("D1 ID $84 OR $85; EVERY CHANNEL'S REGISTERS; BURST", "PASS"));
        CHECK(d.ends(NB9, cpu1 ? "PASS" : "SKIP"));
        if (cpu1) // NB9 leaves CPU 1 held in reset again: RUN1 clear, out of the run
        {
            CHECK(!d.rig.cpu1_started());
            CHECK_EQ(d.rig.session().machine().find<Oo2Bridge>()->cpuctl() & Oo2Bridge::CPU_RUN1, 0);
        }
        CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
        if (d.line("RESULT: ").find("ALL PASSED") == std::string::npos || !d.ends(NB9, cpu1 ? "PASS" : "SKIP"))
            std::printf("  CPU 1 %s:\n%s\n", cpu1 ? "on" : "off", d.out.c_str());
    }

    std::vector<uint8_t> &operator+=(std::vector<uint8_t> &v, const std::vector<uint8_t> &more)
    {
        v.insert(v.end(), more.begin(), more.end());
        return v;
    }
    constexpr uint32_t NB = 0xF8D000;
    constexpr uint16_t CPU0_AT = 0x2000, CPU1_AT = 0x3000, COUNT = 0x3100;
    /// LDA #n; STA $hhmmll (8-bit A).
    std::vector<uint8_t> store(uint32_t a, uint8_t n)
    {
        return {0xA9, n, 0x8F, static_cast<uint8_t>(a), static_cast<uint8_t>(a >> 8), static_cast<uint8_t>(a >> 16)};
    }
} // namespace

TEST(diag_new_card)
{
    diag_passes(false);
    diag_passes(true);
}

TEST(diag_cpu1_not_fitted)
{
    Diag d; // CPU 1 off, as the emulator's switch is by default
    REQUIRE(d.ok);
    REQUIRE(d.run_by_switch());
    CHECK(d.ends(NB9, "SKIP"));
    CHECK(d.out.find("CPU 1 NOT FITTED") != std::string::npos);
    CHECK(d.line("RESULT: ").find("ALL PASSED") != std::string::npos);
    CHECK(!d.rig.cpu1_fitted());
    // The run's end, then a key: the BIOS afresh, to the monitor (test_oo2_diag's T: the ROM first drops a key that
    // came before, so the key is typed once the wait's own dg_key is called).
    REQUIRE(d.rig.break_at_long("dg_key", ms(1000)));
    d.rig.session().run(1);
    REQUIRE(d.rig.break_at_long("dg_key", ms(100)));
    d.rig.take_output();
    d.rig.type(" ");
    const bool back = d.rig.wait_for(READY, ms(5000));
    CHECK(back);
    if (!back)
        std::printf("  after the key:\n%s\n", d.rig.take_output().c_str());
}

TEST(monitor_stops_cpu1)
{
    // CPU 1's program (emulation mode, from START1): a 16-bit count at COUNT, for ever.
    const std::vector<uint8_t> cpu1 = {
        0xEE, static_cast<uint8_t>(COUNT), static_cast<uint8_t>(COUNT >> 8),         // inc COUNT
        0xD0, 0xFB,                                                                // bne (to the inc)
        0xEE, static_cast<uint8_t>(COUNT + 1), static_cast<uint8_t>((COUNT + 1) >> 8), // inc COUNT + 1
        0x80, 0xF6};                                                               // bra (to the first inc)
    // Each way to the monitor: BIOS_MONITOR ($FF0004) by JML, BRK, and BIOS_COLD ($FF0000) by JML, a cold start
    // (its boot finds no BOOT.BIN and ends at the monitor).
    const std::vector<std::pair<std::string, std::vector<uint8_t>>> ways = {
        {"BIOS_MONITOR", {0x5C, 0x04, 0x00, 0xFF}},
        {"BRK", {0x00, 0x00}},
        {"BIOS_COLD", {0x5C, 0x00, 0x00, 0xFF}}};
    for (const auto &way : ways)
    {
        std::printf("  by %s\n", way.first.c_str());
        Rig rig;
        rig.set_cpu1(true);
        REQUIRE(rig.load_kit(KIT));
        REQUIRE(rig.cpu1_fitted());
        REQUIRE(rig.wait_for(READY, ms(3000)));
        // CPU 0's program, run by the monitor's R (native, A/X/Y 8 bits, the data bank 0): START1, RUN1, then wait
        // until CPU 1's count has moved past its first 256, then the way to the monitor.
        std::vector<uint8_t> cpu0 = store(NB + Oo2Bridge::START1L, static_cast<uint8_t>(CPU1_AT));
        cpu0 += store(NB + Oo2Bridge::START1H, static_cast<uint8_t>(CPU1_AT >> 8));
        cpu0 += store(NB + Oo2Bridge::CPUCTL, Oo2Bridge::CPU_RUN1);
        cpu0 += {0xAD, static_cast<uint8_t>(COUNT + 1), static_cast<uint8_t>((COUNT + 1) >> 8), // lda COUNT + 1
                 0xF0, 0xFB};                                                                  // beq (to the lda)
        cpu0 += way.second;
        rig.write_physical(CPU1_AT, cpu1);
        rig.write_physical(COUNT, {0, 0});
        rig.write_physical(CPU0_AT, cpu0);
        rig.take_output();
        rig.type("2000 R\r");
        REQUIRE(rig.wait_for(way.first == "BIOS_COLD" ? READY : "\r\n*", ms(5000))); // the monitor's prompt again
        const auto count = [&rig] { return rig.peek_physical(COUNT) | rig.peek_physical(COUNT + 1) << 8; };
        const int at = count();
        CHECK(at >= 0x100); // CPU 1 ran, and counted
        CHECK(!rig.cpu1_started());
        rig.run_for(ms(20));
        CHECK_EQ(count(), at); // and it counts no more
        CHECK(!rig.cpu1_started());
        CHECK_EQ(rig.session().machine().find<Oo2Bridge>()->cpuctl() & Oo2Bridge::CPU_RUN1, 0); // RUN1 cleared
    }
}

namespace
{
    /// Every bus cycle mixed in (FNV-1a), and how many.
    struct Digest final : CycleObserver
    {
        uint64_t h{0xcbf29ce484222325ULL};
        uint64_t n{0};
        void mix(uint64_t v)
        {
            for (int i = 0; i < 8; ++i)
            {
                h ^= (v >> (8 * i)) & 0xFF;
                h *= 0x100000001b3ULL;
            }
        }
        void on_cycle(const BusCycle &c) override
        {
            mix(c.cycle);
            mix(static_cast<uint64_t>(c.bank) << 16 | c.addr);
            mix(static_cast<uint64_t>(c.data) | static_cast<uint64_t>(c.status) << 8 |
                static_cast<uint64_t>(c.write) << 16);
            ++n;
        }
    };

    /// A little assembler: bytes, and branches to labels.
    struct Asm
    {
        std::vector<uint8_t> v;
        std::vector<std::pair<size_t, int>> fix; ///< a branch's offset byte, and its label
        std::vector<size_t> at = std::vector<size_t>(16, 0);
        Asm &operator()(std::initializer_list<uint8_t> b)
        {
            v.insert(v.end(), b);
            return *this;
        }
        Asm &lng(uint8_t op, uint32_t a) { return (*this)({op, uint8_t(a), uint8_t(a >> 8), uint8_t(a >> 16)}); }
        Asm &abs(uint8_t op, uint16_t a) { return (*this)({op, uint8_t(a), uint8_t(a >> 8)}); }
        Asm &label(int l)
        {
            at[l] = v.size();
            return *this;
        }
        Asm &branch(uint8_t op, int l)
        {
            v.push_back(op);
            fix.emplace_back(v.size(), l);
            v.push_back(0);
            return *this;
        }
        std::vector<uint8_t> done()
        {
            for (const auto &[i, l] : fix)
                v[i] = static_cast<uint8_t>(static_cast<int>(at[l]) - static_cast<int>(i + 1));
            return v;
        }
    };

    constexpr uint32_t COM2 = 0xF86000 + SerialCard::COM2, USB = 0xF8B000;
    constexpr uint16_t TXLEFT = 0x3100, LOOPS = 0x3102, IIRS = 0x3200, ISRS = 0x3300;

    /// The program (the monitor's R: native, A/X/Y 8 bits, the data bank 0): COM2 at divisor 1, 8N1, its FIFOs on
    /// with the trigger at 14 bytes, RTS, DTR and OUT2, its data and THRE interrupts; the USB card's four
    /// interrupts, REPEAT's fastest. Then, masked (SEI), for ever: WAI; COM2's IIR counted at IIRS (cleared by the
    /// read), its bytes read until none, the next of TXLEFT's bytes sent with THR empty; the USB card's ISR counted
    /// at ISRS and cleared, MBTN read, the KEY strobe cleared, the event FIFO emptied; LOOPS counted.
    std::vector<uint8_t> wake_program()
    {
        enum { LOOP, RX, TX, UART_DONE, EV, DONE };
        Asm a;
        a({0x78});                                                   // sei
        a({0xA9, 0x80}).lng(0x8F, COM2 + 3);                         // LCR: DLAB
        a({0xA9, 0x01}).lng(0x8F, COM2 + 0);                         // DLL
        a({0xA9, 0x00}).lng(0x8F, COM2 + 1);                         // DLM
        a({0xA9, 0x03}).lng(0x8F, COM2 + 3);                         // LCR: 8N1
        a({0xA9, 0xC1}).lng(0x8F, COM2 + 2);                         // FCR: FIFOs, trigger 14
        a({0xA9, 0x0B}).lng(0x8F, COM2 + 4);                         // MCR: DTR, RTS, OUT2
        a({0xA9, 0x03}).lng(0x8F, COM2 + 1);                         // IER: data, THRE
        a({0xA9, 0x00}).lng(0x8F, USB + UsbCard::REPEAT);            // REPEAT: 250 ms, then every 33 ms
        a({0xA9, 0x0F}).lng(0x8F, USB + UsbCard::IEN);               // IEN: key, mouse, game, device
        a({0xA9, 0xFF}).lng(0x8F, USB + UsbCard::ISR);               // ISR cleared
        a.label(LOOP)({0xCB});                                       // wai
        a.lng(0xAF, COM2 + 2)({0xAA}).abs(0xFE, IIRS);               // lda IIR; tax; inc IIRS,x
        a.label(RX).lng(0xAF, COM2 + 5)({0x4A}).branch(0x90, TX);    // lda LSR; lsr; bcc TX
        a.lng(0xAF, COM2 + 0).branch(0x80, RX);                      // lda RBR; bra RX
        a.label(TX).lng(0xAF, COM2 + 5)({0x29, 0x20}).branch(0xF0, UART_DONE); // lda LSR; and #THRE; beq
        a.abs(0xAD, TXLEFT).branch(0xF0, UART_DONE).abs(0xCE, TXLEFT);         // lda TXLEFT; beq; dec TXLEFT
        a.lng(0x8F, COM2 + 0);                                       // sta THR
        a.label(UART_DONE).lng(0xAF, USB + UsbCard::ISR).lng(0x8F, USB + UsbCard::ISR); // lda ISR; sta ISR
        a({0xAA}).abs(0xFE, ISRS);                                   // tax; inc ISRS,x
        a.lng(0xAF, USB + UsbCard::MBTN).lng(0x8F, USB + UsbCard::KEYCLR); // lda MBTN; sta KEYCLR
        a.label(EV).lng(0xAF, USB + UsbCard::EVCOUNT).branch(0xF0, DONE); // lda EVCOUNT; beq DONE
        a.lng(0xAF, USB + UsbCard::EVENT).branch(0x80, EV);           // lda EVENT; bra EV
        a.label(DONE).abs(0xEE, LOOPS).branch(0x80, LOOP);            // inc LOOPS; bra LOOP
        return a.done();
    }

    struct Wakes
    {
        bool ok{false};
        uint64_t trace{0}, seen{0}, ram{0}, cycles{0};
        unsigned timeouts{0}, thre{0}, keys{0}, mouse{0}, loops{0}, txleft{0};
    };

    /// The program and its input, the IRQ line kept (`keep`) or not.
    Wakes wakes(bool keep)
    {
        Wakes w;
        Digest d;
        Rig rig;
        rig.set_observer(&d);
        if (!rig.load_kit(KIT) || !rig.wait_for(READY, ms(3000)))
            return w;
        Machine &m = rig.session().machine();
        m.bus().set_keep_irq(keep);
        SerialCard *serial = m.find<SerialCard>();
        UsbCard *usb = m.find<UsbCard>();
        if (!serial || !usb)
            return w;
        rig.write_physical(TXLEFT, {20, 0, 0, 0});
        for (unsigned i = 0; i < 0x200; ++i)
            rig.write_physical(IIRS + i, {0});
        rig.write_physical(0x2000, wake_program());
        rig.type("2000 R\r");
        rig.run_for(ms(20));
        UartChannel &com2 = serial->com(1);
        constexpr uint8_t A = 0x04, C = 0x06, Z = 0x1D;
        com2.send_paced("PACED", 0); // at the line's own pace, fewer than the trigger: the timeout after them
        rig.run_for(ms(3));
        com2.receive('x');
        rig.run_for(ms(1));
        com2.receive('y');
        com2.receive('z');
        rig.run_for(ms(3));
        usb->queue_typed(A, false); // a letter and a capital, at the report pace
        usb->queue_typed(C, true);
        rig.run_for(ms(60));
        usb->key(Z, true); // held: its repeats
        rig.run_for(ms(400));
        usb->key(Z, false);
        rig.run_for(ms(10));
        usb->mouse_buttons(1); // a click and another, faster than the card makes them: its queue
        usb->mouse_buttons(0);
        usb->mouse_buttons(2);
        usb->mouse_buttons(0);
        rig.run_for(ms(40));
        Digest ram;
        for (uint32_t a = 0; a < 0x10000; ++a)
            ram.mix(rig.peek_physical(a));
        w.ok = true;
        w.trace = d.h;
        w.seen = d.n;
        w.ram = ram.h;
        w.cycles = rig.cycles();
        w.timeouts = rig.peek_physical(IIRS + 0xCC); // FIFOs on: IIR's top bits set
        w.thre = rig.peek_physical(IIRS + 0xC2);
        for (unsigned x = 0; x < 0x100; ++x)
        {
            if (x & UsbCard::IRQ_KEY)
                w.keys += rig.peek_physical(ISRS + x);
            if (x & UsbCard::IRQ_MOUSE)
                w.mouse += rig.peek_physical(ISRS + x);
        }
        w.loops = rig.peek_physical(LOOPS);
        w.txleft = rig.peek_physical(TXLEFT);
        return w;
    }
} // namespace

TEST(serial_and_usb_next_event_is_never_late)
{
    const Wakes kept = wakes(true), each = wakes(false);
    REQUIRE(kept.ok && each.ok);
    std::printf("  %llu cycles seen; wakes: %u RX timeouts, %u THRE, %u key, %u mouse, %u loops (low byte)\n",
                static_cast<unsigned long long>(each.seen), each.timeouts, each.thre, each.keys, each.mouse,
                each.loops);
    // The program did what it was written to: each kind of wake came, and its bytes all went.
    CHECK(each.timeouts > 0);
    CHECK(each.thre > 0);
    CHECK(each.keys > 0);
    CHECK(each.mouse > 0);
    CHECK_EQ(each.txleft, 0u);
    // And at the same cycles, kept or not.
    CHECK_EQ(kept.seen, each.seen);
    CHECK(kept.trace == each.trace);
    CHECK(kept.ram == each.ram);
    CHECK_EQ(kept.cycles, each.cycles);
}

int main() { return ooe::test::run_all(); }
