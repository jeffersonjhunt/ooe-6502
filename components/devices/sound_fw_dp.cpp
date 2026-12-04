/**
 * @file sound_fw_dp.cpp
 * @brief The sound card's firmware on the OO-2's device protocol (sound_fw.h's dialect; oo-2's hw/design.md,
 * "Sound"): revision 3's commands at their class numbers, its objects under handles in card memory, MOD playback.
 * @copyright Copyright (c) 2026 Jefferson J. Hunt (MIT)
 *
 * The parser, the allocator and the transfers are the protocol's base's (dp_card.h); what is here is the class's
 * part: each command's arguments with handles where revision 3 had slots, turned into the firmware's own work (the
 * players, the voice manager, the sequencer and the streams, unchanged), and its replies and events turned into the
 * protocol's records. A handle names a slot in the firmware's tables (sized for the OO-2: DP_TUNES and the rest),
 * whose objects lie in card memory where the base allocated them.
 */

#include "sound_fw.h"

#include <algorithm>

namespace ooe::emu
{
    namespace
    {
        void put16(std::vector<uint8_t> &v, uint32_t x)
        {
            v.push_back(static_cast<uint8_t>(x));
            v.push_back(static_cast<uint8_t>(x >> 8));
        }
        void put32(std::vector<uint8_t> &v, uint32_t x)
        {
            put16(v, x);
            put16(v, x >> 16);
        }
        uint16_t get16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
        uint32_t get24(const uint8_t *p) { return get16(p) | static_cast<uint32_t>(p[2]) << 16; }
        uint32_t get32(const uint8_t *p) { return get24(p) | static_cast<uint32_t>(p[3]) << 24; }
        constexpr uint8_t E_HANDLE = SoundFw::DP_E_HANDLE, E_KIND = SoundFw::DP_E_KIND;
        constexpr size_t SAMPLE_DEF = 11, SID_STEP = 13;
        constexpr unsigned QUEUE_MOST = 32; ///< music blocks queued behind the one playing
    } // namespace

    SoundFw::SoundFw(SoundFwPort &port, uint8_t *store, size_t size, SoundFwHost &host)
        : port_(port), memsize_units_(static_cast<unsigned>(size / 0x10000u))
    {
        store_ = store;
        store_size_ = size;
        host_ = &host;
        size_tables(DP_TUNES + 1, DP_SAMPLES, DP_MUSIC);
        tune_h_.assign(DP_TUNES + 1, 0);
        sample_h_.assign(DP_SAMPLES, 0);
        music_h_.assign(DP_MUSIC, 0);
        music_tag_.assign(DP_MUSIC, 0);
        power_on();
    }

    // --- the command set ---------------------------------------------------------------------------------

    int SoundFw::dp_args(uint8_t op)
    {
        switch (op)
        {
        case DP_TUNE_STOP: case DP_TUNE_PAUSE: case DP_TUNE_RESUME: case DP_TUNE_STATUS: case DP_MUSIC_STOP:
        case DP_MUSIC_PAUSE: case DP_MUSIC_RESUME: case DP_MUSIC_STATUS: case DP_BELL: case DP_VIS:
        case DP_SIDREGS: case DP_LEVELS: case DP_MOD_STOP: case DP_MOD_PAUSE: case DP_MOD_RESUME: case DP_MOD_STATUS:
        case DP_INFO:
            return 0;
        case DP_VOICE_STOP: case DP_BANK_FREE: case DP_MUSIC_THRESH: case DP_EQ_ON:
            return 1;
        case DP_TUNE_INFO: case DP_STREAM_END: case DP_STREAM_PAUSE: case DP_STREAM_RESUME: case DP_STREAM_FLUSH:
        case DP_STREAM_STATUS: case DP_STREAM_CLOSE: case DP_VOLUME: case DP_MIX: case DP_EQ: case DP_MOD_INFO:
            return 2;
        case DP_MUSIC_PLAY:
            return 3;
        case DP_BOOTSOUND:
            return 2;
        case DP_STREAM_NEXT:
            return 4;
        case DP_EFFECT_LOAD: case DP_BEEP:
            return 5;
        case DP_TUNE_LOAD: case DP_MUSIC_LOAD: case DP_STREAM_DATA: case DP_MOD_LOAD: case DP_BOOT_LOAD:
            return 6;
        case DP_PLAY:
            return 7;
        case DP_TUNE_PLAY:
            return 10;
        case DP_EQ_ALL: case DP_MOD_PLAY:
            return 11;
        case DP_STREAM_OPEN:
            return 15;
        case DP_SAMPLE_LOAD:
            return 18;
        case DP_EFFECT_DEF:
            return static_cast<int>(4 + SID_STEP * 16); // the longest: a SID effect of 16 steps
        default:
            return -1;
        }
    }

    unsigned SoundFw::dp_results(uint8_t op)
    {
        switch (op)
        {
        case DP_TUNE_STATUS: return 18;
        case DP_TUNE_INFO: return 104;
        case DP_PLAY: return 1;
        case DP_MUSIC_STATUS: return 24;
        case DP_STREAM_STATUS: return 21;
        case DP_VIS: return 98;
        case DP_SIDREGS: return 50;
        case DP_LEVELS: return 10;
        case DP_MOD_STATUS: return 16;
        case DP_MOD_INFO: return 28;
        case DP_INFO: return 16;
        default: return 0;
        }
    }

    bool SoundFw::dp_opens(uint8_t op)
    {
        return op == DP_TUNE_LOAD || op == DP_SAMPLE_LOAD || op == DP_EFFECT_LOAD || op == DP_MUSIC_LOAD ||
               op == DP_STREAM_DATA || op == DP_MOD_LOAD || op == DP_BOOT_LOAD;
    }

    void SoundFw::dp_names(uint8_t op, const uint8_t *a, std::vector<uint16_t> &out) const
    {
        switch (op)
        {
        case DP_TUNE_LOAD: case DP_TUNE_PLAY: case DP_TUNE_INFO: case DP_SAMPLE_LOAD: case DP_MUSIC_LOAD:
        case DP_MUSIC_PLAY: case DP_STREAM_OPEN: case DP_STREAM_DATA: case DP_STREAM_END: case DP_STREAM_PAUSE:
        case DP_STREAM_RESUME: case DP_STREAM_FLUSH: case DP_STREAM_STATUS: case DP_STREAM_CLOSE: case DP_MOD_LOAD:
        case DP_MOD_PLAY: case DP_MOD_INFO: case DP_BOOT_LOAD:
            out.push_back(get16(a));
            break;
        case DP_BOOTSOUND: // its handle, if it names one (0: E_PARAM)
            if (get16(a))
                out.push_back(get16(a));
            break;
        case DP_STREAM_NEXT:
            out.push_back(get16(a));
            out.push_back(get16(a + 2));
            break;
        case DP_PLAY: // a sample effect's sample, which may still be coming
            if (effects_def_[a[0]].kind == 1 && effect_h_[a[0]])
                out.push_back(effect_h_[a[0]]);
            break;
        default:
            break;
        }
    }

    uint8_t SoundFw::execute_captured(uint8_t cmd, const std::vector<uint8_t> &params, uint8_t tag,
                                      std::vector<uint8_t> &results)
    {
        std::vector<uint8_t> rec{cmd, static_cast<uint8_t>(params.size()), tag};
        rec.insert(rec.end(), params.begin(), params.end());
        capture_ = true;
        dp_status_ = E_UNKNOWN;
        dp_results_.clear();
        execute(rec);
        capture_ = false;
        results = dp_results_;
        return dp_status_;
    }

    uint8_t SoundFw::dp_command(uint8_t op, const uint8_t *a, uint8_t len, uint8_t tag, std::vector<uint8_t> &results)
    {
        results.clear();
        const uint16_t h = get16(a);
        // The object a handle names, of the kind the command plays: E_HANDLE none, E_KIND another's.
        const auto named = [&](uint16_t x, uint8_t kind, const DpObj *&o) -> uint8_t {
            const auto it = dp_objs_.find(x);
            if (it == dp_objs_.end())
                return host_->dp_exists(x) ? E_KIND : E_HANDLE;
            if (it->second.kind != kind)
                return E_KIND;
            o = &it->second;
            return OK;
        };
        const DpObj *o = nullptr;
        switch (op)
        {
        case DP_TUNE_LOAD:
        {
            const uint32_t n = get32(a + 2);
            if (n < 0x76 || n > 0x10000 + 0x7C + 2)
                return E_PARAM;
            return dp_load(op, h, n, K_TUNE, dp_free_slot(K_TUNE));
        }
        case DP_TUNE_PLAY:
            return dp_play_tune(a, tag);
        case DP_TUNE_STOP:
            return execute_captured(TUNE_STOP, {}, tag, results);
        case DP_TUNE_PAUSE:
            return execute_captured(TUNE_PAUSE, {}, tag, results);
        case DP_TUNE_RESUME:
            return execute_captured(TUNE_RESUME, {}, tag, results);
        case DP_TUNE_STATUS:
        {
            std::vector<uint8_t> r;
            const uint8_t st = execute_captured(TUNE_STATUS, {}, tag, r);
            results = {r[0], 0};
            put16(results, r[0] == T_STOPPED ? 0 : tune_h_[tune_.slot]); // the session's tune: 0, no handle
            results.insert(results.end(), r.begin() + 2, r.end());
            return st;
        }
        case DP_TUNE_INFO:
            if (const uint8_t st = named(h, K_TUNE, o))
                return st;
            return execute_captured(TUNE_INFO, {static_cast<uint8_t>(o->slot)}, tag, results);
        case DP_SAMPLE_LOAD:
        {
            const uint32_t n = get32(a + 2);
            const uint8_t flags = a[6];
            const uint32_t rate = get16(a + 8);
            if (n == 0 || (flags & ~3u) || a[7] || rate == 0)
                return E_PARAM;
            const int slot = dp_free_slot(K_SAMPLE);
            const uint8_t st = dp_load(op, h, n, K_SAMPLE, slot);
            if (st == OK)
            {
                Sample &s = sample_info_[static_cast<unsigned>(slot)];
                s = Sample{};
                s.flags = flags;
                s.rate = rate;
                s.loop_start = get32(a + 10);
                s.loop_end = get32(a + 14);
            }
            return st;
        }
        case DP_EFFECT_DEF:
            if (len < 2 || !dp_parse_effect(a[0], a[1], a + 2, len - 2u))
                return E_PARAM;
            return OK;
        case DP_EFFECT_LOAD:
        {
            const uint32_t n = get32(a + 1);
            if (n == 0 || n > DP_EFFECT_TABLE)
                return E_PARAM;
            // The table into the card's own memory, at the top of card memory (it has no handle).
            effects_ = Object{};
            effects_.used = effects_.loading = true;
            effects_.at = store_size_ - DP_EFFECT_TABLE;
            effects_.len = n;
            effect_first_ = a[0];
            host_->dp_receive(0, {{static_cast<uint32_t>(effects_.at), n}});
            return OK;
        }
        case DP_PLAY:
        {
            if (effects_def_[a[0]].kind == 1)
            {
                const uint8_t st = named(effect_h_[a[0]], K_SAMPLE, o);
                if (st)
                    return st;
            }
            const uint8_t st = execute_captured(PLAY, std::vector<uint8_t>(a, a + 7), tag, results);
            if (st == OK)
                voice_tag_[results[0]] = tag;
            return st;
        }
        case DP_VOICE_STOP:
            return execute_captured(VOICE_STOP, {a[0]}, tag, results);
        case DP_BANK_FREE:
        {
            const uint8_t st = execute_captured(BANK_FREE, {a[0]}, tag, results);
            if (st == OK && a[0] != 0) // every sample's handle freed with it
            {
                std::vector<uint16_t> gone;
                for (const auto &[x, ob] : dp_objs_)
                    if (ob.kind == K_SAMPLE)
                        gone.push_back(x);
                for (const uint16_t x : gone)
                    dp_release(x);
            }
            return st;
        }
        case DP_MUSIC_LOAD:
        {
            const uint32_t n = get32(a + 2);
            if (n < 8)
                return E_PARAM;
            return dp_load(op, h, n, K_MUSIC, dp_free_slot(K_MUSIC));
        }
        case DP_MUSIC_PLAY:
            return dp_music_play(a, tag);
        case DP_MUSIC_STOP:
            return execute_captured(MUSIC_STOP, {}, tag, results);
        case DP_MUSIC_PAUSE:
            return execute_captured(MUSIC_PAUSE, {}, tag, results);
        case DP_MUSIC_RESUME:
            return execute_captured(MUSIC_RESUME, {}, tag, results);
        case DP_MUSIC_STATUS:
            return execute_captured(MUSIC_STATUS, {}, tag, results);
        case DP_MUSIC_THRESH:
            thresh_tag_ = tag;
            return execute_captured(MUSIC_THRESH, {a[0]}, tag, results);
        case DP_STREAM_OPEN: case DP_STREAM_DATA: case DP_STREAM_END: case DP_STREAM_NEXT: case DP_STREAM_PAUSE:
        case DP_STREAM_RESUME: case DP_STREAM_FLUSH: case DP_STREAM_STATUS: case DP_STREAM_CLOSE:
            return dp_stream(op, a, tag, results);
        case DP_BEEP: // tone_start() answers the one it replaces with its own tag, then takes this one's: a BEEP
        case DP_BELL: // of no length is over at once, with this tag
            beep_next_tag_ = tag;
            return op == DP_BELL ? execute_captured(BELL, {}, tag, results)
                                 : execute_captured(BEEP, std::vector<uint8_t>(a, a + 5), tag, results);
        case DP_BOOTSOUND:
        {
            // The boot sound from the handle the ROM loaded (BOOT_LOAD): none named E_PARAM, a free handle
            // E_HANDLE, another kind's E_KIND. Its object was checked at its load (E_DATA there, the handle freed).
            if (!h)
                return E_PARAM;
            if (const uint8_t st = named(h, K_BOOT, o))
                return st;
            const auto b = boots_.find(h);
            if (b == boots_.end())
                return E_HANDLE;
            boot_start(b->second, store_ + o->at);
            boot_h_ = h;
            return OK;
        }
        case DP_BOOT_LOAD:
        {
            const uint32_t n = get32(a + 2);
            if (n < BootSeq::HEADER + BootSeq::SEQ_FIXED || n > BootSeq::HEADER + 0xFFFFu + BootSeq::WAVE_MOST)
                return E_PARAM;
            return dp_load(op, h, n, K_BOOT, boots_.size() < DP_BOOTS ? 0 : -1);
        }
        case DP_VOLUME:
            return execute_captured(VOLUME, {a[0], a[1]}, tag, results);
        case DP_MIX:
            if (a[0] >= MIX_SOURCES)
                return E_PARAM;
            mix_[a[0]] = a[1];
            return OK;
        case DP_EQ:
            return execute_captured(EQ, {a[0], a[1]}, tag, results);
        case DP_EQ_ALL:
            return execute_captured(EQ_ALL, std::vector<uint8_t>(a, a + 11), tag, results);
        case DP_EQ_ON:
            return execute_captured(EQ_ON, {a[0]}, tag, results);
        case DP_VIS:
            return execute_captured(VIS, {}, tag, results);
        case DP_SIDREGS:
            return execute_captured(SIDREGS, {}, tag, results);
        case DP_LEVELS:
            return execute_captured(LEVELS, {}, tag, results);
        case DP_MOD_LOAD:
        {
            const uint32_t n = get32(a + 2);
            if (n == 0)
                return E_PARAM;
            return dp_load(op, h, n, K_MOD, mods_.size() < DP_MODS ? 0 : -1);
        }
        case DP_MOD_PLAY:
            return dp_mod_play(a, tag);
        case DP_MOD_STOP:
            stop_mod(false);
            return OK;
        case DP_MOD_PAUSE:
            if (mod_.state() != ModPlayer::PLAYING)
                return E_STATE;
            mod_.pause();
            return OK;
        case DP_MOD_RESUME:
            if (mod_.state() != ModPlayer::PAUSED)
                return E_STATE;
            mod_.resume();
            return OK;
        case DP_MOD_STATUS:
        {
            const bool on = mod_.state() != ModPlayer::STOPPED;
            results = {static_cast<uint8_t>(mod_.state()), 0};
            put16(results, on ? mod_h_ : 0);
            results.push_back(on ? mod_.position() : 0);
            results.push_back(on ? mod_.pattern() : 0);
            results.push_back(on ? mod_.row() : 0);
            results.push_back(on ? mod_.speed() : 0);
            results.push_back(on ? mod_.tempo() : 0);
            results.push_back(0);
            put32(results, on ? mod_frames_ / (RATE / 1000) : 0);
            put16(results, 0);
            return OK;
        }
        case DP_MOD_INFO:
        {
            if (const uint8_t st = named(h, K_MOD, o))
                return st;
            const ModSong &m = mods_.at(h);
            results = {m.samples, m.length, m.patterns, m.restart};
            results.insert(results.end(), m.tag.begin(), m.tag.end());
            results.insert(results.end(), m.title.begin(), m.title.end());
            return OK;
        }
        case DP_INFO:
            results = {EFFECTS - 1, STREAMS, QUEUE_MOST, SID_VOICES, 32, sid_model_, sid_model_, 4};
            results.resize(16, 0);
            return OK;
        default:
            return E_UNKNOWN;
        }
    }

    // --- objects and handles ---------------------------------------------------------------------------------

    int SoundFw::dp_free_slot(uint8_t kind) const
    {
        const std::vector<uint16_t> &t = kind == K_TUNE ? tune_h_ : kind == K_SAMPLE ? sample_h_ : music_h_;
        const std::vector<Object> &objs = kind == K_TUNE ? tunes_ : kind == K_SAMPLE ? samples_ : music_;
        const size_t n = kind == K_TUNE ? DP_TUNES : t.size(); // the tunes' last is the session's
        for (size_t i = 0; i < n; ++i)
            if (!objs[i].used)
                return static_cast<int>(i);
        return -1;
    }

    uint16_t SoundFw::dp_handle_of(uint8_t kind, unsigned slot) const
    {
        switch (kind)
        {
        case K_TUNE: return slot < tune_h_.size() ? tune_h_[slot] : 0;
        case K_SAMPLE: return slot < sample_h_.size() ? sample_h_[slot] : 0;
        case K_MUSIC: return slot < music_h_.size() ? music_h_[slot] : 0;
        case K_STREAM: return slot < STREAMS ? stream_h_[slot] : 0;
        default: return 0;
        }
    }

    uint8_t SoundFw::dp_load(uint8_t op, uint16_t h, uint32_t len, uint8_t kind, int slot)
    {
        (void)op;
        if (slot < 0)
            return E_MEMORY; // the table full (far past what 8 MB of objects of a useful size would need)
        uint32_t at = 0;
        if (const uint8_t st = host_->dp_alloc(h, len, at))
            return st; // in use (E_HANDLE) or no room: nothing changed
        const unsigned s = static_cast<unsigned>(slot);
        DpObj d;
        d.kind = kind;
        d.slot = static_cast<uint16_t>(s);
        d.at = at;
        d.len = len;
        d.loading = true;
        Object ob;
        ob.used = ob.loading = true;
        ob.at = at;
        ob.len = len;
        switch (kind)
        {
        case K_TUNE:
            tunes_[s] = ob;
            files_[s].reset();
            tune_h_[s] = h;
            break;
        case K_SAMPLE:
            samples_[s] = ob;
            sample_h_[s] = h;
            break;
        case K_MUSIC:
            music_[s] = ob;
            blocks_[s].reset();
            music_h_[s] = h;
            break;
        default: // a MOD: checked at its end
            break;
        }
        dp_objs_[h] = d;
        host_->dp_receive(h, {{at, len}});
        return OK;
    }

    void SoundFw::dp_loaded(uint8_t op, uint16_t h, uint8_t &status, std::vector<uint8_t> &more)
    {
        if (op == DP_STREAM_DATA)
        {
            const auto it = dp_objs_.find(h);
            if (it == dp_objs_.end() || it->second.kind != K_STREAM)
                return;
            const unsigned s = it->second.slot;
            if (!(xfer_.open && xfer_.cmd == STREAM_DATA && xfer_.slot == s))
                return; // flushed or closed while it came: dropped
            Stream &st = streams_[s];
            if (status == OK) // the chunk is in the ring: it plays
            {
                st.wr += xfer_.len;
                chunks_[s].used = true;
                chunks_[s].len = xfer_.len;
            }
            chunks_[s].loading = false;
            if (st.end_pending)
                st.ended = true, st.end_pending = false;
            xfer_ = Transfer{};
            return;
        }
        if (op == DP_EFFECT_LOAD)
        {
            effects_.loading = false;
            if (status != OK)
            {
                free_object(effects_);
                return;
            }
            xfer_ = Transfer{};
            xfer_.cmd = EFFECT_LOAD, xfer_.slot = effect_first_, xfer_.len = static_cast<uint32_t>(effects_.len);
            xfer_.obj = &effects_;
            dp_xfer_.clear();
            finish_transfer();
            status = dp_xfer_.size() > 1 ? dp_xfer_[1] : uint8_t{OK};
            more.assign(dp_xfer_.begin() + std::min<std::ptrdiff_t>(2, static_cast<std::ptrdiff_t>(dp_xfer_.size())), dp_xfer_.end());
            return;
        }
        const auto it = dp_objs_.find(h);
        if (it == dp_objs_.end() || !it->second.loading)
            return;
        DpObj &d = it->second;
        d.loading = false;
        if (status != OK) // XABORT or a reset: the handle free, as the load found it
        {
            dp_release(h);
            return;
        }
        if (d.kind == K_BOOT) // the header, the sizes and the CRC-32 checked; else E_DATA, the handle free
        {
            BootSeq b;
            if (!BootSeq::parse(store_ + d.at, d.len, b))
            {
                status = E_DATA;
                dp_release(h);
                return;
            }
            boots_[h] = b;
            return;
        }
        if (d.kind == K_MOD)
        {
            const auto song = parse_mod(store_ + d.at, d.len);
            if (!song)
            {
                status = E_DATA;
                dp_release(h);
                return;
            }
            mods_[h] = *song;
            more = {song->samples, song->length, song->patterns, song->restart};
            return;
        }
        // Revision 3's checks, as its transfer's end ran them, on the object where it lies.
        Object &ob = d.kind == K_TUNE ? tunes_[d.slot] : d.kind == K_SAMPLE ? samples_[d.slot] : music_[d.slot];
        const uint8_t cmd = d.kind == K_TUNE ? TUNE_LOAD : d.kind == K_SAMPLE ? SAMPLE_LOAD : MUSIC_LOAD;
        xfer_ = Transfer{};
        xfer_.cmd = cmd, xfer_.slot = static_cast<uint8_t>(d.slot), xfer_.len = d.len;
        xfer_.obj = &ob;
        dp_xfer_.clear();
        if (d.kind == K_MUSIC) // parse_block() takes a wide slot: run it here, as finish_transfer() would
        {
            ob.loading = false;
            xfer_ = Transfer{};
            const uint8_t st = parse_block(d.slot);
            if (st != OK)
            {
                status = st;
                dp_release(h);
                return;
            }
            put32(more, static_cast<uint32_t>(blocks_[d.slot]->entries.size()));
            return;
        }
        if (d.kind == K_SAMPLE) // as finish_transfer() checks it, the bytes kept as they came
        {
            ob.loading = false;
            xfer_ = Transfer{};
            Sample &s = sample_info_[d.slot];
            if (s.loop_end > ob.len || s.loop_start >= std::max<uint32_t>(s.loop_end, 1))
                s.loop_start = s.loop_end = 0;
            s.ready = true;
            return;
        }
        finish_transfer(); // a tune: its header checked
        status = dp_xfer_.size() > 1 ? dp_xfer_[1] : uint8_t{OK};
        if (status != OK)
        {
            dp_release(h);
            return;
        }
        more.assign(dp_xfer_.begin() + 2, dp_xfer_.end());
    }

    void SoundFw::dp_drop(uint16_t h)
    {
        const auto it = dp_objs_.find(h);
        if (it == dp_objs_.end())
            return;
        const DpObj d = it->second;
        dp_objs_.erase(it); // first: what stopping it frees doesn't come back here
        const unsigned s = d.slot;
        switch (d.kind)
        {
        case K_TUNE:
            if (tune_.state != T_STOPPED && tune_.slot == s)
                stop_tune(T_STOPPED);
            free_object(tunes_[s]);
            files_[s].reset();
            break;
        case K_SAMPLE:
            for (unsigned v = SID_VOICES; v < VOICES; ++v) // its voices stop first
                if (voices_[v].use != V_FREE && voices_[v].sample == static_cast<int>(s))
                    free_voice(v, false);
            for (unsigned lv = 0; lv < 8; ++lv) // and music's notes on it
            {
                MusicVoice &mv = seq_.v[lv];
                if (mv.phys >= static_cast<int>(SID_VOICES) && voices_[static_cast<unsigned>(mv.phys)].sample == static_cast<int>(s))
                    silence_voice(static_cast<unsigned>(mv.phys));
            }
            if (sample_info_[s].page >= 0)
                for (unsigned i = 0; i < (1u << sample_info_[s].size); ++i)
                    wave_pages_[static_cast<size_t>(sample_info_[s].page) + i] = false;
            sample_info_[s] = Sample{};
            free_object(samples_[s]);
            break;
        case K_MUSIC:
        {
            auto &q = seq_.queue;
            q.erase(std::remove_if(q.begin(), q.end(), [&](const auto &e) { return e.first == s; }), q.end());
            if (seq_.slot == static_cast<int>(s) && seq_.state != M_STOPPED)
            {
                seq_.free_when_done = false; // freed here, not by stop_music()
                stop_music();
            }
            free_object(music_[s]);
            blocks_[s].reset();
            break;
        }
        case K_STREAM:
            close_stream(s);
            break;
        case K_MOD:
            if (mod_h_ == h && mod_.state() != ModPlayer::STOPPED)
                stop_mod(false);
            mods_.erase(h);
            break;
        case K_BOOT:
            if (boot_h_ == h)
            {
                boot_halt(); // what plays from it stops first
                boot_h_ = 0;
            }
            boots_.erase(h);
            break;
        default:
            break;
        }
    }

    void SoundFw::dp_release(uint16_t h)
    {
        if (!h || !dp_objs_.count(h))
            return;
        dp_drop(h);
        host_->dp_release(h);
    }

    void SoundFw::dp_freed(uint16_t h) { dp_drop(h); }

    uint8_t SoundFw::dp_kind(uint16_t h) const
    {
        const auto it = dp_objs_.find(h);
        return it == dp_objs_.end() ? uint8_t{K_NONE} : it->second.kind;
    }

    uint32_t SoundFw::dp_extent(uint16_t h) const
    {
        const auto it = dp_objs_.find(h);
        return it == dp_objs_.end() ? 0 : it->second.len;
    }

    void SoundFw::dp_reset()
    {
        reset(); // every sound stopped, the volumes 255, the EQ off
        stop_mod(false);
        std::vector<uint16_t> loading; // a load under way: dropped, its handle free
        for (const auto &[x, d] : dp_objs_)
            if (d.loading)
                loading.push_back(x);
        for (const uint16_t x : loading)
            dp_release(x);
        if (effects_.loading)
            free_object(effects_);
        xfer_ = Transfer{};
    }

    void SoundFw::dp_empty()
    {
        stop_all();
        stop_mod(false);
        free_all();
        dp_objs_.clear();
        mods_.clear();
        boots_.clear();
        boot_h_ = 0;
        std::fill(tune_h_.begin(), tune_h_.end(), uint16_t{0});
        std::fill(sample_h_.begin(), sample_h_.end(), uint16_t{0});
        std::fill(music_h_.begin(), music_h_.end(), uint16_t{0});
        stream_h_.fill(0);
        effect_h_.fill(0);
        mod_h_ = 0;
    }

    // --- the players' commands ------------------------------------------------------------------------------

    uint8_t SoundFw::dp_play_tune(const uint8_t *a, uint8_t tag)
    {
        const uint16_t h = get16(a);
        const auto it = dp_objs_.find(h);
        if (it == dp_objs_.end())
            return host_->dp_exists(h) ? E_KIND : E_HANDLE;
        if (it->second.kind != K_TUNE)
            return E_KIND;
        // Revision 3's arguments: the slot, the song, the flags, the length (4), the fade (2).
        const uint8_t p[9] = {static_cast<uint8_t>(it->second.slot), a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]};
        const uint8_t was = tune_tag_;
        tune_tag_ = tag; // its events', the first of which may come as it starts
        const uint8_t st = play_tune(p);
        if (st != OK)
            tune_tag_ = was;
        return st == E_SLOT ? E_HANDLE : st;
    }

    uint8_t SoundFw::dp_music_play(const uint8_t *a, uint8_t tag)
    {
        const uint16_t h = get16(a);
        const uint8_t flags = a[2];
        const auto it = dp_objs_.find(h);
        if (it == dp_objs_.end())
            return host_->dp_exists(h) ? E_KIND : E_HANDLE;
        if (it->second.kind != K_MUSIC)
            return E_KIND;
        if (flags & ~3u)
            return E_PARAM;
        const unsigned slot = it->second.slot;
        if (!blocks_[slot])
            return E_HANDLE;
        // Each sample instrument's handle a sample's (the block's and its instrument entries').
        const Block &blk = *blocks_[slot];
        const auto bad = [&](const Instrument &in) { return in.b[0] == 1 && inst_sample(in) < 0; };
        for (unsigned v = 0; v < 8; ++v)
            if ((blk.mask & (1u << v)) && bad(blk.inst[v]))
                return E_KIND;
        for (const Entry &e : blk.entries)
            if (e.kind == 3 && bad(e.inst))
                return E_KIND;
        if ((flags & 1) && seq_.state != M_STOPPED)
        {
            if (seq_.queue.size() >= QUEUE_MOST)
                return E_BUSY;
            music_tag_[slot] = tag;
            seq_.queue.push_back({static_cast<uint16_t>(slot), (flags & 2) != 0}); // after what plays
            return OK;
        }
        stop_music();
        music_tag_[slot] = tag;
        const uint8_t st = start_block(static_cast<uint16_t>(slot), (flags & 2) != 0);
        return st == E_SLOT ? E_HANDLE : st;
    }

    uint8_t SoundFw::dp_stream(uint8_t op, const uint8_t *a, uint8_t tag, std::vector<uint8_t> &results)
    {
        const uint16_t h = get16(a);
        if (op == DP_STREAM_OPEN)
        {
            const uint8_t codec = a[2], fmt = a[5];
            const uint32_t rate = get16(a + 3), ring = get32(a + 6), chunk = get24(a + 10), prebuf = get16(a + 13);
            const uint32_t ch = chunk ? chunk : CHUNK_DEFAULT;
            if (codec > 1 || (fmt & ~3u) || (codec == 0 && (rate < 8000 || rate > 48000)) || ring / 2 < ch)
                return E_PARAM;
            unsigned s = 0;
            while (s < STREAMS && streams_[s].open)
                ++s;
            if (s == STREAMS)
                return E_BUSY; // two open at once
            uint32_t at = 0;
            const uint32_t len = ring - ring % 4; // whole frames
            if (const uint8_t st = host_->dp_alloc(h, len, at))
                return st;
            close_stream(s);
            Stream &st = streams_[s];
            st = Stream{};
            st.codec = codec;
            st.fmt = fmt;
            st.rate = codec == 0 ? rate : 0;
            st.chunk = ch;
            st.prebuffer_ms = prebuf ? prebuf : PREBUFFER_DEFAULT;
            rings_[s].used = true;
            rings_[s].at = at;
            rings_[s].len = len;
            st.open = true;
            st.state = S_BUFFERING;
            reset_decoder(st);
            DpObj d;
            d.kind = K_STREAM;
            d.slot = static_cast<uint16_t>(s);
            d.at = at;
            d.len = len;
            dp_objs_[h] = d;
            stream_h_[s] = h;
            stream_tag_[s] = tag;
            return OK;
        }
        const auto it = dp_objs_.find(h);
        if (it == dp_objs_.end())
            return host_->dp_exists(h) ? E_KIND : E_HANDLE;
        if (it->second.kind != K_STREAM)
            return E_KIND;
        const uint8_t s = static_cast<uint8_t>(it->second.slot);
        switch (op)
        {
        case DP_STREAM_DATA:
        {
            const uint32_t n = get32(a + 2);
            Stream &st = streams_[s];
            ++st.data_records; // taken or refused
            if (n == 0)
                return E_PARAM;
            if (st.ended)
                return E_STATE;
            const Object &ring = rings_[s];
            if (ring.len - (st.wr - st.rd) < n)
                return E_MEMORY; // the ring hasn't room
            st.need_out = false;
            st.chunk_start = st.wr;
            xfer_ = Transfer{};
            xfer_.open = true;
            xfer_.cmd = STREAM_DATA, xfer_.tag = tag, xfer_.slot = s;
            xfer_.len = xfer_.left = n;
            chunks_[s] = Object{};
            chunks_[s].loading = true;
            xfer_.obj = &chunks_[s];
            // Into the ring from where its data ends, wrapping at its end.
            const uint32_t from = static_cast<uint32_t>(st.wr % ring.len);
            const uint32_t first = std::min<uint32_t>(n, static_cast<uint32_t>(ring.len) - from);
            std::vector<std::pair<uint32_t, uint32_t>> spans{{static_cast<uint32_t>(ring.at) + from, first}};
            if (n > first)
                spans.push_back({static_cast<uint32_t>(ring.at), n - first});
            host_->dp_receive(h, spans);
            return OK;
        }
        case DP_STREAM_NEXT:
        {
            const uint16_t nh = get16(a + 2);
            const auto nt = dp_objs_.find(nh);
            if (nt == dp_objs_.end())
                return host_->dp_exists(nh) ? E_KIND : E_HANDLE;
            if (nt->second.kind != K_STREAM)
                return E_KIND;
            const uint8_t st = execute_captured(STREAM_NEXT, {s, static_cast<uint8_t>(nt->second.slot)}, tag, results);
            if (st == OK)
                next_tag_[s] = tag;
            return st;
        }
        case DP_STREAM_CLOSE:
            dp_release(h); // stopped, its handle freed
            return OK;
        default:
        {
            const uint8_t cmd = op == DP_STREAM_END      ? STREAM_END
                                : op == DP_STREAM_PAUSE  ? STREAM_PAUSE
                                : op == DP_STREAM_RESUME ? STREAM_RESUME
                                : op == DP_STREAM_FLUSH  ? STREAM_FLUSH
                                                         : STREAM_STATUS;
            return execute_captured(cmd, {s}, tag, results);
        }
        }
    }

    // --- effects and instruments ------------------------------------------------------------------------------

    bool SoundFw::dp_parse_effect(uint8_t effect, uint8_t kind, const uint8_t *def, size_t n)
    {
        if (kind != 1)
        {
            if (!parse_effect(effect, kind, def, n))
                return false;
            effect_h_[effect] = 0;
            return true;
        }
        // A sample effect: its handle where revision 3 had a slot, kept and found at PLAY.
        if (n != SAMPLE_DEF)
            return false;
        std::vector<uint8_t> r(SAMPLE_DEF, 0);
        std::copy(def + 2, def + SAMPLE_DEF, r.begin() + 1);
        if (!parse_effect(effect, kind, r.data(), r.size()))
            return false;
        effect_h_[effect] = get16(def);
        return true;
    }

    int SoundFw::effect_sample(uint8_t effect) const
    {
        if (!host_)
            return effects_def_[effect].def[0];
        const auto it = dp_objs_.find(effect_h_[effect]);
        return it != dp_objs_.end() && it->second.kind == K_SAMPLE ? it->second.slot : -1;
    }

    int SoundFw::inst_sample(const Instrument &in) const
    {
        if (!host_)
            return in.b[1];
        const auto it = dp_objs_.find(static_cast<uint16_t>(in.b[1] | in.b[2] << 8));
        return it != dp_objs_.end() && it->second.kind == K_SAMPLE ? it->second.slot : -1;
    }

    uint8_t SoundFw::wave_byte(const Sample &s, size_t at) const
    {
        uint8_t b = store_[at];
        if (!host_) // revision 3's are converted at their load
            return b;
        if (s.flags & 1)
            b = static_cast<uint8_t>(b ^ 0x80);
        if (b == 0 && !(s.flags & 2))
            b = 1;
        return b;
    }

    // --- events -----------------------------------------------------------------------------------------------

    void SoundFw::dp_event(uint8_t kind, uint16_t object, const std::vector<uint8_t> &payload)
    {
        std::vector<uint8_t> d;
        uint8_t tag = 0, status = OK;
        switch (kind)
        {
        case EV_XFERDONE: // finish_transfer()'s, for dp_loaded()
            dp_xfer_ = payload;
            return;
        case EV_FWRESULT: // the base's
            return;
        case EV_TUNE_STARTED:
        case EV_TUNE_STALL:
        case EV_TUNE_JAM:
        case EV_TUNE_ENDED:
            put16(d, dp_handle_of(K_TUNE, object)); // the session's tune: 0
            d.insert(d.end(), payload.begin(), payload.end());
            tag = tune_tag_;
            status = kind == EV_TUNE_JAM ? DP_E_JAM : uint8_t{OK};
            break;
        case EV_VOICE_DONE:
        case EV_VOICE_STOLEN:
            d.push_back(static_cast<uint8_t>(object));
            d.insert(d.end(), payload.begin(), payload.end());
            tag = voice_tag_[object & 0xFF];
            break;
        case EV_MUSIC_MARK:
        {
            const unsigned slot = seq_.slot >= 0 ? static_cast<unsigned>(seq_.slot) : 0;
            d = {static_cast<uint8_t>(object), payload.empty() ? uint8_t{0} : payload[0]};
            put16(d, dp_handle_of(K_MUSIC, slot));
            tag = music_tag_[slot];
            break;
        }
        case EV_MUSIC_COUNT:
            d = payload;
            tag = thresh_tag_;
            break;
        case EV_MUSIC_DONE:
            put16(d, dp_handle_of(K_MUSIC, object));
            d.insert(d.end(), payload.begin(), payload.end());
            tag = object < music_tag_.size() ? music_tag_[object] : 0;
            break;
        case EV_NEED:
        case EV_UNDERRUN:
        case EV_UNDERRUN_END:
        case EV_STREAM_ENDED:
            put16(d, dp_handle_of(K_STREAM, object));
            d.insert(d.end(), payload.begin(), payload.end());
            tag = object < STREAMS ? stream_tag_[object] : 0;
            break;
        case EV_TRACK:
        {
            const unsigned was = payload.empty() ? 0 : payload[0];
            const uint16_t ended = dp_handle_of(K_STREAM, was);
            put16(d, dp_handle_of(K_STREAM, object));
            put16(d, ended);
            tag = was < STREAMS ? next_tag_[was] : 0;
            host_->dp_post(kind, tag, status, d);
            dp_release(ended); // the stream that ended: closed, its handle freed
            return;
        }
        case EV_BEEP_DONE:
            tag = beep_tag_;
            break;
        default:
            d = payload;
            break;
        }
        host_->dp_post(kind, tag, status, d);
    }

    // --- the MOD player ---------------------------------------------------------------------------------------

    uint8_t SoundFw::dp_mod_play(const uint8_t *a, uint8_t tag)
    {
        const uint16_t h = get16(a);
        const auto it = dp_objs_.find(h);
        if (it == dp_objs_.end())
            return host_->dp_exists(h) ? E_KIND : E_HANDLE;
        if (it->second.kind != K_MOD)
            return E_KIND;
        const auto m = mods_.find(h);
        if (m == mods_.end())
            return E_HANDLE;
        const uint8_t first = a[2], flags = a[3];
        if (first >= m->second.length || (flags & ~7u))
            return E_PARAM;
        mod_.start(m->second, store_ + it->second.at, first, flags, a[4]); // one at a time: it replaces any
        mod_h_ = h;
        mod_tag_ = tag;
        mod_frames_ = 0;
        mod_len_ms_ = get32(a + 5);
        mod_fade_ms_ = get16(a + 9);
        return OK;
    }

    void SoundFw::stop_mod(bool ended) { mod_.stop(ended); }

    void SoundFw::mod_frame(float out[2])
    {
        float m[2] = {0, 0};
        const ModPlayer::Report r = mod_.frame(m);
        ++mod_frames_;
        // A channel at most 1, a side at most 2: a quarter each, the sources' half-scale share as the others'.
        float g = 0.25f * static_cast<float>(mix_[SRC_MOD]) / 255.0f;
        bool over = false;
        if (mod_len_ms_)
        {
            const uint64_t end = uint64_t{mod_len_ms_} * (RATE / 1000), fade = uint64_t{mod_fade_ms_} * (RATE / 1000);
            if (mod_frames_ >= end)
                over = true;
            else if (fade && mod_frames_ + fade > end)
                g *= static_cast<float>(end - mod_frames_) / static_cast<float>(fade);
        }
        out[0] += m[0] * g;
        out[1] += m[1] * g;
        if (r.position)
        {
            std::vector<uint8_t> d;
            put16(d, mod_h_);
            d.push_back(mod_.position());
            d.push_back(mod_.pattern());
            host_->dp_post(EV_MOD_POSITION, mod_tag_, OK, d);
        }
        if (over && !r.ended)
            mod_.stop(true);
        if (r.ended || over)
        {
            std::vector<uint8_t> d;
            put16(d, mod_h_);
            put32(d, mod_frames_ / (RATE / 1000));
            host_->dp_post(EV_MOD_ENDED, mod_tag_, OK, d);
        }
    }
} // namespace ooe::emu
