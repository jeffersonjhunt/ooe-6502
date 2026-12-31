/**
 * @file session.cpp
 * @brief A machine driven a budget of cycles at a time.
 * @copyright Copyright (c) 2024-2026 Jefferson J. Hunt (MIT)
 */

#include "session.h"

#include "oo2_bridge.h"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <fstream>
#include <iterator>
#include <type_traits>

namespace ooe::emu
{
    namespace
    {
        constexpr uint64_t SERVICE_CYCLES = 64; ///< as the app's slice: 64 us at 1 MHz

        bool parse_hex16(const std::string &s, uint16_t &v)
        {
            const size_t start = !s.empty() && s[0] == '$' ? 1 : 0;
            if (s.size() == start || s.size() - start > 4)
                return false;
            unsigned n = 0;
            for (size_t i = start; i < s.size(); ++i)
            {
                const char c = s[i];
                const int d = c >= '0' && c <= '9'   ? c - '0'
                              : c >= 'A' && c <= 'F' ? c - 'A' + 10
                              : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                                     : -1;
                if (d < 0)
                    return false;
                n = n << 4 | static_cast<unsigned>(d);
            }
            v = static_cast<uint16_t>(n);
            return true;
        }
    } // namespace

    /// The trace ring: the newest `depth` cycles.
    class Session::Recorder : public CycleObserver
    {
    public:
        void attach(const Decoder *decoder) { decoder_ = decoder; }
        void set(bool on, size_t depth)
        {
            on_ = on;
            rows_.assign(on ? std::max<size_t>(depth, 1) : 0, TraceRow{});
            next_ = 0;
            count_ = 0;
        }
        bool on() const { return on_; }
        /// Forget what was recorded (a new machine), keeping on and depth.
        void clear()
        {
            next_ = 0;
            count_ = 0;
        }

        void on_cycle(const BusCycle &c) override
        {
            if (!on_)
                return;
            const Access &a = decoder_->last_access();
            uint8_t flags = static_cast<uint8_t>((c.write ? TRACE_WRITE : 0) | (c.sync ? TRACE_SYNC : 0) |
                                                 (c.vector_pull ? TRACE_VPB : 0) |
                                                 (c.status & BusCycle::STATUS_CPU1 ? TRACE_CPU1 : 0));
            if (c.master) // the OO-2's external grant (Decoder::grant_external())
                flags = static_cast<uint8_t>(
                    flags | (c.master == BusCycle::MASTER_GRANT ? TRACE_GRANT : TRACE_MASTER) |
                    (c.master == BusCycle::MASTER_TAKE || c.master == BusCycle::MASTER_IDLE ? TRACE_IDLE : 0));
            rows_[next_] = TraceRow{c.cycle, a.physical, c.addr, c.data, a.module, flags, c.bank};
            next_ = (next_ + 1) % rows_.size();
            count_ = std::min(count_ + 1, rows_.size());
        }

        size_t copy(TraceRow *out, size_t max) const
        {
            const size_t n = std::min(max, count_);
            const size_t first = (next_ + rows_.size() - n) % (rows_.empty() ? 1 : rows_.size());
            for (size_t i = 0; i < n; ++i)
                out[i] = rows_[(first + i) % rows_.size()];
            return n;
        }

    private:
        const Decoder *decoder_{nullptr};
        bool on_{false};
        std::vector<TraceRow> rows_;
        size_t next_{0};
        size_t count_{0};
    };

    Session::~Session()
    {
        if (machine_)
            unwire_observer();
        if (cpu_)
            cpu_->set_observer(nullptr);
        if (cpu816_)
            cpu816_->set_observer(nullptr);
        if (pair_)
            pair_->set_observer(nullptr);
    }

    std::unique_ptr<Session> Session::create(const Config &config, std::string &error)
    {
        std::unique_ptr<Session> s(new Session());
        s->config_ = config;
        s->recorder_ = std::make_unique<Recorder>();
        if (!config.symbols.empty() && !s->symbols_.load(config.symbols, error))
            return nullptr;
        if (!s->build(error))
            return nullptr;
        return s;
    }

    bool Session::build(std::string &error, bool new_cartridge)
    {
        MachineOptions options;
        options.rom_override = config_.rom;
        // The system flash (Machine::system_flash(): the OO-1's ROM A's blocks 0-5, the OO-2's whole 2 MB) comes
        // through the power-off with what the running machine's holds (the row's image 0 and set 0, or a program's
        // flash update). Copied, so a build that fails leaves the running machine's, which stays, as it was.
        if (const SystemFlash kept = keep_flash(options.kept_flash); kept.rom && new_cartridge)
            for (const auto &[at, count] :
                 {std::pair<size_t, size_t>{kept.images_at, 0x4000}, {kept.sets_at, 0x2000}})
                std::fill_n(options.kept_flash.begin() + static_cast<std::ptrdiff_t>(at), count, uint8_t{0xFF});
        const bool from_row = options.kept_flash.empty() || new_cartridge;
        if (from_row) // the row's slot, from its files: a new cartridge, or a first build
        {
            options.apple_rom = config_.apple_rom;
            options.apple_chars = config_.apple_chars;
        }
        const std::optional<RowBytes> row = from_row ? row_bytes(config_.apple_rom, config_.apple_chars) : row_;
        options.disk2_boot = config_.disk2_boot;
        options.disk2_sequencer = config_.disk2_sequencer;
        options.rtc = rtc_; // the clock, on its battery
        options.rng_source = config_.rng_source;
        options.ooap = config_.ooap;
        options.cpu1 = config_.cpu1;
        options.muldiv = config_.muldiv;
        std::unique_ptr<Machine> machine = Machine::load(config_.machine, options, error);
        if (!machine)
            return false;
        std::unique_ptr<Console> console = make_console(*machine, error);
        if (!console)
            return false;
        std::unique_ptr<Cpu6502> cpu;
        std::unique_ptr<Cpu65816> cpu816;
        std::unique_ptr<CpuPair> pair;
        if (machine->cpu() == "w65c816s") // the OO-2's
        {
            cpu816 = std::make_unique<Cpu65816>(machine->bus());
            if (machine->cpu1()) // the dual-816 card's CPU 1, fitted
                pair = std::make_unique<CpuPair>(*cpu816, machine->bus());
            if (pair)
            {
                pair->set_exact(pair_exact_);
                pair->set_lock_by_address(machine->cpu1_lock_by_address()); // the file's lock=address
            }
        }
        else
            cpu = std::make_unique<Cpu6502>(machine->bus(), machine->cpu() == "w65c02s" ? Cpu6502::Model::W65C02S
                                                                                       : Cpu6502::Model::Nmos6502);

        // The protocol cards' flash comes through the power-off as the CPU card's does: each card's slots, by its
        // place among the file's protocol cards, before the new one comes up (it boots the image marked then).
        if (machine_)
        {
            const std::vector<DpCard *> before = machine_->all<DpCard>(), after = machine->all<DpCard>();
            for (size_t i = 0; i < before.size() && i < after.size(); ++i)
                after[i]->set_firmware(before[i]->firmware());
        }

        // Everything built: replace the old machine, its users first (they hold its chips).
        if (machine_)
            unwire_observer(); // the caller's sees the old machine's last cycles first
        if (cpu_)
            cpu_->set_observer(nullptr);
        if (cpu816_)
            cpu816_->set_observer(nullptr);
        if (pair_)
            pair_->set_observer(nullptr);
        for (auto &d : debuggers_)
            d.reset(); // the breakpoints' first: they hold the old cores and bus
        pair_ = std::move(pair); // the old pair first: it holds the old core and bus
        cpu_ = std::move(cpu);
        cpu816_ = std::move(cpu816);
        console_ = std::move(console);
        machine_ = std::move(machine);
        machine_->bus().set_keep_irq(true); // run_core() and run_pair() say when the host has had its turn
        card_ = machine_->find<ConsoleCard>();
        make_debugger();
        cards_ = Cards{machine_->find<BackplaneBridge>(), machine_->find<VideoCard>(), machine_->find<UsbCard>(),
                       machine_->find<Disk2Card>(),       machine_->find<SoundCard3>(), machine_->find<SdCard>(),
                       machine_->find<DmaController>(),   machine_->find<JoystickPorts>(),
                       machine_->find<DpVideo>()};
        if (cards_.sound)
            cards_.engine = &cards_.sound->engine();
        else if (DpSound *dps = machine_->find<DpSound>())
            cards_.engine = &dps->engine();
        row_ = row; // what image 0 and set 0 last had from the row
        rtc_bridge_ = cards_.bridge;
        cards_.oo2 = machine_->find<Oo2Bridge>();
        if (Oo2Bridge *oo2 = cards_.oo2; oo2 && !rtc_bridge_)
            rtc_bridge_ = &oo2->clock(); // the OO-2's DS3231, revision 4's model inside its bridge
        if (BackplaneBridge *b = rtc_bridge_)
        {
            if (rtc_ == b->rtc())
                rtc_->power_off(); // it was the old machine's: the power went off around it
            rtc_ = b->rtc();
        }
        clock_cpu();
        if (SoundEngine *d = cards_.engine)
            d->set_audio_rate(audio_rate_);
        if (UsbCard *u = cards_.usb)
            u->set_audio_rate(audio_rate_);
        sid_audio_.clear();
        speaker_audio_.clear();
        sid_.reset(); // a new card: no tune on it
        sid_song_ = 0;
        sid_warnings_.clear();
        if (Disk2Card *d = cards_.disk2) // the disks are still in their drives
            for (unsigned i = 0; i < Disk2Card::DRIVES; ++i)
                d->insert(i, disks_[i]);
        if (SdCard *sd = cards_.sd; sd && sd_) // and the SD card in its slot
            sd->insert(sd_, false);
        if (JoystickPorts *j = cards_.joysticks) // and the joysticks as the host holds them
            for (unsigned i = 0; i < JoystickPorts::STICKS; ++i)
                j->set(i, sticks_[i]);
        if (UsbCard *u = cards_.usb) // and the gamepads, by the numbers they had
            for (unsigned i = 0; i < UsbCard::PADS_MAX; ++i)
                if (pads_in_ & (1u << i))
                {
                    u->connect_pad(i);
                    u->set_pad(i, pads_[i]);
                }

        recorder_->attach(&machine_->bus());
        recorder_->clear(); // the old machine's cycles are not this one's
        wire_observers();

        if (card_) // the panel's switches stay where they were
        {
            card_->set_switches(switches_);
            card_->set_halt_switch(halt_switch_);
            card_->set_bus_cycle_switch(bus_cycle_switch_);
            card_->set_lock_switch(lock_);
            card_->set_lights(lights_on_);
        }
        input_.clear();
        input_next_ = 0;
        breaks_.clear();
        reset();
        return true;
    }

    void Session::reset()
    {
        if (pair_)
            pair_->home(); // the bus CPU 0's: its reset's cycles are CPU 0's
        machine_->bus().reset();
        if (cpu_)
            cpu_->reset();
        else
            cpu816_->reset();
        if (pair_)
            pair_->reset(); // CPUCTL cleared: CPU 1 held in reset
        clock_cpu(); // a hard reset leaves Apple II mode, and its clock
        next_service_ = cycles() + SERVICE_CYCLES;
    }

    SystemFlash Session::keep_flash(std::vector<uint8_t> &out) const
    {
        out.clear();
        const SystemFlash flash = machine_ ? machine_->system_flash() : SystemFlash{};
        if (!flash.rom || !flash.kept || flash.kept < flash.sets_at + 0x2000)
            return SystemFlash{};
        out.resize(flash.kept);
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = flash.rom->Rom::peek(static_cast<uint32_t>(i)); // the array, not a busy chip's status
        return flash;
    }

    std::optional<Session::RowBytes> Session::row_bytes(const std::vector<std::string> &apple_rom,
                                                        const std::string &apple_chars)
    {
        const auto read = [](const std::string &path, std::string &out) {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                return false;
            out.append(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            return true;
        };
        RowBytes row;
        for (const std::string &part : apple_rom)
            if (!read(part, row.first))
                return std::nullopt;
        if (!apple_chars.empty() && !read(apple_chars, row.second))
            return std::nullopt;
        return row;
    }

    bool Session::power_cycle(std::string &error) { return build(error); }

    bool Session::set_cartridge(const std::vector<std::string> &apple_rom, const std::string &apple_chars,
                                std::string &error)
    {
        return set_cartridge(apple_rom, apple_chars, "", "", error);
    }

    bool Session::set_cartridge(const std::vector<std::string> &apple_rom, const std::string &apple_chars,
                                const std::string &disk2_boot, const std::string &disk2_sequencer, std::string &error)
    {
        // Image 0 and set 0 are erased and written again only for new bytes: a PROM alone, or the
        // same IIe ROM again, keeps what they hold (a program's flash update may have written them).
        const std::optional<RowBytes> now = row_bytes(apple_rom, apple_chars);
        const bool new_cartridge = !now || !row_ || *now != *row_;
        const Config old = config_;
        config_.apple_rom = apple_rom;
        config_.apple_chars = apple_chars;
        config_.disk2_boot = disk2_boot;
        config_.disk2_sequencer = disk2_sequencer;
        if (build(error, new_cartridge))
            return true;
        config_ = old; // build() kept the old machine
        return false;
    }

    bool Session::insert_disk(unsigned drive, const std::vector<uint8_t> &bytes, const std::string &name,
                              std::string &error)
    {
        if (!cards_.disk2)
        {
            error = "this machine has no Disk II card";
            return false;
        }
        std::unique_ptr<DiskImage> disk = DiskImage::load(bytes, name, error);
        if (!disk)
            return false;
        disks_[drive % Disk2Card::DRIVES] = std::move(disk);
        cards_.disk2->insert(drive, disks_[drive % Disk2Card::DRIVES]);
        return true;
    }

    void Session::eject_disk(unsigned drive)
    {
        disks_[drive % Disk2Card::DRIVES].reset();
        if (Disk2Card *d = cards_.disk2)
            d->insert(drive, nullptr);
    }

    bool Session::insert_sd(std::vector<uint8_t> bytes, const std::string &name, std::string &error)
    {
        if (bytes.size() < SdMedia::SECTOR)
        {
            error = name + ": not an SD card image (less than one 512-byte sector)";
            return false;
        }
        return insert_sd(std::make_shared<MemoryMedia>(std::move(bytes), name), error);
    }

    bool Session::insert_sd(std::shared_ptr<SdMedia> media, std::string &error)
    {
        SdCard *sd = cards_.sd;
        if (!sd)
        {
            error = "this machine has no SD card slot (an sd line)";
            return false;
        }
        sd_ = std::move(media);
        sd->insert(sd_);
        return true;
    }

    void Session::eject_sd()
    {
        sd_.reset();
        if (SdCard *sd = cards_.sd)
            sd->eject();
    }

    void Session::set_cpu_rate(uint32_t hz)
    {
        cpu_hz_ = hz;
        clock_cpu();
    }

    void Session::set_joystick(unsigned n, uint8_t pressed)
    {
        n %= JoystickPorts::STICKS;
        sticks_[n] = static_cast<uint8_t>(pressed & JoystickPorts::ALL);
        if (JoystickPorts *j = cards_.joysticks)
            j->set(n, sticks_[n]);
    }

    void Session::set_pad(unsigned n, uint16_t pressed)
    {
        n %= UsbCard::PADS_MAX;
        pads_in_ = static_cast<uint8_t>(pads_in_ | 1u << n);
        pads_[n] = static_cast<uint16_t>(pressed & UsbCard::PAD_ALL);
        if (UsbCard *u = cards_.usb)
        {
            u->connect_pad(n);
            u->set_pad(n, pads_[n]);
        }
    }

    void Session::unplug_pad(unsigned n)
    {
        n %= UsbCard::PADS_MAX;
        pads_in_ = static_cast<uint8_t>(pads_in_ & ~(1u << n));
        pads_[n] = 0;
        if (UsbCard *u = cards_.usb)
            u->unplug_pad(n);
    }

    void Session::set_audio_rate(uint32_t rate)
    {
        audio_rate_ = rate;
        if (SoundEngine *d = cards_.engine)
            d->set_audio_rate(rate);
        if (UsbCard *u = cards_.usb)
            u->set_audio_rate(rate);
        sid_audio_.clear();
        speaker_audio_.clear();
    }

    size_t Session::take_audio(float *out, size_t max_frames)
    {
        SoundEngine *card = cards_.engine;
        const bool sound = card != nullptr;
        UsbCard *usb = cards_.usb;
        if (!audio_rate_ || (!sound && !usb))
            return 0;
        // Each source makes samples up to now by its own clock, so they end within a sample or
        // two of each other: mix what both have, and keep the rest for next time.
        const size_t most = audio_rate_ / 2;
        if (sound)
        {
            const size_t had = sid_audio_.size();
            sid_audio_.resize(had + 2 * most);
            sid_audio_.resize(had + 2 * card->take_audio(sid_audio_.data() + had, most));
        }
        if (usb)
        {
            const size_t had = speaker_audio_.size();
            speaker_audio_.resize(had + most);
            speaker_audio_.resize(had + usb->take_audio(speaker_audio_.data() + had, most));
        }
        size_t frames = max_frames;
        if (sound)
            frames = std::min(frames, sid_audio_.size() / 2);
        if (usb)
            frames = std::min(frames, speaker_audio_.size());
        for (size_t i = 0; i < frames; ++i)
        {
            const float speaker = usb ? speaker_audio_[i] : 0.0f;
            for (size_t ch = 0; ch < 2; ++ch)
                out[2 * i + ch] = std::fmax(-1.0f, std::fmin(1.0f, (sound ? sid_audio_[2 * i + ch] : 0.0f) + speaker));
        }
        if (sound)
            sid_audio_.erase(sid_audio_.begin(), sid_audio_.begin() + static_cast<std::ptrdiff_t>(2 * frames));
        if (usb)
            speaker_audio_.erase(speaker_audio_.begin(), speaker_audio_.begin() + static_cast<std::ptrdiff_t>(frames));
        // One source running ahead (it shouldn't) doesn't grow without end.
        if (sid_audio_.size() > 2 * most)
            sid_audio_.erase(sid_audio_.begin(), sid_audio_.end() - static_cast<std::ptrdiff_t>(2 * most));
        if (speaker_audio_.size() > most)
            speaker_audio_.erase(speaker_audio_.begin(), speaker_audio_.end() - static_cast<std::ptrdiff_t>(most));
        return frames;
    }

    const SoundCard *Session::sound_chips() const
    {
        if (const SoundEngine *d = cards_.engine)
            return &d->chips();
        return nullptr;
    }

    bool Session::tune_playing() const
    {
        if (const SoundEngine *d = cards_.engine)
            return d->firmware().tune_playing();
        return false;
    }

    bool Session::play_sid(const std::vector<uint8_t> &bytes, unsigned song, std::string &error)
    {
        if (SoundEngine *d = cards_.engine)
        {
            // Revision 3: the file to the card's tune player itself, outside the bus (sound_fw.h, host_tune).
            auto file = parse_sid(bytes, error);
            if (!file)
                return false;
            if (d->firmware().host_tune(bytes, song, error) != SoundFw::OK)
            {
                if (sid_) // the old tune again: a refused one leaves it playing
                {
                    std::string ignored;
                    d->firmware().host_tune(sid_bytes_, sid_song_, ignored);
                }
                return false;
            }
            sid_ = std::make_unique<SidFile>(std::move(*file));
            sid_bytes_ = bytes;
            sid_song_ = song ? song : sid_->start_song;
            const auto plan = plan_sid(*sid_, song, error);
            sid_warnings_ = plan ? plan->warnings : std::vector<std::string>{};
            error.clear();
            return true;
        }
        error = "this machine has no sound card";
        return false;
    }

    bool Session::play_song(unsigned song, std::string &error)
    {
        if (SoundEngine *d = cards_.engine)
        {
            if (!sid_)
            {
                error = "no tune";
                return false;
            }
            if (d->firmware().host_song(song, error) != SoundFw::OK)
                return false;
            sid_song_ = song ? song : sid_->start_song;
            return true;
        }
        error = "this machine has no sound card";
        return false;
    }

    void Session::stop_sid()
    {
        if (SoundEngine *d = cards_.engine)
            d->firmware().host_stop();
        sid_.reset();
        sid_bytes_.clear();
        sid_song_ = 0;
        sid_warnings_.clear();
    }

    void Session::clock_cpu()
    {
        machine_->bus().set_cpu_rate(cpu_hz_); // the timeline: the caller's speed (the mode's the bus takes itself)
    }

    void Session::set_rtc_time(const Ds3231::Time &t, unsigned ms)
    {
        if (BackplaneBridge *b = rtc_bridge_)
            b->set_rtc_time(t, ms);
    }

    void Session::sync_rtc(int64_t host_ms)
    {
        BackplaneBridge *b = rtc_bridge_;
        if (!b)
            return;
        b->catch_up(); // the chip's count as of now, between runs
        Ds3231 &rtc = *b->rtc();
        const int64_t chip_ms = rtc.seconds() * 1000 + rtc.ms();
        if (rtc_synced_ != &rtc || rtc_sets_ != rtc.sets())
        {
            // A new chip, or someone set it: this is the time it keeps.
            rtc_synced_ = &rtc;
            rtc_sets_ = rtc.sets();
            rtc_offset_ms_ = chip_ms - host_ms;
            return;
        }
        const int64_t behind = host_ms + rtc_offset_ms_ - chip_ms;
        if (behind >= RTC_SYNC_MS || behind <= -RTC_SYNC_MS)
            rtc.step((behind + (behind < 0 ? -500 : 500)) / 1000); // to the nearest second
    }

    void Session::make_debugger()
    {
        bp_hit_ = false;
        if (!cpu816_ || !card_)
            return;
        for (unsigned c = 0; c < (pair_ ? 2u : 1u); ++c)
        {
            auto &d = debuggers_[c];
            d = std::make_unique<Debugger816>(*cpu816_, machine_->bus(), symbols_);
            d->set_pair(pair_.get());
            if (c)
                d->command("cpu 1");
            for (const uint32_t a : bp_addrs_)
                d->add_breakpoint(a);
        }
    }

    bool Session::add_breakpoint(uint32_t addr)
    {
        if (!debuggers_[0])
            return false;
        addr &= 0xFFFFFF;
        if (std::find(bp_addrs_.begin(), bp_addrs_.end(), addr) == bp_addrs_.end())
            bp_addrs_.push_back(addr);
        for (auto &d : debuggers_)
            if (d)
                d->add_breakpoint(addr);
        return true;
    }

    bool Session::remove_breakpoint(uint32_t addr)
    {
        addr &= 0xFFFFFF;
        const auto it = std::find(bp_addrs_.begin(), bp_addrs_.end(), addr);
        if (it == bp_addrs_.end())
            return false;
        bp_addrs_.erase(it);
        bp_hit_ = false; // R131-5: a hit's breakpoint gone is no longer one to report
        char text[12];
        std::snprintf(text, sizeof text, "d $%06X", static_cast<unsigned>(addr));
        for (auto &d : debuggers_)
            if (d)
                d->command(text);
        return true;
    }

    void Session::clear_breakpoints()
    {
        bp_addrs_.clear();
        bp_hit_ = false; // R131-5
        for (auto &d : debuggers_)
            if (d)
                d->command("d all");
    }

    bool Session::breakpoint_hit(unsigned &cpu, uint32_t &addr) const
    {
        if (!bp_hit_ || !card_ || !card_->halted())
            return false;
        cpu = bp_hit_cpu_;
        addr = bp_hit_pc_;
        return true;
    }

    bool Session::debugger_break(unsigned cpu, uint32_t pc)
    {
        Debugger816 *const asked = debuggers_[cpu & 1].get();
        if (!asked || bp_addrs_.empty() || card_->halted())
            return false;
        for (auto &d : debuggers_)
            if (d && d->halted())
            {
                // The card runs on (CONT, or the HALT switch let go) since this debugger halted it: the debugger too,
                // past the place it stopped (its run command's skip, as apps/emu's).
                d->command("r");
                bp_hit_ = false;
            }
        if (!asked->check(pc))
            return false;
        bp_hit_ = true;
        bp_hit_cpu_ = cpu & 1;
        bp_hit_pc_ = pc;
        card_->host_break(pc);
        return true;
    }

    Session::RunResult Session::run(uint64_t budget)
    {
        return cpu_ ? run_core(*cpu_, budget) : pair_ ? run_pair(*pair_, budget) : run_core(*cpu816_, budget);
    }

    Session::RunResult Session::run_one() { return pair_ ? run_pair(*pair_, 1, true) : run(1); }

    unsigned Session::watched_cpu() const
    {
        const Oo2Bridge *b = cards_.oo2;
        return b && b->monsel() == Oo2Bridge::MONSEL_CPU1 ? 1u : 0u;
    }

    Session::RunResult Session::step_cpu(unsigned cpu)
    {
        if (!pair_)
            return step_one();
        // The other core runs what the rule gives it meanwhile; a core that can't run (held, parked, in WAI or STP)
        // gets the one instruction of whichever core the rule picks, as CONT does.
        RunResult all;
        for (unsigned i = 0; i < STEP_CPU_LIMIT; ++i)
        {
            const uint64_t before = turns_;
            const bool can = pair_->runnable(cpu);
            const RunResult r = step_one();
            all.cycles += r.cycles;
            all.why = r.why;
            if (turns_ == before || r.why == Stop::Stopped || !can || last_turn_ == cpu)
                break;
        }
        return all;
    }

    Session::RunResult Session::step_one()
    {
        if (card_ && card_->halted())
            card_->press(ConsoleCard::CONT); // the one instruction CONT lets through
        return run_one();
    }

    Session::RunResult Session::run_pair(CpuPair &pair, uint64_t budget, bool one)
    {
        RunResult r;
        Cpu65816 &cpu = pair.core(0);
        const uint64_t begin = cpu.cycles();
        const uint64_t end = begin + budget;
        Decoder &bus = machine_->bus();
        bus.host_changed(); // the host's calls since the last run (keys, media, switches)
        while (cpu.cycles() < end)
        {
            if (card_ && card_->take_start())
                reset(); // START: through the north bridge, as the reset button
            if (cpu.state() == Cpu65816::State::Stopped && !pair.cpu1_alive())
            {
                r.why = Stop::Stopped; // CPU 0 stopped, and CPU 1 neither running nor able to wake to move time
                break;
            }
            const unsigned n = pair.next();
            const bool waiting = n == 0 && cpu.state() == Cpu65816::State::Waiting;
            if (!(step_wait_ && waiting)) // as run_core()'s, for CPU 0
            {
                step_wait_ = false;
                // The card halts both CPUs. Its compare sees the fetches of MONSEL's CPU (ooe-6502 issue 114; CPU 0's
                // while MONSEL names none, as before), so it is asked while that CPU is between instructions and may
                // start one in this step (issue 115: the cores interleave, so its instruction can start inside a step
                // the other's cycle begins), with its PC and the bus that CPU's for the ask; otherwise only while
                // halted, for a CONT's one step.
                // The breakpoints (ooe-6502 issue 127; R131-1) are asked for each CPU as apps/emu asks its debugger:
                // while that CPU is between instructions and may start one in this step. Each CPU's Debugger816 keeps
                // its own skip, so one asked again before its CPU has moved lets it through (R122-4).
                bool hit = false;
                if (!bp_addrs_.empty())
                    for (unsigned c = 0; c < CpuPair::CPUS && !hit; ++c)
                    {
                        const Registers816 &rs = pair.core(c).regs();
                        hit = pair.at_boundary(c) && (n == c || pair.runnable(c)) &&
                              debugger_break(c, static_cast<uint32_t>(rs.pbr) << 16 | rs.pc);
                    }
                if (hit)
                {
                    pair.home();
                    r.why = Stop::Halted;
                    break;
                }
                const unsigned w = watched_cpu();
                const Registers816 &rw = pair.core(w).regs();
                const uint32_t pc = static_cast<uint32_t>(rw.pbr) << 16 | rw.pc;
                const bool watched = pair.at_boundary(w) && (n == w || pair.runnable(w));
                // Asked again where it let that CPU through, before the CPU has moved (the step made only the other's
                // instruction), the answer stands, so the card's one-shot skip is used by the instruction it is for
                // (R122-4).
                const bool again = watched && w == let_cpu_ && pair.core(w).cycles() == let_cycles_ && pc == let_pc_;
                bool may_run = true;
                if (card_ && !again && (watched || card_->halted()))
                {
                    if (w == 1 && watched)
                        bus.select_cpu(1, pair.core(1).cycles()); // CPU 1's view of its fetch (MONSEL's copies)
                    may_run = card_->may_run_long(pc);
                    let_cpu_ = may_run && watched ? w : CpuPair::CPUS;
                    let_cycles_ = pair.core(w).cycles();
                    let_pc_ = pc;
                }
                if (!may_run)
                {
                    pair.home();
                    r.why = Stop::Halted;
                    break;
                }
                step_wait_ = waiting && card_ && card_->halted(); // CONT's one instruction, on a CPU in WAI
            }
            const CpuPair::Turn turn = pair.step(); // each core's IRQ sampled after its own instruction, a waiting one woken
            pair.home(); // what follows is CPU 0's
            last_turn_ = turn.cpu;
            ++turns_;
            UsbCard *usb = cards_.usb;
            if (bus.take_reset() || (usb && usb->take_reset())) // entering Apple II mode, Ctrl-Reset
            {
                bus.pulse_reset(); // CPUCTL cleared: CPU 1 held in reset
                cpu.reset();
                pair.reset();
                clock_cpu(); // and its clock
            }
            const bool nmi_card = card_ && card_->take_nmi();
            const bool nmi_usb = usb && usb->take_nmi(); // Pause/Break
            if (nmi_card || nmi_usb)
                pair.finish(0); // between CPU 0's instructions
            if (nmi_card)
                cpu.nmi();
            if (nmi_usb)
                cpu.nmi();
            if (cpu.cycles() >= next_service_)
            {
                bus.bring_host_fed();
                service();
                bus.host_changed(); // the console's input
                next_service_ = cpu.cycles() + SERVICE_CYCLES;
            }
            if (one)
                break;
        }
        bus.bring_host_fed(); // as the run leaves them, for the host's calls
        service(); // what the last stretch printed
        bus.host_changed();
        r.cycles = cpu.cycles() - begin;
        return r;
    }

    template <typename Cpu>
    Session::RunResult Session::run_core(Cpu &cpu, uint64_t budget)
    {
        RunResult r;
        const uint64_t begin = cpu.cycles();
        const uint64_t end = begin + budget;
        Decoder &bus = machine_->bus();
        bus.host_changed(); // the host's calls since the last run (keys, media, switches)
        while (cpu.cycles() < end)
        {
            if (card_ && card_->take_start())
                reset(); // START: through the north bridge, as the reset button
            if (cpu.state() == Cpu::State::Stopped)
            {
                r.why = Stop::Stopped;
                break;
            }
            const bool waiting = cpu.state() == Cpu::State::Waiting;
            if (!(step_wait_ && waiting)) // a step on a WAI waits out the interrupt: no fetch to hold until then
            {
                step_wait_ = false;
                bool may_run = true;
                if constexpr (std::is_same_v<Cpu, Cpu65816>)
                {
                    const uint32_t pc = static_cast<uint32_t>(cpu.regs().pbr) << 16 | cpu.regs().pc;
                    // The breakpoints' Debugger816 first (ooe-6502 issue 127), then the card.
                    if (!bp_addrs_.empty() && debugger_break(0, pc))
                    {
                        r.why = Stop::Halted;
                        break;
                    }
                    may_run = !card_ || card_->may_run_long(pc);
                }
                else
                    may_run = !card_ || card_->may_run(cpu.regs().pc);
                if (!may_run)
                {
                    r.why = Stop::Halted;
                    break;
                }
                step_wait_ = waiting && card_ && card_->halted(); // CONT's one instruction, on a CPU in WAI
            }
            cpu.step();
            // Level-sensitive, sampled after every instruction, as the app does.
            if (bus.irq())
                cpu.irq();
            UsbCard *usb = cards_.usb;
            if (machine_->bus().take_reset() || (usb && usb->take_reset())) // entering Apple II mode, Ctrl-Reset
            {
                machine_->bus().pulse_reset();
                cpu.reset();
                clock_cpu(); // and its clock
            }
            if (card_ && card_->take_nmi())
                cpu.nmi();
            if (usb && usb->take_nmi()) // Pause/Break
                cpu.nmi();
            if (cpu.cycles() >= next_service_)
            {
                bus.bring_host_fed();
                service();
                bus.host_changed(); // the console's input
                next_service_ = cpu.cycles() + SERVICE_CYCLES;
            }
        }
        bus.bring_host_fed(); // as the run leaves them, for the host's calls
        service(); // what the last stretch printed
        bus.host_changed();
        r.cycles = cpu.cycles() - begin;
        return r;
    }

    void Session::service()
    {
        console_->service();
        uint8_t ch = 0;
        while (console_->output(ch))
            output_ += static_cast<char>(ch);
        if (!breaks_.empty() && breaks_.front() == input_next_)
        {
            if (console_->line_break())
                breaks_.erase(breaks_.begin());
        }
        else if (input_next_ < input_.size() && console_->key(static_cast<uint8_t>(input_[input_next_])))
            ++input_next_;
        if (input_next_ != 0 && input_next_ == input_.size() && breaks_.empty())
        {
            input_.clear();
            input_next_ = 0;
        }
    }

    void Session::send(const std::string &bytes) { input_ += bytes; }

    void Session::send_break() { breaks_.push_back(input_.size()); }

    std::string Session::take_output()
    {
        std::string out;
        out.swap(output_);
        return out;
    }

    void Session::set_switches(uint32_t swr)
    {
        switches_ = swr & (PHYSICAL_SPACE - 1); // 24 switches on the OO-2's card; the OO-1's takes 20 of them
        if (card_)
            card_->set_switches(switches_);
    }

    void Session::set_panel(bool halt, bool bus_cycle)
    {
        halt_switch_ = halt;
        bus_cycle_switch_ = bus_cycle;
        if (card_)
        {
            card_->set_halt_switch(halt);
            card_->set_bus_cycle_switch(bus_cycle);
        }
    }

    void Session::set_lock(bool locked)
    {
        lock_ = locked;
        if (card_)
            card_->set_lock_switch(locked);
    }

    void Session::press(uint8_t keys)
    {
        if (card_)
            card_->press(keys);
    }

    void Session::start()
    {
        if (card_)
            card_->press_start(); // taken by the next run(); LOCK may ignore it
        else
            reset();
    }

    uint8_t Session::card_read(uint8_t offset) const { return card_ ? card_->peek(offset) : Decoder::UNMAPPED_READ; }

    void Session::card_write(uint8_t offset, uint8_t data)
    {
        if (card_)
            card_->write(offset, data);
    }

    std::optional<uint8_t> Session::exam(uint32_t addr, bool topram)
    {
        if (!card_ || card_->revision() != 2)
            return std::nullopt;
        const uint64_t made = card_->bus_cycles_made();
        for (unsigned i = 0; i < 3; ++i) // PADDR, low byte first, as the remote writes it
            card_->write(ConsoleCard::PADDR + i, static_cast<uint8_t>(addr >> (8 * i)));
        const uint8_t ctrl = card_->peek(ConsoleCard::CTRL);
        card_->write(ConsoleCard::CTRL, static_cast<uint8_t>(topram ? ctrl | ConsoleCard::CTRL_TOPRAM
                                                                    : ctrl & ~ConsoleCard::CTRL_TOPRAM));
        card_->write(ConsoleCard::KEYS, ConsoleCard::EXAM); // the remote panel's press: LOCK doesn't stop it
        if (card_->bus_cycles_made() == made)
            run(1); // running: the next cycle boundary grants it
        if (card_->bus_cycles_made() == made)
        {
            card_->cancel_bus_request(); // never granted (STP): RDY let go
            return std::nullopt;
        }
        return card_->exam();
    }

    bool Session::deposit(uint32_t addr, uint8_t data, bool topram)
    {
        if (!card_ || card_->revision() != 2)
            return false;
        set_switches((switches_ & ~0xFFu) | data); // DEP's data: the switches' low byte
        const uint64_t made = card_->bus_cycles_made();
        for (unsigned i = 0; i < 3; ++i)
            card_->write(ConsoleCard::PADDR + i, static_cast<uint8_t>(addr >> (8 * i)));
        const uint8_t ctrl = card_->peek(ConsoleCard::CTRL);
        card_->write(ConsoleCard::CTRL, static_cast<uint8_t>(topram ? ctrl | ConsoleCard::CTRL_TOPRAM
                                                                    : ctrl & ~ConsoleCard::CTRL_TOPRAM));
        card_->write(ConsoleCard::KEYS, ConsoleCard::DEP);
        if (card_->bus_cycles_made() == made)
            run(1);
        if (card_->bus_cycles_made() != made)
            return true;
        card_->cancel_bus_request();
        return false;
    }

    bool Session::resolve(const std::string &text, uint16_t &addr) const
    {
        if (!text.empty() && text[0] != '$' && symbols_.find(text, addr))
            return true;
        return parse_hex16(text, addr);
    }

    ConsoleCard::Lights Session::lights() { return card_ ? card_->lights() : ConsoleCard::Lights{}; }

    void Session::set_lights(bool on)
    {
        lights_on_ = on;
        if (card_)
            card_->set_lights(on);
    }

    void Session::wire_cycles()
    {
        // The tees and the bus's grant and DMA observers alone: the caller's MachineObserver stays attached, so
        // set_trace() leaves its state (a CycleProfiler's frames) as it was (R140-2).
        Decoder &bus = machine_->bus();
        CycleObserver *caller = config_.observer;
        // The trace ring only while it records (issue 130): off, it sees nothing, and every cycle skips it.
        CycleObserver *const trace = recorder_->on() ? recorder_.get() : nullptr;
        observers_ = CycleTee{};
        observers_.add(trace);
        observers_.add(card_);
        observers_.add(caller);
        if (caller) // the bus masters' cycles, and the external grant's, to the caller too
        {
            dma_observers_ = CycleTee{};
            dma_observers_.add(card_);
            dma_observers_.add(caller);
            bus.set_dma_observer(&dma_observers_);
            grant_observers_ = CycleTee{};
            grant_observers_.add(trace);
            grant_observers_.add(caller);
            bus.set_grant_observer(&grant_observers_);
        }
        else // as the machine was built: the card's CPLD sees DMA cycles (machine's `console`), the trace the grant's
        {
            bus.set_dma_observer(card_);
            bus.set_grant_observer(trace);
        }
        // The tee, or its one observer straight (issue 123's C3); none with nobody watching.
        CycleObserver *const watch = observers_.single() ? observers_.single()
                                     : observers_.empty() ? nullptr
                                                          : &observers_;
        if (cpu_)
            cpu_->set_observer(watch);
        else
            cpu816_->set_observer(watch);
        if (pair_)
            pair_->set_observer(watch); // CPU 1's cycles too, BusCycle::STATUS_CPU1 set
    }

    void Session::wire_observers()
    {
        wire_cycles();
        Decoder &bus = machine_->bus();
        CycleObserver *caller = config_.observer;
        if (auto *m = dynamic_cast<MachineObserver *>(caller))
            m->attach(bus, machine_->cpu(), [this] {
                MachineObserver::CpuState st;
                if (cpu_)
                {
                    st.cycles = cpu_->cycles();
                    st.s = static_cast<uint16_t>(0x0100 | cpu_->regs().s);
                    st.p = cpu_->regs().p;
                }
                else
                {
                    st.cycles = cpu816_->cycles();
                    st.s = cpu816_->regs().s;
                    st.p = cpu816_->regs().p;
                }
                return st;
            });
        if (auto *m = dynamic_cast<MachineObserver *>(caller); m && pair_)
            m->attach_cpu1([this] { // the dual-816 card's CPU 1 (ooe-6502 issue 114)
                const Cpu65816 &c = pair_->core(1);
                return MachineObserver::CpuState{c.cycles(), c.regs().s, c.regs().p};
            });
    }

    void Session::unwire_observer()
    {
        if (auto *m = dynamic_cast<MachineObserver *>(config_.observer))
            m->detach();
    }

    void Session::set_observer(CycleObserver *observer)
    {
        if (observer == config_.observer)
            return;
        unwire_observer();
        config_.observer = observer;
        wire_observers();
    }

    void Session::set_trace(bool on, size_t depth)
    {
        const bool was = recorder_->on();
        recorder_->set(on, depth);
        if (machine_ && on != was)
            wire_cycles(); // the trace ring in or out; the caller's observer stays attached (R140-2)
    }

    size_t Session::trace(TraceRow *out, size_t max) const { return recorder_->copy(out, max); }
} // namespace ooe::emu
