#pragma once

/**
 * @file dp_sound.h
 * @author Jefferson J. Hunt (jefferson@oneoffendeavors.com)
 * @brief The OO-2's sound card (module $A, ID $A3) on the device protocol's base: revision 3's inside, MOD added.
 * @version 0.2.0
 * @date 2026-12-03
 *
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * oo-2's hw/design.md, "Sound" and "Sound card revision 3: in the emulator": revision 3 moved onto the protocol's
 * base (dp_card.h). The base is the front end, its 4 KB block, its rings, its 8 MB of card memory and its handles,
 * and its transfers by DMA channel 2; behind it is revision 3's inside unchanged (sound_engine.h: the 6510, both
 * SIDs, the ES5503, the firmware and the codec's 48 kHz), its firmware speaking the class's dialect (sound_fw.h's
 * dp_command(), sound_fw_dp.cpp): revision 3's commands at their class numbers ($20-$A0), its typed objects under
 * handles in card memory, and the MOD player (sound_mod.h).
 * The boot sound is no longer the card's flash's: the ROM loads it under a handle (BOOT_LOAD, $63, sound_fw.h's
 * BootSeq: tools/mkbootsound.py's object, from the system flash's pages 9-10) and plays it with BOOTSOUND ($62) and
 * that handle (oo-2's hw/design.md, "The splash's sound", the owner's option A of 2026-12-03).
 *
 * The class's own registers (+$000-$07E) are none: they read $FF; +$07F is the ID. DP_FEATURES: byte 0 FWUPDATE,
 * WIDE and SELFTEST (READ and APERTURE clear: data goes in, never out, and there is no aperture); byte 2 revision
 * 3's FEATURES; byte 3 TONE, SIDMODEL, FWUPDATE and MOD (SNES reserved, 0). The top 64 KB of card memory are the
 * card's own (EFFECT_LOAD's table, which has no handle), so MEM_INFO's total is the store less 64 KB.
 *
 * The store (the machine line's `mem=`): 8 MB, DP_MEMSIZE 128, the kits oo2/0.1-0.17's (no `mem=`), or 32 MB,
 * DP_MEMSIZE 512 (`mem=32`; kit oo2/0.18 on, oo-2 issue 51). The firmware (`fw=`; oo-2's hw/design.md, "The card's
 * firmware versions"): 1.0, the kits oo2/0.1-0.17's (no `fw=`), a sample's first 32 KB played; or 1.1, LONG
 * (DP_FEATURES byte 3 bit 5, DP_FWVER 1.1; kit oo2/0.18 on, oo-2 issue 67), a sample of any length played whole,
 * its loop anywhere in it (sound_fw.h's set_long_samples()).
 *
 * Time: the card is caught up at every IRQ check, as revision 3's was (it keeps no events of its own for the
 * scheduler); its sound runs on the codec's clock whatever the host's.
 */

#include <cstdint>
#include <vector>

#include "dp_card.h"
#include "sound_engine.h"

namespace ooe::emu
{
    class DpSound : public DpCard, private SoundFwHost
    {
    public:
        static constexpr uint8_t ID = 0xA3;
        static constexpr uint16_t DEVICE = 0x00A3;
        /// DP_FEATURES byte 2, revision 3's FEATURES as it was.
        static constexpr uint8_t FEATURES = 0xFF;
        /// DP_FEATURES byte 3: TONE, SIDMODEL, FWUPDATE, MOD.
        static constexpr uint8_t FEATURES2 = SoundFw::FEAT2_TONE | SoundFw::FEAT2_SID_MODEL | SoundFw::FEAT2_UPDATE |
                                             SoundFw::FEAT2_MOD;
        /// SELFTEST's class bits: 0 the store, 1 wave RAM, 2 the SIDs, 3 the codec's loop.
        static constexpr uint32_t SELFTEST_BITS = 0x0F;
        /// The firmware (the machine line's `fw=`): 1.0, or 1.1 with long samples (FEAT2_LONG).
        enum Firmware : unsigned
        {
            FW_1_0,
            FW_1_1,
        };

        /// `mem_mb` the store, 8 or 32 MB.
        explicit DpSound(Firmware fw = FW_1_0, unsigned mem_mb = 8);
        ~DpSound() override;

        bool scheduled() const override { return false; } ///< caught up at every IRQ check (above)

        /// The card's inside: its chips, its firmware and their clocks.
        SoundEngine &engine() { return engine_; }
        const SoundEngine &engine() const { return engine_; }
        SoundFw &firmware() { return engine_.firmware(); }
        const SoundFw &firmware() const { return engine_.firmware(); }
        /// The card's sound for the host, resampled to `rate` (0: none made for the host; the card plays on).
        void set_audio_rate(uint32_t rate) { engine_.set_audio_rate(rate); }
        size_t take_audio(float *out, size_t max_frames) { return engine_.take_audio(out, max_frames); }

#ifdef EMU_FAULT_HOOKS
        /// Test-only (the diagnostics' stage 10, "a short stream's rate"): the codec's clock off by `ppm` parts
        /// per million (positive: fast), so a stream plays its frames that much early or late, as a card whose
        /// crystal is wrong would, from the card's last advance on (what it played before stays played). 0: none.
        void set_codec_fault(int32_t ppm);
#endif

    protected:
        uint8_t own_peek(uint32_t offset) const override { return offset == dp::OWN_SIZE - 1 ? ID : 0xFF; }
        Outcome class_command(const Command &c, Reply &r) override;
        int class_args(uint8_t op) const override { return SoundFw::dp_args(op); }
        unsigned class_results(uint8_t op) const override { return SoundFw::dp_results(op); }
        bool class_opens(uint8_t op) const override { return SoundFw::dp_opens(op); }
        void class_names(const Command &c, std::vector<uint16_t> &out) const override;
        void class_reset() override { firmware().dp_reset(); }
        void class_stop() override { firmware().dp_stop(); }
        void class_empty() override { firmware().dp_empty(); }
        uint32_t class_selftest(uint32_t asked) override { return asked & SELFTEST_BITS; }
        void class_transfer_result(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more) override
        {
            firmware().dp_loaded(op, h, status, more);
        }
        void class_free(uint16_t h) override { firmware().dp_freed(h); }
        uint8_t class_write_refused(uint16_t h) const override
        {
            return firmware().dp_kind(h) ? SoundFw::DP_E_KIND : 0;
        }
        uint32_t class_extent(uint16_t h, uint32_t size) const override
        {
            return firmware().dp_kind(h) ? firmware().dp_extent(h) : size;
        }
        void class_advance(Tick t) override;

    private:
        // SoundFwHost
        void dp_post(uint8_t kind, uint8_t tag, uint8_t status, const std::vector<uint8_t> &payload) override
        {
            post_class_event(kind, tag, status, payload);
        }
        uint8_t dp_alloc(uint16_t h, uint32_t len, uint32_t &addr) override;
        void dp_release(uint16_t h) override { release_handle(h); }
        bool dp_exists(uint16_t h) const override { return handle(h) != nullptr; }
        void dp_receive(uint16_t h, const std::vector<std::pair<uint32_t, uint32_t>> &spans) override;
        uint32_t dp_free_bytes() const override { return memory_free(); }

        SoundEngine engine_;
        const Command *running_{nullptr}; ///< the class command running (dp_receive()'s)
#ifdef EMU_FAULT_HOOKS
        int32_t codec_ppm_{0};
        Tick codec_last_{0};                       ///< the last time class_advance() was given
        Tick codec_at_{0}, codec_card_at_{0};      ///< the machine's time and the codec's when the fault last changed
        Tick codec_time(Tick t) const;             ///< the codec's time at the machine's `t`
#endif
    };
} // namespace ooe::emu
