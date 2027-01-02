#pragma once

/**
 * @file sound_engine.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The sound card's inside: its chips and its firmware on the card's clocks, whatever front end the bus sees.
 * @version 0.1.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 *
 * Revision 3's card split along the line the OO-2's device protocol draws (oo-2's hw/design.md, "Sound card
 * revision 3: in the emulator"): the front end the bus sees is the OO-1's register block (sound_card3.h) or the
 * protocol's base (dp_sound.h); behind either is this, unchanged: the 6510, both SIDs and the ES5503 (sound_card.h's
 * SoundCard used as a part, and es5503.h), the firmware (sound_fw.h) driving them through its port
 * (SoundFwPort, implemented here), the codec's 48 kHz clock, and the card's sound resampled for the host.
 *
 * Time: the card keeps the master tick (advance_to()). The codec's 48 kHz is a clock domain of its own
 * (timebase.h): sample k ends at the tick k / 48,000 s after power-on (rounded up to a tick), whatever the CPU's
 * clock, so how the card is caught up changes nothing. The firmware acts at a sample's end, so a catch-up within a
 * sample only runs the chips on. The SIDs' card inside keeps its own crystal (sound_card.h), and the ES5503 its
 * own, 7,159,090 Hz, counted against the codec's samples exactly.
 *
 * The card's chips are driven through their own registers by the port, never by the bus; a tune's 6510 runs the
 * stub and the decode (a second SID at $D420 or $D500) sid_plan.h plans, and a one-SID tune plays on SID A alone
 * (no BOTH).
 */

#include <array>
#include <cstdint>
#include <vector>

#include "bus_cycle.h"
#include "es5503.h"
#include "timebase.h"
#include "sound_card.h"
#include "sound_fw.h"

namespace ooe::emu
{
    class SoundEngine : private SoundFwPort
    {
    public:
        /// Revision 3's: the firmware's own store, `memsize_units` x 64 KB (32, 64 or 128).
        explicit SoundEngine(unsigned memsize_units);
        /// The device protocol's: the firmware's store is card memory (`store`, `size` bytes, the base's), its
        /// records the protocol's through `host` (sound_fw.h's SoundFwHost).
        SoundEngine(uint8_t *store, size_t size, SoundFwHost &host);
        ~SoundEngine() override;
        SoundEngine(const SoundEngine &) = delete;
        SoundEngine &operator=(const SoundEngine &) = delete;

        /// The codec's sample clock: 48 kHz, a crystal of its own.
        static constexpr timebase::ClockDomain CODEC = *timebase::ClockDomain::rational({SoundFw::RATE, 1});
        /// The master tick the card has been brought to.
        timebase::Tick now() const { return now_; }
        /// The chips and the firmware to tick `t`. @return whether the firmware ran (a sample ended by `t`)
        bool advance_to(timebase::Tick t)
        {
            if (t <= now_)
                return false;
            now_ = t;
            if (t < next_sample_)
            {
                run_chips(t); // inside a sample: the firmware acts at its end; the chips run on
                return false;
            }
            advance_samples(t);
            return true;
        }
        /// now()'s place in its sample, in millionths (a command byte's).
        uint32_t sample_fraction() const;

        /// The card's chips (the debugger's and the tests' view: nothing on the bus reaches them).
        SoundCard &chips() { return chips_; }
        const SoundCard &chips() const { return chips_; }
        Es5503 &doc() { return doc_; }
        const Es5503 &doc() const { return doc_; }
        SoundFw &firmware() { return fw_; }
        const SoundFw &firmware() const { return fw_; }
        /// Another observer of the 6510's bus cycles, after the card's own; null for none.
        void set_cpu_observer(CycleObserver *observer) { watch_.next = observer; }
        /// The rate the SIDs' sound is made at (their samples, each chip's alone, as the ADC takes them); 0 none.
        /// A tune's start begins its samples afresh, so they fall alike relative to the 6510's reset.
        void set_adc_rate(uint32_t rate);
        uint32_t adc_rate() const { return adc_rate_; }
        /// The card's sound for the host, resampled to `rate` (0: none made for the host; the card plays on).
        void set_audio_rate(uint32_t rate);
        uint32_t audio_rate() const { return audio_rate_; }
        /// The card's sound at the audio rate, left then right, -1 to 1: up to `max_frames`. @return frames
        size_t take_audio(float *out, size_t max_frames);
        /// Tests: a copy of the ADC's samples as the firmware takes them (SID A, SID B), kept until taken.
        void set_adc_copy(bool on)
        {
            adc_copy_on_ = on;
            adc_copy_.clear();
        }
        std::vector<float> take_adc_copy()
        {
            std::vector<float> out;
            out.swap(adc_copy_);
            return out;
        }
        /// Tunes started since power-on (tests: the moment a TUNE_PLAY ran).
        uint64_t tune_starts() const { return starts_; }

    private:
        // SoundFwPort
        void silence() override;
        void tune_start(const SidPlan &plan, bool ntsc, bool sid_b_d500) override;
        void tune_stop() override;
        void tune_hold(bool held) override;
        bool tune_jammed(uint16_t &pc) override;
        uint64_t play_calls() override { return watch_.calls; }
        uint32_t play_cycles() override { return watch_.last_play; }
        void sid_regs(unsigned chip, uint8_t out[25]) override;
        void sid_write(unsigned chip, unsigned reg, uint8_t data) override;
        uint32_t adc_hz() override { return adc_rate_; }
        void adc_take(std::vector<float> &out) override;
        void doc_write(uint8_t reg, uint8_t data) override { doc_.write(reg, data); }
        uint8_t doc_read(uint8_t reg) override { return doc_.read(reg); }
        void doc_ram(uint32_t addr, const uint8_t *bytes, size_t n) override;
        void doc_frame(int16_t out[4]) override;
        uint32_t doc_accumulator(unsigned osc) override { return doc_.accumulator(osc); }

        /// The 6510's bus: play calls (the stub's $DE00 writes) and their cost from the frame's interrupt.
        struct PlayWatch : CycleObserver
        {
            const SoundCard *card{nullptr};
            CycleObserver *next{nullptr};
            uint64_t calls{0}, irq_at{0};
            uint32_t last_play{0};
            void on_cycle(const BusCycle &c) override
            {
                if (!c.write && c.vector_pull && c.addr == 0xFFFE)
                    irq_at = c.cycle;
                else if (c.write && c.addr == 0xDE00 && card->io_visible())
                {
                    ++calls;
                    last_play = static_cast<uint32_t>(c.cycle - irq_at);
                }
                if (next)
                    next->on_cycle(c);
            }
        };
        void init();
        void run_chips(timebase::Tick t); ///< the chips up to tick t, and the mailbox the stub writes taken
        void advance_samples(timebase::Tick t);
        /// The tune's chips silenced (their 25 registers 0, as stop_sid() does both): SID A, and SID B for a
        /// two-SID tune.
        void stop_tune_chips();

        SoundCard chips_;
        PlayWatch watch_;
        uint32_t adc_rate_{SoundFw::RATE};
        bool adc_copy_on_{false};
        std::vector<float> adc_copy_;
        Es5503 doc_;
        uint64_t doc_acc_{0}; ///< the ES5503's clocks owed, x 48,000
        int64_t doc_sum_[4]{0, 0, 0, 0};
        unsigned doc_steps_{0};
        int16_t doc_last_[4]{0, 0, 0, 0};
        uint32_t audio_rate_{0};
        std::vector<int16_t> out48_; ///< the firmware's output waiting for the host
        size_t out_at_{0};           ///< the frame next
        uint64_t out_phase_{0};      ///< in 1/audio-rate frames, x 48,000
        uint8_t chips_ctrl_{0};      ///< the chips' CTRL while a tune runs (RESET not kept)
        bool tune_two_{false};       ///< the tune's chips: both (true), or SID A alone
        std::array<uint8_t, 2> held_vol_{}; ///< each SID's $18 as a pause found it
        uint64_t starts_{0};
        SoundFw fw_;
        timebase::Tick now_{0};         ///< the master tick the card has been brought to
        uint64_t samples_{0};           ///< the codec's samples whole by now_, since power-on
        timebase::Tick next_sample_{0}; ///< the tick the next sample ends at: until then the firmware waits
    };
} // namespace ooe::emu
