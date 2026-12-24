/**
 * @file sound_engine.cpp
 * @brief The sound card's chips and firmware on the card's clocks (sound_engine.h): revision 3's, moved out of its
 * front end (sound_card3.cpp) so the OO-1's register block and the OO-2's device protocol share them.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "sound_engine.h"

#include "sid_file.h"

#include <algorithm>

namespace ooe::emu
{
    SoundEngine::SoundEngine(unsigned memsize_units) : fw_(*this, memsize_units) { init(); }

    SoundEngine::SoundEngine(uint8_t *store, size_t size, SoundFwHost &host) : fw_(*this, store, size, host) { init(); }

    SoundEngine::~SoundEngine() = default;

    void SoundEngine::init()
    {
        watch_.card = &chips_;
        chips_.set_cpu_observer(&watch_);
        chips_.set_audio_rate(adc_rate_);
        chips_.set_chip_tap(true);
    }

    void SoundEngine::set_adc_rate(uint32_t rate)
    {
        std::vector<float> before;
        adc_take(before); // what the old rate made: the firmware's, as it was
        adc_rate_ = rate;
        chips_.set_audio_rate(rate);
        chips_.set_chip_tap(rate != 0);
    }

    void SoundEngine::adc_take(std::vector<float> &out)
    {
        const std::vector<float> s = chips_.take_chip_tap();
        out.insert(out.end(), s.begin(), s.end());
        if (adc_copy_on_)
            adc_copy_.insert(adc_copy_.end(), s.begin(), s.end());
        while (chips_.audio_frames()) // the chips' own mix, unused: the firmware mixes
        {
            std::vector<float> f(2 * 1024);
            chips_.take_audio(f.data(), 1024);
        }
    }

    void SoundEngine::doc_ram(uint32_t addr, const uint8_t *bytes, size_t n)
    {
        for (size_t i = 0; i < n && addr + i < Es5503::RAM_BYTES; ++i)
            doc_.ram()[addr + i] = bytes[i];
    }

    void SoundEngine::doc_frame(int16_t out[4])
    {
        // The chip steps at its own rate (CLOCK_HZ / its clocks a sample); a frame is the average of the steps in
        // it (each voice (byte - 128) / 128 x volume / 255 x 1/8 of full scale), or the last when none fell in it.
        doc_acc_ += Es5503::CLOCK_HZ;
        const uint64_t per = uint64_t{doc_.clocks_per_sample()} * SoundFw::RATE;
        while (doc_acc_ >= per)
        {
            doc_acc_ -= per;
            doc_.step();
            const auto &c = doc_.out(); // channels 2 and 3 music's, the rest the effects' by evenness
            for (unsigned n = 0; n < c.size(); ++n)
                doc_sum_[(n == 2 || n == 3 ? 2 : 0) + (n & 1)] += c[n];
            ++doc_steps_;
        }
        if (doc_steps_)
        {
            const int64_t den = int64_t{doc_steps_} * (128 * 255 * 8);
            for (unsigned ch = 0; ch < 4; ++ch)
            {
                const int64_t num = doc_sum_[ch] * 32'768;
                const int64_t q = num >= 0 ? (num + den / 2) / den : -((-num + den / 2) / den);
                doc_last_[ch] = static_cast<int16_t>(std::clamp<int64_t>(q, -32'768, 32'767));
            }
            doc_sum_[0] = doc_sum_[1] = doc_sum_[2] = doc_sum_[3] = 0;
            doc_steps_ = 0;
        }
        for (unsigned ch = 0; ch < 4; ++ch)
            out[ch] = doc_last_[ch];
    }

    void SoundEngine::set_audio_rate(uint32_t rate)
    {
        audio_rate_ = rate;
        std::vector<int16_t> before; // what the firmware made for the host before now: dropped with the rest
        fw_.take_output(before);
        out48_.clear();
        out_at_ = 0;
        out_phase_ = 0;
    }

    size_t SoundEngine::take_audio(float *out, size_t max_frames)
    {
        fw_.take_output(out48_);
        if (!audio_rate_)
        {
            out48_.clear();
            out_at_ = 0;
            return 0;
        }
        // Linear, from 48 kHz to the audio rate: frame k at k x 48,000 / rate of the card's.
        size_t n = 0;
        while (n < max_frames)
        {
            const size_t i = out_at_ + static_cast<size_t>(out_phase_ / audio_rate_);
            if (2 * (i + 1) + 1 >= out48_.size())
                break;
            const float frac = static_cast<float>(out_phase_ % audio_rate_) / static_cast<float>(audio_rate_);
            for (unsigned ch = 0; ch < 2; ++ch)
            {
                const float a = out48_[2 * i + ch], b = out48_[2 * (i + 1) + ch];
                out[2 * n + ch] = (a + (b - a) * frac) / 32768.0f;
            }
            ++n;
            out_phase_ += SoundFw::RATE;
        }
        const size_t whole = static_cast<size_t>(out_phase_ / audio_rate_);
        out_at_ += whole;
        out_phase_ -= whole * audio_rate_;
        if (out_at_ > 4096) // the frames read past: dropped (the next may be a frame on, not come yet)
        {
            const size_t gone = std::min(out_at_, out48_.size() / 2);
            out48_.erase(out48_.begin(), out48_.begin() + static_cast<std::ptrdiff_t>(2 * gone));
            out_at_ -= gone;
        }
        return n;
    }

    void SoundEngine::run_chips(timebase::Tick t)
    {
        if (t <= chips_.time())
            return;
        chips_.advance_to(t);
        if (chips_.peek(SoundCard::STATUS) & SoundCard::STATUS_TO_HOST)
            chips_.read(SoundCard::MBIN); // the stub's frame number: the play call is counted on the 6510's bus
    }

    void SoundEngine::advance_samples(timebase::Tick t)
    {
        // The chips to each sample's end, then the firmware's step for it: a sample's mix takes the ADC's samples the
        // chips have made by then, and no more, whatever t is. (Run to the next action only, the samples before it
        // were mixed with the chips already past them, as far as t let them go: the output hung on the host's step.)
        const uint64_t whole = CODEC.cycles_at(t); // the samples ended by t
        while (samples_ < whole)
        {
            run_chips(CODEC.time_of(samples_ + 1));
            fw_.advance(1);
            ++samples_;
        }
        next_sample_ = CODEC.time_of(samples_ + 1);
        run_chips(t);
    }

    uint32_t SoundEngine::sample_fraction() const
    {
        // now_ into its sample, in millionths: (now_ - the sample's exact start) / a sample's ticks.
        const timebase::Rational per = CODEC.ticks_per_cycle(); // ticks a sample, num / den
        using timebase::Wide;
        const Wide into = Wide(now_) * per.den - Wide(samples_) * per.num; // in 1/den ticks
        return static_cast<uint32_t>(into * 1'000'000 / per.num);
    }

    // --- the port: the card's chips ------------------------------------------------------------------------

    void SoundEngine::silence()
    {
        stop_sid(chips_);
        for (unsigned o = 0; o < 32; ++o) // every oscillator halted, its mode kept
            doc_.write(static_cast<uint8_t>(0xA0 + o), static_cast<uint8_t>(doc_.peek(static_cast<uint8_t>(0xA0 + o)) | 1));
    }

    void SoundEngine::tune_start(const SidPlan &plan, bool ntsc, bool sid_b_d500)
    {
        fw_.pull_adc(); // the ADC's samples so far into the firmware's queue, so none made before the start is taken as after it
        // A tune starts on chips just reset (/RES): the 6510 stopped, CIA 1, its port and both SIDs as at
        // power-on (the SIDs' envelope counters run on otherwise), whatever played before it. Its RAM stays.
        tune_two_ = !(plan.ctrl & SidPlan::CTRL_BOTH); // the plan's BOTH: a one-SID tune
        chips_.reset_for_tune(!tune_two_);
        stop_tune_chips();
        chips_.set_model(to_sid(plan.model));
        for (const auto &block : plan.blocks)
        {
            chips_.write(SoundCard::RAMADDR, static_cast<uint8_t>(block.addr));
            chips_.write(SoundCard::RAMADDR + 1, static_cast<uint8_t>(block.addr >> 8));
            for (const uint8_t byte : block.bytes)
                chips_.write(SoundCard::RAMDATA, byte);
        }
        if (adc_rate_)
            chips_.set_audio_rate(adc_rate_); // the samples afresh from the reset
        // A one-SID tune (the plan's BOTH, which revision 3 doesn't set): its reads of $D420-$D43F answer SID A, its
        // mirror, as a C64's do; its writes keep today's decode.
        chips_.set_reads_from_a((plan.ctrl & SidPlan::CTRL_BOTH) != 0);
        chips_ctrl_ = static_cast<uint8_t>(SoundCard::CTRL_RUN | (ntsc ? SoundCard::CTRL_NTSC : 0) |
                                           (sid_b_d500 ? SoundCard::CTRL_SID_B_D500 : 0)); // never BOTH
        watch_.calls = 0;
        watch_.last_play = 0;
        chips_.write(SoundCard::CTRL, static_cast<uint8_t>(chips_ctrl_ | SoundCard::CTRL_RESET));
        ++starts_;
    }

    void SoundEngine::stop_tune_chips()
    {
        chips_.write(SoundCard::CTRL, 0); // the 6510 stopped: the SIDs are the card's
        for (unsigned reg = 0; reg < 0x19; ++reg)
        {
            chips_.chip_write(0, reg, 0);
            if (tune_two_)
                chips_.chip_write(1, reg, 0);
        }
    }

    void SoundEngine::tune_stop() { stop_tune_chips(); }

    void SoundEngine::tune_hold(bool held)
    {
        if (held)
        {
            chips_.write(SoundCard::CTRL, static_cast<uint8_t>(chips_ctrl_ & ~SoundCard::CTRL_RUN));
            for (unsigned n = 0; n < (tune_two_ ? 2u : 1u); ++n) // the tune's chips alone
            {
                held_vol_[n] = chips_.sid(n)[SoundCard::SID_MODE_VOL];
                chips_.write(static_cast<uint32_t>((n ? SoundCard::SID_B : SoundCard::SID_A) + SoundCard::SID_MODE_VOL),
                             static_cast<uint8_t>(held_vol_[n] & 0xF0));
            }
            return;
        }
        for (unsigned n = 0; n < (tune_two_ ? 2u : 1u); ++n)
            chips_.write(static_cast<uint32_t>((n ? SoundCard::SID_B : SoundCard::SID_A) + SoundCard::SID_MODE_VOL), held_vol_[n]);
        chips_.write(SoundCard::CTRL, chips_ctrl_);
    }

    bool SoundEngine::tune_jammed(uint16_t &pc)
    {
        if (chips_.cpu().state() != Cpu6502::State::Stopped)
            return false;
        pc = chips_.cpu().regs().pc;
        return true;
    }

    void SoundEngine::sid_write(unsigned chip, unsigned reg, uint8_t data) { chips_.chip_write(chip, reg, data); }

    void SoundEngine::sid_regs(unsigned chip, uint8_t out[25])
    {
        const auto &r = chips_.sid(chip);
        for (unsigned i = 0; i < 25; ++i)
            out[i] = r[i];
    }
} // namespace ooe::emu
