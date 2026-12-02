#pragma once

/**
 * @file ds3231.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The DS3231 real-time clock on the CPU card, as its I²C registers.
 * @version 0.2.0
 * @date 2026-12-01
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * hw/design.md ("Real-time clock"): the north bridge owns the chip
 * (backplane_bridge.h), so nothing here is a bus device. These are the
 * chip's registers, $00-$12, as Maxim's datasheet describes them:
 *
 *   $00-$06  seconds, minutes, hours, day (1-7), date, month (bit 7 the
 *            century), year: BCD. Hours bit 6 is 12 h mode, bit 5 then PM
 *   $07-$0A  alarm 1: seconds, minutes, hours, day/date; bit 7 of each the
 *            mask bit A1M1-A1M4, bit 6 of $0A DY/DT (day, not date)
 *   $0B-$0D  alarm 2: minutes, hours, day/date (A2M2-A2M4); it matches at :00
 *   $0E      control: EOSC BBSQW CONV RS2 RS1 INTCN A2IE A1IE
 *   $0F      status: OSF . . . EN32kHz BSY A2F A1F
 *   $10      aging offset (kept; the crystal here is exact)
 *   $11-$12  temperature, always 25.00 °C ($19, $00)
 *
 * Time is master ticks (timebase.h, phase B), whatever the CPU's clock: a
 * second is 6,300,000,000 / 22 of them, which the chip counts exactly in
 * elevenths of a tick (SUBS_PER_TICK), so no second is rounded and none
 * drifts. advance() never passes an event by a whole tick (until_event():
 * a second, or an edge of the square wave, rounded up to the tick that
 * holds it), so the bridge sees each one as it happens.
 *
 * The SQW/INT pin: with INTCN 0 a square wave at RS (1 Hz, 1.024, 4.096 or
 * 8.192 kHz, counted on the 32,768 Hz crystal), falling as each second
 * starts; with INTCN 1, INT, low while A1F && A1IE or A2F && A2IE.
 * take_edge() says it fell since the last call.
 *
 * As the chip: the time is kept in binary and shown in BCD, so a value
 * written out of range (a 13th month) rolls over at the next count. A year
 * divisible by 4 is a leap year, so 2100 has a 29 February: the datasheet's
 * "valid up to 2100". Writing the seconds restarts the second. Alarm flags
 * are set on a match whatever A1IE/A2IE say; OSF, A1F and A2F clear by
 * writing 0 and ignore a 1. CONV runs a conversion (BSY for CONVERSION_MS,
 * then CONV clears), and the chip runs one itself every 64 seconds.
 *
 * The host's clock: seconds() and ms() are the count as a number to set
 * against it, step() moves the count by whole seconds with the second's
 * phase kept (the emulator catching up with the host's clock, not a write:
 * no alarm matches on the way), and sets() counts the time's writes, the
 * host's set_time() and the CPU's alike (Session::sync_rtc()).
 *
 * Power: the chip outlives the machine on its CR2032 (the session keeps it
 * across a power cycle). power_off() is the switch to the battery: with
 * EOSC set the oscillator stops there, so OSF is set. A new chip in the
 * emulator has the time it is given and OSF clear (`lost` sets it): the
 * emulator's battery never runs flat.
 */

#include <array>
#include <cstdint>

#include "timebase.h"

namespace ooe::emu
{
    /// A wall-clock time: years 2000-2199, day 1-7 (1 = Sunday, the convention here).
    struct RtcTime
    {
        unsigned year{2000}, month{1}, date{1}, hour{0}, minute{0}, second{0}, day{7};
        bool operator==(const RtcTime &o) const
        {
            return year == o.year && month == o.month && date == o.date && hour == o.hour && minute == o.minute &&
                   second == o.second && day == o.day;
        }
    };

    class Ds3231
    {
    public:
        static constexpr uint8_t REGISTERS = 0x13;
        enum Reg : uint8_t
        {
            SECONDS = 0x00,
            MINUTES = 0x01,
            HOURS = 0x02,
            DAY = 0x03,
            DATE = 0x04,
            MONTH = 0x05,
            YEAR = 0x06,
            ALARM1 = 0x07, ///< seconds, minutes, hours, day/date
            ALARM2 = 0x0B, ///< minutes, hours, day/date
            CONTROL = 0x0E,
            STATUS = 0x0F,
            AGING = 0x10,
            TEMP_MSB = 0x11,
            TEMP_LSB = 0x12,
        };
        // Control
        static constexpr uint8_t EOSC = 0x80, BBSQW = 0x40, CONV = 0x20, RS2 = 0x10, RS1 = 0x08, INTCN = 0x04,
                                 A2IE = 0x02, A1IE = 0x01;
        // Status
        static constexpr uint8_t OSF = 0x80, EN32KHZ = 0x08, BSY = 0x04, A2F = 0x02, A1F = 0x01;
        // Time and alarm bits
        static constexpr uint8_t HOUR_12 = 0x40, HOUR_PM = 0x20, CENTURY = 0x80, ALARM_MASK = 0x80, ALARM_DY = 0x40;
        static constexpr uint8_t CONTROL_POR = INTCN | RS2 | RS1; ///< $1C, as the chip powers up
        static constexpr uint8_t TEMPERATURE = 25;                ///< °C, $11; $12 is 0: .00

        static constexpr uint32_t OSC_HZ = 32'768;
        static constexpr unsigned CONVERSION_MS = 125; ///< the datasheet's typical tCONV

        using Time = RtcTime;
        /// Seconds since 1970-01-01 00:00 on the wall clock (no time zone), as a Time.
        static Time from_seconds(int64_t seconds);

        /// `ms` into the second `t` starts (the host's clock's fraction).
        explicit Ds3231(const Time &t = Time{}, bool lost = false, unsigned ms = 0);

        /// A register over I²C (no side effects: reading is free on the chip). $13 and up read $FF.
        uint8_t read(uint8_t reg) const;
        /// A register written over I²C. $13 and up, BSY and the temperature ignore it.
        void write(uint8_t reg, uint8_t data);

        /// Set the time as a programmer on the bench would, `ms` into its second; OSF stays.
        void set_time(const Time &t, unsigned ms = 0);
        /// The time as the registers count it, in 24 h, 2000-2199.
        Time time() const;
        /// time() as seconds since 1970-01-01 00:00 (from_seconds() backwards), and the ms into it.
        int64_t seconds() const;
        unsigned ms() const { return static_cast<unsigned>(phase_ * 1000 / second_); }
        /// Move the count `seconds` on (or back), as the bridge would see it at its next read. The
        /// second's phase, 12 h mode and the day of the week's numbering are kept; no alarm matches.
        void step(int64_t seconds);
        /// Writes of the time, $00-$06 or set_time(): a change says someone set the clock.
        uint32_t sets() const { return sets_; }

        /// Elevenths of a master tick: a second is a whole number of them (MASTER_HZ = 6,300,000,000 / 22).
        static constexpr uint64_t SUBS_PER_TICK = 11;
        static constexpr uint64_t SECOND_SUBS =
            timebase::MASTER_HZ.num * SUBS_PER_TICK / timebase::MASTER_HZ.den; ///< 3,150,000,000
        static_assert(timebase::MASTER_HZ.num * SUBS_PER_TICK % timebase::MASTER_HZ.den == 0);
        /// Test only: the chip's crystal `ppm` parts per million fast (+) or slow (-) against the master, so a
        /// second is that much shorter or longer (a real crystal's error against the bridge's).
        void set_skew_ppm(double ppm);
        /// Master ticks to the next second or square-wave edge, rounded up (at least 1).
        uint64_t until_event() const;
        /// `ticks` (at most until_event()) of emulated time.
        void advance(uint64_t ticks);
        /// Master ticks since the chip was made.
        uint64_t now() const { return now_; }
        /// The SQW/INT pin fell since the last call.
        bool take_edge();
        /// SQW/INT is low.
        bool pin_low() const;

        /// VCC gone, the battery holding the chip: with EOSC set the oscillator stops (OSF).
        void power_off();

    private:
        void count_second();
        void check_alarms();
        bool converting() const { return now_ < conv_until_; }
        bool int_active() const;
        /// Square-wave period in crystal ticks (RS), and the sub of its next falling edge after `phase`.
        unsigned square_period() const;
        uint64_t next_square_edge(uint64_t phase) const;
        void start_conversion();

        // The time, binary
        unsigned sec_{0}, min_{0}, hour_{0}, day_{7}, date_{1}, month_{1}, year_{0};
        bool century_{false}, mode12_{false};
        std::array<uint8_t, 7> alarm_{}; ///< $07-$0D as written
        uint8_t control_{CONTROL_POR};
        uint8_t status_{EN32KHZ}; ///< OSF, EN32kHz, A2F, A1F; BSY comes from the conversion
        uint8_t aging_{0};
        bool conv_forced_{false};

        uint64_t second_{SECOND_SUBS}; ///< subs (1/11 tick) in the chip's second: SECOND_SUBS with the skew
        double skew_ppm_{0};
        void rate(uint64_t second);
        uint64_t phase_{0};       ///< subs into the current second
        uint64_t now_{0};         ///< master ticks since the chip was made
        uint64_t conv_until_{0};  ///< BSY until this tick
        unsigned seconds_{0};     ///< seconds counted, for the 64-second conversion
        bool edge_{false};
        uint32_t sets_{0};
    };
} // namespace ooe::emu
