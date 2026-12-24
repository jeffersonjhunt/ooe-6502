/**
 * @file test_nb_timebase.cpp
 * @brief The north bridge's timebase: the 1 kHz tick, the millisecond counter and MSS; revision 4's divider and
 * millisecond mirror (DMA channel 7's internal line).
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * hw/design.md ("The timebase"; its tests B1-B9 in hw/testing.md) is the
 * spec; backplane_bridge.h says how the emulator times it. Tick k comes
 * floor(157,500 k / 11) OSC clocks after the reset's release, and a CPU cycle
 * is the machine's `clock cpu` ticks over its `clock osc` ticks of OSC (35 / 20
 * at 8.18 MHz): the rig reads both, so the ticks' cycles follow the clock.
 */

#include "harness.h"
#include "test_time.h"

#include "backplane_bridge.h"
#include "cpu6502.h"
#include "dma_controller.h"
#include "ds3231.h"
#include "machine.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace ooe::test;
using namespace ooe::emu;

namespace
{
    constexpr uint16_t NB = 0xC680;
    constexpr uint16_t RTCCTL = NB + BackplaneBridge::RTCCTL;
    constexpr uint16_t SEC = NB + BackplaneBridge::SEC;
    constexpr uint16_t MSSL = NB + BackplaneBridge::MSSL;
    constexpr uint16_t MSSH = NB + BackplaneBridge::MSSH;
    constexpr uint16_t TBCTL = NB + BackplaneBridge::TBCTL;
    constexpr uint16_t MS0 = NB + BackplaneBridge::MS0;
    constexpr uint16_t TBSUBL = NB + BackplaneBridge::TBSUBL;
    constexpr uint16_t TBSUBH = NB + BackplaneBridge::TBSUBH;
    constexpr uint16_t IRQH = NB + BackplaneBridge::IRQH;
    constexpr uint16_t MIRCTL = NB + BackplaneBridge::MIRCTL;
    constexpr uint16_t TBDIVL = NB + BackplaneBridge::TBDIVL;
    constexpr uint16_t TBDIVH = NB + BackplaneBridge::TBDIVH;
    constexpr uint8_t MIRE = BackplaneBridge::MIR_MIRE, MLATE = BackplaneBridge::MIR_MLATE;
    constexpr uint16_t DMA = 0xC400;
    constexpr uint32_t MIRROR_AT = 0x0F000; ///< where the tests' channel 7 writes MS0-MS3
    constexpr uint8_t MSF = BackplaneBridge::TB_MSF, OVR = BackplaneBridge::TB_OVR, MSIE = BackplaneBridge::TB_MSIE,
                      SYNC = BackplaneBridge::TB_SYNC;
    const Ds3231::Time START{2026, 11, 22, 9, 30, 0, 1};

    /// The bridge on 1 MB of RAM (and the DMA controller with `dma`), powered on.
    struct Rig
    {
        explicit Rig(bool dma = false)
        {
            MachineOptions opt;
            opt.rtc = std::make_shared<Ds3231>(START);
            std::string error;
            std::string text = "cpu w65c02s\nnorthbridge backplane bootsel\nram 00000-FFFFF name=ram\n";
            if (dma)
                text += "dma 400-47F space=io name=dma irq\n";
            m = Machine::build(text, "nb3.machine", opt, error);
            if (!m)
                std::printf("  %s\n", error.c_str());
            bridge = m->find<BackplaneBridge>();
            rtc = bridge->rtc().get();
            const timebase::Rational cpu = m->clock("cpu")->ticks_per_cycle(), osc = m->clock("osc")->ticks_per_cycle();
            osc_num = cpu.num * osc.den;
            osc_den = cpu.den * osc.num;
            m->bus().reset();
        }
        /// The cycle (from the release, counted from 0) tick k lands in: the one holding OSC clock
        /// T = floor(157,500 k / 11), seen from the first cycle after which more than T OSC clocks have passed,
        /// osc_num / osc_den a cycle: ceil(osc_den (T + 1) / osc_num) - 1.
        uint64_t tick_cycle(uint64_t k) const
        {
            const uint64_t t = 157'500 * k / 11;
            return (osc_den * (t + 1) + osc_num - 1) / osc_num - 1;
        }
        /// The ticks that have landed before cycle `c`.
        uint32_t ticks_before(uint64_t c) const
        {
            uint32_t k = 0;
            while (tick_cycle(k + 1) < c)
                ++k;
            return k;
        }
        Decoder &bus() { return m->bus(); }
        /// The CPU's clock (Machine::cpu_hz()): what the tests' durations are converted at.
        uint32_t cpu_hz() const { return m->cpu_hz(); }
        /// `n` idle bus cycles, then everything caught up.
        void idle(uint64_t n)
        {
            for (uint64_t i = 0; i < n; ++i)
                bus().idle();
            bus().sync();
        }
        /// Idle to cycle `c` from the release.
        void to(uint64_t c)
        {
            if (bus().now() < c)
                idle(c - bus().now());
        }
        bool line() // IRQH bit 5 low: the bridge interrupting
        {
            return (bus().read(IRQH) & 0x20) == 0;
        }
        /// Until the second's read has landed (RTCCTL's BUSY clear). Bounded by a second: a read that never lands
        /// is a failure, said, not a hang. @return whether it landed
        bool settle()
        {
            const uint64_t limit = bus().now() + cycles(ooe::test::seconds(1), *this);
            for (bus().sync(); bridge->rtcctl() & BackplaneBridge::RTC_BUSY; bus().sync())
            {
                if (bus().now() >= limit)
                {
                    std::printf("  settle: the second's read never landed\n");
                    return false;
                }
                bus().idle();
            }
            return true;
        }
        /// On to the chip's next edge: its second's read under way (RTCCTL's BUSY set). Bounded by two seconds (an
        /// edge comes each second): none is a failure, said, not a hang. @return whether it came
        bool next_edge()
        {
            const uint64_t limit = bus().now() + cycles(ooe::test::seconds(2), *this);
            while (!(bridge->rtcctl() & BackplaneBridge::RTC_BUSY))
            {
                if (bus().now() >= limit)
                {
                    std::printf("  next_edge: no edge in two seconds\n");
                    return false;
                }
                idle(100);
            }
            return true;
        }
        /// `n` idle bus cycles, each one caught up after, as the run loop samples /IRQ after each instruction:
        /// the mirror's request is seen at the next. @return the cycles a bus master took.
        uint64_t step(uint64_t n)
        {
            uint64_t stolen = 0;
            for (uint64_t i = 0; i < n; ++i)
            {
                bus().idle();
                stolen += bus().stolen();
                bus().sync();
            }
            return stolen;
        }
        /// step() a cycle at a time until `done()` holds, up to `max` cycles: a failure, said, past them.
        /// @return whether it held
        template <typename P>
        bool step_until(P done, uint64_t max, const char *what)
        {
            for (uint64_t n = 0; !done(); ++n)
            {
                if (n == max)
                {
                    std::printf("  step_until: no %s in %llu cycles\n", what, static_cast<unsigned long long>(max));
                    return false;
                }
                step(1);
            }
            return true;
        }
        /// Step to cycle `c` from the release. @return the cycles a bus master took.
        uint64_t step_to(uint64_t c) { return bus().now() < c ? step(c - bus().now()) : 0; }
        /// Channel `n`'s block ($C400 + $10 n, revision 3), as software reaches it; the master enable on, BURST 7
        /// (no limit).
        void channel(unsigned n, uint32_t addr, uint32_t count, uint8_t mode, uint8_t card, uint32_t dest = 0)
        {
            const uint16_t b = static_cast<uint16_t>(DMA + DmaController::BLOCK_SIZE * n);
            bus().poke(DMA + DmaController::CONTROL, 0x71);
            for (unsigned i = 0; i < 3; ++i)
            {
                bus().poke(static_cast<uint16_t>(b + DmaController::ADDR + i), static_cast<uint8_t>(addr >> 8 * i));
                bus().poke(static_cast<uint16_t>(b + DmaController::DEST + i), static_cast<uint8_t>(dest >> 8 * i));
            }
            bus().poke(static_cast<uint16_t>(b + DmaController::COUNT), static_cast<uint8_t>(count));
            bus().poke(static_cast<uint16_t>(b + DmaController::COUNT + 1), static_cast<uint8_t>(count >> 8));
            bus().poke(static_cast<uint16_t>(b + DmaController::MODE), mode);
            bus().poke(static_cast<uint16_t>(b + DmaController::CARD), card);
        }
        void arm(unsigned n, uint8_t ctrl)
        {
            bus().poke(DMA + DmaController::CONTROL, 0x71);
            bus().poke(static_cast<uint16_t>(DMA + DmaController::BLOCK_SIZE * n + DmaController::CTRL), ctrl);
        }
        /// Channel 7 as OODOS programs it (MODE $42: to memory, block, AUTO; COUNT 4; CARD $0D) at `at`, MIRE on.
        void mirror(uint32_t at = MIRROR_AT)
        {
            channel(7, at, 4, DmaController::BLOCK | DmaController::AUTO | DmaController::TO_MEMORY, 0x0D);
            arm(7, DmaController::ENABLE);
            bus().poke(MIRCTL, MIRE);
        }
        /// The four bytes the mirror wrote at `at`.
        uint32_t mirrored(uint32_t at = MIRROR_AT) const
        {
            uint32_t v = 0;
            for (unsigned i = 0; i < 4; ++i)
                v |= static_cast<uint32_t>(m->bus().peek_physical(at + i)) << 8 * i;
            return v;
        }

        std::unique_ptr<Machine> m;
        BackplaneBridge *bridge{nullptr};
        Ds3231 *rtc{nullptr};
        uint64_t osc_num{7}, osc_den{4}; ///< OSC clocks a CPU cycle, num / den (7 / 4 at 8.18 MHz)
    };
} // namespace

TEST(ticks_come_at_the_crystal_s_millisecond)
{
    // B1. Each of ticks 1-1,100 lands in cycle floor(78,750 k / 11): not a cycle before, and MS gains it then. After
    // 1,100 ticks (100 times 11 ms) MS is 1,100. Must fail with the 2-in-11 step removed (7,159 cycles always: 12.7
    // ppm fast), or the long periods on the wrong count.
    Rig r;
    REQUIRE(r.bus().now() == 0);
    unsigned wrong = 0;
    for (uint64_t k = 1; k <= 1100; ++k)
    {
        r.to(r.tick_cycle(k));
        const uint32_t before = r.bridge->ms();
        r.idle(1);
        const uint32_t after = r.bridge->ms();
        if ((before != k - 1 || after != k) && wrong++ < 5)
            std::printf("  tick %llu: MS %u before its cycle %llu, %u after\n", static_cast<unsigned long long>(k),
                        before, static_cast<unsigned long long>(r.tick_cycle(k)), after);
    }
    CHECK_EQ(wrong, 0u);
    CHECK_EQ(r.bridge->ms(), 1100u);
    CHECK_EQ(r.tick_cycle(1100), 15'750'000 * r.osc_den / r.osc_num); // 1.1 s of the crystal (9,000,000 cycles at 8.18 MHz)
}

TEST(the_latch_holds_four_bytes_across_a_carry)
{
    // B2. MS just below a carry into MS3: MS0 read, the carry, then MS1-MS3 give the latch's moment, not the
    // count's now; TBSUB comes from the same latch, and a later read of MS0 takes a new one. Must fail with MS1-MS3
    // read live, or TBSUB not latched.
    Rig r;
    r.to(r.tick_cycle(3) + 1000);
    r.bridge->set_ms(0x00FFFFFE);
    r.to(r.tick_cycle(4) + 2000); // MS $00FFFFFF, 2,000 cycles into the millisecond
    CHECK_EQ(r.bus().read(MS0), 0xFF);
    const unsigned sub = r.bus().read(TBSUBL) | r.bus().read(TBSUBH) << 8;
    CHECK(sub >= 1999 && sub <= 2001);
    r.to(r.tick_cycle(5) + 500); // the carry: MS $01000000
    REQUIRE(r.bridge->ms() == 0x01000000);
    CHECK_EQ(r.bus().read(NB + BackplaneBridge::MS0 + 1), 0xFF);
    CHECK_EQ(r.bus().read(NB + BackplaneBridge::MS0 + 2), 0xFF);
    CHECK_EQ(r.bus().read(NB + BackplaneBridge::MS0 + 3), 0x00);
    CHECK_EQ(static_cast<unsigned>(r.bus().read(TBSUBL) | r.bus().read(TBSUBH) << 8), sub);
    CHECK_EQ(r.bus().read(MS0), 0x00); // a new latch, six bus cycles after tick 5's + 500
    CHECK_EQ(r.bus().read(NB + BackplaneBridge::MS0 + 3), 0x01);
    const unsigned now = r.bus().read(TBSUBL) | r.bus().read(TBSUBH) << 8;
    if (now < 504 || now > 507)
        std::printf("  TBSUB %u after the carry, %u before\n", now, sub);
    CHECK(now >= 504 && now <= 507);
}

TEST(msf_interrupts_until_acknowledged)
{
    // B3. MSF with MSIE pulls IRQH bit 5; a read of TBCTL leaves it, a 0 written to MSF leaves it, a 1 lets it go
    // (until the next tick); MSIE off lets it go with MSF still set. Must fail with the acknowledge done by a read
    // (as the VIA's T1CL), or irq() not gated by MSIE.
    Rig r;
    r.bus().write(TBCTL, MSIE);
    r.to(r.tick_cycle(1) + 1);
    CHECK(r.bus().irq());
    CHECK(r.line());
    CHECK_EQ(r.bus().read(TBCTL) & (MSF | MSIE), MSF | MSIE);
    CHECK(r.bus().irq()); // the read cleared nothing
    r.bus().write(TBCTL, MSIE); // MSF 0: left as it is
    CHECK(r.bus().irq());
    r.bus().write(TBCTL, MSF | OVR | MSIE); // the tick's acknowledge
    CHECK(!r.bus().irq());
    CHECK(!r.line());
    CHECK_EQ(r.bus().read(TBCTL) & (MSF | OVR | MSIE), MSIE);
    r.to(r.tick_cycle(2) + 1);
    CHECK(r.bus().irq());
    r.bus().write(TBCTL, 0x00); // MSIE off, MSF kept
    CHECK(!r.bus().irq());
    CHECK_EQ(r.bus().read(TBCTL) & (MSF | MSIE), MSF);
}

TEST(a_tick_under_dma_is_counted)
{
    // B4. 6502 code starts a 64 KB copy, memory to memory, that holds the CPU 131,073 cycles (18.3 ms at 7.16 MHz, 16.0
    // at 8.18): MS has every tick it covered (18 at 7.16 MHz, 16 at 8.18, exactly: the ticks before the cycle it ends at), MSF and OVR are set, and with MSIE it is one interrupt, gone at one
    // acknowledge. Must fail if OVR is never set, or the counter misses ticks the CPU didn't see.
    Rig r(true);
    const std::vector<uint8_t> prog = {
        0xA9, 0x71, 0x8D, 0x7E, 0xC4, // LDA #$71; STA CONTROL; then channel 3's block, $C430
        0xA9, 0x00, 0x8D, 0x30, 0xC4, 0x8D, 0x31, 0xC4, 0xA9, 0x02, 0x8D, 0x32, 0xC4, // source $20000
        0xA9, 0x00, 0x8D, 0x38, 0xC4, 0x8D, 0x39, 0xC4, 0xA9, 0x03, 0x8D, 0x3A, 0xC4, // dest $30000
        0xA9, 0x00, 0x8D, 0x34, 0xC4, 0x8D, 0x35, 0xC4,                               // COUNT 0: 64 KB
        0xA9, 0x08, 0x8D, 0x36, 0xC4,                                                 // MODE memory to memory
        0xA9, 0x03, 0x8D, 0x37, 0xC4,                                                 // CTRL ENABLE + REQ

        0xEA,                                                                         // NOP: the copy runs here
        0xDB,                                                                         // STP
    };
    for (size_t i = 0; i < prog.size(); ++i)
        r.bus().poke(static_cast<uint16_t>(0x0200 + i), prog[i]);
    Cpu6502 cpu(r.bus(), Cpu6502::Model::W65C02S);
    Registers regs;
    regs.pc = 0x0200;
    regs.p = 0x24;
    cpu.set_regs(regs);
    for (int i = 0; i < 1000 && cpu.state() != Cpu6502::State::Stopped; ++i)
        cpu.step();
    REQUIRE(cpu.state() == Cpu6502::State::Stopped);
    r.bus().sync();
    const uint64_t now = r.bus().now();
    std::printf("  the program and the copy: %llu cycles\n", static_cast<unsigned long long>(now));
    CHECK(now > 131'073 && now < r.tick_cycle(r.ticks_before(131'073) + 1));
    CHECK_EQ(r.bridge->ms(), r.ticks_before(now));
    CHECK_EQ(r.bus().read(TBCTL) & (MSF | OVR), MSF | OVR);
    r.bus().write(TBCTL, MSIE);
    CHECK(r.bus().irq());
    r.bus().write(TBCTL, MSF | OVR | MSIE);
    CHECK(!r.bus().irq());
    CHECK_EQ(r.bus().read(TBCTL) & (MSF | OVR), 0);
}

TEST(mss_restarts_with_each_second)
{
    // B5. The DS3231 1,000 ppm fast, then 1,000 ppm slow, for 30 s each: read in order (SEC, then MSSL and MSSH)
    // every 300 cycles, the time never goes backwards, MSS is never past 999, and at each second's change it reads
    // 0 or 1. Across each second's read (SEC read before it lands, MSSL and MSSH after), MSS is still the old
    // second's (990 or more), from SEC's latch: never the old second with the new one's milliseconds, whole or
    // in part. Must fail with MSS the free-running tick's count modulo 1,000, or
    // MSSL and MSSH read live.
    for (const double ppm : {1000.0, -1000.0})
    {
        std::printf("  the chip %+.0f ppm\n", ppm);
        Rig r;
        r.rtc->set_skew_ppm(ppm);
        r.bus().sync();
        unsigned seconds = 0, bad_change = 0, backwards = 0, past = 0, torn = 0;
        uint8_t last_sec = r.bus().read(SEC);
        unsigned last_ms = r.bus().read(MSSL) | r.bus().read(MSSH) << 8;
        bool busy_seen = false;
        const uint64_t end = cycles(ooe::test::seconds(30), r);
        while (r.bus().now() < end)
        {
            r.idle(300);
            const bool busy = (r.bridge->rtcctl() & BackplaneBridge::RTC_BUSY) != 0;
            if (busy && !busy_seen && seconds > 0)
            {
                // The edge fell; its read is under way: SEC now, MSS once it has landed.
                const uint8_t sec = r.bus().read(SEC);
                REQUIRE(r.settle());
                const unsigned ms = r.bus().read(MSSL) | r.bus().read(MSSH) << 8;
                if (sec == last_sec && ms < 990 && torn++ < 3)
                    std::printf("  SEC %02X with MSS %u across the read\n", sec, ms);
            }
            busy_seen = busy;
            const uint8_t sec = r.bus().read(SEC);
            const unsigned ms = r.bus().read(MSSL) | r.bus().read(MSSH) << 8;
            if (ms > 999)
                ++past;
            if (sec != last_sec)
            {
                ++seconds;
                if (ms > 1 && bad_change++ < 3)
                    std::printf("  second %u: MSS %u at the change\n", seconds, ms);
            }
            else if (ms < last_ms && backwards++ < 3)
                std::printf("  SEC %02X: MSS %u after %u\n", sec, ms, last_ms);
            last_sec = sec;
            last_ms = ms;
        }
        CHECK(seconds >= 29 && seconds <= 31);
        CHECK_EQ(bad_change, 0u);
        CHECK_EQ(backwards, 0u);
        CHECK_EQ(past, 0u);
        CHECK_EQ(torn, 0u);
        CHECK(r.bus().read(TBCTL) & SYNC);
    }
}

TEST(the_tick_needs_no_clock_chip)
{
    // B6. SYNC is clear from power-on until the first second's read lands. Then the chip's square wave stops (its
    // INTCN set behind the bridge's back): SYNC stays 1.1 s after the last edge and then clears, MSS holds at 999,
    // and the tick and MS go on as before. Must fail with the tick taken from the chip's seconds, or SYNC never
    // cleared.
    Rig r;
    CHECK_EQ(r.bus().read(TBCTL) & SYNC, 0);
    REQUIRE(r.next_edge());
    const uint64_t edge = r.bus().now();
    CHECK_EQ(r.bus().read(TBCTL) & SYNC, 0); // the edge, its read not landed yet
    REQUIRE(r.settle());
    CHECK(r.bus().read(TBCTL) & SYNC);
    r.rtc->write(Ds3231::CONTROL, Ds3231::INTCN); // SQW stopped: no more edges
    r.to(edge + cycles(ms(1'100), r) - 200);
    CHECK(r.bus().read(TBCTL) & SYNC);
    r.to(edge + cycles(ms(1'100), r) + 200);
    CHECK_EQ(r.bus().read(TBCTL) & SYNC, 0);
    r.to(edge + cycles(seconds(3), r));
    r.bus().read(SEC);
    CHECK_EQ(r.bus().read(MSSL) | r.bus().read(MSSH) << 8, 999);
    const uint64_t c = r.bus().now();
    uint64_t k = 0;
    while (r.tick_cycle(k + 1) < c)
        ++k;
    CHECK_EQ(uint64_t{r.bridge->ms()}, k); // every tick since the release
}

TEST(tie_is_gone)
{
    // B7. TICK is still set by each second's read and cleared by a 1, but TIE written 1 reads 0 and nothing
    // interrupts. Must fail with TIE kept, or TICK interrupting.
    Rig r;
    r.bus().write(RTCCTL, BackplaneBridge::RTC_TIE);
    CHECK_EQ(r.bus().read(RTCCTL) & BackplaneBridge::RTC_TIE, 0);
    REQUIRE(r.next_edge());
    REQUIRE(r.settle());
    CHECK(r.bus().read(RTCCTL) & BackplaneBridge::RTC_TICK);
    CHECK(!r.bus().irq());
    r.bus().write(RTCCTL, BackplaneBridge::RTC_TICK);
    CHECK_EQ(r.bus().read(RTCCTL) & BackplaneBridge::RTC_TICK, 0);
    CHECK(!r.bus().irq());
}

TEST(resets_and_apple_ii_mode)
{
    // B8. A hard reset: MS 0 at the first instruction and MSIE off. A /RESET pulse (Apple II mode's entry): MS runs
    // on, MSIE off. In Apple II mode (912 OSC clocks in 65 cycles) MS gains 1,000 a second of the crystal. Must
    // fail with the divider counting the CPU's cycles (sevenfold slow in Apple II mode), or the pulse clearing MS.
    Rig r;
    r.bus().write(TBCTL, MSIE);
    r.idle(cycles(ms(100), r));
    REQUIRE(r.bridge->ms() >= 99);
    r.bus().reset();
    CHECK_EQ(r.bridge->ms(), 0u);
    CHECK_EQ(r.bus().read(TBCTL) & (MSF | OVR | MSIE), 0);
    r.bus().write(TBCTL, MSIE);
    r.idle(cycles(ms(100), r));
    const uint32_t before = r.bridge->ms();
    r.bus().write(NB + BackplaneBridge::MODE, BackplaneBridge::MODE_APPLE);
    REQUIRE(r.bridge->take_reset());
    r.bridge->reset_pulse();
    REQUIRE(r.bridge->apple());
    CHECK(r.bridge->ms() >= before);
    CHECK_EQ(r.bridge->tbctl() & MSIE, 0); // (in Apple II mode the CPU's $C6A8 is the IIe's)
    const uint32_t from = r.bridge->ms();
    r.idle(cycles(seconds(1), r)); // a second at Apple II mode's 1,020,484 Hz
    const uint32_t gained = r.bridge->ms() - from;
    std::printf("  a second in Apple II mode: MS gained %u\n", gained);
    CHECK(gained >= 999 && gained <= 1001);
    // Revision 4's: no mirror request in Apple II mode, MIRE or not; the /RESET pulse and a hard reset put MIRCTL
    // to 0 and TBDIV to 1.
    r.bridge->write(BackplaneBridge::MIRCTL, MIRE);
    // A wait for nothing, bounded: a request would come with a tick, so on to the next tick's landing.
    const uint32_t ms_then = r.bridge->ms();
    for (uint64_t n = 0; r.bridge->ms() == ms_then; ++n)
    {
        REQUIRE(n < cycles(ooe::test::ms(2), r));
        r.idle(1);
    }
    CHECK(!r.bridge->mirror_request());
    r.bus().pulse_reset();
    CHECK_EQ(r.bridge->mirctl(), 0);
    r.bus().reset();
    CHECK(!r.bridge->apple());
    r.bus().write(MIRCTL, MIRE);
    r.bus().write(TBDIVL, 5);
    r.bus().write(TBDIVH, 0);
    r.idle(cycles(ms(3), r)); // two ticks or more, no DMA controller to take the request
    CHECK(r.bridge->mirror_request());
    CHECK_EQ(r.bus().read(MIRCTL), MIRE | MLATE);
    r.bus().pulse_reset(); // native mode's /RESET pulse
    CHECK_EQ(r.bus().read(MIRCTL), 0);
    CHECK(!r.bridge->mirror_request());
    CHECK_EQ(r.bus().read(TBDIVL), 1);
    r.bus().write(MIRCTL, MIRE);
    r.bus().write(TBDIVH, 0); // TBDIVL's held 0 with it: n = 0
    CHECK_EQ(r.bus().read(TBDIVL), 0);
    r.bus().reset();
    CHECK_EQ(r.bus().read(MIRCTL), 0);
    CHECK_EQ(r.bus().read(TBDIVL), 1);
    CHECK_EQ(r.bus().read(TBDIVH), 0);
}

TEST(a_peek_latches_nothing)
{
    // B9. The debugger looks at MS0 and SEC (peek, as the WebUI's memory view does) between a CPU's read of MS0 and
    // its read of MS1, and of SEC and MSSL: the CPU still gets its own latch. Must fail with peek() calling read().
    Rig r;
    r.idle(1000);
    r.bridge->set_ms(0x123456FD);
    CHECK_EQ(r.bus().read(MS0), 0xFD);
    CHECK_EQ(r.bus().read(SEC), 0x00);
    const unsigned mss = r.bus().read(MSSL);
    r.to(r.tick_cycle(6)); // MS past $12345700, MSS on
    REQUIRE(r.bridge->ms() >= 0x12345700);
    CHECK_EQ(r.bus().peek(MS0), static_cast<uint8_t>(r.bridge->ms()));
    r.bus().peek(SEC);
    CHECK_EQ(r.bus().read(NB + BackplaneBridge::MS0 + 1), 0x56);
    CHECK_EQ(r.bus().read(MSSL), mss);
}

// --- Revision 4: the tick hook's divider and the millisecond mirror (hw/design.md, "The north bridge, revision 4") --

TEST(the_divider_sets_msf_at_every_nth_tick)
{
    // TBDIV reads 1 after reset (MSF at every tick). TBDIVL's write is held: the period stays 1, MSF at each tick,
    // until TBDIVH's write loads n = 3 and restarts the count, so MSF comes at the 3rd, 6th and 9th tick after it,
    // OVR at the 6th with MSF left set; at 0 no MSF in 10 ticks; a TBDIVH write part way through a count starts it
    // again at n. Must fail with the reload at n + 1, or TBDIVL's write loading the period.
    Rig r;
    CHECK_EQ(r.bus().read(TBDIVL), 1);
    CHECK_EQ(r.bus().read(TBDIVH), 0);
    uint64_t k = 2;
    r.to(r.tick_cycle(k) + 100);
    r.bus().write(TBCTL, MSF | OVR);
    r.bus().write(TBDIVL, 3); // held
    CHECK_EQ(r.bus().read(TBDIVL), 1);
    r.to(r.tick_cycle(++k) + 100);
    CHECK(r.bus().read(TBCTL) & MSF); // still every tick
    r.bus().write(TBCTL, MSF | OVR);
    r.bus().write(TBDIVH, 0); // n = 3, the count from here
    CHECK_EQ(r.bus().read(TBDIVL), 3);
    CHECK_EQ(r.bus().read(TBDIVH), 0);
    unsigned seen[10] = {};
    for (unsigned i = 1; i <= 9; ++i)
    {
        r.to(r.tick_cycle(++k) + 100);
        const uint8_t t = r.bus().read(TBCTL);
        seen[i] = t & (MSF | OVR);
        if (i == 3 || i == 9)
            r.bus().write(TBCTL, MSF | OVR); // acknowledged at 3 and 9; left at 6, so OVR comes with it there
    }
    for (unsigned i = 1; i <= 9; ++i)
        std::printf("  tick %u after TBDIVH: TBCTL MSF/OVR $%02X\n", i, seen[i]);
    for (unsigned i : {1u, 2u, 4u, 5u})
        CHECK_EQ(seen[i], 0u);
    CHECK_EQ(seen[3], unsigned{MSF});
    CHECK_EQ(seen[6], unsigned{MSF});
    CHECK_EQ(seen[7], unsigned{MSF});      // left set: no new one
    CHECK_EQ(seen[9], unsigned{MSF | OVR}); // the 9th, MSF still set from the 6th
    // A restart part way: two ticks into a count, TBDIVH again: three more ticks to the next MSF.
    r.to(r.tick_cycle(k += 2) + 100);
    CHECK_EQ(r.bus().read(TBCTL) & MSF, 0);
    r.bus().write(TBDIVH, 0);
    r.to(r.tick_cycle(k += 2) + 100);
    CHECK_EQ(r.bus().read(TBCTL) & MSF, 0); // the old count would have ended here
    r.to(r.tick_cycle(++k) + 100);
    CHECK(r.bus().read(TBCTL) & MSF);
    // n = 0: never.
    r.bus().write(TBDIVL, 0);
    r.bus().write(TBDIVH, 0);
    r.bus().write(TBCTL, MSF | OVR | MSIE);
    const uint32_t from = r.bridge->ms();
    r.to(r.tick_cycle(k + 10) + 100);
    CHECK_EQ(r.bridge->ms(), from + 10); // the counter runs on
    CHECK_EQ(r.bus().read(TBCTL) & (MSF | OVR), 0);
    CHECK(!r.bus().irq());
}

TEST(the_mirror_writes_ms_each_tick_in_five_cycles)
{
    // Channel 7 programmed as OODOS does it and MIRE on: each tick, one take of 5 cycles (the takeover and four
    // fly-by bytes, no poll), and MS0-MS3 in memory equal to MS from the cycle after it to the next tick. 50 ticks,
    // 250 cycles stolen; MLATE clear. MIRE off: no more writes, nothing stolen. Must fail with TC not taking the
    // request (the channel taken again at every cycle).
    Rig r(true);
    r.step_to(r.tick_cycle(3) + 50);
    r.mirror();
    uint64_t stolen = 0;
    unsigned wrong = 0;
    for (uint64_t k = 4; k < 54; ++k)
    {
        stolen += r.step_to(r.tick_cycle(k) + 1);
        stolen += r.step(10);
        if (r.mirrored() != r.bridge->ms() && wrong++ < 5)
            std::printf("  tick %llu: the area has %u, MS %u\n", static_cast<unsigned long long>(k), r.mirrored(),
                        r.bridge->ms());
    }
    stolen += r.step_to(r.tick_cycle(54) - 10);
    std::printf("  50 ticks: %llu cycles stolen\n", static_cast<unsigned long long>(stolen));
    CHECK_EQ(wrong, 0u);
    CHECK_EQ(stolen, 250u);
    CHECK_EQ(r.mirrored(), 53u);
    CHECK_EQ(r.bus().read(MIRCTL), MIRE); // MLATE clear
    CHECK_EQ(r.bus().read(DMA + DmaController::STATUS) & 0x80, 0x80); // channel 7's terminal count, each time
    r.bus().write(MIRCTL, 0);
    CHECK_EQ(r.step_to(r.tick_cycle(60)), 0u); // a wait for nothing: six ticks with MIRE off, none taken
    CHECK_EQ(r.mirrored(), 53u);
}

TEST(a_4096_cycle_piece_holds_the_mirror_back)
{
    // A tick raises the request; in the same cycle channel 3 is started on a 2,048-byte copy, memory to memory
    // (4,096 cycles, one take at BURST 7). Channel 3 goes first, the mirror writes when the piece ends, inside the
    // millisecond, with the count of that tick. Must fail with channel 7 granted ahead of channels 0-6.
    struct Writes : CycleObserver
    {
        void on_cycle(const BusCycle &c) override
        {
            if (c.dma && c.write)
                addrs.push_back(c.addr);
        }
        std::vector<uint16_t> addrs;
    } writes;
    Rig r(true);
    r.bus().set_dma_observer(&writes);
    r.step_to(r.tick_cycle(3) + 50);
    r.mirror();
    r.step_to(r.tick_cycle(5) - 50);
    r.bus().poke(DMA + DmaController::CONTROL, 0x70); // the master off a moment
    r.step_to(r.tick_cycle(5) + 1); // tick 5's request up, as of this cycle
    REQUIRE(r.bridge->mirror_request());
    r.channel(3, 0x20000, 2048, DmaController::MEM_TO_MEM, DmaController::CARD_NONE, 0x30000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ);
    r.bus().poke(DMA + DmaController::CONTROL, 0x71); // on again, as OODOS leaves it
    writes.addrs.clear();
    const uint64_t start = r.bus().now();
    r.step(1); // channel 3's piece
    const uint64_t piece = r.bus().now() - start;
    REQUIRE(r.step_until([&] { return !r.bridge->mirror_request(); }, 100, "mirror's take")); // the mirror's take
    std::printf("  the piece: %llu cycles; then %zu writes\n", static_cast<unsigned long long>(piece),
                writes.addrs.size());
    CHECK(piece >= 4096 && piece < 4100);
    REQUIRE(writes.addrs.size() == size_t{2048 + 4});
    CHECK_EQ(writes.addrs.front(), 0x0000); // channel 3's dest first ($30000)
    CHECK_EQ(writes.addrs[2047], 0x07FF);
    CHECK_EQ(writes.addrs[2048], static_cast<uint16_t>(MIRROR_AT)); // then the mirror's
    CHECK(r.bus().now() < r.tick_cycle(6)); // inside the millisecond
    CHECK_EQ(r.mirrored(), 5u);
    CHECK_EQ(r.bus().read(MIRCTL), MIRE); // not late
}

TEST(a_piece_past_the_next_tick_sets_mlate_and_the_mirror_writes_the_latest_count)
{
    // As above with a copy longer than a millisecond (whole 2 KB: 4,096 bytes, 8,192 cycles, at 7.16 and 8.18 MHz;
    // 6,144 at 10.23): tick 6 comes while tick 5's request still waits, so MLATE is set, and the one take after the
    // piece writes 6, the latest count; a 1 written clears MLATE.
    Rig r(true);
    const auto bytes = static_cast<uint32_t>((cycles(ms(1), r) / 4096 + 1) * 2048); // two cycles a byte: past the next tick
    r.step_to(r.tick_cycle(3) + 50);
    r.mirror();
    r.step_to(r.tick_cycle(5) - 50);
    r.bus().poke(DMA + DmaController::CONTROL, 0x70); // the master off a moment
    r.step_to(r.tick_cycle(5) + 1);
    REQUIRE(r.bridge->mirror_request());
    r.channel(3, 0x20000, bytes, DmaController::MEM_TO_MEM, DmaController::CARD_NONE, 0x30000);
    r.arm(3, DmaController::ENABLE | DmaController::REQ); // (the master on again with it)
    const uint64_t stolen = r.step(20);
    std::printf("  %llu cycles stolen\n", static_cast<unsigned long long>(stolen));
    CHECK_EQ(stolen, 2 * uint64_t{bytes} + 1 + 5); // the piece and its takeover, then one mirror take
    CHECK(r.bus().now() > r.tick_cycle(6));
    CHECK_EQ(r.mirrored(), 6u);
    CHECK_EQ(r.bus().read(MIRCTL), MIRE | MLATE);
    r.bus().write(MIRCTL, MIRE | MLATE);
    CHECK_EQ(r.bus().read(MIRCTL), MIRE);
}

TEST(the_mirror_takes_no_cpu_latch)
{
    // The CPU reads MS0 at $000000FF (latching MS1-MS3 at 0); the tick carries into MS1 and the mirror writes
    // $00000100; the CPU's read of MS1 still gives its own latch's 0. Must fail with the mirror taking MS0's latch.
    Rig r(true);
    r.step_to(r.tick_cycle(3) + 50);
    r.mirror();
    r.bridge->set_ms(0xFF);
    CHECK_EQ(r.bus().read(MS0), 0xFF);
    r.step_to(r.tick_cycle(4) + 20);
    REQUIRE(r.bridge->ms() == 0x100);
    CHECK_EQ(r.mirrored(), 0x100u);
    CHECK_EQ(r.bus().read(NB + BackplaneBridge::MS0 + 1), 0x00);
    CHECK_EQ(r.bus().read(NB + BackplaneBridge::MS0 + 3), 0x00);
}

TEST(a_carry_at_00ffffff_is_written_whole)
{
    // The mirror's four bytes are one moment's, from its own latch at the first byte. Tick 4's request is held back
    // (the master enable off) and let go at each of the cycles around tick 5, which carries MS from $00FFFFFF to
    // $01000000: each take writes one count or the other whole, never a torn $0100FFFF or $00FF00FF, and the last
    // write is the new count (a tick that fell in a take raises the request again). Must fail with the bytes read
    // live.
    struct Writes : CycleObserver
    {
        void on_cycle(const BusCycle &c) override
        {
            if (c.dma && c.write)
                data.push_back(c.data);
        }
        std::vector<uint8_t> data;
    };
    unsigned torn = 0;
    for (int d = -8; d <= 2; ++d)
    {
        Writes w;
        Rig r(true);
        r.step_to(r.tick_cycle(3) + 50);
        r.mirror();
        r.step_to(r.tick_cycle(4) - 50);
        r.bus().poke(DMA + DmaController::CONTROL, 0x70); // the master off
        r.bridge->set_ms(0x00FFFFFE);
        r.bus().set_dma_observer(&w);
        r.step_to(static_cast<uint64_t>(static_cast<int64_t>(r.tick_cycle(5)) + d));
        REQUIRE(w.data.empty());
        r.bus().poke(DMA + DmaController::CONTROL, 0x71);
        // The takes after the release, through tick 5's: tick 5 landed and no request left.
        REQUIRE(r.step_until([&] { return r.bus().now() > r.tick_cycle(5) && !r.bridge->mirror_request(); }, 100,
                             "mirror's takes through tick 5"));
        REQUIRE(w.data.size() % 4 == 0);
        std::printf("  released at tick 5 %+d: %zu take(s)\n", d, w.data.size() / 4);
        for (size_t i = 0; i < w.data.size(); i += 4)
        {
            const uint32_t v = w.data[i] | w.data[i + 1] << 8 | w.data[i + 2] << 16 | uint32_t{w.data[i + 3]} << 24;
            if (v != 0x00FFFFFF && v != 0x01000000 && torn++ < 5)
                std::printf("    a take wrote $%08X\n", v);
        }
        CHECK_EQ(r.mirrored(), 0x01000000u);
    }
    CHECK_EQ(torn, 0u);
}

int main()
{
    return run_all();
}
