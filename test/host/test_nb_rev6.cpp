/**
 * @file test_nb_rev6.cpp
 * @brief The OO-2's north bridge revision 6, the dual-816 card's, with CPU 1 absent (ooe-6502 issue 111).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md (main 97adac7 with oo-2 PR 58, docs/55-poll-when-low), "Revision 6: the dual-816 card's registers" and "Starting CPU 1", is the
 * spec. The kit's machine file with `rev=6` on its `northbridge` line, its registers read and written by hand with
 * a 65816's cycles; the kit's own file, revision 5, for what it keeps.
 *
 * - nb_rev6_registers: revision 6's registers read and reset as the spec says, and revision 5 reads $FF at $40.
 *   Guards the interface OODOS will be built on.
 * - nb_rev6_no_cpu1: setting RUN1 with no CPU 1 leaves SEEN at 0. Guards the single-CPU fallback's signal.
 * - nb6_hold_no_false_irq: a handler that clears a card by an I/O write and returns takes no false interrupt. A
 *   65816 program in RAM (`bootsel`) on the serial card's VIA, given /WAIT so the backplane drains slower than the
 *   handler writes: T1's interrupt, a handler that queues four writes and then the one that clears IFR, and RTI
 *   while that write is still on its way, which it checks as a state (the backplane busy and the hold on when the
 *   handler has returned), so it fails loudly if the setup stops reaching the hold. Guards the /IRQ hold.
 * - nb6_no_poll_irq_high: with no card asserting /IRQ an I/O read and an I/O write make no poll and start no hold;
 *   with the VIA asserting it, each does. Guards the poll only while /IRQ is low (oo-2 PR 58), which keeps
 *   back-to-back I/O reads as cheap as revision 5's.
 * - nb6_read_after_posted: an I/O read waits for the writes queued before it. Guards the read's wait for the queue
 *   (what it reads is no guard: a posted write reaches its card at once, on any queue).
 * - nb6_aperture_word_join: a 16-bit store's two bytes to the aperture go as one word cycle, each byte in its place.
 *   Guards the joining.
 * - nb6_route_to_cpu1: ROUTE's bit for the VIA's ID takes its interrupt off CPU 0: CPU 0's /IRQ and IRQWHO no
 *   longer see it, and IRQL still shows the line. Guards ROUTE, on which K1 builds.
 * - nb6_monsel_console: the Console card's breakpoint sees CPU 0's RAM cycles only with MONSEL 1 (the copies), and
 *   its backplane cycles with MONSEL 0. Guards the Console card seeing only what the backplane carries.
 * - nb6_grant_after_queue: the Console card's grant, asked while posted writes are queued, makes its cycles only
 *   after the queue has drained. Guards the external grant's wait for the queue.
 */

#include "harness.h"
#include "scratch.h"
#include "test_support.h"

#include "console_card.h"
#include "oo2_bridge.h"
#include "ooe/test_api.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;
using ooe::test_api::Rig;

namespace
{
    const std::string KIT = EMU_OO2_KIT;
    ScratchDir scratch("test_nb_rev6");

    constexpr uint32_t NB = 0xF8D000;
    using B = Oo2Bridge;

    constexpr uint32_t VIA = 0xF86040;
    constexpr uint32_t VIA_DDRB = VIA + 0x2, VIA_DDRA = VIA + 0x3, VIA_T1CL = VIA + 0x4, VIA_T1CH = VIA + 0x5,
                       VIA_ACR = VIA + 0xB, VIA_IFR = VIA + 0xD, VIA_IER = VIA + 0xE;
    constexpr uint32_t APERTURE = 0xF00000;

    /// The kit's machine file, its flash image by its full path, with `rev=6` on the bridge's line and `rev=5` on the
    /// DMA controller's when `rev6` (the dual-816 card's pair, ooe-6502 issue 112), and each of `more` replaced. @return the file's path
    std::string machine(bool rev6, const std::vector<std::pair<std::string, std::string>> &more = {},
                        const std::string &name = "")
    {
        std::ifstream in(KIT + "/oo-2.machine");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string text = ss.str();
        const auto replace = [&text](const std::string &a, const std::string &b) {
            const size_t at = text.find(a);
            if (at != std::string::npos)
                text.replace(at, a.size(), b);
            return at != std::string::npos;
        };
        if (!replace("name=flash  bios.rom", "name=flash  " + KIT + "/bios.rom") ||
            (rev6 && !replace("northbridge  oo2  rng_chip=locked", "northbridge  oo2  rev=6  rng_chip=locked")) ||
            (rev6 && !replace("name=dma  irq  rev=4", "name=dma  irq  rev=5"))) // the card's DMA comes with it
            std::printf("  the kit's machine file isn't as this suite expects\n");
        for (const auto &[a, b] : more)
            if (!replace(a, b))
                std::printf("  the kit's machine file has no '%s'\n", a.c_str());
        const std::string path =
            scratch.file(!name.empty() ? name : rev6 ? "oo-2-rev6.machine" : "oo-2-rev5.machine");
        std::ofstream(path) << text;
        return path;
    }

    /// The machine, loaded and reset, its bridge driven by hand with native mode's cycles.
    struct Oo2
    {
        Rig rig;
        bool ok{false};

        explicit Oo2(bool rev6) : Oo2(machine(rev6)) {}
        explicit Oo2(const std::string &path)
        {
            ok = rig.load(path);
            if (!ok)
                std::printf("  %s\n", rig.error().c_str());
        }
        Decoder &bus() { return rig.session().machine().bus(); }
        uint8_t rd(uint32_t offset) { return rd_at(NB + offset); }
        void wr(uint32_t offset, uint8_t data) { wr_at(NB + offset, data); }
        /// A native-mode read or write cycle at A0-A23 `addr`.
        uint8_t rd_at(uint32_t addr) { return bus().read_cycle(addr, BusCycle::STATUS_VDA); }
        void wr_at(uint32_t addr, uint8_t data) { bus().write_cycle(addr, data, BusCycle::STATUS_VDA); }
        /// `n` idle cycles, the timed cards caught up as a CPU's run loop does.
        void idle(uint64_t n)
        {
            for (uint64_t i = 0; i < n; ++i)
            {
                bus().idle();
                if (!(i % 32))
                    bus().irq();
            }
        }
    };

    /// Revision 6's registers at their reset values, as CPU 0 reads them. LOCK0-LOCK3 read free, and so are taken.
    void check_reset_values(Oo2 &m)
    {
        CHECK_EQ(m.rd(B::CPUID), 0);
        CHECK_EQ(m.rd(B::CPUCTL), 0);
        CHECK_EQ(m.rd(B::START1L), 0);
        CHECK_EQ(m.rd(B::START1H), 0);
        CHECK_EQ(m.rd(B::IPI), 0);
        CHECK_EQ(m.rd(B::ROUTEL), 0);
        CHECK_EQ(m.rd(B::ROUTEH), 0);
        for (unsigned n = 0; n < B::LOCKS; ++n)
            CHECK_EQ(m.rd(B::LOCK0 + n), B::LOCK_TAKEN);
        CHECK_EQ(m.rd(B::MEMMODEL), B::MEMMODEL_COHERENT);
        CHECK_EQ(m.rd(B::MONSEL), B::MONSEL_NONE);
        CHECK_EQ(m.rd(B::PRIVPGL), 0);
        CHECK_EQ(m.rd(B::PRIVPGH), 0);
        CHECK_EQ(m.rd(B::IVBASEL), 0x80);
        CHECK_EQ(m.rd(B::IVBASEH), 0xFF);
    }
} // namespace

TEST(nb_rev6_registers)
{
    Oo2 m(true);
    CHECK(m.ok);
    if (!m.ok)
        return;
    CHECK_EQ(m.rd(B::ID), B::ID_V6);
    CHECK_EQ(m.rd(B::STATUS) >> 4, 6);
    check_reset_values(m);

    // Written, then read back.
    m.wr(B::START1L, 0x34);
    m.wr(B::START1H, 0x12);
    CHECK_EQ(m.rd(B::START1L), 0x34);
    CHECK_EQ(m.rd(B::START1H), 0x12);
    m.wr(B::ROUTEL, 0xF0);
    m.wr(B::ROUTEH, 0xA5);
    CHECK_EQ(m.rd(B::ROUTEL), 0xF0);
    CHECK_EQ(m.rd(B::ROUTEH), 0xA5);
    m.wr(B::MONSEL, B::MONSEL_CPU1);
    CHECK_EQ(m.rd(B::MONSEL), B::MONSEL_CPU1);
    m.wr(B::PRIVPGL, 0x35); // page $1234 with ON
    m.wr(B::PRIVPGH, 0x12);
    CHECK_EQ(m.rd(B::PRIVPGL), 0x35);
    CHECK_EQ(m.rd(B::PRIVPGH), 0x12);
    m.wr(B::CPUCTL, B::CPU_PARK1); // CPU 1 still held in reset: not parked
    CHECK_EQ(m.rd(B::CPUCTL), B::CPU_PARK1);
    m.wr(B::IVBASEL, 0x40);
    m.wr(B::IVBASEH, 0x12);
    CHECK_EQ(m.rd(B::IVBASEL), 0x40);
    CHECK_EQ(m.rd(B::IVBASEH), 0x12);
    m.wr(B::MEMMODEL, 0x00); // read only
    CHECK_EQ(m.rd(B::MEMMODEL), B::MEMMODEL_COHERENT);
    m.wr(B::CPUID, 0x01);
    CHECK_EQ(m.rd(B::CPUID), 0);

    // The locks: LOCK1 taken by check_reset_values()'s read; a holder's second read says held, and any write
    // drops it.
    CHECK_EQ(m.rd(B::LOCK0 + 1), B::LOCK_HELD);
    CHECK_EQ(m.rd(B::LOCK0 + 1), B::LOCK_HELD);
    m.wr(B::LOCK0 + 1, 0x00);
    CHECK_EQ(m.rd(B::LOCK0 + 1), B::LOCK_TAKEN);

    // The IPI to CPU 0: pending, in the poll as ID 0 and on CPU 0's /IRQ, until CPU 0 writes IPIACK.
    CHECK(!m.bus().irq());
    m.wr(B::IPI, 0x01);
    CHECK_EQ(m.rd(B::IPI), 0x01);
    CHECK_EQ(m.rd(B::IRQL) & 0x01, 0);
    CHECK_EQ(m.rd(B::IRQWHO), B::IPI_MODULE);
    CHECK(m.bus().irq());
    m.wr(B::IPIACK, 0x00);
    CHECK_EQ(m.rd(B::IPI), 0);
    CHECK_EQ(m.rd(B::IRQL) & 0x01, 0x01);
    CHECK(!m.bus().irq());
    m.wr(B::IPI, 0x01);

    // A reset puts every one back, the locks freed and the IPI dropped.
    m.bus().reset();
    check_reset_values(m);

    // Revision 5, the frozen kits': $40-$4F free, reading $FF.
    Oo2 v5(false);
    CHECK(v5.ok);
    if (!v5.ok)
        return;
    CHECK_EQ(v5.rd(B::ID), B::ID_V5);
    for (uint32_t offset = B::CPUID; offset <= B::PRIVPGH; ++offset)
        CHECK_EQ(v5.rd(offset), 0xFF);
}

TEST(nb_rev6_no_cpu1)
{
    Oo2 m(true);
    CHECK(m.ok);
    if (!m.ok)
        return;
    m.wr(B::START1L, 0x00);
    m.wr(B::START1H, 0x20);
    m.wr(B::CPUCTL, B::CPU_RUN1);
    CHECK_EQ(m.rd(B::CPUCTL) & B::CPU_RUN1, B::CPU_RUN1);
    m.idle(2 * m.rig.cpu_hz() / 1000); // twice the millisecond OODOS waits
    CHECK_EQ(m.rd(B::CPUCTL) & B::CPU_SEEN, 0);
    m.wr(B::CPUCTL, 0x00); // carry on with one CPU
    CHECK_EQ(m.rd(B::CPUCTL), 0);
}

namespace
{
    /// A long store of the accumulator: STA $hhmmll.
    std::vector<uint8_t> sta_long(uint32_t a)
    {
        return {0x8F, static_cast<uint8_t>(a), static_cast<uint8_t>(a >> 8), static_cast<uint8_t>(a >> 16)};
    }
    std::vector<uint8_t> &operator+=(std::vector<uint8_t> &v, const std::vector<uint8_t> &more)
    {
        v.insert(v.end(), more.begin(), more.end());
        return v;
    }

    constexpr uint32_t VIA_COUNT = 0x003000, SPURIOUS_COUNT = 0x003001;
    constexpr uint16_t ON_VIA = 0x2100, ON_SPURIOUS = 0x2140;
    constexpr uint8_t VIA_MODULE = 0x6;
} // namespace

TEST(nb6_hold_no_false_irq)
{
    // The VIA held eight cycles by /WAIT: each of its writes 10 backplane cycles and the poll after it 1, where the
    // handler makes one in 5, so the queue fills and the clearing write is still on its way when RTI ends.
    Oo2 m(machine(true,
                  {{"northbridge  oo2  rev=6  rng_chip=locked", "northbridge  oo2  rev=6  bootsel  rng_chip=locked"},
                   {"via6522   6040-604F  space=io  name=via  irq",
                    "via6522   6040-604F  space=io  name=via  irq  wait=8"}},
                  "oo-2-rev6-hold.machine"));
    REQUIRE(m.ok);
    // Native mode, T1 one-shot with its interrupt on, CLI, then a loop.
    std::vector<uint8_t> main = {0x18, 0xFB, 0xA9, 0x00}; // clc; xce; lda #0
    main += sta_long(VIA_ACR);
    main += {0xA9, 0xC0}; // lda #$C0: IER's set, T1
    main += sta_long(VIA_IER);
    main += {0xA9, 0x00};
    main += sta_long(VIA_T1CL);
    main += {0xA9, 0x01}; // T1 at $0100: it starts
    main += sta_long(VIA_T1CH);
    const auto loop = static_cast<uint32_t>(0x002000 + main.size() + 1);
    main += {0x58, 0x80, 0xFE}; // cli; bra *
    // The VIA's handler: count, four writes that clear nothing (IFR with 0), the write that clears T1, RTI.
    std::vector<uint8_t> on_via = {0xEE, 0x00, 0x30, 0xA9, 0x00}; // inc VIA_COUNT; lda #0
    for (int i = 0; i < 4; ++i)
        on_via += sta_long(VIA_IFR);
    on_via += {0xA9, 0x40};
    on_via += sta_long(VIA_IFR);
    on_via += {0x40}; // rti
    m.rig.write_physical(0x002000, main);
    m.rig.write_physical(ON_VIA, on_via);
    m.rig.write_physical(ON_SPURIOUS, {0xEE, 0x01, 0x30, 0x40}); // inc SPURIOUS_COUNT; rti
    const uint32_t table = B::IVBASE_RESET;
    const auto jml = [](uint16_t to) {
        return std::vector<uint8_t>{0x5C, static_cast<uint8_t>(to), static_cast<uint8_t>(to >> 8), 0x00};
    };
    m.rig.write_physical(table + VIA_MODULE * B::IV_ENTRY, jml(ON_VIA));
    m.rig.write_physical(table + B::IV_SPURIOUS * B::IV_ENTRY, jml(ON_SPURIOUS));
    m.rig.write_physical(0x00FFFC, {0x00, 0x20});
    m.rig.write_physical(VIA_COUNT, {0, 0});
    m.rig.session().start();
    REQUIRE(m.rig.break_at_long(loop, ms(10), [&](const Rig &r) { return r.peek_physical(VIA_COUNT) != 0; }));
    // The handler has returned, and the IRQ check at RTI's end is made: the clearing write still on its way and
    // the VIA's interrupt still held off, so what follows tests the hold (whatever the cycles' figures are).
    const BackplaneQueue &q = *m.bus().backplane();
    CHECK(q.free_at() > m.bus().now());
    CHECK(q.held(0, m.bus().now()));
    for (int i = 0; i < 8; ++i) // the loop round a few more times: where a false interrupt would be taken
    {
        m.rig.session().run(1);
        REQUIRE(m.rig.break_at_long(loop, ms(1)));
    }
    CHECK_EQ(m.rig.peek_physical(VIA_COUNT), 1);
    CHECK_EQ(m.rig.peek_physical(SPURIOUS_COUNT), 0);
}

TEST(nb6_read_after_posted)
{
    Oo2 m(true);
    REQUIRE(m.ok);
    (void)m.rd_at(VIA_DDRA);
    const unsigned alone = m.bus().wait_states(); // a read with nothing queued
    m.wr_at(VIA_DDRA, 0x11);
    m.wr_at(VIA_DDRA, 0x22);
    m.wr_at(VIA_DDRB, 0x5A);
    m.wr_at(VIA_DDRA, 0x33);
    CHECK_EQ(m.rd_at(VIA_DDRA), 0x33);
    CHECK(m.bus().wait_states() > alone); // the read waited for the writes queued before it
}

TEST(nb6_aperture_word_join)
{
    Oo2 m(true);
    REQUIRE(m.ok);
    const BackplaneQueue &q = *m.bus().backplane();
    // A 16-bit store's two bytes: the even, then the odd above it in the next cycle. One word cycle.
    uint64_t before = q.write_cycles();
    m.wr_at(APERTURE + 0x10, 0xEF);
    m.wr_at(APERTURE + 0x11, 0xBE);
    CHECK_EQ(q.write_cycles() - before, 1u);
    CHECK_EQ(m.rig.peek_physical(APERTURE + 0x10), 0xEF);
    CHECK_EQ(m.rig.peek_physical(APERTURE + 0x11), 0xBE);
    // Not a pair: the odd byte first, or a cycle between them. Two byte cycles each.
    before = q.write_cycles();
    m.wr_at(APERTURE + 0x21, 0x12);
    m.wr_at(APERTURE + 0x20, 0x34);
    CHECK_EQ(q.write_cycles() - before, 2u);
    before = q.write_cycles();
    m.wr_at(APERTURE + 0x30, 0x56);
    (void)m.rd_at(0x001000); // a RAM read between
    m.wr_at(APERTURE + 0x31, 0x78);
    CHECK_EQ(q.write_cycles() - before, 2u);
    CHECK_EQ(m.rig.peek_physical(APERTURE + 0x20), 0x34);
    CHECK_EQ(m.rig.peek_physical(APERTURE + 0x21), 0x12);
    CHECK_EQ(m.rig.peek_physical(APERTURE + 0x30), 0x56);
    CHECK_EQ(m.rig.peek_physical(APERTURE + 0x31), 0x78);
}

namespace
{
    /// The serial card's VIA asserting /IRQ: T1 one-shot, its interrupt on, run out. By hand, as CPU 0's cycles.
    bool via_asserting(Oo2 &m)
    {
        m.wr_at(VIA_ACR, 0x00);
        m.wr_at(VIA_IER, 0xC0); // set: T1
        m.wr_at(VIA_T1CL, 0x02);
        m.wr_at(VIA_T1CH, 0x00); // it starts
        m.idle(200);
        return (m.rd(B::IRQL) & 1u << VIA_MODULE) == 0;
    }
} // namespace

TEST(nb6_no_poll_irq_high)
{
    Oo2 m(true);
    REQUIRE(m.ok);
    const BackplaneQueue &q = *m.bus().backplane();
    m.idle(4);
    REQUIRE(!m.bus().irq()); // no card asserting /IRQ
    const uint64_t before = q.last_poll();
    (void)m.rd_at(VIA_DDRA);
    CHECK_EQ(q.last_poll(), before);
    CHECK(!q.held(0, m.bus().now()));
    m.wr_at(VIA_DDRA, 0x00);
    CHECK_EQ(q.last_poll(), before);
    CHECK(!q.held(0, m.bus().now()));
    // With the VIA asserting it, the same two each make the poll and start the hold.
    REQUIRE(via_asserting(m));
    m.idle(40); // the backplane free again
    uint64_t last = q.last_poll();
    (void)m.rd_at(VIA_DDRA);
    CHECK(q.last_poll() > last);
    CHECK(q.held(0, m.bus().now()));
    last = q.last_poll();
    m.wr_at(VIA_DDRA, 0x00);
    CHECK(q.last_poll() > last);
    CHECK(q.held(0, m.bus().now()));
}

TEST(nb6_route_to_cpu1)
{
    Oo2 m(true);
    REQUIRE(m.ok);
    REQUIRE(via_asserting(m));
    m.idle(40);
    CHECK(m.bus().irq()); // on CPU 0, as on revision 5
    CHECK_EQ(m.rd(B::IRQWHO), VIA_MODULE);
    m.wr(B::ROUTEL, 1u << VIA_MODULE); // to CPU 1
    m.idle(40);
    CHECK(!m.bus().irq());
    CHECK_EQ(m.rd(B::IRQWHO), B::IRQWHO_NONE | B::IV_SPURIOUS);
    CHECK_EQ(m.rd(B::IRQL) & 1u << VIA_MODULE, 0u); // the line itself still low in the poll
    m.wr(B::ROUTEL, 0x00); // back to CPU 0
    m.idle(40);
    CHECK(m.bus().irq());
    CHECK_EQ(m.rd(B::IRQWHO), VIA_MODULE);
}

namespace
{
    constexpr uint32_t WATCHED = 0x001234, DONE = 0x003002;

    /// A program in RAM (`bootsel`) that writes MONSEL `monsel`, reads `watched`, marks DONE and loops; the
    /// Console card's read breakpoint on `watched`. @return whether the breakpoint was hit
    bool console_sees(uint8_t monsel, uint32_t watched)
    {
        Oo2 m(machine(true,
                      {{"northbridge  oo2  rev=6  rng_chip=locked",
                        "northbridge  oo2  rev=6  bootsel  rng_chip=locked"}},
                      "oo-2-rev6-bootsel.machine"));
        if (!m.ok)
            return false;
        ConsoleCard *card = m.rig.session().machine().find<ConsoleCard>();
        if (!card)
            return false;
        for (uint8_t i = 0; i < 3; ++i) // through the card's SPI header
            card->write(static_cast<uint8_t>(ConsoleCard::BPADDR + i), static_cast<uint8_t>(watched >> (8 * i)));
        card->write(ConsoleCard::BPCTRL, ConsoleCard::BP_ENABLE | ConsoleCard::BP_READ);
        std::vector<uint8_t> main = {0x18, 0xFB, 0xA9, monsel}; // clc; xce; lda #monsel
        main += sta_long(NB + B::MONSEL);
        main += {0xAF, static_cast<uint8_t>(watched), static_cast<uint8_t>(watched >> 8),
                 static_cast<uint8_t>(watched >> 16)}; // lda watched
        main += {0xA9, 0x01};
        main += sta_long(DONE);
        main += {0x80, 0xFE}; // bra *
        m.rig.write_physical(0x002000, main);
        m.rig.write_physical(0x00FFFC, {0x00, 0x20});
        m.rig.write_physical(DONE, {0});
        m.rig.session().start();
        m.rig.run_for(ms(1));
        const bool hit = (card->peek(ConsoleCard::STATUS) & ConsoleCard::HIT) != 0;
        if (!hit && m.rig.peek_physical(DONE) != 1)
            std::printf("  the program didn't run its read\n");
        return hit;
    }
} // namespace

TEST(nb6_monsel_console)
{
    CHECK(!console_sees(B::MONSEL_NONE, WATCHED)); // CPU 0's RAM: never on the backplane
    CHECK(console_sees(B::MONSEL_CPU0, WATCHED));  // copied there
    CHECK(console_sees(B::MONSEL_NONE, VIA_DDRA)); // a card's register: the backplane's own cycle
}

namespace
{
    /// The external grant's cycles, by the decoder's bus cycle they were made in.
    struct Granted : CycleObserver
    {
        std::vector<uint64_t> cycles;
        void on_cycle(const BusCycle &c) override { cycles.push_back(c.cycle); }
    };
} // namespace

TEST(nb6_grant_after_queue)
{
    // The VIA held by /WAIT, so posted writes queue up ahead of the CPU.
    Oo2 m(machine(true,
                  {{"via6522   6040-604F  space=io  name=via  irq",
                    "via6522   6040-604F  space=io  name=via  irq  wait=8"}},
                  "oo-2-rev6-slow-via.machine"));
    REQUIRE(m.ok);
    ConsoleCard *card = m.rig.session().machine().find<ConsoleCard>();
    REQUIRE(card != nullptr);
    const BackplaneQueue &q = *m.bus().backplane();
    Granted granted;
    m.bus().set_grant_observer(&granted);
    m.rig.write_physical(0x010000, {0x77});
    for (int i = 0; i < 3; ++i)
        m.wr_at(VIA_DDRA, static_cast<uint8_t>(i));
    const uint64_t drained = q.free_at();
    REQUIRE(drained > m.bus().now()); // the writes still queued
    for (uint8_t i = 0; i < 3; ++i) // an EXAM of $010000, as the remote presses it
        card->write(static_cast<uint8_t>(ConsoleCard::PADDR + i), static_cast<uint8_t>(0x010000 >> (8 * i)));
    card->write(ConsoleCard::KEYS, ConsoleCard::EXAM);
    REQUIRE(card->bus_request());
    (void)m.rd_at(0x001000); // the CPU's next cycle: the grant first
    m.bus().set_grant_observer(nullptr);
    CHECK_EQ(card->exam(), 0x77);
    REQUIRE(!granted.cycles.empty());
    for (const uint64_t c : granted.cycles)
        CHECK(c >= drained); // none of its cycles before the queue was empty
}

int main()
{
    return run_all();
}
