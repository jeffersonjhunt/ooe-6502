/**
 * @file dp_sound.cpp
 * @brief The OO-2's sound card on the device protocol's base (dp_sound.h).
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 */

#include "dp_sound.h"

namespace ooe::emu
{
    namespace
    {
        DpCard::Identity sound_identity()
        {
            DpCard::Identity i;
            i.id = DpSound::ID;
            i.cls = dp::CLASS_SOUND;
            i.device = DpSound::DEVICE;
            i.hwrev = 1;
            i.memsize = 128; // 8 MB
            i.features[0] = dp::F_FWUPDATE | dp::F_WIDE | dp::F_SELFTEST; // $15: READ and APERTURE clear
            i.features[2] = DpSound::FEATURES;
            i.features[3] = DpSound::FEATURES2;
            i.name = "OO-2 sound";
            i.reserved = SoundFw::DP_EFFECT_TABLE; // EFFECT_LOAD's table: the card's own
            return i;
        }
    } // namespace

    DpSound::DpSound() : DpCard(sound_identity()), engine_(memory(), memory_size(), *this) {}

    DpSound::~DpSound() = default;

    void DpSound::class_advance(Tick t)
    {
#ifdef EMU_FAULT_HOOKS
        if (codec_ppm_) // the codec's crystal off: its samples that much early or late
        {
            const timebase::Wide w = timebase::Wide(t) * static_cast<timebase::Wide>(1'000'000 + codec_ppm_) / 1'000'000;
            engine_.advance_to(static_cast<Tick>(w));
            return;
        }
#endif
        engine_.advance_to(t);
    }

    DpCard::Outcome DpSound::class_command(const Command &c, Reply &r)
    {
        class_advance(now_); // the firmware to the command's moment
        running_ = &c;
        std::vector<uint8_t> results;
        r.status = firmware().dp_command(c.op, c.args.data(), c.len, c.tag, results);
        running_ = nullptr;
        if (r.status == 0)
            r.data = std::move(results);
        return Outcome::Done;
    }

    void DpSound::class_names(const Command &c, std::vector<uint16_t> &out) const
    {
        firmware().dp_names(c.op, c.args.data(), out);
    }

    uint8_t DpSound::dp_alloc(uint16_t h, uint32_t len, uint32_t &addr)
    {
        Handle *n = nullptr;
        const uint8_t st = allocate(h, len, 0, n);
        if (!st)
            addr = n->addr;
        return st;
    }

    void DpSound::dp_receive(uint16_t h, const std::vector<std::pair<uint32_t, uint32_t>> &spans)
    {
        std::vector<Span> s;
        for (const auto &[at, len] : spans)
            s.push_back(Span{at, len});
        if (running_)
            open_transfer(*running_, dp::X_IN, std::move(s), h);
    }
} // namespace ooe::emu
