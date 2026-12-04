#pragma once

/**
 * @file sound_mod.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-2 sound card's MOD player: Amiga four-channel MOD files, mixed by the firmware (oo-2's
 * hw/design.md, "MOD playback").
 * @version 0.1.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * Portable C++ with no emulator dependency, as the rest of the firmware (sound_fw.h): it reads a MOD file where it
 * lies in the card's store and writes 48 kHz frames for the digital path.
 *
 * **What it plays:** the four-channel files of the ProTracker family, 31 samples and the tag `M.K.`, `M!K!`,
 * `FLT4` or `4CHN` at byte 1080, and the older 15-sample files with no tag (their loop start in bytes, as the
 * first Soundtracker wrote it; the 31-sample files' in words). Files whose tag names more channels (`6CHN`,
 * `8CHN`, `FLT8`, any `nnCH` or `nCHN`) are refused, as is anything whose header, order or patterns don't fit.
 *
 * **How:** each channel steps through its 8-bit signed sample at the Amiga's rate, the sound clock (3,546,895 Hz
 * PAL, 3,579,545 Hz NTSC) over the period, resampled to 48 kHz held (as Paula held each byte) or, SMOOTH,
 * linearly interpolated. A tick is 2.5 s over the tempo (125 at the start: 20 ms), counted in 48 kHz frames exactly
 * (a tick every 120,000 / tempo frames); a row is the speed's ticks (6 at the start). Channels 1 and 4 are left, 2
 * and 3 right; the blend mixes each side into the other by blend / 510 (255: mono).
 *
 * **The effects,** ProTracker 2's set as its own documentation describes them, written here from that description:
 * 0 arpeggio, 1 and 2 the slides up and down (periods 113 to 856), 3 the slide to a note (glissando by E3), 4
 * vibrato, 5 and 6 those two going on with a volume slide, 7 tremolo, 9 a sample's start at an offset (its last
 * offset again for 900), A the volume slide, B the position jump, C the volume, D the pattern break (its row in
 * decimal), F the speed (1-31) or tempo (32-255), F00 the song's end; and E's: E1 and E2 the fine slides, E3
 * glissando, E4 and E7 the waveforms (sine, ramp, square, and 3 a pseudo-random one of our own, each with bit 2
 * keeping the phase at a new note), E5 the finetune, E6 the pattern loop, E9 the retrigger, EA and EB the fine
 * volume slides, EC the note cut, ED the note delay, EE the pattern delay. Not acted on: 8 (no ProTracker 2
 * meaning), E0 (the Amiga's filter, which the first firmware ignores), E8, and EF (the "invert loop", which
 * rewrites the sample as it plays: the card plays the file as it came).
 *
 * **The periods** are our own arithmetic, not a copied table: note n (0 the C at 856) at finetune f (-8 to 7,
 * eighths of a semitone) is 856 x 2^(-(n + f / 8) / 12), rounded; a period in a pattern is taken as the note
 * whose finetune-0 period is within 2 of it (else played as written).
 *
 * **The end:** the song ends at its last position (or at F00) unless LOOP, which goes on from the restart
 * position; a jump or break back to a row already played (not a pattern loop's) is the song's end too, so a
 * song written to loop forever ends once round without LOOP.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace ooe::emu
{
    /// A MOD file's layout, as MOD_LOAD checked it: offsets into the file.
    struct ModSong
    {
        struct Sample
        {
            uint32_t at{0}, len{0};          ///< its bytes in the file (clipped to the file's end)
            uint32_t loop_at{0}, loop_len{0}; ///< bytes; loop_len 0: no loop
            int8_t finetune{0};               ///< -8 to 7
            uint8_t volume{0};                ///< 0-64
        };
        uint8_t samples{31};         ///< 15 or 31
        uint8_t length{0};           ///< the song's positions, 1-128
        uint8_t restart{0};          ///< the restart position (0 when the file's isn't one of them)
        uint8_t patterns{0};         ///< 1-128
        std::array<uint8_t, 128> order{};
        std::array<uint8_t, 4> tag{}; ///< as the file has it; 0s for a 15-sample file
        std::array<uint8_t, 20> title{};
        uint32_t pattern_at{0};      ///< pattern 0's offset
        std::array<Sample, 31> sample{};
    };

    /// `file` (`n` bytes) as a four-channel MOD the player takes, or nullopt (MOD_LOAD's E_DATA).
    std::optional<ModSong> parse_mod(const uint8_t *file, size_t n);

    class ModPlayer
    {
    public:
        static constexpr uint32_t RATE = 48'000;
        static constexpr uint32_t PAL_HZ = 3'546'895, NTSC_HZ = 3'579'545;
        static constexpr uint32_t TICK_UNITS = 120'000; ///< frames x tempo a tick lasts (2.5 s x 48,000)
        static constexpr uint16_t PERIOD_MIN = 113, PERIOD_MAX = 856;
        static constexpr uint8_t LOOP = 0x01, NTSC = 0x02, SMOOTH = 0x04; ///< MOD_PLAY's flags
        enum State : uint8_t
        {
            STOPPED = 0,
            PLAYING = 1,
            PAUSED = 2,
            ENDED = 3,
        };
        /// What a frame did, for the firmware's events: a new position began; the song ended (state ENDED).
        struct Report
        {
            bool position{false};
            bool ended{false};
        };

        /// Play `song`, whose file is at `file` (it must stay there while it plays), from position `first`.
        /// Reports the first position at the next frame.
        void start(const ModSong &song, const uint8_t *file, uint8_t first, uint8_t flags, uint8_t blend);
        /// Stopped, its state STOPPED (or `ended`: ENDED).
        void stop(bool ended = false);
        void pause() { state_ = PAUSED; }
        void resume() { state_ = PLAYING; }
        /// One 48 kHz frame of the four channels, added to out[0] (left) and out[1] (right): each channel at most
        /// 1, so a side at most 2 before the blend.
        Report frame(float out[2]);

        State state() const { return state_; }
        /// The song ended and frame() hasn't reported it yet (an end inside start(): F00 on its first row).
        bool end_pending() const { return report_end_; }
        uint8_t position() const { return pos_; }
        uint8_t pattern() const { return song_.order[pos_ & 127]; }
        uint8_t row() const { return row_; }
        uint8_t speed() const { return speed_; }
        uint8_t tempo() const { return tempo_; }
        /// Tests: channel `c`'s period now (0 silent), volume (0-64) and sample (0 none).
        uint16_t channel_period(unsigned c) const { return ch_[c & 3].active ? ch_[c & 3].out_period : 0; }
        uint8_t channel_volume(unsigned c) const { return ch_[c & 3].volume; }
        uint8_t channel_sample(unsigned c) const { return ch_[c & 3].sample; }

        /// Note `n` (0-35) at finetune `f` (-8 to 7): its period.
        static uint16_t period_of(int n, int f);

    private:
        struct Channel
        {
            uint8_t sample{0};          ///< 1-31, 0 none
            bool active{false};         ///< a sample sounding
            uint64_t pos{0};            ///< into the sample, 32.32
            uint64_t step{0};           ///< a frame's step, 32.32
            uint16_t period{0};         ///< the note's (slides move it)
            uint16_t out_period{0};     ///< heard this tick (vibrato, arpeggio, glissando)
            uint16_t target{0};         ///< the slide to a note's
            uint8_t porta_speed{0};
            uint8_t volume{0};          ///< 0-64
            int out_volume{0};          ///< heard this tick (tremolo)
            int8_t finetune{0};
            uint8_t effect{0}, param{0};
            uint8_t vib_pos{0}, vib_speed{0}, vib_depth{0}, vib_wave{0};
            uint8_t trem_pos{0}, trem_speed{0}, trem_depth{0}, trem_wave{0};
            bool gliss{false};
            uint8_t offset{0};          ///< 9xx's last
            uint8_t loop_row{0}, loop_count{0};
            uint8_t delay_tick{0};      ///< EDx: the note waits for tick x
            uint16_t delay_period{0};
        };
        uint32_t clock() const { return flags_ & NTSC ? NTSC_HZ : PAL_HZ; }
        void tick();
        void row_start();
        void tick_effects();
        void next_row();
        void trigger(Channel &c, uint32_t offset);
        void set_out(Channel &c, uint16_t period);
        int wave(uint8_t kind, uint8_t pos);
        uint16_t finetuned(uint16_t period, int8_t finetune) const;
        int note_of(uint16_t period, int8_t finetune) const;
        uint8_t cell(unsigned channel, unsigned byte) const;

        ModSong song_{};
        const uint8_t *file_{nullptr};
        State state_{STOPPED};
        uint8_t flags_{0};
        float cross_{0}; ///< the blend: each side's share of the other
        uint8_t pos_{0}, row_{0}, tick_{0}, speed_{6}, tempo_{125};
        uint32_t tick_acc_{0};
        uint8_t delay_left_{0};
        bool delaying_{false};
        bool jump_{false}, brk_{false}, loop_jump_{false};
        uint8_t jump_pos_{0}, brk_row_{0}, loop_to_{0};
        bool report_position_{false}, report_end_{false};
        bool ending_{false};       ///< next_row() found the song's end
        bool row_done_{false};     ///< the row playing has had its ticks: the next begins at the next tick
        bool new_position_{false}; ///< a position begins with the next row
        uint32_t noise_{0x1234567u}; ///< the random waveform's
        std::array<uint64_t, 128> played_{}; ///< rows played, a bit a row, by position
        std::array<Channel, 4> ch_{};
    };
} // namespace ooe::emu
